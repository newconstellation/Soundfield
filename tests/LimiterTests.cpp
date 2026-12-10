// Optional output limiter: catches true peaks on every output format, keeps the image, reports
// its latency, and leaves the signal alone when off or below the ceiling.

#include "TestHelpers.h"

#include "sf2/Engine.h"
#include "sf2/TruePeakLimiter.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace sf2;
using namespace sf2::test;

namespace
{
constexpr double pi = 3.14159265358979323846;

double toDb (double linear) { return 20.0 * std::log10 (std::max (1.0e-12, linear)); }

/** Reference true peak, independent of the limiter's detector: 16x oversampling with a long
    Kaiser-windowed sinc (half-width 48 samples). */
double referenceTruePeak (const std::vector<float>& x)
{
    constexpr int os = 16, half = 48;
    static const std::vector<double> table = []
    {
        constexpr double beta = 8.0;
        auto i0 = [] (double v)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 80; ++k)
            {
                term *= 0.25 * v * v / (static_cast<double> (k) * k);
                sum += term;
            }
            return sum;
        };
        const double norm = i0 (beta);
        std::vector<double> t (static_cast<std::size_t> (os * 2 * half), 0.0);
        for (int p = 1; p < os; ++p)
            for (int k = -half + 1; k <= half; ++k)
            {
                const double d = static_cast<double> (p) / os - k;
                const double r = d / half;
                if (std::abs (r) < 1.0)
                    t[static_cast<std::size_t> (p * 2 * half + k + half - 1)] = std::sin (pi * d) / (pi * d) * i0 (beta * std::sqrt (1.0 - r * r)) / norm;
            }
        return t;
    }();

    const int n = static_cast<int> (x.size());
    double peak = 0.0;
    for (int i = 0; i < n; ++i)
    {
        peak = std::max (peak, static_cast<double> (std::abs (x[static_cast<std::size_t> (i)])));
        for (int p = 1; p < os; ++p)
        {
            const double* t = table.data() + p * 2 * half;
            double acc = 0.0;
            for (int k = std::max (-half + 1, -i); k <= half && i + k < n; ++k)
                acc += x[static_cast<std::size_t> (i + k)] * t[k + half - 1];
            peak = std::max (peak, std::abs (acc));
        }
    }
    return peak;
}

/** Programme-like hot material: noise band-limited to 20 kHz (as converters and mixes are). */
std::vector<float> bandLimitedNoise (int n, unsigned seed, double sr)
{
    const auto white = noise (n + 512, seed);
    constexpr int half = 128;
    const double fc = std::min (20000.0, 0.45 * sr) / sr;
    std::vector<double> h (2 * half + 1);
    for (int k = -half; k <= half; ++k)
    {
        const double sinc = k == 0 ? 2.0 * fc : std::sin (2.0 * pi * fc * k) / (pi * k);
        h[static_cast<std::size_t> (k + half)] = sinc * (0.42 + 0.5 * std::cos (pi * k / half) + 0.08 * std::cos (2.0 * pi * k / half));
    }
    std::vector<float> out (static_cast<std::size_t> (n));
    for (int i = 0; i < n; ++i)
    {
        double acc = 0.0;
        for (int k = 0; k <= 2 * half; ++k)
            acc += h[static_cast<std::size_t> (k)] * white[static_cast<std::size_t> (i + 2 * half - k)];
        out[static_cast<std::size_t> (i)] = static_cast<float> (acc);
    }
    return out;
}

std::vector<float> runLimiter (TruePeakLimiter& lim, std::vector<std::vector<float>>& chans, double ceilingDb,
                               double releaseMs = 100.0, int block = 256)
{
    const int n = static_cast<int> (chans[0].size());
    std::vector<float> gains;
    for (int start = 0; start < n; start += block)
    {
        const int len = std::min (block, n - start);
        std::vector<float*> ptrs;
        for (auto& c : chans)
            ptrs.push_back (c.data() + start);
        lim.process (ptrs.data(), static_cast<int> (ptrs.size()), len, ceilingDb, releaseMs);
        gains.push_back (lim.takeMinimumGain());
    }
    return gains;
}

