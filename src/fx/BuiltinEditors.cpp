#include "BuiltinEditors.h"

namespace vm
{
//==============================================================================
BuiltinEditorBase::BuiltinEditorBase (BuiltinProcessor& p, const juce::String& t)
    : juce::AudioProcessorEditor (p), proc (p), title (t)
{
    setLookAndFeel (&lnf);
}

BuiltinEditorBase::~BuiltinEditorBase()
{
    proc.editorBeingDeleted (this); // harmless if the host already did it
    attachments.clear();
    setLookAndFeel (nullptr);
}

void BuiltinEditorBase::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
    g.setColour (theme::text);
    g.setFont (theme::font (15.0f, true));
    g.drawText (title, 16, 10, getWidth() - 32, 22, juce::Justification::centredLeft);
}

Knob& BuiltinEditorBase::addKnob (const juce::String& label, const juce::String& paramId, const juce::String& suffix)
{
    auto* k = knobs.add (new Knob (label, suffix));
    addAndMakeVisible (k);
    attachments.add (new Attachment (proc.apvts, paramId, k->slider));
    return *k;
}

//==============================================================================
// IN / GR / OUT meter column
IoMeters::IoMeters (LevelMeter& in, LevelMeter& out, std::atomic<float>* grDb) : grSource (grDb)
{
    inMeter.setSource (&in);
    outMeter.setSource (&out);
    addAndMakeVisible (inMeter);
    addAndMakeVisible (outMeter);
    if (grDb != nullptr)
    {
        gr = std::make_unique<GrMeter> (*grDb);
        addAndMakeVisible (*gr);
    }
    setInterceptsMouseClicks (false, false);
    startTimerHz (15); // the numbers: often enough to follow, slow enough to read
}

int IoMeters::getPreferredWidth() const
{
    return 2 * (scaleW + scaleGap) + 2 * barW + gap + (gr != nullptr ? barW + gap : 0);
}

void IoMeters::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (readoutH);
    r.removeFromBottom (labelH);
    r.reduce (scaleW + scaleGap, 0);
    inMeter.setBounds (r.removeFromLeft (barW));
    outMeter.setBounds (r.removeFromRight (barW));
    if (gr != nullptr) // it draws its own "GR" label underneath
        gr->setBounds (r.withSizeKeepingCentre (barW, r.getHeight()).withTrimmedBottom (-labelH));
}

void IoMeters::timerCallback()
{
    const juce::String in = formatDb (inMeter.getPeakHoldDb()), out = formatDb (outMeter.getPeakHoldDb());
    juce::String red;
    if (grSource != nullptr)
    {
        // the most gain reduction in the last second (100 dB = muted)
        const float v = grSource->load (std::memory_order_relaxed);
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (v >= grHold || now - grHoldTime > 1.0) { grHold = v; grHoldTime = now; }
        red = grHold >= 99.0f ? u8 ("\xe2\x88\x9e") : juce::String (grHold, 1);
    }
    if (in != inText || out != outText || red != grText)
    {
        inText = in; outText = out; grText = red;
        repaint (0, 0, getWidth(), readoutH);
    }
}

void IoMeters::paint (juce::Graphics& g)
{
    const auto inB = inMeter.getBounds().toFloat(), outB = outMeter.getBounds().toFloat();

    // dB scale on the outer side of the IN and OUT bars (same law as the bars)
    g.setFont (theme::font (9.5f));
    float lastY = -1.0e9f;
    for (float db : { 0.0f, -6.0f, -12.0f, -20.0f, -30.0f, -40.0f, -60.0f })
    {
        const float y = inB.getBottom() - inB.getHeight() * law::dbToPos (db);
        if (y - lastY < 11.0f) continue; // too close to the mark above: leave it out
        lastY = y;
        const juce::String text ((int) db);
        g.setColour (db == 0.0f ? theme::textDim : theme::textFaint);
        g.fillRect (inB.getX() - 3.0f, y - 0.5f, 2.0f, 1.0f);
        g.fillRect (outB.getRight() + 1.0f, y - 0.5f, 2.0f, 1.0f);
        g.drawText (text, juce::Rectangle<float> (inB.getX() - (float) (scaleGap + scaleW), y - 6.0f, (float) scaleW, 12.0f),
                    juce::Justification::centredRight, false);
        g.drawText (text, juce::Rectangle<float> (outB.getRight() + (float) scaleGap, y - 6.0f, (float) scaleW, 12.0f),
                    juce::Justification::centredLeft, false);
    }

    // level read-outs above the bars
    g.setFont (theme::font (10.0f, true));
    auto readout = [&] (juce::Rectangle<float> bar, const juce::String& text, juce::Colour c)
    {
        g.setColour (c);
        g.drawFittedText (text, juce::Rectangle<float> (bar.getCentreX() - 17.0f, 0.0f, 34.0f, (float) readoutH - 3.0f).toNearestInt(),
                          juce::Justification::centred, 1, 0.8f);
    };
    const auto levelColour = [] (float holdDb) { return holdDb > -0.1f ? theme::red : theme::text.withAlpha (0.85f); };
    readout (inB, inText, levelColour (inMeter.getPeakHoldDb()));
    readout (outB, outText, levelColour (outMeter.getPeakHoldDb()));
    if (gr != nullptr)
        readout (gr->getBounds().toFloat(), grText, grHold > 0.3f ? theme::amber : theme::textDim);

    g.setColour (theme::textDim);
    g.setFont (theme::font (10.0f));
    const float ly = (float) (getHeight() - labelH);
    g.drawText ("IN", juce::Rectangle<float> (inB.getCentreX() - 16.0f, ly, 32.0f, (float) labelH), juce::Justification::centred);
    g.drawText ("OUT", juce::Rectangle<float> (outB.getCentreX() - 16.0f, ly, 32.0f, (float) labelH), juce::Justification::centred);
}

//==============================================================================
// Spectrum analyser
void SpectrumAnalyser::pull (AnalyserFifo& f)
{
    f.pullAll ([this] (const float* d, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            ring[(size_t) ringPos] = d[i];
            ringPos = (ringPos + 1) % fftSize;
        }
    });
}

