#include "sf2/TruePeakLimiter.h"

#include <algorithm>
#include <cmath>

namespace sf2
{
namespace
{
    constexpr double pi = 3.14159265358979323846;

    /** Modified Bessel function of the first kind, order 0 (for the Kaiser window). */
    double besselI0 (double x) noexcept
    {
        double sum = 1.0, term = 1.0;
        const double q = 0.25 * x * x;
        for (int k = 1; k < 64; ++k)
        {
            term *= q / (static_cast<double> (k) * static_cast<double> (k));
            sum += term;
            if (term < 1.0e-12 * sum)
                break;
        }
        return sum;
    }

    int oversamplingFor (double sampleRate) noexcept { return sampleRate < 50000.0 ? 8 : sampleRate < 100000.0 ? 4 : 2; }

    /** Windowed-sinc taps for the points between samples. Each phase is normalised to unity gain
        at DC. 32 taps with Kaiser beta 5 are flat within 0.12 dB to 20 kHz even at 44.1 kHz. */
    template <std::size_t Phases, std::size_t Taps>
    void designTaps (std::array<std::array<float, Taps>, Phases>& out, int oversampling, int centre)
    {
        constexpr double beta = 5.0;
        const double halfWidth = static_cast<double> (centre);
        const double norm = besselI0 (beta);
        for (auto& p : out)
            p.fill (0.0f);

        for (int p = 0; p < oversampling - 1 && p < static_cast<int> (Phases); ++p)
        {
            // Point at time n - centre + f, with f = (p + 1) / oversampling.
            const double f = static_cast<double> (p + 1) / oversampling;
            std::array<double, Taps> h {};
            double sum = 0.0;
            for (std::size_t k = 0; k < Taps; ++k)
            {
                const double t = static_cast<double> (k) - centre + f;   // distance from x[n - k]
                const double sinc = std::abs (t) < 1.0e-12 ? 1.0 : std::sin (pi * t) / (pi * t);
                const double r = t / halfWidth;
                const double w = std::abs (r) < 1.0 ? besselI0 (beta * std::sqrt (1.0 - r * r)) / norm : 0.0;
                h[k] = sinc * w;
                sum += h[k];
            }
            for (std::size_t k = 0; k < Taps; ++k)
                out[static_cast<std::size_t> (p)][k] = static_cast<float> (h[k] / sum);
        }
    }
} // namespace

void TruePeakLimiter::prepare (double newSampleRate)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    oversampling = oversamplingFor (sampleRate);
    designTaps (phaseTaps, oversampling, detectorDelay);

    lookahead = std::max (1, static_cast<int> (std::lround (lookaheadMs * 0.001 * sampleRate)));
    liveLookahead = std::max (1, static_cast<int> (std::lround (liveLookaheadMs * 0.001 * sampleRate)));
    const int longest = std::max (lookahead, liveLookahead);

    delaySize = longest + detectorDelay + 1;
    delay.assign (static_cast<std::size_t> (maxChannels * delaySize), 0.0f);

    holdCapacity = longest + 3;
    holdValue.assign (static_cast<std::size_t> (holdCapacity), 1.0f);
    holdIndex.assign (static_cast<std::size_t> (holdCapacity), 0);

    average.assign (static_cast<std::size_t> (longest), 1.0f);
    reset();
}

void TruePeakLimiter::setLowLatency (bool shouldBeLowLatency) noexcept
{
    if (shouldBeLowLatency == lowLatency)
        return;
    lowLatency = shouldBeLowLatency;
    reset();
}

void TruePeakLimiter::reset() noexcept
{
    for (auto& h : history)
        h.fill (0.0f);
    historyPos = 0;
    std::fill (delay.begin(), delay.end(), 0.0f);
    delayPos = 0;
    holdHead = holdCount = 0;
    sampleCount = 0;
    std::fill (average.begin(), average.end(), 1.0f);
    averagePos = 0;
    averageSum = static_cast<double> (currentLookahead());
    releaseGain = 1.0;
    minGain = 1.0f;
}