std::vector<float> sine (int n, double freq, double amp, double phase, double sr = 48000.0)
{
    std::vector<float> v (static_cast<std::size_t> (n));
    for (int i = 0; i < n; ++i)
        v[static_cast<std::size_t> (i)] = static_cast<float> (amp * std::sin (2.0 * pi * freq * i / sr + phase));
    return v;
}
} // namespace

TEST (Limiter, ReportsLookaheadLatency)
{
    TruePeakLimiter lim;
    lim.prepare (48000.0);
    EXPECT_EQ (lim.getLatencySamples (false), 72 + TruePeakLimiter::detectorDelay);
    EXPECT_EQ (lim.getLatencySamples (true), 24 + TruePeakLimiter::detectorDelay);
    EXPECT_EQ (lim.getOversampling(), 8);

    lim.prepare (96000.0);
    EXPECT_EQ (lim.getLatencySamples (false), 144 + TruePeakLimiter::detectorDelay);
    EXPECT_EQ (lim.getOversampling(), 4);
}

TEST (Limiter, QuietSignalIsOnlyDelayed)
{
    TruePeakLimiter lim;
    lim.prepare (48000.0);
    const int latency = lim.getLatencySamples();
    auto in = noise (4800, 7);
    for (auto& x : in)
        x *= 0.5f;   // well under -1 dBTP
    std::vector<std::vector<float>> ch { in, in };
    runLimiter (lim, ch, -1.0);
    for (std::size_t i = 0; i + static_cast<std::size_t> (latency) < in.size(); ++i)
        ASSERT_EQ (ch[0][i + static_cast<std::size_t> (latency)], in[i]) << i;
    EXPECT_EQ (lim.takeMinimumGain(), 1.0f);
}

TEST (Limiter, CatchesInterSamplePeaks)
{
    // A sine at fs/4 with 45 degree phase: samples reach 0.707 of the waveform's true peak.
    TruePeakLimiter lim;
    lim.prepare (48000.0);
    auto x = sine (9600, 12000.0, 1.0, pi / 4.0);
    const double samplePeak = *std::max_element (x.begin(), x.end());
    EXPECT_LT (samplePeak, 0.75);
    EXPECT_GT (referenceTruePeak (x), 0.99);
    EXPECT_GT (TruePeakLimiter::measureTruePeak (x.data(), static_cast<int> (x.size()), 48000.0), 0.97);

    // Sample peak is under the ceiling, so only a true-peak limiter acts.
    std::vector<std::vector<float>> ch { x };
    runLimiter (lim, ch, -1.0);
    std::vector<float> settled (ch[0].begin() + 2400, ch[0].end());
    EXPECT_LE (toDb (referenceTruePeak (settled)), -1.0 + 0.15);
}

TEST (Limiter, HoldsTheCeilingOnHotMaterial)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const bool live : { false, true })
        {
            TruePeakLimiter lim;
            lim.prepare (sr);
            lim.setLowLatency (live);

            // Loud programme with sudden bursts: the hard case for attack.
            auto a = bandLimitedNoise (static_cast<int> (sr / 2), 11, sr);
            auto b = bandLimitedNoise (static_cast<int> (sr / 2), 12, sr);
            for (std::size_t i = 0; i < a.size(); ++i)
            {
                const float burst = (i / 4000) % 3 == 0 ? 6.0f : 1.5f;
                a[i] *= burst;
                b[i] *= burst * 0.5f;
            }

            std::vector<std::vector<float>> ch { a, b };
            runLimiter (lim, ch, -1.0, 50.0, 97);
            EXPECT_LE (toDb (referenceTruePeak (ch[0])), -1.0 + 0.1) << sr << (live ? " live" : "");
            EXPECT_LE (toDb (referenceTruePeak (ch[1])), -1.0 + 0.1) << sr << (live ? " live" : "");
            // Sample peaks themselves never pass the ceiling.
            for (const auto& c : ch)
                for (float v : c)
                    ASSERT_LE (std::abs (v), std::pow (10.0, -1.0 / 20.0) + 1.0e-5);
        }
}

