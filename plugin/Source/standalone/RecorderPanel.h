#pragma once

// The standalone app's Recorder: a window to record the four mic channels and the decoded output
// to WAV files (the recording itself is sf2::Recorder, fed by the processor), a Record button for
// the device strip that turns red with the running time, and the start/stop used by the menu and
// the ⌃⌥⌘R shortcut. Its settings live in the app's settings file, not in presets.

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

class SF2AudioProcessor;

namespace sf2app
{

/** The recorder's settings, kept in the app's settings file. */
struct RecorderSettings
{
    juce::File baseFolder;           // ~/Music/SF2 Recordings unless the user picks another
    bool dayFolders = true;          // takes go in a dated subfolder of baseFolder
    juce::String takeName { "SF2" };
    bool recordMic = true, recordOutput = true;
    bool floatSamples = true;
    int micSignal = 0;               // sf2::DirectSignal: raw, AmbiX, FuMa

    static RecorderSettings load (juce::PropertySet*);
    void save (juce::PropertySet*) const;

    /** Where today's takes go. */
    juce::File folderForToday() const;
    static juce::File defaultFolder();
};

/** File name parts for the current settings: "Aformat"/"AmbiX"/..., and "Stereo"/"Binaural"/"7.1.4"... */
juce::String micFileLabel (const SF2AudioProcessor&, int micSignal);
juce::String outputFileLabel (const SF2AudioProcessor&);

/** Starts a take with the saved settings, or stops the running one. Shows an alert on failure. */
void toggleRecording (SF2AudioProcessor&, juce::PropertySet*);

/** Stops the take if the device's sample rate has changed under it (the files can't change rate).
    Returns a message to show if it stopped. Call regularly from the message thread. */
juce::String checkRecording (SF2AudioProcessor&);

/** The device strip's button: "● Rec" when idle, a red chip with the running time while recording. */
class RecordButton final : public juce::Button,
                           private juce::Timer
{
public:
    explicit RecordButton (SF2AudioProcessor*);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    void timerCallback() override;

    SF2AudioProcessor* processor;
    bool wasRecording = false;
    juce::String shownTime;
};

/** "00:04:12" */
juce::String formatRecordTime (double seconds);

/** Opens the Recorder window, or brings it to the front, on a tab: 0 Record, 1 Play (PlayerPanel.h),
    -1 the one last shown. */
void showRecorder (SF2AudioProcessor&, juce::PropertySet*, juce::LookAndFeel&,
                   juce::Component::SafePointer<juce::DocumentWindow>& window, int tab = -1);

} // namespace sf2app
