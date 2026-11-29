// Offline checks for the built-in processors.
#include "fx/BuiltinProcessors.h"
#include "fx/BuiltinEditors.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>

using namespace vm;
static int failures = 0;
static void check (bool ok, const char* what, double v)
{
    std::printf ("%s  %-52s %.3f\n", ok ? "PASS" : "FAIL", what, v);
    if (! ok) ++failures;
}

static void setParam (BuiltinProcessor& p, const char* id, float v)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

static double runSine (juce::AudioProcessor& p, float freq, float amp, double sr, int seconds, double* outPeak, double* outRmsTail)
{
    const int bs = 256, total = (int) sr * seconds;
    juce::AudioBuffer<float> buf (2, bs);
    juce::MidiBuffer midi;
    double peak = 0, sum = 0; int nTail = 0; double phase = 0;
    for (int done = 0; done < total; done += bs)
    {
        for (int i = 0; i < bs; ++i)
        {
            const float v = amp * (float) std::sin (phase);
            phase += juce::MathConstants<double>::twoPi * freq / sr;
            buf.setSample (0, i, v); buf.setSample (1, i, v);
        }
        p.processBlock (buf, midi);
        for (int i = 0; i < bs; ++i)
        {
            const double v = buf.getSample (0, i);
            peak = std::max (peak, std::abs (v));
            if (done > total / 2) { sum += v * v; ++nTail; }
        }
    }
    *outPeak = peak;
    *outRmsTail = std::sqrt (sum / std::max (1, nTail));
    return peak;
}

static void writePng (juce::Component& c, const juce::File& f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
    f.deleteFile();
    juce::FileOutputStream os (f);
    juce::PNGImageFormat().writeImageToStream (img, os);
}

// Opens the processor's editor, streams `gen` through the processor for ~1.5 s
// while the UI runs, then saves a screenshot.
template <typename Gen>
static void snapshotLive (BuiltinProcessor& p, const juce::File& f, Gen&& gen, int blocks = 70)
{
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    juce::AudioBuffer<float> buf (2, 1024);
    juce::MidiBuffer midi;
    for (int block = 0; block < blocks; ++block)
    {
        for (int i = 0; i < buf.getNumSamples(); ++i)
        {
            const float v = gen();
            buf.setSample (0, i, v); buf.setSample (1, i, v);
        }
        p.processBlock (buf, midi);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (21);
    }
    writePng (*ed, f);
    p.editorBeingDeleted (ed.get());
}

//==============================================================================
// Noise suppression helpers
using Signal = std::vector<float>;

static Signal pinkNoise (int n, float rmsDb, int seed)
{
    juce::Random rng (seed);
    Signal s ((size_t) n);
    float b0 = 0, b1 = 0, b2 = 0;
    double sum = 0;
    for (auto& v : s)
    {
        const float w = rng.nextFloat() * 2.0f - 1.0f;
        b0 = 0.99765f * b0 + w * 0.0990460f;
        b1 = 0.96300f * b1 + w * 0.2965164f;
        b2 = 0.57000f * b2 + w * 1.0526913f;
        v = b0 + b1 + b2 + w * 0.1848f;
        sum += (double) v * v;
    }
    const float g = dbToGain (rmsDb) / (float) std::sqrt (sum / n);
    for (auto& v : s) v *= g;
    return s;
}

// Real speech: the ALSA test recordings ("Front Center", ...), if installed.
static Signal loadSpeech()
{
    Signal s;
    juce::WavAudioFormat wav;
    for (auto name : { "Front_Center", "Front_Left", "Front_Right", "Rear_Center", "Rear_Left", "Rear_Right" })
    {
        juce::File f ("/usr/share/sounds/alsa/" + juce::String (name) + ".wav");
        std::unique_ptr<juce::AudioFormatReader> r (f.existsAsFile() ? wav.createReaderFor (f.createInputStream().release(), true) : nullptr);
        if (r == nullptr || r->sampleRate != 48000.0) continue;
        juce::AudioBuffer<float> b (1, (int) r->lengthInSamples);
        r->read (&b, 0, b.getNumSamples(), 0, true, false);
        s.insert (s.end(), b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples());
        s.insert (s.end(), 48000 * 4 / 10, 0.0f); // 400 ms pause
    }
    return s;
}

