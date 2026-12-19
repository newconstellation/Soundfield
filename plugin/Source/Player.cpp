#include "Player.h"

#include <cstring>

namespace sf2
{

namespace
{
    constexpr const char* setupTag = "SF2-SETUP 1";

    std::unique_ptr<juce::AudioFormatReader> openReader (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        return std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
    }

    juce::String lower (const juce::String& s) { return s.toLowerCase(); }

    TakeFormat formatFromLabel (const juce::String& label)
    {
        const auto l = lower (label);
        if (l.contains ("ambix")) return TakeFormat::ambiX;
        if (l.contains ("fuma"))  return TakeFormat::fuMa;
        if (l.contains ("aformat") || l.contains ("a-format") || l.contains ("a_format")) return TakeFormat::aFormat;
        return TakeFormat::unknown;
    }
}

//==============================================================================
juce::String TakeSetup::toString() const
{
    juce::String s (setupTag);
    s << ";signal=" << signal;
    for (const auto& [id, value] : values)
        s << ";" << id << "=" << juce::String (value, 4);
    return s;
}

std::optional<TakeSetup> TakeSetup::fromString (const juce::String& text)
{
    const int start = text.indexOf (setupTag);
    if (start < 0)
        return std::nullopt;

    auto line = text.substring (start + static_cast<int> (std::strlen (setupTag)));
    line = line.upToFirstOccurrenceOf ("\r", false, false).upToFirstOccurrenceOf ("\n", false, false);

    TakeSetup setup;
    bool hasSignal = false;
    for (const auto& item : juce::StringArray::fromTokens (line, ";", {}))
    {
        const auto key = item.upToFirstOccurrenceOf ("=", false, false).trim();
        const auto value = item.fromFirstOccurrenceOf ("=", false, false).trim();
        if (key.isEmpty() || value.isEmpty())
            continue;
        if (key == "signal")
        {
            setup.signal = juce::jlimit (0, 2, value.getIntValue());
            hasSignal = true;
        }
        else
        {
            setup.values.emplace_back (key, value.getFloatValue());
        }
    }
    if (! hasSignal)
        return std::nullopt;
    return setup;
}

std::optional<float> TakeSetup::get (const juce::String& id) const
{
    for (const auto& [key, value] : values)
        if (key == id)
            return value;
    return std::nullopt;
}

//==============================================================================
std::pair<juce::String, juce::String> TakeInfo::splitTakeName (const juce::String& name, const juce::String& part)
{
    const auto marker = "_" + part + "-";
    const int at = name.lastIndexOf (marker);
    if (at <= 0)
        return {};
    return { name.substring (0, at), name.substring (at + marker.length()) };
}

juce::Array<juce::File> TakeInfo::findTakes (const juce::File& folder)
{
    juce::Array<juce::File> files;
    if (! folder.isDirectory())
        return files;
    for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*.wav", juce::File::findFiles))
        if (splitTakeName (entry.getFile().getFileNameWithoutExtension(), "Mic").first.isNotEmpty())
            files.add (entry.getFile());

    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
    {
        return a.getLastModificationTime() > b.getLastModificationTime();
    });
    return files;
}

TakeInfo TakeInfo::probe (const juce::File& mic)
{
    TakeInfo info;
    info.mic = mic;
    info.name = mic.getFileNameWithoutExtension();
    info.recorded = mic.getLastModificationTime();

    const auto [take, label] = splitTakeName (info.name, "Mic");
    if (take.isNotEmpty())
        info.name = take;
    info.format = formatFromLabel (take.isNotEmpty() ? label : mic.getFileNameWithoutExtension());

    auto reader = openReader (mic);
    if (reader == nullptr)
    {
        info.problem = mic.existsAsFile() ? "Can't read this file" : "File is missing";
        return info;
    }

    info.channels = static_cast<int> (reader->numChannels);
    info.sampleRate = reader->sampleRate;
    info.length = reader->lengthInSamples;

    info.setup = TakeSetup::fromString (reader->metadataValues[juce::WavAudioFormat::bwavCodingHistory]);
    if (info.setup.has_value())
    {
        switch (info.setup->signal)
        {
            case 1: info.format = TakeFormat::ambiX; break;
            case 2: info.format = TakeFormat::fuMa; break;
            default:
                // Raw: whatever the mic sent.
                if (const auto in = info.setup->get ("inputFormat"))
                    info.format = juce::roundToInt (*in) == 1 ? TakeFormat::fuMa
                                : juce::roundToInt (*in) == 2 ? TakeFormat::ambiX : TakeFormat::aFormat;
                break;
        }
    }

    if (info.channels != Player::micChannels)
        info.problem = juce::String (info.channels) + (info.channels == 1 ? " channel" : " channels") + ", can't decode";
    else if (info.length <= 0)
        info.problem = "Empty file";

    // The take's output file: same take name, "_Out-<label>".
    if (take.isNotEmpty())
    {
        for (const auto& entry : juce::RangedDirectoryIterator (mic.getParentDirectory(), false, take + "_Out-*.wav", juce::File::findFiles))
        {
            const auto [outTake, outLabel] = splitTakeName (entry.getFile().getFileNameWithoutExtension(), "Out");
            if (outTake != take)
                continue;
            if (auto ref = openReader (entry.getFile()))
            {
                if (std::abs (ref->sampleRate - info.sampleRate) < 0.5 && ref->numChannels >= 1
                    && static_cast<int> (ref->numChannels) <= Player::maxReferenceChannels)
                {
                    info.reference = entry.getFile();
                    info.referenceChannels = static_cast<int> (ref->numChannels);
                    info.referenceLabel = outLabel;
                    break;
                }
            }
        }
    }
    return info;
}

