#pragma once

// The standalone app's audio strip, under the plug-in's window: which device and which four inputs
// the mic is on, which device and outputs SF2 plays to, the running sample rate and latency, an
// input mute, and the full audio settings. A host does all of this for the plug-in.

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PlayerPanel.h"
#include "RecorderPanel.h"
#include "Routing.h"

class SF2AudioProcessor;

namespace sf2app
{

class DeviceBar final : public juce::Component,
                        public juce::SettableTooltipClient,
                        private juce::ChangeListener,
                        private juce::Timer
{
public:
    static constexpr int height = 48;

    DeviceBar (juce::AudioDeviceManager&, SF2AudioProcessor*, RoutingController*, juce::Value muteInput,
               std::function<void()> showSettings, std::function<void()> showRouting,
               std::function<void()> showRecorder, std::function<void()> showPlayer);
    ~DeviceBar() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    //==============================================================================
    // Also used by the app's Audio menu.

    /** Picks a device by name for input (or output), keeping the other side as it is. */
    static void selectDevice (juce::AudioDeviceManager&, bool input, const juce::String& name);

    /** SF2 takes four consecutive inputs; `first` is the first of them, from 0. */
    static void selectInputs (juce::AudioDeviceManager&, int first);


    static constexpr int inputsNeeded = 4;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void refresh();
    void refreshOutputChoices();
    void updateStatus();

    juce::AudioDeviceManager& devices;
    SF2AudioProcessor* processor;
    RoutingController* routing;
    juce::Value mute;

    juce::ComboBox inputDevice, inputChannels, outputDevice, outputChannels;
    juce::TextButton muteButton { "Mute input" }, settingsButton { "Audio Settings..." };
    juce::TextButton fixButton;
    RoutingButton routingButton;
    RecordButton recordButton;
    PlaybackChip playbackChip;       // stands in for the input choices while a take plays

    juce::Rectangle<int> inputHeading, outputHeading, statusArea;
    juce::String status, warning;
    int numOutputChoices = 0, outputSpan = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeviceBar)
};

/** The full device dialog: device type, devices, channels, sample rate and buffer size. */
void showAudioSettings (juce::AudioDeviceManager&, juce::LookAndFeel&);

} // namespace sf2app
