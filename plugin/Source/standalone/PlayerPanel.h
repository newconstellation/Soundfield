#pragma once

// The standalone app's player: the Recorder window's Play tab, which plays recorded takes (or any
// 4-channel file) back through SF2 in place of the live mic, with a playlist, a waveform to seek
// and loop in, the take's saved mic setup, an "As recorded" switch and Export Decode. Also the
// device strip's Playback chip and the play/pause used by the menu and ⌃⌥⌘P. The audio side is
// sf2::Player, inside the processor.

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "../Player.h"

class SF2AudioProcessor;

namespace sf2app
{

/** The player's settings, kept in the app's settings file. */
struct PlayerSettings
{
    bool useTakeSetup = true;        // decode with the mic setup saved in the take
    bool playNext = false;           // carry on with the next take at the end of one
    int exportFormat = -1;           // Output menu index; -1: the current output format
    juce::StringArray addedFiles;    // files added by hand, newest first

    static PlayerSettings load (juce::PropertySet*);
    void save (juce::PropertySet*) const;
};

/** Opens a take in the player (applying its mic setup if the settings say so) and plays it if
    `play`. Returns an error message, or an empty string. */
juce::String openTake (SF2AudioProcessor&, juce::PropertySet*, const sf2::TakeInfo&, bool play);

/** Play/pause; with nothing open, plays the newest take. Shows an alert if there's none. */
void togglePlayback (SF2AudioProcessor&, juce::PropertySet*);

/** Lets go of the take: the live input and the live mic setup come back. */
void stopPlayback (SF2AudioProcessor&);

/** The Play tab. */
std::unique_ptr<juce::Component> createPlayerPanel (SF2AudioProcessor&, juce::PropertySet*);

/** "05:46.2" (or "1:05:46.2"). */
juce::String formatPlayTime (double seconds);

/** The device strip's chip in place of the input choices while a take plays: "▶ Playback · name". */
class PlaybackChip final : public juce::Button,
                           private juce::Timer
{
public:
    explicit PlaybackChip (SF2AudioProcessor*);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

    /** Called when the chip should appear or go. */
    std::function<void (bool)> onShowChange;

private:
    void timerCallback() override;

    SF2AudioProcessor* processor;
    bool shown = false, playing = false;
    juce::String name;
};

} // namespace sf2app