void SpectrumAnalyser::update (double sr, int numPixels, const std::function<float (float)>& xToFreq)
{
    // newest fftSize samples, oldest first
    for (int i = 0; i < fftSize; ++i)
        work[(size_t) i] = ring[(size_t) ((ringPos + i) % fftSize)];
    std::fill (work.begin() + fftSize, work.end(), 0.0f);
    window.multiplyWithWindowingTable (work.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform (work.data(), true);

    // a full-scale sine reads 0 dB: Hann window has coherent gain 0.5
    const float norm = 4.0f / (float) fftSize;
    const int numBins = fftSize / 2;
    const double binHz = sr / fftSize;
    auto binDb = [&] (double b)
    {
        const int i0 = juce::jlimit (0, numBins - 1, (int) b);
        const int i1 = juce::jmin (numBins - 1, i0 + 1);
        const float frac = (float) (b - (double) i0);
        const float mag = work[(size_t) i0] + (work[(size_t) i1] - work[(size_t) i0]) * frac;
        return 20.0f * std::log10 (juce::jmax (1.0e-9f, mag * norm));
    };

    if ((int) display.size() != numPixels) display.assign ((size_t) juce::jmax (0, numPixels), -120.0f);
    if ((int) fresh.size() != numPixels) fresh.assign ((size_t) juce::jmax (0, numPixels), -120.0f);
    signal = false;
    for (int x = 0; x < numPixels; ++x)
    {
        const float f0 = xToFreq ((float) x), f1 = xToFreq ((float) x + 1.0f);
        const double b0 = f0 / binHz, b1 = f1 / binHz;
        float db;
        if (b1 - b0 < 1.0) db = binDb (b0);                       // low end: interpolate
        else
        {                                                          // high end: strongest bin in range
            db = -200.0f;
            for (int b = (int) b0; b <= (int) b1 && b < numBins; ++b)
                db = juce::jmax (db, 20.0f * std::log10 (juce::jmax (1.0e-9f, work[(size_t) b] * norm)));
        }
        db += 3.0f * std::log2 (juce::jmax (1.0f, f0) / 1000.0f);  // +3 dB/oct tilt: music reads ~flat
        fresh[(size_t) x] = db;
    }

    for (int x = 0; x < numPixels; ++x)
    {
        // light smoothing across neighbouring pixels, then over time: quick rise, slow fall
        const float l = fresh[(size_t) juce::jmax (0, x - 1)], c = fresh[(size_t) x], r = fresh[(size_t) juce::jmin (numPixels - 1, x + 1)];
        const float db = 0.25f * l + 0.5f * c + 0.25f * r;
        auto& d = display[(size_t) x];
        d += (db - d) * (db > d ? 0.6f : 0.12f);
        signal |= d > -90.0f;
    }
}

//==============================================================================
// EQ
juce::Colour EqEditor::bandColour (int b)
{
    static const juce::uint32 c[] = { 0xff8b919a, 0xffff8a5b, 0xfff5c542, 0xff3ddc97, 0xff4c9aff, 0xffb57bff };
    return juce::Colour (c[b]);
}

EqEditor::EqEditor (EqProcessor& p) : BuiltinEditorBase (p, "Parametric EQ"), eq (p)
{
    for (int b = 0; b < EqProcessor::numBands; ++b)
    {
        auto* btn = bandButtons.add (new juce::TextButton (EqProcessor::bandLabel (b)));
        btn->setClickingTogglesState (false);
        btn->onClick = [this, b] { selectBand (b); };
        addAndMakeVisible (btn);
    }
    for (auto* k : { &freqKnob, &gainKnob, &qKnob, &outKnob }) addAndMakeVisible (k);
    addAndMakeVisible (onToggle);
    outAtt = std::make_unique<Attachment> (proc.apvts, "output", outKnob.slider);
    outKnob.slider.setDoubleClickReturnValue (true, 0.0);
    selectBand (2);
    setResizable (true, false);
    setResizeLimits (520, 360, 2400, 1600);
    setSize (680, 440);

    eq.analyserActive = true;
    startTimerHz (30);
}

EqEditor::~EqEditor()
{
    eq.analyserActive = false;
}

void EqEditor::selectBand (int b)
{
    selected = b;
    freqAtt.reset(); gainAtt.reset(); qAtt.reset(); onAtt.reset();
    freqAtt = std::make_unique<Attachment> (proc.apvts, id (b, "_freq"), freqKnob.slider);
    qAtt = std::make_unique<Attachment> (proc.apvts, id (b, "_q"), qKnob.slider);
    onAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, id (b, "_on"), onToggle);
    gainKnob.setEnabled (EqProcessor::bandHasGain (b));
    if (EqProcessor::bandHasGain (b))
    {
        gainAtt = std::make_unique<Attachment> (proc.apvts, id (b, "_gain"), gainKnob.slider);
        gainKnob.slider.setDoubleClickReturnValue (true, 0.0);
    }
    const auto col = bandColour (b);
    for (auto* k : { &freqKnob, &gainKnob, &qKnob }) k->slider.setColour (juce::Slider::thumbColourId, col);
    onToggle.setColour (juce::ToggleButton::tickColourId, col);
    for (int i = 0; i < bandButtons.size(); ++i)
    {
        bandButtons[i]->setToggleState (i == b, juce::dontSendNotification);
        bandButtons[i]->setColour (juce::TextButton::buttonOnColourId, bandColour (i).withAlpha (0.85f));
    }
    repaint();
}

