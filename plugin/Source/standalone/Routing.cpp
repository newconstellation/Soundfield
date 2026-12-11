#include "Routing.h"
#include "CombinedDevice.h"
#include "DeviceBar.h"
#include "../Look.h"
#include "../Parameters.h"
#include "../PluginProcessor.h"

#include <sf2/OutputRouting.h>

namespace sf2app
{

using namespace sf2ui;

namespace
{
constexpr int four = sf2::RoutingSettings::numDirect;

juce::String dash() { return juce::String::fromUTF8 ("\xe2\x80\x93"); }
juce::String dot()  { return juce::String::fromUTF8 (" \xc2\xb7 "); }

int inputFormatOf (const SF2AudioProcessor& p)
{
    if (auto* v = p.apvts.getRawParameterValue (sf2::params::inputFormat))
        return juce::roundToInt (v->load());
    return 0;
}

/** Short names of the main output's channels, one per output it plays to (mono counts twice). */
juce::StringArray mainChannelNames (const SF2AudioProcessor& p)
{
    const auto layout = p.getOutputLayout();
    if (layout == juce::AudioChannelSet::mono())
        return { "M", "M" };
    if (layout == juce::AudioChannelSet::ambisonic (1))
    {
        const bool fuma = p.apvts.getRawParameterValue (sf2::params::bFormatOut)->load() > 0.5f;
        return fuma ? juce::StringArray { "W", "X", "Y", "Z" } : juce::StringArray { "W", "Y", "Z", "X" };
    }
    juce::StringArray names;
    for (auto type : layout.getChannelTypes())
        names.add (juce::AudioChannelSet::getAbbreviatedChannelTypeName (type));
    return names;
}

/** What each direct out carries: a short tag for chips and a name for rows. */
struct DirectName { juce::String tag, name; };

std::array<DirectName, four> directNames (const SF2AudioProcessor& p)
{
    auto ambiX = [] { return std::array<DirectName, four> { { { "W", "W" }, { "Y", "Y" }, { "Z", "Z" }, { "X", "X" } } }; };
    auto fuMa  = [] { return std::array<DirectName, four> { { { "W", "W" }, { "X", "X" }, { "Y", "Y" }, { "Z", "Z" } } }; };

    switch (p.getStandaloneDirectSignal())
    {
        case sf2::DirectSignal::AmbiX: return ambiX();
        case sf2::DirectSignal::FuMa:  return fuMa();
        case sf2::DirectSignal::Raw:   break;
    }
    const int format = inputFormatOf (p);
    if (format == static_cast<int> (sf2::InputFormat::FuMa))  return fuMa();
    if (format == static_cast<int> (sf2::InputFormat::AmbiX)) return ambiX();
    return { { { "1", "Capsule 1" }, { "2", "Capsule 2" }, { "3", "Capsule 3" }, { "4", "Capsule 4" } } };
}

int firstActive (const juce::BigInteger& bits) { return juce::jmax (0, bits.findNextSetBit (0)); }

} // namespace

/** Turns the direct outs on or off. Turning them on where they would clash or have no outputs
    moves them to the nearest free run of four first. */
static void setDirectOuts (SF2AudioProcessor& p, const RoutingController& routing, bool on)
{
    auto s = p.getStandaloneRouting();
    int first = s.directFirst;
    if (on && ! s.directOn)
    {
        const auto& layout = routing.getLayout();
        const bool ownDevice = p.getStandaloneDirectDevice().isNotEmpty() && RoutingController::canUseSecondDevice();
        if (ownDevice)
        {
            if (first + four > layout.directOutputs)
                first = 0;
        }
        else
        {
            const int outs = layout.mainOutputs;
            const bool fits = first + four <= outs;
            const bool clashes = first < s.mainFirst + s.mainSpan() && first + four > s.mainFirst;
            if (! fits || clashes)
                if (const int suggested = sf2::suggestDirectFirst (s, outs); suggested >= 0)
                    first = suggested;
        }
    }
    p.setStandaloneDirectOuts (on, first);
}

juce::String outputRange (int first, int count)
{
    return count <= 1 ? "Out " + juce::String (first + 1)
                      : "Out " + juce::String (first + 1) + dash() + juce::String (first + count);
}

//==============================================================================
RoutingController::RoutingController (juce::AudioDeviceManager& dm, SF2AudioProcessor& p)
    : devices (dm), processor (p)
{
    processor.onStandaloneRoutingChanged = [this] { apply(); };
    devices.addChangeListener (this);
    apply();
}

RoutingController::~RoutingController()
{
    processor.onStandaloneRoutingChanged = nullptr;
    devices.removeChangeListener (this);
    processor.setStandaloneDeviceOffsets (0, 0);
    combined::destroy();
}

bool RoutingController::canUseSecondDevice() { return combined::isSupported(); }

juce::StringArray RoutingController::getDeviceNames (bool input) const
{
    juce::StringArray names;
    if (auto* type = devices.getCurrentDeviceTypeObject())
        names = type->getDeviceNames (input);
    names.removeString (combined::deviceName());
    return names;
}

int RoutingController::outputsOf (const juce::String& deviceName) const
{
    auto* type = devices.getCurrentDeviceTypeObject();
    if (type == nullptr || deviceName.isEmpty())
        return 0;
    if (auto* device = devices.getCurrentAudioDevice())
        if (devices.getAudioDeviceSetup().outputDeviceName == deviceName)
            return device->getOutputChannelNames().size();
    std::unique_ptr<juce::AudioIODevice> probe (type->createDevice (deviceName, {}));
    return probe != nullptr ? probe->getOutputChannelNames().size() : 0;
}

void RoutingController::selectDevice (bool input, const juce::String& name)
{
    if (layout.combined)
    {
        // The combined device is rebuilt with the new choice.
        processor.setStandaloneDevices (input ? name : layout.input, input ? layout.main : name, true);
        return;
    }
    DeviceBar::selectDevice (devices, input, name);
}

void RoutingController::selectDirectDevice (const juce::String& name)
{
    const bool same = name.isEmpty() || name == layout.main;
    if (same == ! layout.combined && (same || name == layout.direct))
        return;   // no change

    // A device of their own starts at its first output; back on the main output's device they
    // go to the nearest outputs clear of the main output.
    if (same)
    {
        processor.setStandaloneDirectDevice ({});
        placeDirectsBesideMain (layout.mainOutputs);
        return;
    }
    processor.setStandaloneDirectDevice (name);
    processor.setStandaloneDirectOuts (processor.getStandaloneRouting().directOn, 0);
}

void RoutingController::placeDirectsBesideMain (int mainOutputs)
{
    // The main output is what you hear, so the direct outs never take it over here: with no room
    // beside it they are turned off.
    const auto s = processor.getStandaloneRouting();
    const int first = sf2::suggestDirectFirst (s, mainOutputs);
    if (first >= 0)
        processor.setStandaloneDirectOuts (s.directOn, first);
    else
        processor.setStandaloneDirectOuts (false, s.directFirst);
}

void RoutingController::apply()
{
    if (applying)
        return;
    const juce::ScopedValueSetter<bool> guard (applying, true);
    const bool firstRun = ! started;

    auto* type = devices.getCurrentDeviceTypeObject();
    auto setup = devices.getAudioDeviceSetup();
    const bool combinedOpen = setup.outputDeviceName == combined::deviceName();

    // The devices the user picked: what is open, unless it's the combined device (or SF2 has just
    // started and is about to rebuild one from its saved choice).
    const auto directWanted = processor.getStandaloneDirectDevice();
    const bool restoring = firstRun && directWanted.isNotEmpty() && processor.getStandaloneRouting().directOn
                           && processor.getStandaloneMainDevice().isNotEmpty();
    if (! combinedOpen && ! restoring && devices.getCurrentAudioDevice() != nullptr)
        processor.setStandaloneDevices (setup.inputDeviceName, setup.outputDeviceName, false);

    Layout next;
    next.input = processor.getStandaloneInputDevice();
    next.main  = processor.getStandaloneMainDevice();
    if (next.main.isEmpty())
        next.main = setup.outputDeviceName;
    if (next.input.isEmpty())
        next.input = setup.inputDeviceName;

    // A new main output device starts on its first output.
    if (lastMainDevice.isNotEmpty() && next.main != lastMainDevice)
        processor.setStandaloneMainFirst (0);

    // The main output moved onto the direct outs' device: they share it now.
    if (directWanted.isNotEmpty() && directWanted == next.main && ! firstRun)
    {
        processor.setStandaloneDirectDevice ({});
        placeDirectsBesideMain (outputsOf (next.main));
    }
    const auto directDevice = processor.getStandaloneDirectDevice();

    auto s = processor.getStandaloneRouting();
    const bool wantCombined = combined::isSupported() && type != nullptr && s.directOn && directDevice.isNotEmpty()
                              && directDevice != next.main && getDeviceNames (false).contains (directDevice);

    std::vector<combined::SubDevice> subs;
    if (wantCombined)
    {
        // Input first (it is the clock, and keeps its input numbers), then the direct outs' device,
        // then the main output's.
        juce::StringArray names;
        for (const auto& n : { next.input, directDevice, next.main })
            if (n.isNotEmpty())
                names.addIfNotAlreadyThere (n);
        subs = combined::create (names, next.problem);
    }

    if (! subs.empty())
    {
        int offset = 0, mainOffset = 0, directOffset = 0;
        for (const auto& sub : subs)
        {
            if (sub.name == next.main)       { mainOffset = offset;   next.mainOutputs = sub.outputs; }
            if (sub.name == directDevice)    { directOffset = offset; next.directOutputs = sub.outputs; }
            if (sub.name == next.input)      next.inputs = sub.inputs;
            offset += sub.outputs;
        }
        next.combined = true;
        next.direct = directDevice;
        processor.setStandaloneDeviceOffsets (mainOffset, directOffset);

        if (! combinedOpen)
        {
            type->scanForDevices();
            setup.inputDeviceName = setup.outputDeviceName = combined::deviceName();
            setup.useDefaultInputChannels = false;   // the input device comes first, so its numbers hold
            const auto error = devices.setAudioDeviceSetup (setup, true);
            if (error.isNotEmpty())
            {
                next.problem = error;
                next.combined = false;
            }
        }
    }

    if (! next.combined)
    {
        processor.setStandaloneDeviceOffsets (0, 0);
        if (combinedOpen && next.main.isNotEmpty())
        {
            // Back to the plain devices.
            setup.inputDeviceName = next.input;
            setup.outputDeviceName = next.main;
            devices.setAudioDeviceSetup (setup, true);
        }
        else if (! combinedOpen && devices.getCurrentAudioDevice() != nullptr)
        {
            // What is open is what is used (also when a saved combination couldn't be rebuilt).
            next.input = setup.inputDeviceName;
            next.main = setup.outputDeviceName;
            processor.setStandaloneDevices (next.input, next.main, false);
        }
        combined::destroy();
        next.direct = next.main;
        next.mainOutputs = next.directOutputs = outputsOf (next.main);
        if (auto* device = devices.getCurrentAudioDevice())
            next.inputs = device->getInputChannelNames().size();
    }

    if (next.combined && next.direct != lastDirectDevice && s.directFirst + sf2::RoutingSettings::numDirect > next.directOutputs)
        processor.setStandaloneDirectOuts (true, 0);
    lastMainDevice = next.main;
    lastDirectDevice = next.direct;

    auto* device = devices.getCurrentAudioDevice();
    if (device == nullptr)
    {
        layout = next;
        changes.sendChangeMessage();
        return;
    }
    started = true;

    // Before v1.6 the main output simply started at the device's first open output.
    if (processor.standaloneRoutingNeedsDevice())
        processor.resolveStandaloneRouting (firstActive (device->getActiveOutputChannels()));

    s = processor.getStandaloneRouting();
    if (next.mainOutputs > 0 && s.mainFirst >= next.mainOutputs)
        processor.setStandaloneMainFirst (0);

    const int numOuts = device->getOutputChannelNames().size();
    juce::BigInteger wanted;
    for (int out : sf2::wantedOutputs (processor.getStandaloneDeviceRouting(), numOuts))
        wanted.setBit (out);

    if (wanted == device->getActiveOutputChannels())
    {
        lastRequested = {};
    }
    else if (wanted != lastRequested && ! wanted.isZero())
    {
        // Asked once per change: if the device won't open them all, what it did open is used.
        lastRequested = wanted;
        setup = devices.getAudioDeviceSetup();
        setup.useDefaultOutputChannels = false;
        setup.outputChannels = wanted;
        const auto error = devices.setAudioDeviceSetup (setup, true);
        if (error.isNotEmpty())
            DBG ("Routing: " << error);
    }
    pushActiveOutputs();

    layout = next;
    changes.sendChangeMessage();
}

void RoutingController::pushActiveOutputs()
{
    std::vector<int> active;
    if (auto* device = devices.getCurrentAudioDevice())
    {
        const auto bits = device->getActiveOutputChannels();
        for (int i = bits.findNextSetBit (0); i >= 0; i = bits.findNextSetBit (i + 1))
            active.push_back (i);
    }
    processor.setStandaloneActiveOutputs (active);
}

void RoutingController::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (devices.getCurrentAudioDevice() == nullptr)
    {
        processor.setStandaloneActiveOutputs ({});
        changes.sendChangeMessage();
        return;
    }
    lastRequested = {};
    apply();
}

