#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <cstdint>
#include "DombraString.h"

class DombraAudioProcessor : public juce::AudioProcessor
{
public:
    DombraAudioProcessor();
    ~DombraAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Dombra"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 6.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    struct Voice
    {
        DombraString str;
        bool active = false, held = false, down = false;
        int note = -1, trCountdown = 0, sinceStart = 0;
        uint64_t order = 0;
        float vel = 0.0f, env = 0.0f;
    };

    struct Params
    {
        float decay, bright, pluck, drone, release, gain, trRate;
        int droneNote;
        bool tremolo;
    };

    Params readParams() const;
    void noteOn (int note, float vel, const Params&);
    void noteOff (int note, const Params&);
    void renderRange (float* L, float* R, int start, int end, const Params&);

    static float midiToHz (float n) { return 440.0f * std::pow (2.0f, (n - 69.0f) / 12.0f); }

    std::array<Voice, 16> voices;
    DombraString drone;           // acik (bos) tel: her vurusta rezonansa girer
    juce::IIRFilter body[3];      // govde rezonanslari
    float lastBody = -1.0f;
    double sr = 44100.0;
    uint64_t counter = 0;

    std::atomic<float> *pDecay, *pBright, *pPluck, *pBody, *pDrone, *pDroneNote,
                       *pTremolo, *pTrRate, *pRelease, *pGain;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DombraAudioProcessor)
};
