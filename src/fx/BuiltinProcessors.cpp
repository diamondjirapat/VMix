#include "BuiltinProcessors.h"
#include "BuiltinEditors.h"
#include <rnnoise.h>
#include <complex>
#include <cstring>

namespace vm
{
using APVTS = juce::AudioProcessorValueTreeState;
using FloatParam = juce::AudioParameterFloat;
using BoolParam = juce::AudioParameterBool;

//==============================================================================
BiquadCoeffs BiquadCoeffs::make (Type t, double f, double gDb, double q, double sr)
{
    BiquadCoeffs c;
    f = juce::jlimit (10.0, sr * 0.49, f);
    q = juce::jmax (0.05, q);
    const double A = std::pow (10.0, gDb / 40.0);
    const double w0 = juce::MathConstants<double>::twoPi * f / sr;
    const double cw = std::cos (w0), sw = std::sin (w0);
    const double alpha = sw / (2.0 * q);
    double b0, b1, b2, a0, a1, a2;

    switch (t)
    {
        case Type::HighPass:
            b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2;
            a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
        case Type::LowPass:
            b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2;
            a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
        case Type::Peak:
            b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
            a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A; break;
        case Type::LowShelf:
        {
            const double s = 2 * std::sqrt (A) * alpha;
            b0 = A * ((A + 1) - (A - 1) * cw + s);
            b1 = 2 * A * ((A - 1) - (A + 1) * cw);
            b2 = A * ((A + 1) - (A - 1) * cw - s);
            a0 = (A + 1) + (A - 1) * cw + s;
            a1 = -2 * ((A - 1) + (A + 1) * cw);
            a2 = (A + 1) + (A - 1) * cw - s; break;
        }
        case Type::HighShelf:
        default:
        {
            const double s = 2 * std::sqrt (A) * alpha;
            b0 = A * ((A + 1) + (A - 1) * cw + s);
            b1 = -2 * A * ((A - 1) + (A + 1) * cw);
            b2 = A * ((A + 1) + (A - 1) * cw - s);
            a0 = (A + 1) - (A - 1) * cw + s;
            a1 = 2 * ((A - 1) - (A + 1) * cw);
            a2 = (A + 1) - (A - 1) * cw - s; break;
        }
    }
    c.b0 = b0 / a0; c.b1 = b1 / a0; c.b2 = b2 / a0; c.a1 = a1 / a0; c.a2 = a2 / a0;
    return c;
}

double BiquadCoeffs::magnitudeDb (double f, double sr) const
{
    const std::complex<double> z = std::polar (1.0, -juce::MathConstants<double>::twoPi * f / sr);
    const auto num = b0 + b1 * z + b2 * z * z;
    const auto den = 1.0 + a1 * z + a2 * z * z;
    return 20.0 * std::log10 (juce::jmax (1.0e-9, std::abs (num / den)));
}

//==============================================================================
BuiltinProcessor::BuiltinProcessor (APVTS::ParameterLayout l, const juce::String& stateId)
    : juce::AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                             .withOutput ("Out", juce::AudioChannelSet::stereo())),
      apvts (*this, nullptr, stateId, std::move (l))
{
}

void BuiltinProcessor::getStateInformation (juce::MemoryBlock& mb)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, mb);
}

void BuiltinProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

std::unique_ptr<BuiltinProcessor> BuiltinProcessor::create (const juce::String& t)
{
    if (t == "builtin:eq")      return std::make_unique<EqProcessor>();
    if (t == "builtin:comp")    return std::make_unique<CompressorProcessor>();
    if (t == "builtin:limiter") return std::make_unique<LimiterProcessor>();
    if (t == "builtin:gate")    return std::make_unique<NoiseGateProcessor>();
    if (t == "builtin:expander") return std::make_unique<ExpanderProcessor>();
    if (t == "builtin:rnnoise") return std::make_unique<NoiseSuppressorProcessor>();
    return nullptr;
}

//==============================================================================
// EQ
static const char* const eqIds[]    = { "hp", "ls", "p1", "p2", "p3", "hs" };
static const char* const eqLabels[] = { "HPF", "Low", "Mid 1", "Mid 2", "Mid 3", "High" };
static const float eqFreqs[]        = { 80.0f, 100.0f, 250.0f, 1000.0f, 4000.0f, 8000.0f };

