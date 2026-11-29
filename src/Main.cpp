#include "ui/MainComponent.h"
#include "engine/PluginHost.h"
#include "platform/SingleInstance.h"
#include "platform/Tray.h"
#include <csignal>

namespace
{
std::atomic<bool> quitRequested { false };
void onSignal (int) { quitRequested = true; }

const char* usage =
    "Usage: VMix [option]\n"
    "  (none)          start, or show the window of the running mixer\n"
    "  --background    start without opening the window (audio keeps running)\n"
    "  --show          show the window of the running mixer\n"
    "  --hide          hide the window (the mixer keeps running)\n"
    "  --toggle        show or hide the window (handy for a keyboard shortcut)\n"
    "  --quit          quit the running mixer\n";
}

namespace vm
{
class MainWindow : public juce::DocumentWindow
{
public:
    MainWindow (Core& core, AppControl& app)
        : juce::DocumentWindow (kAppName, theme::bg, juce::DocumentWindow::allButtons), control (app), core_ (core)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new MainComponent (core, app), true);
        setResizable (true, false);
        setResizeLimits (760, 420, 5000, 3000);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void closeButtonPressed() override
    {
        if (core_.runInBackground()) control.hideWindow();
        else control.quitApp();
    }

private:
    AppControl& control;
    Core& core_;
};

