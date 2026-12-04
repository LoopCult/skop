#include "PluginEditor.h"
#include <BinaryData.h>

namespace
{
const auto cBg       = juce::Colour (0xff111111);
const auto cHeader   = juce::Colour (0xff1a1a1a);
const auto cAccent   = juce::Colour (0xffffe066);
const auto cText     = juce::Colour (0xfff3f3ef);
const auto cDim      = juce::Colour (0xff8d8d87);
const auto cLineBtn  = juce::Colour (0xff4a4a4a);
const auto cTeal     = juce::Colour (0xff5ee0c1);

constexpr int W = 860, H = 420;
constexpr int headerH = 38;

juce::Typeface::Ptr typeface (bool bold)
{
    static const auto regular = juce::Typeface::createSystemTypefaceFor (BinaryData::InstrumentSansRegular_ttf, (size_t) BinaryData::InstrumentSansRegular_ttfSize);
    static const auto heavy   = juce::Typeface::createSystemTypefaceFor (BinaryData::InstrumentSansBold_ttf, (size_t) BinaryData::InstrumentSansBold_ttfSize);
    return bold ? heavy : regular;
}

juce::Font font (float size, bool bold = false)
{
    return juce::Font (juce::FontOptions (typeface (bold)).withHeight (size));
}

float interpolate (const float* xs, const float* ys, int n, float x)
{
    if (x <= xs[0]) return ys[0];
    for (int i = 1; i < n; ++i)
        if (x <= xs[i])
            return ys[i - 1] + (ys[i] - ys[i - 1]) * (x - xs[i - 1]) / (xs[i] - xs[i - 1]);
    return ys[n - 1];
}

float toDb (float amp) { return 20.0f * std::log10 (juce::jmax (amp, 1.0e-6f)); }

// Amplitude axis (same curve as the Arkitekt scope): 0 at the centre line, 1 at the outer edge. The edge is 0 dBFS
// plus the headroom `hr` (0, 3 ... 12 dB), so peaks above full scale can be shown.
float scopePos (float amp, float hr)
{
    static const float db[]  = { -60.0f, -36.0f, -24.0f, -18.0f, -12.0f, -6.0f, 0.0f, 3.0f, 6.0f, 9.0f, 12.0f };
    static const float pos[] = { 0.0f, 0.07f, 0.12f, 0.167f, 0.34f, 0.594f, 1.0f, 1.2f, 1.4f, 1.6f, 1.8f };
    return juce::jmin (1.0f, interpolate (db, pos, 11, toDb (amp)) / interpolate (db, pos, 11, hr));
}

// Signed position of a sample value on the chosen axis, -1..1.
float signedPos (float v, bool linear, float hr)
{
    if (linear) return juce::jlimit (-1.0f, 1.0f, v / std::pow (10.0f, hr / 20.0f));
    return v < 0.0f ? -scopePos (-v, hr) : scopePos (v, hr);
}
}

// ---------------------------------------------------------------------------

class SkopLook : public juce::LookAndFeel_V4
{
public:
    SkopLook()
    {
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff1a1a1a));
        setColour (juce::PopupMenu::textColourId, cText);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, cAccent);
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::black);
        setDefaultSansSerifTypeface (typeface (false));
    }

    juce::Font getPopupMenuFont() override { return font (14.0f); }

    void drawCornerResizer (juce::Graphics& g, int w, int h, bool over, bool dragging) override
    {
        g.setColour (cDim.withAlpha (over || dragging ? 1.0f : 0.7f));
        for (int i = 1; i <= 3; ++i)
        {
            const float o = (float) i * 3.0f;
            g.drawLine ((float) w - 1.0f, (float) h - o, (float) w - o, (float) h - 1.0f, 1.0f);
        }
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool) override
    {
        const auto r = b.getLocalBounds().toFloat();
        const bool on = b.getToggleState();
        const auto box = r.reduced (0.5f);
        if (on) { g.setColour (cAccent); g.fillRoundedRectangle (box, 4.0f); }
        else    { g.setColour (over ? cDim : cLineBtn); g.drawRoundedRectangle (box, 4.0f, 1.0f); }
        g.setColour (on ? juce::Colours::black : cText);
        g.setFont (font (13.0f, true));
        g.drawText (b.getButtonText(), r.toNearestInt(), juce::Justification::centred);
    }
};

// ---------------------------------------------------------------------------

