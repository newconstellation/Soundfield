#include "sf2/DirectOuts.h"
#include "sf2/Engine.h"

#include <algorithm>
#include <cmath>

namespace sf2
{

void DirectOuts::prepare (double sampleRate, int maximumBlockSize)
{
    const auto delay = static_cast<std::uint32_t> (std::ceil (std::max (1.0, sampleRate) * maxDelaySeconds));
    // Room for the longest delay plus a block, and some slack for hosts that send a bigger block
    // than they announced.
    const auto block = static_cast<std::uint32_t> (std::max (1, maximumBlockSize));
    const std::uint32_t needed = delay + 2 * block + 4096;

    std::uint32_t size = 1;
    while (size < needed)
        size <<= 1;

    for (auto& r : rings)
        r.assign (size, 0.0f);
    mask = size - 1;
    writePos = 0;
    maxDelay = static_cast<int> (delay);

    for (auto& m : mixScratch)
        m.assign (static_cast<std::size_t> (block), 0.0f);
    snapMatrix = true;
}

void DirectOuts::reset() noexcept
{
    for (auto& r : rings)
        std::fill (r.begin(), r.end(), 0.0f);
    writePos = 0;
    snapMatrix = true;
}

void DirectOuts::write (const float* const* inputs, int numInputs, int numSamples) noexcept
{
    if (mask == 0 || numSamples <= 0)
        return;

    for (int c = 0; c < numChannels; ++c)
    {
        auto& ring = rings[static_cast<std::size_t> (c)];
        const float* in = (inputs != nullptr && c < numInputs) ? inputs[c] : nullptr;
        std::uint32_t pos = writePos;
        for (int i = 0; i < numSamples; ++i, pos = (pos + 1) & mask)
            ring[pos] = in != nullptr ? in[i] : 0.0f;
    }
    writePos = (writePos + static_cast<std::uint32_t> (numSamples)) & mask;
}

void DirectOuts::read (float* const* outputs, int numOutputs, int numSamples, int delaySamples) noexcept
{
    if (outputs == nullptr || numSamples <= 0)
        return;

    if (mask == 0)
    {
        for (int c = 0; c < std::min (numOutputs, numChannels); ++c)
            if (outputs[c] != nullptr)
                std::fill (outputs[c], outputs[c] + numSamples, 0.0f);
        return;
    }

    // The block just written ends at writePos; a delay of d starts d samples before it began.
    // A block too long for the ring (with this delay) would read samples it has overwritten,
    // so the delay is clamped to what the ring can hold.
    const auto size = static_cast<long long> (mask) + 1;
    const long long room = size - numSamples;
    const long long delay = std::clamp<long long> (delaySamples, 0, std::max<long long> (0, std::min<long long> (maxDelay, room)));
    const auto start = static_cast<std::uint32_t> ((static_cast<long long> (writePos) - numSamples - delay + 2 * size) & mask);

    for (int c = 0; c < std::min (numOutputs, numChannels); ++c)
    {
        float* out = outputs[c];
        if (out == nullptr)
            continue;
        const auto& ring = rings[static_cast<std::size_t> (c)];
        std::uint32_t pos = start;
        for (int i = 0; i < numSamples; ++i, pos = (pos + 1) & mask)
            out[i] = ring[pos];
    }
}

void DirectOuts::read (float* const* outputs, int numOutputs, int numSamples, int delaySamples, const Mat4& matrix) noexcept
{
    if (outputs == nullptr || numSamples <= 0)
        return;

    if (snapMatrix)
    {
        lastMatrix = matrix;
        snapMatrix = false;
    }

    const Mat4 from = lastMatrix;
    lastMatrix = matrix;
    if (from == matrix && matrix == identity4())
    {
        read (outputs, numOutputs, numSamples, delaySamples);
        return;
    }

    const int scratchSize = static_cast<int> (mixScratch[0].size());
    if (scratchSize == 0)
    {
        read (outputs, numOutputs, numSamples, delaySamples);
        return;
    }

    // All four delayed inputs are needed for the mix, even where an output is missing, so read
    // them into scratch first. Blocks longer than the scratch are only possible if the host sends
    // more than it announced: then the mix holds the target matrix instead of gliding.
    std::array<float*, numChannels> raw {};
    for (int c = 0; c < numChannels; ++c)
        raw[static_cast<std::size_t> (c)] = mixScratch[static_cast<std::size_t> (c)].data();

    const bool glide = numSamples <= scratchSize;
    for (int done = 0; done < numSamples;)
    {
        const int len = std::min (scratchSize, numSamples - done);
        // read() takes the block that was just written; a later chunk of it sits nearer the end,
        // so it is a shorter delay from the block's start.
        const int delay = delaySamples + (numSamples - done - len);
        read (raw.data(), numChannels, len, delay);

        for (int o = 0; o < std::min (numOutputs, numChannels); ++o)
        {
            float* out = outputs[o];
            if (out == nullptr)
                continue;
            const auto& a = from[static_cast<std::size_t> (o)];
            const auto& b = matrix[static_cast<std::size_t> (o)];
            for (int i = 0; i < len; ++i)
            {
                const double t = glide ? static_cast<double> (done + i + 1) / numSamples : 1.0;
                double y = 0.0;
                for (int c = 0; c < numChannels; ++c)
                {
                    const auto cc = static_cast<std::size_t> (c);
                    y += (a[cc] + (b[cc] - a[cc]) * t) * raw[cc][i];
                }
                out[done + i] = static_cast<float> (y);
            }
        }
        done += len;
    }
}

Mat4 DirectOuts::signalMatrix (DirectSignal signal, const EngineParams& params) noexcept
{
    switch (signal)
    {
        case DirectSignal::AmbiX: return Engine::inputToMicAmbiX (params);
        case DirectSignal::FuMa:  return multiply (ambiXToFuMa(), Engine::inputToMicAmbiX (params));
        case DirectSignal::Raw:   break;
    }
    return identity4();
}

} // namespace sf2
