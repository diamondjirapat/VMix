// Loads a VST3 through the same path the mixer uses (format manager + FxChain).
#include "engine/FxChain.h"
#include <cstdio>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2) { std::printf ("usage: HostTest <plugin.vst3>\n"); return 2; }

    juce::AudioPluginFormatManager fm;
    juce::addDefaultFormatsToManager (fm);
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : fm.getFormats()) f->findAllTypesForFile (found, argv[1]);
    if (found.isEmpty()) { std::printf ("FAIL  no plugin found in %s\n", argv[1]); return 1; }
    std::printf ("found: %s (%s)\n", found[0]->name.toRawUTF8(), found[0]->pluginFormatName.toRawUTF8());

    juce::String err;
    auto inst = fm.createPluginInstance (*found[0], 48000.0, vm::kMaxBlock, err);
    if (inst == nullptr) { std::printf ("FAIL  %s\n", err.toRawUTF8()); return 1; }

    vm::FxChain chain;
    chain.prepare (48000.0);
    chain.insert (std::unique_ptr<juce::AudioProcessor> (inst.release()), "vst3", *found[0]);

    std::vector<float> l (256, 0.8f), r (256, -0.8f);
    chain.process (l.data(), r.data(), 256);
    const bool ok = std::abs (l[100] - 0.4f) < 1e-5f && std::abs (r[100] + 0.4f) < 1e-5f;
    std::printf ("%s  VST3 processed through FxChain: in 0.8 -> out %.4f / %.4f\n", ok ? "PASS" : "FAIL", l[100], r[100]);
    // moveTo: drag-and-drop reordering
    std::vector<vm::FxSlot*> s;
    for (int i = 0; i < 3; ++i)
        s.push_back (chain.insert (std::unique_ptr<juce::AudioProcessor> (fm.createPluginInstance (*found[0], 48000.0, vm::kMaxBlock, err).release()),
                                   "vst3", *found[0]));
    auto order = [&]
    {
        juce::String o;
        for (auto* x : s) o << chain.indexOf (x);
        return o;
    };   // positions of the three test slots (the plugin is at 0)
    juce::String trace = order();                     // 123
    chain.moveTo (s[2], 0); trace << " " << order();  // 230
    chain.moveTo (s[2], 3); trace << " " << order();  // 123
    chain.moveTo (s[0], 2); trace << " " << order();  // 213
    chain.moveTo (s[1], 99); trace << " " << order(); // 132
    const bool orderOk = trace == "123 230 123 213 132" && chain.indexOf (nullptr) == -1;
    std::printf ("%s  FxChain::moveTo reorders (%s)\n", orderOk ? "PASS" : "FAIL", trace.toRawUTF8());

    chain.clear();
    return ok && orderOk ? 0 : 1;
}
