// Plug-in level tests: presets, A/B compare and their click-free switching, and Mic Direct Outs.

#include "../plugin/Source/Parameters.h"
#include "../plugin/Source/PluginProcessor.h"
#include "../plugin/Source/Presets.h"
#include "../plugin/Source/Exporter.h"
#include "../plugin/Source/PluginEditor.h"

#include <gtest/gtest.h>
#include <juce_events/juce_events.h>

#include <cmath>
#include <memory>

namespace
{
namespace p = sf2::params;

class JuceEnvironment final : public ::testing::Environment
{
public:
    void SetUp() override    { juce::MessageManager::getInstance(); }
    void TearDown() override { juce::MessageManager::deleteInstance(); juce::DeletedAtShutdown::deleteAll(); }
};

const auto* const juceEnvironment = ::testing::AddGlobalTestEnvironment (new JuceEnvironment());

std::unique_ptr<SF2AudioProcessor> makeProcessor()
{
    return std::unique_ptr<SF2AudioProcessor> (dynamic_cast<SF2AudioProcessor*> (createPluginFilter()));
}

float get (SF2AudioProcessor& proc, const juce::String& id)
{
    auto* param = proc.apvts.getParameter (id);
    return param->convertFrom0to1 (param->getValue());
}

void set (SF2AudioProcessor& proc, const juce::String& id, float value)
{
    auto* param = proc.apvts.getParameter (id);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}

juce::MemoryBlock stateOf (SF2AudioProcessor& proc)
{
    juce::MemoryBlock block;
    proc.getStateInformation (block);
    return block;
}

/** A preset file in the user folder, deleted afterwards. */
struct TempPreset
{
    explicit TempPreset (const juce::String& n) : name (n) {}
    ~TempPreset() { file().deleteFile(); }
    juce::File file() const { return sf2::presets::Manager::getUserFolder().getChildFile (name + sf2::presets::fileSuffix); }
    juce::String name;
};
} // namespace

//==============================================================================
TEST (Presets, SoundAndSetupListsCoverDifferentParameters)
{
    const auto& sound = sf2::presets::soundParameterIds();
    const auto& setup = sf2::presets::setupParameterIds();
    auto proc = makeProcessor();
    for (const auto& id : sound)
    {
        EXPECT_NE (proc->apvts.getParameter (id), nullptr) << id;
        EXPECT_FALSE (setup.contains (id)) << id;
    }
    for (const auto& id : setup)
        EXPECT_NE (proc->apvts.getParameter (id), nullptr) << id;
    EXPECT_FALSE (sound.contains (p::liveMode));
    EXPECT_FALSE (sound.contains (p::bFormatOut));
}

TEST (Presets, FactoryPresetSetsSoundAndKeepsSetup)
{
    auto proc = makeProcessor();
    set (*proc, p::micModel, 2.0f);
    set (*proc, p::gain, 6.0f);

    const auto& entries = proc->presets.refresh();
    const auto it = std::find_if (entries.begin(), entries.end(), [] (const auto& e) { return e.name == "ORTF"; });
    ASSERT_NE (it, entries.end());
    ASSERT_TRUE (proc->presets.load (*it));

    EXPECT_EQ (juce::roundToInt (get (*proc, p::stereoType)), 2);
    EXPECT_NEAR (get (*proc, p::gain), 0.0f, 1.0e-4f);           // back to the default
    EXPECT_EQ (juce::roundToInt (get (*proc, p::micModel)), 2);  // setup untouched
    EXPECT_EQ (proc->presets.getCurrentName(), "ORTF");
    EXPECT_FALSE (proc->presets.isModified());

    set (*proc, p::stereoAngle, 120.0f);
    EXPECT_TRUE (proc->presets.isModified());
}

TEST (Presets, SaveAndLoadRoundTrip)
{
    TempPreset temp ("SF2 test preset " + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));
    auto proc = makeProcessor();
    set (*proc, p::yaw, 42.0f);
    set (*proc, p::pattern, 0.75f);
    set (*proc, p::limiterOn, 1.0f);
    set (*proc, p::orientation, 1.0f);
    set (*proc, p::capsuleTrim (3), 1.5f);

    juce::String error;
    ASSERT_TRUE (proc->presets.saveAs (temp.name, error)) << error;
    ASSERT_TRUE (temp.file().existsAsFile());
    EXPECT_TRUE (proc->presets.isCurrentUserPreset());

    // Elsewhere, with different settings: sound loads, setup only when asked.
    auto other = makeProcessor();
    set (*other, p::yaw, -10.0f);
    ASSERT_TRUE (other->presets.loadFile (temp.file(), error)) << error;
    EXPECT_NEAR (get (*other, p::yaw), 42.0f, 0.05f);
    EXPECT_NEAR (get (*other, p::pattern), 0.75f, 1.0e-4f);
    EXPECT_GT (get (*other, p::limiterOn), 0.5f);
    EXPECT_EQ (juce::roundToInt (get (*other, p::orientation)), 0);
    EXPECT_NEAR (get (*other, p::capsuleTrim (3)), 0.0f, 1.0e-4f);
    EXPECT_EQ (other->presets.getCurrentName(), temp.name);
    EXPECT_FALSE (other->presets.isModified());

    other->presets.setLoadsSetup (true);
    ASSERT_TRUE (other->presets.loadFile (temp.file(), error)) << error;
    EXPECT_EQ (juce::roundToInt (get (*other, p::orientation)), 1);
    EXPECT_NEAR (get (*other, p::capsuleTrim (3)), 1.5f, 0.01f);
}

TEST (Presets, LoadsStateFilesFromVersion14)
{
    // v1.4's File > Save Preset As... wrote the whole plug-in state with the same suffix.
    TempPreset temp ("SF2 legacy " + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));
    auto proc = makeProcessor();
    set (*proc, p::stereoAngle, 133.0f);
    stateOf (*proc);
    juce::MemoryBlock block;
    proc->getStateInformation (block);
    ASSERT_TRUE (temp.file().replaceWithData (block.getData(), block.getSize()));

    auto other = makeProcessor();
    juce::String error;
    ASSERT_TRUE (other->presets.loadFile (temp.file(), error)) << error;
    EXPECT_NEAR (get (*other, p::stereoAngle), 133.0f, 0.05f);
}

