#pragma once
#include "Common.h"
#include <map>

namespace vm
{
// Owns the VST3 format manager, the list of scanned plugins and every open
// plugin editor window.
class PluginHost : private juce::ChangeListener
{
public:
    static PluginHost& get();
    static void release();   // destroys the singleton (call at shutdown)

    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList known;

    void initialise();
    void shutdown();

    // typeId: "builtin:*" or "vst3". Returns nullptr and sets error on failure.
    std::unique_ptr<juce::AudioProcessor> create (const juce::String& typeId, const juce::PluginDescription& desc,
                                                  double sampleRate, juce::String& error);

    void showScanner();
    void openEditor (juce::AudioProcessor* p, const juce::String& title);
    void closeEditor (juce::AudioProcessor* p);
    void closeAllEditors();

    // Adds VST3 entries to a menu; ids start at firstId. Returns the descriptions in id order.
    juce::Array<juce::PluginDescription> addPluginsToMenu (juce::PopupMenu& m, int firstId) const;

    PluginHost() = default;
    ~PluginHost() override = default;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    std::unique_ptr<juce::PropertiesFile> props;
    std::map<juce::AudioProcessor*, std::unique_ptr<juce::DocumentWindow>> windows;
    std::unique_ptr<juce::DocumentWindow> scanner;
};
}