//==============================================================================
RoutingSummary summariseRouting (const SF2AudioProcessor& p)
{
    RoutingSummary r;
    const auto s = p.getStandaloneRouting();
    if (! s.directOn)
    {
        r.text = "Routing...";
        r.tooltip = "Where the main output and the mic direct outs go (Cmd+R)";
        return r;
    }

    const auto map = p.getStandaloneRoutingMap();
    if (map.anyClash)
    {
        r.state = RoutingSummary::State::problem;
        r.text = "Direct outs: clash";
        r.tooltip = "The direct outs share outputs with the main output, which is silent there. Click to fix";
    }
    else if (map.directMissing)
    {
        r.state = RoutingSummary::State::problem;
        r.text = "Direct outs: no outputs";
        r.tooltip = "The device doesn't have " + outputRange (s.directFirst, four) + ". Click to pick other outputs";
    }
    else
    {
        r.state = RoutingSummary::State::ok;
        const auto device = RoutingController::canUseSecondDevice() ? p.getStandaloneDirectDevice() : juce::String();
        r.text = "Direct" + dot() + (device.isNotEmpty() ? device.upToFirstOccurrenceOf (" ", false, false) + " "
                                                               + juce::String (s.directFirst + 1) + dash()
                                                               + juce::String (s.directFirst + four)
                                                         : outputRange (s.directFirst, four));
        r.tooltip = "Mic direct outs are playing on " + (device.isNotEmpty() ? device + dot() : juce::String())
                  + outputRange (s.directFirst, four) + ". Click for routing";
    }
    return r;
}

