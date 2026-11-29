#include "Pulse.h"

namespace vm::pulse
{
juce::String run (const juce::StringArray& args, int timeoutMs)
{
    juce::ChildProcess p;
    juce::StringArray full { "pactl" };
    full.addArray (args);
    if (! p.start (full, juce::ChildProcess::wantStdOut))
        return {};
    auto out = p.readAllProcessOutput();
    p.waitForProcessToFinish (timeoutMs);
    return out;
}

static int loadNullSink (const juce::String& nodeName, const juce::String& description, bool asSource)
{
    juce::StringArray args { "load-module", "module-null-sink" };
    if (asSource)
        args.add ("media.class=Audio/Source/Virtual");
    args.add ("sink_name=" + nodeName);
    args.add ("sink_properties='device.description=\"" + description + "\"'");
    args.add ("channel_map=front-left,front-right");
    auto out = run (args).trim();
    return out.containsOnly ("0123456789") && out.isNotEmpty() ? out.getIntValue() : -1;
}

int createVirtualSink (const juce::String& nodeName, const juce::String& description)
{
    return loadNullSink (nodeName, description, false);
}

int createVirtualSource (const juce::String& nodeName, const juce::String& description)
{
    return loadNullSink (nodeName, description, true);
}

void unloadModule (int idx)
{
    if (idx >= 0)
        run ({ "unload-module", juce::String (idx) });
}

void cleanupOrphans (const juce::String& prefix)
{
    auto lines = juce::StringArray::fromLines (run ({ "list", "short", "modules" }));
    for (auto& l : lines)
        if (l.contains ("module-null-sink") && l.contains ("sink_name=" + prefix))
            unloadModule (l.upToFirstOccurrenceOf ("\t", false, false).trim().getIntValue());
}

void setDefaultSink (const juce::String& n)   { run ({ "set-default-sink", n }); }
void setDefaultSource (const juce::String& n) { run ({ "set-default-source", n }); }
void moveSinkInput (int idx, const juce::String& sink) { run ({ "move-sink-input", juce::String (idx), sink }); }

static juce::String describe (const char* listWhat, const char* getDefault)
{
    auto name = run ({ getDefault }).trim();
    if (name.isEmpty()) return {};
    auto json = juce::JSON::parse (run ({ "-f", "json", "list", listWhat }));
    if (auto* arr = json.getArray())
        for (auto& d : *arr)
            if (d["name"].toString() == name)
                return d["description"].toString();
    return {};
}

juce::String defaultSinkDescription()   { return describe ("sinks", "get-default-sink"); }
juce::String defaultSourceDescription() { return describe ("sources", "get-default-source"); }
}
