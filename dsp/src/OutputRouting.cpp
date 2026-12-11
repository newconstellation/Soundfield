#include "sf2/OutputRouting.h"

#include <algorithm>
#include <cstdlib>

namespace sf2
{

namespace
{
int bufferChannelOf (int deviceOutput, const int* active, int numActive) noexcept
{
    if (active == nullptr || numActive <= 0 || deviceOutput < 0)
        return -1;
    const int* end = active + numActive;
    const int* it = std::lower_bound (active, end, deviceOutput);
    return it != end && *it == deviceOutput ? static_cast<int> (it - active) : -1;
}
} // namespace

RoutingMap mapRouting (const RoutingSettings& s, const int* active, int numActive) noexcept
{
    RoutingMap m;
    m.main.fill (-1);
    m.direct.fill (-1);
    m.clashed.fill (false);

    const int span = s.mainSpan();
    bool open = true;
    for (int k = 0; k < RoutingSettings::mainWindow; ++k)
    {
        const int dev = s.mainFirst + k;
        const int ch = bufferChannelOf (dev, active, numActive);
        if (ch < 0)
            open = false;
        else if (open)
            m.mainOpen = k + 1;

        if (s.isDirectOutput (dev))
        {
            if (k < span && ch >= 0)
            {
                m.clashed[static_cast<std::size_t> (k)] = true;
                m.anyClash = true;
            }
            continue;
        }
        m.main[static_cast<std::size_t> (k)] = ch;
    }

    if (s.directOn)
    {
        for (int c = 0; c < RoutingSettings::numDirect; ++c)
        {
            const int ch = bufferChannelOf (s.directFirst + c, active, numActive);
            m.direct[static_cast<std::size_t> (c)] = ch;
            if (ch < 0)
                m.directMissing = true;
        }
    }
    return m;
}

std::vector<int> wantedOutputs (const RoutingSettings& s, int deviceOutputs)
{
    std::vector<int> outs;
    const int first = std::max (0, s.mainFirst);
    for (int dev = first; dev < std::min (deviceOutputs, first + RoutingSettings::mainWindow); ++dev)
        outs.push_back (dev);
    if (s.directOn)
        for (int dev = std::max (0, s.directFirst); dev < std::min (deviceOutputs, s.directFirst + RoutingSettings::numDirect); ++dev)
            outs.push_back (dev);

    std::sort (outs.begin(), outs.end());
    outs.erase (std::unique (outs.begin(), outs.end()), outs.end());
    return outs;
}

int suggestDirectFirst (const RoutingSettings& s, int deviceOutputs) noexcept
{
    constexpr int four = RoutingSettings::numDirect;
    const int mainStart = s.mainFirst;
    const int mainEnd = s.mainFirst + s.mainSpan();      // one past the last main output

    if (mainEnd + four <= deviceOutputs)
        return mainEnd;

    int best = -1, bestDistance = 0;
    for (int f = 0; f + four <= deviceOutputs; ++f)
    {
        if (f < mainEnd && f + four > mainStart)
            continue;   // overlaps the main output
        const int distance = f >= mainEnd ? f - mainEnd : mainStart - (f + four);
        if (best < 0 || distance < bestDistance)
        {
            best = f;
            bestDistance = distance;
        }
    }
    return best;
}

} // namespace sf2
