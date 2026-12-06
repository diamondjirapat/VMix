#include "AppRouter.h"
#include "Pulse.h"
#include "Engine.h"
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
        std::vector<Move> todo;
        {
            const juce::ScopedLock sl (lock);
            todo.swap (pending);
        }
        for (auto& m : todo)
        {
            auto target = m.unroute ? pulse::fallbackSink (m.sink, Engine::nodePrefix(), m.preferred) : m.sink;
            if (target.isNotEmpty()) doMove (m.index, target);
        }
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
    {
        const juce::ScopedLock sl (lock);
        pending.push_back ({ index, sink, false, {} });
    }
    notify();
}

void AppRouter::unrouteApp (int index, const juce::String& sink, const juce::String& preferredOutput)
{
    {
        const juce::ScopedLock sl (lock);
        pending.push_back ({ index, sink, true, preferredOutput });
    }
    notify();
}

void AppRouter::doMove (int index, const juce::String& sink)
{
    if (pulse::moveSinkInput (index, sink)) return;
    if (! moveNative (index, sink))
        DBG ("AppRouter: could not move stream " << index << " to " << sink);
}

namespace
{
    juce::var pwDump() { return juce::JSON::parse (pulse::exec ({ "pw-dump" }, 4000)); }
    juce::var propsOf (const juce::var& o) { return o["info"]["props"]; }

    // Ids of links from node `from` into other nodes, and whether one goes into `to`.
    void linksFrom (const juce::var& dump, int from, int to, juce::Array<int>& others, bool& hasTarget)
    {
        others.clear();
        hasTarget = false;
        if (auto* arr = dump.getArray())
            for (auto& o : *arr)
                if (o["type"].toString() == "PipeWire:Interface:Link" && (int) o["info"]["output-node-id"] == from)
                {
                    if ((int) o["info"]["input-node-id"] == to) hasTarget = true;
                    else others.add ((int) o["id"]);
                }
    }
}

bool AppRouter::moveNative (int index, const juce::String& sink)
{
    // pipewire-pulse uses the node's object.serial as the sink-input / sink index
    auto dump = pwDump();
    int nodeId = -1, sinkId = -1;
    juce::String sinkSerial;
    if (auto* arr = dump.getArray())
        for (auto& o : *arr)
        {
            if (o["type"].toString() != "PipeWire:Interface:Node") continue;
            auto p = propsOf (o);
            if ((int) p["object.serial"] == index && p["media.class"].toString().startsWith ("Stream/Output")) nodeId = (int) o["id"];
            if (p["node.name"].toString() == sink && p["media.class"].toString().startsWith ("Audio/Sink"))
            {
                sinkId = (int) o["id"];
                sinkSerial = p["object.serial"].toString();
            }
        }
    if (nodeId < 0 || sinkId < 0) return false;

    int code = -1;
    pulse::exec ({ "pw-metadata", juce::String (nodeId), "target.object", sinkSerial }, 3000, &code);
    if (code != 0) return false;

    // WirePlumber links the stream to the new target but keeps its old links for
    // these streams; once the new link is up, remove the rest so it plays only here.
    juce::Array<int> old;
    bool linked = false;
    for (int tries = 0; tries < 15 && ! threadShouldExit(); ++tries)
    {
        linksFrom (pwDump(), nodeId, sinkId, old, linked);
        if (linked) break;
        juce::Thread::sleep (100);
    }
    if (! linked) return false; // leave the old links alone rather than silence the app
    for (int id : old)
        pulse::exec ({ "pw-link", "-d", juce::String (id) });
    return true;
}
}