void TruePeakLimiter::process (float* const* channels, int numChannels, int numSamples,
                               double ceilingDb, double releaseMs) noexcept
{
    if (numSamples <= 0 || delay.empty())
        return;

    numChannels = std::clamp (numChannels, 0, maxChannels);
    const int look = currentLookahead();
    const int latency = look + detectorDelay;
    const int holdWindow = look + 2;
    const int phases = oversampling - 1;

    const double ceiling = std::pow (10.0, std::min (0.0, ceilingDb) / 20.0);
    const double releaseCoeff = std::exp (-1000.0 / (std::max (1.0, releaseMs) * sampleRate));
    const double invLook = 1.0 / look;
    float blockMin = minGain;

    for (int i = 0; i < numSamples; ++i)
    {
        // 1. True peak of the interval between x[n - detectorDelay] and x[n - detectorDelay + 1].
        double peak = 0.0;
        const int w = historyPos;
        for (int c = 0; c < numChannels; ++c)
        {
            auto& h = history[static_cast<std::size_t> (c)];
            const float x = channels[c] != nullptr ? channels[c][i] : 0.0f;
            h[static_cast<std::size_t> (w)] = x;
            h[static_cast<std::size_t> (w + historySize)] = x;

            // win[taps - 1 - k] is x[n - k].
            const float* win = h.data() + w + historySize - (taps - 1);
            double cp = std::max (std::abs (win[taps - 1 - detectorDelay]), std::abs (win[taps - detectorDelay]));
            for (int p = 0; p < phases; ++p)
            {
                const auto& t = phaseTaps[static_cast<std::size_t> (p)];
                float acc = 0.0f;
                for (int k = 0; k < taps; ++k)
                    acc += t[static_cast<std::size_t> (k)] * win[taps - 1 - k];
                cp = std::max (cp, static_cast<double> (std::abs (acc)));
            }
            peak = std::max (peak, cp);
        }
        historyPos = (historyPos + 1) & (historySize - 1);

        const float required = peak > ceiling ? static_cast<float> (ceiling / peak) : 1.0f;

        // 2. Minimum over the hold window (monotonic queue).
        const long long n = sampleCount++;
        while (holdCount > 0)
        {
            const int last = (holdHead + holdCount - 1) % holdCapacity;
            if (holdValue[static_cast<std::size_t> (last)] < required)
                break;
            --holdCount;
        }
        {
            const int slot = (holdHead + holdCount) % holdCapacity;
            holdValue[static_cast<std::size_t> (slot)] = required;
            holdIndex[static_cast<std::size_t> (slot)] = n;
            ++holdCount;
        }
        while (holdIndex[static_cast<std::size_t> (holdHead)] <= n - holdWindow)
        {
            holdHead = (holdHead + 1) % holdCapacity;
            --holdCount;
        }
        const double held = holdValue[static_cast<std::size_t> (holdHead)];

        // 3. Instant attack, exponential release, never above the held value.
        releaseGain = held < releaseGain ? held : held + (releaseGain - held) * releaseCoeff;

        // 4. Moving average over the lookahead: a smooth ramp that is complete when the peak plays.
        averageSum += releaseGain - average[static_cast<std::size_t> (averagePos)];
        average[static_cast<std::size_t> (averagePos)] = static_cast<float> (releaseGain);
        if (++averagePos >= look)
        {
            averagePos = 0;
            double exact = 0.0;   // stop rounding drift
            for (int k = 0; k < look; ++k)
                exact += average[static_cast<std::size_t> (k)];
            averageSum = exact;
        }
        const float gain = static_cast<float> (std::min (1.0, averageSum * invLook));
        blockMin = std::min (blockMin, gain);

        // 5. Delay the audio by the lookahead plus the detector delay, and apply the gain.
        const int readPos = (delayPos + delaySize - latency) % delaySize;
        for (int c = 0; c < numChannels; ++c)
        {
            float* line = delay.data() + c * delaySize;
            if (channels[c] == nullptr)
                continue;
            line[delayPos] = channels[c][i];
            channels[c][i] = line[readPos] * gain;
        }
        delayPos = (delayPos + 1) % delaySize;
    }

    minGain = blockMin;
}

double TruePeakLimiter::measureTruePeak (const float* x, int n, double sampleRate)
{
    std::array<std::array<float, taps>, maxPhases> t {};
    const int os = oversamplingFor (sampleRate);
    designTaps (t, os, detectorDelay);

    auto at = [&] (int i) { return i >= 0 && i < n ? x[i] : 0.0f; };
    double peak = 0.0;
    for (int i = 0; i < n + detectorDelay; ++i)
    {
        peak = std::max (peak, static_cast<double> (std::abs (at (i))));
        for (int p = 0; p < os - 1; ++p)
        {
            double acc = 0.0;
            for (int k = 0; k < taps; ++k)
                acc += t[static_cast<std::size_t> (p)][static_cast<std::size_t> (k)] * at (i - k);
            peak = std::max (peak, std::abs (acc));
        }
    }
    return peak;
}

} // namespace sf2
