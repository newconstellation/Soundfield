#include "Recorder.h"

namespace sf2
{

namespace
{
    constexpr double fifoSeconds = 8.0;     // how far the disk may fall behind before audio is dropped
    constexpr int silenceSamples = 8192;    // push() works in pieces no longer than this

    juce::String twoDigits (int n) { return juce::String (n).paddedLeft ('0', 2); }
}

struct Recorder::Active
{
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> mic, output;
    int outputChannels = 0;
};

Recorder::Recorder()
{
    silence.assign (silenceSamples, 0.0f);
}

Recorder::~Recorder()
{
    stop();
    thread.stopThread (4000);
}

//==============================================================================
juce::String Recorder::safeFileName (const juce::String& text)
{
    auto s = juce::File::createLegalFileName (text.trim()).replaceCharacters ("/\\:", "---");
    return s.isEmpty() ? juce::String ("SF2") : s;
}

int Recorder::nextTakeNumber (const juce::File& folder, const juce::String& takeName)
{
    const auto prefix = safeFileName (takeName) + "_T";
    int highest = 0;
    for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*.wav", juce::File::findFiles))
    {
        const auto name = entry.getFile().getFileNameWithoutExtension();
        if (! name.startsWith (prefix))
            continue;
        const auto rest = name.substring (prefix.length());
        const auto digits = rest.initialSectionContainingOnly ("0123456789");
        if (digits.isNotEmpty())
            highest = juce::jmax (highest, digits.getIntValue());
    }
    return highest + 1;
}

double Recorder::bytesPerSecond (double sampleRate, int channels, bool floatSamples) noexcept
{
    return sampleRate * channels * (floatSamples ? 4.0 : 3.0);
}

//==============================================================================
juce::String Recorder::start (const Options& o, double sampleRate, const juce::AudioChannelSet& outputLayout)
{
    stop();

    if (! o.recordMic && ! o.recordOutput)
        return "Choose the mic file, the output file, or both.";
    if (sampleRate <= 0.0)
        return "The audio device isn't running.";

    if (! o.folder.isDirectory())
    {
        const auto result = o.folder.createDirectory();
        if (result.failed())
            return "Couldn't create the folder " + o.folder.getFullPathName() + ": " + result.getErrorMessage();
    }

    const int number = nextTakeNumber (o.folder, o.takeName);
    const auto takeName = safeFileName (o.takeName) + "_T" + twoDigits (number);
    const int outputs = juce::jlimit (1, maxOutputChannels, outputLayout.size());

    // Both files carry the same BWF time reference (samples since midnight), so a DAW that spots
    // by timestamp places them together too.
    const auto now = juce::Time::getCurrentTime();
    const auto sinceMidnight = static_cast<juce::int64> ((now.getHours() * 3600.0 + now.getMinutes() * 60.0 + now.getSeconds()
                                                          + now.getMilliseconds() / 1000.0) * sampleRate);

    juce::WavAudioFormat wav;
    Take record;
    record.name = takeName;

    auto open = [&] (const juce::String& part, int channels, const juce::AudioChannelSet* layout, const juce::String& description,
                     const juce::String& codingHistory, juce::String& error) -> std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>
    {
        const auto file = o.folder.getChildFile (takeName + "_" + part + ".wav");
        if (file.exists())
        {
            error = file.getFileName() + " already exists.";
            return nullptr;
        }

        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        if (auto* fs = dynamic_cast<juce::FileOutputStream*> (stream.get()); fs == nullptr || fs->failedToOpen())
        {
            error = "Couldn't write to " + file.getFullPathName() + ".";
            return nullptr;
        }

        const auto bwav = juce::WavAudioFormat::createBWAVMetadata (description, "SF2 " JucePlugin_VersionString, takeName,
                                                                    now, sinceMidnight, codingHistory);
        std::unordered_map<juce::String, juce::String> meta;
        for (const auto& key : bwav.getAllKeys())
            meta[key] = bwav[key];

        auto options = juce::AudioFormatWriterOptions{}
                           .withSampleRate (sampleRate)
                           .withBitsPerSample (o.floatSamples ? 32 : 24)
                           .withSampleFormat (o.floatSamples ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                             : juce::AudioFormatWriterOptions::SampleFormat::integral)
                           .withMetadataValues (meta);
        // Speaker layouts go in the file so a DAW can lay the channels out; anything WAV can't
        // describe (B-format, discrete) is written as plain channels.
        options = layout != nullptr && wav.isChannelLayoutSupported (*layout) ? options.withChannelLayout (*layout)
                                                                               : options.withNumChannels (channels);

        auto writer = wav.createWriterFor (stream, options);
        if (writer == nullptr)
        {
            error = "Couldn't create " + file.getFileName() + ".";
            file.deleteFile();
            return nullptr;
        }

        record.files.add (file);
        const int fifo = juce::roundToInt (sampleRate * fifoSeconds);
        return std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (writer.release(), thread, fifo);
    };

    auto next = std::make_unique<Active>();
    juce::String error;

    if (! thread.isThreadRunning())
        thread.startThread (juce::Thread::Priority::high);

    if (o.recordMic)
        next->mic = open ("Mic-" + safeFileName (o.micLabel), micChannels, nullptr, "SF2 mic channels (" + o.micLabel + ")",
                          o.micSetup.isNotEmpty() ? o.micSetup + "\r\n" : juce::String(), error);
    if (error.isEmpty() && o.recordOutput)
    {
        next->output = open ("Out-" + safeFileName (o.outputLabel), outputs, &outputLayout, "SF2 decoded output (" + o.outputLabel + ")", {}, error);
        next->outputChannels = outputs;
    }

    if (error.isNotEmpty())
    {
        next = nullptr;   // finishes and closes whatever was opened
        for (const auto& f : record.files)
            f.deleteFile();
        return error;
    }

    rate = sampleRate;
    outChannels = o.recordOutput ? outputs : 0;
    samples.store (0, std::memory_order_relaxed);
    dropped.store (false, std::memory_order_relaxed);
    outputMismatch.store (false, std::memory_order_relaxed);
    takes.insert (takes.begin(), record);

    {
        const juce::SpinLock::ScopedLockType sl (lock);
        active = std::move (next);
        recording.store (true, std::memory_order_release);
    }
    return {};
}

void Recorder::stop()
{
    std::unique_ptr<Active> finished;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        finished = std::move (active);
        recording.store (false, std::memory_order_release);
    }
    if (finished == nullptr)
        return;