TEST (Limiter, GainRampsWithoutJumps)
{
    // A step from quiet to very loud: the gain must ramp down over the lookahead, not jump.
    TruePeakLimiter lim;
    lim.prepare (48000.0);
    const int latency = lim.getLatencySamples();
    std::vector<float> in (48000, 0.1f);
    std::fill (in.begin() + 4800, in.end(), 2.0f);   // DC so output/input is the gain
    std::vector<std::vector<float>> ch { in };
    runLimiter (lim, ch, 0.0);

    float biggestStep = 0.0f, prev = 1.0f;
    for (std::size_t i = static_cast<std::size_t> (latency); i < in.size(); ++i)
    {
        const float g = ch[0][i] / in[i - static_cast<std::size_t> (latency)];
        biggestStep = std::max (biggestStep, std::abs (g - prev));
        prev = g;
    }
    // Full reduction (1 -> 0.5) spread over the 72-sample lookahead.
    EXPECT_LT (biggestStep, 0.5f / 72.0f + 1.0e-3f);
    EXPECT_NEAR (ch[0].back(), 1.0f, 1.0e-3f);
}

TEST (Limiter, ReleasesAfterThePeak)
{
    TruePeakLimiter lim;
    lim.prepare (48000.0);
    std::vector<float> in (48000, 0.25f);
    std::fill (in.begin() + 1000, in.begin() + 1100, 2.0f);
    std::vector<std::vector<float>> ch { in };
    runLimiter (lim, ch, 0.0, 50.0);
    // 50 ms time constant: back within 0.1 dB well inside half a second.
    EXPECT_NEAR (ch[0][24000], 0.25f, 0.25f * 0.012f);
    EXPECT_NEAR (ch[0].back(), 0.25f, 1.0e-4f);
}

TEST (Limiter, LinksAllChannels)
{
    // Only channel 0 is hot, but every channel gets the same gain, so the balance is kept.
    TruePeakLimiter lim;
    lim.prepare (48000.0);
    const int latency = lim.getLatencySamples();
    std::vector<float> loud (4800, 3.0f), quiet (4800, 0.3f);
    std::vector<std::vector<float>> ch { loud, quiet, quiet, quiet };
    runLimiter (lim, ch, -1.0);
    for (std::size_t i = static_cast<std::size_t> (latency); i < loud.size(); ++i)
        for (std::size_t c = 1; c < 4; ++c)
            ASSERT_NEAR (ch[c][i] / 0.3f, ch[0][i] / 3.0f, 1.0e-5f);
}

TEST (EngineLimiter, OffByDefaultAndAddsNoLatency)
{
    Engine e;
    e.prepare (48000.0, 256);
    e.setOutputLayout (OutputMode::Stereo);
    EngineParams p;
    EXPECT_FALSE (p.limiterOn);
    EXPECT_EQ (e.getLatencySamples (p), 0);
    p.limiterOn = true;
    EXPECT_EQ (e.getLatencySamples (p), 72 + TruePeakLimiter::detectorDelay);
    p.liveMode = true;
    EXPECT_EQ (e.getLatencySamples (p), 24 + TruePeakLimiter::detectorDelay);
}

