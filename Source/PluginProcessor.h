#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "ScopeData.h"

// Splits a signal into three bands (Linkwitz-Riley 4th order at 150 Hz and 2.5 kHz) for the Color view.
struct BandSplit
{
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void set (double sr, double f, bool high)
        {
            const double w = 2.0 * juce::MathConstants<double>::pi * f / sr, c = std::cos (w), al = std::sin (w) / (2.0 * 0.70710678);
            const double a0 = 1.0 + al;
            const double k = high ? 1.0 + c : 1.0 - c;
            b0 = k * 0.5 / a0; b1 = (high ? -k : k) / a0; b2 = b0; a1 = -2.0 * c / a0; a2 = (1.0 - al) / a0;
        }
        double process (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
        void clear() { z1 = z2 = 0.0; }
    };
    Biquad lpA[2], hpA[2], lpB[2], hpB[2];
    void prepare (double sr)
    {
        for (int k = 0; k < 2; ++k) { lpA[k].set (sr, 150.0, false); hpA[k].set (sr, 150.0, true); lpB[k].set (sr, 2500.0, false); hpB[k].set (sr, 2500.0, true); }
        clear();
    }
    void clear() { for (int k = 0; k < 2; ++k) { lpA[k].clear(); hpA[k].clear(); lpB[k].clear(); hpB[k].clear(); } }
    void process (float x, float* out)
    {
        const double low = lpA[1].process (lpA[0].process (x));
        const double rest = hpA[1].process (hpA[0].process (x));
        out[0] = (float) low;
        out[1] = (float) lpB[1].process (lpB[0].process (rest));
        out[2] = (float) hpB[1].process (hpB[0].process (rest));
    }
};

class SkopProcessor : public juce::AudioProcessor
{
public:
    SkopProcessor();

    void prepareToPlay (double sampleRate, int blockSize) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Skop"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // window choices
    static constexpr double syncFractions[5] = { 0.25, 0.5, 1.0, 2.0, 4.0 };   // of a bar
    static constexpr double audioMs[6] = { 5.0, 10.0, 20.0, 50.0, 100.0, 200.0 };

    // Audio window: 6 times in milliseconds, then the same bar lengths as in Sync (they follow the host tempo)
    static constexpr int numAudioChoices = 11;
    static constexpr int firstBarChoice = 6;
    double audioWindowMs (int idx) const
    {
        idx = juce::jlimit (0, numAudioChoices - 1, idx);
        if (idx < firstBarChoice) return audioMs[idx];
        const double q = syncFractions[idx - firstBarChoice] * barQuarters.load (std::memory_order_relaxed);
        return q * 60000.0 / juce::jmax (20.0, hostBpm.load (std::memory_order_relaxed));
    }

    juce::AudioProcessorValueTreeState apvts;
    skop::ScopeData data;
    std::atomic<double> barQuarters { 4.0 };      // length of the host's bar, in quarter notes (for the axis labels)
    std::atomic<double> hostBpm { 120.0 };
    std::atomic<int> editorWidth { 860 };

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    std::atomic<float>* pSyncLen = nullptr;
    std::atomic<float>* pColor = nullptr;
    BandSplit split[2];
    bool colorWas = false;
    double freeQ = 0.0;                             // free-running position in quarter notes while the host is stopped
    double sr = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SkopProcessor)
};
