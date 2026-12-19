#include "DeviceBar.h"
#include "MicPermission.h"
#include "../Look.h"
#include "../PluginProcessor.h"

#include <sf2/Engine.h>
#include <sf2/OutputRouting.h>

namespace sf2app
{

using namespace sf2ui;

namespace
{
constexpr int controlHeight = 28;
constexpr int recordButtonWidth = 120;

int firstActive (const juce::BigInteger& channels)
{
    return juce::jmax (0, channels.findNextSetBit (0));
}

juce::String channelRange (const juce::String& prefix, int first, int last)
{
    return first == last ? prefix + " " + juce::String (first + 1)
                         : prefix + " " + juce::String (first + 1) + juce::String::fromUTF8 ("\xe2\x80\x93") + juce::String (last + 1);
}

juce::String applySetup (juce::AudioDeviceManager& dm, const juce::AudioDeviceManager::AudioDeviceSetup& setup)
{
    const auto error = dm.setAudioDeviceSetup (setup, true);
    if (error.isNotEmpty())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Audio device", error);
    return error;
}
} // namespace

//==============================================================================
DeviceBar::DeviceBar (juce::AudioDeviceManager& dm, SF2AudioProcessor* p, RoutingController* r, juce::Value muteInput,
                      std::function<void()> showSettings, std::function<void()> showRouting,
                      std::function<void()> showRecorder, std::function<void()> showPlayer)
    : devices (dm), processor (p), routing (r), mute (muteInput), routingButton (p), recordButton (p), playbackChip (p)
{
    setOpaque (true);

    inputDevice.setTitle ("Input device");
    inputDevice.setTooltip ("The audio interface your ambisonic mic is plugged into");
    inputDevice.setTextWhenNothingSelected ("No input device");
    inputDevice.onChange = [this]
    {
        if (routing != nullptr) routing->selectDevice (true, inputDevice.getText());
        else                    selectDevice (devices, true, inputDevice.getText());
    };

    inputChannels.setTitle ("Input channels");
    inputChannels.setTooltip ("The four inputs carrying the mic's capsules (or W, X, Y, Z), in order");
    inputChannels.onChange = [this] { selectInputs (devices, inputChannels.getSelectedId() - 1); };

    outputDevice.setTitle ("Output device");
    outputDevice.setTooltip ("Where SF2 plays the decoded sound: headphones, speakers or an interface");
    outputDevice.setTextWhenNothingSelected ("No output device");
    outputDevice.onChange = [this]
    {
        if (routing != nullptr) routing->selectDevice (false, outputDevice.getText());
        else                    selectDevice (devices, false, outputDevice.getText());
    };

    outputChannels.setTitle ("Output channels");
    outputChannels.setTooltip ("The outputs the main output plays on. Mic direct outs: Routing");
    outputChannels.onChange = [this]
    {
        if (processor != nullptr && outputChannels.getSelectedId() > 0)
            processor->setStandaloneMainFirst (outputChannels.getSelectedId() - 1);
    };

    routingButton.onClick = std::move (showRouting);
    recordButton.onClick = std::move (showRecorder);
    playbackChip.onClick = std::move (showPlayer);
    playbackChip.onShowChange = [this] (bool show)
    {
        playbackChip.setVisible (show);
        inputDevice.setVisible (! show);
        inputChannels.setVisible (! show);
    };

    muteButton.setClickingTogglesState (true);
    muteButton.getToggleStateValue().referTo (mute);
    muteButton.setTooltip ("Silences the mic. Use it if you hear feedback from speakers");
    muteButton.onStateChange = [this]
    {
        muteButton.setButtonText (muteButton.getToggleState() ? "Input muted" : "Mute input");
    };
    muteButton.onStateChange();

    settingsButton.setTooltip ("Sample rate, buffer size and every channel (Cmd+,)");
    settingsButton.onClick = std::move (showSettings);

    fixButton.setButtonText ("Allow microphone...");
    fixButton.setTooltip ("macOS is blocking SF2 from the audio input. Turn SF2 on under "
                          "Privacy & Security > Microphone, then reopen SF2.");
    fixButton.onClick = [] { mic::openPrivacySettings(); };

    for (auto* c : std::initializer_list<juce::Component*> { &inputDevice, &inputChannels, &outputDevice,
                                                              &outputChannels, &muteButton, &settingsButton, &routingButton,
                                                              &recordButton })
        addAndMakeVisible (c);
    addChildComponent (fixButton);
    addChildComponent (playbackChip);

    devices.addChangeListener (this);
    if (routing != nullptr)
        routing->changes.addChangeListener (this);
    refresh();
    startTimer (500);
}

DeviceBar::~DeviceBar()
{
    devices.removeChangeListener (this);
    if (routing != nullptr)
        routing->changes.removeChangeListener (this);
}

//==============================================================================
void DeviceBar::selectDevice (juce::AudioDeviceManager& dm, bool input, const juce::String& name)
{
    auto setup = dm.getAudioDeviceSetup();
    auto* type = dm.getCurrentDeviceTypeObject();
    const bool separate = type == nullptr || type->hasSeparateInputsAndOutputs();

    if (input || ! separate)
    {
        if (setup.inputDeviceName == name && separate)
            return;
        setup.inputDeviceName = name;
        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();
        setup.inputChannels.setRange (0, inputsNeeded, true);
    }
    if (! input || ! separate)
    {
        if (setup.outputDeviceName == name && separate)
            return;
        setup.outputDeviceName = name;
        setup.useDefaultOutputChannels = false;
        setup.outputChannels.clear();
        setup.outputChannels.setRange (0, sf2::Engine::maxOutputs, true);
    }
    applySetup (dm, setup);
}

void DeviceBar::selectInputs (juce::AudioDeviceManager& dm, int first)
{
    if (first < 0)
        return;
    auto setup = dm.getAudioDeviceSetup();
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    setup.inputChannels.setRange (first, inputsNeeded, true);
    applySetup (dm, setup);
}

//==============================================================================
void DeviceBar::changeListenerCallback (juce::ChangeBroadcaster*)
{
    refresh();
}

void DeviceBar::timerCallback()
{
    updateStatus();
}

void DeviceBar::refresh()
{
    const auto setup = devices.getAudioDeviceSetup();
    auto* device = devices.getCurrentAudioDevice();

    auto fillDevices = [] (juce::ComboBox& box, const juce::StringArray& names, const juce::String& current)
    {
        box.clear (juce::dontSendNotification);
        box.addItemList (names, 1);
        const int index = names.indexOf (current);
        box.setSelectedItemIndex (index, juce::dontSendNotification);
        if (index < 0)
            box.setSelectedId (0, juce::dontSendNotification);
    };

    if (auto* type = devices.getCurrentDeviceTypeObject())
    {
        if (routing != nullptr)
        {
            // The devices the user picked, even while SF2 has them combined.
            const auto& layout = routing->getLayout();
            fillDevices (inputDevice, routing->getDeviceNames (true), layout.input);
            fillDevices (outputDevice, routing->getDeviceNames (false), layout.main);
        }
        else
        {
            type->scanForDevices();
            fillDevices (inputDevice, type->getDeviceNames (true), setup.inputDeviceName);
            fillDevices (outputDevice, type->getDeviceNames (false), setup.outputDeviceName);
        }
    }

    // Input channel choices: every run of four consecutive inputs (of the input device: a combined
    // device lists it first).
    inputChannels.clear (juce::dontSendNotification);
    int numIns = device != nullptr ? device->getInputChannelNames().size() : 0;
    if (routing != nullptr && routing->getLayout().combined)
        numIns = juce::jmin (numIns, routing->getLayout().inputs);
    if (numIns >= inputsNeeded)
    {
        for (int first = 0; first + inputsNeeded <= numIns; ++first)
            inputChannels.addItem (channelRange ("In", first, first + inputsNeeded - 1), first + 1);
        inputChannels.setSelectedId (firstActive (device->getActiveInputChannels()) + 1, juce::dontSendNotification);
    }
    else if (numIns > 0)
    {
        inputChannels.addItem (channelRange ("In", 0, numIns - 1), 1);
        inputChannels.setSelectedId (1, juce::dontSendNotification);
    }
    inputChannels.setEnabled (numIns > inputsNeeded);

    // Output choices: where the main output starts; the format's channels follow from there.
    numOutputChoices = device != nullptr ? device->getOutputChannelNames().size() : 0;
    if (routing != nullptr)
        numOutputChoices = routing->getLayout().mainOutputs;
    outputSpan = -1;
    refreshOutputChoices();

    updateStatus();
}

void DeviceBar::refreshOutputChoices()
{
    const int span = processor != nullptr ? processor->getStandaloneRouting().mainSpan() : sf2::Engine::maxOutputs;
    const int first = processor != nullptr ? processor->getStandaloneRouting().mainFirst
                                           : firstActive (devices.getCurrentAudioDevice() != nullptr
                                                              ? devices.getCurrentAudioDevice()->getActiveOutputChannels()
                                                              : juce::BigInteger());
    if (outputChannels.isPopupActive())
        return;

    if (span != outputSpan)
    {
        outputSpan = span;
        outputChannels.clear (juce::dontSendNotification);
        for (int f = 0; f < numOutputChoices; ++f)
            outputChannels.addItem (channelRange ("Out", f, juce::jmin (numOutputChoices, f + span) - 1), f + 1);
        outputChannels.setEnabled (numOutputChoices > 1);
    }
    if (numOutputChoices > 0 && outputChannels.getSelectedId() != first + 1)
        outputChannels.setSelectedId (first + 1, juce::dontSendNotification);
}

void DeviceBar::updateStatus()
{
    refreshOutputChoices();

    auto* device = devices.getCurrentAudioDevice();
    juce::String newStatus, newWarning, tip;

    if (device == nullptr)
    {
        newWarning = "No audio device";
    }
    else
    {
        const double rate = device->getCurrentSampleRate();
        const int block = device->getCurrentBufferSizeSamples();
        const int latency = device->getInputLatencyInSamples() + device->getOutputLatencyInSamples() + block;
        newStatus = juce::String (rate / 1000.0, std::fmod (rate, 1000.0) < 1.0 ? 0 : 1) + " kHz  "
                  + juce::String (block) + " smp";
        tip = device->getName() + ": " + juce::String (rate, 0) + " Hz, " + juce::String (block)
            + "-sample buffer, about " + juce::String (1000.0 * latency / juce::jmax (1.0, rate), 1)
            + " ms through the device (plus SF2's own latency, shown at the top)";

        const int ins = device->getActiveInputChannels().countNumberOfSetBits();
        if (ins < inputsNeeded)
            newWarning = ins == 0 ? "No inputs on this device" : "Needs 4 inputs (has " + juce::String (ins) + ")";
    }

    const bool micBlocked = mic::access() == mic::Access::denied;
    if (micBlocked)
        newWarning = {};

    if (newStatus != status || newWarning != warning || micBlocked != fixButton.isVisible())
    {
        status = newStatus;
        warning = newWarning;
        fixButton.setVisible (micBlocked);
        resized();
        repaint();
    }
    setTooltip (tip);
}

//==============================================================================
void DeviceBar::paint (juce::Graphics& g)
{
    g.fillAll (colour::panel);
    g.setColour (colour::line);
    g.fillRect (getLocalBounds().removeFromTop (1));

    drawHeading (g, "Input", inputHeading);
    drawHeading (g, "Output", outputHeading);

    if (warning.isNotEmpty())
    {
        g.setColour (colour::levelHot);
        g.setFont (uiFont (12.0f, true));
        g.drawFittedText (warning, statusArea, juce::Justification::centredRight, 1, 0.9f);
    }
    else if (! fixButton.isVisible())
    {
        g.setColour (colour::dim);
        g.setFont (numberFont (12.0f));
        g.drawFittedText (status, statusArea, juce::Justification::centredRight, 1, 0.9f);
    }
}

void DeviceBar::resized()
{
    auto r = getLocalBounds().reduced (space::large, 0);
    r.removeFromTop (1);
    r = r.withSizeKeepingCentre (r.getWidth(), controlHeight);

    // Right: settings, mute, routing, then the status (or a warning) in what's left.
    settingsButton.setBounds (r.removeFromRight (128));
    r.removeFromRight (space::small);
    muteButton.setBounds (r.removeFromRight (100));
    r.removeFromRight (space::small);
    routingButton.setBounds (r.removeFromRight (164));
    r.removeFromRight (space::small);
    recordButton.setBounds (r.removeFromRight (recordButtonWidth));
    r.removeFromRight (space::large);

    const int headingWidth = 52, channelsWidth = 84, gap = 24;
    const int leftFixed = 2 * (headingWidth + channelsWidth + space::unit) + gap;

    // The sample-rate readout gives way first on a narrow window (it is also the strip's tooltip).
    int statusWidth = fixButton.isVisible() ? 150 : (warning.isNotEmpty() ? 150 : 110);
    if (r.getWidth() - statusWidth - space::large - leftFixed < 2 * 120 && ! fixButton.isVisible() && warning.isEmpty())
        statusWidth = 0;
    statusArea = r.removeFromRight (statusWidth);
    fixButton.setBounds (statusArea);
    if (statusWidth > 0)
        r.removeFromRight (space::large);

    // Left: input then output, each a heading, a device and a channel range.
    const int deviceWidth = juce::jlimit (110, 280, (r.getWidth() - leftFixed) / 2);

    auto side = [&] (juce::Rectangle<int>& heading, juce::ComboBox& device, juce::ComboBox& channels)
    {
        heading = r.removeFromLeft (headingWidth);
        device.setBounds (r.removeFromLeft (deviceWidth));
        r.removeFromLeft (space::unit);
        channels.setBounds (r.removeFromLeft (channelsWidth));
    };
    side (inputHeading, inputDevice, inputChannels);
    playbackChip.setBounds (inputDevice.getBounds().getUnion (inputChannels.getBounds()));
    r.removeFromLeft (gap);
    side (outputHeading, outputDevice, outputChannels);
}

//==============================================================================
namespace
{
class SettingsContent final : public juce::Component
{
public:
    explicit SettingsContent (juce::AudioDeviceManager& dm)
        : selector (dm, 0, DeviceBar::inputsNeeded, 0, sf2::maxRoutedOutputs, false, false, false, false)
    {
        addAndMakeVisible (selector);
        note.setText ("SF2 reads four inputs: the mic's capsules (A-format) or W, X, Y, Z (B-format). "
                      "Which outputs SF2 plays on (the main output and the mic direct outs) is set in Audio > Routing.",
                      juce::dontSendNotification);
        note.setColour (juce::Label::textColourId, colour::dim);
        note.setFont (uiFont (12.0f));
        note.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (note);
        setSize (560, 500);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::shell);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (space::large);
        note.setBounds (r.removeFromBottom (40));
        selector.setBounds (r);
    }

private:
    juce::AudioDeviceSelectorComponent selector;
    juce::Label note;
};
} // namespace

void showAudioSettings (juce::AudioDeviceManager& dm, juce::LookAndFeel& look)
{
    auto content = std::make_unique<SettingsContent> (dm);
    content->setLookAndFeel (&look);

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (content.release());
    o.dialogTitle = "Audio Settings";
    o.dialogBackgroundColour = colour::shell;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

} // namespace sf2app