// The picture itself: one min/max envelope per column, in Sync (bar position) or Audio (zero-crossing) mode.
class ScopeView : public juce::Component, private juce::Timer
{
public:
    explicit ScopeView (SkopProcessor& p) : proc (p)
    {
        pMode = proc.apvts.getRawParameterValue ("mode");
        pSync = proc.apvts.getRawParameterValue ("syncLen");
        pAudio = proc.apvts.getRawParameterValue ("audioLen");
        pChan = proc.apvts.getRawParameterValue ("channels");
        pZoom = proc.apvts.getRawParameterValue ("zoom");
        pAuto = proc.apvts.getRawParameterValue ("autoZoom");
        pScale = proc.apvts.getRawParameterValue ("scale");
        pFreeze = proc.apvts.getRawParameterValue ("freeze");
        pHead = proc.apvts.getRawParameterValue ("headroom");
        pColor = proc.apvts.getRawParameterValue ("color");
        startTimerHz (30);
    }

    float autoGainDb() const { return 20.0f * std::log10 (autoGain); }

    void refresh()
    {
        if (pFreeze->load() < 0.5f)
        {
            const int ch = juce::roundToInt (pChan->load());
            const bool color = pColor->load() > 0.5f;
            if (pMode->load() > 0.5f)
            {
                const int ai = juce::roundToInt (pAudio->load());
                skop::buildAudioColumns (proc.data, proc.audioWindowMs (ai), ch == 0 ? 0 : ch == 3 ? 1 : 2, mn, mx,
                                         ai >= SkopProcessor::firstBarChoice ? SkopProcessor::syncFractions[ai - SkopProcessor::firstBarChoice] * proc.barQuarters.load() : 0.0,
                                         color ? bandPk : nullptr);
                cursor = -1;
            }
            else
            {
                for (int c = 0; c < skop::numChans; ++c)
                    for (int i = 0; i < skop::numCols; ++i)
                    {
                        mn[c][i] = proc.data.colMin[c][i].load (std::memory_order_relaxed);
                        mx[c][i] = proc.data.colMax[c][i].load (std::memory_order_relaxed);
                    }
                cursor = proc.data.cursor.load (std::memory_order_relaxed);
                if (color)
                    for (int b = 0; b < skop::numBands; ++b)
                        for (int c = 0; c < skop::numChans; ++c)
                            for (int i = 0; i < skop::numCols; ++i)
                                bandPk[b][c][i] = proc.data.bandPeak[b][c][i].load (std::memory_order_relaxed);
            }
            if (color) shapeBands();
        }

        // auto zoom: lift the loudest visible peak to about 90% of the height. The peak is held for 3 s and
        // then released slowly (about 1 dB per second), so a sparse signal like a lone kick does not make the scale jump.
        float peak = 1.0e-4f;
        for (int c : shownChannels())
            for (int i = 0; i < skop::numCols; ++i)
                peak = juce::jmax (peak, std::abs (mn[c][i]), std::abs (mx[c][i]));
        if (peak >= peakHold) { peakHold = peak; holdLeft = 3.0f; }
        else if ((holdLeft -= 1.0f / 30.0f) <= 0.0f) peakHold = juce::jmax (peak, peakHold * 0.9965f);
        const float target = peakHold < 0.003f ? 1.0f : juce::jlimit (1.0f, 63.0f, 0.9f * std::pow (10.0f, 3.0f * (float) headIndex() / 20.0f) / peakHold);   // no boosting of the noise floor
        autoGain += (target - autoGain) * (target < autoGain ? 0.25f : 0.04f);
        smoothColumns();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat();
        g.setColour (cBg);
        g.fillRoundedRectangle (b, 4.0f);

        const bool linear = pScale->load() > 0.5f;
        const bool color = pColor->load() > 0.5f;
        const float hr = 3.0f * (float) headIndex();
        const float ampMax = std::pow (10.0f, hr / 20.0f);
        const float gain = pAuto->load() > 0.5f ? autoGain : std::pow (10.0f, pZoom->load() / 20.0f);
        const auto regions = layoutRegions();
        const float left = 40.0f, right = b.getWidth() - 8.0f, top = 24.0f, bottom = b.getHeight() - 6.0f;
        const int nReg = (int) regions.size();
        const float regionH = (bottom - top) / (float) nReg;

        // time axis + vertical grid
        const bool audio = pMode->load() > 0.5f;
        const auto ticks = timeTicks (audio);
        g.setFont (font (11.0f));
        for (size_t k = 0; k < ticks.size(); ++k)
        {
            const float x = left + (right - left) * ticks[k].first;
            g.setColour (juce::Colour (0xff1f1f20));
            g.fillRect (x - 0.5f, top, 1.0f, bottom - top);
            g.setColour (cDim);
            const bool last = k + 1 == ticks.size();
            g.drawText (ticks[k].second, juce::Rectangle<float> (last ? x - 60.0f : x - 30.0f, 4.0f, last ? 60.0f : 60.0f, 14.0f).toNearestInt(),
                        last ? juce::Justification::centredRight : juce::Justification::centred);
        }
        g.setColour (cDim);
        g.drawText ("0", (int) left, 4, 40, 14, juce::Justification::centredLeft);

        for (int k = 0; k < nReg; ++k)
        {
            const float y0 = top + (float) k * regionH, cy = y0 + regionH * 0.5f, half = regionH * 0.5f - 8.0f;

            // amplitude grid: labels show the true level, so they move when the picture is zoomed
            g.setFont (font (11.0f));
            float lastY = -100.0f;
            const std::vector<float> levels = linear ? std::vector<float> { 4.0f, 2.0f, 1.0f, 0.5f, 0.25f }
                                                     : std::vector<float> { 12.0f, 9.0f, 6.0f, 3.0f, 0.0f, -6.0f, -12.0f, -18.0f, -24.0f, -36.0f, -48.0f };
            for (float lv : levels)
            {
                const float amp = linear ? lv : std::pow (10.0f, lv / 20.0f);
                if (amp * gain > ampMax * 1.0001f) continue;
                const float off = half * std::abs (signedPos (amp * gain, linear, hr));
                if (off < 6.0f || std::abs (off - lastY) < 15.0f) continue;
                lastY = off;
                for (int s = -1; s <= 1; s += 2)
                {
                    const float y = cy + (float) s * off;
                    g.setColour (juce::Colour (0xff1f1f20));
                    g.drawHorizontalLine ((int) y, left, right);
                    g.setColour (cDim);
                    g.drawText (linear ? juce::String (lv, 2) : (lv == 0.0f ? juce::String ("0") : lv > 0.0f ? "+" + juce::String ((int) lv) : juce::String ((int) lv)),
                                0, (int) y - 7, 36, 14, juce::Justification::centredRight);
                }
            }
            g.setColour (cDim);
            g.drawText (juce::String (juce::CharPointer_UTF8 (linear ? "0" : "-\xe2\x88\x9e")), 0, (int) cy - 7, 36, 14, juce::Justification::centredRight);

            for (auto& layer : regions[(size_t) k])
            {
                if (color) fillBands (g, layer.first, layer.second.getAlpha() > 0.99f ? 1.0f : 0.4f, cy, half, left, right, gain, linear);
                else       fillWave (g, layer.first, layer.second, cy, half, left, right, gain, linear);
            }

            g.setGradientFill (fadeGradient (juce::Colour (0xffd8e2ea).withAlpha (0.9f), left, right));   // the zero line fades like the wave
            g.fillRect (left, (float) (int) cy, right - left, 1.0f);
        }

        drawHeadButtons (g);
    }

