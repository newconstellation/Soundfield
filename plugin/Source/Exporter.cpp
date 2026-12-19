#include "Exporter.h"

#if SF2_WITH_SOFA
 #include <sf2/SofaFile.h>
#endif

namespace sf2
{

void Exporter::start (const Job& j)
{
    cancel();
    job = j;
    progress.store (0.0f);
    done.store (false);
    result.clear();
    startThread (juce::Thread::Priority::normal);
}

void Exporter::cancel()
{
    stopThread (10000);
}

bool Exporter::takeResult (juce::String& error, juce::File& file)
{
    if (! done.exchange (false) || isThreadRunning())
        return false;
    error = result;
    file = job.out;
    return true;
}

void Exporter::run()
{
    result = render (job, [this] (float p)
    {
        progress.store (p, std::memory_order_relaxed);
        return ! threadShouldExit();
    });
    done.store (true);
}

juce::String Exporter::render (const Job& job, const std::function<bool (float)>& progress)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (job.mic));
    if (reader == nullptr)
        return "Couldn't read " + job.mic.getFileName() + ".";
    if (reader->numChannels != 4)
        return job.mic.getFileName() + " isn't a 4-channel mic file.";

    const double rate = reader->sampleRate;
    const int channels = job.layout.size();
    if (channels < 1 || channels > Engine::maxOutputs)
        return "That output format can't be exported.";

    constexpr int block = 4096;
    Engine engine;
    engine.getBinaural().setLowLatency (job.params.liveMode);
    engine.prepare (rate, block);
    SF2AudioProcessor::configureEngine (engine, job.layout, job.bFormatFuMa);
#if SF2_WITH_SOFA
    if (job.sofa != juce::File() && job.sofa.existsAsFile())
    {
        std::string why;
        if (const auto set = loadSofaFile (job.sofa.getFullPathName().toStdString(), why))
            engine.getBinaural().setHrirs (*set);
    }
#endif
    engine.setShotgunEnabled (job.shotgun);

    juce::AudioBuffer<float> in (4, block), out (channels, block);
    std::array<const float*, 4> ins {};
    std::array<float*, Engine::maxOutputs> outs {};
    for (int c = 0; c < 4; ++c)
        ins[static_cast<std::size_t> (c)] = in.getReadPointer (c);
    for (int c = 0; c < channels; ++c)
        outs[static_cast<std::size_t> (c)] = out.getWritePointer (c);

    // Let the binaural filters (and anything else handed over between blocks) settle on silence.
    in.clear();
    for (int i = 0; i < 64; ++i)
    {
        const bool waiting = engine.getBinaural().pumpPendingFilters();
        engine.process (ins.data(), 4, outs.data(), channels, block, job.params);
        if (! waiting && i >= 2)
            break;
    }
    engine.reset();
    const int latency = engine.getLatencySamples (job.params);

    // The file.
    if (job.out.exists())
        return job.out.getFileName() + " already exists.";
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (job.out);
    if (auto* fs = dynamic_cast<juce::FileOutputStream*> (stream.get()); fs == nullptr || fs->failedToOpen())
        return "Couldn't write to " + job.out.getFullPathName() + ".";

    juce::WavAudioFormat wav;
    const auto bwav = juce::WavAudioFormat::createBWAVMetadata (job.description, "SF2 " JucePlugin_VersionString,
                                                                job.out.getFileNameWithoutExtension(),
                                                                juce::Time::getCurrentTime(), 0, {});
    std::unordered_map<juce::String, juce::String> meta;
    for (const auto& key : bwav.getAllKeys())
        meta[key] = bwav[key];
    auto options = juce::AudioFormatWriterOptions{}
                       .withSampleRate (rate)
                       .withBitsPerSample (job.floatSamples ? 32 : 24)
                       .withSampleFormat (job.floatSamples ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                           : juce::AudioFormatWriterOptions::SampleFormat::integral)
                       .withMetadataValues (meta);
    options = wav.isChannelLayoutSupported (job.layout) ? options.withChannelLayout (job.layout) : options.withNumChannels (channels);
    auto writer = wav.createWriterFor (stream, options);
    if (writer == nullptr)
    {
        job.out.deleteFile();
        return "Couldn't create " + job.out.getFileName() + ".";
    }

    const auto start = juce::jlimit<juce::int64> (0, reader->lengthInSamples, job.start);
    const auto length = job.length < 0 ? reader->lengthInSamples - start
                                       : juce::jlimit<juce::int64> (0, reader->lengthInSamples - start, job.length);
    const auto total = length + latency;

    juce::int64 skip = latency;
    for (juce::int64 done = 0; done < total;)
    {
        const int n = static_cast<int> (juce::jmin<juce::int64> (block, total - done));
        in.clear();
        const auto fromFile = juce::jmin<juce::int64> (n, juce::jmax<juce::int64> (0, length - done));
        if (fromFile > 0)
            reader->read (&in, 0, static_cast<int> (fromFile), start + done, true, true);
        engine.process (ins.data(), 4, outs.data(), channels, n, job.params);

        const int drop = static_cast<int> (juce::jmin<juce::int64> (skip, n));
        skip -= drop;
        if (n - drop > 0)
        {
            std::array<const float*, Engine::maxOutputs> w {};
            for (int c = 0; c < channels; ++c)
                w[static_cast<std::size_t> (c)] = out.getReadPointer (c, drop);
            if (! writer->writeFromFloatArrays (w.data(), channels, n - drop))
            {
                writer = nullptr;
                job.out.deleteFile();
                return "Couldn't write to " + job.out.getFileName() + ". Is the disk full?";
            }
        }

        done += n;
        if (! progress (static_cast<float> (done) / static_cast<float> (juce::jmax<juce::int64> (1, total))))
        {
            writer = nullptr;
            job.out.deleteFile();
            return "Cancelled";
        }
    }
    writer = nullptr;   // finishes the file
    return {};
}

} // namespace sf2
