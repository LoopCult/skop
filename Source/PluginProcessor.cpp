#include "PluginProcessor.h"
#include "PluginEditor.h"

constexpr double SkopProcessor::syncFractions[5];
constexpr double SkopProcessor::audioMs[6];

juce::AudioProcessorValueTreeState::ParameterLayout SkopProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray { "Sync", "Audio" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "syncLen", 1 }, "Sync window", StringArray { "1/4", "1/2", "1 Bar", "2 Bars", "4 Bars" }, 2));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "audioLen", 1 }, "Audio window", StringArray { "5 ms", "10 ms", "20 ms", "50 ms", "100 ms", "200 ms", "1/4", "1/2", "1 Bar", "2 Bars", "4 Bars" }, 8));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "channels", 1 }, "Channels", StringArray { "Left", "Both", "Split", "Right", "M/S" }, 1));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "zoom", 1 }, "Zoom", NormalisableRange<float> (0.0f, 36.0f, 0.1f), 0.0f,
                                                  AudioParameterFloatAttributes().withLabel ("dB")));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "autoZoom", 1 }, "Auto zoom", false));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "scale", 1 }, "Scale", StringArray { "dB", "Lin" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "headroom", 1 }, "Headroom", StringArray { "0 dB", "+3 dB", "+6 dB", "+9 dB", "+12 dB" }, 0));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "freeze", 1 }, "Freeze", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "color", 1 }, "Color", false));
    return l;
}

SkopProcessor::SkopProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    pSyncLen = apvts.getRawParameterValue ("syncLen");
    pColor = apvts.getRawParameterValue ("color");
}

bool SkopProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    return in == out && (in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
}

void SkopProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    data.sampleRate.store (sampleRate);
    freeQ = 0.0;
    for (auto& sp : split) sp.prepare (sampleRate);
}

// The audio passes through untouched; the scope only listens.
void SkopProcessor::processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buf.getNumSamples();
    if (n == 0 || buf.getNumChannels() == 0)
        return;

    const float* l = buf.getReadPointer (0);
    const float* r = buf.getNumChannels() > 1 ? buf.getReadPointer (1) : l;

    // what the host tells us about time
    double bpm = 120.0, ppq = 0.0, barQ = 4.0;
    bool havePpq = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm()) bpm = juce::jmax (20.0, *b);
            if (auto sig = pos->getTimeSignature())
                barQ = (double) sig->numerator * 4.0 / (double) juce::jmax (1, sig->denominator);
            if (pos->getIsPlaying())
                if (auto p = pos->getPpqPosition()) { ppq = *p; havePpq = true; }
        }
    barQuarters.store (barQ, std::memory_order_relaxed);
    hostBpm.store (bpm, std::memory_order_relaxed);

    const double q0 = havePpq ? ppq : freeQ;        // stopped: the picture keeps running on its own clock
    const double qInc = bpm / (60.0 * sr);
    freeQ = q0 + (double) n * qInc;

    const int idx = juce::jlimit (0, 4, juce::roundToInt (pSyncLen->load()));
    const double winQ = syncFractions[idx] * barQ;

    const bool color = pColor->load() > 0.5f;
    if (color && ! colorWas) for (auto& sp : split) sp.clear();
    colorWas = color;

    auto& d = data;
    uint32_t w = d.ringWrite.load (std::memory_order_relaxed);
    int curCol = d.cursor.load (std::memory_order_relaxed);

    for (int i = 0; i < n; ++i)
    {
        const float vl = l[i], vr = r[i];
        d.ring[0][w & skop::ringMask].store (vl, std::memory_order_relaxed);
        d.ring[1][w & skop::ringMask].store (vr, std::memory_order_relaxed);
        ++w;

        double ph = std::fmod (q0 + (double) i * qInc, winQ) / winQ;
        if (ph < 0.0) ph += 1.0;
        const int col = juce::jlimit (0, skop::numCols - 1, (int) (ph * skop::numCols));

        const float v[skop::numChans] = { vl, vr, 0.5f * (vl + vr), 0.5f * (vl - vr) };
        const bool fresh = col != curCol;
        curCol = col;
        for (int c = 0; c < skop::numChans; ++c)
        {
            const float lo = fresh ? v[c] : juce::jmin (v[c], d.colMin[c][col].load (std::memory_order_relaxed));
            const float hi = fresh ? v[c] : juce::jmax (v[c], d.colMax[c][col].load (std::memory_order_relaxed));
            d.colMin[c][col].store (lo, std::memory_order_relaxed);
            d.colMax[c][col].store (hi, std::memory_order_relaxed);
        }

        if (color)
        {
            float bl[skop::numBands], br[skop::numBands];
            split[0].process (vl, bl);
            split[1].process (vr, br);
            for (int b = 0; b < skop::numBands; ++b)
            {
                d.bandRing[b][0][(w - 1) & skop::ringMask].store (skop::packBand (bl[b]), std::memory_order_relaxed);
                d.bandRing[b][1][(w - 1) & skop::ringMask].store (skop::packBand (br[b]), std::memory_order_relaxed);
                const float bv[skop::numChans] = { std::abs (bl[b]), std::abs (br[b]), std::abs (0.5f * (bl[b] + br[b])), std::abs (0.5f * (bl[b] - br[b])) };
                for (int c = 0; c < skop::numChans; ++c)
                    d.bandPeak[b][c][col].store (fresh ? bv[c] : juce::jmax (bv[c], d.bandPeak[b][c][col].load (std::memory_order_relaxed)), std::memory_order_relaxed);
            }
        }
    }

    d.cursor.store (curCol, std::memory_order_relaxed);
    d.ringWrite.store (w, std::memory_order_release);
}

juce::AudioProcessorEditor* SkopProcessor::createEditor() { return new SkopEditor (*this); }

void SkopProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("uiWidth", editorWidth.load(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void SkopProcessor::setStateInformation (const void* data_, int size)
{
    if (auto xml = getXmlFromBinary (data_, size))
    {
        auto state = juce::ValueTree::fromXml (*xml);
        if (state.isValid())
        {
            apvts.replaceState (state);
            if (state.hasProperty ("uiWidth"))
                editorWidth = (int) state.getProperty ("uiWidth");
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SkopProcessor(); }
