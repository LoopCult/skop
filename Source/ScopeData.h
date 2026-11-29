#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <cmath>
#include <cstdint>

// Shared between the audio thread (writes) and the editor (reads). Everything is lock free; a torn
// read only costs a pixel for one frame.
namespace skop
{
constexpr int numCols = 1920;          // columns of the picture, independent of the window size
constexpr int ringSize = 1 << 20;      // raw samples kept for the Audio mode (~22 s at 48 kHz)
constexpr uint32_t ringMask = (uint32_t) ringSize - 1u;

enum Chan { L = 0, R, M, S, numChans };

struct ScopeData
{
    // Sync mode: one min/max pair per column and channel, filled in step with the host's bar position
    std::atomic<float> colMin[numChans][numCols];
    std::atomic<float> colMax[numChans][numCols];
    std::atomic<int> cursor { 0 };

    // Audio mode: the last few seconds of both channels
    std::atomic<float> ring[2][ringSize];
    std::atomic<uint32_t> ringWrite { 0 };

    std::atomic<double> sampleRate { 48000.0 };


    ScopeData()
    {
        for (int c = 0; c < numChans; ++c)
            for (int i = 0; i < numCols; ++i) { colMin[c][i].store (0.0f); colMax[c][i].store (0.0f); }
        for (auto& ch : ring)
            for (auto& v : ch) v.store (0.0f);
    }
};

// Cut `ms` milliseconds out of the ring, starting at a rising zero crossing of the trigger channel,
// and reduce them to numCols min/max pairs per channel (L, R, M = (L+R)/2, S = (L-R)/2).
// trigChan: 0 = left, 1 = right, anything else = mono sum.
inline void buildAudioColumns (const ScopeData& d, double ms, int trigChan, float (*mn)[numCols], float (*mx)[numCols], double = 0.0)
{
    const double sr = d.sampleRate.load (std::memory_order_relaxed);
    const int64_t Wn = (int64_t) juce::jlimit (64.0, (double) (ringSize / 2 - 256), ms * 0.001 * sr);
    const int64_t end = (int64_t) d.ringWrite.load (std::memory_order_acquire) - 64;   // stay clear of the write head

    auto sampleAt = [&] (int ch, int64_t i) { return d.ring[ch][(uint32_t) i & ringMask].load (std::memory_order_relaxed); };
    auto trig = [&] (int64_t i)
    {
        const float l = sampleAt (0, i), r = sampleAt (1, i);
        return trigChan == 0 ? l : trigChan == 1 ? r : 0.5f * (l + r);
    };

    // look for the trigger in the second window from the end, so that a whole window follows it
    int64_t start = end - Wn;
    float peak = 0.0f;
    for (int64_t i = end - 2 * Wn; Wn <= (int64_t) (sr * 0.5) && i < end; i += 2)
        peak = juce::jmax (peak, std::abs (trig (i)));
    const float thr = juce::jmax (1.0e-4f, 0.05f * peak);
    // long windows (bars) simply scroll: no trigger, and the loop below would be wasted work
    for (int64_t i = end - Wn; Wn <= (int64_t) (sr * 0.5) && i > end - 2 * Wn; --i)
    {
        if (trig (i - 1) < 0.0f && trig (i) >= 0.0f)
        {
            float lowest = 0.0f;
            for (int k = 2; k <= 48; ++k) lowest = juce::jmin (lowest, trig (i - k));
            if (lowest < -thr) { start = i; break; }
        }
    }

    // Like ShaperBox: the picture is re-triggered by every hit. The window starts at the onset of the latest hit
    // (a cluster of loud samples after a quiet gap) and fills with what is playing; the part that has not been played
    // yet stays flat. It holds still until the next hit. Sustained sound without gaps falls back to the zero crossing.
    {
        const int64_t gap = (int64_t) (sr * 0.012), pre = (int64_t) (sr * 0.0005);
        const int64_t hi = end, lo = juce::jmax (end - (int64_t) (sr * 4.0), end - (int64_t) ringSize / 2 + 1);
        float pk = 0.0f;
        for (int64_t i = juce::jmax (lo, end - (int64_t) (sr * 2.0)); i < end; i += 4) pk = juce::jmax (pk, std::abs (trig (i)));
        const float loud = juce::jmax (2.0e-3f, 0.25f * pk);
        int64_t i = hi, last = -1;
        while (i > lo && std::abs (trig (i)) < loud) --i;                  // back to the latest loud sample
        if (i > lo)
        {
            last = i;
            for (; i > lo; --i)
            {
                if (std::abs (trig (i)) >= loud) last = i;
                else if (last - i > gap) break;                              // quiet for longer than the gap: `last` is the onset
            }
            if (last - i > gap && last - pre > lo) start = last - pre;
        }
    }

    auto value = [&] (int c, double pos)
    {
        const auto i0 = (int64_t) std::floor (pos);
        const float f = (float) (pos - (double) i0);
        auto at = [&] (int64_t i)
        {
            const float l = sampleAt (0, i), r = sampleAt (1, i);
            return c == L ? l : c == R ? r : c == M ? 0.5f * (l + r) : 0.5f * (l - r);
        };
        return i0 + 1 > end ? 0.0f : at (i0) + f * (at (i0 + 1) - at (i0));   // not played yet: flat
    };

    for (int j = 0; j < numCols; ++j)
    {
        const double p0 = (double) start + (double) Wn * (double) j / (double) numCols;
        const double p1 = (double) start + (double) Wn * (double) (j + 1) / (double) numCols;
        for (int c = 0; c < numChans; ++c)
        {
            float lo = value (c, p0), hi = lo;
            const float v1 = value (c, p1);
            lo = juce::jmin (lo, v1); hi = juce::jmax (hi, v1);
            for (auto i = (int64_t) std::ceil (p0); (double) i < p1; ++i)
            {
                const float v = value (c, (double) i);
                lo = juce::jmin (lo, v); hi = juce::jmax (hi, v);
            }
            mn[c][j] = lo;
            mx[c][j] = hi;
        }
    }
}
}