RoutingButton::RoutingButton (SF2AudioProcessor* p)
    : juce::Button ("Routing"), processor (p)
{
    setTitle ("Routing");
    timerCallback();
    startTimerHz (4);
}

void RoutingButton::timerCallback()
{
    if (processor == nullptr)
        return;
    auto next = summariseRouting (*processor);
    if (next.text != summary.text || next.state != summary.state)
    {
        summary = next;
        repaint();
    }
    setTooltip (summary.tooltip);
}

void RoutingButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const auto tint = summary.state == RoutingSummary::State::problem ? colour::levelClip : colour::direct;

    if (summary.state == RoutingSummary::State::off)
    {
        g.setColour (down ? colour::raised.darker (0.2f) : colour::raised);
        g.fillRoundedRectangle (r, space::radius);
        g.setColour (highlighted ? colour::dim : colour::line);
        g.drawRoundedRectangle (r, space::radius, 1.0f);
        g.setColour (colour::text);
        g.setFont (uiFont (13.0f));
        g.drawFittedText (summary.text, getLocalBounds().reduced (space::small, 0), juce::Justification::centred, 1, 0.85f);
        return;
    }

    g.setColour (tint.withAlpha (down ? 0.28f : (highlighted ? 0.22f : 0.15f)));
    g.fillRoundedRectangle (r, space::radius);
    g.setColour (tint.withAlpha (0.55f));
    g.drawRoundedRectangle (r, space::radius, 1.0f);

    auto area = getLocalBounds().reduced (space::small + 2, 0);
    const auto led = area.removeFromLeft (8).toFloat().withSizeKeepingCentre (7.0f, 7.0f);
    g.setColour (summary.state == RoutingSummary::State::ok ? colour::levelOk : colour::levelClip);
    g.fillEllipse (led);
    area.removeFromLeft (space::small);
    g.setColour (tint);
    g.setFont (uiFont (13.0f, true));
    g.drawFittedText (summary.text, area, juce::Justification::centredLeft, 1, 0.8f);
}