static Signal resampleTo (const Signal& in, double fromSr, double toSr)
{
    juce::LagrangeInterpolator li;
    Signal out ((size_t) (in.size() * toSr / fromSr) - 8);
    li.process (fromSr / toSr, in.data(), out.data(), (int) out.size());
    return out;
}

struct StereoOut { Signal l, r; float maxVad = 0.0f; };

// Streams (l, r) through p in blocks whose sizes come from nextBlock().
template <typename BlockFn>
static StereoOut runStream (NoiseSuppressorProcessor& p, const Signal& l, const Signal& r, BlockFn&& nextBlock)
{
    StereoOut o { l, r };
    juce::MidiBuffer midi;
    for (size_t pos = 0; pos < l.size();)
    {
        const int n = (int) std::min<size_t> ((size_t) nextBlock(), l.size() - pos);
        float* chans[2] = { o.l.data() + pos, o.r.data() + pos };
        juce::AudioBuffer<float> buf (chans, 2, n);
        p.processBlock (buf, midi);
        o.maxVad = std::max (o.maxVad, p.voiceProbability.load());
        pos += (size_t) n;
    }
    return o;
}

static double rmsDb (const Signal& s, size_t from, size_t to)
{
    double sum = 0;
    to = std::min (to, s.size());
    for (size_t i = from; i < to; ++i) sum += (double) s[i] * s[i];
    return 10.0 * std::log10 (std::max (1.0e-20, sum / (double) std::max<size_t> (1, to - from)));
}

static int bestLag (const Signal& ref, const Signal& out, int lo, int hi)
{
    int best = lo; double bestC = -1e30;
    for (int lag = lo; lag <= hi; ++lag)
    {
        double c = 0;
        for (size_t i = 0; i + (size_t) lag < out.size() && i < ref.size(); ++i) c += (double) ref[i] * out[i + (size_t) lag];
        if (c > bestC) { bestC = c; best = lag; }
    }
    return best;
}

