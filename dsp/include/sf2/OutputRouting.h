#pragma once

// Standalone output routing: which of the audio device's outputs carry the decoded main output
// and which carry the four mic direct outs.
//
// Everything here uses the device's own output numbers (from 0), so a setting means the same
// outputs whatever the output format is. The main output takes a window of up to 16 outputs from
// mainFirst (as many as the format has channels; mono is copied to every one). The direct outs
// are pinned to four outputs from directFirst. Where the two want the same output, the direct outs
// keep it and that main channel goes silent: a clash, which the Routing window shows.
//
// The audio device only hands the app its active outputs, packed together, so the processor's
// buffer channel n is the n-th active output. mapRouting() turns the settings plus the list of
// active outputs into buffer channels. It is real-time safe.

#include <array>
#include <vector>

namespace sf2
{

struct RoutingSettings
{
    static constexpr int mainWindow = 16;   ///< most outputs the main output can use
    static constexpr int numDirect  = 4;

    int  mainFirst    = 0;   ///< device output carrying main channel 1
    int  mainChannels = 2;   ///< channels in the output format (1 = mono)
    bool directOn     = false;
    int  directFirst  = 2;   ///< device output carrying direct out 1

    /** Main channels that carry their own signal: mono is played as a pair, so it counts as two. */
    int mainSpan() const noexcept { return mainChannels == 1 ? 2 : mainChannels; }

    bool isDirectOutput (int deviceOutput) const noexcept
    {
        return directOn && deviceOutput >= directFirst && deviceOutput < directFirst + numDirect;
    }
};

/** Most outputs the app opens at once: the main window plus the direct outs. */
inline constexpr int maxRoutedOutputs = RoutingSettings::mainWindow + RoutingSettings::numDirect;

struct RoutingMap
{
    /** Buffer channel for each main channel (k = 0 is main channel 1), or -1 when it has nowhere to go. */
    std::array<int, RoutingSettings::mainWindow> main {};
    /** Buffer channel for each direct out, or -1. */
    std::array<int, RoutingSettings::numDirect> direct {};
    /** Main channels (within mainSpan) silenced because a direct out holds their output. */
    std::array<bool, RoutingSettings::mainWindow> clashed {};

    bool anyClash = false;
    /** Direct outs are on but at least one of their outputs is not open on the device. */
    bool directMissing = false;
    /** Main channels open in a row from channel 1, ignoring clashes: the widest format that fits. */
    int mainOpen = 0;

    /** True when buffer channel ch carries a direct out. */
    bool isDirectChannel (int ch) const noexcept
    {
        for (int c : direct)
            if (c >= 0 && c == ch)
                return true;
        return false;
    }
};

/** Maps the settings onto the device's active outputs (ascending device output numbers). */
RoutingMap mapRouting (const RoutingSettings& settings, const int* activeOutputs, int numActive) noexcept;

/** The device outputs the app should open for these settings, ascending, at most maxRoutedOutputs. */
std::vector<int> wantedOutputs (const RoutingSettings& settings, int deviceOutputs);

/** A first output for the direct outs that keeps them clear of the main output on a device with
    this many outputs: straight after it if there is room, otherwise the nearest free run of four
    before or after it. -1 if there is none. */
int suggestDirectFirst (const RoutingSettings& settings, int deviceOutputs) noexcept;

/** What the direct outs carry. */
enum class DirectSignal : int
{
    Raw = 0,   ///< the four inputs exactly as they arrived (A-format capsules, or the B-format fed in)
    AmbiX,     ///< first-order B-format, ACN/SN3D (W Y Z X), in the mic's own frame
    FuMa       ///< first-order B-format, W X Y Z with W at -3 dB, in the mic's own frame
};

} // namespace sf2