const char* EqProcessor::bandId (int b)    { return eqIds[b]; }
const char* EqProcessor::bandLabel (int b) { return eqLabels[b]; }
BiquadCoeffs::Type EqProcessor::bandType (int b)
{
    switch (b)
    {
        case 0:  return BiquadCoeffs::Type::HighPass;
        case 1:  return BiquadCoeffs::Type::LowShelf;
        case 5:  return BiquadCoeffs::Type::HighShelf;
        default: return BiquadCoeffs::Type::Peak;
    }
}

APVTS::ParameterLayout EqProcessor::layout()
{
    APVTS::ParameterLayout l;
    juce::NormalisableRange<float> freq (20.0f, 20000.0f);
    freq.setSkewForCentre (1000.0f);
    juce::NormalisableRange<float> q (0.1f, 10.0f);
    q.setSkewForCentre (1.0f);
    for (int b = 0; b < numBands; ++b)
    {
        const juce::String id (eqIds[b]), name (eqLabels[b]);
        l.add (std::make_unique<BoolParam> (juce::ParameterID { id + "_on", 1 }, name + " On", b != 0));
        l.add (std::make_unique<FloatParam> (juce::ParameterID { id + "_freq", 1 }, name + " Freq", freq, eqFreqs[b],
                                             juce::AudioParameterFloatAttributes().withLabel ("Hz").withStringFromValueFunction (
                                                 [] (float v, int) { return v < 1000.0f ? juce::String (juce::roundToInt (v)) + " Hz"
                                                                                        : juce::String (v / 1000.0f, v < 10000.0f ? 2 : 1) + " kHz"; })));
        if (bandHasGain (b))
            l.add (std::make_unique<FloatParam> (juce::ParameterID { id + "_gain", 1 }, name + " Gain",
                                                 juce::NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 0.0f,
                                                 juce::AudioParameterFloatAttributes().withLabel ("dB")));
        l.add (std::make_unique<FloatParam> (juce::ParameterID { id + "_q", 1 }, name + " Q", q, b == 0 || b == 1 || b == 5 ? 0.707f : 1.0f,
                                             juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2); })));
    }
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "output", 1 }, "Output",
                                         juce::NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 0.0f,
                                         juce::AudioParameterFloatAttributes().withLabel ("dB")));
    return l;
}

EqProcessor::EqProcessor() : BuiltinProcessor (layout(), "EQ")
{
    for (int b = 0; b < numBands; ++b)
    {
        const juce::String id (eqIds[b]);
        pOn[b]   = apvts.getRawParameterValue (id + "_on");
        pFreq[b] = apvts.getRawParameterValue (id + "_freq");
        pGain[b] = bandHasGain (b) ? apvts.getRawParameterValue (id + "_gain") : nullptr;
        pQ[b]    = apvts.getRawParameterValue (id + "_q");
    }
    pOut = apvts.getRawParameterValue ("output");
}

bool EqProcessor::bandOn (int b) const { return pOn[b]->load() > 0.5f; }

BiquadCoeffs EqProcessor::coeffsFor (int b, double sr) const
{
    return BiquadCoeffs::make (bandType (b), pFreq[b]->load(), pGain[b] != nullptr ? pGain[b]->load() : 0.0f, pQ[b]->load(), sr);
}

void EqProcessor::prepareToPlay (double sr, int)
{
    sampleRate = sr;
    for (int b = 0; b < numBands; ++b)
    {
        filters[b].reset();
        filters[b].c = coeffsFor (b, sr);
        cache[b][0] = -1.0f;
    }
}

void EqProcessor::pushMono (AnalyserFifo& f, const float* l, const float* r, int n) noexcept
{
    n = juce::jmin (n, (int) mono.size());
    for (int i = 0; i < n; ++i) mono[(size_t) i] = 0.5f * (l[i] + r[i]);
    f.push (mono.data(), n);
}

void EqProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const int n = buffer.getNumSamples();
    auto* L = buffer.getWritePointer (0);
    auto* R = buffer.getWritePointer (1);
    const bool analyse = analyserActive.load (std::memory_order_relaxed);
    if (analyse) pushMono (preFifo, L, R, n);

    for (int b = 0; b < numBands; ++b)
    {
        if (! bandOn (b)) { if (cache[b][0] != 0.0f) { filters[b].reset(); cache[b][0] = 0.0f; } continue; }

        const float f = pFreq[b]->load (std::memory_order_relaxed);
        const float g = pGain[b] != nullptr ? pGain[b]->load (std::memory_order_relaxed) : 0.0f;
        const float q = pQ[b]->load (std::memory_order_relaxed);
        if (cache[b][0] != 1.0f || cache[b][1] != f || cache[b][2] != g || cache[b][3] != q)
        {
            filters[b].c = BiquadCoeffs::make (bandType (b), f, g, q, sampleRate);
            cache[b][0] = 1.0f; cache[b][1] = f; cache[b][2] = g; cache[b][3] = q;
        }
        if (bandHasGain (b) && std::abs (g) < 0.01f) continue; // flat band

        auto& flt = filters[b];
        for (int i = 0; i < n; ++i) { L[i] = flt.process (L[i], 0); R[i] = flt.process (R[i], 1); }
    }

    const float out = dbToGain (pOut->load (std::memory_order_relaxed));
    if (out != 1.0f) buffer.applyGain (out);
    if (analyse) pushMono (postFifo, L, R, n);
}

//==============================================================================
// Compressor
APVTS::ParameterLayout CompressorProcessor::layout()
{
    APVTS::ParameterLayout l;
    auto dB = juce::AudioParameterFloatAttributes().withLabel ("dB");
    auto ms = juce::AudioParameterFloatAttributes().withLabel ("ms");
    juce::NormalisableRange<float> ratio (1.0f, 20.0f, 0.01f); ratio.setSkewForCentre (4.0f);
    juce::NormalisableRange<float> att (0.1f, 100.0f, 0.01f);  att.setSkewForCentre (10.0f);
    juce::NormalisableRange<float> rel (10.0f, 1000.0f, 0.1f); rel.setSkewForCentre (150.0f);
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "threshold", 1 }, "Threshold", juce::NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -18.0f, dB));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "ratio", 1 }, "Ratio", ratio, 3.0f, juce::AudioParameterFloatAttributes().withLabel (":1")));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "attack", 1 }, "Attack", att, 5.0f, ms));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "release", 1 }, "Release", rel, 120.0f, ms));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "knee", 1 }, "Knee", juce::NormalisableRange<float> (0.0f, 18.0f, 0.1f), 6.0f, dB));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "makeup", 1 }, "Makeup", juce::NormalisableRange<float> (-12.0f, 24.0f, 0.1f), 0.0f, dB));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "mix", 1 }, "Mix", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 100.0f,
                                         juce::AudioParameterFloatAttributes().withLabel ("%")));
    return l;
}

CompressorProcessor::CompressorProcessor() : BuiltinProcessor (layout(), "COMP") {}

void CompressorProcessor::prepareToPlay (double sr, int) { sampleRate = sr; envDb = 0.0f; }

float CompressorProcessor::staticCurve (float x, float t, float r, float w)
{
    const float over = x - t;
    if (2.0f * over < -w) return x;
    if (w > 0.0f && 2.0f * std::abs (over) <= w)
        return x + (1.0f / r - 1.0f) * (over + w * 0.5f) * (over + w * 0.5f) / (2.0f * w);
    return t + over / r;
}

void CompressorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const int n = buffer.getNumSamples();
    auto* L = buffer.getWritePointer (0);
    auto* R = buffer.getWritePointer (1);
    inMeter.push (L, R, n);

    const float t = param ("threshold"), r = param ("ratio"), w = param ("knee");
    const float makeup = param ("makeup"), wet = param ("mix") * 0.01f;
    const float aA = std::exp (-1.0f / (float) (sampleRate * param ("attack") * 0.001));
    const float aR = std::exp (-1.0f / (float) (sampleRate * param ("release") * 0.001));

    float maxGr = 0.0f, inPeak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float x = std::max (std::abs (L[i]), std::abs (R[i]));
        inPeak = std::max (inPeak, x);
        const float xDb = x > 1.0e-6f ? 20.0f * std::log10 (x) : -120.0f;
        const float gc = staticCurve (xDb, t, r, w) - xDb; // <= 0
        envDb = gc < envDb ? aA * envDb + (1.0f - aA) * gc : aR * envDb + (1.0f - aR) * gc;
        const float g = std::pow (10.0f, (envDb + makeup) * 0.05f);
        const float mixG = wet * g + (1.0f - wet);
        L[i] *= mixG; R[i] *= mixG;
        maxGr = std::max (maxGr, -envDb);
    }
    gainReductionDb.store (maxGr, std::memory_order_relaxed);
    currentGrDb.store (-envDb, std::memory_order_relaxed);
    inputPeakDb.store (inPeak > 1.0e-6f ? 20.0f * std::log10 (inPeak) : -120.0f, std::memory_order_relaxed);
    outMeter.push (L, R, n);
}