TEST (Presets, RejectsOtherFiles)
{
    auto file = juce::File::createTempFile (".sf2preset");
    file.replaceWithText ("not a preset");
    auto proc = makeProcessor();
    juce::String error;
    EXPECT_FALSE (proc->presets.loadFile (file, error));
    EXPECT_TRUE (error.isNotEmpty());
    file.deleteFile();
}

TEST (Presets, StepWrapsThroughTheList)
{
    auto proc = makeProcessor();
    const auto& entries = proc->presets.refresh();
    ASSERT_GT (entries.size(), 2u);
    proc->presets.step (-1);   // from Default (first) back to the last entry
    EXPECT_EQ (proc->presets.getCurrentName(), entries.back().name);
    proc->presets.step (1);
    EXPECT_EQ (proc->presets.getCurrentName(), entries.front().name);
    proc->presets.step (1);
    EXPECT_EQ (proc->presets.getCurrentName(), entries[1].name);
}

//==============================================================================
TEST (ABCompare, SlotsHoldTheirOwnSettings)
{
    auto proc = makeProcessor();
    auto& ab = proc->presets;
    set (*proc, p::yaw, 30.0f);
    set (*proc, p::micModel, 3.0f);

    ab.selectSlot (1);
    // B started as the defaults; mic setup is shared, not part of a slot.
    EXPECT_NEAR (get (*proc, p::yaw), 0.0f, 0.05f);
    EXPECT_EQ (juce::roundToInt (get (*proc, p::micModel)), 3);
    set (*proc, p::yaw, -45.0f);
    set (*proc, p::stereoType, 2.0f);

    ab.toggleSlot();
    EXPECT_EQ (ab.getActiveSlot(), 0);
    EXPECT_NEAR (get (*proc, p::yaw), 30.0f, 0.05f);
    EXPECT_EQ (juce::roundToInt (get (*proc, p::stereoType)), 0);

    ab.toggleSlot();
    EXPECT_NEAR (get (*proc, p::yaw), -45.0f, 0.05f);
    EXPECT_EQ (juce::roundToInt (get (*proc, p::stereoType)), 2);

    ab.copyActiveToOther();
    ab.selectSlot (0);
    EXPECT_NEAR (get (*proc, p::yaw), -45.0f, 0.05f);
}

TEST (ABCompare, SessionsKeepBothSlots)
{
    auto proc = makeProcessor();
    set (*proc, p::gain, -3.0f);
    proc->presets.selectSlot (1);
    set (*proc, p::gain, 4.5f);

    const auto state = stateOf (*proc);
    auto restored = makeProcessor();
    restored->setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    EXPECT_EQ (restored->presets.getActiveSlot(), 1);
    EXPECT_NEAR (get (*restored, p::gain), 4.5f, 0.05f);
    restored->presets.selectSlot (0);
    EXPECT_NEAR (get (*restored, p::gain), -3.0f, 0.05f);

    // Saving again does not pile up copies of the A/B data.
    const auto again = stateOf (*restored);
    auto xml = juce::AudioProcessor::getXmlFromBinary (again.getData(), static_cast<int> (again.getSize()));
    ASSERT_NE (xml, nullptr);
    int abCount = 0;
    for (auto* e : xml->getChildWithTagNameIterator ("AB"))
        abCount += e != nullptr ? 1 : 0;
    EXPECT_EQ (abCount, 1);
}

TEST (ABCompare, OldSessionsStartWithBAsACopyOfA)
{
    auto proc = makeProcessor();
    set (*proc, p::stereoAngle, 110.0f);
    auto state = stateOf (*proc);
    auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), static_cast<int> (state.getSize()));
    ASSERT_NE (xml, nullptr);
    xml->deleteAllChildElementsWithTagName ("AB");   // as saved by v1.4
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary (*xml, old);

    auto restored = makeProcessor();
    restored->setStateInformation (old.getData(), static_cast<int> (old.getSize()));
    EXPECT_NEAR (get (*restored, p::stereoAngle), 110.0f, 0.05f);
    restored->presets.selectSlot (1);
    EXPECT_NEAR (get (*restored, p::stereoAngle), 110.0f, 0.05f);
}

//==============================================================================
namespace
{
/** Runs a 100 Hz tone into an omni A-format mic and records the left output. */
struct ToneRig
{
    static constexpr double rate = 48000.0;
    static constexpr int block = 256;

    explicit ToneRig (SF2AudioProcessor& p) : proc (p)
    {
        proc.setRateAndBufferSizeDetails (rate, block);
        proc.prepareToPlay (rate, block);
    }

    /** Renders seconds of audio; afterBlock (block index) can change settings between blocks. */
    std::vector<float> run (double seconds, const std::function<void (int)>& afterBlock = {})
    {
        std::vector<float> out;
        juce::AudioBuffer<float> buffer (4, block);
        juce::MidiBuffer midi;
        const int blocks = static_cast<int> (seconds * rate / block);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < block; ++i)
            {
                const auto x = static_cast<float> (0.25 * std::sin (2.0 * juce::MathConstants<double>::pi * 100.0 * (phase++) / rate));
                for (int c = 0; c < 4; ++c)
                    buffer.setSample (c, i, x);
            }
            proc.processBlock (buffer, midi);
            out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + block);
            if (afterBlock)
                afterBlock (b);
        }
        return out;
    }

    SF2AudioProcessor& proc;
    long long phase = 0;
};

float maxStep (const std::vector<float>& x, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = juce::jmax<std::size_t> (from, 1); i < to && i < x.size(); ++i)
        m = juce::jmax (m, std::abs (x[i] - x[i - 1]));
    return m;
}

float peak (const std::vector<float>& x, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = from; i < to && i < x.size(); ++i)
        m = juce::jmax (m, std::abs (x[i]));
    return m;
}
} // namespace