void EqEditor::resized()
{
    auto r = getLocalBounds().reduced (16);
    r.removeFromTop (30);
    auto knobsRow = r.removeFromBottom (110);
    r.removeFromBottom (10);
    auto row = r.removeFromBottom (26);
    r.removeFromBottom (12);
    graph = r; // the graph takes all remaining space

    for (auto* b : bandButtons) { b->setBounds (row.removeFromLeft (64)); row.removeFromLeft (6); }
    outKnob.setBounds (knobsRow.removeFromRight (80));
    freqKnob.setBounds (knobsRow.removeFromLeft (84));
    gainKnob.setBounds (knobsRow.removeFromLeft (84));
    qKnob.setBounds (knobsRow.removeFromLeft (84));
    onToggle.setBounds (knobsRow.removeFromLeft (110).withSizeKeepingCentre (110, 24));
}

float EqEditor::freqToX (float f) const { return (float) graph.getX() + (float) graph.getWidth() * std::log (f / 20.0f) / std::log (1000.0f); }
float EqEditor::xToFreq (float x) const { return 20.0f * std::pow (1000.0f, (x - (float) graph.getX()) / (float) graph.getWidth()); }
float EqEditor::dbToY (float db) const  { return (float) graph.getCentreY() - db / 18.0f * (float) graph.getHeight() * 0.5f; }
float EqEditor::yToDb (float y) const   { return ((float) graph.getCentreY() - y) / ((float) graph.getHeight() * 0.5f) * 18.0f; }
// spectrum has its own scale: 0 dB at the top, -90 dB at the bottom
float EqEditor::spectrumDbToY (float db) const { return (float) graph.getY() + (float) graph.getHeight() * juce::jlimit (0.0f, 1.0f, -db / 90.0f); }

juce::Point<float> EqEditor::nodePos (int b) const
{
    const float f = eq.param (id (b, "_freq").toRawUTF8());
    const float g = EqProcessor::bandHasGain (b) ? eq.param (id (b, "_gain").toRawUTF8()) : 0.0f;
    return { freqToX (f), dbToY (g) };
}

int EqEditor::hitNode (juce::Point<float> p) const
{
    int best = -1; float bestD = 12.0f;
    for (int b = 0; b < EqProcessor::numBands; ++b)
    {
        const float d = nodePos (b).getDistanceFrom (p);
        if (d < bestD) { bestD = d; best = b; }
    }
    return best;
}

void EqEditor::setParam (const juce::String& pid, float v)
{
    if (auto* prm = proc.apvts.getParameter (pid))
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

void EqEditor::mouseDown (const juce::MouseEvent& e)
{
    if (! graph.contains (e.getPosition())) return;
    dragging = hitNode (e.position);
    if (dragging >= 0)
    {
        selectBand (dragging);
        for (auto* s : { "_freq", "_gain" })
            if (auto* prm = proc.apvts.getParameter (id (dragging, s))) prm->beginChangeGesture();
        if (! eq.bandOn (dragging)) setParam (id (dragging, "_on"), 1.0f);
    }
}

void EqEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0) return;
    const auto p = e.position;
    setParam (id (dragging, "_freq"), juce::jlimit (20.0f, 20000.0f, xToFreq (juce::jlimit ((float) graph.getX(), (float) graph.getRight(), p.x))));
    if (EqProcessor::bandHasGain (dragging))
        setParam (id (dragging, "_gain"), juce::jlimit (-18.0f, 18.0f, yToDb (p.y)));
}

void EqEditor::mouseUp (const juce::MouseEvent&)
{
    if (dragging >= 0)
        for (auto* s : { "_freq", "_gain" })
            if (auto* prm = proc.apvts.getParameter (id (dragging, s))) prm->endChangeGesture();
    dragging = -1;
}

void EqEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int b = hitNode (e.position);
    if (b >= 0) setParam (id (b, "_on"), eq.bandOn (b) ? 0.0f : 1.0f);
}

void EqEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! graph.contains (e.getPosition())) return;
    const int hit = hitNode (e.position);
    const int b = hit >= 0 ? hit : selected;
    const float q = eq.param (id (b, "_q").toRawUTF8());
    setParam (id (b, "_q"), juce::jlimit (0.1f, 10.0f, q * std::pow (1.15f, w.deltaY * 4.0f)));
}

void EqEditor::timerCallback()
{
    const double sr = eq.getCurrentSampleRate();
    const auto toFreq = [this] (float px) { return xToFreq ((float) graph.getX() + px); };
    preSpectrum.pull (eq.preFifo);
    postSpectrum.pull (eq.postFifo);
    preSpectrum.update (sr, graph.getWidth(), toFreq);
    postSpectrum.update (sr, graph.getWidth(), toFreq);
    repaint (graph.expanded (12));
}

void EqEditor::drawSpectrum (juce::Graphics& g, const SpectrumAnalyser& s, bool filled) const
{
    const auto& d = s.getDisplayDb();
    if (d.empty() || ! s.hasSignal()) return;
    juce::Path p;
    const float bottom = (float) graph.getBottom();
    p.startNewSubPath ((float) graph.getX(), bottom);
    for (size_t i = 0; i < d.size(); ++i)
        p.lineTo ((float) graph.getX() + (float) i, spectrumDbToY (d[i]));
    p.lineTo ((float) graph.getRight(), bottom);
    p.closeSubPath();

    if (filled)
    {
        g.setGradientFill (juce::ColourGradient (theme::accent.withAlpha (0.24f), 0.0f, (float) graph.getY(),
                                                 theme::accent.withAlpha (0.02f), 0.0f, bottom, false));
        g.fillPath (p);
        g.setColour (theme::accent.withAlpha (0.45f));
        g.strokePath (p, juce::PathStrokeType (1.0f));
    }
    else
    {
        g.setColour (theme::textDim.withAlpha (0.35f));
        g.strokePath (p, juce::PathStrokeType (1.0f));
    }
}