static void noiseSuppressionChecks()
{
    const double sr = 48000.0;
    const int L = NoiseSuppressorProcessor::latency48;
    auto fixed = [] (int bs) { return [bs] { return bs; }; };

    {   // dry path (reduction 0 %) is the input delayed by exactly the latency, for any block sizes
        NoiseSuppressorProcessor p; p.prepareToPlay (sr, 256); setParam (p, "amount", 0.0f);
        const auto x = pinkNoise (48000, -20.0f, 3);
        juce::Random rng (11);
        const auto o = runStream (p, x, x, [&] { return 1 + rng.nextInt (1500); });
        double err = 0;
        for (size_t i = (size_t) L; i < x.size(); ++i) err = std::max (err, (double) std::abs (o.l[i] - x[i - (size_t) L]));
        check (err == 0.0 && p.getLatencySamples() == L, "RNNoise dry path = input delayed 1440 samples (max err)", err);
    }
    {   // block size does not change the result
        NoiseSuppressorProcessor a, b; a.prepareToPlay (sr, 256); b.prepareToPlay (sr, 256);
        const auto x = pinkNoise (48000, -25.0f, 4);
        juce::Random rng (12);
        const auto oa = runStream (a, x, x, fixed (256));
        const auto ob = runStream (b, x, x, [&] { return 1 + rng.nextInt (3000); });
        double d = 0;
        for (size_t i = 0; i < x.size(); ++i) d = std::max (d, (double) std::abs (oa.l[i] - ob.l[i]));
        check (d == 0.0, "RNNoise output independent of block size (max diff)", d);
    }
    {   // stationary noise is removed
        NoiseSuppressorProcessor p; p.prepareToPlay (sr, 256);
        const auto x = pinkNoise (3 * 48000, -30.0f, 5);
        const auto o = runStream (p, x, x, fixed (256));
        const double red = rmsDb (x, 48000, x.size()) - rmsDb (o.l, 48000, x.size());
        check (red > 15.0, "RNNoise removes pink noise (dB reduction)", red);
        check (o.l == o.r, "RNNoise mono source: both sides identical", 0.0);
    }

    const auto speech = loadSpeech();
    if (speech.empty())
    {
        std::printf ("SKIP  speech checks (no /usr/share/sounds/alsa/*.wav)\n");
        return;
    }
    const auto noise = pinkNoise ((int) speech.size(), -38.0f, 6);
    Signal noisy (speech.size());
    for (size_t i = 0; i < speech.size(); ++i) noisy[i] = speech[i] + noise[i];

    // speech activity per 10 ms frame (from the clean recording), skipping the first second
    std::vector<bool> talking (speech.size() / 480, false);
    for (size_t f = 0; f < talking.size(); ++f) talking[f] = rmsDb (speech, f * 480, f * 480 + 480) > -45.0;
    auto segmentDb = [&] (const Signal& s, bool wantTalking, int lag)
    {
        double sum = 0; size_t cnt = 0;
        for (size_t f = 100; f < talking.size(); ++f)
        {
            // only frames whose neighbours agree (away from word edges)
            const bool same = talking[f] == wantTalking && talking[f - 1] == wantTalking && (f + 1 >= talking.size() || talking[f + 1] == wantTalking);
            if (! same) continue;
            for (size_t i = f * 480; i < f * 480 + 480 && i + (size_t) lag < s.size(); ++i) { sum += (double) s[i + (size_t) lag] * s[i + (size_t) lag]; ++cnt; }
        }
        return 10.0 * std::log10 (std::max (1.0e-20, sum / (double) std::max<size_t> (1, cnt)));
    };

    {   // speech + noise
        NoiseSuppressorProcessor p; p.prepareToPlay (sr, 256);
        const auto o = runStream (p, noisy, noisy, fixed (256));
        const double pauseRed = segmentDb (noisy, false, 0) - segmentDb (o.l, false, L);
        const double speechLoss = segmentDb (noisy, true, 0) - segmentDb (o.l, true, L);
        check (pauseRed > 20.0, "RNNoise: noise between words reduced (dB)", pauseRed);
        check (speechLoss < 3.0, "RNNoise: speech level kept (dB lost)", speechLoss);
        check (o.maxVad > 0.9f, "RNNoise: voice detected (max probability)", o.maxVad);
        const int lag = bestLag (speech, o.l, L - 200, L + 200);
        check (lag == L, "RNNoise: denoised speech aligned with the dry path (lag)", lag);
    }
    {   // voice gate: silent between words, open while talking
        NoiseSuppressorProcessor p; p.prepareToPlay (sr, 256);
        setParam (p, "gate", 50.0f); setParam (p, "hold", 100.0f);
        const auto o = runStream (p, noisy, noisy, fixed (256));
        // the long pauses after each word: skip the hold time, measure the rest
        double worst = -200.0;
        for (size_t f = 100; f + 30 < talking.size(); ++f)
        {
            bool quiet = true;
            for (size_t k = f - 30; k <= f + 30; ++k) quiet = quiet && ! talking[k];
            if (quiet) worst = std::max (worst, rmsDb (o.l, f * 480 + (size_t) L, f * 480 + 480 + (size_t) L));
        }
        check (worst < -90.0, "RNNoise gate: silent in pauses (worst frame dBFS)", worst);
        const double speechLoss = segmentDb (noisy, true, 0) - segmentDb (o.l, true, L);
        check (speechLoss < 3.0, "RNNoise gate: speech passes (dB lost)", speechLoss);
    }
    {   // stereo: voice on the left, noise only on the right
        NoiseSuppressorProcessor p; p.prepareToPlay (sr, 256);
        const auto o = runStream (p, noisy, noise, fixed (480));
        const double rRed = rmsDb (noise, 48000, noise.size()) - rmsDb (o.r, 48000, noise.size());
        const double lLoss = segmentDb (noisy, true, 0) - segmentDb (o.l, true, L);
        check (rRed > 15.0 && lLoss < 3.0, "RNNoise stereo: sides processed independently (R dB red.)", rRed);
    }
    {   // 44.1 kHz: resampled around the model
        const double sr2 = 44100.0;
        NoiseSuppressorProcessor p; p.prepareToPlay (sr2, 256);
        const auto x = resampleTo (noisy, sr, sr2), clean = resampleTo (speech, sr, sr2);
        juce::Random rng (13);
        const auto o = runStream (p, x, x, [&] { return 1 + rng.nextInt (1024); });
        const int lat = p.getLatencySamples();
        const int lag = bestLag (clean, o.l, lat - 200, lat + 200);
        check (std::abs (lag - lat) <= 3, "RNNoise @44.1k: latency as reported (lag - reported)", lag - lat);
        // compare with the 48 kHz reference result: same speech level, noise removed
        double inSpeech = 0, outSpeech = 0, inPause = 0, outPause = 0; size_t ns = 0, np = 0;
        for (size_t f = 100; f < talking.size(); ++f)
        {
            const size_t a = (size_t) (f * 480 * sr2 / sr), b = (size_t) ((f + 1) * 480 * sr2 / sr);
            for (size_t i = a; i < b && i + (size_t) lag < o.l.size(); ++i)
            {
                const double vi = x[i], vo = o.l[i + (size_t) lag];
                if (talking[f]) { inSpeech += vi * vi; outSpeech += vo * vo; ++ns; }
                else            { inPause += vi * vi;  outPause += vo * vo;  ++np; }
            }
        }
        const double speechLoss = 10.0 * std::log10 (inSpeech / std::max (1e-20, outSpeech));
        const double pauseRed = 10.0 * std::log10 (inPause / std::max (1e-20, outPause));
        check (speechLoss < 3.0 && pauseRed > 15.0, "RNNoise @44.1k: noise removed, speech kept (dB red.)", pauseRed);
        bool finite = true;
        for (float v : o.l) finite = finite && std::isfinite (v);
        check (finite, "RNNoise @44.1k: output finite", 0.0);
    }
    {   // cost: 20 s of independent stereo (worst case: both sides processed)
        NoiseSuppressorProcessor p; p.prepareToPlay (sr, 256);
        const auto a = pinkNoise (20 * 48000, -30.0f, 21), b = pinkNoise (20 * 48000, -30.0f, 22);
        const auto t0 = juce::Time::getHighResolutionTicks();
        runStream (p, a, b, fixed (256));
        const double secs = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
        std::printf ("INFO  RNNoise CPU, stereo: %.2f %% of one core\n", 100.0 * secs / 20.0);
    }
    {   // 44.1 kHz with the dry path: continuous (no dropouts from the resampling FIFOs)
        const double sr2 = 44100.0;
        NoiseSuppressorProcessor p; p.prepareToPlay (sr2, 256); setParam (p, "amount", 0.0f);
        Signal x ((size_t) sr2 * 3);
        for (size_t i = 0; i < x.size(); ++i) x[i] = 0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * 997.0 * (double) i / sr2);
        juce::Random rng (14);
        const auto o = runStream (p, x, x, [&] { return 1 + rng.nextInt (2048); });
        double lo = 1e9, hi = -1e9;
        for (size_t f = (size_t) sr2 / 2; f + 441 < x.size(); f += 441) // 10 ms windows
        {
            const double d = rmsDb (o.l, f, f + 441);
            lo = std::min (lo, d); hi = std::max (hi, d);
        }
        const double expect = gainToDb (0.25f / std::sqrt (2.0f));
        check (lo > expect - 0.5 && hi < expect + 0.5, "RNNoise @44.1k dry: steady level (dB spread)", hi - lo);
    }
}