TEST (ABCompare, SwitchingIsClickFree)
{
    // A: coincident pair. B: ORTF, which changes the processing path and adds 21 ms of latency;
    // changing straight over jumps the waveform. Through A/B it must stay smooth.
    auto run = [] (bool throughAB, float& steady, float& atSwitch, float& levelAfter)
    {
        auto proc = makeProcessor();
        if (throughAB)
        {
            proc->presets.selectSlot (1);
            set (*proc, p::stereoType, 2.0f);
            proc->presets.selectSlot (0);
        }
        ToneRig rig (*proc);
        constexpr int switchBlock = 100;
        const auto out = rig.run (1.0, [&] (int b)
        {
            if (b != switchBlock)
                return;
            if (throughAB)
                proc->presets.selectSlot (1);
            else
                set (*proc, p::stereoType, 2.0f);
        });

        const auto at = static_cast<std::size_t> ((switchBlock + 1) * ToneRig::block);
        steady = juce::jmax (maxStep (out, at - 9600, at), maxStep (out, out.size() - 9600, out.size()));
        atSwitch = maxStep (out, at, at + 4800);
        levelAfter = peak (out, at + 4800, out.size()) / peak (out, at - 9600, at);
    };

    float steady = 0, atSwitch = 0, level = 0;
    run (false, steady, atSwitch, level);
    EXPECT_GT (atSwitch, 5.0f * steady) << "the plain switch should click, or this test proves nothing";

    run (true, steady, atSwitch, level);
    EXPECT_LT (atSwitch, 2.5f * steady);
    EXPECT_GT (level, 0.5f);   // back to full level within 100 ms
}

TEST (ABCompare, GapIsShort)
{
    auto proc = makeProcessor();
    ToneRig rig (*proc);
    set (*proc, p::gain, 0.0f);
    proc->presets.selectSlot (1);
    set (*proc, p::gain, -6.0f);
    proc->presets.selectSlot (0);
    rig.run (0.5);

    proc->presets.selectSlot (1);
    const auto out = rig.run (0.1);
    // Coincident output has no latency: 6 ms out, 6 ms in. By 15 ms the B level is there.
    const auto from = static_cast<std::size_t> (0.015 * ToneRig::rate);
    const float expected = peak (out, from, out.size());
    EXPECT_GT (expected, 0.0f);
    float firstHalf = peak (out, 0, static_cast<std::size_t> (0.012 * ToneRig::rate));
    EXPECT_LE (firstHalf, expected * 2.1f);   // no burst while switching
}

//==============================================================================
// Mic Direct Outs: standalone only. The plug-in keeps its v1.4 bus layout.

TEST (MicDirectOuts, PluginHasOnlyTheMainOutputBus)
{
    auto proc = makeProcessor();
    EXPECT_EQ (proc->getBusCount (false), 1);
    EXPECT_EQ (proc->getBusCount (true), 1);
}

namespace
{
std::unique_ptr<SF2AudioProcessor> makeStandalone (int outputs)
{
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    auto proc = makeProcessor();
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
    auto layout = proc->getBusesLayout();
    layout.outputBuses.getReference (0) = juce::AudioChannelSet::discreteChannels (outputs);
    EXPECT_TRUE (proc->setBusesLayout (layout));
    return proc;
}

/** Runs a few blocks of DC (0.01 * channel number on each input) and returns the last one. */
juce::AudioBuffer<float> runDc (SF2AudioProcessor& proc, int outputs)
{
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> buf (juce::jmax (4, outputs), 256);
    for (int block = 0; block < 8; ++block)
    {
        buf.clear();
        for (int c = 0; c < 4; ++c)
            for (int i = 0; i < 256; ++i)
                buf.setSample (c, i, 0.01f * static_cast<float> (c + 1));
        proc.processBlock (buf, midi);
    }
    return buf;
}

std::vector<int> outputsFrom (int first, int count)
{
    std::vector<int> v;
    for (int i = 0; i < count; ++i)
        v.push_back (first + i);
    return v;
}
} // namespace

TEST (MicDirectOuts, StandaloneRoutesRawInputsToPinnedDeviceOutputs)
{
    auto proc = makeStandalone (8);
    ASSERT_TRUE (proc->isStandalone());

    set (*proc, p::limiterOn, 1.0f);                         // latency to line up with
    proc->prepareToPlay (48000.0, 256);
    proc->setStandaloneActiveOutputs (outputsFrom (0, 8));
    proc->setStandaloneMainFirst (0);
    proc->setStandaloneDirectOuts (true, 2);                 // stereo on 1-2, directs on 3-6

    const auto buf = runDc (*proc, 8);
    for (int c = 0; c < 4; ++c)
        EXPECT_NEAR (buf.getSample (2 + c, 200), 0.01f * static_cast<float> (c + 1), 1.0e-7f) << "direct " << c;
    EXPECT_EQ (buf.getMagnitude (6, 0, 256), 0.0f);
    EXPECT_EQ (buf.getMagnitude (7, 0, 256), 0.0f);
    EXPECT_GT (buf.getMagnitude (0, 0, 256), 0.0f);
    for (int c = 0; c < 4; ++c)
        EXPECT_GT (proc->takeDirectOutPeak (c), 0.0f);

    // Saved with the app state and restored.
    proc->setStandaloneDirectOuts (true, 4);
    proc->setStandaloneDirectSignal (sf2::DirectSignal::FuMa);
    const auto saved = stateOf (*proc);
    proc->setStandaloneDirectOuts (false, 0);
    proc->setStandaloneDirectSignal (sf2::DirectSignal::Raw);
    proc->setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    EXPECT_TRUE (proc->getStandaloneRouting().directOn);
    EXPECT_EQ (proc->getStandaloneRouting().directFirst, 4);
    EXPECT_EQ (proc->getStandaloneDirectSignal(), sf2::DirectSignal::FuMa);
    EXPECT_FALSE (proc->standaloneRoutingNeedsDevice());
}

TEST (MicDirectOuts, DeviceOutputsMapThroughTheOpenOnes)
{
    // Directs on device Out 1-4, main on Out 9-10; the device has opened just those six, so the
    // buffer is [Out 1, 2, 3, 4, 9, 10].
    auto proc = makeStandalone (6);
    proc->prepareToPlay (48000.0, 256);
    std::vector<int> open { 0, 1, 2, 3, 8, 9 };
    proc->setStandaloneActiveOutputs (open);
    proc->setStandaloneMainFirst (8);
    proc->setStandaloneDirectOuts (true, 0);

    const auto buf = runDc (*proc, 6);
    for (int c = 0; c < 4; ++c)
        EXPECT_NEAR (buf.getSample (c, 200), 0.01f * static_cast<float> (c + 1), 1.0e-7f) << "direct " << c;
    EXPECT_GT (buf.getMagnitude (4, 0, 256), 0.0f);
    EXPECT_GT (buf.getMagnitude (5, 0, 256), 0.0f);
    EXPECT_EQ (proc->getDeviceOutputs(), 2);   // only Out 9-10 are open from the main output's first
}