    // headroom buttons: "+" at the top, "-" at the bottom, 3 dB per click, up to +12 dB above full scale
    juce::Rectangle<float> plusRect() const  { return { 3.0f, 3.0f, 17.0f, 15.0f }; }
    juce::Rectangle<float> minusRect() const { return { 3.0f, (float) getHeight() - 23.0f, 17.0f, 15.0f }; }
    int headIndex() const { return juce::jlimit (0, 4, juce::roundToInt (pHead->load())); }
    void stepHead (int d)
    {
        const int n = juce::jlimit (0, 4, headIndex() + d);
        if (auto* p = proc.apvts.getParameter ("headroom"))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 ((float) n));
            p->endChangeGesture();
        }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (plusRect().expanded (3.0f).contains (e.position))       stepHead (1);
        else if (minusRect().expanded (3.0f).contains (e.position)) stepHead (-1);

    }
    void drawHeadButtons (juce::Graphics& g) const
    {
        const int hi = headIndex();
        for (int k = 0; k < 2; ++k)
        {
            const bool plus = k == 0;
            const auto r = plus ? plusRect() : minusRect();
            const bool enabled = plus ? hi < 4 : hi > 0;
            g.setColour (juce::Colour (0xff4a4a4a).withAlpha (enabled ? 1.0f : 0.35f));
            g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
            g.setColour (cDim.withAlpha (enabled ? 1.0f : 0.4f));
            const auto c = r.getCentre();
            g.fillRect (c.x - 4.0f, c.y - 0.5f, 8.0f, 1.0f);
            if (plus) g.fillRect (c.x - 0.5f, c.y - 4.0f, 1.0f, 8.0f);
        }
    }

