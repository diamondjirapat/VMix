// Opens an effect editor the way the mixer does, closes it with the window's
// close button, reopens it, and reports what each window contains. Then drives
// the effect list with the mouse: drag to reorder, power button, click to edit.
//   EditorTest [snapshot dir]
#include "engine/PluginHost.h"
#include "fx/BuiltinProcessors.h"
#include "fx/BuiltinEditors.h"
#include "ui/FxList.h"
#include <cstdio>

using namespace vm;

static juce::DocumentWindow* findWindow (const juce::String& title)
{
    for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
        if (auto* w = dynamic_cast<juce::DocumentWindow*> (juce::TopLevelWindow::getTopLevelWindow (i)))
            if (w->getName() == title) return w;
    return nullptr;
}

static const char* contentKind (juce::Component* c)
{
    if (dynamic_cast<juce::GenericAudioProcessorEditor*> (c)) return "GENERIC (bug)";
    if (dynamic_cast<EqEditor*> (c)) return "EqEditor";
    if (dynamic_cast<CompressorEditor*> (c)) return "CompressorEditor";
    if (dynamic_cast<LimiterEditor*> (c)) return "LimiterEditor";
    if (dynamic_cast<NoiseGateEditor*> (c)) return "NoiseGateEditor";
    if (dynamic_cast<ExpanderEditor*> (c)) return "ExpanderEditor";
    if (dynamic_cast<NoiseSuppressorEditor*> (c)) return "NoiseSuppressorEditor";
    return "other";
}

static juce::MouseEvent mouseAt (juce::Component& c, juce::Point<float> pos, juce::Point<float> downPos, bool dragged)
{
    const auto now = juce::Time::getCurrentTime();
    return { juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
             juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
             juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY, &c, &c, now, downPos, now, 1, dragged };
}

static void snap (juce::Component& c, const juce::File& dir, const char* name)
{
    if (dir == juce::File()) return;
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f);
    juce::Image framed (juce::Image::ARGB, img.getWidth() + 16, img.getHeight() + 16, true);
    juce::Graphics g (framed);
    g.fillAll (theme::panel2);
    g.drawImageAt (img, 8, 8);
    const auto f = dir.getChildFile (name);
    f.deleteFile();
    juce::FileOutputStream os (f);
    juce::PNGImageFormat().writeImageToStream (framed, os);
}