//==============================================================================
// Limiter: look-ahead brick-wall peak limiter.
//   g[n] = ceiling/|x| (or 1), h = min over the look-ahead window,
//   s = moving average of h over the same window  (smooth attack that reaches
//   the target exactly when the peak leaves the delay line), then release.
APVTS::ParameterLayout LimiterProcessor::layout()
{
    APVTS::ParameterLayout l;
    juce::NormalisableRange<float> rel (1.0f, 1000.0f, 0.1f); rel.setSkewForCentre (80.0f);
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "input", 1 }, "Input", juce::NormalisableRange<float> (0.0f, 24.0f, 0.1f), 0.0f,
                                         juce::AudioParameterFloatAttributes().withLabel ("dB")));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "ceiling", 1 }, "Ceiling", juce::NormalisableRange<float> (-24.0f, 0.0f, 0.1f), -1.0f,
                                         juce::AudioParameterFloatAttributes().withLabel ("dB")));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "release", 1 }, "Release", rel, 60.0f,
                                         juce::AudioParameterFloatAttributes().withLabel ("ms")));
    return l;
}

LimiterProcessor::LimiterProcessor() : BuiltinProcessor (layout(), "LIMITER") {}

void LimiterProcessor::prepareToPlay (double sr, int)
{
    sampleRate = sr;
    look = juce::jmax (1, (int) std::round (sr * 0.0015));
    for (auto& d : delay) d.assign ((size_t) look, 0.0f);
    minRing.assign ((size_t) look, 1.0f);
    avgRing.assign ((size_t) look, 1.0f);
    avgSum = (double) look;
    pos = 0;
    env = 1.0f;
    setLatencySamples (look - 1);
}

void LimiterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const int n = buffer.getNumSamples();
    auto* L = buffer.getWritePointer (0);
    auto* R = buffer.getWritePointer (1);
    const float inG = dbToGain (param ("input"));
    if (inG != 1.0f) buffer.applyGain (inG);
    inMeter.push (L, R, n);

    const float ceil = dbToGain (param ("ceiling"));
    const float aR = std::exp (-1.0f / (float) (sampleRate * param ("release") * 0.001));
    const int D = look;
    float minEnv = 1.0f;

    for (int i = 0; i < n; ++i)
    {
        const float a = std::max (std::abs (L[i]), std::abs (R[i]));
        const float g = a > ceil ? ceil / a : 1.0f;
        minRing[(size_t) pos] = g;
        float h = 1.0f;
        for (int k = 0; k < D; ++k) h = std::min (h, minRing[(size_t) k]);
        avgSum += (double) h - (double) avgRing[(size_t) pos];
        avgRing[(size_t) pos] = h;
        const float s = (float) (avgSum / (double) D);

        env = s < env ? s : s + (env - s) * aR;   // instant attack (already smoothed), slow release

        // read the delayed sample (D-1 samples old) and write the new one
        const int rd = (pos + 1) % D;
        const float dl = D > 1 ? delay[0][(size_t) rd] : L[i];
        const float dr = D > 1 ? delay[1][(size_t) rd] : R[i];
        delay[0][(size_t) pos] = L[i];
        delay[1][(size_t) pos] = R[i];
        L[i] = juce::jlimit (-ceil, ceil, dl * env);
        R[i] = juce::jlimit (-ceil, ceil, dr * env);
        pos = rd;
        minEnv = std::min (minEnv, env);
    }
    gainReductionDb.store (-gainToDb (minEnv), std::memory_order_relaxed);
    outMeter.push (L, R, n);
}

//==============================================================================
// Shared by the gate and the expander
static juce::AudioParameterFloatAttributes rangeAttributes()
{
    return juce::AudioParameterFloatAttributes().withLabel ("dB").withStringFromValueFunction (
        [] (float v, int) { return rangeIsInfinite (v) ? u8 ("-\xe2\x88\x9e") : juce::String (v, 1); });
}

