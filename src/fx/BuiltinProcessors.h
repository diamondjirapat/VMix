#pragma once
#include "Common.h"

struct DenoiseState; // RNNoise

namespace vm
{
//==============================================================================
// RBJ-cookbook biquad, transposed direct form II.
struct BiquadCoeffs
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

    enum class Type { HighPass, LowShelf, Peak, HighShelf, LowPass };
    static BiquadCoeffs make (Type t, double freq, double gainDb, double q, double sr);
    double magnitudeDb (double freq, double sr) const;
};

struct Biquad
{
    BiquadCoeffs c;
    double z1[2] {}, z2[2] {};
    void reset() { z1[0] = z1[1] = z2[0] = z2[1] = 0; }
    inline float process (float x, int ch) noexcept
    {
        const double y = c.b0 * x + z1[ch];
        z1[ch] = c.b1 * x - c.a1 * y + z2[ch];
        z2[ch] = c.b2 * x - c.a2 * y;
        return (float) y;
    }
};

//==============================================================================
// Common base for the built-in processors: stereo, parameters in an APVTS.
class BuiltinProcessor : public juce::AudioProcessor
{
public:
    BuiltinProcessor (juce::AudioProcessorValueTreeState::ParameterLayout layout, const juce::String& stateId);

    virtual juce::String getTypeId() const = 0;
    using juce::AudioProcessor::processBlock;

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainInputChannelSet() == juce::AudioChannelSet::stereo()
            && l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }
    void releaseResources() override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool hasEditor() const override { return true; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    float param (const char* id) const { return apvts.getRawParameterValue (id)->load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState apvts;

    static std::unique_ptr<BuiltinProcessor> create (const juce::String& typeId);
};

//==============================================================================
// Single-producer / single-consumer sample FIFO feeding the editors' displays.
struct AnalyserFifo
{
    static constexpr int capacity = 1 << 15;
    juce::AbstractFifo fifo { capacity };
    std::vector<float> data = std::vector<float> ((size_t) capacity);

    void push (const float* src, int n) noexcept   // audio thread; drops what doesn't fit
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        if (n1 > 0) std::copy (src, src + n1, data.begin() + s1);
        if (n2 > 0) std::copy (src + n1, src + n1 + n2, data.begin() + s2);
        fifo.finishedWrite (n1 + n2);
    }

    template <typename Fn> void pullAll (Fn&& consume)   // UI thread
    {
        int s1, n1, s2, n2;
        fifo.prepareToRead (fifo.getNumReady(), s1, n1, s2, n2);
        if (n1 > 0) consume (data.data() + s1, n1);
        if (n2 > 0) consume (data.data() + s2, n2);
        fifo.finishedRead (n1 + n2);
    }
};

//==============================================================================
class EqProcessor : public BuiltinProcessor
{
public:
    static constexpr int numBands = 6;
    // band ids: hp, ls, p1, p2, p3, hs
    static const char* bandId (int b);
    static const char* bandLabel (int b);
    static BiquadCoeffs::Type bandType (int b);
    static bool bandHasGain (int b) { return b != 0; }

    EqProcessor();
    const juce::String getName() const override { return "Parametric EQ"; }
    juce::String getTypeId() const override { return "builtin:eq"; }
    void prepareToPlay (double sr, int) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;

    // Coefficients for band b from the current parameter values.
    BiquadCoeffs coeffsFor (int b, double sr) const;
    bool bandOn (int b) const;
    double getCurrentSampleRate() const { return sampleRate; }

    // Spectrum feed (mono, before and after the EQ); filled only while an editor is open.
    std::atomic<bool> analyserActive { false };
    AnalyserFifo preFifo, postFifo;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    std::atomic<float>* pOn[numBands] {}; std::atomic<float>* pFreq[numBands] {};
    std::atomic<float>* pGain[numBands] {}; std::atomic<float>* pQ[numBands] {};
    std::atomic<float>* pOut = nullptr;
    Biquad filters[numBands];
    float cache[numBands][4] {};
    std::vector<float> mono = std::vector<float> ((size_t) kMaxBlock);
    void pushMono (AnalyserFifo&, const float* l, const float* r, int n) noexcept;
    double sampleRate = 48000.0;
};