void EqEditor::paint (juce::Graphics& g)
{
    BuiltinEditorBase::paint (g);
    const double sr = eq.getCurrentSampleRate();

    g.setColour (theme::panel);
    g.fillRoundedRectangle (graph.toFloat(), 8.0f);

    g.saveState();
    g.reduceClipRegion (graph);

    // live spectrum: faint line = before the EQ, filled = after the EQ
    drawSpectrum (g, preSpectrum, false);
    drawSpectrum (g, postSpectrum, true);

    g.setFont (theme::font (10.0f));
    for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = freqToX (f);
        g.setColour (theme::line.withAlpha (0.6f));
        g.drawVerticalLine ((int) x, (float) graph.getY(), (float) graph.getBottom());
        g.setColour (theme::textFaint);
        g.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f),
                    (int) x + 3, graph.getBottom() - 15, 30, 12, juce::Justification::left);
    }
    for (float db : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
    {
        const float y = dbToY (db);
        g.setColour (db == 0.0f ? theme::line.brighter (0.2f) : theme::line.withAlpha (0.6f));
        g.drawHorizontalLine ((int) y, (float) graph.getX(), (float) graph.getRight());
        g.setColour (theme::textFaint);
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), graph.getX() + 4, (int) y - 13, 30, 12, juce::Justification::left);
    }

    BiquadCoeffs cs[EqProcessor::numBands];
    bool on[EqProcessor::numBands];
    for (int b = 0; b < EqProcessor::numBands; ++b) { cs[b] = eq.coeffsFor (b, sr); on[b] = eq.bandOn (b); }
    const float outDb = eq.param ("output");

    // selected band's own contribution, faint fill
    {
        juce::Path p;
        for (int x = graph.getX(); x <= graph.getRight(); x += 2)
        {
            const float y = dbToY ((float) cs[selected].magnitudeDb (xToFreq ((float) x), sr));
            if (x == graph.getX()) p.startNewSubPath ((float) x, y); else p.lineTo ((float) x, y);
        }
        p.lineTo ((float) graph.getRight(), dbToY (0)); p.lineTo ((float) graph.getX(), dbToY (0)); p.closeSubPath();
        g.setColour (bandColour (selected).withAlpha (on[selected] ? 0.12f : 0.04f));
        g.fillPath (p);
    }

    juce::Path curve;
    for (int x = graph.getX(); x <= graph.getRight(); ++x)
    {
        const double f = xToFreq ((float) x);
        double db = outDb;
        for (int b = 0; b < EqProcessor::numBands; ++b) if (on[b]) db += cs[b].magnitudeDb (f, sr);
        const float y = dbToY ((float) db);
        if (x == graph.getX()) curve.startNewSubPath ((float) x, y); else curve.lineTo ((float) x, y);
    }
    g.setColour (theme::text);
    g.strokePath (curve, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.restoreState();

    for (int b = 0; b < EqProcessor::numBands; ++b)
    {
        const auto p = nodePos (b);
        const float r = b == selected ? 7.0f : 5.5f;
        auto c = bandColour (b);
        if (! on[b]) c = c.withAlpha (0.35f);
        g.setColour (c);
        g.fillEllipse (p.x - r, p.y - r, r * 2, r * 2);
        if (b == selected) { g.setColour (theme::text); g.drawEllipse (p.x - r - 2, p.y - r - 2, r * 2 + 4, r * 2 + 4, 1.2f); }
    }
}

//==============================================================================
// Compressor
CompressorEditor::CompressorEditor (CompressorProcessor& p)
    : BuiltinEditorBase (p, "Compressor"), comp (p), meters (p.inMeter, p.outMeter, &p.gainReductionDb)
{
    addKnob ("THRESHOLD", "threshold", " dB");
    addKnob ("RATIO", "ratio", ":1");
    addKnob ("KNEE", "knee", " dB");
    addKnob ("MAKEUP", "makeup", " dB");
    addKnob ("ATTACK", "attack", " ms");
    addKnob ("RELEASE", "release", " ms");
    addKnob ("MIX", "mix", " %");
    addAndMakeVisible (meters);
    setResizable (true, false);
    setResizeLimits (600, 300, 2400, 1600);
    setSize (720, 330);
    startTimerHz (30);
}

void CompressorEditor::timerCallback()
{
    // dot: fast rise, ~30 dB/s fall so it is readable
    const float in = comp.inputPeakDb.load();
    dotInDb = in > dotInDb ? in : juce::jmax (in, dotInDb - 1.0f);
    dotGrDb = comp.currentGrDb.load();
    repaint (curveArea.getUnion (readout).expanded (10));
}

void CompressorEditor::resized()
{
    auto r = getLocalBounds().reduced (16);
    r.removeFromTop (30);
    meters.setBounds (r.removeFromRight (meters.getPreferredWidth()));
    r.removeFromRight (12);

    const int side = juce::jmin (r.getHeight() - 20, r.getWidth() / 2, 420);
    auto left = r.removeFromLeft (side);
    curveArea = left.removeFromTop (side);
    readout = left.removeFromTop (20);
    r.removeFromLeft (16);
    const int kw = r.getWidth() / 4, kh = juce::jmin (120, r.getHeight() / 2);
    for (int i = 0; i < knobs.size(); ++i)
        knobs[i]->setBounds (r.getX() + (i % 4) * kw, r.getY() + (i / 4) * kh, kw, kh);
}