static juce::String msText (float v, int)
{
    return v < 10.0f ? juce::String (v, v < 1.0f ? 2 : 1) : juce::String (juce::roundToInt (v));
}

//==============================================================================
// Noise gate
APVTS::ParameterLayout NoiseGateProcessor::layout()
{
    APVTS::ParameterLayout l;
    auto dB = juce::AudioParameterFloatAttributes().withLabel ("dB");
    auto ms = juce::AudioParameterFloatAttributes().withLabel ("ms").withStringFromValueFunction (msText);
    juce::NormalisableRange<float> att (0.1f, 100.0f, 0.01f);  att.setSkewForCentre (5.0f);
    juce::NormalisableRange<float> hold (0.0f, 2000.0f, 1.0f); hold.setSkewForCentre (150.0f);
    juce::NormalisableRange<float> rel (5.0f, 2000.0f, 0.1f);  rel.setSkewForCentre (150.0f);
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "threshold", 1 }, "Threshold", juce::NormalisableRange<float> (-80.0f, 0.0f, 0.1f), -45.0f, dB));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "hysteresis", 1 }, "Hysteresis", juce::NormalisableRange<float> (0.0f, 20.0f, 0.1f), 6.0f, dB));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "range", 1 }, "Range", juce::NormalisableRange<float> (kRangeMinDb, 0.0f, 0.1f), kRangeMinDb, rangeAttributes()));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "attack", 1 }, "Attack", att, 1.0f, ms));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "hold", 1 }, "Hold", hold, 100.0f, ms));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "release", 1 }, "Release", rel, 150.0f, ms));
    return l;
}

NoiseGateProcessor::NoiseGateProcessor() : BuiltinProcessor (layout(), "GATE") {}

void NoiseGateProcessor::prepareToPlay (double sr, int)
{
    sampleRate = sr;
    detector.prepare (sr);
    open = false;
    holdLeft = 0;
    gain = closedGain (param ("range"));
    frameLen = juce::jmax (1, juce::roundToInt (sr * 0.01));
    framePos = 0;
    frameIn = frameOut = 0.0f;
}

void NoiseGateProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const int n = buffer.getNumSamples();
    auto* L = buffer.getWritePointer (0);
    auto* R = buffer.getWritePointer (1);
    inMeter.push (L, R, n);

    const float thresholdDb = param ("threshold");
    const float openLevel = dbToGain (thresholdDb);
    const float closeLevel = dbToGain (thresholdDb - param ("hysteresis"));
    const float floorGain = closedGain (param ("range"));
    const int holdSamples = (int) (sampleRate * param ("hold") * 0.001);
    // linear gain ramps: going from silent to fully open takes the attack time, and back the release time
    const float upStep = 1.0f / juce::jmax (1.0f, (float) (sampleRate * param ("attack") * 0.001));
    const float downStep = 1.0f / juce::jmax (1.0f, (float) (sampleRate * param ("release") * 0.001));
    const bool feedHistory = historyActive.load (std::memory_order_relaxed);

    float minGain = 1.0f;
    for (int i = 0; i < n; ++i)
    {
        const float in = std::max (std::abs (L[i]), std::abs (R[i]));
        const float level = detector.process (in);
        if (level >= openLevel) { open = true; holdLeft = holdSamples; }
        else if (open)
        {
            if (level >= closeLevel) holdLeft = holdSamples; // between the two thresholds: stay open
            else if (holdLeft > 0) --holdLeft;
            else open = false;
        }

        const float target = open ? 1.0f : floorGain;
        gain = gain < target ? std::min (target, gain + upStep) : std::max (target, gain - downStep);
        L[i] *= gain; R[i] *= gain;
        minGain = std::min (minGain, gain);

        if (feedHistory)
        {
            frameIn = std::max (frameIn, in);
            frameOut = std::max (frameOut, std::max (std::abs (L[i]), std::abs (R[i])));
            if (++framePos >= frameLen)
            {
                if (history.fifo.getFreeSpace() >= 3)
                {
                    const float h[3] = { gainToDb (frameIn), gainToDb (frameOut), open ? 1.0f : 0.0f };
                    history.push (h, 3);
                }
                framePos = 0;
                frameIn = frameOut = 0.0f;
            }
        }
    }
    gainReductionDb.store (-gainToDb (minGain), std::memory_order_relaxed);
    gateOpen.store (open, std::memory_order_relaxed);
    outMeter.push (L, R, n);
}

