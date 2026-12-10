#pragma once

// Mic direct outs: the four input channels exactly as they arrived (before capsule trims,
// orientation, wind high-pass, decoding and the limiter), delayed by the engine's current latency
// so they stay sample-aligned with the decoded output when both are recorded.
//
// Use: write() the inputs before the engine runs (the engine may process in place and overwrite
// them), then read() the delayed copy into the direct-out channels after it.
//
// prepare() allocates; write(), read() and reset() are real-time safe.

#include <array>
#include <cstdint>
#include <vector>

namespace sf2
{

class DirectOuts
{
public:
    static constexpr int numChannels = 4;

    /** Longest delay read() honours, in seconds. Well above any latency the engine reports. */
    static constexpr double maxDelaySeconds = 1.0;

    /** Allocates; not for the audio thread. */
    void prepare (double sampleRate, int maximumBlockSize);
    void reset() noexcept;

    /** Stores a block of the inputs. Missing inputs (null pointers or numInputs < 4) count as silence. */
    void write (const float* const* inputs, int numInputs, int numSamples) noexcept;

    /** Reads the block that was just written, delayed by delaySamples. Must follow write() with the
        same numSamples. Delays beyond what was prepared are clamped. Null outputs are skipped. */
    void read (float* const* outputs, int numOutputs, int numSamples, int delaySamples) noexcept;

    /** Longest delay that still works with blocks of the prepared size. */
    int getMaxDelaySamples() const noexcept { return maxDelay; }

private:
    std::array<std::vector<float>, numChannels> rings;
    std::uint32_t mask = 0;
    std::uint32_t writePos = 0;    // where the next write starts
    int maxDelay = 0;
};

} // namespace sf2
