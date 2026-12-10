#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <sf2/DirectOuts.h>
#include <sf2/Engine.h>

#include "Presets.h"

#include <atomic>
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
    /** Outputs the audio device has open (standalone), so wider formats can be disabled. */
    int getDeviceOutputs() const { return getTotalNumOutputChannels(); }
    int getStandaloneOutput() const;
    void setStandaloneOutput (int index);

    double getCurrentSampleRate() const noexcept { return currentSampleRate; }

    //==============================================================================
    // Mic direct outs: the four raw input channels, delayed to line up with the decoded output.
    // In a host they are a second output bus ("Mic Direct"), off until the host enables it.
    // In the standalone app they go to further outputs of the audio device, chosen here.

    static constexpr int directOutsOff = -1;
    static constexpr int directOutsAfterMain = 0;

    /** directOutsOff, directOutsAfterMain, or the first of SF2's outputs they use (from 1, counted
        from SF2's first output on the device). */
    int getStandaloneDirectOuts() const noexcept { return standaloneDirectOuts.load(); }
    void setStandaloneDirectOuts (int setting);

    /** SF2's outputs the decoded mix uses in the standalone app (mono counts as two, since it is
        doubled to a pair), so direct outs can be placed after them. */
    int getStandaloneMainSpan() const;

    /** First of SF2's outputs the direct outs land on for a setting, from 0, or -1 when off. */
    int getStandaloneDirectOutsFirst (int setting) const;

    /** True if the host has the Mic Direct bus switched on (plug-in only). */
    bool isDirectBusEnabled() const;

private:
    static constexpr int stateVersion = 2;

    void configureEngineForLayout();
    void render (juce::AudioBuffer<float>&, int start, int length, const sf2::EngineParams&) noexcept;
    void processStandalone (juce::AudioBuffer<float>&, int start, int length, int numIn, int numOut,
                            const sf2::EngineParams&) noexcept;
    void timerCallback() override;
    sf2::EngineParams readParams() const noexcept;
    /** False for output channels that carry the mic direct outs, which A/B fades leave alone. */
    bool isMixChannel (int channel) const noexcept;
    int fadeSamples() const noexcept { return juce::jmax (1, juce::roundToInt (jumpFadeSeconds * currentSampleRate)); }

    sf2::Engine engine;
    bool outputIsBFormat = false;
    bool prepared = false;

    // Standalone only: the chosen output layout and a buffer to decode into before it is
    // copied to however many outputs the audio device has.
    juce::AudioChannelSet standaloneLayout = juce::AudioChannelSet::stereo();
    juce::AudioBuffer<float> standaloneScratch;
    std::atomic<int> standaloneDirectOuts { directOutsOff };

    sf2::DirectOuts directOuts;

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