//==============================================================================
// Expander
APVTS::ParameterLayout ExpanderProcessor::layout()
{
    APVTS::ParameterLayout l;
    auto dB = juce::AudioParameterFloatAttributes().withLabel ("dB");
    auto ms = juce::AudioParameterFloatAttributes().withLabel ("ms").withStringFromValueFunction (msText);
    juce::NormalisableRange<float> ratio (1.0f, 20.0f, 0.01f);  ratio.setSkewForCentre (4.0f);
    juce::NormalisableRange<float> att (0.1f, 100.0f, 0.01f);   att.setSkewForCentre (5.0f);
    juce::NormalisableRange<float> rel (10.0f, 2000.0f, 0.1f);  rel.setSkewForCentre (150.0f);
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "threshold", 1 }, "Threshold", juce::NormalisableRange<float> (-80.0f, 0.0f, 0.1f), -40.0f, dB));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "ratio", 1 }, "Ratio", ratio, 2.0f, juce::AudioParameterFloatAttributes().withLabel (":1")));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "knee", 1 }, "Knee", juce::NormalisableRange<float> (0.0f, 18.0f, 0.1f), 6.0f, dB));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "range", 1 }, "Range", juce::NormalisableRange<float> (kRangeMinDb, 0.0f, 0.1f), -40.0f, rangeAttributes()));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "attack", 1 }, "Attack", att, 1.0f, ms));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "release", 1 }, "Release", rel, 150.0f, ms));
    return l;
}

ExpanderProcessor::ExpanderProcessor() : BuiltinProcessor (layout(), "EXPANDER") {}

void ExpanderProcessor::prepareToPlay (double sr, int)
{
    sampleRate = sr;
    detector.prepare (sr);
    envDb = 0.0f;
}

float ExpanderProcessor::staticGain (float x, float t, float r, float w, float rangeDb)
{
    const float under = x - t;   // < 0 below the threshold
    float g = 0.0f;
    if (2.0f * under >= w)                    g = 0.0f;
    else if (w > 0.0f && 2.0f * under > -w)   g = -(r - 1.0f) * (under - w * 0.5f) * (under - w * 0.5f) / (2.0f * w);
    else                                      g = (r - 1.0f) * under;
    return std::max (g, rangeIsInfinite (rangeDb) ? -120.0f : rangeDb);
}

void ExpanderProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const int n = buffer.getNumSamples();
    auto* L = buffer.getWritePointer (0);
    auto* R = buffer.getWritePointer (1);
    inMeter.push (L, R, n);

    const float t = param ("threshold"), r = param ("ratio"), w = param ("knee"), range = param ("range");
    const float aA = std::exp (-1.0f / (float) (sampleRate * param ("attack") * 0.001));
    const float aR = std::exp (-1.0f / (float) (sampleRate * param ("release") * 0.001));

    float maxGr = 0.0f, inPeak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float x = std::max (std::abs (L[i]), std::abs (R[i]));
        inPeak = std::max (inPeak, x);
        const float level = detector.process (x);
        const float xDb = level > 1.0e-6f ? 20.0f * std::log10 (level) : -120.0f;
        const float gc = staticGain (xDb, t, r, w, range); // <= 0
        // opening (less attenuation) follows the attack time, closing the release time
        envDb = gc > envDb ? aA * envDb + (1.0f - aA) * gc : aR * envDb + (1.0f - aR) * gc;
        const float g = std::pow (10.0f, envDb * 0.05f);
        L[i] *= g; R[i] *= g;
        maxGr = std::max (maxGr, -envDb);
    }
    gainReductionDb.store (maxGr, std::memory_order_relaxed);
    currentGrDb.store (-envDb, std::memory_order_relaxed);
    inputPeakDb.store (inPeak > 1.0e-6f ? 20.0f * std::log10 (inPeak) : -120.0f, std::memory_order_relaxed);
    outMeter.push (L, R, n);
}

