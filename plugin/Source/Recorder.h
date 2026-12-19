#pragma once

// The standalone app's recorder: one take = a 4-channel mic file and a file of the decoded output,
// both WAV (Broadcast Wave), started on the same sample and fed from the same audio block, so they
// line up exactly when dropped into a DAW.
//
// The audio thread only copies each block into a lock-free FIFO (juce::AudioFormatWriter::
// ThreadedWriter); a background thread writes the files. If the disk falls behind and the FIFO
// fills, the block is dropped and the take is marked, rather than the audio thread ever waiting.
//
// Message thread: start(), stop(), the getters. Audio thread: push(). The plug-ins never record
// (a DAW already does); only the standalone app's processor calls push().

#include <juce_audio_formats/juce_audio_formats.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace sf2
{

class Recorder
{
public:
    static constexpr int micChannels = 4;
    static constexpr int maxOutputChannels = 16;

    /** What a take records, and where. */
    struct Options
    {
        juce::File folder;                 // created if missing
        juce::String takeName { "SF2" };   // the take number is added: "<name>_T03_Mic-Aformat.wav"
        bool recordMic = true, recordOutput = true;
        bool floatSamples = true;          // 32-bit float, otherwise 24-bit
        juce::String micLabel { "Aformat" };   // file name part: "Mic-<label>"
        juce::String outputLabel { "Stereo" }; // file name part: "Out-<label>"
        juce::String micSetup;                 // written to the mic file's BWF coding history (TakeSetup)
    };

    /** One finished (or running) take. */
    struct Take
    {
        juce::String name;                 // "<takeName>_T03"
        juce::Array<juce::File> files;
        double seconds = 0.0;
        bool dropped = false;              // the disk fell behind and some audio is missing
    };

    Recorder();
    ~Recorder();

    //==============================================================================
    // Message thread.

    /** Opens the files and starts recording from the next audio block. outputLayout gives the
        output file its channel count (and speaker positions where WAV can store them). Returns an
        error message, or an empty string on success. */
    juce::String start (const Options&, double sampleRate, const juce::AudioChannelSet& outputLayout);

    /** Stops and finishes the files. Safe to call when not recording. */
    void stop();

    bool isRecording() const noexcept { return recording.load (std::memory_order_acquire); }
    double getSampleRate() const noexcept { return rate; }
    int getOutputChannels() const noexcept { return outChannels; }
    int64_t getSamplesRecorded() const noexcept { return samples.load (std::memory_order_relaxed); }
    double getSecondsRecorded() const noexcept { return rate > 0 ? static_cast<double> (getSamplesRecorded()) / rate : 0.0; }
    bool hasDropped() const noexcept { return dropped.load (std::memory_order_relaxed); }

    /** True if the output format changed while recording, so the file's channels may not all carry
        what they started with. */
    bool outputChangedDuringTake() const noexcept { return outputMismatch.load (std::memory_order_relaxed); }

    /** The takes recorded since the app opened, newest first (the running one too). */
    const std::vector<Take>& getTakes() const noexcept { return takes; }

    /** Next free take number for a name in a folder (1 if none exist). */
    static int nextTakeNumber (const juce::File& folder, const juce::String& takeName);

    /** Turns any text into something safe for a file name. */
    static juce::String safeFileName (const juce::String&);

    /** Bytes per second a take with these settings writes. */
    static double bytesPerSecond (double sampleRate, int channels, bool floatSamples) noexcept;

    /** Turn on to have push() measure levels even when not recording (while the window is open). */
    void setMetering (bool on) noexcept { metering.store (on, std::memory_order_relaxed); }

    /** Peak since the last call (linear). Mic channels 0-3, output channels 0-15. */
    float takeMicPeak (int channel) noexcept;
    float takeOutputPeak (int channel) noexcept;

    //==============================================================================
    // Audio thread.

    /** True if push() wants audio (recording, or metering). */
    bool wantsAudio() const noexcept
    {
        return recording.load (std::memory_order_relaxed) || metering.load (std::memory_order_relaxed);
    }

    /** One block: the four mic channels (already delayed to line up with the output) and the
        decoded output. Real-time safe: never blocks, never allocates. */
    void push (const float* const* mic, const float* const* output, int numOutputChannels, int numSamples) noexcept;

private:
    struct Active;
    static void measure (const float* const* data, int channels, int numSamples, std::atomic<float>* peaks) noexcept;

    juce::TimeSliceThread thread { "SF2 Recorder" };
    juce::SpinLock lock;                 // guards `active` between start/stop and push
    std::unique_ptr<Active> active;

    std::atomic<bool> recording { false }, metering { false }, dropped { false }, outputMismatch { false };
    std::atomic<int64_t> samples { 0 };
    std::array<std::atomic<float>, micChannels> micPeaks {};
    std::array<std::atomic<float>, maxOutputChannels> outPeaks {};
    std::vector<float> silence;          // stands in for output channels the current format lacks
    double rate = 0.0;
    int outChannels = 0;
    std::vector<Take> takes;

    JUCE_DECLARE_NON_COPYABLE (Recorder)
};

} // namespace sf2