//==============================================================================
class CompressorProcessor : public BuiltinProcessor
{
public:
    CompressorProcessor();
    const juce::String getName() const override { return "Compressor"; }
    juce::String getTypeId() const override { return "builtin:comp"; }
    void prepareToPlay (double sr, int) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;

    std::atomic<float> gainReductionDb { 0.0f }; // for the meter (positive dB, block maximum)
    std::atomic<float> inputPeakDb { -120.0f };  // detector input, this block
    std::atomic<float> currentGrDb { 0.0f };     // gain reduction at the end of the block
    LevelMeter inMeter, outMeter;

    static float staticCurve (float xDb, float threshold, float ratio, float knee);

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    double sampleRate = 48000.0;
    float envDb = 0.0f;
};

//==============================================================================
class LimiterProcessor : public BuiltinProcessor
{
public:
    LimiterProcessor();
    const juce::String getName() const override { return "Limiter"; }
    juce::String getTypeId() const override { return "builtin:limiter"; }
    void prepareToPlay (double sr, int) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;

    std::atomic<float> gainReductionDb { 0.0f };
    LevelMeter inMeter, outMeter;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    double sampleRate = 48000.0;
    int look = 64;
    std::vector<float> delay[2];
    std::vector<float> minRing, avgRing;
    int pos = 0;
    double avgSum = 0.0;
    float env = 1.0f;
};

//==============================================================================
// Peak level over a sliding window of ~20 ms (16 chunks), for the gate and the
// expander: a steady tone reads its peak level without dipping at every zero
// crossing (down to ~25 Hz), so the gain doesn't chatter. No allocation.
struct WindowPeak
{
    static constexpr int numChunks = 16;

    void prepare (double sr, double windowMs = 20.0)
    {
        chunkLen = juce::jmax (1, (int) std::round (sr * windowMs * 0.001 / numChunks));
        reset();
    }
    void reset() noexcept { std::fill (std::begin (chunks), std::end (chunks), 0.0f); current = past = 0.0f; count = pos = 0; }

    inline float process (float magnitude) noexcept   // |sample| in, window peak out
    {
        current = std::max (current, magnitude);
        const float level = std::max (past, current);
        if (++count == chunkLen)
        {
            chunks[pos] = current;
            pos = (pos + 1) % numChunks;
            current = 0.0f; count = 0;
            past = *std::max_element (std::begin (chunks), std::end (chunks));
        }
        return level;
    }

private:
    float chunks[numChunks] {};
    float current = 0.0f, past = 0.0f;
    int chunkLen = 60, count = 0, pos = 0;
};

// "Range" (gate, expander): the most the signal is turned down. The bottom of
// the knob, -80 dB, means all the way (shown as -inf).
constexpr float kRangeMinDb = -80.0f;
inline bool rangeIsInfinite (float rangeDb) noexcept { return rangeDb <= kRangeMinDb + 0.05f; }

//==============================================================================
// Noise gate. Opens as soon as the input peak reaches the threshold and stays
// open while it is above threshold - hysteresis; once it falls below that, it
// waits for the hold time, then fades down to the range over the release time.
// Attack / release: the time a fade from silent to fully open (and back) takes;
// the gain ramps linearly.
class NoiseGateProcessor : public BuiltinProcessor
{
public:
    NoiseGateProcessor();
    const juce::String getName() const override { return "Noise Gate"; }
    juce::String getTypeId() const override { return "builtin:gate"; }
    void prepareToPlay (double sr, int) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;

    static float closedGain (float rangeDb) { return rangeIsInfinite (rangeDb) ? 0.0f : dbToGain (rangeDb); }