void CompressorEditor::paint (juce::Graphics& g)
{
    BuiltinEditorBase::paint (g);
    auto a = curveArea.toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (a, 8.0f);
    const float t = comp.param ("threshold"), ra = comp.param ("ratio"), k = comp.param ("knee");
    auto map = [&] (float xDb, float yDb)
    {
        return juce::Point<float> (a.getX() + (juce::jlimit (-60.0f, 0.0f, xDb) + 60.0f) / 60.0f * a.getWidth(),
                                   a.getBottom() - (juce::jlimit (-60.0f, 0.0f, yDb) + 60.0f) / 60.0f * a.getHeight());
    };
    g.setColour (theme::line);
    for (float d : { -48.0f, -36.0f, -24.0f, -12.0f })
    {
        g.drawHorizontalLine ((int) map (0, d).y, a.getX(), a.getRight());
        g.drawVerticalLine ((int) map (d, 0).x, a.getY(), a.getBottom());
    }
    g.setColour (theme::textFaint);
    g.drawLine ({ map (-60, -60), map (0, 0) }, 1.0f);

    // threshold marker
    g.setColour (theme::accent.withAlpha (0.25f));
    g.drawVerticalLine ((int) map (t, 0).x, a.getY(), a.getBottom());

    juce::Path p;
    for (float x = -60.0f; x <= 0.0f; x += 0.5f)
    {
        auto pt = map (x, CompressorProcessor::staticCurve (x, t, ra, k));
        if (x == -60.0f) p.startNewSubPath (pt); else p.lineTo (pt);
    }
    g.setColour (theme::accent);
    g.strokePath (p, juce::PathStrokeType (2.0f));

    // live level: x = input level, y = level after the gain reduction actually applied
    // (sits on the curve when settled, below it while the compressor releases)
    juce::String readText = "IN  " + u8 ("-\xe2\x88\x9e");
    if (dotInDb > -60.0f)
    {
        const auto dot = map (dotInDb, dotInDb - dotGrDb);
        g.setColour (theme::text.withAlpha (0.18f));
        g.drawVerticalLine ((int) dot.x, dot.y, a.getBottom());
        g.drawHorizontalLine ((int) dot.y, a.getX(), dot.x);
        const bool compressing = dotGrDb > 0.3f;
        const auto c = compressing ? theme::amber : theme::text;
        g.setColour (c.withAlpha (0.25f));
        g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre (dot));
        g.setColour (c);
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (dot));
        readText = "IN  " + juce::String (dotInDb, 1) + " dB";
    }
    g.setFont (theme::font (11.0f));
    g.setColour (theme::textDim);
    g.drawText (readText, readout.withTrimmedTop (4), juce::Justification::centredLeft);
    g.setColour (dotGrDb > 0.3f ? theme::amber : theme::textDim);
    g.drawText ("GR  " + juce::String (dotGrDb, 1) + " dB", readout.withTrimmedTop (4), juce::Justification::centredRight);
}

//==============================================================================
// Limiter
LimiterEditor::LimiterEditor (LimiterProcessor& p)
    : BuiltinEditorBase (p, "Limiter"), lim (p), meters (p.inMeter, p.outMeter, &p.gainReductionDb)
{
    addKnob ("INPUT", "input", " dB");
    addKnob ("CEILING", "ceiling", " dB");
    addKnob ("RELEASE", "release", " ms");
    addAndMakeVisible (meters);
    setResizable (true, false);
    setResizeLimits (440, 240, 2400, 1600);
    setSize (480, 260);
}

void LimiterEditor::resized()
{
    auto r = getLocalBounds().reduced (16);
    r.removeFromTop (30);
    r.removeFromBottom (18); // footnote
    meters.setBounds (r.removeFromRight (meters.getPreferredWidth()));
    r.removeFromRight (12);
    const int kw = r.getWidth() / 3;
    const int kh = juce::jmin (130, r.getHeight());
    for (int i = 0; i < knobs.size(); ++i)
        knobs[i]->setBounds (r.getX() + i * kw, r.getCentreY() - kh / 2, kw, kh);
}

void LimiterEditor::paint (juce::Graphics& g)
{
    BuiltinEditorBase::paint (g);
    g.setFont (theme::font (10.0f));
    g.setColour (theme::textFaint);
    g.drawText (u8 ("1.5 ms look-ahead  \xc2\xb7  brick-wall peak limiting"), 16, getHeight() - 26, 300, 14, juce::Justification::centredLeft);
}

//==============================================================================
// Noise gate
NoiseGateEditor::NoiseGateEditor (NoiseGateProcessor& p)
    : BuiltinEditorBase (p, "Noise Gate"), ng (p), meters (p.inMeter, p.outMeter, &p.gainReductionDb)
{
    addKnob ("THRESHOLD", "threshold", " dB");
    addKnob ("HYSTERESIS", "hysteresis", " dB");
    addKnob ("RANGE", "range", " dB");
    addKnob ("ATTACK", "attack", " ms");
    addKnob ("HOLD", "hold", " ms");
    addKnob ("RELEASE", "release", " ms");
    knobs[0]->slider.setTooltip ("The gate opens when the input peak reaches this level");
    knobs[1]->slider.setTooltip ("Once open, it closes only below the threshold minus this much (stops it chattering)");
    knobs[2]->slider.setTooltip (u8 ("How far the closed gate turns the signal down (-\xe2\x88\x9e = silence)"));
    knobs[3]->slider.setTooltip ("Fade-in time when the gate opens");
    knobs[4]->slider.setTooltip ("How long the gate stays open after the level drops");
    knobs[5]->slider.setTooltip ("Fade-out time when the gate closes");
    addAndMakeVisible (meters);
    ng.history.pullAll ([] (const float*, int) {}); // drop anything stale
    ng.historyActive = true;
    setResizable (true, false);
    setResizeLimits (640, 340, 2400, 1600);
    setSize (700, 400);
    startTimerHz (30);
}

NoiseGateEditor::~NoiseGateEditor()
{
    ng.historyActive = false;
}

void NoiseGateEditor::timerCallback()
{
    ng.history.pullAll ([this] (const float* d, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            if (pendingCount < 2) { pending[pendingCount++] = d[i]; continue; }
            inDb[(size_t) head] = pending[0];
            outDb[(size_t) head] = pending[1];
            wasOpen[(size_t) head] = d[i] > 0.5f ? 1 : 0;
            head = (head + 1) % historyFrames;
            pendingCount = 0;
        }
    });
    repaint (graph.expanded (2, 24));
}

void NoiseGateEditor::resized()
{
    auto r = getLocalBounds().reduced (16);
    r.removeFromTop (30);
    meters.setBounds (r.removeFromRight (meters.getPreferredWidth()));
    r.removeFromRight (14);

    const int knobH = juce::jlimit (96, 130, r.getHeight() / 2);
    auto knobRow = r.removeFromBottom (knobH);
    r.removeFromBottom (10);
    graph = r.withTrimmedTop (18); // room for the caption
    const int kw = knobRow.getWidth() / knobs.size();
    for (int i = 0; i < knobs.size(); ++i)
        knobs[i]->setBounds (knobRow.getX() + i * kw, knobRow.getY(), kw, knobRow.getHeight());
}