TEST (MicDirectOuts, OnAClashTheDirectOutsWin)
{
    auto proc = makeStandalone (4);
    proc->prepareToPlay (48000.0, 256);
    proc->setStandaloneActiveOutputs (outputsFrom (0, 4));
    proc->setStandaloneMainFirst (0);
    proc->setStandaloneDirectOuts (true, 1);                 // Out 2-5: R is held, Out 5 isn't open

    const auto map = proc->getStandaloneRoutingMap();
    EXPECT_TRUE (map.anyClash);
    EXPECT_TRUE (map.directMissing);

    const auto buf = runDc (*proc, 4);
    EXPECT_GT (buf.getMagnitude (0, 0, 256), 0.0f);          // L still plays
    for (int c = 0; c < 3; ++c)
        EXPECT_NEAR (buf.getSample (1 + c, 200), 0.01f * static_cast<float> (c + 1), 1.0e-7f) << "direct " << c;
}

TEST (MicDirectOuts, BFormatSignalIsTheMicFrameConversion)
{
    auto proc = makeStandalone (6);
    proc->prepareToPlay (48000.0, 256);
    proc->setStandaloneActiveOutputs (outputsFrom (0, 6));
    proc->setStandaloneMainFirst (0);
    proc->setStandaloneDirectOuts (true, 2);
    proc->setStandaloneDirectSignal (sf2::DirectSignal::AmbiX);

    const auto buf = runDc (*proc, 6);
    sf2::EngineParams params;   // defaults: A-format, NT-SF1, no trims
    const auto m = sf2::Engine::inputToMicAmbiX (params);
    for (std::size_t o = 0; o < 4; ++o)
    {
        double want = 0.0;
        for (std::size_t c = 0; c < 4; ++c)
            want += m[o][c] * 0.01 * static_cast<double> (c + 1);
        EXPECT_NEAR (buf.getSample (2 + static_cast<int> (o), 200), want, 1.0e-6) << "ambix " << o;
    }
}

TEST (MicDirectOuts, BeforeTheAppPassesInTheOutputsTheDirectsWait)
{
    auto proc = makeStandalone (6);
    proc->prepareToPlay (48000.0, 256);
    proc->setStandaloneMainFirst (0);
    proc->setStandaloneDirectOuts (true, 2);                 // no active outputs passed in

    const auto buf = runDc (*proc, 6);
    EXPECT_GT (buf.getMagnitude (0, 0, 256), 0.0f);
    for (int ch = 2; ch < 6; ++ch)
        EXPECT_EQ (buf.getMagnitude (ch, 0, 256), 0.0f) << ch;
}

TEST (MicDirectOuts, Version15SettingsArePinnedWhereTheyWere)
{
    auto proc = makeStandalone (8);
    proc->prepareToPlay (48000.0, 256);

    // A v1.5 app state: direct outs "after the main output" (stereo), no main-output position.
    auto state = proc->apvts.copyState();
    state.setProperty ("standaloneDirectOuts", 0, nullptr);
    juce::MemoryBlock block;
    if (auto xml = state.createXml())
        juce::AudioProcessor::copyXmlToBinary (*xml, block);
    proc->setStateInformation (block.getData(), static_cast<int> (block.getSize()));

    EXPECT_TRUE (proc->standaloneRoutingNeedsDevice());
    proc->resolveStandaloneRouting (2);                      // the device had Out 3 up open
    EXPECT_FALSE (proc->standaloneRoutingNeedsDevice());
    const auto s = proc->getStandaloneRouting();
    EXPECT_EQ (s.mainFirst, 2);
    EXPECT_TRUE (s.directOn);
    EXPECT_EQ (s.directFirst, 4);                            // Out 5-8, straight after Out 3-4
}

TEST (MicDirectOuts, DirectOutsOnTheirOwnDeviceUseItsOutputNumbers)
{
    // A combined device: Dante (64 outputs) first, then SoundWire (2). Direct outs on Dante Out 1-4,
    // main output on SoundWire Out 1-2, which is combined output 65-66.
    auto proc = makeStandalone (6);
    proc->prepareToPlay (48000.0, 256);
    proc->setStandaloneMainFirst (0);
    proc->setStandaloneDirectOuts (true, 0);
    proc->setStandaloneDeviceOffsets (64, 0);
    proc->setStandaloneActiveOutputs (sf2::wantedOutputs (proc->getStandaloneDeviceRouting(), 66));
    EXPECT_EQ (proc->getStandaloneActiveOutputs(), (std::vector<int> { 0, 1, 2, 3, 64, 65 }));

    const auto map = proc->getStandaloneRoutingMap();
    EXPECT_FALSE (map.anyClash);       // Out 1 on each device is a different output
    EXPECT_EQ (proc->getStandaloneRouting().mainFirst, 0);   // shown on the device's own numbers

    const auto buf = runDc (*proc, 6);
    for (int c = 0; c < 4; ++c)
        EXPECT_NEAR (buf.getSample (c, 200), 0.01f * static_cast<float> (c + 1), 1.0e-7f) << "direct " << c;
    EXPECT_GT (buf.getMagnitude (4, 0, 256), 0.0f);
    EXPECT_GT (buf.getMagnitude (5, 0, 256), 0.0f);

    // The chosen devices are saved with the app state.
    proc->setStandaloneDirectDevice ("Dante Virtual Soundcard");
    proc->setStandaloneDevices ("Dante Virtual Soundcard", "SoundWire", false);
    const auto saved = stateOf (*proc);
    proc->setStandaloneDirectDevice ({});
    proc->setStandaloneDevices ({}, {}, false);
    proc->setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    EXPECT_EQ (proc->getStandaloneDirectDevice(), "Dante Virtual Soundcard");
    EXPECT_EQ (proc->getStandaloneMainDevice(), "SoundWire");
    EXPECT_EQ (proc->getStandaloneInputDevice(), "Dante Virtual Soundcard");
}