//==============================================================================
namespace
{
/** A level bar that falls back slowly, fed from peaks that other readers may also be clearing. */
struct Meter
{
    float level = 0.0f;
    void feed (float peak) { level = juce::jmax (peak, level * 0.8f); }
};

class RoutingPanel final : public juce::Component,
                           private juce::Timer,
                           private juce::ChangeListener
{
public:
    RoutingPanel (RoutingController& r, SF2AudioProcessor& p)
        : routing (r), devices (r.getDeviceManager()), processor (p)
    {
        setOpaque (true);

        outputDevice.setTitle ("Main output device");
        outputDevice.setTooltip ("The device the decoded sound plays on");
        outputDevice.onChange = [this] { routing.selectDevice (false, outputDevice.getText()); };

        mainFirst.setTitle ("Main output first output");
        mainFirst.setTooltip ("The output carrying the main output's first channel. The rest follow in order");
        mainFirst.onChange = [this] { if (mainFirst.getSelectedId() > 0) processor.setStandaloneMainFirst (mainFirst.getSelectedId() - 1); };

        directOn.setButtonText ("On");
        directOn.setTitle ("Mic direct outs");
        directOn.setTooltip ("Send the four mic channels to outputs of their own, for recording alongside the main output");
        directOn.onClick = [this] { setDirectOuts (processor, routing, directOn.getToggleState()); };

        directDevice.setTitle ("Direct outs device");
        directDevice.setTooltip (RoutingController::canUseSecondDevice()
                                     ? "The device the direct outs play on: the main output's, or another one, such as a "
                                       "Dante or recording interface. SF2 combines the devices for you"
                                     : "The direct outs play on the main output's device");
        directDevice.onChange = [this]
        {
            const int id = directDevice.getSelectedId();
            if (id == 1)
                routing.selectDirectDevice ({});
            else if (id > 1)
                routing.selectDirectDevice (directDevice.getText());
        };

        directFirst.setTitle ("Direct outs first output");
        directFirst.setTooltip ("The four outputs the direct outs are pinned to. They stay there whatever the output format");
        directFirst.onChange = [this]
        {
            if (directFirst.getSelectedId() > 0)
                processor.setStandaloneDirectOuts (processor.getStandaloneRouting().directOn, directFirst.getSelectedId() - 1);
        };

        signal.setTitle ("Direct outs signal");
        signal.setTooltip ("Raw: the four inputs exactly as they arrive. B-format: converted for the chosen mic "
                           "(capsule trims and polarity included; no wind filter, spacing correction, mounting or rotation)");
        signal.onChange = [this]
        {
            if (signal.getSelectedId() > 0)
                processor.setStandaloneDirectSignal (static_cast<sf2::DirectSignal> (signal.getSelectedId() - 1));
        };

        fixButton.onClick = [this]
        {
            if (suggestion >= 0)
                processor.setStandaloneDirectOuts (true, suggestion);
        };

        for (auto* c : std::initializer_list<juce::Component*> { &outputDevice, &mainFirst, &directOn, &directDevice,
                                                              &directFirst, &signal })
            addAndMakeVisible (c);
        addChildComponent (fixButton);

        routing.changes.addChangeListener (this);
        refresh (true);
        setSize (960, 716);
        startTimerHz (15);
    }

    ~RoutingPanel() override
    {
        routing.changes.removeChangeListener (this);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::shell);
        for (auto card : { mainCard, directCard, mapCard })
        {
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card.toFloat(), 8.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (card.toFloat().reduced (0.5f), 8.0f, 1.0f);
        }

        paintMainCard (g);
        paintDirectCard (g);
        paintMap (g);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (20);
        auto top = r.removeFromTop (cardHeight);
        mainCard = top.removeFromLeft ((top.getWidth() - 16) / 2);
        top.removeFromLeft (16);
        directCard = top;
        r.removeFromTop (16);
        mapCard = r;

        auto inner = [] (juce::Rectangle<int> card) { return card.reduced (16); };

        // Main card: heading, then device + first output.
        {
            auto m = inner (mainCard);
            m.removeFromTop (headingHeight);
            auto labels = m.removeFromTop (labelHeight);
            mainDeviceLabel = labels.removeFromLeft ((labels.getWidth() * 3) / 5 - 5);
            labels.removeFromLeft (10);
            mainFirstLabel = labels;
            auto controls = m.removeFromTop (comboHeight);
            outputDevice.setBounds (controls.removeFromLeft (mainDeviceLabel.getWidth()));
            controls.removeFromLeft (10);
            mainFirst.setBounds (controls);
            m.removeFromTop (14 + labelHeight + comboHeight + 14);   // lines up with the direct card's rows
            mainRows = m.removeFromTop (rowHeight * maxRows);
            mainNote = m;
        }

        // Direct card: heading with the switch, device + first output, signal, rows.
        {
            auto d = inner (directCard);
            auto heading = d.removeFromTop (headingHeight);
            directOn.setBounds (heading.removeFromRight (64).withSizeKeepingCentre (64, 22));
            directHeading = heading;
            auto labels = d.removeFromTop (labelHeight);
            directDeviceLabel = labels.removeFromLeft ((labels.getWidth() * 3) / 5 - 5);
            labels.removeFromLeft (10);
            directFirstLabel = labels;
            auto controls = d.removeFromTop (comboHeight);
            directDevice.setBounds (controls.removeFromLeft (directDeviceLabel.getWidth()));
            controls.removeFromLeft (10);
            directFirst.setBounds (controls);
            d.removeFromTop (14);
            signalLabel = d.removeFromTop (labelHeight);
            signal.setBounds (d.removeFromTop (comboHeight));
            d.removeFromTop (14);
            directRows = d.removeFromTop (rowHeight * maxRows);
            directNote = d;
        }

        // Map card: heading, slot rows, legend, warning.
        {
            auto m = inner (mapCard);
            mapHeading = m.removeFromTop (headingHeight);
            warningArea = m.removeFromBottom (44);
            m.removeFromBottom (10);
            legendArea = m.removeFromBottom (18);
            m.removeFromBottom (8);
            mapArea = m;
            fixButton.setBounds (warningArea.reduced (10, 8).removeFromRight (230));
        }
    }

private:
    static constexpr int cardHeight = 440, headingHeight = 26, labelHeight = 20, comboHeight = 28,
                         rowHeight = 26, maxRows = 8, slotsPerRow = 16;