class Application : public juce::JUCEApplication, public AppControl, private juce::Timer
{
public:
    const juce::String getApplicationName() override    { return kAppName; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override          { return true; } // handled by SingleInstance

    void initialise (const juce::String& args) override
    {
        const auto tokens = juce::StringArray::fromTokens (args, true);
        if (tokens.contains ("--help") || tokens.contains ("-h")) { std::fputs (usage, stdout); quit(); return; }

        // Developer option: render the UI for a session file without audio, then quit.
        //   --preview <session.xml> <out.png> [--drag-demo | --drag-rows]
        if (const int i = tokens.indexOf ("--preview"); i >= 0 && i + 2 < tokens.size())
        {
            const int demo = tokens.contains ("--drag-rows") ? 2 : tokens.contains ("--drag-demo") ? 1 : 0;
            runPreview (juce::File (tokens[i + 1].unquoted()), juce::File (tokens[i + 2].unquoted()), demo);
            return;
        }

        // Already running? Hand over the request and leave.
        const bool wantsQuit = tokens.contains ("--quit");
        const juce::String request = wantsQuit ? "quit"
                                   : tokens.contains ("--hide") ? "hide"
                                   : tokens.contains ("--toggle") ? "toggle"
                                   : tokens.contains ("--background") ? "noop" : "show";
        if (SingleInstance::sendToRunning (request))
        {
            quit();
            return;
        }
        // A build from before the rename ("Virtual Mixer") still running? Ask it to quit
        // (it saves its session and removes its devices), then take over.
        if (SingleInstance::sendToRunning ("quit", true))
        {
            for (int i = 0; i < 100 && SingleInstance::isRunning (true); ++i) juce::Thread::sleep (100);
            if (SingleInstance::isRunning (true))
            {
                juce::NativeMessageBox::showAsync (juce::MessageBoxOptions()
                                                       .withIconType (juce::MessageBoxIconType::WarningIcon)
                                                       .withTitle (kAppName)
                                                       .withMessage ("The old Virtual Mixer is still running. Quit it, then start VMix again.")
                                                       .withButton ("OK"),
                                                   [this] (int) { quit(); });
                return;
            }
        }
        if (wantsQuit) { quit(); return; } // nothing (else) to quit
        Core::migrateFromOldName();

        juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
        std::signal (SIGINT, onSignal);
        std::signal (SIGTERM, onSignal);
        std::signal (SIGHUP, onSignal);
        startTimer (200);

        PluginHost::get().initialise();
        core = std::make_unique<Core>();

        instance.listen ([this] (const juce::String& msg)
        {
            if (msg == "quit") quitApp();
            else if (msg == "show") showWindow();
            else if (msg == "hide") hideWindow();
            else if (msg == "toggle") toggleWindow();
        });

        startTray();

        const bool background = tokens.contains ("--background") || tokens.contains ("--hidden") || tokens.contains ("--hide");
        if (! background || ! core->audioOk) showWindow();

        // --snapshot <file.png>: render the window to an image and quit (for testing)
        if (const int i = tokens.indexOf ("--snapshot"); i >= 0 && i + 1 < tokens.size())
        {
            const juce::File out (tokens[i + 1].unquoted());
            juce::Timer::callAfterDelay (2500, [this, out]
            {
                if (window != nullptr)
                    if (auto* c = window->getContentComponent())
                    {
                        auto img = c->createComponentSnapshot (c->getLocalBounds(), true, 1.0f);
                        out.deleteFile();
                        juce::FileOutputStream os (out);
                        juce::PNGImageFormat().writeImageToStream (img, os);
                    }
                quit();
            });
        }
    }

    void shutdown() override
    {
        stopTimer();
        vm_tray_stop();
        window.reset();
        core.reset();          // saves the session and removes the virtual devices
        PluginHost::release();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void systemRequestedQuit() override { quitApp(); }
    void anotherInstanceStarted (const juce::String&) override { showWindow(); }

    // AppControl
    void hideWindow() override
    {
        // Destroy the UI entirely while hidden; the audio lives in Core.
        juce::MessageManager::callAsync ([this] { window.reset(); });
    }
    void quitApp() override { quit(); }
    bool trayAvailable() const override { return trayOk; }

    void toggleWindow()
    {
        if (window != nullptr && window->isVisible() && ! window->isMinimised()) hideWindow();
        else showWindow();
    }

    void showWindow()
    {
        if (core == nullptr) return;
        if (window == nullptr) window = std::make_unique<MainWindow> (*core, *this);
        window->setVisible (true);
        window->setMinimised (false);
        window->toFront (true);
    }

private:
    void snapshot (const juce::File& out)
    {
        if (window == nullptr) return;
        if (auto* c = window->getContentComponent())
        {
            auto img = c->createComponentSnapshot (c->getLocalBounds(), true, 1.0f);
            out.deleteFile();
            juce::FileOutputStream os (out);
            juce::PNGImageFormat().writeImageToStream (img, os);
        }
    }

    // demo: 0 = none, 1 = drag the 2nd mix to the front, 2 = drag the 1st channel to the 3rd row.
    // Writes <out>.png, then -dragging, -dropped and -rebuilt (grid rebuilt from the engine) siblings.
    void runPreview (const juce::File& sessionFile, const juce::File& out, int demo)
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
        PluginHost::get().initialise();
        core = std::make_unique<Core> (sessionFile);
        window = std::make_unique<MainWindow> (*core, *this);
        auto sibling = [out] (const char* suffix) { return out.getSiblingFile (out.getFileNameWithoutExtension() + suffix); };
        juce::Timer::callAfterDelay (1500, [this, out, demo, sibling]
        {
            snapshot (out);
            auto* mc = window ? dynamic_cast<MainComponent*> (window->getContentComponent()) : nullptr;
            if (demo == 0 || mc == nullptr) { quit(); return; }
            const bool rows = demo == 2;
            if (rows) mc->debugDrag (true, 0, 2 * 62 + 10, false); // just past the 3rd row's slot
            else      mc->debugDrag (false, 1, 0, false);
            juce::Timer::callAfterDelay (400, [this, mc, rows, sibling]
            {
                snapshot (sibling ("-dragging.png"));
                mc->debugDrag (rows, 0, 0, true);
                juce::Timer::callAfterDelay (700, [this, mc, sibling]
                {
                    snapshot (sibling ("-dropped.png"));
                    mc->debugRebuild();
                    juce::Timer::callAfterDelay (300, [this, sibling]
                    {
                        snapshot (sibling ("-rebuilt.png"));
                        quit();
                    });
                });
            });
        });
    }

    void timerCallback() override
    {
        if (quitRequested) { stopTimer(); quit(); }
    }

    static void trayCallback (int action, void* user)
    {
        // called on the tray thread
        auto* self = static_cast<Application*> (user);
        juce::MessageManager::callAsync ([self, action]
        {
            if (action == VM_TRAY_QUIT) self->quitApp();
            else if (action == VM_TRAY_SHOW) self->showWindow();
            else if (action == VM_TRAY_TOGGLE) self->toggleWindow();
        });
    }

    void startTray()
    {
        // Draw the icon: three mixer faders on a rounded square.
        constexpr int size = 64;
        juce::Image img (juce::Image::ARGB, size, size, true);
        {
            juce::Graphics g (img);
            g.setColour (theme::accent);
            g.fillRoundedRectangle (4.0f, 4.0f, size - 8.0f, size - 8.0f, 14.0f);
            const float xs[] = { 20.0f, 32.0f, 44.0f }, caps[] = { 38.0f, 22.0f, 32.0f };
            for (int i = 0; i < 3; ++i)
            {
                g.setColour (juce::Colours::white.withAlpha (0.55f));
                g.fillRoundedRectangle (xs[i] - 1.5f, 14.0f, 3.0f, 36.0f, 1.5f);
                g.setColour (juce::Colours::white);
                g.fillRoundedRectangle (xs[i] - 5.0f, caps[i] - 3.5f, 10.0f, 7.0f, 2.0f);
            }
        }
        std::vector<unsigned char> argb ((size_t) size * size * 4);
        const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                const auto c = bd.getPixelColour (x, y);
                auto* p = &argb[(size_t) (y * size + x) * 4];
                p[0] = c.getAlpha(); p[1] = c.getRed(); p[2] = c.getGreen(); p[3] = c.getBlue();
            }
        trayOk = vm_tray_start (argb.data(), size, trayCallback, this) == 0;
    }

    Theme lnf;
    SingleInstance instance;
    std::unique_ptr<Core> core;
    std::unique_ptr<MainWindow> window;
    bool trayOk = false;
};
}

START_JUCE_APPLICATION (vm::Application)