//==============================================================================
// Standalone recorder: the mic file and the output file line up sample for sample, and the output
// file holds exactly what was heard.

namespace
{
std::unique_ptr<juce::AudioFormatReader> openWav (const juce::File& f)
{
    juce::WavAudioFormat wav;
    return std::unique_ptr<juce::AudioFormatReader> (wav.createReaderFor (f.createInputStream().release(), true));
}

int peakIndex (const juce::AudioBuffer<float>& b, int channel)
{
    int best = 0;
    for (int i = 1; i < b.getNumSamples(); ++i)
        if (std::abs (b.getSample (channel, i)) > std::abs (b.getSample (channel, best)))
            best = i;
    return best;
}
} // namespace

TEST (Recorder, MicAndOutputFilesAreSampleAlignedAndMatchWhatIsHeard)
{
    juce::TemporaryFile tempDir;
    const auto folder = tempDir.getFile();
    ASSERT_TRUE (folder.createDirectory().wasOk());

    auto proc = makeStandalone (2);
    set (*proc, p::limiterOn, 1.0f);                         // a latency for the mic file to match
    proc->prepareToPlay (48000.0, 256);
    proc->setStandaloneActiveOutputs (outputsFrom (0, 2));
    proc->setStandaloneMainFirst (0);

    sf2::Recorder::Options o;
    o.folder = folder;
    o.takeName = "Test";
    o.micLabel = "Aformat";
    o.outputLabel = "Stereo";
    auto& rec = proc->getRecorder();
    ASSERT_EQ (rec.start (o, 48000.0, proc->getOutputLayout()), juce::String());
    ASSERT_TRUE (rec.isRecording());

    constexpr int blocks = 12, block = 256, clickAt = 3 * block + 17;
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> heard (2, blocks * block);
    juce::Random random (7);
    for (int b = 0; b < blocks; ++b)
    {
        juce::AudioBuffer<float> buf (4, block);
        for (int c = 0; c < 4; ++c)
            for (int i = 0; i < block; ++i)
                buf.setSample (c, i, 0.001f * (random.nextFloat() - 0.5f));
        if (clickAt / block == b)
            for (int c = 0; c < 4; ++c)
                buf.setSample (c, clickAt % block, 0.8f);
        if (b == 7)
            proc->beginParameterJump();                  // an A/B switch: its fades are recorded too
        proc->processBlock (buf, midi);
        for (int c = 0; c < 2; ++c)
            heard.copyFrom (c, b * block, buf, c, 0, block);
    }
    const int latency = proc->getLatencySamples();
    rec.stop();
    EXPECT_FALSE (rec.isRecording());
    EXPECT_FALSE (rec.hasDropped());

    ASSERT_EQ (rec.getTakes().size(), 1u);
    const auto& take = rec.getTakes().front();
    EXPECT_EQ (take.name, "Test_T01");
    ASSERT_EQ (take.files.size(), 2);
    EXPECT_EQ (take.files[0].getFileName(), "Test_T01_Mic-Aformat.wav");
    EXPECT_EQ (take.files[1].getFileName(), "Test_T01_Out-Stereo.wav");

    auto mic = openWav (take.files[0]);
    auto out = openWav (take.files[1]);
    ASSERT_NE (mic, nullptr);
    ASSERT_NE (out, nullptr);
    EXPECT_EQ (mic->numChannels, 4u);
    EXPECT_EQ (out->numChannels, 2u);
    EXPECT_EQ (mic->bitsPerSample, 32u);
    EXPECT_TRUE (mic->usesFloatingPointData);
    EXPECT_EQ (mic->lengthInSamples, blocks * block);
    EXPECT_EQ (out->lengthInSamples, blocks * block);
    EXPECT_EQ (mic->metadataValues[juce::WavAudioFormat::bwavTimeReference],
               out->metadataValues[juce::WavAudioFormat::bwavTimeReference]);

    juce::AudioBuffer<float> micData (4, blocks * block), outData (2, blocks * block);
    mic->read (&micData, 0, blocks * block, 0, true, true);
    out->read (&outData, 0, blocks * block, 0, true, true);

    // The mic file is the raw input, delayed by the engine's latency.
    ASSERT_GT (latency, 0);
    for (int c = 0; c < 4; ++c)
        EXPECT_EQ (peakIndex (micData, c), clickAt + latency) << "mic " << c;

    // The output file is exactly what played.
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < blocks * block; ++i)
            ASSERT_EQ (outData.getSample (c, i), heard.getSample (c, i)) << "out " << c << " at " << i;

    // The next take numbers itself on.
    EXPECT_EQ (sf2::Recorder::nextTakeNumber (folder, "Test"), 2);
    folder.deleteRecursively();
}

TEST (Recorder, TwentyFourBitAndOutputOnly)
{
    juce::TemporaryFile tempDir;
    const auto folder = tempDir.getFile().getChildFile ("new folder");   // created on start

    auto proc = makeStandalone (2);
    proc->prepareToPlay (48000.0, 256);
    proc->setStandaloneActiveOutputs (outputsFrom (0, 2));

    sf2::Recorder::Options o;
    o.folder = folder;
    o.takeName = "a/b: c";
    o.recordMic = false;
    o.floatSamples = false;
    auto& rec = proc->getRecorder();
    ASSERT_EQ (rec.start (o, 48000.0, proc->getOutputLayout()), juce::String());
    runDc (*proc, 2);
    rec.stop();

    ASSERT_EQ (rec.getTakes().front().files.size(), 1);
    const auto file = rec.getTakes().front().files[0];
    EXPECT_EQ (file.getParentDirectory(), folder);
    EXPECT_FALSE (file.getFileName().containsAnyOf ("/:"));
    auto reader = openWav (file);
    ASSERT_NE (reader, nullptr);
    EXPECT_EQ (reader->bitsPerSample, 24u);
    EXPECT_EQ (reader->lengthInSamples, 8 * 256);

    // Nothing to record is an error, not an empty take.
    o.recordOutput = false;
    EXPECT_NE (rec.start (o, 48000.0, proc->getOutputLayout()), juce::String());
    EXPECT_FALSE (rec.isRecording());
    tempDir.getFile().deleteRecursively();
}

