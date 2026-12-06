#pragma once
#include "engine/Engine.h"
#include "engine/AppRouter.h"

namespace vm
{
// Everything that must keep running while the window is closed: the audio
// engine, connection management, app polling, settings and autosave.
class Core : private juce::Timer
{
public:
    Core();
    // UI preview: loads a session without starting audio or touching PipeWire.
    explicit Core (const juce::File& previewSession);
    ~Core() override;

    bool isPreview() const { return preview; }

    Engine engine;
    AppRouter router;
    bool audioOk = false;
    juce::String audioError;

    void save();

    bool runInBackground() const;
    void setRunInBackground (bool);
    bool showLevelsAsPercent() const;
    void setShowLevelsAsPercent (bool);
    static bool autostartEnabled();
    static void setAutostart (bool);

    // First start after the rename from "Virtual Mixer": copies its session, settings and
    // plugin list into configDir() and moves "Start on login" over to this executable.
    static void migrateFromOldName();

private:
    void timerCallback() override;
    std::unique_ptr<juce::PropertiesFile> settings;
    int ticks = 0;
    bool preview = false;
};
}