    //==============================================================================
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh (true); }
    void timerCallback() override { refresh (false); }

    void refresh (bool devicesChanged)
    {
        const auto& layout = routing.getLayout();
        settings = processor.getStandaloneRouting();
        map = processor.getStandaloneRoutingMap();
        separate = layout.combined;
        numOuts = layout.mainOutputs;
        directOuts = separate ? layout.directOutputs : layout.mainOutputs;
        deviceName = layout.main;
        directName = separate ? layout.direct : layout.main;
        problem = layout.problem;
        mainNames = mainChannelNames (processor);
        directLabels = directNames (processor);
        suggestion = separate ? (directOuts >= four ? 0 : -1) : sf2::suggestDirectFirst (settings, numOuts);
        const double rate = processor.getCurrentSampleRate();
        latencyMs = rate > 0.0 ? 1000.0 * processor.getLatencySamples() / rate : 0.0;
        latencySamples = processor.getLatencySamples();

        // Rebuild the menus only when what they list changes, so an open one isn't yanked away.
        const auto key = deviceName + "|" + directName + "|" + juce::String (numOuts) + "|" + juce::String (directOuts) + "|"
                       + juce::String (settings.mainSpan()) + "|"
                       + juce::String (settings.mainFirst) + "|" + juce::String (inputFormatOf (processor));
        if (devicesChanged || key != menuKey)
        {
            menuKey = key;
            rebuildMenus();
        }

        if (! mainFirst.isPopupActive())
            mainFirst.setSelectedId (settings.mainFirst + 1, juce::dontSendNotification);
        if (! directFirst.isPopupActive())
            directFirst.setSelectedId (settings.directFirst + 1, juce::dontSendNotification);
        if (! signal.isPopupActive())
            signal.setSelectedId (static_cast<int> (processor.getStandaloneDirectSignal()) + 1, juce::dontSendNotification);
        directOn.setToggleState (settings.directOn, juce::dontSendNotification);
        directFirst.setEnabled (settings.directOn && directOuts >= four);
        signal.setEnabled (settings.directOn);
        directDevice.setEnabled (settings.directOn && RoutingController::canUseSecondDevice());
        if (! directDevice.isPopupActive())
        {
            const int index = separate ? otherDevices.indexOf (directName) : -1;
            directDevice.setSelectedId (index >= 0 ? index + 2 : 1, juce::dontSendNotification);
        }

        updateWarning();

        auto& meters = processor.getMeters();
        for (int k = 0; k < sf2::Engine::maxOutputs; ++k)
            mainMeters[static_cast<std::size_t> (k)].feed (meters.outputPeak[static_cast<std::size_t> (k)].load (std::memory_order_relaxed));
        for (int c = 0; c < four; ++c)
            directMeters[static_cast<std::size_t> (c)].feed (processor.takeDirectOutPeak (c));

        repaint();
    }

    void rebuildMenus()
    {
        const auto names = routing.getDeviceNames (false);
        outputDevice.clear (juce::dontSendNotification);
        outputDevice.addItemList (names, 1);
        outputDevice.setSelectedItemIndex (names.indexOf (deviceName), juce::dontSendNotification);

        // Direct outs: the main output's device, or any other.
        otherDevices = names;
        otherDevices.removeString (deviceName);
        directDevice.clear (juce::dontSendNotification);
        directDevice.addItem (deviceName.isNotEmpty() ? "Same as main output (" + deviceName + ")" : "Same as main output", 1);
        if (RoutingController::canUseSecondDevice())
            for (int i = 0; i < otherDevices.size(); ++i)
                directDevice.addItem (otherDevices[i], i + 2);

        const int span = settings.mainSpan();
        mainFirst.clear (juce::dontSendNotification);
        for (int first = 0; first < numOuts; ++first)
        {
            const int fits = juce::jmin (span, numOuts - first);
            mainFirst.addItem (outputRange (first, fits) + (fits < span ? "  (only " + juce::String (fits) + " outputs left)" : juce::String()),
                               first + 1);
        }

        directFirst.clear (juce::dontSendNotification);
        for (int first = 0; first + four <= directOuts; ++first)
        {
            const bool clashes = ! separate && first < settings.mainFirst + span && first + four > settings.mainFirst;
            directFirst.addItem (outputRange (first, four) + (clashes ? "  (clashes with the main output)" : juce::String()), first + 1);
        }
        if (directOuts < four)
            directFirst.addItem ("Needs 4 outputs", 1000);

        signal.clear (juce::dontSendNotification);
        const bool bIn = inputFormatOf (processor) != static_cast<int> (sf2::InputFormat::AFormat);
        signal.addItem (bIn ? "Raw input, untouched (B-format as it arrives)" : "Raw capsules, untouched (A-format)", 1);
        signal.addItem ("B-format, AmbiX (W Y Z X)", 2);
        signal.addItem ("B-format, FuMa (W X Y Z)", 3);
    }

    void updateWarning()
    {
        warningText = {};
        warningLevel = 0;
        juce::String fix;

        if (map.anyClash)
        {
            juce::StringArray silenced;
            for (int k = 0; k < settings.mainSpan(); ++k)
                if (map.clashed[static_cast<std::size_t> (k)])
                    silenced.add (k < mainNames.size() ? mainNames[k] : juce::String (k + 1));
            warningText = outputRange (settings.directFirst, four) + " carry the mic direct outs, so main channel"
                        + (silenced.size() > 1 ? "s " : " ") + silenced.joinIntoString (", ")
                        + (silenced.size() > 1 ? " are" : " is") + " silent there. The recording always keeps its outputs.";
            if (suggestion < 0)
                warningText += " There's no free run of four outputs: pick a smaller output format or another first output.";
            warningLevel = 2;
        }
        else if (settings.directOn && problem.isNotEmpty() && processor.getStandaloneDirectDevice().isNotEmpty())
        {
            warningText = "Couldn't send the direct outs to " + processor.getStandaloneDirectDevice() + ": " + problem;
            warningLevel = 2;
        }
        else if (settings.directOn && map.directMissing)
        {
            warningText = (directName.isNotEmpty() ? directName : juce::String ("This device")) + " has "
                        + juce::String (directOuts) + " output" + (directOuts == 1 ? "" : "s") + ", so the direct outs on "
                        + outputRange (settings.directFirst, four) + " can't all play.";
            if (! separate && numOuts - settings.mainSpan() < four && RoutingController::canUseSecondDevice())
                warningText += " Pick another device for them above.";
            warningLevel = 2;
        }
        else if (settings.directOn)
        {
            warningText = "Every output has one job.";
            warningLevel = 1;
        }
        else
        {
            warningText = "Mic direct outs are off. Turn them on to record the four mic channels alongside the main output.";
        }

        if (warningLevel == 2 && suggestion >= 0)
            fix = "Move direct outs to " + outputRange (suggestion, four);
        fixButton.setButtonText (fix);
        fixButton.setVisible (fix.isNotEmpty());
    }

    //==============================================================================
    void paintLabel (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area) const
    {
        g.setColour (colour::dim);
        g.setFont (uiFont (12.0f));
        g.drawText (text, area, juce::Justification::centredLeft);
    }

    static void paintChip (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& text, juce::Colour fill)
    {
        const auto chip = area.withSizeKeepingCentre (juce::jmax (24, 10 + text.length() * 7), 18).withX (area.getX());
        g.setColour (fill);
        g.fillRoundedRectangle (chip.toFloat(), 4.0f);
        g.setColour (colour::shell);
        g.setFont (uiFont (11.0f, true));
        g.drawText (text, chip, juce::Justification::centred);
    }

    void paintRow (juce::Graphics& g, juce::Rectangle<int> row, const juce::String& tag, juce::Colour tagColour,
                   const juce::String& name, const juce::String& destination, juce::Colour destColour, float level) const
    {
        auto r = row;
        paintChip (g, r.removeFromLeft (34), tag, tagColour);
        g.setColour (colour::text);
        g.setFont (uiFont (13.0f));
        if (name.isNotEmpty())
            g.drawFittedText (name, r.removeFromLeft (92), juce::Justification::centredLeft, 1, 0.8f);
        else
            r.removeFromLeft (space::unit);
        g.setColour (colour::faint);
        g.drawText (juce::String::fromUTF8 ("\xe2\x86\x92"), r.removeFromLeft (22), juce::Justification::centredLeft);

        auto meter = r.removeFromRight (juce::jmin (90, r.getWidth() / 4)).withSizeKeepingCentre (juce::jmin (90, r.getWidth() / 4), 6).toFloat();
        r.removeFromRight (space::small);
        g.setColour (destColour);
        g.setFont (numberFont (12.0f));
        g.drawFittedText (destination, r, juce::Justification::centredLeft, 1, 0.75f);

        g.setColour (colour::well);
        g.fillRoundedRectangle (meter, 3.0f);
        const float db = juce::Decibels::gainToDecibels (level, -60.0f);
        const float fill = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
        if (fill > 0.0f)
        {
            g.setColour (db > -1.0f ? colour::levelClip : (db > -12.0f ? colour::levelHot : colour::levelOk));
            g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * fill), 3.0f);
        }
    }

    static juce::String deviceOut (const juce::String& device, int deviceOutput)
    {
        return (device.isNotEmpty() ? device : juce::String ("Device")) + dot() + "Out " + juce::String (deviceOutput + 1);
    }

    void paintMainCard (juce::Graphics& g) const
    {
        auto m = mainCard.reduced (16);
        auto heading = m.removeFromTop (headingHeight);
        drawHeading (g, "Main output", heading);
        g.setColour (colour::accent);
        g.setFont (uiFont (12.0f, true));
        g.drawText (processor.getOutputDescription() + dot() + "set in the Output panel", heading, juce::Justification::centredRight);

        paintLabel (g, "Device", mainDeviceLabel);
        paintLabel (g, "First output", mainFirstLabel);

        const int span = settings.mainSpan();
        const bool twoColumns = span > maxRows;
        const int rowsPerColumn = twoColumns ? (span + 1) / 2 : span;
        g.setColour (colour::line);
        g.fillRect (mainRows.withHeight (1).translated (0, -8));
        for (int k = 0; k < span; ++k)
        {
            auto column = twoColumns ? (k < rowsPerColumn ? mainRows.withWidth (mainRows.getWidth() / 2 - 8)
                                                          : mainRows.withTrimmedLeft (mainRows.getWidth() / 2 + 8))
                                     : mainRows;
            const auto row = column.withHeight (rowHeight).translated (0, (k % juce::jmax (1, rowsPerColumn)) * rowHeight);
            const int dev = settings.mainFirst + k;
            const bool clashed = map.clashed[static_cast<std::size_t> (k)];
            const bool open = map.main[static_cast<std::size_t> (k)] >= 0;
            const auto name = k < mainNames.size() ? mainNames[k] : juce::String (k + 1);
            juce::String dest = twoColumns ? "Out " + juce::String (dev + 1) : deviceOut (deviceName, dev);
            auto destColour = colour::text;
            const auto out = "Out " + juce::String (dev + 1);
            if (clashed)             { dest = out + (twoColumns ? ": direct out" : ": held by a direct out"); destColour = colour::levelClip; }
            else if (dev >= numOuts) { dest = out + (twoColumns ? ": missing" : ": not on this device"); destColour = colour::faint; }
            else if (! open)         { dest = out + ": not open"; destColour = colour::faint; }
            const int meterIndex = settings.mainChannels == 1 ? 0 : k;
            paintRow (g, row, name, clashed ? colour::levelClip : colour::accent, twoColumns ? juce::String() : channelLongName (name),
                      dest, destColour, clashed ? 0.0f : mainMeters[static_cast<std::size_t> (meterIndex)].level);
        }

        g.setColour (colour::dim);
        g.setFont (uiFont (12.0f));
        g.drawFittedText ("The decoded sound: stereo, binaural, B-format or a speaker layout. Changing the format adds or "
                          "removes rows here; the direct outs don't move.",
                          mainNote.withTrimmedTop (8), juce::Justification::topLeft, 3, 0.9f);
    }

    static juce::String channelLongName (const juce::String& tag)
    {
        if (tag == "L")   return "Left";
        if (tag == "R")   return "Right";
        if (tag == "C")   return "Centre";
        if (tag == "M")   return "Mono";
        if (tag == "Lfe" || tag == "LFE") return "LFE";
        return tag;
    }

    void paintDirectCard (juce::Graphics& g) const
    {
        drawHeading (g, "Mic direct outs", directHeading);
        paintLabel (g, "Device", directDeviceLabel);
        paintLabel (g, "First output", directFirstLabel);
        paintLabel (g, "Signal", signalLabel);

        g.setColour (colour::line);
        g.fillRect (directRows.withHeight (1).translated (0, -8));
        for (int c = 0; c < four; ++c)
        {
            const auto row = directRows.withHeight (rowHeight).translated (0, c * rowHeight);
            const int dev = settings.directFirst + c;
            const auto& label = directLabels[static_cast<std::size_t> (c)];
            juce::String dest = deviceOut (directName, dev);
            auto destColour = colour::text;
            if (! settings.directOn)  { dest = "Off"; destColour = colour::faint; }
            else if (dev >= directOuts)  { dest = "Out " + juce::String (dev + 1) + ": not on this device"; destColour = colour::levelClip; }
            else if (map.direct[static_cast<std::size_t> (c)] < 0) { dest = "Out " + juce::String (dev + 1) + ": not open"; destColour = colour::levelClip; }
            paintRow (g, row, label.tag, settings.directOn ? colour::direct : colour::faint, label.name, dest, destColour,
                      settings.directOn ? directMeters[static_cast<std::size_t> (c)].level : 0.0f);
        }

        auto note = directNote.withTrimmedTop (8);
        if (settings.directOn)
        {
            g.setColour (colour::direct);
            g.fillEllipse (note.getX() + 1.0f, note.getY() + 4.0f, 8.0f, 8.0f);
            note.removeFromLeft (14);
        }
        g.setColour (colour::dim);
        g.setFont (uiFont (12.0f));
        const auto delay = juce::String (latencyMs, latencyMs < 10.0 ? 1 : 0) + " ms (" + juce::String (latencySamples) + " samples)";
        g.drawFittedText (settings.directOn
                              ? "Pinned to these outputs: they never move when the output format changes. Delayed " + delay
                                    + " to stay sample-aligned with the main output."
                                    + (separate ? " SF2 combines the devices; the input device sets the clock." : "")
                              : "Off. The four mic channels can be recorded alongside the main output, raw or as B-format.",
                          note, juce::Justification::topLeft, 3, 0.9f);
    }

    void paintDevice (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& name, int outputs, int rows,
                      bool showMain, bool showDirect) const
    {
        auto label = area.removeFromLeft (150);
        g.setColour (colour::dim);
        g.setFont (uiFont (12.0f, true));
        g.drawFittedText (name.isNotEmpty() ? name : juce::String ("No output device"),
                          label.withHeight (36).withTrimmedRight (space::small), juce::Justification::centredLeft, 2, 0.85f);

        const int span = settings.mainSpan();
        const int maxShown = rows * slotsPerRow;
        const int shown = juce::jmin (outputs, maxShown);
        const int gap = 4;
        const int slotW = (area.getWidth() - (slotsPerRow - 1) * gap) / slotsPerRow;
        const int slotH = 36;

        for (int i = 0; i < shown; ++i)
        {
            const bool last = i == maxShown - 1 && outputs > maxShown;
            const auto slot = juce::Rectangle<int> (area.getX() + (i % slotsPerRow) * (slotW + gap),
                                                    area.getY() + (i / slotsPerRow) * (slotH + gap), slotW, slotH).toFloat();
            const int k = i - settings.mainFirst;
            const bool isMain = showMain && k >= 0 && k < span;
            const bool isDirect = showDirect && settings.isDirectOutput (i);
            auto edge = colour::line;
            auto fill = colour::raised;
            auto ink = colour::faint;
            juce::String tag;
            if (last)
            {
                tag = juce::String::fromUTF8 ("\xe2\x80\xa6");
            }
            else if (isMain && isDirect)
            {
                edge = ink = colour::levelClip;
                fill = colour::levelClip.withAlpha (0.18f);
                tag = "Clash";
            }
            else if (isDirect)
            {
                edge = ink = colour::direct;
                fill = colour::direct.withAlpha (0.15f);
                tag = directLabels[static_cast<std::size_t> (i - settings.directFirst)].tag;
                if (tag.length() == 1 && tag.containsOnly ("1234"))
                    tag = "Cap " + tag;
            }
            else if (isMain)
            {
                edge = ink = colour::accent;
                fill = colour::accent.withAlpha (0.15f);
                tag = k < mainNames.size() ? mainNames[k] : juce::String (k + 1);
            }

            g.setColour (fill);
            g.fillRoundedRectangle (slot, 5.0f);
            g.setColour (edge);
            g.drawRoundedRectangle (slot.reduced (0.5f), 5.0f, 1.0f);

            auto text = slot.toNearestInt().reduced (2, 3);
            if (last)
            {
                g.setColour (colour::faint);
                g.setFont (numberFont (10.0f));
                g.drawFittedText (tag + " " + juce::String (outputs), text, juce::Justification::centred, 1, 0.7f);
                continue;
            }
            if (tag.isNotEmpty())
            {
                g.setColour (ink);
                g.setFont (uiFont (10.5f, true));
                g.drawFittedText (tag, text.removeFromTop (text.getHeight() / 2), juce::Justification::centredBottom, 1, 0.7f);
            }
            g.setColour (ink);
            g.setFont (numberFont (10.0f));
            g.drawText (juce::String (i + 1), text, tag.isNotEmpty() ? juce::Justification::centredTop : juce::Justification::centred);
        }
        if (outputs == 0)
        {
            g.setColour (colour::faint);
            g.setFont (uiFont (12.0f));
            g.drawText ("No outputs", area.withHeight (slotH), juce::Justification::centredLeft);
        }

    }

    void paintMap (juce::Graphics& g) const
    {
        drawHeading (g, "What each output carries", mapHeading);

        // One device: two rows of its outputs. Direct outs on their own device: a row for each.
        const int slotH = 36, gap = 4;
        if (separate)
        {
            paintDevice (g, mapArea.withHeight (slotH), deviceName, numOuts, 1, true, false);
            paintDevice (g, mapArea.withTrimmedTop (slotH + gap).withHeight (slotH), directName, directOuts, 1, false, true);
        }
        else
        {
            paintDevice (g, mapArea, deviceName, numOuts, 2, true, true);
        }

        // Legend.
        auto legend = legendArea;
        const std::pair<juce::Colour, const char*> entries[] = { { colour::accent, "Main output" },
                                                                 { colour::direct, "Mic direct outs" },
                                                                 { colour::levelClip, "Clash (both want it)" },
                                                                 { colour::line, "Free" } };
        g.setFont (uiFont (11.5f));
        for (const auto& [c, text] : entries)
        {
            auto e = legend.removeFromLeft (juce::jmax (60, 26 + juce::roundToInt (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text))));
            g.setColour (c);
            g.fillRoundedRectangle (e.removeFromLeft (10).withSizeKeepingCentre (10, 10).toFloat(), 2.0f);
            e.removeFromLeft (6);
            g.setColour (colour::dim);
            g.drawText (text, e, juce::Justification::centredLeft);
            legend.removeFromLeft (10);
        }

        // Warning (or all-clear).
        auto w = warningArea.toFloat();
        if (warningLevel == 2)
        {
            g.setColour (colour::levelClip.withAlpha (0.12f));
            g.fillRoundedRectangle (w, 6.0f);
            g.setColour (colour::levelClip.withAlpha (0.45f));
            g.drawRoundedRectangle (w.reduced (0.5f), 6.0f, 1.0f);
        }
        auto text = warningArea.reduced (12, 4);
        if (fixButton.isVisible())
            text.removeFromRight (fixButton.getWidth() + 12);
        g.setColour (warningLevel == 2 ? colour::levelClip.brighter (0.4f) : (warningLevel == 1 ? colour::levelOk : colour::dim));
        g.setFont (uiFont (12.5f));
        g.drawFittedText (warningText, text, juce::Justification::centredLeft, 2, 0.85f);
    }

    //==============================================================================
    RoutingController& routing;
    juce::AudioDeviceManager& devices;
    SF2AudioProcessor& processor;

    juce::ComboBox outputDevice, mainFirst, directDevice, directFirst, signal;
    juce::ToggleButton directOn;
    juce::TextButton fixButton;

    juce::Rectangle<int> mainCard, directCard, mapCard;
    juce::Rectangle<int> mainDeviceLabel, mainFirstLabel, mainRows, mainNote;
    juce::Rectangle<int> directHeading, directDeviceLabel, directFirstLabel, signalLabel, directRows, directNote;
    juce::Rectangle<int> mapHeading, mapArea, legendArea, warningArea;

    sf2::RoutingSettings settings;
    sf2::RoutingMap map;
    int numOuts = 0, directOuts = 0, suggestion = -1, warningLevel = 0, latencySamples = 0;
    bool separate = false;
    double latencyMs = 0.0;
    juce::String deviceName, directName, problem, menuKey, warningText;
    juce::StringArray otherDevices;
    juce::StringArray mainNames;
    std::array<DirectName, four> directLabels;
    std::array<Meter, sf2::Engine::maxOutputs> mainMeters;
    std::array<Meter, four> directMeters;
};

