// Mic direct outs: the raw inputs come out unchanged, delayed by exactly the engine's latency, so
// they line up sample for sample with the decoded output.

#include "TestHelpers.h"

#include "sf2/DirectOuts.h"
#include "sf2/Engine.h"

#include <gtest/gtest.h>

#include <array>
#include <random>
#include <vector>

using namespace sf2;

namespace
{
std::array<std::vector<float>, 4> noise (int n, unsigned seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> dist (-1.0f, 1.0f);
    std::array<std::vector<float>, 4> x;
    for (auto& ch : x)
    {
        ch.resize (static_cast<std::size_t> (n));
        for (auto& s : ch)
            s = dist (rng);
    }
    return x;
}

/** Runs the whole signal through in blocks of `block` and returns the four outputs. */
std::array<std::vector<float>, 4> run (DirectOuts& d, const std::array<std::vector<float>, 4>& in, int block, int delay)
{
    const int n = static_cast<int> (in[0].size());
    std::array<std::vector<float>, 4> out;
    for (auto& ch : out)
        ch.assign (static_cast<std::size_t> (n), 99.0f);

    for (int start = 0; start < n; start += block)
    {
        const int len = std::min (block, n - start);
        std::array<const float*, 4> ins {};
        std::array<float*, 4> outs {};
        for (std::size_t c = 0; c < 4; ++c)
        {
            ins[c] = in[c].data() + start;
            outs[c] = out[c].data() + start;
        }
        d.write (ins.data(), 4, len);
        d.read (outs.data(), 4, len, delay);
    }
    return out;
}
} // namespace

TEST (DirectOuts, PassesInputsThroughUnchangedWithoutDelay)
{
    DirectOuts d;
    d.prepare (48000.0, 256);
    const auto in = noise (3000, 1);
    const auto out = run (d, in, 256, 0);
    for (std::size_t c = 0; c < 4; ++c)
        EXPECT_EQ (out[c], in[c]) << "channel " << c;
}

TEST (DirectOuts, DelaysByExactlyTheRequestedSamples)
{
    for (int delay : { 1, 37, 255, 256, 1000, 4800 })
        for (int block : { 64, 256, 333 })
        {
            DirectOuts d;
            d.prepare (48000.0, 512);
            const auto in = noise (8000, 2);
            const auto out = run (d, in, block, delay);
            for (std::size_t c = 0; c < 4; ++c)
                for (std::size_t i = 0; i < out[c].size(); ++i)
                {
                    const float want = i < static_cast<std::size_t> (delay) ? 0.0f : in[c][i - static_cast<std::size_t> (delay)];
                    ASSERT_EQ (out[c][i], want) << "delay " << delay << " block " << block << " ch " << c << " i " << i;
                }
        }
}

TEST (DirectOuts, InPlaceProcessingKeepsTheOriginalInputs)
{
    // The plug-in writes the inputs, lets the engine overwrite those same channels, then reads.
    DirectOuts d;
    d.prepare (48000.0, 128);
    const auto in = noise (128, 3);
    std::array<std::vector<float>, 4> buf = in;
    std::array<float*, 4> ptrs {};
    for (std::size_t c = 0; c < 4; ++c)
        ptrs[c] = buf[c].data();

    d.write (ptrs.data(), 4, 128);
    for (auto& ch : buf)
        std::fill (ch.begin(), ch.end(), 0.5f);     // "decoded" output lands on the same channels
    d.read (ptrs.data(), 4, 128, 0);
    for (std::size_t c = 0; c < 4; ++c)
        EXPECT_EQ (buf[c], in[c]);
}

TEST (DirectOuts, MissingInputsAreSilentAndHugeDelaysAreClamped)
{
    DirectOuts d;
    d.prepare (48000.0, 64);
    const auto in = noise (64, 4);
    std::array<const float*, 4> ins { in[0].data(), in[1].data(), nullptr, nullptr };
    std::array<std::vector<float>, 4> out;
    std::array<float*, 4> outs {};
    for (std::size_t c = 0; c < 4; ++c)
    {
        out[c].assign (64, 99.0f);
        outs[c] = out[c].data();
    }
    d.write (ins.data(), 2, 64);
    d.read (outs.data(), 4, 64, 0);
    EXPECT_EQ (out[0], in[0]);
    EXPECT_EQ (out[2], std::vector<float> (64, 0.0f));
    EXPECT_EQ (out[3], std::vector<float> (64, 0.0f));

    d.write (ins.data(), 2, 64);
    d.read (outs.data(), 4, 64, 100000000);         // clamped, no crash, older (silent) samples
    EXPECT_EQ (out[0], std::vector<float> (64, 0.0f));
}

TEST (DirectOuts, CoversTheEngineLatencyInEveryMode)
{
    // The ring must hold the worst-case latency the engine can report.
    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        Engine engine;
        engine.prepare (rate, 512);
        engine.setOutputLayout (OutputMode::Speakers, { speakerForRole (SpeakerRole::Centre) });
        engine.setShotgunEnabled (true);
        EngineParams p;
        p.inputFormat = InputFormat::AFormat;
        p.spacingCorrection = true;
        p.limiterOn = true;
        const int shotgunLatency = engine.getLatencySamples (p);
        EXPECT_GT (shotgunLatency, 0);

        engine.setShotgunEnabled (false);
        engine.setOutputLayout (OutputMode::Stereo);
        p.stereoType = StereoType::Binaural;
        const int binauralLatency = engine.getLatencySamples (p);

        DirectOuts d;
        d.prepare (rate, 512);
        EXPECT_GE (d.getMaxDelaySamples(), std::max (shotgunLatency, binauralLatency)) << rate;
    }
}
