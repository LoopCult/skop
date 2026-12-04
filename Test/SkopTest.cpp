#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>

static void setParam (SkopProcessor& p, const char* id, float real)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (real));
}

static void run (SkopProcessor& p, juce::AudioBuffer<float>& buf, int total, const std::function<float (long)>& gen)
{
    juce::MidiBuffer midi;
    const int bs = buf.getNumSamples();
    long t = 0;
    for (int done = 0; done < total; done += bs)
    {
        for (int i = 0; i < bs; ++i, ++t) { buf.setSample (0, i, gen (t)); buf.setSample (1, i, gen (t)); }
        p.processBlock (buf, midi);
    }
}

static int fails = 0;
static void check (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); if (! ok) ++fails; }

static int snapshot (const juce::File& file, int width)
{
    auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap;     // heap: the scope buffers are too big for the 1 MB Windows stack
    // LOOP=file.wav (and BPM=170): the picture is made from a real loop played in time with a host at that tempo
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    juce::AudioBuffer<float> loop; double loopSr = 48000.0;
    struct Head : juce::AudioPlayHead
    {
        double bpm = 120.0, ppq = 0.0;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo i; i.setBpm (bpm); i.setPpqPosition (ppq); i.setIsPlaying (true);
            i.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
            return i;
        }
    } head;
    if (auto* lp = std::getenv ("LOOP"))
        if (std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (juce::File (lp))); rd != nullptr)
        {
            loopSr = rd->sampleRate;
            loop.setSize (2, (int) rd->lengthInSamples);
            rd->read (&loop, 0, (int) rd->lengthInSamples, 0, true, true);
            if (rd->numChannels < 2) loop.copyFrom (1, 0, loop, 0, 0, loop.getNumSamples());
        }
    if (auto* b = std::getenv ("BPM")) head.bpm = std::atof (b);
    p.prepareToPlay (loopSr, 512);
    juce::AudioBuffer<float> buf (2, 512);
    auto applyEnv = [&]
    {
        if (auto* h = std::getenv ("HEAD")) setParam (p, "headroom", (float) std::atoi (h));
        if (auto* au = std::getenv ("AUDIO")) { setParam (p, "mode", 1.0f); setParam (p, "audioLen", (float) std::atoi (au)); }
        if (auto* sy = std::getenv ("SYNC")) setParam (p, "syncLen", (float) std::atoi (sy));
        if (auto* z = std::getenv ("ZOOM")) setParam (p, "zoom", (float) std::atof (z));
        if (auto* c = std::getenv ("CH")) setParam (p, "channels", (float) std::atoi (c));       // 0 Left, 1 Both, 2 Split, 3 Right, 4 M/S
        if (auto* sc = std::getenv ("SCALE")) setParam (p, "scale", (float) std::atoi (sc));      // 0 dB, 1 Lin
        if (std::getenv ("AUTOZOOM")) setParam (p, "autoZoom", 1.0f);
        if (std::getenv ("COLOR")) setParam (p, "color", 1.0f);
    };
    if (loop.getNumSamples() > 0) applyEnv();
    if (loop.getNumSamples() > 0 && std::getenv ("FRAMES") == nullptr)
    {
        p.setPlayHead (&head);
        const int total = loop.getNumSamples() / 512 * 512;
        juce::MidiBuffer midi;
        for (int pos = 0; pos < total; pos += 512)
        {
            for (int ch = 0; ch < 2; ++ch) buf.copyFrom (ch, 0, loop, ch, pos, 512);
            head.ppq = (double) pos / loopSr * head.bpm / 60.0;
            p.processBlock (buf, midi);
        }
    }
    else
    // a bass hit every beat: decaying 55 Hz with a bit of harmonic drive
    run (p, buf, 96000, [] (long t)
    {
        const double sec = (double) t / 48000.0, beat = std::fmod (sec, 0.5);
        const double env = std::exp (-beat * 5.0);
        const double x = std::sin (2.0 * juce::MathConstants<double>::pi * 55.0 * sec);
        if (std::getenv ("SWEEP")) { const double ph = 2.0 * juce::MathConstants<double>::pi * (55.0 * beat + (250.0 / 25.0) * (1.0 - std::exp (-25.0 * beat))); return (float) juce::jlimit (-0.8, 0.8, 4.0 * env * std::sin (ph)); }
        if (std::getenv ("CLIP")) return (float) juce::jlimit (-0.8, 0.8, 4.0 * env * x);   // hard-clipped kick
        return (float) (0.9 * env * std::tanh (2.2 * x));
    });
    applyEnv();
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    ed->setVisible (true);
    if (width > 0) ed->setSize (width, juce::roundToInt ((float) width * 420.0f / 860.0f));
    // FRAMES=dir (with LOOP, BPM, FPS, COLOR_AT=seconds): plays the loop and writes one picture per video frame
    if (auto* fd = std::getenv ("FRAMES"); fd != nullptr && loop.getNumSamples() > 0)
    {
        const int fps = std::getenv ("FPS") ? std::atoi (std::getenv ("FPS")) : 30;
        const double colorAt = std::getenv ("COLOR_AT") ? std::atof (std::getenv ("COLOR_AT")) : -1.0;
        const long total = loop.getNumSamples() / 512 * 512;
        const long nFrames = (long) ((double) total / loopSr * fps);
        p.setPlayHead (&head);
        juce::MidiBuffer midi;
        long pos = 0;
        juce::File dir (fd); dir.createDirectory();
        for (long k = 0; k < nFrames; ++k)
        {
            const long target = (long) ((double) k * loopSr / fps);
            for (; pos <= target && pos < total; pos += 512)
            {
                for (int ch = 0; ch < 2; ++ch) buf.copyFrom (ch, 0, loop, ch, (int) pos, 512);
                head.ppq = (double) pos / loopSr * head.bpm / 60.0;
                p.processBlock (buf, midi);
            }
            if (colorAt >= 0.0 && (double) k / fps >= colorAt) setParam (p, "color", 1.0f);
            static_cast<SkopEditor*> (ed.get())->refreshForTest();
            auto frame = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
            juce::FileOutputStream fo (dir.getChildFile (juce::String::formatted ("f%05ld.png", k)));
            fo.setPosition (0); fo.truncate();
            juce::PNGImageFormat().writeImageToStream (frame, fo);
        }
        std::printf ("frames: %ld written to %s\n", nFrames, fd);
        ed.reset();
        return 0;
    }
    static_cast<SkopEditor*> (ed.get())->refreshForTest();
    auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
    juce::FileOutputStream os (file);
    os.setPosition (0); os.truncate();
    const bool ok = os.openedOk() && juce::PNGImageFormat().writeImageToStream (img, os);
    std::printf ("snapshot %s: %s (%d x %d)\n", file.getFullPathName().toRawUTF8(), ok ? "written" : "FAILED", img.getWidth(), img.getHeight());
    ed.reset();
    return ok ? 0 : 1;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc > 2 && juce::String (argv[1]) == "--snapshot")
        return snapshot (juce::File (argv[2]), argc > 3 ? juce::String (argv[3]).getIntValue() : 0);

    const double sr = 48000.0;
    const int bs = 512;

    // 1. the audio passes through untouched
    {
        auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap; p.prepareToPlay (sr, bs);
        juce::AudioBuffer<float> buf (2, bs); juce::MidiBuffer midi;
        for (int i = 0; i < bs; ++i) { buf.setSample (0, i, 0.3f * std::sin ((float) i * 0.1f)); buf.setSample (1, i, -0.2f); }
        auto copy = buf;
        p.processBlock (buf, midi);
        float diff = 0.0f;
        for (int c = 0; c < 2; ++c) for (int i = 0; i < bs; ++i) diff = juce::jmax (diff, std::abs (buf.getSample (c, i) - copy.getSample (c, i)));
        check (diff == 0.0f, "pass-through is bit exact");
    }

    // 2. Sync: 1 s of silence, then 1 s of constant 0.8, over a 1 bar window (2 s at 120 bpm)
    {
        auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap; p.prepareToPlay (sr, bs);
        juce::AudioBuffer<float> buf (2, bs);
        run (p, buf, 96000, [] (long t) { return t < 48000 ? 0.0f : 0.8f; });
        float firstHalf = 0.0f, secondMin = 1.0f;
        for (int i = 10; i < 950; ++i) firstHalf = juce::jmax (firstHalf, std::abs (p.data.colMax[0][i].load()), std::abs (p.data.colMin[0][i].load()));
        for (int i = 980; i < 1900; ++i) secondMin = juce::jmin (secondMin, p.data.colMax[0][i].load());
        check (firstHalf < 0.001f, "sync: first half of the bar is silent");
        check (secondMin > 0.75f, "sync: second half of the bar carries the signal");
        check (std::abs (p.data.colMax[2][1500].load() - 0.8f) < 0.001f && std::abs (p.data.colMin[3][1500].load()) < 0.001f, "mid carries the signal, side is empty for mono");
    }

    // 3. Sync window length: a 4-bar window leaves the 1 s of signal in the first quarter of the first bar
    {
        auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap; p.prepareToPlay (sr, bs);
        setParam (p, "syncLen", 4);
        juce::AudioBuffer<float> buf (2, bs);
        run (p, buf, 192000, [] (long t) { return t < 48000 ? 0.5f : 0.0f; });   // window = 8 s, columns of ~4.2 ms
        float a = p.data.colMax[0][100].load(), b = p.data.colMax[0][400].load();
        check (a > 0.49f && b < 0.01f, "sync: 4 bars window maps time correctly");
    }

    // 4. Audio mode: a 100 Hz sine shows from a rising zero crossing, whatever the read position is
    {
        auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap; p.prepareToPlay (sr, bs);
        juce::AudioBuffer<float> buf (2, bs);
        float phases[3];
        for (int k = 0; k < 3; ++k)
        {
            run (p, buf, 48000 + k * 4096 + 777, [] (long t) { return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 100.0 * (double) t / 48000.0); });
            static float mn[skop::numChans][skop::numCols], mx[skop::numChans][skop::numCols];
            skop::buildAudioColumns (p.data, 50.0, 2, mn, mx);
            phases[k] = mx[0][2];
            check (std::abs (mx[0][2]) < 0.12f && mx[0][2] > -0.01f, "audio: window starts at a rising zero crossing");
            float peak = 0.0f; for (int i = 0; i < skop::numCols; ++i) peak = juce::jmax (peak, mx[0][i]);
            check (std::abs (peak - 0.5f) < 0.01f, "audio: peak level is right");
        }
        check (std::abs (phases[0] - phases[1]) < 0.06f && std::abs (phases[1] - phases[2]) < 0.06f, "audio: picture stays put between frames");
    }

    // 4b. Audio mode with bar windows: 1 Bar at 120 bpm = 2000 ms, default choice, 4 Bars = 8000 ms
    {
        auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap; p.prepareToPlay (sr, bs);
        juce::AudioBuffer<float> buf (2, bs);
        run (p, buf, 48000 * 12, [] (long t) { return t % 96000 < 4800 ? 0.6f : 0.0f; });   // 100 ms pulse every 2 s
        check (std::abs (p.audioWindowMs (8) - 2000.0) < 1.0 && std::abs (p.audioWindowMs (10) - 8000.0) < 1.0, "audio: bar windows follow tempo");
        check (std::abs (p.apvts.getRawParameterValue ("audioLen")->load() - 8.0f) < 0.01f, "audio: default window is 1 bar");
        static float mn[skop::numChans][skop::numCols], mx[skop::numChans][skop::numCols];
        skop::buildAudioColumns (p.data, p.audioWindowMs (10), 2, mn, mx);
        int pulses = 0; bool prev = false;
        for (int i = 0; i < skop::numCols; ++i) { const bool on = mx[0][i] > 0.5f; if (on && !prev) ++pulses; prev = on; }
        check (pulses >= 1, "audio: 4 bars window starts at the latest pulse");
    }

    // 4d. Audio mode, short window, no host timeline: a hit every 0.5 s always shows at the left edge, wherever we read
    {
        auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap; p.prepareToPlay (sr, bs);
        juce::AudioBuffer<float> buf (2, bs);
        static float mn[skop::numChans][skop::numCols], mx[skop::numChans][skop::numCols];
        int ok = 0, n = 0;
        for (int k = 0; k < 6; ++k)
        {
            run (p, buf, 48000 + k * 5120 + 300, [] (long t)
            {
                const double ph = std::fmod ((double) t / 48000.0, 0.5);
                return (float) (0.8 * std::exp (-ph * 20.0) * std::sin (2.0 * juce::MathConstants<double>::pi * 60.0 * ph));
            });
            skop::buildAudioColumns (p.data, 100.0, 2, mn, mx);
            ++n;
            if (mx[0][3] > 0.05f || mn[0][3] < -0.05f) ++ok;
        }
        check (ok == n, "audio: 100 ms window holds the latest hit at the left edge");
    }

    // 5. the editor builds and draws in every mode
    {
        auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap; p.prepareToPlay (sr, bs);
        juce::AudioBuffer<float> buf (2, bs);
        run (p, buf, 48000, [] (long t) { return 0.4f * (float) std::sin ((double) t * 0.05); });
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        ed->setVisible (true);
        bool ok = true;
        for (int mode = 0; mode < 2; ++mode)
            for (int ch = 0; ch < 5; ++ch)
                for (int sc = 0; sc < 2; ++sc)
                {
                    setParam (p, "mode", (float) mode); setParam (p, "channels", (float) ch); setParam (p, "scale", (float) sc);
                    static_cast<SkopEditor*> (ed.get())->refreshForTest();
                    auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
                    ok = ok && img.isValid();
                }
        check (ok, "editor renders in all modes, channel layouts and scales");
    }


    // 5. Color view: the three bands (150 Hz and 2.5 kHz crossovers) and that nothing is done while Color is off
    {
        const double fq[3] = { 60.0, 800.0, 8000.0 };
        for (int k = 0; k < 3; ++k)
        {
            auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap; p.prepareToPlay (sr, bs);
            juce::AudioBuffer<float> buf (2, bs);
            setParam (p, "color", 1.0f);
            run (p, buf, 48000, [fq, k] (long t) { return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * fq[k] * (double) t / 48000.0); });
            float peak[3] = { 0, 0, 0 };
            for (int b = 0; b < 3; ++b)
                for (int i = 0; i < skop::numCols; ++i) peak[b] = juce::jmax (peak[b], p.data.bandPeak[b][skop::L][i].load());
            const char* name[3] = { "60 Hz lands in the low band", "800 Hz lands in the mid band", "8 kHz lands in the high band" };
            check (peak[k] > 0.4f && peak[(k + 1) % 3] < 0.1f * peak[k] + 0.02f && peak[(k + 2) % 3] < 0.1f * peak[k] + 0.02f, name[k]);

            static float mn[skop::numChans][skop::numCols], mx[skop::numChans][skop::numCols];
            static float bp[skop::numBands][skop::numChans][skop::numCols];
            setParam (p, "mode", 1.0f);
            skop::buildAudioColumns (p.data, 50.0, 2, mn, mx, 0.0, bp);
            float apk = 0.0f; for (int i = 0; i < skop::numCols; ++i) apk = juce::jmax (apk, bp[k][skop::L][i]);
            check (std::abs (apk - peak[k]) < 0.1f, "audio mode: same band peaks as sync mode");
        }
        auto pHeap = std::make_unique<SkopProcessor>(); auto& p = *pHeap; p.prepareToPlay (sr, bs);
        juce::AudioBuffer<float> buf (2, bs);
        run (p, buf, 24000, [] (long t) { return 0.5f * (float) std::sin ((double) t * 0.1); });
        float any = 0.0f;
        for (int b = 0; b < 3; ++b) for (int i = 0; i < skop::numCols; ++i) any = juce::jmax (any, p.data.bandPeak[b][skop::L][i].load());
        check (any == 0.0f, "color off: bands are not computed");
    }

    std::printf (fails == 0 ? "ALL OK\n" : "FAILURES: %d\n", fails);
    return fails == 0 ? 0 : 1;
}