//==============================================================================
// Noise suppression (RNNoise)
APVTS::ParameterLayout NoiseSuppressorProcessor::layout()
{
    APVTS::ParameterLayout l;
    auto pct = [] (float v, int) { return juce::String (juce::roundToInt (v)) + " %"; };
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "amount", 1 }, "Reduction", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 100.0f,
                                         juce::AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "gate", 1 }, "Voice gate", juce::NormalisableRange<float> (0.0f, 95.0f, 1.0f), 0.0f,
                                         juce::AudioParameterFloatAttributes().withStringFromValueFunction (
                                             [pct] (float v, int n) { return v < 0.5f ? juce::String ("Off") : pct (v, n); })));
    juce::NormalisableRange<float> hold (0.0f, 2000.0f, 10.0f); hold.setSkewForCentre (300.0f);
    l.add (std::make_unique<FloatParam> (juce::ParameterID { "hold", 1 }, "Gate hold", hold, 200.0f,
                                         juce::AudioParameterFloatAttributes().withStringFromValueFunction (
                                             [] (float v, int) { return juce::String (juce::roundToInt (v)) + " ms"; })));
    return l;
}

NoiseSuppressorProcessor::NoiseSuppressorProcessor() : BuiltinProcessor (layout(), "RNNOISE")
{
    for (auto& s : st) s = rnnoise_create (nullptr); // built-in model
    pAmount = apvts.getRawParameterValue ("amount");
    pGate = apvts.getRawParameterValue ("gate");
    pHold = apvts.getRawParameterValue ("hold");
}

NoiseSuppressorProcessor::~NoiseSuppressorProcessor()
{
    for (auto& s : st) if (s != nullptr) rnnoise_destroy (s);
}

void NoiseSuppressorProcessor::prepareToPlay (double sr, int)
{
    sampleRate = sr;
    for (auto& s : st) if (s != nullptr) rnnoise_init (s, nullptr); // reset (no allocation with the built-in model)
    for (int c = 0; c < 2; ++c)
    {
        std::fill_n (in[c], frameSize, 0.0f);  std::fill_n (out[c], frameSize, 0.0f);
        std::fill_n (dry1[c], frameSize, 0.0f); std::fill_n (dry2[c], frameSize, 0.0f);
    }
    framePos = holdFrames = 0;
    gateGain = pGate->load() < 0.5f ? 1.0f : 0.0f;

    resample = std::abs (sr - modelRate) > 0.5;
    constexpr int prefill = 32; // 48 kHz samples kept in reserve so the output side never runs dry
    const int cap48 = (int) std::ceil ((kMaxBlock + 16) * modelRate / sr) + 16;
    for (int c = 0; c < 2; ++c)
    {
        down[c].reset(); up[c].reset();
        hostIn[c].assign (resample ? (size_t) kMaxBlock + 16 : 0, 0.0f);
        buf48[c].assign (resample ? (size_t) cap48 : 0, 0.0f);
        out48[c].assign (resample ? (size_t) (2 * cap48 + prefill) : 0, 0.0f);
    }
    hostInCount = 0;
    out48Count = resample ? prefill : 0;
    // + the reserve and both interpolators' delays when resampling
    const double rsLatency48 = resample ? prefill + juce::LagrangeInterpolator::getBaseLatency() : 0.0;
    const double rsLatencyHost = resample ? juce::LagrangeInterpolator::getBaseLatency() : 0.0;
    setLatencySamples (juce::roundToInt ((latency48 + rsLatency48) * sr / modelRate + rsLatencyHost));
}

void NoiseSuppressorProcessor::processFrame() noexcept
{
    constexpr float toModel = 32768.0f, fromModel = 1.0f / 32768.0f; // RNNoise expects 16-bit scale
    // A mono source (both sides identical, e.g. a microphone) is processed once.
    const bool linked = std::memcmp (in[0], in[1], sizeof (in[0])) == 0;
    float vad = 0.0f;
    for (int c = 0; c < (linked ? 1 : 2); ++c)
    {
        for (int k = 0; k < frameSize; ++k) scaled[k] = in[c][k] * toModel;
        vad = std::max (vad, rnnoise_process_frame (st[c], wet[c], scaled));
        for (int k = 0; k < frameSize; ++k) wet[c][k] *= fromModel;
    }
    if (linked) std::copy (wet[0], wet[0] + frameSize, wet[1]);

    // Voice gate (RNNoise's voice probability is for a frame ahead of the audio
    // it outputs, so the gate opens just before speech starts).
    const float threshold = pGate->load (std::memory_order_relaxed) * 0.01f;
    bool open = true;
    if (threshold > 0.0f)
    {
        if (vad >= threshold) holdFrames = juce::roundToInt (pHold->load (std::memory_order_relaxed) * 0.1f); // 10 ms frames
        else if (holdFrames > 0) --holdFrames;
        else open = false;
    }
    const float target = open ? 1.0f : 0.0f;

    // output = gate * (amount * denoised + (1 - amount) * dry), the gate ramping over the frame
    const float amount = pAmount->load (std::memory_order_relaxed) * 0.01f;
    const float step = (target - gateGain) / (float) frameSize;
    for (int c = 0; c < 2; ++c)
    {
        float g = gateGain;
        for (int k = 0; k < frameSize; ++k)
        {
            g += step;
            out[c][k] = g * (amount * wet[c][k] + (1.0f - amount) * dry2[c][k]);
        }
        std::copy (dry1[c], dry1[c] + frameSize, dry2[c]);
        std::copy (in[c], in[c] + frameSize, dry1[c]);
    }
    gateGain = target;

    voiceProbability.store (vad, std::memory_order_relaxed);
    gateOpen.store (open, std::memory_order_relaxed);
    if (historyActive.load (std::memory_order_relaxed) && history.fifo.getFreeSpace() >= 2)
    {
        const float h[2] = { vad, open ? 1.0f : 0.0f };
        history.push (h, 2);
    }
}

