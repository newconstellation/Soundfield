#pragma once
// Export Decode: renders a take's mic file through a separate engine, faster than real time, to a
// new WAV file in any output format. The settings are a snapshot of the processor's at the start,
// so the live audio carries on untouched while it runs. The engine's latency is trimmed off, so
// the new file starts on the same sample as the mic file.

#include "PluginProcessor.h"

#include <functional>

namespace sf2
{

class Exporter final : private juce::Thread
{
public:
    struct Job
    {
        juce::File mic, out;
        juce::AudioChannelSet layout = juce::AudioChannelSet::stereo();
        EngineParams params;
        bool shotgun = false;
        bool bFormatFuMa = false;
        juce::File sofa;                  // empty: built-in head model
        juce::int64 start = 0;            // in mic file samples
        juce::int64 length = -1;          // -1: to the end
        bool floatSamples = true;
        juce::String description;
    };

    Exporter() : juce::Thread ("SF2 Export") {}
    ~Exporter() override { cancel(); }

    /** Starts rendering on a background thread. Message thread. */
    void start (const Job&);
    void cancel();
    bool isRunning() const { return isThreadRunning(); }
    float getProgress() const noexcept { return progress.load (std::memory_order_relaxed); }

    /** Once, after a render has ended: its error (empty if it worked) and the file. */
    bool takeResult (juce::String& error, juce::File& file);

    /** Renders on the calling thread. progress returns false to cancel. Returns an error message,
        or an empty string on success. */
    static juce::String render (const Job&, const std::function<bool (float)>& progress);

private:
    void run() override;

    Job job;
    std::atomic<float> progress { 0.0f };
    std::atomic<bool> done { false };
    juce::String result;
};

} // namespace sf2