private:
    using Layer = std::pair<int, juce::Colour>;   // channel and colour

    // full colour for the first 55% of the width, then an eased fade to nothing at the right edge
    static juce::ColourGradient fadeGradient (juce::Colour colour, float x0, float x1)
    {
        juce::ColourGradient grad (colour, x0, 0.0f, colour.withAlpha (0.0f), x1, 0.0f, false);
        for (int k = 1; k < 12; ++k)
        {
            const float t = 0.55f + 0.45f * (float) k / 12.0f, u = (float) k / 12.0f;
            const float smooth = u * u * (3.0f - 2.0f * u);
            grad.addColour ((double) t, colour.withMultipliedAlpha (1.0f - smooth));
        }
        return grad;
    }

    // light [1 2 1] smoothing of the envelope, so the outline is calmer
    // Drawing copy of the columns. No smoothing: a blur lowers narrow peaks, and a clipped wave would stop looking clipped.
    void smoothColumns()
    {
        for (int c = 0; c < skop::numChans; ++c)
        {
            std::copy (mn[c], mn[c] + skop::numCols, smn[c]);
            std::copy (mx[c], mx[c] + skop::numCols, smx[c]);
        }
    }

    std::vector<std::vector<Layer>> layoutRegions() const
    {
        switch (juce::roundToInt (pChan->load()))
        {
            case 0:  return { { { skop::L, cAccent } } };
            case 1:  return { { { skop::R, cAccent.withAlpha (0.3f).interpolatedWith (juce::Colours::white, 0.12f) }, { skop::L, cAccent } } };
            case 2:  return { { { skop::L, cAccent } }, { { skop::R, cAccent } } };
            case 3:  return { { { skop::R, cAccent } } };
            default: return { { { skop::M, cAccent } }, { { skop::S, cTeal } } };
        }
    }

    std::vector<int> shownChannels() const
    {
        switch (juce::roundToInt (pChan->load()))
        {
            case 0:  return { skop::L };
            case 1:
            case 2:  return { skop::L, skop::R };
            case 3:  return { skop::R };
            default: return { skop::M, skop::S };
        }
    }

    // fractions of the width and their labels; the last one is the end of the window
    std::vector<std::pair<float, juce::String>> timeTicks (bool audio) const
    {
        std::vector<std::pair<float, juce::String>> t;
        if (audio)
        {
            const int ai = juce::jlimit (0, SkopProcessor::numAudioChoices - 1, juce::roundToInt (pAudio->load()));
            if (ai >= SkopProcessor::firstBarChoice)
                return barTicks (SkopProcessor::syncFractions[ai - SkopProcessor::firstBarChoice]);
            const double ms = SkopProcessor::audioMs[ai];
            for (int k = 1; k <= 4; ++k)
            {
                const double v = ms * k / 4.0;
                t.push_back ({ (float) k / 4.0f, (v == std::floor (v) ? juce::String ((int) v) : juce::String (v, 2)) + " ms" });
            }
        }
        else
        {
            return barTicks (SkopProcessor::syncFractions[juce::jlimit (0, 4, juce::roundToInt (pSync->load()))]);
        }
        return t;
    }

    static std::vector<std::pair<float, juce::String>> barTicks (double f)
    {
        std::vector<std::pair<float, juce::String>> t;
        if (f >= 2.0)
        {
            const int bars = (int) f;
            for (int k = 1; k <= bars; ++k)
                t.push_back ({ (float) k / (float) bars, juce::String (k) + (k == bars ? " bars" : "") });
        }
        else
        {
            const int den = (int) std::lround (4.0 / f);
            for (int k = 1; k <= 4; ++k)
                t.push_back ({ (float) k / 4.0f, juce::String (k) + "/" + juce::String (den) });
        }
        return t;
    }

    void fillWave (juce::Graphics& g, int c, juce::Colour colour, float cy, float half, float left, float right, float gain, bool linear) const
    {
        fillShape (g, smx[c], smn[c], colour, cy, half, left, right, gain, linear);
    }

    // Color view, "Layers": the outer edge is exactly the normal waveform (same scale, zoom and clipping), the colours inside show
    // what the sound is made of. Blue (below 150 Hz) reaches the edge, amber (mids) and white (highs) sit inside it,
    // each as large as the share of that band and everything above it. Where the highs dominate, the white fills the whole wave.
    void fillBands (juce::Graphics& g, int c, float alpha, float cy, float half, float left, float right, float gain, bool linear) const
    {
        static const juce::Colour cols[skop::numBands] = { juce::Colour (0xff2662ff), juce::Colour (0xffeca028), juce::Colour (0xfffafafa) };
        std::vector<float> up ((size_t) skop::numCols), dn ((size_t) skop::numCols);
        for (int b = 0; b < skop::numBands; ++b)
        {
            for (int i = 0; i < skop::numCols; ++i)
            {
                const float lo = bandEnv[skop::Lo][c][i], mi = bandEnv[skop::Mi][c][i], hi = bandEnv[skop::Hi][c][i];
                const float sum = lo + mi + hi;
                const float above = sum < 1.0e-6f ? (b == skop::Lo ? 1.0f : 0.0f)
                                                  : (b == skop::Lo ? 1.0f : b == skop::Mi ? (mi + hi) / sum : hi / sum);
                up[(size_t) i] = smx[c][i] * above;
                dn[(size_t) i] = smn[c][i] * above;
            }
            fillShape (g, up.data(), dn.data(), cols[b].withMultipliedAlpha (alpha), cy, half, left, right, gain, linear);
        }
    }

    void fillShape (juce::Graphics& g, const float* hiArr, const float* loArr, juce::Colour colour, float cy, float half, float left, float right, float gain, bool linear) const
    {
        // One min/max pair per half pixel (peaks are kept exactly, like a DAW waveform), so flat clipped tops stay flat.
        const int n = juce::jlimit (64, skop::numCols, (int) std::ceil ((right - left) * 2.0f));
        const float dx = (right - left) / (float) n;
        auto yOf = [&] (float v) { return cy - half * signedPos (v * gain, linear, 3.0f * (float) headIndex()); };

        std::vector<float> hi ((size_t) n), lo ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const int a = i * skop::numCols / n, b = juce::jmax (a + 1, (i + 1) * skop::numCols / n);
            float mxv = hiArr[a], mnv = loArr[a];
            for (int k = a + 1; k < b; ++k) { mxv = juce::jmax (mxv, hiArr[k]); mnv = juce::jmin (mnv, loArr[k]); }
            hi[(size_t) i] = mxv; lo[(size_t) i] = mnv;
        }
        // join neighbouring pixels so a fast wave fills solid instead of leaving gaps at the zero crossings
        { auto h = hi; auto l = lo;
          for (int i = 1; i < n; ++i) { hi[(size_t) i] = juce::jmax (hi[(size_t) i], h[(size_t) i - 1]); lo[(size_t) i] = juce::jmin (lo[(size_t) i], l[(size_t) i - 1]); } }

        juce::Path path;
        path.startNewSubPath (left, yOf (hi[0]));
        for (int i = 0; i < n; ++i)
        {
            path.lineTo (left + dx * (float) i, yOf (hi[(size_t) i]));
            path.lineTo (left + dx * (float) (i + 1), yOf (hi[(size_t) i]));
        }
        for (int i = n - 1; i >= 0; --i)
        {
            path.lineTo (left + dx * (float) (i + 1), yOf (lo[(size_t) i]));
            path.lineTo (left + dx * (float) i, yOf (lo[(size_t) i]));
        }
        path.closeSubPath();
        g.setGradientFill (fadeGradient (colour, left, right));
        g.fillPath (path);
    }

    // Color view: a calm envelope per band (instant attack, release by time: slow for the lows, fast for the highs), so the
    // colours do not flicker with the waves themselves; only the shares between the bands are taken from it
    void shapeBands()
    {
        double colSec;
        if (pMode->load() > 0.5f)
            colSec = proc.audioWindowMs (juce::roundToInt (pAudio->load())) * 0.001 / skop::numCols;
        else
            colSec = SkopProcessor::syncFractions[juce::jlimit (0, 4, juce::roundToInt (pSync->load()))] * proc.barQuarters.load() * 60.0
                     / juce::jmax (20.0, proc.hostBpm.load()) / skop::numCols;
        static const double tau[skop::numBands] = { 0.020, 0.006, 0.0015 };
        for (int b = 0; b < skop::numBands; ++b)
        {
            const float k = (float) (1.0 - std::exp (-colSec / tau[b]));
            for (int c = 0; c < skop::numChans; ++c)
            {
                float a = 0.0f;
                for (int i = 0; i < skop::numCols; ++i)
                {
                    const float e = bandPk[b][c][i];
                    a = e > a ? e : a + (e - a) * k;
                    bandEnv[b][c][i] = a;
                }
            }
        }
    }

    void timerCallback() override { refresh(); }

    SkopProcessor& proc;
    std::atomic<float> *pMode, *pSync, *pAudio, *pChan, *pZoom, *pAuto, *pScale, *pFreeze, *pHead, *pColor;
    float mn[skop::numChans][skop::numCols] {}, mx[skop::numChans][skop::numCols] {};
    float smn[skop::numChans][skop::numCols] {}, smx[skop::numChans][skop::numCols] {};   // smoothed copies for drawing
    float bandPk[skop::numBands][skop::numChans][skop::numCols] {}, bandEnv[skop::numBands][skop::numChans][skop::numCols] {};   // Color view
    int cursor = -1;
    float autoGain = 1.0f, peakHold = 0.0f, holdLeft = 0.0f;
};

