#pragma once
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstdint>

// Karplus-Strong tel modeli:
//  - gecikme hatti + 2 noktali ortalama filtre (tel sonumlemesi / parlaklik)
//  - tam-gecer (allpass) ile kesirli gecikme -> dogru perde
//  - T60 ile dogrudan "sonum suresi" kontrolu
class DombraString
{
public:
    void prepare (double sr)
    {
        sampleRate = sr;
        size = (int) std::ceil (sr / 20.0) + 8; // 20 Hz'e kadar
        buf.assign ((size_t) size, 0.0f);
        noise.assign ((size_t) size, 0.0f);
        reset();
        setParams (110.0f, 1.0f, 0.8f);
    }

    void reset()
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        w = 0;
        apX = apY = prev = 0.0f;
    }

    // freq: Hz, t60: -60 dB'e dusme suresi (sn), brightness: 0..1
    void setParams (float freq, float t60, float brightness)
    {
        loopC = 0.55f + 0.44f * std::clamp (brightness, 0.0f, 1.0f);
        float D = (float) sampleRate / std::max (freq, 1.0f) - (1.0f - loopC);
        D = std::clamp (D, 4.0f, (float) (size - 3));
        intD = (int) std::floor (D - 0.5f);
        const float frac = D - (float) intD;          // 0.5 .. 1.5
        apCoeff = (1.0f - frac) / (1.0f + frac);
        loopDelay = D;
        setT60 (t60);
    }

    void setT60 (float t60)
    {
        t60 = std::max (t60, 0.01f);
        gain = std::pow (10.0f, -3.0f * loopDelay / ((float) sampleRate * t60));
    }

    // Teli "calar": filtrelenmis gurultu patlamasini gecikme hattina ekler.
    // pluckPos: 0..0.9 (tel uzerindeki calma noktasi), brightness: 0..1
    void excite (float amp, float brightness, float pluckPos)
    {
        const int n = intD;
        if (n < 2) return;

        const float a = 0.12f + 0.85f * std::clamp (brightness, 0.0f, 1.0f);
        float lp = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            lp += a * (nextRandom() - lp);
            noise[(size_t) i] = lp;
        }

        const int k = (int) (std::clamp (pluckPos, 0.0f, 0.9f) * (float) n);
        if (k > 0)
            for (int i = n - 1; i >= k; --i)
                noise[(size_t) i] -= noise[(size_t) (i - k)];

        double mean = 0.0;
        for (int i = 0; i < n; ++i) mean += noise[(size_t) i];
        mean /= n;

        double e = 0.0;
        for (int i = 0; i < n; ++i)
        {
            noise[(size_t) i] -= (float) mean;
            e += (double) noise[(size_t) i] * noise[(size_t) i];
        }
        const float rms = (float) std::sqrt (e / n);
        if (rms < 1.0e-6f) return;

        const float s = amp * 0.35f / rms;
        int idx = w - n;
        if (idx < 0) idx += size;
        for (int i = 0; i < n; ++i)
        {
            buf[(size_t) idx] += s * noise[(size_t) i];
            if (++idx >= size) idx = 0;
        }
    }

    float process()
    {
        int r = w - intD;
        if (r < 0) r += size;
        const float d = buf[(size_t) r];

        const float ap = apCoeff * d + apX - apCoeff * apY; // kesirli gecikme
        apX = d;
        apY = ap;

        const float lp = loopC * ap + (1.0f - loopC) * prev; // tel sonumu
        prev = ap;

        buf[(size_t) w] = lp * gain;
        if (++w >= size) w = 0;
        return ap;
    }

private:
    float nextRandom()
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return (float) (rng & 0xFFFFFF) / (float) 0x7FFFFF - 1.0f;
    }

    std::vector<float> buf, noise;
    double sampleRate = 44100.0;
    int size = 0, w = 0, intD = 100;
    float apCoeff = 0.0f, apX = 0.0f, apY = 0.0f, prev = 0.0f;
    float loopC = 0.9f, loopDelay = 100.0f, gain = 0.99f;
    uint32_t rng = 0x12345678u;
};
