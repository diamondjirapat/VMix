#pragma once
#include "BuiltinProcessors.h"
#include "ui/Theme.h"
#include <juce_dsp/juce_dsp.h>

namespace vm
{
class BuiltinEditorBase : public juce::AudioProcessorEditor
{
public:
    BuiltinEditorBase (BuiltinProcessor& p, const juce::String& title);
    ~BuiltinEditorBase() override;
    void paint (juce::Graphics&) override;

protected:
    using Attachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    Knob& addKnob (const juce::String& label, const juce::String& paramId, const juce::String& suffix = {});

    BuiltinProcessor& proc;
    juce::String title;
    juce::OwnedArray<Knob> knobs;
    juce::OwnedArray<Attachment> attachments;
    Theme lnf;
};

//==============================================================================
// The meter column of the built-in editors: IN, optional GR, OUT. A dB scale
// sits beside the IN and OUT bars, and each bar's level is written above it
// (peak hold for IN / OUT, gain reduction for GR).
class IoMeters : public juce::Component, private juce::Timer
{
public:
    IoMeters (LevelMeter& in, LevelMeter& out, std::atomic<float>* grDb = nullptr);
    int getPreferredWidth() const;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    static constexpr int scaleW = 22, scaleGap = 4, barW = 14, gap = 14, readoutH = 16, labelH = 16;
    Meter inMeter, outMeter;
    std::unique_ptr<GrMeter> gr;
    std::atomic<float>* grSource = nullptr;
    float grHold = 0.0f;
    double grHoldTime = 0.0;
    juce::String inText, outText, grText;
};

//==============================================================================
// FFT spectrum of a sample stream, resampled onto the pixels of a log-frequency
// axis, with peak-style fall-off so it reads smoothly at 30 fps.
class SpectrumAnalyser
{
public:
    static constexpr int order = 12, fftSize = 1 << order; // 4096 points: ~12 Hz bins at 48 kHz

    void pull (AnalyserFifo&);
    // Recomputes the display for numPixels columns; xToFreq maps a column to Hz.
    void update (double sampleRate, int numPixels, const std::function<float (float)>& xToFreq);
    const std::vector<float>& getDisplayDb() const { return display; }
    bool hasSignal() const { return signal; }

private:
    juce::dsp::FFT fft { order };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann, false };
    std::vector<float> ring = std::vector<float> ((size_t) fftSize);
    std::vector<float> work = std::vector<float> ((size_t) fftSize * 2);
    std::vector<float> display, fresh;
    int ringPos = 0;
    bool signal = false;
};

//==============================================================================
class EqEditor : public BuiltinEditorBase, private juce::Timer
{
public:
    explicit EqEditor (EqProcessor&);
    ~EqEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static juce::Colour bandColour (int b);

private:
    void timerCallback() override;
    void selectBand (int b);
    float freqToX (float f) const;
    float xToFreq (float x) const;
    float dbToY (float db) const;
    float yToDb (float y) const;
    float spectrumDbToY (float db) const;
    juce::Point<float> nodePos (int b) const;
    int hitNode (juce::Point<float> p) const;
    void setParam (const juce::String& id, float value);
    void drawSpectrum (juce::Graphics&, const SpectrumAnalyser&, bool filled) const;
    juce::String id (int b, const char* suffix) const { return juce::String (EqProcessor::bandId (b)) + suffix; }

    EqProcessor& eq;
    juce::Rectangle<int> graph;
    juce::OwnedArray<juce::TextButton> bandButtons;
    Knob freqKnob { "FREQ" }, gainKnob { "GAIN", " dB" }, qKnob { "Q" }, outKnob { "OUTPUT", " dB" };
    juce::ToggleButton onToggle { "Enabled" };
    std::unique_ptr<Attachment> freqAtt, gainAtt, qAtt, outAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> onAtt;
    SpectrumAnalyser preSpectrum, postSpectrum;
    int selected = 2, dragging = -1;
};

//==============================================================================
class CompressorEditor : public BuiltinEditorBase, private juce::Timer
{
public:
    explicit CompressorEditor (CompressorProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void timerCallback() override;
    CompressorProcessor& comp;
    IoMeters meters;
    juce::Rectangle<int> curveArea, readout;
    float dotInDb = -120.0f, dotGrDb = 0.0f;
};

//==============================================================================
class LimiterEditor : public BuiltinEditorBase
{
public:
    explicit LimiterEditor (LimiterProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    LimiterProcessor& lim;
    IoMeters meters;
};

//==============================================================================
class NoiseGateEditor : public BuiltinEditorBase, private juce::Timer
{
public:
    explicit NoiseGateEditor (NoiseGateProcessor&);
    ~NoiseGateEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void timerCallback() override;
    float dbToY (float db, juce::Rectangle<float> plot) const;
    NoiseGateProcessor& ng;
    IoMeters meters;
    juce::Rectangle<int> graph;
    static constexpr int historyFrames = 400; // 4 s of 10 ms frames
    static constexpr float floorDb = -80.0f;  // bottom of the graph
    std::vector<float> inDb = std::vector<float> ((size_t) historyFrames, kMinDb);
    std::vector<float> outDb = std::vector<float> ((size_t) historyFrames, kMinDb);
    std::vector<uint8_t> wasOpen = std::vector<uint8_t> ((size_t) historyFrames, 1);
    int head = 0;               // next write position (oldest entry)
    float pending[2] {};        // FIFO carries (input dB, output dB, open) triples
    int pendingCount = 0;
};

//==============================================================================
class ExpanderEditor : public BuiltinEditorBase, private juce::Timer
{
public:
    explicit ExpanderEditor (ExpanderProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void timerCallback() override;
    ExpanderProcessor& expander;
    IoMeters meters;
    juce::Rectangle<int> curveArea, readout;
    float dotInDb = -120.0f, dotGrDb = 0.0f;
};

//==============================================================================
class NoiseSuppressorEditor : public BuiltinEditorBase, private juce::Timer
{
public:
    explicit NoiseSuppressorEditor (NoiseSuppressorProcessor&);
    ~NoiseSuppressorEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void timerCallback() override;
    NoiseSuppressorProcessor& ns;
    IoMeters meters;
    juce::Rectangle<int> graph, footer;
    static constexpr int historyFrames = 400; // 4 s
    std::vector<float> prob = std::vector<float> ((size_t) historyFrames, 0.0f);
    std::vector<uint8_t> gate = std::vector<uint8_t> ((size_t) historyFrames, 1);
    int head = 0;               // next write position (oldest entry)
    float pendingProb = -1.0f;  // FIFO carries (probability, gate) pairs
};
}