//==============================================================================
/** Reads the files into the FIFO, resampled to the device's rate. */
class Player::Reader final : public juce::Thread
{
public:
    explicit Reader (Player& p) : juce::Thread ("SF2 Player"), player (p) {}

    static constexpr int resamplerLatency = static_cast<int> (juce::WindowedSincInterpolator::getBaseLatency());

    void run() override
    {
        constexpr int chunk = 2048;
        const int channels = micChannels + player.refChannels;
        juce::AudioBuffer<float> in (fifoChannels, chunk * 4 + 16), out (fifoChannels, chunk);
        std::array<juce::WindowedSincInterpolator, fifoChannels> interpolators;

        juce::uint32 gen = 0;
        juce::int64 pos = 0;
        double ratio = 1.0;
        bool ended = false;
        int discard = 0;

        while (! threadShouldExit())
        {
            const auto want = player.generation.load (std::memory_order_acquire);
            if (want != gen)
            {
                gen = want;
                pos = player.seekTarget.load (std::memory_order_acquire);
                const double device = player.deviceRate.load (std::memory_order_relaxed);
                ratio = device > 0.0 ? player.fileRate / device : 1.0;
                ratio = juce::jlimit (0.125, 4.0, ratio);
                for (auto& i : interpolators)
                    i.reset();
                ended = false;
                // The resampler's filter delays what it makes: throw away that much of its first
                // output, so the first sample kept is the one asked for.
                discard = std::abs (ratio - 1.0) >= 1.0e-9 ? juce::roundToInt (resamplerLatency / ratio) : 0;
            }

            if (ended)
            {
                wait (20);
                continue;
            }
            if (player.fifo.getFreeSpace() < chunk)
            {
                wait (5);
                continue;
            }

            const auto end = player.rangeEnd();
            if (pos >= end)
            {
                if (player.loopOn.load (std::memory_order_relaxed))
                {
                    pos = player.loopStart.load (std::memory_order_relaxed);
                    for (auto& i : interpolators)
                        i.reset();
                    discard = std::abs (ratio - 1.0) >= 1.0e-9 ? juce::roundToInt (resamplerLatency / ratio) : 0;
                    if (pos >= end)
                        pos = 0;
                }
                else
                {
                    ended = true;
                    player.endedGeneration.store (gen, std::memory_order_release);
                }
                continue;
            }

            // Where the first frame made comes from in the file (the resampler runs behind its input).
            const auto startPos = pos - (std::abs (ratio - 1.0) >= 1.0e-9 ? resamplerLatency : 0);
            int produced = 0;
            if (std::abs (ratio - 1.0) < 1.0e-9)
            {
                produced = static_cast<int> (juce::jmin<juce::int64> (chunk, end - pos));
                read (out, pos, produced);
                pos += produced;
            }
            else
            {
                const int wanted = static_cast<int> (std::ceil (chunk * ratio)) + 4;
                const int available = static_cast<int> (juce::jmin<juce::int64> (wanted, end - pos));
                read (in, pos, available);
                produced = juce::jmin (chunk, static_cast<int> (std::floor (available / ratio)) - 1);
                if (produced <= 0)
                {
                    pos = end;
                    continue;
                }
                int used = 0;
                for (int c = 0; c < channels; ++c)
                    used = interpolators[static_cast<std::size_t> (c)].process (ratio, in.getReadPointer (c), out.getWritePointer (c), produced);
                pos += juce::jmax (1, used);
            }

            int from = 0;
            if (discard > 0)
            {
                from = juce::jmin (discard, produced);
                discard -= from;
                produced -= from;
                if (produced <= 0)
                    continue;
            }

            int s1, n1, s2, n2;
            player.fifo.prepareToWrite (produced, s1, n1, s2, n2);
            auto copy = [&] (int ringStart, int count, int offset)
            {
                for (int c = 0; c < channels; ++c)
                    player.ring.copyFrom (c, ringStart, out, c, offset, count);
                for (int i = 0; i < count; ++i)
                {
                    const auto idx = static_cast<std::size_t> (ringStart + i);
                    player.ringGeneration[idx] = gen;
                    player.ringPosition[idx] = juce::jmax<juce::int64> (0, startPos + static_cast<juce::int64> ((offset + i) * ratio));
                }
            };
            copy (s1, n1, from);
            copy (s2, n2, from + n1);
            player.fifo.finishedWrite (n1 + n2);
        }
    }

private:
    void read (juce::AudioBuffer<float>& dest, juce::int64 from, int count)
    {
        if (count <= 0)
            return;
        if (from < 0)
        {
            // Before the take's start: silence.
            const int lead = static_cast<int> (juce::jmin<juce::int64> (count, -from));
            for (int c = 0; c < fifoChannels; ++c)
                dest.clear (c, 0, lead);
            if (lead == count)
                return;
            juce::AudioBuffer<float> rest (dest.getArrayOfWritePointers(), fifoChannels, lead, count - lead);
            read (rest, 0, count - lead);
            return;
        }
        std::array<float*, fifoChannels> ptrs {};
        for (int c = 0; c < fifoChannels; ++c)
            ptrs[static_cast<std::size_t> (c)] = dest.getWritePointer (c);
        if (! player.micReader->read (ptrs.data(), micChannels, from, count))
            for (int c = 0; c < micChannels; ++c)
                dest.clear (c, 0, count);
        if (player.refReader != nullptr && player.refChannels > 0)
            if (! player.refReader->read (ptrs.data() + micChannels, player.refChannels, from, count))
                for (int c = 0; c < player.refChannels; ++c)
                    dest.clear (micChannels + c, 0, count);
    }

