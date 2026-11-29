#pragma once
#include "Engine.h"

namespace vm::session
{
    juce::File defaultFile();
    void save (Engine&, const juce::File&);
    bool load (Engine&, const juce::File&);   // false if there is no session yet
    void createDefaults (Engine&);
}