//==============================================================================
// Gate / expander
static Signal runMono (juce::AudioProcessor& p, const Signal& x, int blockSize = 256)
{
    Signal out (x);
    juce::MidiBuffer midi;
    for (size_t pos = 0; pos < x.size(); pos += (size_t) blockSize)
    {
        const int n = (int) std::min<size_t> ((size_t) blockSize, x.size() - pos);
        float* chans[2] = { out.data() + pos, nullptr };
        Signal right (out.begin() + (long) pos, out.begin() + (long) pos + n);
        chans[1] = right.data();
        juce::AudioBuffer<float> buf (chans, 2, n);
        p.processBlock (buf, midi);
    }
    return out;
}

static Signal sine (size_t n, double freq, float db, double sr = 48000.0)
{
    Signal s (n);
    for (size_t i = 0; i < n; ++i) s[i] = dbToGain (db) * (float) std::sin (juce::MathConstants<double>::twoPi * freq * (double) i / sr);
    return s;
}

static Signal concat (std::initializer_list<Signal> parts)
{
    Signal s;
    for (auto& p : parts) s.insert (s.end(), p.begin(), p.end());
    return s;
}

static double maxAbsDiff (const Signal& a, const Signal& b, size_t from, size_t to)
{
    double d = 0;
    for (size_t i = from; i < std::min (to, a.size()); ++i) d = std::max (d, (double) std::abs (a[i] - b[i]));
    return d;
}