    Player& player;
};

//==============================================================================
/** Reads the whole mic file once, for the waveform picture. */
class Player::Overview final : public juce::Thread
{
public:
    Overview (Player& p, const juce::File& f) : juce::Thread ("SF2 Player overview"), player (p), file (f) {}

    void run() override
    {
        auto reader = openReader (file);
        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            player.overviewProgress.store (1.0f);
            return;
        }
        const auto length = reader->lengthInSamples;
        const int channels = juce::jmin (micChannels, static_cast<int> (reader->numChannels));
        constexpr int chunk = 1 << 16;
        juce::AudioBuffer<float> buf (channels, chunk);
        std::array<float, overviewBins> bins {};

        for (juce::int64 pos = 0; pos < length && ! threadShouldExit(); pos += chunk)
        {
            const int n = static_cast<int> (juce::jmin<juce::int64> (chunk, length - pos));
            reader->read (&buf, 0, n, pos, true, channels > 1);
            for (int i = 0; i < n; ++i)
            {
                float peak = 0.0f;
                for (int c = 0; c < channels; ++c)
                    peak = juce::jmax (peak, std::abs (buf.getSample (c, i)));
                const auto bin = static_cast<std::size_t> (((pos + i) * overviewBins) / length);
                bins[bin] = juce::jmax (bins[bin], peak);
            }
            const auto lastBin = static_cast<std::size_t> (juce::jmin<juce::int64> (overviewBins - 1, ((pos + n) * overviewBins) / length));
            for (std::size_t b = 0; b <= lastBin; ++b)
                player.overviewData[b].store (bins[b], std::memory_order_relaxed);
            player.overviewProgress.store (static_cast<float> (pos + n) / static_cast<float> (length), std::memory_order_relaxed);
        }
    }

private:
    Player& player;
    juce::File file;
};

//==============================================================================
Player::Player()
{
    ringPosition.assign (fifoSize, 0);
    ringGeneration.assign (fifoSize, 0);
}

Player::~Player()
{
    close();
}

