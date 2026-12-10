#include "sf2/DirectOuts.h"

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
}

void DirectOuts::reset() noexcept
{
    for (auto& r : rings)
        std::fill (r.begin(), r.end(), 0.0f);
    writePos = 0;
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

} // namespace sf2