static void gateChecks()
{
    const double sr = 48000.0;
    auto ms = [&] (double t) { return (size_t) std::llround (t * sr * 0.001); };
    auto constant = [] (size_t n, float db) { return Signal (n, dbToGain (db)); };
    auto fresh = [&] (float thresholdDb)
    {
        auto p = std::make_unique<NoiseGateProcessor>();
        p->prepareToPlay (sr, 256);
        setParam (*p, "threshold", thresholdDb);
        return p;
    };

    {   // above the threshold: untouched; below it: silent
        auto p = fresh (-40.0f);
        const auto x = sine (ms (500), 1000.0, -20.0f);
        const auto o = runMono (*p, x);
        check (maxAbsDiff (o, x, ms (50), x.size()) == 0.0, "gate: signal above threshold passes unchanged (max err)", maxAbsDiff (o, x, ms (50), x.size()));
        auto q = fresh (-40.0f);
        const auto y = sine (ms (500), 1000.0, -50.0f);
        const auto oq = runMono (*q, y);
        check (maxAbsDiff (oq, Signal (y.size(), 0.0f), 0, y.size()) == 0.0, "gate: signal below threshold is silent (peak)", maxAbsDiff (oq, Signal (y.size(), 0.0f), 0, y.size()));
    }
    {   // range: closed = 30 dB down instead of silent
        auto p = fresh (-40.0f);
        setParam (*p, "range", -30.0f);
        const auto x = sine (ms (1000), 1000.0, -50.0f);
        const auto o = runMono (*p, x);
        const double down = rmsDb (x, ms (500), x.size()) - rmsDb (o, ms (500), x.size());
        check (std::abs (down - 30.0) < 0.01, "gate: range -30 dB turns a closed gate 30 dB down (dB)", down);
    }
    {   // hysteresis: opened by a loud part, stays open above threshold - hysteresis, closes below it
        auto p = fresh (-40.0f);
        setParam (*p, "hysteresis", 6.0f); setParam (*p, "hold", 0.0f); setParam (*p, "release", 5.0f);
        const auto x = concat ({ constant (ms (200), -20.0f), constant (ms (300), -44.0f), constant (ms (300), -50.0f) });
        const auto o = runMono (*p, x);
        check (maxAbsDiff (o, x, ms (250), ms (500)) == 0.0, "gate hysteresis: -44 dB keeps it open (thr -40, hyst 6)", maxAbsDiff (o, x, ms (250), ms (500)));
        check (maxAbsDiff (o, Signal (x.size(), 0.0f), ms (600), x.size()) == 0.0, "gate hysteresis: -50 dB closes it (peak)", maxAbsDiff (o, Signal (x.size(), 0.0f), ms (600), x.size()));
        auto q = fresh (-40.0f);
        setParam (*q, "hysteresis", 6.0f);
        const auto y = constant (ms (300), -44.0f);
        const auto oq = runMono (*q, y);
        check (maxAbsDiff (oq, Signal (y.size(), 0.0f), 0, y.size()) == 0.0, "gate hysteresis: -44 dB does not open a closed gate", maxAbsDiff (oq, Signal (y.size(), 0.0f), 0, y.size()));
    }
    {   // timing: attack fade-in, hold after the level drops, then a release fade-out
        auto p = fresh (-40.0f);
        setParam (*p, "hysteresis", 0.0f); setParam (*p, "attack", 10.0f); setParam (*p, "hold", 100.0f); setParam (*p, "release", 50.0f);
        const auto x = concat ({ Signal (ms (100), 0.0f), constant (ms (300), -20.0f), constant (ms (600), -60.0f) });
        const auto o = runMono (*p, x);
        size_t opened = ms (100);
        while (opened < x.size() && o[opened] != x[opened]) ++opened;
        const double attackMs = (double) (opened - ms (100)) / sr * 1000.0;
        check (std::abs (attackMs - 10.0) < 0.1, "gate: fully open after the attack time (ms, 10)", attackMs);
        const size_t drop = ms (400);
        size_t fadeStart = drop, fadeEnd;
        while (fadeStart < x.size() && o[fadeStart] == x[fadeStart]) ++fadeStart;
        fadeEnd = fadeStart;
        while (fadeEnd < x.size() && o[fadeEnd] != 0.0f) ++fadeEnd;
        const double holdMs = (double) (fadeStart - drop) / sr * 1000.0;
        const double releaseMs = (double) (fadeEnd - fadeStart) / sr * 1000.0;
        check (holdMs >= 119.0 && holdMs <= 122.0, "gate: starts closing after hold + 20 ms window (ms, 120)", holdMs);
        check (std::abs (releaseMs - 50.0) < 0.1, "gate: silent after the release time (ms, 50)", releaseMs);
    }
    {   // a 30 Hz tone keeps it open: no chatter at the zero crossings, even with no hold
        auto p = fresh (-40.0f);
        setParam (*p, "hysteresis", 0.0f); setParam (*p, "hold", 0.0f);
        const auto x = sine (ms (1000), 30.0, -20.0f);
        const auto o = runMono (*p, x);
        check (maxAbsDiff (o, x, ms (50), x.size()) == 0.0, "gate: 30 Hz tone, no hold: stays open (max err)", maxAbsDiff (o, x, ms (50), x.size()));
    }
}