// ---------------------------------------------------------------------------

// Row of outlined buttons, the chosen one lit in yellow (same look as Arkitekt's X1/X2/X4).
class SegmentedChoice : public juce::Component
{
public:
    SegmentedChoice (juce::RangedAudioParameter& p, juce::StringArray labelsIn)
        : labels (std::move (labelsIn)), att (p, [this] (float v) { index = juce::roundToInt (v); repaint(); })
    {
        att.sendInitialUpdate();
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int i = juce::jlimit (0, labels.size() - 1, (int) ((float) e.x / (float) juce::jmax (1, getWidth()) * (float) labels.size()));
        att.setValueAsCompleteGesture ((float) i);
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const float gap = 6.0f;
        const float w = (r.getWidth() - gap * (float) (labels.size() - 1)) / (float) labels.size();
        for (int i = 0; i < labels.size(); ++i)
        {
            const auto seg = juce::Rectangle<float> (r.getX() + (w + gap) * (float) i, r.getY(), w, r.getHeight());
            if (i == index) { g.setColour (cAccent); g.fillRoundedRectangle (seg, 4.0f); }
            else            { g.setColour (cLineBtn); g.drawRoundedRectangle (seg, 4.0f, 1.0f); }
            g.setColour (i == index ? juce::Colours::black : cText);
            g.setFont (font (13.0f, true));
            g.drawText (labels[i], seg.toNearestInt(), juce::Justification::centred);
        }
    }

private:
    juce::StringArray labels;
    int index = 0;
    juce::ParameterAttachment att;
};