static int fxListChecks (const juce::File& snapDir)
{
    int failures = 0;
    auto check = [&] (bool ok, const char* what, const juce::String& detail)
    {
        std::printf ("%s  %-52s %s\n", ok ? "PASS" : "FAIL", what, detail.toRawUTF8());
        if (! ok) ++failures;
    };
    auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };

    FxChain chain;
    chain.prepare (48000.0);
    for (auto* t : { "builtin:eq", "builtin:comp", "builtin:limiter", "builtin:gate" })
        chain.insert (BuiltinProcessor::create (t), t);
    auto names = [&]
    {
        juce::StringArray a;
        for (auto& s : chain.getSlots()) a.add (s->getName() + (s->bypassed.load() ? " (off)" : ""));
        return a.joinIntoString (", ");
    };

    FxList list (chain, [] { return 48000.0; }, [] { return juce::String ("List"); });
    list.setSize (270, list.getIdealHeight());
    const float h = (float) FxList::rowH;
    auto rowY = [&] (int row) { return 2.0f + h * (float) row + h * 0.5f; };
    const float nameX = 120.0f, powerX = 30.0f, gripX = 8.0f;
    auto click = [&] (juce::Point<float> p) { list.mouseDown (mouseAt (list, p, p, false)); list.mouseUp (mouseAt (list, p, p, false)); };

    // power button: off, then on again
    click ({ powerX, rowY (2) });
    check (chain.get (2)->bypassed.load() && names() == "Parametric EQ, Compressor, Limiter (off), Noise Gate",
           "power button bypasses the effect", names());
    snap (list, snapDir, "fxlist-bypassed.png");
    click ({ powerX, rowY (2) });
    check (! chain.get (2)->bypassed.load(), "power button turns it back on", names());
    chain.get (1)->bypassed = true;

    // drag the EQ (by its name) below the limiter
    {
        const juce::Point<float> down { nameX, rowY (0) };
        list.mouseDown (mouseAt (list, down, down, false));
        for (float y = rowY (0); y <= rowY (2) + 4.0f; y += 6.0f)
            list.mouseDrag (mouseAt (list, { nameX, y }, down, true));
        snap (list, snapDir, "fxlist-dragging.png");
        list.mouseUp (mouseAt (list, { nameX, rowY (2) + 4.0f }, down, true));
        pump (100);
    }
    check (names() == "Compressor (off), Limiter, Parametric EQ, Noise Gate", "drag a row down to reorder", names());
    check (findWindow ("Parametric EQ  " + u8 ("\xc2\xb7") + "  List") == nullptr, "a drag does not open the editor", {});

    // drag the gate (by its grip) to the top, past the top edge
    {
        const juce::Point<float> down { gripX, rowY (3) };
        list.mouseDown (mouseAt (list, down, down, false));
        for (float y = rowY (3); y >= -30.0f; y -= 6.0f)
            list.mouseDrag (mouseAt (list, { gripX, y }, down, true));
        list.mouseUp (mouseAt (list, { gripX, -30.0f }, down, true));
    }
    check (names() == "Noise Gate, Compressor (off), Limiter, Parametric EQ", "drag a row to the top", names());

    // a small wobble is still a click: opens the editor, order unchanged
    {
        const juce::Point<float> down { nameX, rowY (2) };
        list.mouseDown (mouseAt (list, down, down, false));
        list.mouseDrag (mouseAt (list, down.translated (2.0f, 2.0f), down, true));
        list.mouseUp (mouseAt (list, down.translated (2.0f, 2.0f), down, true));
        pump (250);
    }
    auto* w = findWindow ("Limiter  " + u8 ("\xc2\xb7") + "  List");
    check (w != nullptr && names() == "Noise Gate, Compressor (off), Limiter, Parametric EQ", "click a name opens its editor", names());
    if (w != nullptr) { w->closeButtonPressed(); pump (150); }
    snap (list, snapDir, "fxlist.png");

    for (auto& s : chain.getSlots()) PluginHost::get().closeEditor (s->processor.get());
    chain.clear();
    return failures;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    Theme lnf; juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    auto& host = PluginHost::get();
    host.initialise();
    int failures = 0;
    auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
    for (const char* type : { "builtin:eq", "builtin:comp", "builtin:limiter", "builtin:gate", "builtin:expander", "builtin:rnnoise" })
    {
        auto p = BuiltinProcessor::create (type);
        p->prepareToPlay (48000, 256);
        const juce::String title = juce::String ("test ") + type;
        juce::String kinds;
        for (int cycle = 0; cycle < 3; ++cycle)
        {
            host.openEditor (p.get(), title);   // add, or "edit" later
            pump (250);
            host.openEditor (p.get(), title);   // clicking edit while it is open
            pump (100);
            auto* w = findWindow (title);
            kinds << (w ? contentKind (w->getContentComponent()) : "none") << (cycle < 2 ? ", " : "");
            if (w == nullptr || juce::String (contentKind (w->getContentComponent())).contains ("GENERIC")) ++failures;
            if (w != nullptr) w->closeButtonPressed();
            pump (150);
            if (findWindow (title) != nullptr || p->getActiveEditor() != nullptr) ++failures; // fully closed?
        }
        std::printf ("%-16s 3 open/close cycles: %s\n", type, kinds.toRawUTF8());
    }
    std::printf (failures == 0 ? "PASS  editors reopen correctly and close cleanly\n" : "FAIL  %d problem(s)\n", failures);
    failures += fxListChecks (argc > 1 ? juce::File (argv[1]) : juce::File());
    PluginHost::release();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    return failures == 0 ? 0 : 1;
}