class RoutingWindow final : public juce::DocumentWindow
{
public:
    RoutingWindow (RoutingController& r, SF2AudioProcessor& p, juce::LookAndFeel& look)
        : DocumentWindow ("Routing", colour::shell, closeButton)
    {
        setUsingNativeTitleBar (true);
        auto* panel = new RoutingPanel (r, p);
        panel->setLookAndFeel (&look);
        setContentOwned (panel, true);
        setResizable (false, false);
        centreWithSize (getWidth(), getHeight());
    }

    ~RoutingWindow() override
    {
        if (auto* c = getContentComponent())
            c->setLookAndFeel (nullptr);
    }

    void closeButtonPressed() override { delete this; }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            delete this;
            return true;
        }
        return DocumentWindow::keyPressed (key);
    }
};
} // namespace

void showRouting (RoutingController& r, SF2AudioProcessor& p, juce::LookAndFeel& look,
                  juce::Component::SafePointer<juce::DocumentWindow>& window)
{
    if (window == nullptr)
    {
        window = new RoutingWindow (r, p, look);
        window->setVisible (true);
    }
    window->toFront (true);
}

void setDirectOutsFromMenu (SF2AudioProcessor& p, RoutingController& routing, bool on)
{
    setDirectOuts (p, routing, on);
}

} // namespace sf2app
