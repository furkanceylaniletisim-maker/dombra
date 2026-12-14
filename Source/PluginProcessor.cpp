#include "PluginProcessor.h"

using namespace juce;

AudioProcessorValueTreeState::ParameterLayout DombraAudioProcessor::createLayout()
{
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "decay", 1 }, "Decay (s)",
                 NormalisableRange<float> (0.2f, 6.0f, 0.01f, 0.5f), 1.4f));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "bright", 1 }, "Brightness",
                 NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.65f));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "pluck", 1 }, "Pluck Position",
                 NormalisableRange<float> (0.0f, 0.5f, 0.001f), 0.18f));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "body", 1 }, "Body",
                 NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.6f));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "drone", 1 }, "Drone String Level",
                 NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.25f));
    p.push_back (std::make_unique<AudioParameterInt> (ParameterID { "dronenote", 1 }, "Drone String Note (MIDI)",
                 36, 62, 50)); // 50 = D3
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "tremolo", 1 }, "Tremolo (Sertpe)", false));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "trrate", 1 }, "Tremolo Rate (Hz)",
                 NormalisableRange<float> (4.0f, 18.0f, 0.1f), 9.0f));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "release", 1 }, "Release (s)",
                 NormalisableRange<float> (0.05f, 1.5f, 0.01f, 0.5f), 0.25f));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "gain", 1 }, "Output (dB)",
                 NormalisableRange<float> (-24.0f, 6.0f, 0.1f), -6.0f));

    return { p.begin(), p.end() };
}

DombraAudioProcessor::DombraAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    pDecay     = apvts.getRawParameterValue ("decay");
    pBright    = apvts.getRawParameterValue ("bright");
    pPluck     = apvts.getRawParameterValue ("pluck");
    pBody      = apvts.getRawParameterValue ("body");
    pDrone     = apvts.getRawParameterValue ("drone");
    pDroneNote = apvts.getRawParameterValue ("dronenote");
    pTremolo   = apvts.getRawParameterValue ("tremolo");
    pTrRate    = apvts.getRawParameterValue ("trrate");
    pRelease   = apvts.getRawParameterValue ("release");
    pGain      = apvts.getRawParameterValue ("gain");
}

void DombraAudioProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    for (auto& v : voices)
    {
        v.str.prepare (sr);
        v.active = v.held = false;
        v.env = 0.0f;
    }
    drone.prepare (sr);
    for (auto& f : body) f.reset();
    lastBody = -1.0f; // govde filtrelerini yeniden hesaplat
    counter = 0;
}

bool DombraAudioProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
    return out == AudioChannelSet::mono() || out == AudioChannelSet::stereo();
}

DombraAudioProcessor::Params DombraAudioProcessor::readParams() const
{
    Params p;
    p.decay     = pDecay->load();
    p.bright    = pBright->load();
    p.pluck     = pPluck->load();
    p.drone     = pDrone->load();
    p.release   = pRelease->load();
    p.gain      = Decibels::decibelsToGain (pGain->load());
    p.trRate    = pTrRate->load();
    p.droneNote = (int) std::lround (pDroneNote->load());
    p.tremolo   = pTremolo->load() > 0.5f;
    return p;
}

void DombraAudioProcessor::noteOn (int note, float vel, const Params& p)
{
    Voice* v = nullptr;
    for (auto& c : voices)
        if (! c.active) { v = &c; break; }

    if (v == nullptr) // en eski sesi calip al
    {
        v = &voices[0];
        for (auto& c : voices)
            if (c.order < v->order) v = &c;
    }

    const float brightVel = p.bright * (0.55f + 0.45f * vel); // sert vurus = daha parlak
    v->str.reset();
    v->str.setParams (midiToHz ((float) note), p.decay, p.bright);
    v->str.excite (vel, brightVel, p.pluck);

    v->active = true;
    v->held = true;
    v->down = false;
    v->note = note;
    v->vel = vel;
    v->env = 0.0f;
    v->sinceStart = 0;
    v->order = ++counter;
    v->trCountdown = (int) (sr / std::max (p.trRate, 0.5f));

    if (p.drone > 0.001f)
    {
        drone.setParams (midiToHz ((float) p.droneNote), p.decay * 1.3f, p.bright);
        drone.excite (p.drone * vel * 0.7f, p.bright, p.pluck);
    }
}