TEST (Recorder, PluginNeverFeedsTheRecorder)
{
    auto proc = makeProcessor();
    ASSERT_FALSE (proc->isStandalone());
    proc->prepareToPlay (48000.0, 256);
    proc->getRecorder().setMetering (true);
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> buf (4, 256);
    for (int c = 0; c < 4; ++c)
        juce::FloatVectorOperations::fill (buf.getWritePointer (c), 0.5f, 256);
    proc->processBlock (buf, midi);
    EXPECT_EQ (proc->getRecorder().takeMicPeak (0), 0.0f);
}

//==============================================================================
// Standalone player: a take plays back through the engine in place of the live input, lines up
// with what was recorded, and exports.

namespace
{
constexpr int takeBlocks = 40, takeBlock = 256, takeClick = 5 * takeBlock + 17;

/** Records a take of quiet noise with a click on every capsule; returns the take's two files. */
juce::Array<juce::File> recordTake (SF2AudioProcessor& proc, const juce::File& folder, const juce::String& name)
{
    sf2::Recorder::Options o;
    o.folder = folder;
    o.takeName = name;
    o.micLabel = "Aformat";
    o.outputLabel = "Stereo";
    o.micSetup = proc.getTakeSetup (sf2::DirectSignal::Raw).toString();
    auto& rec = proc.getRecorder();
    EXPECT_EQ (rec.start (o, proc.getCurrentSampleRate(), proc.getOutputLayout()), juce::String());

    juce::MidiBuffer midi;
    juce::Random random (3);
    for (int b = 0; b < takeBlocks; ++b)
    {
        juce::AudioBuffer<float> buf (4, takeBlock);
        for (int c = 0; c < 4; ++c)
            for (int i = 0; i < takeBlock; ++i)
                buf.setSample (c, i, 0.001f * (random.nextFloat() - 0.5f));
        if (takeClick / takeBlock == b)
            for (int c = 0; c < 4; ++c)
                buf.setSample (c, takeClick % takeBlock, 0.8f * static_cast<float> (c + 1) / 4.0f);
        proc.processBlock (buf, midi);
    }
    rec.stop();
    return rec.getTakes().front().files;
}

void waitForBuffer (sf2::Player& player, int samples)
{
    for (int i = 0; i < 400 && player.getBufferedSamples() < samples && ! player.hasReadToEnd(); ++i)
        juce::Thread::sleep (5);
}

/** Plays blocks of silence on the device input and collects the output. */
juce::AudioBuffer<float> playBlocks (SF2AudioProcessor& proc, int blocks, int outputs = 2)
{
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> heard (outputs, blocks * takeBlock);
    for (int b = 0; b < blocks; ++b)
    {
        juce::AudioBuffer<float> buf (juce::jmax (4, outputs), takeBlock);
        buf.clear();
        for (int c = 0; c < 4; ++c)   // the live input, which playback must replace
            juce::FloatVectorOperations::fill (buf.getWritePointer (c), 0.3f, takeBlock);
        waitForBuffer (proc.getPlayer(), takeBlock * 2);
        proc.processBlock (buf, midi);
        for (int c = 0; c < outputs; ++c)
            heard.copyFrom (c, b * takeBlock, buf, c, 0, takeBlock);
    }
    return heard;
}

std::unique_ptr<SF2AudioProcessor> makePlayerProcessor (double rate = 48000.0)
{
    auto proc = makeStandalone (2);
    set (*proc, p::limiterOn, 1.0f);   // a latency to line things up across
    proc->prepareToPlay (rate, takeBlock);
    proc->setStandaloneActiveOutputs (outputsFrom (0, 2));
    proc->setStandaloneMainFirst (0);
    return proc;
}

juce::AudioBuffer<float> readAll (const juce::File& f)
{
    auto r = openWav (f);
    juce::AudioBuffer<float> b (static_cast<int> (r->numChannels), static_cast<int> (r->lengthInSamples));
    r->read (&b, 0, b.getNumSamples(), 0, true, true);
    return b;
}
} // namespace

TEST (Player, TakeSetupRoundTripsThroughTheMicFile)
{
    juce::TemporaryFile tempDir;
    const auto folder = tempDir.getFile();
    ASSERT_TRUE (folder.createDirectory().wasOk());

    auto proc = makePlayerProcessor();
    set (*proc, p::micModel, 2.0f);
    set (*proc, p::orientation, 1.0f);
    set (*proc, p::capsuleTrim (3), -1.5f);
    const auto files = recordTake (*proc, folder, "Room");
    ASSERT_EQ (files.size(), 2);

    const auto info = sf2::TakeInfo::probe (files[0]);
    EXPECT_TRUE (info.playable());
    EXPECT_EQ (info.name, "Room_T01");
    EXPECT_EQ (info.channels, 4);
    EXPECT_EQ (info.length, takeBlocks * takeBlock);
    EXPECT_EQ (info.format, sf2::TakeFormat::aFormat);
    EXPECT_EQ (info.reference, files[1]);
    EXPECT_EQ (info.referenceChannels, 2);
    EXPECT_EQ (info.referenceLabel, "Stereo");
    ASSERT_TRUE (info.setup.has_value());
    EXPECT_EQ (info.setup->signal, 0);
    EXPECT_FLOAT_EQ (*info.setup->get (p::micModel), 2.0f);
    EXPECT_FLOAT_EQ (*info.setup->get (p::orientation), 1.0f);
    EXPECT_FLOAT_EQ (*info.setup->get (p::capsuleTrim (3)), -1.5f);

    const auto found = sf2::TakeInfo::findTakes (folder);
    ASSERT_EQ (found.size(), 1);
    EXPECT_EQ (found[0], files[0]);

    // Applying it puts the take's mic setup on the controls; ending playback puts the live one back,
    // and saved state never holds the take's.
    set (*proc, p::micModel, 0.0f);
    set (*proc, p::orientation, 0.0f);
    set (*proc, p::capsuleTrim (3), 0.0f);
    proc->applyTakeSetup (info);
    EXPECT_FLOAT_EQ (get (*proc, p::micModel), 2.0f);
    EXPECT_FLOAT_EQ (get (*proc, p::orientation), 1.0f);
    EXPECT_NEAR (get (*proc, p::capsuleTrim (3)), -1.5f, 1.0e-5f);
    const auto saved = stateOf (*proc);
    proc->restoreLiveMicSetup();
    EXPECT_FLOAT_EQ (get (*proc, p::micModel), 0.0f);
    EXPECT_FLOAT_EQ (get (*proc, p::orientation), 0.0f);
    EXPECT_NEAR (get (*proc, p::capsuleTrim (3)), 0.0f, 1.0e-5f);   // through the normalised range: not exactly 0
    set (*proc, p::micModel, 3.0f);
    proc->setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    EXPECT_FLOAT_EQ (get (*proc, p::micModel), 0.0f);

    // Names alone still say the format.
    EXPECT_EQ (sf2::TakeInfo::splitTakeName ("A_b_T03_Mic-AmbiX", "Mic").first, "A_b_T03");
    EXPECT_EQ (sf2::TakeInfo::splitTakeName ("A_b_T03_Mic-AmbiX", "Mic").second, "AmbiX");
    EXPECT_EQ (sf2::TakeSetup::fromString ("no setup here"), std::nullopt);
    folder.deleteRecursively();
}

