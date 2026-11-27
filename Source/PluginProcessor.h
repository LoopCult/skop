#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "ScopeData.h"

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
    double freeQ = 0.0;                             // free-running position in quarter notes while the host is stopped
    double sr = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SkopProcessor)
};