juce::String Player::open (const juce::File& mic, const juce::File& reference)
{
    close();

    auto m = openReader (mic);
    if (m == nullptr)
        return "Couldn't read " + mic.getFileName() + ".";
    if (m->numChannels != static_cast<unsigned int> (micChannels))
        return mic.getFileName() + " has " + juce::String (m->numChannels) + " channels. SF2 plays 4-channel mic files.";
    if (m->lengthInSamples <= 0 || m->sampleRate <= 0.0)
        return mic.getFileName() + " is empty.";

    std::unique_ptr<juce::AudioFormatReader> r;
    if (reference != juce::File())
    {
        r = openReader (reference);
        if (r != nullptr && (std::abs (r->sampleRate - m->sampleRate) > 0.5 || r->numChannels < 1
                             || static_cast<int> (r->numChannels) > maxReferenceChannels))
            r = nullptr;
    }

    micFile = mic;
    referenceFile = r != nullptr ? reference : juce::File();
    fileRate = m->sampleRate;
    fileLength = m->lengthInSamples;
    refChannels = r != nullptr ? static_cast<int> (r->numChannels) : 0;
    micReader = std::move (m);
    refReader = std::move (r);

    fifo.reset();
    loopOn.store (false);
    loopStart.store (0);
    loopEnd.store (fileLength);
    endedGeneration.store (0);
    finished.store (false);
    underrun.store (false);
    for (auto& v : overviewData)
        v.store (0.0f);
    overviewProgress.store (0.0f);
    restart (0);

    reader = std::make_unique<Reader> (*this);
    reader->startThread (juce::Thread::Priority::high);
    overview = std::make_unique<Overview> (*this, mic);
    overview->startThread (juce::Thread::Priority::low);

    playing.store (false);
    stopping.store (false);
    engaged.store (true, std::memory_order_release);
    return {};
}

void Player::close()
{
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        engaged.store (false, std::memory_order_release);
        playing.store (false);
        stopping.store (false);
    }
    if (overview != nullptr)
        overview->stopThread (4000);
    if (reader != nullptr)
        reader->stopThread (4000);
    overview = nullptr;
    reader = nullptr;
    micReader = nullptr;
    refReader = nullptr;
    micFile = referenceFile = juce::File();
    refChannels = 0;
    fileLength = 0;
}

void Player::restart (juce::int64 from)
{
    from = juce::jlimit<juce::int64> (0, juce::jmax<juce::int64> (0, fileLength - 1), from);
    seekTarget.store (from, std::memory_order_release);
    position.store (from, std::memory_order_relaxed);
    generation.fetch_add (1, std::memory_order_acq_rel);
    if (reader != nullptr)
        reader->notify();
}

juce::int64 Player::rangeEnd() const noexcept
{
    if (loopOn.load (std::memory_order_relaxed))
        return juce::jlimit<juce::int64> (1, fileLength, loopEnd.load (std::memory_order_relaxed));
    return fileLength;
}

void Player::play()
{
    if (! isOpen())
        return;
    // At the end (or outside the loop): start again.
    const auto pos = position.load();
    const bool atEnd = endedGeneration.load() == generation.load() && fifo.getNumReady() == 0;
    if (atEnd || pos >= rangeEnd() - 1)
        restart (loopOn.load() ? loopStart.load() : 0);
    stopping.store (false);
    playing.store (true, std::memory_order_release);
}

void Player::pause()
{
    if (playing.load())
        stopping.store (true, std::memory_order_release);
}

void Player::seek (double seconds)
{
    if (isOpen())
        restart (static_cast<juce::int64> (seconds * fileRate));
}

double Player::getPosition() const noexcept
{
    return fileRate > 0.0 ? static_cast<double> (position.load (std::memory_order_relaxed)) / fileRate : 0.0;
}

void Player::setLoop (bool on, double startSeconds, double endSeconds)
{
    auto a = juce::jlimit<juce::int64> (0, fileLength, static_cast<juce::int64> (startSeconds * fileRate));
    auto b = juce::jlimit<juce::int64> (0, fileLength, static_cast<juce::int64> (endSeconds * fileRate));
    if (b < a)
        std::swap (a, b);
    if (b - a < static_cast<juce::int64> (0.1 * fileRate))   // too short to be a loop: the whole take
    {
        a = 0;
        b = fileLength;
    }
    const bool changed = on != loopOn.load() || a != loopStart.load() || b != loopEnd.load();
    loopStart.store (a);
    loopEnd.store (b);
    loopOn.store (on);
    if (! changed || ! isOpen())
        return;

    // What's already read ahead was read for the old range: read again from here (or from the
    // loop's start if here is outside it).
    const auto pos = position.load();
    restart (on && (pos < a || pos >= b) ? a : pos);
}

double Player::getLoopStart() const noexcept { return fileRate > 0.0 ? static_cast<double> (loopStart.load()) / fileRate : 0.0; }
double Player::getLoopEnd() const noexcept   { return fileRate > 0.0 ? static_cast<double> (loopEnd.load()) / fileRate : 0.0; }

