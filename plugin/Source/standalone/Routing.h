#pragma once

// The standalone app's output routing (sf2/OutputRouting.h has the rules).
//
// RoutingController keeps the audio device's open outputs in step with SF2's routing: the main
// output's window plus the four mic direct outs, wherever they are pinned. It tells the processor
// which device output each of its channels is, and resolves settings saved before v1.6. When the
// direct outs go to a different device from the main output, it opens a combined device made of
// the input, direct-out and main output devices (CombinedDevice.h) and keeps the devices the user
// picked, so menus show those rather than the combined one.
//
// RoutingPanel is the Routing window: a card for the main output, a card for the mic direct outs
// (on/off, first output, signal), a map of what every output of the device carries, and a warning
// with a one-click fix when the two clash. RoutingButton is its entry in the device strip.

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

class SF2AudioProcessor;

namespace sf2app
{

class RoutingController final : private juce::ChangeListener
{
public:
    RoutingController (juce::AudioDeviceManager&, SF2AudioProcessor&);
    ~RoutingController() override;

    /** Opens the device and outputs the routing needs and passes the open ones to the processor. */
    void apply();

    /** The devices as the user sees them. */
    struct Layout
    {
        bool combined = false;            // the direct outs are on their own device
        juce::String input, main, direct; // direct == main unless combined
        int inputs = 0, mainOutputs = 0, directOutputs = 0;
        juce::String problem;             // why the devices couldn't be combined, if they couldn't
    };
    const Layout& getLayout() const noexcept { return layout; }

    /** Device names for menus (without the combined device). */
    juce::StringArray getDeviceNames (bool input) const;

    /** Picks the input or main output device, keeping everything else. */
    void selectDevice (bool input, const juce::String& name);

    /** Picks the direct outs' device; empty (or the main output's) for "same as the main output". */
    void selectDirectDevice (const juce::String& name);

    /** True where the direct outs can have a device of their own. */
    static bool canUseSecondDevice();

    juce::AudioDeviceManager& getDeviceManager() noexcept { return devices; }

    /** Called after the devices or the layout change, for the windows that show them. */
    juce::ChangeBroadcaster changes;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void pushActiveOutputs();
    int outputsOf (const juce::String& deviceName) const;
    void placeDirectsBesideMain (int mainOutputs);

    juce::AudioDeviceManager& devices;
    SF2AudioProcessor& processor;
    juce::String lastMainDevice, lastDirectDevice;
    juce::BigInteger lastRequested;
    Layout layout;
    bool applying = false, started = false;

    JUCE_DECLARE_NON_COPYABLE (RoutingController)
};

//==============================================================================
/** Text and state for the routing summary in the device strip and the Audio menu. */
struct RoutingSummary
{
    enum class State { off, ok, problem };
    State state = State::off;
    juce::String text;      // "Direct · Out 5–8", "Direct outs: clash", ...
    juce::String tooltip;
};

RoutingSummary summariseRouting (const SF2AudioProcessor&);

/** "Out 5–8" style range, from 0-based device outputs. */
juce::String outputRange (int first, int count);

/** The device strip's button: "Routing..." when the direct outs are off, otherwise a teal chip
    with where they go (red when they clash or can't play). */
class RoutingButton final : public juce::Button,
                            private juce::Timer
{
public:
    explicit RoutingButton (SF2AudioProcessor*);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    void timerCallback() override;

    SF2AudioProcessor* processor;
    RoutingSummary summary;
};

/** Turns the mic direct outs on or off; turning them on where they'd clash or have no outputs
    moves them to the nearest free run of four first. */
void setDirectOutsFromMenu (SF2AudioProcessor&, RoutingController&, bool on);

/** Opens the Routing window, or brings it to the front. The window closes itself if the processor
    goes away (Reset to Default rebuilds it). */
void showRouting (RoutingController&, SF2AudioProcessor&, juce::LookAndFeel&,
                  juce::Component::SafePointer<juce::DocumentWindow>& window);

} // namespace sf2app
