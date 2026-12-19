#pragma once
// The standalone app's player: streams a recorded take (the 4-channel mic file) into the engine in
// place of the live mic input, so a take can be heard again through any settings. The take's
// output file, if there is one, streams alongside it so "As recorded" can play it in sync.
//
// A background thread reads the files, resamples them to the device's rate if they differ, and
// fills a lock-free FIFO; the audio thread only copies from it. Seeking, looping and a change of
// device rate bump a generation number: the thread starts again from the new place, and the audio
// thread throws away anything left over from the old one. If the disk falls behind, the input is
// silent for a moment rather than the audio thread ever waiting.
//
// Message thread: open(), close(), play(), pause(), seek(), setLoop() and the getters.
// Audio thread: isEngaged(), pull().

#include <juce_audio_formats/juce_audio_formats.h>

#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <vector>

namespace sf2
{

//==============================================================================
/** What a take's mic file says about how it was recorded, kept in its BWF coding history so a raw
    A-format take decodes with the right mic even after the live setup has changed. */
struct TakeSetup
{
    int signal = 0;                                       // sf2::DirectSignal: 0 raw, 1 AmbiX, 2 FuMa
    std::vector<std::pair<juce::String, float>> values;   // mic setup parameters (presets::setupParameterIds)

    /** "SF2-SETUP 1;signal=0;inputFormat=0;micModel=1;..." */
    juce::String toString() const;
    static std::optional<TakeSetup> fromString (const juce::String&);

    /** Value of one parameter, if the setup holds it. */
    std::optional<float> get (const juce::String& id) const;
};

/** The mic file's format as far as it can be told: from the saved setup, else from the file name
    ("_Mic-AmbiX", "ambix", "fuma", "aformat"...). */
enum class TakeFormat { unknown, aFormat, ambiX, fuMa };

/** One file the player can open (or can't, with the reason). */
struct TakeInfo
{
    juce::File mic, reference;      // reference: the take's output file, if found
    juce::String name;              // "Room Test_T02", or the file name for other files
    int channels = 0;
    double sampleRate = 0.0;
    juce::int64 length = 0;
    juce::Time recorded;
    TakeFormat format = TakeFormat::unknown;
    std::optional<TakeSetup> setup;
    int referenceChannels = 0;
    juce::String referenceLabel;    // "Stereo", "7.1.4"... from the output file's name
    juce::String problem;           // why it can't be played; empty if it can

    bool playable() const noexcept { return problem.isEmpty(); }
    double seconds() const noexcept { return sampleRate > 0.0 ? static_cast<double> (length) / sampleRate : 0.0; }

    /** Reads the file's header (and finds the take's output file next to it). */
    static TakeInfo probe (const juce::File& mic);

    /** The take name and the label after "_Mic-" or "_Out-": "Room Test_T02_Mic-Aformat" gives
        { "Room Test_T02", "Aformat" }. Empty if the name isn't an SF2 take's. */
    static std::pair<juce::String, juce::String> splitTakeName (const juce::String& fileNameWithoutExtension, const juce::String& part);

    /** The SF2 mic files in a folder, newest first. */
    static juce::Array<juce::File> findTakes (const juce::File& folder);
};

//==============================================================================
class Player
{
public:
    static constexpr int micChannels = 4;
    static constexpr int maxReferenceChannels = 16;

    Player();
    ~Player();

    //==============================================================================
    // Message thread.

    /** Opens a take, paused at its start, and takes over the input. reference may be File().
        Returns an error message, or an empty string on success. */
    juce::String open (const juce::File& mic, const juce::File& reference);

    /** Lets go of the take: the live input comes back. */
    void close();

    bool isOpen() const noexcept { return engaged.load (std::memory_order_acquire); }
    juce::File getFile() const { return micFile; }
    juce::File getReferenceFile() const { return referenceFile; }
    int getReferenceChannels() const noexcept { return refChannels; }

    void play();
    /** Fades out over a few milliseconds and stops where it is. */
    void pause();
    bool isPlaying() const noexcept { return playing.load (std::memory_order_acquire); }

    /** Jumps to a time in the take (seconds from its start). */
    void seek (double seconds);
    double getPosition() const noexcept;
    double getLength() const noexcept { return fileRate > 0.0 ? static_cast<double> (fileLength) / fileRate : 0.0; }
    double getFileSampleRate() const noexcept { return fileRate; }