// "< 1 Bar >": click the arrows (or use the wheel) to step, click the text for the full list.
class StepChoice : public juce::Component
{
public:
    explicit StepChoice (juce::RangedAudioParameter& p)
        : labels (dynamic_cast<juce::AudioParameterChoice&> (p).choices),
          att (p, [this] (float v) { index = juce::roundToInt (v); repaint(); })
    {
        att.sendInitialUpdate();
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.x < 28)                  step (-1);
        else if (e.x > getWidth() - 28) step (1);
        else
        {
            juce::PopupMenu m;
            for (int i = 0; i < labels.size(); ++i)
                m.addItem (i + 1, labels[i], true, i == index);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                             [this] (int r) { if (r > 0) att.setValueAsCompleteGesture ((float) (r - 1)); });
        }
    }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& d) override
    {
        if (d.deltaY != 0.0f) step (d.deltaY > 0.0f ? 1 : -1);
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (cLineBtn);
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
        g.setColour (cDim);
        const float cy = r.getCentreY();
        juce::Path a, b;
        a.startNewSubPath (17.0f, cy - 4.0f); a.lineTo (12.0f, cy); a.lineTo (17.0f, cy + 4.0f);
        b.startNewSubPath (r.getRight() - 17.0f, cy - 4.0f); b.lineTo (r.getRight() - 12.0f, cy); b.lineTo (r.getRight() - 17.0f, cy + 4.0f);
        g.strokePath (a, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.strokePath (b, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (cText);
        g.setFont (font (14.0f, true));
        g.drawText (labels[juce::jlimit (0, labels.size() - 1, index)], r.toNearestInt(), juce::Justification::centred);
    }

private:
    void step (int d)
    {
        att.setValueAsCompleteGesture ((float) juce::jlimit (0, labels.size() - 1, index + d));
    }

    juce::StringArray labels;
    int index = 0;
    juce::ParameterAttachment att;
};

// Magnifier + value: drag (or use the wheel) to zoom the picture, double-click for 0 dB.
class ZoomBox : public juce::Component, private juce::Timer
{
public:
    ZoomBox (juce::AudioProcessorValueTreeState& s, ScopeView& sv)
        : scope (sv), att (*s.getParameter ("zoom"), [this] (float v) { value = v; repaint(); })
    {
        pAuto = s.getRawParameterValue ("autoZoom");
        att.sendInitialUpdate();
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        startTimerHz (10);
    }

    // while Auto is on the zoom is not under manual control: the box ignores the mouse and just shows what Auto does
    bool locked() const { return pAuto->load() > 0.5f; }

    void mouseDown (const juce::MouseEvent&) override
    {
        if (locked()) return;
        startValue = value; dragging = true; att.beginGesture();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging) return;
        const float d = (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY()) * 0.15f;
        att.setValueAsPartOfGesture (juce::jlimit (0.0f, 36.0f, startValue + d));
    }
    void mouseUp (const juce::MouseEvent&) override { if (dragging) att.endGesture(); dragging = false; }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (! locked()) att.setValueAsCompleteGesture (0.0f); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& d) override
    {
        if (! locked())
            att.setValueAsCompleteGesture (juce::jlimit (0.0f, 36.0f, value + (d.deltaY > 0.0f ? 1.0f : -1.0f)));
    }
    juce::MouseCursor getMouseCursor() override
    {
        return locked() ? juce::MouseCursor::NormalCursor : juce::MouseCursor::UpDownResizeCursor;
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        const bool isAuto = pAuto->load() > 0.5f;
        g.setColour (cLineBtn);
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

        const float cy = r.getCentreY();
        g.setColour (cDim);
        g.drawEllipse (12.0f, cy - 7.0f, 9.0f, 9.0f, 1.5f);
        g.drawLine (20.0f, cy + 1.5f, 25.0f, cy + 6.0f, 1.6f);

        g.setColour (isAuto ? cDim : cText);
        g.setFont (font (14.0f, true));
        const float db = isAuto ? scope.autoGainDb() : value;
        g.drawText ((isAuto ? juce::String ("Auto ") : juce::String()) + juce::String (db, 1) + " dB",
                    r.toNearestInt().withTrimmedLeft (30), juce::Justification::centredLeft);
    }

