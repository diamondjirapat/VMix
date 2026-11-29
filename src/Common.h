#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <cmath>

namespace vm
{
constexpr int kMaxBuses    = 8;      // number of mixes
constexpr int kMaxBlock    = 8192;   // largest PipeWire quantum we support
constexpr float kMinDb     = -100.0f; // treated as -inf

inline float dbToGain (float db) noexcept   { return db <= -99.0f ? 0.0f : std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g) noexcept    { return g <= 1.0e-5f ? kMinDb : 20.0f * std::log10 (g); }

//==============================================================================
// Fader / meter law shared by every fader and meter so their scales line up.
// Piecewise-linear mapping between dB and a 0..1 position.
namespace law
{
    struct Point { float db, pos; };
    inline constexpr Point table[] = {
        { -100.0f, 0.00f }, { -60.0f, 0.04f }, { -40.0f, 0.16f }, { -30.0f, 0.28f },
        { -20.0f, 0.42f },  { -10.0f, 0.62f }, { 0.0f, 0.82f },   { 6.0f, 1.00f } };
    inline constexpr int numPoints = (int) (sizeof (table) / sizeof (table[0]));

    inline float dbToPos (float db) noexcept
    {
        if (db <= table[0].db) return 0.0f;
        for (int i = 1; i < numPoints; ++i)
            if (db <= table[i].db)
            {
                auto& a = table[i - 1]; auto& b = table[i];
                return a.pos + (db - a.db) / (b.db - a.db) * (b.pos - a.pos);
            }
        return 1.0f;
    }

    inline float posToDb (float pos) noexcept
    {
        if (pos <= 0.0f) return table[0].db;
        for (int i = 1; i < numPoints; ++i)
            if (pos <= table[i].pos)
            {
                auto& a = table[i - 1]; auto& b = table[i];
                return a.db + (pos - a.pos) / (b.pos - a.pos) * (b.db - a.db);
            }
        return table[numPoints - 1].db;
    }

    inline juce::NormalisableRange<double> faderRange()
    {
        return { -100.0, 6.0,
                 [] (double, double, double p) { return (double) posToDb ((float) p); },
                 [] (double, double, double v) { return (double) dbToPos ((float) v); },
                 [] (double, double, double v) { return juce::jlimit (-100.0, 6.0, v); } };
    }
}

//==============================================================================
// Lock-free peak/RMS meter. Audio thread pushes, UI thread pulls (and resets).
struct LevelMeter
{
    std::atomic<float> peak[2] { 0.0f, 0.0f };
    std::atomic<float> rms[2]  { 0.0f, 0.0f };

    void push (const float* l, const float* r, int n) noexcept
    {
        const float* ch[2] = { l, r };
        for (int c = 0; c < 2; ++c)
        {
            float pk = 0.0f, sum = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float v = ch[c][i];
                pk = std::max (pk, std::abs (v));
                sum += v * v;
            }
            const float rm = n > 0 ? std::sqrt (sum / (float) n) : 0.0f;
            if (pk > peak[c].load (std::memory_order_relaxed)) peak[c].store (pk, std::memory_order_relaxed);
            if (rm > rms[c].load (std::memory_order_relaxed))  rms[c].store (rm, std::memory_order_relaxed);
        }
    }

    void clear() noexcept { for (int c = 0; c < 2; ++c) { peak[c] = 0.0f; rms[c] = 0.0f; } }

    // Returns {peak, rms} for channel c and resets it.
    std::pair<float, float> pull (int c) noexcept
    {
        return { peak[c].exchange (0.0f, std::memory_order_relaxed), rms[c].exchange (0.0f, std::memory_order_relaxed) };
    }

    // UI thread: several widgets may display the same meter. The first reader
    // in each ~30 ms window pulls the data; the others get the same values.
    struct Reading { float peak[2] {}, rms[2] {}; };
    Reading readShared() noexcept
    {
        const auto bucket = (juce::int64) (juce::Time::getMillisecondCounterHiRes() / 30.0);
        if (bucket != lastBucket)
        {
            lastBucket = bucket;
            for (int c = 0; c < 2; ++c) { auto [p, r] = pull (c); cache.peak[c] = p; cache.rms[c] = r; }
        }
        return cache;
    }

private:
    juce::int64 lastBucket = -1;
    Reading cache;
};

// Linear ramp of a gain over one block (avoids zipper noise on fader moves).
inline void applyGainRamp (float* data, int n, float& current, float target) noexcept
{
    if (std::abs (current - target) < 1.0e-6f)
    {
        if (target == 0.0f)        juce::FloatVectorOperations::clear (data, n);
        else if (target != 1.0f)   juce::FloatVectorOperations::multiply (data, target, n);
        current = target;
        return;
    }
    const float step = (target - current) / (float) juce::jmax (1, n);
    float g = current;
    for (int i = 0; i < n; ++i) { g += step; data[i] *= g; }
    current = target;
}

inline void addWithGainRamp (float* dst, const float* src, int n, float& current, float target) noexcept
{
    if (std::abs (current - target) < 1.0e-6f)
    {
        if (target != 0.0f) juce::FloatVectorOperations::addWithMultiply (dst, src, target, n);
        current = target;
        return;
    }
    const float step = (target - current) / (float) juce::jmax (1, n);
    float g = current;
    for (int i = 0; i < n; ++i) { g += step; dst[i] += src[i] * g; }
    current = target;
}

// Strip characters that would break PipeWire / JACK naming.
inline juce::String sanitiseName (const juce::String& s)
{
    auto r = s.removeCharacters ("\"'\\:=").trim();
    return r.isEmpty() ? juce::String ("Channel") : r.substring (0, 40);
}

inline juce::String u8 (const char* s) { return juce::String (juce::CharPointer_UTF8 (s)); }

// The program's name: window, tray, JACK client, autostart entry, config folder.
inline constexpr const char* kAppName = "VMix";

// ~/.config/VMix: session, settings, plugin list.
inline juce::File configDir()
{
    auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile (kAppName);
    d.createDirectory();
    return d;
}
} // namespace vm
