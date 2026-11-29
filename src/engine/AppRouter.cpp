#include "AppRouter.h"
#include "Pulse.h"
#include "Common.h"
#include <map>

namespace vm
{
AppRouter::AppRouter() : juce::Thread ("AppRouter") { startThread (juce::Thread::Priority::low); }
AppRouter::~AppRouter() { stopThread (4000); }

void AppRouter::run()
{
    while (! threadShouldExit())
    {
        poll();
        wait (2000);
    }
}

void AppRouter::poll()
{
    std::map<int, juce::String> sinkNames;
    auto sinks = juce::JSON::parse (pulse::run ({ "-f", "json", "list", "sinks" }));
    if (auto* arr = sinks.getArray())
        for (auto& s : *arr) sinkNames[(int) s["index"]] = s["name"].toString();

    std::vector<App> found;
    auto inputs = juce::JSON::parse (pulse::run ({ "-f", "json", "list", "sink-inputs" }));
    if (auto* arr = inputs.getArray())
        for (auto& si : *arr)
        {
            auto props = si["properties"];
            auto name = props["application.name"].toString();
            if (name.isEmpty()) name = props["application.process.binary"].toString();
            if (name.isEmpty()) name = props["media.name"].toString();
            if (name.isEmpty()) continue;
            // hide our own helper streams and peak-meter probes
            if (props["media.role"].toString() == "Peak" || name.startsWith (kAppName)) continue;
            found.push_back ({ (int) si["index"], name, sinkNames[(int) si["sink"]] });
        }

    const juce::ScopedLock sl (lock);
    apps = std::move (found);
}

std::vector<AppRouter::App> AppRouter::getApps() const
{
    const juce::ScopedLock sl (lock);
    return apps;
}

juce::StringArray AppRouter::appsOnSink (const juce::String& sink) const
{
    juce::StringArray out;
    const juce::ScopedLock sl (lock);
    for (auto& a : apps) if (a.sinkName == sink) out.addIfNotAlreadyThere (a.name);
    return out;
}

void AppRouter::moveApp (int index, const juce::String& sink)
{
    pulse::moveSinkInput (index, sink);
    notify();
}
}