private:
    void timerCallback() override
    {
        const bool a = pAuto->load() > 0.5f;
        if (a || a != wasAuto) repaint();     // follows Auto's gain, and redraws once when Auto is switched
        wasAuto = a;
    }

    bool wasAuto = false, dragging = false;
    ScopeView& scope;
    std::atomic<float>* pAuto = nullptr;
    float value = 0.0f, startValue = 0.0f;
    juce::ParameterAttachment att;
};

class LogoLink : public juce::Component
{
public:
    LogoLink() { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mouseWasClicked() && contains (e.getPosition()))
            juce::URL ("https://loopcult.com").launchInDefaultBrowser();
    }
};

// ---------------------------------------------------------------------------

SkopEditor::SkopEditor (SkopProcessor& p)
    : AudioProcessorEditor (&p), proc (p), look (std::make_unique<SkopLook>())
{
    setLookAndFeel (look.get());
    logo = juce::ImageCache::getFromMemory (BinaryData::logo_png, BinaryData::logo_pngSize);

    scope = std::make_unique<ScopeView> (proc);
    addAndMakeVisible (*scope);
    logoLink = std::make_unique<LogoLink>();
    addAndMakeVisible (*logoLink);

    auto& st = proc.apvts;
    stepSync  = std::make_unique<StepChoice> (*st.getParameter ("syncLen"));
    stepAudio = std::make_unique<StepChoice> (*st.getParameter ("audioLen"));
    addAndMakeVisible (*stepSync);
    addAndMakeVisible (*stepAudio);
    modeSel  = std::make_unique<SegmentedChoice> (*st.getParameter ("mode"), juce::StringArray { "Sync", "Audio" });
    chanSel  = std::make_unique<SegmentedChoice> (*st.getParameter ("channels"), juce::StringArray { "Left", "Both", "Split", "Right", "M/S" });
    scaleSel = std::make_unique<SegmentedChoice> (*st.getParameter ("scale"), juce::StringArray { "dB", "Lin" });
    zoomBox  = std::make_unique<ZoomBox> (st, *scope);
    addAndMakeVisible (*modeSel);
    addAndMakeVisible (*chanSel);
    addAndMakeVisible (*scaleSel);
    addAndMakeVisible (*zoomBox);

    autoBtn.setButtonText ("Auto");
    freezeBtn.setButtonText ("Freeze");
    colorBtn.setButtonText ("Color");
    colorBtn.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    addAndMakeVisible (colorBtn);
    colorAtt = std::make_unique<ButtonAtt> (st, "color", colorBtn);
    autoBtn.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    freezeBtn.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    addAndMakeVisible (autoBtn);
    addAndMakeVisible (freezeBtn);
    autoAtt = std::make_unique<ButtonAtt> (st, "autoZoom", autoBtn);
    freezeAtt = std::make_unique<ButtonAtt> (st, "freeze", freezeBtn);

    // the window selector follows the mode: bars in Sync, milliseconds in Audio
    modeAtt = std::make_unique<juce::ParameterAttachment> (*st.getParameter ("mode"), [this] (float v)
    {
        stepSync->setVisible (v < 0.5f);
        stepAudio->setVisible (v >= 0.5f);
    });
    modeAtt->sendInitialUpdate();

    const int startW = juce::jlimit (430, 1720, proc.editorWidth.load());   // read before resized() can overwrite it
    setResizable (true, false);
    corner = std::make_unique<juce::ResizableCornerComponent> (this, getConstrainer());
    addAndMakeVisible (*corner);
    setResizeLimits (430, 210, 1720, 840);
    getConstrainer()->setFixedAspectRatio ((double) W / (double) H);
    setSize (startW, juce::roundToInt ((float) startW * (float) H / (float) W));
}

