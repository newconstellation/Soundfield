#pragma once

// Presets and A/B compare.
//
// What a preset (and an A/B slot) holds: the "sound" settings, the ones that shape what you hear
// from a given mic: scene rotation, polar pattern, stereo angle and type, AB spacing, HPF, spacing
// correction, gain, LFE cutoff, shotgun and the output limiter.
//
// What it leaves alone: the mic setup (input format, mic model, mounting, capsule trims and
// polarity), which describes the physical microphone, and the monitoring/output setup (Live mode,
// AmbiX/FuMa, the standalone app's output format and audio device). So a preset made on one rig
// works on another, and A/B compares two decodes of the same mic.
//
// Preset files also record the mic setup. "Include mic setup when loading" (off by default)
// loads that part too, for people who keep a preset per rig.
//
// A/B: two slots, A and B. The controls always show the active slot; the other is held aside.
// Switching stores the active slot, recalls the other and asks the processor for a click-free
// change (a short fade, a pause as long as the new settings' latency, a short fade back).
// Loading a preset loads it into the active slot. Sessions and the standalone app's saved state
// keep both slots; sessions from before v1.5 start with B as a copy of A.
//
// Message thread only.

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <functional>
#include <vector>

namespace sf2::presets
{

/** Parameter IDs a preset and an A/B slot hold, in a fixed order. */
const juce::StringArray& soundParameterIds();

/** Mic setup parameter IDs: saved in preset files, loaded only on request. */
const juce::StringArray& setupParameterIds();

inline constexpr const char* fileSuffix = ".sf2preset";

/** Plain (not normalised) values for a list of parameters, in that list's order. */
using Values = std::vector<float>;

class Manager final : public juce::ChangeBroadcaster
{
public:
    /** beginSwitch is called just before several parameters jump at once, so the audio can fade. */
    Manager (juce::AudioProcessorValueTreeState& state, std::function<void()> beginSwitch);

    //==============================================================================
    // Presets.

    struct Entry
    {
        juce::String name;
        juce::File file;          // empty for a factory preset
        int factoryIndex = -1;    // -1 for a user preset
        bool isFactory() const noexcept { return factoryIndex >= 0; }
    };

    /** Factory presets first, then the user's, alphabetically. Rescans the folder. */
    const std::vector<Entry>& refresh();
    const std::vector<Entry>& getEntries() const noexcept { return entries; }

    /** Where user presets live: ~/Library/Audio/Presets/SF2/SF2 on a Mac, shared by the
        plug-ins and the standalone app. Created if missing. */
    static juce::File getUserFolder();

    bool load (const Entry& entry);
    /** Loads a preset file from anywhere: SF2 preset files, and files saved by v1.4's
        "Save Preset As..." (the full plug-in state). On failure sets error. */
    bool loadFile (const juce::File& file, juce::String& error);
    /** Steps through getEntries(), wrapping round. */
    void step (int direction);

    /** Saves over the current user preset. Returns false if the current preset is a factory one
        or none (call saveAs instead). */
    bool save();
    /** Saves to a new user preset with this name (overwriting one of that name). */
    bool saveAs (const juce::String& name, juce::String& error);
    /** Deletes the current user preset's file. */
    bool deleteCurrent();

    /** Name of the active slot's preset, empty if none was loaded or saved. */
    juce::String getCurrentName() const;
    bool isCurrentUserPreset() const;
    /** True if the sound settings differ from the preset as loaded or saved. */
    bool isModified() const;

    bool getLoadsSetup() const noexcept { return loadsSetup; }
    void setLoadsSetup (bool shouldLoad) { loadsSetup = shouldLoad; sendChangeMessage(); }

    //==============================================================================
    // A/B.

    int getActiveSlot() const noexcept { return active; }
    /** Makes slot 0 (A) or 1 (B) active. */
    void selectSlot (int slot);
    void toggleSlot() { selectSlot (1 - active); }
    /** Copies the active slot's settings (and preset name) to the other slot. */
    void copyActiveToOther();
    static juce::String slotName (int slot) { return slot == 0 ? "A" : "B"; }

    //==============================================================================
    /** Saves the slots and preset names into the plug-in state, and reads them back. */
    void writeState (juce::ValueTree& state) const;
    /** Call after the parameters themselves are restored. A state without A/B data starts with
        B as a copy of A. */
    void readState (const juce::ValueTree& state);

    /** The values of ids as they are now. */
    Values capture (const juce::StringArray& ids) const;
    /** Sets parameters, notifying the host, skipping ones already at that value. */
    void apply (const juce::StringArray& ids, const Values& values);

    /** Factory preset names, in order. */
    static juce::StringArray getFactoryNames();
    /** The sound values of a factory preset (defaults with the preset's changes). */
    Values factoryValues (int index) const;

private:
    struct Slot
    {
        Values values;            // held while the slot is inactive
        juce::String presetName;
        juce::File presetFile;    // user preset, if it came from one
        Values reference;         // the preset as loaded or saved, for isModified(); empty if none
    };

    void applySound (const Values& values);
    bool writeFile (const juce::File& file, const juce::String& name, juce::String& error) const;
    Values defaults (const juce::StringArray& ids) const;

    juce::AudioProcessorValueTreeState& apvts;
    std::function<void()> beginSwitch;
    std::array<Slot, 2> slots;
    int active = 0;
    bool loadsSetup = false;
    std::vector<Entry> entries;

    JUCE_DECLARE_NON_COPYABLE (Manager)
};

} // namespace sf2::presets
