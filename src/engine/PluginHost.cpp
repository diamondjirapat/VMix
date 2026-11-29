#include "PluginHost.h"
#include "fx/BuiltinProcessors.h"
#include "ui/Theme.h"

namespace vm
{
namespace
{
    class EditorWindow : public juce::DocumentWindow
    {
    public:
        EditorWindow (const juce::String& title, juce::AudioProcessor& p, std::function<void()> onClose_)
            : juce::DocumentWindow (title, theme::bg, juce::DocumentWindow::closeButton), onClose (std::move (onClose_))
        {
            setUsingNativeTitleBar (true);
            juce::AudioProcessorEditor* ed = nullptr;
            if (p.hasEditor() && p.getActiveEditor() == nullptr)
                ed = p.createEditorIfNeeded();
            if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (p); // plugin without its own UI
            setContentOwned (ed, true);
            setResizable (ed->isResizable(), false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }
        void closeButtonPressed() override { if (onClose) juce::MessageManager::callAsync (onClose); }
    private:
        std::function<void()> onClose;
    };

    class ScannerWindow : public juce::DocumentWindow
    {
    public:
        explicit ScannerWindow (juce::Component* content)
            : juce::DocumentWindow ("VST3 Plugins", theme::bg, juce::DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (content, false);
            setResizable (true, false);
            centreWithSize (640, 460);
            setVisible (true);
        }
        void closeButtonPressed() override { setVisible (false); }
    };
}

static std::unique_ptr<PluginHost> hostInstance;

PluginHost& PluginHost::get()
{
    if (hostInstance == nullptr) hostInstance = std::make_unique<PluginHost>();
    return *hostInstance;
}

void PluginHost::release()
{
    if (hostInstance) hostInstance->shutdown();
    hostInstance.reset();
}

void PluginHost::initialise()
{
    juce::addDefaultFormatsToManager (formats);
    props = std::make_unique<juce::PropertiesFile> (configDir().getChildFile ("plugins.xml"), juce::PropertiesFile::Options());

    if (auto xml = props->getXmlValue ("knownPlugins"))
        known.recreateFromXml (*xml);
    known.addChangeListener (this);

    // Make sure the usual Linux VST3 folders are searched.
    if (props->getValue ("lastPluginScanPath_VST3").isEmpty())
        props->setValue ("lastPluginScanPath_VST3", "~/.vst3;/usr/lib/vst3;/usr/lib64/vst3;/usr/local/lib/vst3");
}

void PluginHost::shutdown()
{
    closeAllEditors();
    scanner.reset();
    known.removeChangeListener (this);
    props.reset();
}

void PluginHost::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (props == nullptr) return;
    if (auto xml = known.createXml())
        props->setValue ("knownPlugins", xml.get());
    props->saveIfNeeded();
}

std::unique_ptr<juce::AudioProcessor> PluginHost::create (const juce::String& typeId, const juce::PluginDescription& desc,
                                                          double sampleRate, juce::String& error)
{
    if (typeId.startsWith ("builtin:"))
    {
        auto p = BuiltinProcessor::create (typeId);
        if (p == nullptr) error = "Unknown built-in effect " + typeId;
        return p;
    }
    auto inst = formats.createPluginInstance (desc, sampleRate, kMaxBlock, error);
    return std::unique_ptr<juce::AudioProcessor> (inst.release());
}

juce::Array<juce::PluginDescription> PluginHost::addPluginsToMenu (juce::PopupMenu& m, int firstId) const
{
    auto types = known.getTypes();
    std::sort (types.begin(), types.end(), [] (auto& a, auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
    juce::Array<juce::PluginDescription> out;
    for (auto& t : types)
    {
        if (t.isInstrument) continue;
        m.addItem (firstId + out.size(), t.name + (t.manufacturerName.isNotEmpty() ? u8 ("  \xc2\xb7  ") + t.manufacturerName : juce::String()));
        out.add (t);
    }
    return out;
}

void PluginHost::showScanner()
{
    if (scanner == nullptr)
    {
        auto pedal = configDir().getChildFile ("scan-crash.txt");
        auto* list = new juce::PluginListComponent (formats, known, pedal, props.get(), false);
        list->setSize (640, 460);
        scanner = std::make_unique<ScannerWindow> (list);
    }
    scanner->setVisible (true);
    scanner->toFront (true);
}

void PluginHost::openEditor (juce::AudioProcessor* p, const juce::String& title)
{
    if (p == nullptr) return;
    if (auto it = windows.find (p); it != windows.end())
    {
        it->second->setVisible (true);
        it->second->toFront (true);
        return;
    }
    windows[p] = std::make_unique<EditorWindow> (title, *p, [this, p] { closeEditor (p); });
}

void PluginHost::closeEditor (juce::AudioProcessor* p)
{
    auto it = windows.find (p);
    if (it == windows.end()) return;
    auto win = std::move (it->second);
    windows.erase (it);
    // The host must tell the processor its editor is going away. Without this the
    // processor keeps a dangling "active editor", JUCE refuses to create a new one,
    // and reopening showed the generic slider fallback instead of the real editor.
    if (auto* ed = dynamic_cast<juce::AudioProcessorEditor*> (win->getContentComponent()))
        p->editorBeingDeleted (ed);
    win->clearContentComponent(); // deletes the editor before the processor goes away
}

void PluginHost::closeAllEditors()
{
    while (! windows.empty()) closeEditor (windows.begin()->first);
}
}
