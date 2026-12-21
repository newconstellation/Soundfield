#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <sf2/DirectOuts.h>
#include <sf2/Engine.h>
#include <sf2/OutputRouting.h>

#include "Player.h"
#include "Presets.h"
#include "Recorder.h"

#include <array>
#include <atomic>
#include <functional>
#include <vector>

class SF2AudioProcessor final : public juce::AudioProcessor,
                                private juce::Timer
{
public:
    SF2AudioProcessor();
    ~SF2AudioProcessor() override { stopTimer(); }

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;

    /** Presets and A/B compare (Presets.h). Message thread. */
    sf2::presets::Manager presets;

    /** Asks the audio thread for a click-free jump: a short fade out on the old settings, a pause
        as long as the new settings' latency, then a fade back in. Call just before several
        parameters change at once (A/B, presets). Any thread. */
    void beginParameterJump() noexcept { jumpRequested.store (true, std::memory_order_release); }

    /** Length of each fade of a jump. */
    static constexpr double jumpFadeSeconds = 0.006;

    //==============================================================================
    // For the editor (message thread).

    sf2::Engine::Meters& getMeters() noexcept { return engine.getMeters(); }

    /** Loads a SOFA HRTF set for binaural output. On failure returns false and sets error. */
    bool loadSofa (const juce::File& file, juce::String& error);
    void useHeadModel();
    juce::String getHrtfName() const;
    juce::String getHrtfProblem() const { return hrtfProblem; }

    /** Where the virtual mics (or speakers, or ears) point, for drawing on the sound-field map. */
    struct Marker { double azimuthDeg, elevationDeg; juce::String label; };
    std::vector<Marker> getMarkers() const;

    /** Name of the current output layout, e.g. "Stereo" or "7.1.4". */
    juce::String getOutputDescription() const;

    /** The layout SF2 decodes to: the host's output bus, or in the standalone app the one picked
        in its Output menu (the app's own bus just follows the audio device's channel count). */
    juce::AudioChannelSet getOutputLayout() const;

    //==============================================================================
    // Standalone Output menu (message thread).

    bool isStandalone() const noexcept { return wrapperType == wrapperType_Standalone; }

    /** Menu entries, in order. Binaural is the stereo layout with the binaural stereo type. */
    static juce::StringArray getStandaloneOutputNames();
    /** Channels the menu entry needs. */
    static int getStandaloneOutputChannels (int index);
    /** Outputs open on the audio device in a row from the main output's first (standalone), so
        wider formats can be disabled. */
    int getDeviceOutputs() const;
    int getStandaloneOutput() const;
    void setStandaloneOutput (int index);

    double getCurrentSampleRate() const noexcept { return currentSampleRate; }

    //==============================================================================
    // Standalone output routing (sf2/OutputRouting.h), message thread. Outputs are the audio
    // device's own numbers, from 0. The main output plays from mainFirst; the mic direct outs (the
    // four inputs, delayed to line up with it) are pinned to four outputs of their own. Not in the
    // plug-in: a DAW already records the mic tracks feeding SF2.

    /** The current routing, with mainChannels taken from the output format. Output numbers are
        each part's own device's (main output on the main device, direct outs on theirs). */
    sf2::RoutingSettings getStandaloneRouting() const noexcept;

    /** The same on the opened device's numbers: differs only while the direct outs are on another
        device, when the app opens a combined device and sets where each part's outputs start. */
    sf2::RoutingSettings getStandaloneDeviceRouting() const noexcept;
    void setStandaloneDeviceOffsets (int mainOffset, int directOffset) noexcept;

    /** Devices, by name (message thread). The direct-out device is empty for "same as the main
        output". The input and main output names are what the user picked, kept so the app can
        rebuild its combined device; they are empty until known. */
    juce::String getStandaloneDirectDevice() const { return directDevice; }
    void setStandaloneDirectDevice (const juce::String& name);
    juce::String getStandaloneInputDevice() const { return inputDevice; }
    juce::String getStandaloneMainDevice() const { return mainDevice; }
    /** Remembers the devices the user picked; `notify` re-applies the routing. */
    void setStandaloneDevices (const juce::String& input, const juce::String& main, bool notify);
    void setStandaloneMainFirst (int deviceOutput);
    void setStandaloneDirectOuts (bool on, int firstDeviceOutput);
    sf2::DirectSignal getStandaloneDirectSignal() const noexcept;
    void setStandaloneDirectSignal (sf2::DirectSignal);

    /** The device's active outputs, ascending. The app passes them in whenever the device changes,
        so the audio thread knows which device output each buffer channel is. */
    void setStandaloneActiveOutputs (const std::vector<int>& deviceOutputs);
    std::vector<int> getStandaloneActiveOutputs() const;

    /** Where each main channel and direct out lands with the current settings and device. */
    sf2::RoutingMap getStandaloneRoutingMap() const;

    /** Called (message thread) after any routing setting changes, so the app can open the outputs. */
    std::function<void()> onStandaloneRoutingChanged;

    /** True until the app has told SF2 where the main output starts (a fresh install, or a state
        from before v1.6, when it was simply the device's first open output). The app then passes it
        to resolveStandaloneRouting(), which also moves a v1.5 direct-out setting to device outputs. */
    bool standaloneRoutingNeedsDevice() const noexcept { return ! mainFirstKnown; }
    void resolveStandaloneRouting (int firstOpenOutput);

    /** Peak level of each direct out since the last call (linear), for the Routing window's meters. */
    float takeDirectOutPeak (int index) noexcept;

    //==============================================================================
    // Standalone recorder (Recorder.h): the four mic channels, delayed to line up with the output
    // like the direct outs, and the decoded output after A/B fades and the limiter. Not in the
    // plug-in, where the DAW records.

    sf2::Recorder& getRecorder() noexcept { return recorder; }

    /** What the mic file carries: the raw inputs, or B-format (as the direct outs' Signal). */
    sf2::DirectSignal getRecordMicSignal() const noexcept { return static_cast<sf2::DirectSignal> (recordSignal.load (std::memory_order_relaxed)); }
    void setRecordMicSignal (sf2::DirectSignal s) noexcept { recordSignal.store (static_cast<int> (s), std::memory_order_relaxed); }

    /** Channels the output file needs for the current output format. */
    int getRecordOutputChannels() const noexcept;

    /** The mic setup as the recorder stores it in a take's mic file (Player.h, TakeSetup). */
    sf2::TakeSetup getTakeSetup (sf2::DirectSignal signal) const;

    //==============================================================================
    // Standalone player (Player.h): plays a recorded take into the engine in place of the live
    // input. "As recorded" plays the take's output file instead of the decode, delayed by the
    // engine's latency so the two line up; switching fades like A/B. Not in the plug-in.

    sf2::Player& getPlayer() noexcept { return player; }

    /** Message thread: hear the take's output file (true) or the live decode of its mic file. */
    void setListenAsRecorded (bool shouldPlayRecording);
    bool isListeningAsRecorded() const noexcept { return listenRecorded.load (std::memory_order_relaxed); }

    /** Message thread: puts a take's mic setup on the controls (or a guess from its format), first
        keeping the live setup aside so restoreLiveMicSetup() can put it back when playback ends.
        Saved app state keeps the live setup while a take's is on. */
    void applyTakeSetup (const sf2::TakeInfo&);
    void restoreLiveMicSetup();
    bool isTakeSetupApplied() const noexcept { return ! liveMicSetup.empty(); }
    /** Message thread: a mic-setup parameter's live value (kept aside while a take's setup is on). */
    float getLiveMicSetupValue (const juce::String& paramId) const;

    /** The engine's settings now (for Export Decode). */
    sf2::EngineParams getEngineParams() const noexcept { return readParams(); }
    bool isShotgunOn() const noexcept { return shotgunOn->load() > 0.5f; }
    juce::File getSofaFile() const { return sofaFile; }

    /** Sets up an engine to decode to a layout, as the processor does its own. */
    static void configureEngine (sf2::Engine&, const juce::AudioChannelSet& layout, bool bFormatFuMa);

    /** The channel layout of an Output menu entry. */
    static juce::AudioChannelSet getStandaloneOutputLayout (int index);

private:
    static constexpr int stateVersion = 2;

    void configureEngineForLayout();
    void render (juce::AudioBuffer<float>&, int start, int length, const sf2::EngineParams&) noexcept;
    void processStandalone (juce::AudioBuffer<float>&, int start, int length, int numIn, int numOut,
                            const sf2::EngineParams&) noexcept;
    void playReference (int start, int length, int formatChannels, int latency) noexcept;
    void timerCallback() override;
    sf2::EngineParams readParams() const noexcept;
    /** False for output channels that carry the mic direct outs, which A/B fades leave alone. */
    bool isMixChannel (int channel) const noexcept;
    void routingChanged();
    int fadeSamples() const noexcept { return juce::jmax (1, juce::roundToInt (jumpFadeSeconds * currentSampleRate)); }

    sf2::Engine engine;
    bool outputIsBFormat = false;
    bool prepared = false;

    // Standalone only: the chosen output layout and a buffer to decode into before it is
    // copied to however many outputs the audio device has.
    juce::AudioChannelSet standaloneLayout = juce::AudioChannelSet::stereo();
    juce::AudioBuffer<float> standaloneScratch;

    // Standalone routing. The settings are atomics; the active-output list changes only under the
    // callback lock (suspendProcessing). blockMap is the audio thread's map for the current block.
    std::atomic<int>  routeMainFirst { 0 };
    std::atomic<bool> routeDirectOn { false };
    std::atomic<int>  routeDirectFirst { 2 };
    std::atomic<int>  routeDirectSignal { 0 };
    std::atomic<int>  routeMainOffset { 0 }, routeDirectOffset { 0 };
    juce::String directDevice, inputDevice, mainDevice;
    bool mainFirstKnown = false;
    int legacyDirectOuts = -2;       // a v1.5 "standaloneDirectOuts" value waiting for the device
    std::array<int, 64> activeOutputs {};
    int numActiveOutputs = 0;
    sf2::RoutingMap blockMap {};
    std::array<std::atomic<float>, sf2::DirectOuts::numChannels> directPeak {};

    sf2::DirectOuts directOuts;      // standalone only

    // Standalone recorder. recordTap is a second delay line for the mic file, so its signal can
    // differ from the direct outs'. recordMic/recordOut hold the current block for the recorder.
    sf2::Recorder recorder;
    sf2::DirectOuts recordTap;
    juce::AudioBuffer<float> recordMic, recordOut;
    std::atomic<int> recordSignal { 0 };
    bool recordBlock = false;        // audio thread: this block goes to the recorder

    // Standalone player. playIn/playRef hold this block's take audio; refRing delays the output
    // file by the engine's latency so "As recorded" lines up with the decode.
    sf2::Player player;
    juce::AudioBuffer<float> playIn, playRef, refRing;
    int refRingPos = 0;
    std::atomic<bool> listenRecorded { false };
    bool playBlock = false;          // audio thread: this block plays the take
    bool renderRecorded = false;     // audio thread: the piece being rendered plays the output file
    bool lastRecorded = false, heldRecorded = false;
    std::vector<float> liveMicSetup; // message thread: the live setup while a take's is applied

    std::atomic<float>* inputFormat = nullptr;
    std::atomic<float>* micModel = nullptr;
    std::atomic<float>* orientation = nullptr;
    std::atomic<float>* yaw = nullptr;
    std::atomic<float>* pitch = nullptr;
    std::atomic<float>* roll = nullptr;
    std::atomic<float>* pattern = nullptr;
    std::atomic<float>* stereoAngle = nullptr;
    std::atomic<float>* gain = nullptr;
    std::atomic<float>* lfeCutoff = nullptr;
    std::atomic<float>* bFormatOut = nullptr;
    std::atomic<float>* shotgunFocus = nullptr;
    std::atomic<float>* shotgunOn = nullptr;
    std::atomic<float>* spacingCorrection = nullptr;
    std::atomic<float>* windHighPass = nullptr;
    std::atomic<float>* stereoType = nullptr;
    std::atomic<float>* abSpacing = nullptr;
    std::atomic<float>* liveMode = nullptr;
    std::atomic<float>* limiterOn = nullptr;
    std::atomic<float>* limiterCeiling = nullptr;
    std::atomic<float>* limiterRelease = nullptr;
    std::array<std::atomic<float>*, 4> capsuleTrim {};
    std::array<std::atomic<float>*, 4> capsuleInvert {};

    juce::File sofaFile;              // empty: built-in head model
    juce::String hrtfProblem;         // why the saved SOFA file could not be used, if it could not
    double currentSampleRate = 48000.0;

    // Latency the audio thread wants reported. Applied on the message thread by the timer,
    // because setLatencySamples() notifies the host and must not run on the audio thread.
    std::atomic<int> wantedLatency { 0 };

    // Parameter jumps (audio thread state, apart from the request flag).
    enum class Jump { none, fadeOut, hold, fadeIn };
    std::atomic<bool> jumpRequested { false };
    Jump jump = Jump::none;
    int jumpPos = 0, jumpLength = 0;           // progress through the current stage
    sf2::EngineParams lastParams, heldParams;  // heldParams: the old settings, while fading out
    bool lastShotgun = false, heldShotgun = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SF2AudioProcessor)
};
