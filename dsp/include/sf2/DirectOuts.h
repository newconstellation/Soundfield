#pragma once

// Mic direct outs: the four input channels exactly as they arrived (before capsule trims,
// orientation, wind high-pass, decoding and the limiter), delayed by the engine's current latency
// so they stay sample-aligned with the decoded output when both are recorded.
//
// Use: write() the inputs before the engine runs (the engine may process in place and overwrite
// them), then read() the delayed copy into the direct-out channels after it.
//
// They can also come out as B-format: read() with a matrix mixes the delayed inputs to it (from
// signalMatrix()), gliding from the last block's matrix so trim changes don't click.
//
// prepare() allocates; write(), read() and reset() are real-time safe.

#include "AFormat.h"
#include "OutputRouting.h"

#include <array>
#include <cstdint>
#include <vector>

namespace sf2
{

struct EngineParams;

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

    /** As read(), then mixed by `matrix` (outputs = matrix * delayed inputs). The first block
        after prepare() or reset() starts on the matrix; later blocks glide to it from the last one. */
    void read (float* const* outputs, int numOutputs, int numSamples, int delaySamples, const Mat4& matrix) noexcept;

    /** Matrix from the raw inputs to a direct-out signal: identity for Raw; for B-format, the
        engine's own input stage (capsule trims and polarity, then A-to-B for the chosen mic, or the
        B-format import) without the wind filter, spacing correction, orientation or rotation. */
    static Mat4 signalMatrix (DirectSignal signal, const EngineParams& params) noexcept;

    /** Longest delay that still works with blocks of the prepared size. */
    int getMaxDelaySamples() const noexcept { return maxDelay; }

private:
    std::array<std::vector<float>, numChannels> rings;
    std::uint32_t mask = 0;
    std::uint32_t writePos = 0;    // where the next write starts
    int maxDelay = 0;

    std::array<std::vector<float>, numChannels> mixScratch;
    Mat4 lastMatrix = identity4();
    bool snapMatrix = true;
};

} // namespace sf2