float NoiseGateEditor::dbToY (float db, juce::Rectangle<float> plot) const
{
    return plot.getY() + plot.getHeight() * juce::jlimit (0.0f, 1.0f, db / floorDb);
}

void NoiseGateEditor::paint (juce::Graphics& g)
{
    BuiltinEditorBase::paint (g);
    const float threshold = ng.param ("threshold");
    const float closeAt = threshold - ng.param ("hysteresis");
    const bool open = ng.gateOpen.load();

    // caption: legend + live state
    auto cap = graph.withHeight (16).translated (0, -20).toFloat();
    const auto capFont = theme::font (11.0f, true);
    g.setFont (capFont);
    float x = cap.getX();
    g.setColour (theme::text.withAlpha (0.45f));
    g.fillRect (x, cap.getCentreY() - 0.75f, 12.0f, 1.5f);
    x += 17.0f;
    g.setColour (theme::textDim);
    g.drawText ("INPUT", cap.withLeft (x), juce::Justification::centredLeft);
    x += juce::GlyphArrangement::getStringWidth (capFont, "INPUT") + 16.0f;
    g.setColour (theme::green.withAlpha (0.8f));
    g.fillRoundedRectangle (x, cap.getCentreY() - 4.0f, 8.0f, 8.0f, 2.0f);
    x += 13.0f;
    g.setColour (theme::textDim);
    g.drawText ("OUTPUT", cap.withLeft (x), juce::Justification::centredLeft);
    g.setColour (open ? theme::green : theme::red);
    g.drawText (open ? "GATE OPEN" : "GATE CLOSED", cap, juce::Justification::centredRight);

    // graph
    auto area = graph.toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (area, 6.0f);
    auto plot = area.reduced (1.0f, 4.0f);

    g.setFont (theme::font (10.0f));
    for (float db : { -20.0f, -40.0f, -60.0f })
    {
        const float y = dbToY (db, plot);
        g.setColour (theme::line);
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX() + 4.0f, plot.getRight() - 4.0f);
        g.setColour (theme::textFaint);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (plot.getRight() - 36.0f, y - 13.0f, 30.0f, 12.0f),
                    juce::Justification::centredRight);
    }

    const float dx = plot.getWidth() / (float) (historyFrames - 1);
    auto xOf = [&] (int i) { return plot.getX() + (float) i * dx; };
    auto idx = [&] (int i) { return (size_t) ((head + i) % historyFrames); };
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (graph.reduced (1));

        // stretches where the gate was closed (one rectangle per run)
        g.setColour (theme::red.withAlpha (0.10f));
        for (int i = 0; i < historyFrames;)
        {
            if (wasOpen[idx (i)] != 0) { ++i; continue; }
            int j = i;
            while (j < historyFrames && wasOpen[idx (j)] == 0) ++j;
            const float x0 = juce::jmax (plot.getX(), xOf (i) - dx * 0.5f), x1 = juce::jmin (plot.getRight(), xOf (j - 1) + dx * 0.5f);
            g.fillRect (x0, area.getY(), x1 - x0, area.getHeight());
            i = j;
        }

        juce::Path inLine, outLine, outFill;
        for (int i = 0; i < historyFrames; ++i)
        {
            const float px = xOf (i), yi = dbToY (inDb[idx (i)], plot), yo = dbToY (outDb[idx (i)], plot);
            if (i == 0) { inLine.startNewSubPath (px, yi); outLine.startNewSubPath (px, yo); outFill.startNewSubPath (px, plot.getBottom()); }
            else        { inLine.lineTo (px, yi); outLine.lineTo (px, yo); }
            outFill.lineTo (px, yo);
        }
        outFill.lineTo (plot.getRight(), plot.getBottom());
        outFill.closeSubPath();
        g.setColour (theme::text.withAlpha (0.45f));
        g.strokePath (inLine, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setGradientFill (juce::ColourGradient (theme::green.withAlpha (0.30f), 0.0f, plot.getY(),
                                                 theme::green.withAlpha (0.03f), 0.0f, plot.getBottom(), false));
        g.fillPath (outFill);
        g.setColour (theme::green.withAlpha (0.9f));
        g.strokePath (outLine, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // thresholds: opens at the upper line, closes below the lower one
        auto dashed = [&] (float db, float alpha, const juce::String& label, bool labelAbove)
        {
            const float y = dbToY (db, plot);
            juce::Path dash;
            dash.startNewSubPath (plot.getX(), y);
            dash.lineTo (plot.getRight(), y);
            const float pattern[] = { 5.0f, 4.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dash, dash, pattern, 2);
            g.setColour (theme::amber.withAlpha (alpha));
            g.fillPath (dash);
            const auto font = theme::font (10.0f, true);
            const auto text = label + "  " + juce::String (db, 1) + " dB";
            const juce::Rectangle<float> box (plot.getX() + 4.0f, labelAbove ? y - 15.0f : y + 2.0f,
                                              juce::GlyphArrangement::getStringWidth (font, text) + 8.0f, 13.0f);
            g.setColour (theme::panel.withAlpha (0.85f)); // keep it readable over the level lines
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (theme::amber.withAlpha (alpha));
            g.setFont (font);
            g.drawText (text, box.withTrimmedLeft (4.0f), juce::Justification::centredLeft);
        };
        const bool split = closeAt < threshold - 0.05f;
        if (split) dashed (closeAt, 0.5f, "close", false);
        dashed (threshold, 0.9f, split ? "open" : "threshold", true);
    }
}