    /** Loops between two times while on. Off plays to the end of the take. */
    void setLoop (bool on, double startSeconds, double endSeconds);
    bool isLooping() const noexcept { return loopOn.load (std::memory_order_relaxed); }
    double getLoopStart() const noexcept;
    double getLoopEnd() const noexcept;

    /** The audio device's rate. The take is resampled to it if they differ. */
    void setDeviceRate (double rate);

    /** True once after the take has played to its end (and stopped). */
    bool takeFinished() noexcept { return finished.exchange (false, std::memory_order_acq_rel); }

    /** True once the reader has reached the end of the take (or the loop is off and it's done). */
    bool hasReadToEnd() const noexcept { return endedGeneration.load() == generation.load(); }

    /** Frames read ahead and waiting for the audio thread. */
    int getBufferedSamples() const noexcept { return fifo.getNumReady(); }

    /** True if the disk fell behind since the last call. */
    bool takeUnderrun() noexcept { return underrun.exchange (false, std::memory_order_acq_rel); }

    /** Peak since the last call (linear), mic channels 0-3. */
    float takePeak (int channel) noexcept;

    /** A rough picture of the take for drawing: the loudest sample of any channel per bin, filled
        in by a background thread after open(). */
    static constexpr int overviewBins = 1000;
    float getOverview (int bin) const noexcept;
    /** How much of the overview is ready, 0 to 1. */
    float getOverviewProgress() const noexcept { return overviewProgress.load (std::memory_order_relaxed); }

    //==============================================================================
    // Audio thread.

    /** True while a take is open: the processor plays it instead of the live input. */
    bool isEngaged() const noexcept { return engaged.load (std::memory_order_acquire); }

    /** The next numSamples of the take: four mic channels and up to numReference channels of the
        output file. Silence while paused, past the end, or if the disk is behind. Never blocks. */
    void pull (float* const* mic, float* const* reference, int numReference, int numSamples) noexcept;

private:
    class Reader;
    class Overview;

    void restart (juce::int64 fromSample);
    juce::int64 rangeEnd() const noexcept;

    static constexpr int fifoSize = 1 << 16;
    static constexpr int fifoChannels = micChannels + maxReferenceChannels;
    static constexpr int rampLength = 256;

    // Files and their readers (the reader thread's; swapped only while it is stopped).
    juce::File micFile, referenceFile;
    std::unique_ptr<juce::AudioFormatReader> micReader, refReader;
    double fileRate = 0.0;
    juce::int64 fileLength = 0;
    int refChannels = 0;

    std::unique_ptr<Reader> reader;
    std::unique_ptr<Overview> overview;

    juce::SpinLock lock;             // guards the swap in open()/close() against pull()

    // Shared state.
    std::atomic<bool> engaged { false }, playing { false }, stopping { false };
    std::atomic<bool> finished { false }, underrun { false };
    std::atomic<bool> loopOn { false };
    std::atomic<juce::int64> loopStart { 0 }, loopEnd { 0 };
    std::atomic<juce::int64> seekTarget { 0 };
    std::atomic<juce::uint32> generation { 1 };
    std::atomic<juce::uint32> endedGeneration { 0 };   // the reader reached the end for this generation
    std::atomic<double> deviceRate { 48000.0 };
    std::atomic<juce::int64> position { 0 };            // file sample of the last frame played

    // FIFO from the reader thread to the audio thread: frames, each tagged with its generation
    // and its place in the file.
    juce::AbstractFifo fifo { fifoSize };
    juce::AudioBuffer<float> ring { fifoChannels, fifoSize };
    std::vector<juce::int64> ringPosition;
    std::vector<juce::uint32> ringGeneration;

    // Audio thread.
    juce::uint32 lastGeneration = 0;
    int rampIn = rampLength, rampOut = 0;
    bool starved = true;

    std::array<std::atomic<float>, micChannels> peaks {};
    std::array<std::atomic<float>, overviewBins> overviewData {};
    std::atomic<float> overviewProgress { 0.0f };

    JUCE_DECLARE_NON_COPYABLE (Player)
};

} // namespace sf2
