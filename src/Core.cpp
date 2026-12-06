#include "Core.h"
#include "engine/Pulse.h"
#include "engine/Session.h"

namespace vm
{
static std::unique_ptr<juce::PropertiesFile> openSettings()
{
    return std::make_unique<juce::PropertiesFile> (configDir().getChildFile ("settings.xml"), juce::PropertiesFile::Options());
}

Core::Core()
{
    settings = openSettings();

    // Clear anything a crashed run left behind, start audio, restore the session.
    pulse::cleanupOrphans (Engine::nodePrefix());
    audioOk = engine.start (audioError);
    if (audioOk && ! session::load (engine, session::defaultFile()))
        session::createDefaults (engine);
    engine.reconcileConnections();
    startTimerHz (10);
}

Core::Core (const juce::File& previewSession) : preview (true)
{
    settings = openSettings();
    if (! session::load (engine, previewSession))
        session::createDefaults (engine);
}

Core::~Core()
{
    stopTimer();
    save();
    engine.stop();
}

void Core::save()
{
    if (audioOk) session::save (engine, session::defaultFile());
}

void Core::timerCallback()
{
    if (preview) return;
    ++ticks;
    if (engine.consumeSampleRateChanged()) engine.prepareAllChains();
    if (engine.consumeGraphChanged() || ticks % 20 == 0) engine.reconcileConnections();
    if (ticks % 300 == 0) save(); // every 30 s
}

bool Core::runInBackground() const   { return settings->getBoolValue ("runInBackground", true); }
void Core::setRunInBackground (bool b) { settings->setValue ("runInBackground", b); settings->saveIfNeeded(); }
bool Core::showLevelsAsPercent() const  { return settings->getBoolValue ("levelsAsPercent", false); }
void Core::setShowLevelsAsPercent (bool b) { settings->setValue ("levelsAsPercent", b); settings->saveIfNeeded(); }

static juce::File autostartDir()
{
    const char* xdg = std::getenv ("XDG_CONFIG_HOME");
    auto base = xdg != nullptr && *xdg != 0 ? juce::File (xdg) : juce::File ("~/.config");
    return base.getChildFile ("autostart");
}

static juce::File autostartFile() { return autostartDir().getChildFile ("vmix.desktop"); }

bool Core::autostartEnabled() { return autostartFile().existsAsFile(); }

void Core::setAutostart (bool enable)
{
    auto f = autostartFile();
    if (! enable) { f.deleteFile(); return; }
    f.getParentDirectory().createDirectory();
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
    const juce::String text = "[Desktop Entry]\n"
                              "Type=Application\n"
                              "Name=" + juce::String (kAppName) + "\n"
                              "Comment=Virtual audio mixer (starts in the background)\n"
                              "Exec=\"" + exe + "\" --background\n"
                              "Icon=multimedia-volume-control\n"
                              "Terminal=false\n"
                              "X-GNOME-Autostart-enabled=true\n";
    if (f.loadFileAsString() != text) f.replaceWithText (text);
}

void Core::migrateFromOldName()
{
    // "Virtual Mixer" kept its session in ~/.config/VirtualMixer and, by mistake, its
    // settings and plugin list in ~/VirtualMixer. Copy what isn't here yet; the old
    // folders are left alone.
    const auto dir = configDir();
    const juce::File oldDirs[] = {
        juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VirtualMixer"),
        juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("VirtualMixer") };
    for (auto& old : oldDirs)
        for (auto* name : { "session.xml", "settings.xml", "plugins.xml", "scan-crash.txt" })
        {
            const auto from = old.getChildFile (name), to = dir.getChildFile (name);
            if (from.existsAsFile() && ! to.exists()) from.copyFileTo (to);
        }

    // "Start on login": replace the old entry, and keep it pointing at this executable
    // (which moves when the program is renamed or rebuilt elsewhere).
    const auto oldEntry = autostartDir().getChildFile ("virtual-mixer.desktop");
    const bool hadOldEntry = oldEntry.existsAsFile();
    if (hadOldEntry) oldEntry.deleteFile();
    if (hadOldEntry || autostartEnabled()) setAutostart (true);
}
}