    finished = nullptr;   // the ThreadedWriters flush what's left and close the files here

    if (! takes.empty())
    {
        takes.front().seconds = getSecondsRecorded();
        takes.front().dropped = hasDropped();
    }
}

//==============================================================================
void Recorder::measure (const float* const* data, int channels, int numSamples, std::atomic<float>* peaks) noexcept
{
    for (int c = 0; c < channels; ++c)
    {
        if (data[c] == nullptr)
            continue;
        float peak = 0.0f;
        for (int i = 0; i < numSamples; ++i)
            peak = juce::jmax (peak, std::abs (data[c][i]));
        if (peak > peaks[c].load (std::memory_order_relaxed))
            peaks[c].store (peak, std::memory_order_relaxed);
    }
}

float Recorder::takeMicPeak (int channel) noexcept
{
    return juce::isPositiveAndBelow (channel, micChannels) ? micPeaks[static_cast<std::size_t> (channel)].exchange (0.0f) : 0.0f;
}

float Recorder::takeOutputPeak (int channel) noexcept
{
    return juce::isPositiveAndBelow (channel, maxOutputChannels) ? outPeaks[static_cast<std::size_t> (channel)].exchange (0.0f) : 0.0f;
}

void Recorder::push (const float* const* mic, const float* const* output, int numOutputChannels, int numSamples) noexcept
{
    if (numSamples <= 0)
        return;

    numOutputChannels = juce::jlimit (0, maxOutputChannels, numOutputChannels);
    measure (mic, micChannels, numSamples, micPeaks.data());
    measure (output, numOutputChannels, numSamples, outPeaks.data());

    if (! recording.load (std::memory_order_acquire))
        return;

    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked() || active == nullptr)
        return;   // start() or stop() is swapping the files right now

    if (active->output != nullptr && numOutputChannels != active->outputChannels)
        outputMismatch.store (true, std::memory_order_relaxed);

    bool ok = true;
    for (int done = 0; done < numSamples;)
    {
        const int len = juce::jmin (numSamples - done, silenceSamples);

        if (active->mic != nullptr)
        {
            std::array<const float*, micChannels> m {};
            for (int c = 0; c < micChannels; ++c)
                m[static_cast<std::size_t> (c)] = mic[c] != nullptr ? mic[c] + done : silence.data();
            ok = active->mic->write (m.data(), len) && ok;
        }

        if (active->output != nullptr)
        {
            // A format with fewer channels than the file leaves the rest silent; extra ones are left out.
            std::array<const float*, maxOutputChannels> o {};
            for (int c = 0; c < active->outputChannels; ++c)
                o[static_cast<std::size_t> (c)] = c < numOutputChannels && output[c] != nullptr ? output[c] + done : silence.data();
            ok = active->output->write (o.data(), len) && ok;
        }

        done += len;
    }

    if (! ok)
        dropped.store (true, std::memory_order_relaxed);
    samples.fetch_add (numSamples, std::memory_order_relaxed);
}

} // namespace sf2