    std::atomic<float> gainReductionDb { 0.0f }; // block maximum, positive dB (100 = muted)
    std::atomic<bool> gateOpen { false };
    LevelMeter inMeter, outMeter;
    std::atomic<bool> historyActive { false };   // set while an editor is open
    AnalyserFifo history;                        // every 10 ms: input peak dB, output peak dB, open (0/1)

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    WindowPeak detector;
    double sampleRate = 48000.0;
    bool open = false;
    int holdLeft = 0;
    float gain = 0.0f;
    int frameLen = 480, framePos = 0;
    float frameIn = 0.0f, frameOut = 0.0f;
};

//==============================================================================
// Downward expander: below the threshold the level drops `ratio` times faster
// than the input (2:1 = 10 dB quieter in, 20 dB quieter out), with a soft knee
// and at most `range` dB of attenuation. Attack = how fast it opens again.
class ExpanderProcessor : public BuiltinProcessor
{
public:
    ExpanderProcessor();
    const juce::String getName() const override { return "Expander"; }
    juce::String getTypeId() const override { return "builtin:expander"; }
    void prepareToPlay (double sr, int) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;

    // Gain in dB (<= 0) the expander settles at for an input level xDb.
    static float staticGain (float xDb, float threshold, float ratio, float knee, float rangeDb);

    std::atomic<float> gainReductionDb { 0.0f }; // for the meter (positive dB, block maximum)
    std::atomic<float> inputPeakDb { -120.0f };  // detector input, this block
    std::atomic<float> currentGrDb { 0.0f };     // gain reduction at the end of the block
    LevelMeter inMeter, outMeter;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    WindowPeak detector;
    double sampleRate = 48000.0;
    float envDb = 0.0f;
};

//==============================================================================
// Voice noise suppression with RNNoise (Xiph's recurrent neural network).
// RNNoise works on 10 ms frames at 48 kHz; other sample rates are resampled
// around it. Latency: 30 ms (one frame of buffering + RNNoise's own 20 ms).
// Optional voice gate: silences the output while RNNoise hears no voice.
class NoiseSuppressorProcessor : public BuiltinProcessor
{
public:
    static constexpr int frameSize = 480;
    static constexpr double modelRate = 48000.0;
    static constexpr int latency48 = 3 * frameSize;

    NoiseSuppressorProcessor();
    ~NoiseSuppressorProcessor() override;
    const juce::String getName() const override { return "Noise Suppression"; }
    juce::String getTypeId() const override { return "builtin:rnnoise"; }
    void prepareToPlay (double sr, int) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;

    double getCurrentSampleRate() const { return sampleRate; }
    bool isAvailable() const { return st[0] != nullptr && st[1] != nullptr; }

    // For the editor
    std::atomic<float> voiceProbability { 0.0f }; // latest frame, 0..1
    std::atomic<bool> gateOpen { true };
    LevelMeter inMeter, outMeter;
    std::atomic<bool> historyActive { false };    // set while an editor is open
    AnalyserFifo history;                         // per frame: voice probability, then gate (0/1)

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    void process48 (float* l, float* r, int n) noexcept; // in place, 48 kHz
    void processFrame() noexcept;

    DenoiseState* st[2] {};
    std::atomic<float>* pAmount = nullptr; std::atomic<float>* pGate = nullptr; std::atomic<float>* pHold = nullptr;
    double sampleRate = 48000.0;

    // 48 kHz frame buffering: samples go into `in` and come out of `out` one frame later
    float in[2][frameSize] {}, out[2][frameSize] {}, wet[2][frameSize] {}, scaled[frameSize] {};
    float dry1[2][frameSize] {}, dry2[2][frameSize] {}; // the previous two input frames (dry path aligned with RNNoise)
    int framePos = 0, holdFrames = 0;
    float gateGain = 1.0f;

    // resampling around the model (only when sampleRate != 48 kHz)
    bool resample = false;
    juce::LagrangeInterpolator down[2], up[2];
    std::vector<float> hostIn[2], buf48[2], out48[2];
    int hostInCount = 0, out48Count = 0;
};
}