SkopEditor::~SkopEditor()
{
    setLookAndFeel (nullptr);
}

void SkopEditor::refreshForTest() { scope->refresh(); }

void SkopEditor::resized()
{
    if (corner != nullptr)
        corner->setBounds (getWidth() - 12, getHeight() - 12, 12, 12);

    const int margin = 8, barH = 30, barY = H - margin - barH;
    scope->setBounds (margin, headerH + margin, W - 2 * margin, barY - 6 - (headerH + margin));

    stepSync->setBounds (margin, barY, 120, barH);
    stepAudio->setBounds (margin, barY, 120, barH);
    modeSel->setBounds (134, barY, 100, barH);
    zoomBox->setBounds (240, barY, 100, barH);
    autoBtn.setBounds (346, barY, 48, barH);
    chanSel->setBounds (400, barY, 240, barH);
    scaleSel->setBounds (646, barY, 66, barH);
    colorBtn.setBounds (718, barY, 62, barH);
    freezeBtn.setBounds (786, barY, 66, barH);
    logoLink->setBounds (8, 3, 38, 32);

    if (getWidth() > 0)
        proc.editorWidth = getWidth();
    const auto scaleT = juce::AffineTransform::scale ((float) getWidth() / (float) W);
    for (auto* c : std::vector<juce::Component*> { scope.get(), stepSync.get(), stepAudio.get(), modeSel.get(), zoomBox.get(), &autoBtn,
                                                  chanSel.get(), scaleSel.get(), &colorBtn, &freezeBtn, logoLink.get() })
        c->setTransform (scaleT);
}

void SkopEditor::paint (juce::Graphics& g)
{
    g.fillAll (cBg);
    g.addTransform (juce::AffineTransform::scale ((float) getWidth() / (float) W));

    g.setColour (cHeader);
    g.fillRect (0, 0, W, headerH);
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRect (0, headerH, W, 2);

    if (logo.isValid())
    {
        g.setColour (juce::Colours::white);
        g.drawImage (logo, juce::Rectangle<float> (12.0f, 9.0f, 28.0f, 20.0f), juce::RectanglePlacement::centred, true);
    }
    g.setColour (cText);
    g.setFont (font (19.0f, true));
    g.drawText ("Skop", 48, 0, 200, headerH, juce::Justification::centredLeft);
}