TEST (Player, PlaybackReplacesTheInputAndMatchesTheRecording)
{
    juce::TemporaryFile tempDir;
    const auto folder = tempDir.getFile();
    ASSERT_TRUE (folder.createDirectory().wasOk());

    auto proc = makePlayerProcessor();
    const auto files = recordTake (*proc, folder, "Take");
    const int latency = proc->getLatencySamples();
    ASSERT_GT (latency, 0);
    proc->reset();

    auto& player = proc->getPlayer();
    ASSERT_EQ (player.open (files[0], files[1]), juce::String());
    EXPECT_TRUE (player.isOpen());
    EXPECT_EQ (player.getReferenceChannels(), 2);
    EXPECT_NEAR (player.getLength(), takeBlocks * takeBlock / 48000.0, 1.0e-9);

    // Open but paused: the input is silent, not the live mic.
    const auto paused = playBlocks (*proc, 4);
    EXPECT_EQ (paused.getMagnitude (0, 0, paused.getNumSamples()), 0.0f);

    proc->reset();
    player.play();
    const auto heard = playBlocks (*proc, takeBlocks + 4);

    // The recorded output has the click at click + latency (the mic file is delayed by it); the
    // replay adds the latency again. Apart from the fade-in, it's the same audio.
    const auto recorded = readAll (files[1]);
    for (int c = 0; c < 2; ++c)
        EXPECT_EQ (peakIndex (heard, c), peakIndex (recorded, c) + latency) << c;
    for (int i = 1024; i < takeBlocks * takeBlock - latency; ++i)
        ASSERT_NEAR (heard.getSample (0, i + latency), recorded.getSample (0, i), 1.0e-5f) << i;

    // It stops at the end and says so.
    EXPECT_FALSE (player.isPlaying());
    EXPECT_TRUE (player.takeFinished());

    // "As recorded" plays the output file, in line with the decode.
    proc->reset();
    proc->setListenAsRecorded (true);
    player.seek (0.0);
    player.play();
    const auto asRecorded = playBlocks (*proc, takeBlocks + 4);
    for (int c = 0; c < 2; ++c)
        EXPECT_EQ (peakIndex (asRecorded, c), peakIndex (recorded, c) + latency) << c;
    for (int i = 2048; i < takeBlocks * takeBlock - latency; ++i)
        ASSERT_NEAR (asRecorded.getSample (1, i + latency), recorded.getSample (1, i), 1.0e-6f) << i;

    // Closing gives the live input back.
    proc->setListenAsRecorded (false);
    player.close();
    const auto live = playBlocks (*proc, 8);
    EXPECT_GT (live.getMagnitude (0, 1024, 1024), 0.0f);
    folder.deleteRecursively();
}

TEST (Player, SeekLoopAndResample)
{
    juce::TemporaryFile tempDir;
    const auto folder = tempDir.getFile();
    ASSERT_TRUE (folder.createDirectory().wasOk());

    juce::File mic;
    int recordLatency = 0;
    {
        auto proc = makePlayerProcessor();
        mic = recordTake (*proc, folder, "Rate")[0];
        recordLatency = proc->getLatencySamples();
    }

    // A 48 kHz take on a 96 kHz device takes twice as many device samples.
    auto proc = makePlayerProcessor (96000.0);
    auto& player = proc->getPlayer();
    ASSERT_EQ (player.open (mic, {}), juce::String());
    player.play();
    const auto heard = playBlocks (*proc, 2 * takeBlocks + 4);
    const int latency = proc->getLatencySamples();
    const int click = peakIndex (heard, 0) - latency;   // the mic file's click is delayed by the 48 kHz latency
    EXPECT_NEAR (click, 2 * (takeClick + recordLatency), 2);
    EXPECT_TRUE (player.takeFinished());

    // Seek, then loop a short stretch: the position stays inside it.
    player.setLoop (true, 0.05, 0.15);
    EXPECT_TRUE (player.isLooping());
    player.seek (0.1);
    EXPECT_NEAR (player.getPosition(), 0.1, 1.0e-3);
    player.play();
    for (int b = 0; b < 200; ++b)
    {
        playBlocks (*proc, 1);
        EXPECT_GE (player.getPosition(), 0.05 - 1.0e-3);
        EXPECT_LT (player.getPosition(), 0.15 + 1.0e-3);
    }
    EXPECT_TRUE (player.isPlaying());
    EXPECT_FALSE (player.takeFinished());

    // Pause fades out and holds the place.
    player.pause();
    playBlocks (*proc, 2);
    EXPECT_FALSE (player.isPlaying());
    player.close();
    folder.deleteRecursively();
}