void Player::setDeviceRate (double rate)
{
    if (rate <= 0.0 || std::abs (rate - deviceRate.load()) < 0.5)
        return;
    deviceRate.store (rate);
    if (isOpen())
        restart (position.load());
}

float Player::takePeak (int channel) noexcept
{
    return juce::isPositiveAndBelow (channel, micChannels) ? peaks[static_cast<std::size_t> (channel)].exchange (0.0f) : 0.0f;
}

float Player::getOverview (int bin) const noexcept
{
    return juce::isPositiveAndBelow (bin, overviewBins) ? overviewData[static_cast<std::size_t> (bin)].load (std::memory_order_relaxed) : 0.0f;
}

//==============================================================================
void Player::pull (float* const* mic, float* const* reference, int numReference, int numSamples) noexcept
{
    numReference = juce::jlimit (0, maxReferenceChannels, numReference);
    for (int c = 0; c < micChannels; ++c)
        juce::FloatVectorOperations::clear (mic[c], numSamples);
    for (int c = 0; c < numReference; ++c)
        juce::FloatVectorOperations::clear (reference[c], numSamples);

    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked() || ! engaged.load (std::memory_order_acquire) || ! playing.load (std::memory_order_acquire))
        return;

    const auto gen = generation.load (std::memory_order_acquire);
    if (gen != lastGeneration)
    {
        lastGeneration = gen;
        rampIn = 0;
        starved = true;   // nothing heard from the new place yet
    }

    const bool fadingOut = stopping.load (std::memory_order_acquire);
    int wanted = numSamples;
    if (fadingOut)
        wanted = juce::jmin (numSamples, rampLength - rampOut);

    const int refs = juce::jmin (numReference, refChannels);
    int got = 0;
    juce::int64 lastPos = -1;
    while (got < wanted)
    {
        const int ready = fifo.getNumReady();
        if (ready == 0)
            break;
        int s1, n1, s2, n2;
        fifo.prepareToRead (ready, s1, n1, s2, n2);
        int consumed = 0;
        for (const auto& [start, count] : { std::pair { s1, n1 }, std::pair { s2, n2 } })
        {
            for (int i = 0; i < count && got < wanted; ++i, ++consumed)
            {
                const int idx = start + i;
                if (ringGeneration[static_cast<std::size_t> (idx)] != gen)
                    continue;   // left over from before a seek
                float g = 1.0f;
                if (rampIn < rampLength)
                    g *= static_cast<float> (++rampIn) / rampLength;
                if (fadingOut)
                    g *= 1.0f - static_cast<float> (rampOut + got + 1) / rampLength;
                for (int c = 0; c < micChannels; ++c)
                    mic[c][got] = ring.getSample (c, idx) * g;
                for (int c = 0; c < refs; ++c)
                    reference[c][got] = ring.getSample (micChannels + c, idx) * g;
                lastPos = ringPosition[static_cast<std::size_t> (idx)];
                ++got;
            }
            if (got >= wanted)
                break;
        }
        fifo.finishedRead (consumed);
        if (consumed == 0)
            break;
    }

    if (lastPos >= 0)
        position.store (lastPos, std::memory_order_relaxed);

    for (int c = 0; c < micChannels; ++c)
    {
        const float peak = juce::FloatVectorOperations::findMaximum (mic[c], got) ;
        const float trough = juce::FloatVectorOperations::findMinimum (mic[c], got);
        const float level = juce::jmax (peak, -trough);
        auto& meter = peaks[static_cast<std::size_t> (c)];
        if (got > 0 && level > meter.load (std::memory_order_relaxed))
            meter.store (level, std::memory_order_relaxed);
    }

    if (fadingOut)
    {
        rampOut += got;
        if (rampOut >= rampLength || got < wanted)
        {
            rampOut = 0;
            rampIn = 0;   // fade in again on the next play
            stopping.store (false, std::memory_order_relaxed);
            playing.store (false, std::memory_order_release);
        }
        return;
    }

    if (got > 0)
        starved = false;
    if (got < wanted)
    {
        if (endedGeneration.load (std::memory_order_acquire) == gen && fifo.getNumReady() == 0)
        {
            playing.store (false, std::memory_order_release);
            rampIn = 0;
            finished.store (true, std::memory_order_release);
        }
        else if (! starved)
        {
            underrun.store (true, std::memory_order_relaxed);
            rampIn = 0;
            starved = true;
        }
    }
}

} // namespace sf2