void NoiseSuppressorProcessor::process48 (float* l, float* r, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        in[0][framePos] = l[i];
        in[1][framePos] = r[i];
        l[i] = out[0][framePos];
        r[i] = out[1][framePos];
        if (++framePos == frameSize)
        {
            processFrame();
            framePos = 0;
        }
    }
}

void NoiseSuppressorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const int n = buffer.getNumSamples();
    auto* L = buffer.getWritePointer (0);
    auto* R = buffer.getWritePointer (1);
    inMeter.push (L, R, n);
    if (! isAvailable()) return; // RNNoise failed to initialise: pass through

    if (! resample)
    {
        process48 (L, R, n);
    }
    else
    {
        float* io[2] = { L, R };
        // host rate -> 48 kHz
        if (hostInCount + n > (int) hostIn[0].size()) hostInCount = 0; // cannot happen (n <= kMaxBlock)
        for (int c = 0; c < 2; ++c) std::copy (io[c], io[c] + n, hostIn[c].data() + hostInCount);
        hostInCount += n;
        const double rIn = sampleRate / modelRate;
        const int k = juce::jlimit (0, (int) buf48[0].size(), (int) std::floor ((hostInCount - 4) / rIn));
        int used = 0;
        for (int c = 0; c < 2; ++c) used = down[c].process (rIn, hostIn[c].data(), buf48[c].data(), k);
        used = juce::jlimit (0, hostInCount, used);
        for (int c = 0; c < 2; ++c) std::copy (hostIn[c].data() + used, hostIn[c].data() + hostInCount, hostIn[c].data());
        hostInCount -= used;

        process48 (buf48[0].data(), buf48[1].data(), k);

        // 48 kHz -> host rate
        const int room = (int) out48[0].size() - out48Count;
        const int add = juce::jmin (k, room);
        for (int c = 0; c < 2; ++c) std::copy (buf48[c].data(), buf48[c].data() + add, out48[c].data() + out48Count);
        out48Count += add;
        const double rOut = modelRate / sampleRate;
        int usedOut = 0;
        for (int c = 0; c < 2; ++c) usedOut = up[c].process (rOut, out48[c].data(), io[c], n, out48Count, 0);
        usedOut = juce::jlimit (0, out48Count, usedOut);
        for (int c = 0; c < 2; ++c) std::copy (out48[c].data() + usedOut, out48[c].data() + out48Count, out48[c].data());
        out48Count -= usedOut;
    }
    outMeter.push (L, R, n);
}

//==============================================================================
juce::AudioProcessorEditor* EqProcessor::createEditor()         { return new EqEditor (*this); }
juce::AudioProcessorEditor* CompressorProcessor::createEditor() { return new CompressorEditor (*this); }
juce::AudioProcessorEditor* LimiterProcessor::createEditor()    { return new LimiterEditor (*this); }
juce::AudioProcessorEditor* NoiseGateProcessor::createEditor()  { return new NoiseGateEditor (*this); }
juce::AudioProcessorEditor* ExpanderProcessor::createEditor()   { return new ExpanderEditor (*this); }
juce::AudioProcessorEditor* NoiseSuppressorProcessor::createEditor() { return new NoiseSuppressorEditor (*this); }
}
