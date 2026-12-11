#pragma once

// A device made of several audio devices, so the standalone app can play the main output on one
// device and the mic direct outs on another (macOS only).
//
// It is a private CoreAudio aggregate device: only SF2 can see it, and it goes away when SF2 quits.
// Its outputs (and inputs) are its sub-devices' channels one after another, in the order given.
// The first sub-device is its clock; the others are drift-corrected to it. JUCE opens it like any
// other device (and flattens it into its own aggregate, keeping that channel order).

#include <juce_core/juce_core.h>

#include <vector>

namespace sf2app::combined
{

/** The name the combined device has in the device list. */
juce::String deviceName();

/** True where combined devices can be made (macOS). */
bool isSupported();

struct SubDevice
{
    juce::String name;
    int inputs = 0, outputs = 0;
};

/** Makes the combined device from these devices (names as the device list shows them, no
    duplicates), clocked by the first, or keeps the one already made from the same list. Returns
    each sub-device's channel counts in order, or an empty list and sets error. */
std::vector<SubDevice> create (const juce::StringArray& deviceNames, juce::String& error);

/** Removes the combined device, if there is one. */
void destroy();

} // namespace sf2app::combined