//==============================================================================
// Expander
ExpanderEditor::ExpanderEditor (ExpanderProcessor& p)
    : BuiltinEditorBase (p, "Expander"), expander (p), meters (p.inMeter, p.outMeter, &p.gainReductionDb)
{
    addKnob ("THRESHOLD", "threshold", " dB");
    addKnob ("RATIO", "ratio", ":1");
    addKnob ("KNEE", "knee", " dB");
    addKnob ("RANGE", "range", " dB");
    addKnob ("ATTACK", "attack", " ms");
    addKnob ("RELEASE", "release", " ms");
    knobs[0]->slider.setTooltip ("Below this level the signal is turned down");
    knobs[1]->slider.setTooltip ("2:1 = every dB below the threshold comes out 2 dB lower");
    knobs[3]->slider.setTooltip (u8 ("The most it turns the signal down (-\xe2\x88\x9e = no limit)"));
    knobs[4]->slider.setTooltip ("How fast it opens up when the level rises");
    knobs[5]->slider.setTooltip ("How fast it turns down when the level falls");
    addAndMakeVisible (meters);
    setResizable (true, false);
    setResizeLimits (600, 300, 2400, 1600);
    setSize (720, 330);
    startTimerHz (30);
}

void ExpanderEditor::timerCallback()
{
    const float in = expander.inputPeakDb.load();
    dotInDb = in > dotInDb ? in : juce::jmax (in, dotInDb - 1.0f);
    dotGrDb = expander.currentGrDb.load();
    repaint (curveArea.getUnion (readout).expanded (10));
}

void ExpanderEditor::resized()
{
    auto r = getLocalBounds().reduced (16);
    r.removeFromTop (30);
    meters.setBounds (r.removeFromRight (meters.getPreferredWidth()));
    r.removeFromRight (12);

    const int side = juce::jmin (r.getHeight() - 20, r.getWidth() / 2, 420);
    auto left = r.removeFromLeft (side);
    curveArea = left.removeFromTop (side);
    readout = left.removeFromTop (20);
    r.removeFromLeft (16);
    const int kw = r.getWidth() / 4, kh = juce::jmin (120, r.getHeight() / 2);
    for (int i = 0; i < knobs.size(); ++i)
        knobs[i]->setBounds (r.getX() + (i % 4) * kw, r.getY() + (i / 4) * kh, kw, kh);
}

void ExpanderEditor::paint (juce::Graphics& g)
{
    BuiltinEditorBase::paint (g);
    auto a = curveArea.toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (a, 8.0f);
    const float t = expander.param ("threshold"), ra = expander.param ("ratio");
    const float k = expander.param ("knee"), range = expander.param ("range");
    constexpr float lo = -80.0f; // both axes: -80 .. 0 dB
    auto map = [&] (float xDb, float yDb)
    {
        return juce::Point<float> (a.getX() + (juce::jlimit (lo, 0.0f, xDb) - lo) / -lo * a.getWidth(),
                                   a.getBottom() - (juce::jlimit (lo, 0.0f, yDb) - lo) / -lo * a.getHeight());
    };
    g.setColour (theme::line);
    for (float d : { -60.0f, -40.0f, -20.0f })
    {
        g.drawHorizontalLine ((int) map (0, d).y, a.getX(), a.getRight());
        g.drawVerticalLine ((int) map (d, 0).x, a.getY(), a.getBottom());
    }
    g.setColour (theme::textFaint);
    g.drawLine ({ map (lo, lo), map (0, 0) }, 1.0f);
    g.setFont (theme::font (10.0f));
    for (float d : { -60.0f, -40.0f, -20.0f })
        g.drawText (juce::String ((int) d), juce::Rectangle<float> (map (d, 0).x + 3.0f, a.getBottom() - 15.0f, 30.0f, 12.0f),
                    juce::Justification::centredLeft);

    // threshold marker
    g.setColour (theme::accent.withAlpha (0.25f));
    g.drawVerticalLine ((int) map (t, 0).x, a.getY(), a.getBottom());

    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (curveArea);
        juce::Path p;
        for (float x = lo; x <= 0.0f; x += 0.25f)
        {
            // past the bottom the curve keeps going: let the clip cut it at the edge
            const float y = x + ExpanderProcessor::staticGain (x, t, ra, k, range);
            const juce::Point<float> pt (map (x, 0).x, a.getBottom() - (y - lo) / -lo * a.getHeight());
            if (x == lo) p.startNewSubPath (pt); else p.lineTo (pt);
        }
        g.setColour (theme::accent);
        g.strokePath (p, juce::PathStrokeType (2.0f));
    }

    // live level: x = input level, y = level after the gain reduction actually applied
    juce::String readText = "IN  " + u8 ("-\xe2\x88\x9e");
    if (dotInDb > lo)
    {
        const auto dot = map (dotInDb, dotInDb - dotGrDb);
        g.setColour (theme::text.withAlpha (0.18f));
        g.drawVerticalLine ((int) dot.x, dot.y, a.getBottom());
        g.drawHorizontalLine ((int) dot.y, a.getX(), dot.x);
        const bool expanding = dotGrDb > 0.3f;
        const auto c = expanding ? theme::amber : theme::text;
        g.setColour (c.withAlpha (0.25f));
        g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre (dot));
        g.setColour (c);
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (dot));
        readText = "IN  " + juce::String (dotInDb, 1) + " dB";
    }
    g.setFont (theme::font (11.0f));
    g.setColour (theme::textDim);
    g.drawText (readText, readout.withTrimmedTop (4), juce::Justification::centredLeft);
    g.setColour (dotGrDb > 0.3f ? theme::amber : theme::textDim);
    g.drawText ("GR  " + (dotGrDb >= 99.0f ? u8 ("\xe2\x88\x9e") : juce::String (dotGrDb, 1)) + " dB",
                readout.withTrimmedTop (4), juce::Justification::centredRight);
}

//==============================================================================
NoiseSuppressorEditor::NoiseSuppressorEditor (NoiseSuppressorProcessor& p)
    : BuiltinEditorBase (p, "Noise Suppression"), ns (p), meters (p.inMeter, p.outMeter)
{
    addKnob ("REDUCTION", "amount");
    addKnob ("VOICE GATE", "gate");
    addKnob ("GATE HOLD", "hold");
    knobs[0]->slider.setTooltip ("How much of the noise RNNoise removes (100 % = all of it)");
    knobs[1]->slider.setTooltip ("Silence the output while the voice probability is below this (Off = never)");
    knobs[2]->slider.setTooltip ("How long the gate stays open after speech");
    addAndMakeVisible (meters);
    ns.history.pullAll ([] (const float*, int) {}); // drop anything stale
    ns.historyActive = true;
    setResizable (true, false);
    setResizeLimits (480, 300, 2400, 1600);
    setSize (600, 340);
    startTimerHz (30);
}

