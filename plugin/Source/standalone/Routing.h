#pragma once

// The standalone app's output routing (sf2/OutputRouting.h has the rules).
//
// RoutingController keeps the audio device's open outputs in step with SF2's routing: the main
// output's window plus the four mic direct outs, wherever they are pinned. It tells the processor
// which device output each of its channels is, and resolves settings saved before v1.6.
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

    /** Opens the outputs the routing needs and passes the open ones to the processor. */
    void apply();

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void pushActiveOutputs();

    juce::AudioDeviceManager& devices;
    SF2AudioProcessor& processor;
    juce::String lastOutputDevice;
    juce::BigInteger lastRequested;
    bool applying = false;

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
void setDirectOutsFromMenu (SF2AudioProcessor&, juce::AudioDeviceManager&, bool on);

/** Opens the Routing window, or brings it to the front. The window closes itself if the processor
    goes away (Reset to Default rebuilds it). */
void showRouting (juce::AudioDeviceManager&, SF2AudioProcessor&, juce::LookAndFeel&,
                  juce::Component::SafePointer<juce::DocumentWindow>& window);

} // namespace sf2app