TEST (Player, ExportDecodeMatchesTheRecordedOutput)
{
    juce::TemporaryFile tempDir;
    const auto folder = tempDir.getFile();
    ASSERT_TRUE (folder.createDirectory().wasOk());

    auto proc = makePlayerProcessor();
    const auto files = recordTake (*proc, folder, "Export");

    sf2::Exporter::Job job;
    job.mic = files[0];
    job.out = folder.getChildFile ("export.wav");
    job.layout = juce::AudioChannelSet::stereo();
    job.params = proc->getEngineParams();
    EXPECT_EQ (sf2::Exporter::render (job, [] (float) { return true; }), juce::String());

    // Latency trimmed: the export lines up with the mic file, and so with the recorded output.
    const auto recorded = readAll (files[1]);
    const auto exported = readAll (job.out);
    ASSERT_EQ (exported.getNumChannels(), 2);
    ASSERT_EQ (exported.getNumSamples(), recorded.getNumSamples());
    for (int c = 0; c < 2; ++c)
    {
        EXPECT_EQ (peakIndex (exported, c), peakIndex (recorded, c));
        // The recorded output's last `latency` samples came from input after the mic file's end.
        for (int i = 0; i < recorded.getNumSamples() - proc->getLatencySamples(); ++i)
            ASSERT_NEAR (exported.getSample (c, i), recorded.getSample (c, i), 2.0e-5f) << c << " at " << i;
    }

    // Any layout, and only a stretch of the take.
    job.out = folder.getChildFile ("export-714.wav");
    job.layout = juce::AudioChannelSet::create7point1point4();
    job.start = 1000;
    job.length = 2000;
    EXPECT_EQ (sf2::Exporter::render (job, [] (float) { return true; }), juce::String());
    const auto wide = readAll (job.out);
    EXPECT_EQ (wide.getNumChannels(), 12);
    EXPECT_EQ (wide.getNumSamples(), 2000);

    // Never over an existing file.
    EXPECT_NE (sf2::Exporter::render (job, [] (float) { return true; }), juce::String());
    folder.deleteRecursively();
}

//==============================================================================
// A double-click puts a control back exactly on its default, even if the hand moves a pixel
// during the second press (which used to carry on as a drag and land just off it).
TEST (Controls, DoubleClickResetIsExactEvenWithAWobble)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto proc = makeProcessor();

    struct Case { juce::String id; Knob::Kind kind; bool bipolar; };
    for (const auto& c : { Case { p::capsuleTrim (1), Knob::Kind::Linear, true },
                           Case { p::gain, Knob::Kind::Small, true },
                           Case { p::yaw, Knob::Kind::Small, true } })
    {
        SCOPED_TRACE (c.id.toStdString());
        Knob knob (proc->apvts, c.id, "Test", c.kind, c.bipolar);
        knob.setSize (260, 120);
        auto& dial = knob.dial;
        auto* param = proc->apvts.getParameter (c.id);
        const float start = param->convertFrom0to1 (0.8f);
        set (*proc, c.id, start);
        ASSERT_NEAR (dial.getValue(), start, 0.05);

        // Press near the thumb, where a double-click usually lands.
        const auto at = dial.getLocalBounds().getCentre().toFloat();
        auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        auto event = [&] (juce::Point<float> pos, int clicks, bool dragged)
        {
            return juce::MouseEvent (source, pos, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &dial, &dial, now, at, now, clicks, dragged);
        };

        dial.mouseDown (event (at, 1, false));
        dial.mouseUp (event (at, 1, false));
        dial.mouseDown (event (at, 2, false));
        dial.mouseDoubleClick (event (at, 2, false));
        dial.mouseDrag (event (at.translated (3.0f, -2.0f), 2, true));
        dial.mouseUp (event (at.translated (3.0f, -2.0f), 2, true));

        EXPECT_EQ (get (*proc, c.id), 0.0f);
        EXPECT_EQ (dial.getValue(), 0.0);

        // The next ordinary drag still works.
        dial.mouseDown (event (at, 1, false));
        dial.mouseDrag (event (at.translated (40.0f, -40.0f), 1, true));
        dial.mouseUp (event (at.translated (40.0f, -40.0f), 1, true));
        EXPECT_NE (get (*proc, c.id), 0.0f);
    }
}

// The same for the orientation control: in 2D a press on a dial jumps it to the pointer, so the
// second press of a double-click used to land the dial wherever the pointer was, just off zero.
TEST (Controls, OrientationDoubleClickZeroesExactly)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto proc = makeProcessor();

    for (const bool twoD : { true, false })
    {
        SCOPED_TRACE (twoD ? "2D" : "3D");
        proc->apvts.state.setProperty ("orientationLook", twoD ? "2D" : "3D", nullptr);
        OrientationView view (proc->apvts);
        view.setSize (420, 220);

        // A point on the Rotate dial's face (2D), or on the ball (3D), off the zero line.
        juce::Point<float> at;
        if (twoD)
        {
            auto col = view.columnFor (0).toFloat();
            col.removeFromTop (14.0f);
            const float size = juce::jmin (col.getWidth() - 4.0f, col.getHeight());
            const auto dial = col.withSizeKeepingCentre (size, size).withY (col.getY());
            at = dial.getCentre().translated (size * 0.25f, -size * 0.15f);
        }
        else
        {
            at = view.columnFor (1).toFloat().getCentre();
        }

        for (auto id : { p::yaw, p::pitch, p::roll })
            set (*proc, id, 40.0f);

        auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        auto event = [&] (juce::Point<float> pos, int clicks, bool dragged)
        {
            return juce::MouseEvent (source, pos, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &view, &view, now, at, now, clicks, dragged);
        };
        const auto wobble = at.translated (12.0f, 9.0f);   // past the drag threshold

        view.mouseDown (event (at, 1, false));
        view.mouseUp (event (at, 1, false));
        view.mouseDown (event (at, 2, false));
        view.mouseDoubleClick (event (at, 2, false));
        view.mouseDrag (event (wobble, 2, true));
        view.mouseUp (event (wobble, 2, true));

        EXPECT_EQ (get (*proc, p::yaw), 0.0f);
        if (! twoD)   // 3D zeroes all three; 2D only the dial clicked
        {
            EXPECT_EQ (get (*proc, p::pitch), 0.0f);
            EXPECT_EQ (get (*proc, p::roll), 0.0f);
        }
    }
}