TEST (EngineLimiter, ReportedLatencyMatchesTheAudio)
{
    for (const bool live : { false, true })
    {
        Engine e;
        e.prepare (48000.0, 128);
        e.setOutputLayout (OutputMode::AmbiX);
        EngineParams p;
        p.inputFormat = InputFormat::AmbiX;
        p.limiterOn = true;
        p.liveMode = live;
        const int latency = e.getLatencySamples (p);

        std::vector<std::vector<float>> buf (4, std::vector<float> (512, 0.0f));
        buf[0][0] = 0.25f;   // quiet impulse on W
        float* ptrs[4] = { buf[0].data(), buf[1].data(), buf[2].data(), buf[3].data() };
        for (int start = 0; start < 512; start += 128)
        {
            float* blk[4] = { ptrs[0] + start, ptrs[1] + start, ptrs[2] + start, ptrs[3] + start };
            e.process (blk, 4, blk, 4, 128, p);
        }
        const auto it = std::max_element (buf[0].begin(), buf[0].end(), [] (float a, float b) { return std::abs (a) < std::abs (b); });
        EXPECT_EQ (static_cast<int> (it - buf[0].begin()), latency) << (live ? "live" : "studio");
        EXPECT_NEAR (*it, 0.25f, 1.0e-4f);
    }
}

TEST (EngineLimiter, LimitsEveryOutputFormat)
{
    struct Case { OutputMode mode; std::vector<Speaker> speakers; StereoType type; };
    std::vector<Case> cases {
        { OutputMode::Stereo, {}, StereoType::Coincident },
        { OutputMode::Stereo, {}, StereoType::Binaural },
        { OutputMode::Stereo, {}, StereoType::ORTF },
        { OutputMode::AmbiX, {}, StereoType::Coincident },
        { OutputMode::FuMa, {}, StereoType::Coincident },
    };
    {
        std::vector<Speaker> s714;
        for (auto r : { SpeakerRole::Left, SpeakerRole::Right, SpeakerRole::Centre, SpeakerRole::LFE,
                        SpeakerRole::LeftSurroundSide, SpeakerRole::RightSurroundSide,
                        SpeakerRole::LeftSurroundRear, SpeakerRole::RightSurroundRear,
                        SpeakerRole::TopFrontLeft, SpeakerRole::TopFrontRight,
                        SpeakerRole::TopRearLeft, SpeakerRole::TopRearRight })
            s714.push_back (speakerForRole (r));
        cases.push_back ({ OutputMode::Speakers, s714, StereoType::Coincident });
        cases.push_back ({ OutputMode::Speakers, { speakerForRole (SpeakerRole::Centre) }, StereoType::Coincident });
    }

    const auto src = bandLimitedNoise (256 * 94, 21, 48000.0);
    const auto b = encode (src, Vec3 { 0.6, 0.7, 0.2 }.normalised());

    for (const auto& c : cases)
    {
        Engine e;
        e.prepare (48000.0, 256);
        e.setOutputLayout (c.mode, c.speakers);
        EngineParams p;
        p.inputFormat = InputFormat::AmbiX;
        p.stereoType = c.type;
        p.gainDb = 18.0;   // drive it hard
        p.limiterOn = true;
        p.limiterCeilingDb = -2.0;

        const int outs = e.getNumOutputs();
        std::vector<std::vector<float>> in = b;
        std::vector<std::vector<float>> out (static_cast<std::size_t> (outs), std::vector<float> (src.size(), 0.0f));
        for (std::size_t start = 0; start < src.size(); start += 256)
        {
            const float* ip[4] = { in[0].data() + start, in[1].data() + start, in[2].data() + start, in[3].data() + start };
            std::vector<float*> op;
            for (auto& o : out)
                op.push_back (o.data() + start);
            e.process (ip, 4, op.data(), outs, 256, p);
        }
        for (int o = 0; o < outs; ++o)
            EXPECT_LE (toDb (referenceTruePeak (out[static_cast<std::size_t> (o)])), -2.0 + 0.1)
                << "mode " << static_cast<int> (c.mode) << " type " << static_cast<int> (c.type) << " out " << o;
        EXPECT_LT (e.getMeters().limiterGain.exchange (1.0f), 0.5f);
    }
}

