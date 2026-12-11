// Standalone output routing: device output numbers to buffer channels, clashes, and where the
// direct outs are suggested to go.

#include "sf2/OutputRouting.h"

#include <gtest/gtest.h>

#include <numeric>
#include <vector>

using namespace sf2;

namespace
{
std::vector<int> range (int first, int count)
{
    std::vector<int> v (static_cast<std::size_t> (count));
    std::iota (v.begin(), v.end(), first);
    return v;
}

RoutingMap map (const RoutingSettings& s, const std::vector<int>& active)
{
    return mapRouting (s, active.data(), static_cast<int> (active.size()));
}
} // namespace

TEST (OutputRouting, StereoOnTwoOutputsWithDirectsOffUsesBoth)
{
    RoutingSettings s;
    const auto m = map (s, range (0, 2));
    EXPECT_EQ (m.main[0], 0);
    EXPECT_EQ (m.main[1], 1);
    EXPECT_EQ (m.main[2], -1);
    EXPECT_EQ (m.mainOpen, 2);
    EXPECT_FALSE (m.anyClash);
    EXPECT_FALSE (m.directMissing);
    for (int c : m.direct)
        EXPECT_EQ (c, -1);
}

TEST (OutputRouting, DirectOutsArePinnedToDeviceOutputsWhateverTheFormat)
{
    // Main from Out 3, directs on Out 13-16 (device outputs 12-15). Opening outputs 2-17 makes
    // buffer channel n = device output n + 2.
    RoutingSettings s;
    s.mainFirst = 2;
    s.directOn = true;
    s.directFirst = 12;
    const auto active = wantedOutputs (s, 32);
    EXPECT_EQ (active, range (2, 16));

    for (int channels : { 1, 2, 4, 6, 8 })
    {
        s.mainChannels = channels;
        const auto m = map (s, active);
        for (int c = 0; c < 4; ++c)
            EXPECT_EQ (m.direct[static_cast<std::size_t> (c)], 10 + c) << channels;
        EXPECT_FALSE (m.anyClash) << channels;
    }
}

TEST (OutputRouting, DirectsOutsideTheMainWindowAreOpenedToo)
{
    RoutingSettings s;
    s.mainFirst = 0;
    s.directOn = true;
    s.directFirst = 40;
    const auto active = wantedOutputs (s, 64);
    ASSERT_EQ (active.size(), 20u);
    EXPECT_EQ (active.back(), 43);

    const auto m = map (s, active);
    EXPECT_EQ (m.direct[0], 16);
    EXPECT_EQ (m.direct[3], 19);
    EXPECT_EQ (m.main[0], 0);
    EXPECT_EQ (m.mainOpen, 16);
    EXPECT_FALSE (m.isDirectChannel (15));
    EXPECT_TRUE (m.isDirectChannel (16));
}

TEST (OutputRouting, DirectsBeforeTheMainOutputWork)
{
    // Dante-style: directs on Out 1-4, main on Out 5-6.
    RoutingSettings s;
    s.mainFirst = 4;
    s.directOn = true;
    s.directFirst = 0;
    const auto active = wantedOutputs (s, 64);
    const auto m = map (s, active);
    EXPECT_EQ (m.direct[0], 0);
    EXPECT_EQ (m.main[0], 4);
    EXPECT_EQ (m.main[1], 5);
}

TEST (OutputRouting, OnAClashTheDirectOutsKeepTheOutput)
{
    RoutingSettings s;
    s.mainChannels = 12;    // 7.1.4
    s.directOn = true;
    s.directFirst = 4;      // Out 5-8
    const auto m = map (s, wantedOutputs (s, 16));
    EXPECT_TRUE (m.anyClash);
    for (int k = 0; k < 12; ++k)
    {
        const bool taken = k >= 4 && k < 8;
        EXPECT_EQ (m.clashed[static_cast<std::size_t> (k)], taken) << k;
        EXPECT_EQ (m.main[static_cast<std::size_t> (k)], taken ? -1 : k) << k;
    }
    EXPECT_EQ (m.direct[0], 4);
    EXPECT_EQ (m.mainOpen, 16);     // the format still fits; four of its channels are muted
}

TEST (OutputRouting, ChannelsPastTheFormatAreNotClashes)
{
    RoutingSettings s;          // stereo on Out 1-2
    s.directOn = true;
    s.directFirst = 2;          // Out 3-6, inside the main window but past the format
    EXPECT_FALSE (map (s, wantedOutputs (s, 8)).anyClash);

    s.mainChannels = 1;         // mono plays as a pair
    s.directFirst = 1;
    EXPECT_TRUE (map (s, wantedOutputs (s, 8)).anyClash);
}

TEST (OutputRouting, MissingOutputsAreReported)
{
    RoutingSettings s;
    s.directOn = true;
    s.directFirst = 2;
    const auto m = map (s, range (0, 2));   // a two-output device
    EXPECT_TRUE (m.directMissing);
    EXPECT_EQ (m.direct[0], -1);
    EXPECT_TRUE (wantedOutputs (s, 2) == range (0, 2));
}

TEST (OutputRouting, SuggestsTheNearestFreeRunOfFour)
{
    RoutingSettings s;
    s.mainChannels = 2;
    EXPECT_EQ (suggestDirectFirst (s, 8), 2);       // straight after stereo

    s.mainChannels = 12;
    EXPECT_EQ (suggestDirectFirst (s, 16), 12);     // after 7.1.4 on 16 outputs
    EXPECT_EQ (suggestDirectFirst (s, 14), -1);     // no room

    s.mainFirst = 6;
    s.mainChannels = 2;
    EXPECT_EQ (suggestDirectFirst (s, 9), 2);       // no room after: just before it (Out 3-6)
    EXPECT_EQ (suggestDirectFirst (s, 2), -1);
}