void DombraAudioProcessor::noteOff (int note, const Params& p)
{
    for (auto& v : voices)
        if (v.active && v.held && v.note == note)
        {
            v.held = false;
            v.str.setT60 (p.release); // parmakla teli susturma
        }
}

void DombraAudioProcessor::renderRange (float* L, float* R, int start, int end, const Params& p)
{
    const bool useDrone = p.drone > 0.001f;

    for (int i = start; i < end; ++i)
    {
        float s = 0.0f;

        for (auto& v : voices)
        {
            if (! v.active) continue;

            // Sertpe: tus basili oldukca asagi-yukari tezene vurusu
            if (v.held && p.tremolo && --v.trCountdown <= 0)
            {
                v.trCountdown = (int) (sr / std::max (p.trRate, 0.5f));
                v.down = ! v.down;
                v.str.excite (v.vel * (v.down ? 0.60f : 0.42f),
                              v.down ? p.bright : p.bright * 0.8f, p.pluck);
                if (useDrone)
                    drone.excite (p.drone * v.vel * 0.25f, p.bright, p.pluck);
            }

            const float y = v.str.process();
            v.env = std::max (std::abs (y), v.env * 0.9995f);
            s += y;

            if (++v.sinceStart > 4096 && v.env < 1.0e-5f && ! (v.held && p.tremolo))
                v.active = false;
        }

        if (useDrone)
            s += drone.process() * p.drone;

        for (auto& f : body)
            s = f.processSingleSampleRaw (s);

        const float out = std::tanh (s * p.gain * 2.0f);
        L[i] = out;
        if (R != nullptr) R[i] = out;
    }
}

void DombraAudioProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    ScopedNoDenormals noDenormals;
    buffer.clear();

    const auto p = readParams();

    const float bodyAmt = pBody->load();
    if (bodyAmt != lastBody)
    {
        lastBody = bodyAmt;
        // Dombra govdesi: kucuk, ince ahsap kasa -> alt-orta bolgede rezonanslar
        body[0].setCoefficients (IIRCoefficients::makePeakFilter (sr, 190.0, 3.0, 1.0f + 2.5f * bodyAmt));
        body[1].setCoefficients (IIRCoefficients::makePeakFilter (sr, 480.0, 4.0, 1.0f + 1.8f * bodyAmt));
        body[2].setCoefficients (IIRCoefficients::makePeakFilter (sr, 1150.0, 5.0, 1.0f + 1.2f * bodyAmt));
    }

    const int numSamples = buffer.getNumSamples();
    float* L = buffer.getWritePointer (0);
    float* R = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;

    int pos = 0;
    for (const auto meta : midi)
    {
        const int evPos = std::clamp (meta.samplePosition, 0, numSamples);
        renderRange (L, R, pos, evPos, p);
        pos = evPos;

        const auto msg = meta.getMessage();
        if (msg.isNoteOn())
            noteOn (msg.getNoteNumber(), msg.getFloatVelocity(), p);
        else if (msg.isNoteOff())
            noteOff (msg.getNoteNumber(), p);
        else if (msg.isAllNotesOff() || msg.isAllSoundOff())
            for (int n = 0; n < 128; ++n) noteOff (n, p);
    }
    renderRange (L, R, pos, numSamples, p);
}

AudioProcessorEditor* DombraAudioProcessor::createEditor()
{
    return new GenericAudioProcessorEditor (*this);
}

void DombraAudioProcessor::getStateInformation (MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void DombraAudioProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (ValueTree::fromXml (*xml));
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new DombraAudioProcessor();
}
