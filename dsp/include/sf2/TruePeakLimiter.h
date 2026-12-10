#pragma once

// Optional output limiter: a linked, look-ahead true-peak limiter for every output format.
//
// Detection follows the idea of ITU-R BS.1770-4 Annex 2: the signal is oversampled (4x up to
// 96 kHz, 2x above) with a windowed-sinc interpolator, and the largest absolute value of the
// samples and the points between them is the true peak. Every channel shares one gain, so the
// balance between speakers, the ears of a binaural pair and the B-format components (and with it
// the spatial image) is kept.
//
// Gain path, per sample:
//   required gain  = min (1, ceiling / true peak)
//   hold           = minimum of the required gain over lookahead + 2 samples
//   release        = instant down, exponential back up towards the hold value
//   applied gain   = moving average of the release output over the lookahead
// and the audio is delayed by the lookahead plus the interpolator's delay. The moving average
// makes the attack a smooth ramp that has fully arrived by the time the peak plays, so peaks are
// caught without clicks and the gain never jumps.
//
// prepare() allocates; everything else is real-time safe (no allocation, locks or I/O).

#include <array>
#include <vector>

namespace sf2
{

class TruePeakLimiter
{
public:
    static constexpr int maxChannels = 16;

    /** Look-ahead in Studio and Live mode. Live trades a faster attack for less latency. */
    static constexpr double lookaheadMs = 1.5, liveLookaheadMs = 0.5;

    /** Delay of the true-peak interpolator, in samples. */
    static constexpr int detectorDelay = 16;

    /** Allocates; not for the audio thread. Starts in Studio (normal look-ahead) mode. */
    void prepare (double sampleRate);

    /** Clears the delay lines and gain state (the next output starts with lookahead of silence). */
    void reset() noexcept;

    /** Picks the short Live look-ahead or the normal one. Changing it resets the limiter. */
    void setLowLatency (bool shouldBeLowLatency) noexcept;
    bool isLowLatency() const noexcept { return lowLatency; }

    /** Latency in samples for either look-ahead at the prepared sample rate. */
    int getLatencySamples (bool live) const noexcept { return (live ? liveLookahead : lookahead) + detectorDelay; }
    int getLatencySamples() const noexcept { return getLatencySamples (lowLatency); }

    /** Limits numChannels (at most maxChannels) channels in place. Null channel pointers are
        treated as silence and left alone. Ceiling in dBTP, release time constant in ms. */
    void process (float* const* channels, int numChannels, int numSamples,
                  double ceilingDb, double releaseMs) noexcept;

    /** Smallest gain applied since the last call (1 = no limiting), and starts a new reading. */
    float takeMinimumGain() noexcept
    {
        const float g = minGain;
        minGain = 1.0f;
        return g;
    }

    /** Oversampling factor the detector uses at the prepared sample rate. */
    int getOversampling() const noexcept { return oversampling; }

    /** True peak (linear) of a whole signal, measured the same way the limiter detects it. For
        tests and meters; not real-time safe (allocates nothing, but is O(n * taps)). */
    static double measureTruePeak (const float* x, int n, double sampleRate);

private:
    static constexpr int taps = 2 * detectorDelay;      // per interpolated phase
    static constexpr int maxPhases = 7;                  // 8x oversampling: seven points between samples
    static constexpr int historySize = 32;               // >= taps, power of two

    int currentLookahead() const noexcept { return lowLatency ? liveLookahead : lookahead; }

    double sampleRate = 48000.0;
    int oversampling = 4;
    int lookahead = 72, liveLookahead = 24;
    bool lowLatency = false;

    // phaseTaps[p][k] weights x[n - k] for the point detectorDelay - (p + 1) / oversampling
    // samples ago.
    std::array<std::array<float, taps>, maxPhases> phaseTaps {};

    // Detector history per channel, written twice so the last `taps` samples are contiguous.
    std::array<std::array<float, 2 * historySize>, maxChannels> history {};
    int historyPos = 0;

    // Audio delay line per channel (lookahead + detectorDelay samples).
    std::vector<float> delay;   // maxChannels * delaySize
    int delaySize = 1;
    int delayPos = 0;

    // Sliding minimum over the hold window: a monotonic queue of (value, sample number).
    std::vector<float> holdValue;
    std::vector<long long> holdIndex;
    int holdHead = 0, holdCount = 0, holdCapacity = 1;
    long long sampleCount = 0;

    // Moving average of the release output over the lookahead.
    std::vector<float> average;
    int averagePos = 0;
    double averageSum = 0.0;

    double releaseGain = 1.0;
    float minGain = 1.0f;
};

} // namespace sf2