static void expanderChecks()
{
    const double sr = 48000.0;
    {   // static curve
        const float hard = ExpanderProcessor::staticGain (-50.0f, -40.0f, 2.0f, 0.0f, kRangeMinDb);
        check (std::abs (hard + 10.0f) < 1.0e-4f, "expander curve: 2:1, 10 dB under -> -10 dB (dB)", hard);
        check (ExpanderProcessor::staticGain (-30.0f, -40.0f, 2.0f, 6.0f, kRangeMinDb) == 0.0f, "expander curve: 0 dB above the threshold", 0.0);
        const float knee = ExpanderProcessor::staticGain (-40.0f, -40.0f, 2.0f, 6.0f, kRangeMinDb);
        check (std::abs (knee + 0.75f) < 1.0e-4f, "expander curve: 6 dB knee at the threshold (dB, -0.75)", knee);
        const float edge = ExpanderProcessor::staticGain (-43.001f, -40.0f, 2.0f, 6.0f, kRangeMinDb)
                         - ExpanderProcessor::staticGain (-42.999f, -40.0f, 2.0f, 6.0f, kRangeMinDb);
        check (std::abs (edge + 0.002f) < 1.0e-4f, "expander curve: smooth at the knee's lower edge (dB step)", edge);
        const float capped = ExpanderProcessor::staticGain (-70.0f, -40.0f, 4.0f, 0.0f, -20.0f);
        check (capped == -20.0f, "expander curve: range caps the attenuation (dB)", capped);
    }
    auto run = [&] (float inDb, float threshold, float ratio, float range)
    {
        ExpanderProcessor e;
        e.prepareToPlay (sr, 256);
        setParam (e, "threshold", threshold); setParam (e, "ratio", ratio); setParam (e, "knee", 0.0f); setParam (e, "range", range);
        const auto x = sine ((size_t) sr * 2, 1000.0, inDb);
        const auto o = runMono (e, x);
        return rmsDb (x, (size_t) sr, x.size()) - rmsDb (o, (size_t) sr, x.size());
    };
    const double below = run (-50.0f, -40.0f, 2.0f, kRangeMinDb);
    check (std::abs (below - 10.0) < 0.05, "expander: -50 dBFS, 2:1 at -40 -> 10 dB down (dB)", below);
    const double above = run (-20.0f, -40.0f, 2.0f, kRangeMinDb);
    check (std::abs (above) < 0.01, "expander: transparent above the threshold (dB)", above);
    const double ranged = run (-60.0f, -40.0f, 4.0f, -20.0f);
    check (std::abs (ranged - 20.0) < 0.05, "expander: range -20 dB caps a 60 dB reduction (dB)", ranged);
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc > 2 && juce::String (argv[1]) == "--snap")
    {
        const juce::File dir (argv[2]);
        vm::Theme lnf; juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
        juce::Random rng (7);
        double t = 0.0;
        float b0 = 0, b1 = 0, b2 = 0;
        auto pinkPlusTones = [&]
        {
            const float w = rng.nextFloat() * 2.0f - 1.0f;           // Paul Kellet's pink filter (economy)
            b0 = 0.99765f * b0 + w * 0.0990460f;
            b1 = 0.96300f * b1 + w * 0.2965164f;
            b2 = 0.57000f * b2 + w * 1.0526913f;
            const float pink = (b0 + b1 + b2 + w * 0.1848f) * 0.05f;
            t += 1.0 / 48000.0;
            const auto tone = [&] (double f, float a) { return a * (float) std::sin (juce::MathConstants<double>::twoPi * f * t); };
            return pink + tone (110.0, 0.12f) + tone (880.0, 0.05f) + tone (4400.0, 0.02f);
        };

        EqProcessor eq; eq.prepareToPlay (48000, 1024);
        setParam (eq, "hp_on", 1); setParam (eq, "p1_gain", -4); setParam (eq, "p2_gain", 5); setParam (eq, "hs_gain", 3);
        snapshotLive (eq, dir.getChildFile ("eq.png"), pinkPlusTones);

        CompressorProcessor c; c.prepareToPlay (48000, 1024);
        t = 0.0;
        snapshotLive (c, dir.getChildFile ("comp.png"), [&]
        {
            t += 1.0 / 48000.0;
            return 0.35f * (float) std::sin (juce::MathConstants<double>::twoPi * 220.0 * t); // about -9 dBFS peak
        });

        {   // menu rendering: normal and destructive items, idle and hovered
            juce::Image img (juce::Image::ARGB, 260, 5 * 28 + 8, true);
            juce::Graphics g (img);
            lnf.drawPopupMenuBackground (g, img.getWidth(), img.getHeight());
            const juce::Colour red = vm::theme::red;
            struct Row { const char* text; bool danger, hover; } rows[] = {
                { "Rename", false, false }, { "Move up", false, true },
                { "Remove channel", true, false }, { "Remove channel  (hovered)", true, true }, { "Quit VMix", true, false } };
            int y = 4;
            for (auto& r : rows)
            {
                lnf.drawPopupMenuItem (g, { 0, y, img.getWidth(), 28 }, false, true, r.hover, false, false, r.text, {}, nullptr,
                                       r.danger ? &red : nullptr);
                y += 28;
            }
            juce::FileOutputStream os (dir.getChildFile ("menu.png"));
            juce::PNGImageFormat().writeImageToStream (img, os);
        }

        LimiterProcessor l; l.prepareToPlay (48000, 1024);
        setParam (l, "input", 6.0f);
        snapshotLive (l, dir.getChildFile ("limiter.png"), pinkPlusTones);

        {   // gate and expander: speech (or tone bursts) over a noise floor
            auto speech = loadSpeech();
            if (speech.empty())
                for (int i = 0; i < 48000 * 4; ++i)
                    speech.push_back ((i / 24000) % 2 == 0 ? 0.2f * (float) std::sin (juce::MathConstants<double>::twoPi * 220.0 * i / 48000.0) : 0.0f);
            const auto noise = pinkNoise ((int) speech.size(), -55.0f, 9);
            size_t pos = 0;
            auto voice = [&] { const float v = speech[pos] + noise[pos]; pos = (pos + 1) % speech.size(); return v; };

            NoiseGateProcessor ng; ng.prepareToPlay (48000, 1024);
            setParam (ng, "threshold", -32.0f);
            snapshotLive (ng, dir.getChildFile ("gate.png"), voice, 200);

            ExpanderProcessor ex; ex.prepareToPlay (48000, 1024);
            pos = 0;
            snapshotLive (ex, dir.getChildFile ("expander.png"), voice, 120);
        }

        {   // noise suppression: speech + noise with the voice gate on, ~4 s of history
            NoiseSuppressorProcessor ns; ns.prepareToPlay (48000, 1024);
            setParam (ns, "gate", 40.0f);
            auto speech = loadSpeech();
            if (speech.empty()) speech.assign (48000, 0.0f);
            const auto noise = pinkNoise ((int) speech.size(), -38.0f, 9);
            size_t pos = 0;
            std::unique_ptr<juce::AudioProcessorEditor> ed (ns.createEditor());
            juce::AudioBuffer<float> buf (2, 1024);
            juce::MidiBuffer midi;
            for (int block = 0; block < 200; ++block)
            {
                for (int i = 0; i < 1024; ++i, pos = (pos + 1) % speech.size())
                {
                    buf.setSample (0, i, speech[pos] + noise[pos]);
                    buf.setSample (1, i, speech[pos] + noise[pos]);
                }
                ns.processBlock (buf, midi);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (21);
            }
            writePng (*ed, dir.getChildFile ("rnnoise.png"));
            ns.editorBeingDeleted (ed.get());
        }
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        return 0;
    }
    const double sr = 48000.0;

    {   // Limiter: +12 dB over a -1 dB ceiling must never exceed the ceiling.
        LimiterProcessor lim;
        lim.prepareToPlay (sr, 256);
        setParam (lim, "ceiling", -1.0f);
        setParam (lim, "input", 12.0f);
        double pk, rms;
        runSine (lim, 997.0f, 0.9f, sr, 2, &pk, &rms);
        check (pk <= dbToGain (-1.0f) + 1e-6, "limiter peak <= -1 dBFS ceiling (dBFS)", gainToDb ((float) pk));
        check (lim.gainReductionDb.load() > 10.0f, "limiter applies gain reduction (dB)", lim.gainReductionDb.load());

        // transient: silence then a full-scale step
        LimiterProcessor l2; l2.prepareToPlay (sr, 64); setParam (l2, "ceiling", -3.0f);
        juce::AudioBuffer<float> b (2, 64); juce::MidiBuffer m; double mx = 0;
        for (int k = 0; k < 200; ++k)
        {
            b.clear();
            if (k >= 100) for (int i = 0; i < 64; ++i) { b.setSample (0, i, 1.0f); b.setSample (1, i, -1.0f); }
            l2.processBlock (b, m);
            mx = std::max<double> (mx, b.getMagnitude (0, 64));
        }
        check (mx <= dbToGain (-3.0f) + 1e-6, "limiter catches a sudden step (dBFS)", gainToDb ((float) mx));
    }

    {   // Compressor: -6 dBFS sine, threshold -20, ratio 4, hard knee
        //   static gain = (-20 + (x+20)/4) - x  with x = peak-detected level
        CompressorProcessor c;
        c.prepareToPlay (sr, 256);
        setParam (c, "threshold", -20.0f); setParam (c, "ratio", 4.0f); setParam (c, "knee", 0.0f);
        setParam (c, "attack", 1.0f); setParam (c, "release", 50.0f);
        double pk, rms;
        runSine (c, 1000.0f, dbToGain (-6.0f), sr, 2, &pk, &rms);
        const double gr = c.gainReductionDb.load();
        check (gr > 9.0 && gr < 11.0, "compressor GR ~10.5 dB at -6 dBFS, 4:1, -20 thr", gr);
        setParam (c, "threshold", 0.0f);
        runSine (c, 1000.0f, dbToGain (-6.0f), sr, 2, &pk, &rms);
        check (c.gainReductionDb.load() < 0.05f, "compressor transparent below threshold", c.gainReductionDb.load());
    }

    {   // EQ: +9 dB peak at 1 kHz
        EqProcessor eq;
        eq.prepareToPlay (sr, 256);
        setParam (eq, "p2_freq", 1000.0f); setParam (eq, "p2_gain", 9.0f); setParam (eq, "p2_q", 1.0f);
        double pk, rms;
        runSine (eq, 1000.0f, 0.1f, sr, 1, &pk, &rms);
        const double gain = gainToDb ((float) (rms / (0.1 / std::sqrt (2.0))));
        check (std::abs (gain - 9.0) < 0.2, "EQ peak band +9 dB at centre (dB)", gain);
        runSine (eq, 100.0f, 0.1f, sr, 1, &pk, &rms);
        const double far = gainToDb ((float) (rms / (0.1 / std::sqrt (2.0))));
        check (std::abs (far) < 0.6, "EQ ~flat far from the band (dB @100 Hz)", far);
        setParam (eq, "hp_on", 1.0f); setParam (eq, "hp_freq", 200.0f);
        runSine (eq, 50.0f, 0.1f, sr, 1, &pk, &rms);
        const double hp = gainToDb ((float) (rms / (0.1 / std::sqrt (2.0))));
        check (hp < -20.0, "EQ high-pass at 200 Hz cuts 50 Hz (dB)", hp);
    }

    noiseSuppressionChecks();
    gateChecks();
    expanderChecks();

    {   // fader law round trip
        double worst = 0;
        for (float db = -60; db <= 6; db += 0.5f) worst = std::max<double> (worst, std::abs (law::posToDb (law::dbToPos (db)) - db));
        check (worst < 1e-3, "fader law dB->pos->dB round trip error", worst);
    }

    std::printf (failures == 0 ? "\nAll DSP checks passed\n" : "\n%d check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