NoiseSuppressorEditor::~NoiseSuppressorEditor()
{
    ns.historyActive = false;
}

void NoiseSuppressorEditor::timerCallback()
{
    ns.history.pullAll ([this] (const float* d, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            if (pendingProb < 0.0f) { pendingProb = d[i]; continue; }
            prob[(size_t) head] = pendingProb;
            gate[(size_t) head] = d[i] > 0.5f ? 1 : 0;
            head = (head + 1) % historyFrames;
            pendingProb = -1.0f;
        }
    });
    repaint (graph.expanded (2, 24));
}

void NoiseSuppressorEditor::resized()
{
    auto r = getLocalBounds().reduced (16);
    r.removeFromTop (30);
    footer = r.removeFromBottom (16);
    r.removeFromBottom (4);
    meters.setBounds (r.removeFromRight (meters.getPreferredWidth()));
    r.removeFromRight (14);

    const int knobH = juce::jlimit (96, 130, r.getHeight() / 2);
    auto knobRow = r.removeFromBottom (knobH);
    r.removeFromBottom (10);
    graph = r.withTrimmedTop (18); // room for the caption
    const int kw = knobRow.getWidth() / 3;
    for (int i = 0; i < knobs.size(); ++i)
        knobs[i]->setBounds (knobRow.getX() + i * kw, knobRow.getY(), kw, knobRow.getHeight());
}

void NoiseSuppressorEditor::paint (juce::Graphics& g)
{
    BuiltinEditorBase::paint (g);
    const float threshold = ns.param ("gate") * 0.01f;
    const bool gateOn = threshold > 0.0f;
    const bool open = ns.gateOpen.load();
    const float now = ns.voiceProbability.load();

    // caption + live state
    auto cap = graph.withHeight (16).translated (0, -20);
    g.setFont (theme::font (11.0f, true));
    g.setColour (theme::textDim);
    g.drawText ("VOICE PROBABILITY", cap, juce::Justification::centredLeft);
    juce::String state = juce::String (juce::roundToInt (now * 100.0f)) + " %";
    if (gateOn) state << (open ? "   GATE OPEN" : "   GATE CLOSED");
    g.setColour (gateOn && ! open ? theme::red : now >= 0.5f ? theme::green : theme::textDim);
    g.drawText (state, cap, juce::Justification::centredRight);

    // graph
    auto gr = graph.toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (gr, 6.0f);
    auto plot = gr.reduced (1.0f, 4.0f);
    g.setColour (theme::line);
    for (float f : { 0.25f, 0.5f, 0.75f })
        g.drawHorizontalLine (juce::roundToInt (plot.getBottom() - f * plot.getHeight()), plot.getX() + 4.0f, plot.getRight() - 4.0f);

    const float dx = plot.getWidth() / (float) (historyFrames - 1);
    auto xOf = [&] (int i) { return plot.getX() + (float) i * dx; };
    auto yOf = [&] (float p) { return plot.getBottom() - juce::jlimit (0.0f, 1.0f, p) * plot.getHeight(); };

    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (graph.reduced (1));
        // stretches where the gate was closed
        if (gateOn)
        {
            g.setColour (theme::red.withAlpha (0.10f));
            for (int i = 0; i < historyFrames; ++i)
                if (gate[(size_t) ((head + i) % historyFrames)] == 0)
                    g.fillRect (xOf (i) - dx * 0.5f, plot.getY() - 4.0f, dx + 0.5f, plot.getHeight() + 8.0f);
        }
        juce::Path line, fill;
        for (int i = 0; i < historyFrames; ++i)
        {
            const float x = xOf (i), y = yOf (prob[(size_t) ((head + i) % historyFrames)]);
            if (i == 0) { line.startNewSubPath (x, y); fill.startNewSubPath (x, plot.getBottom()); }
            else line.lineTo (x, y);
            fill.lineTo (x, y);
        }
        fill.lineTo (plot.getRight(), plot.getBottom());
        fill.closeSubPath();
        g.setGradientFill (juce::ColourGradient (theme::green.withAlpha (0.30f), 0.0f, plot.getY(),
                                                 theme::green.withAlpha (0.03f), 0.0f, plot.getBottom(), false));
        g.fillPath (fill);
        g.setColour (theme::green.withAlpha (0.9f));
        g.strokePath (line, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (gateOn)
        {
            const float y = yOf (threshold);
            juce::Path dash;
            dash.startNewSubPath (plot.getX(), y);
            dash.lineTo (plot.getRight(), y);
            const float pattern[] = { 5.0f, 4.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dash, dash, pattern, 2);
            g.setColour (theme::amber.withAlpha (0.85f));
            g.fillPath (dash);
            g.setFont (theme::font (10.0f, true));
            g.drawText ("gate", juce::Rectangle<float> (plot.getX() + 6.0f, y - 14.0f, 60.0f, 12.0f), juce::Justification::centredLeft);
        }
    }

    g.setFont (theme::font (10.0f));
    juce::String foot = u8 ("RNNoise  \xc2\xb7  30 ms latency  \xc2\xb7  made for voice");
    const double sr = ns.getCurrentSampleRate();
    if (std::abs (sr - NoiseSuppressorProcessor::modelRate) > 0.5)
        foot << u8 ("  \xc2\xb7  resampled from ") << juce::String (sr / 1000.0, 1) << " kHz";
    if (! ns.isAvailable()) foot = "RNNoise could not start: audio passes through unchanged";
    g.setColour (ns.isAvailable() ? theme::textFaint : theme::red);
    g.drawText (foot, footer, juce::Justification::centredLeft);
}
}
