#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>
#include <iterator>

namespace sf2::params
{

// Parameter IDs are permanent: saved sessions and automation refer to them.
// Never rename or reuse one; add new parameters with a higher version hint.
inline constexpr const char* inputFormat  = "inputFormat";
inline constexpr const char* micModel     = "micModel";
inline constexpr const char* orientation  = "orientation";
inline constexpr const char* yaw          = "yaw";
inline constexpr const char* pitch        = "pitch";
inline constexpr const char* roll         = "roll";
inline constexpr const char* pattern      = "pattern";
inline constexpr const char* stereoAngle  = "stereoAngle";
inline constexpr const char* gain         = "gain";
inline constexpr const char* lfeCutoff    = "lfeCutoff";
inline constexpr const char* bFormatOut   = "bFormatOut";
inline constexpr const char* shotgunFocus = "shotgunFocus";
inline constexpr const char* shotgun      = "shotgun";

// Added in v1.1 (version hint 2).
inline constexpr const char* spacingCorrection = "spacingCorrection";
inline constexpr const char* windHighPass      = "windHighPass";
inline constexpr const char* stereoType        = "stereoType";
inline constexpr const char* abSpacing         = "abSpacing";

// Added in v1.2 (version hint 3).
inline constexpr const char* liveMode          = "liveMode";

// Added in v1.4 (version hint 4): optional output true-peak limiter, off by default.
inline constexpr const char* limiterOn         = "limiterOn";
inline constexpr const char* limiterCeiling    = "limiterCeiling";
inline constexpr const char* limiterRelease    = "limiterRelease";

/** Per-capsule trim and polarity, capsules 1 to 4: "capsuleTrim1", "capsuleInvert1", ... */
juce::String capsuleTrim (int capsule);
juce::String capsuleInvert (int capsule);

juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

/** Named first-order polar patterns, by figure-8 share (the pattern parameter's value). The
    parameter's readout, the pattern menu and the Control menu's presets use these. */
struct NamedPattern { float value; const char* name; };
inline constexpr NamedPattern namedPatterns[] = { { 0.0f, "Omni" }, { 0.3f, "Wide cardioid" }, { 0.5f, "Cardioid" },
                                                  { 0.63f, "Supercardioid" }, { 0.75f, "Hypercardioid" }, { 1.0f, "Figure-8" } };

/** Index into namedPatterns of the pattern within 0.005 of `value`, or -1. */
inline int namedPatternIndex (float value) noexcept
{
    for (int i = 0; i < static_cast<int> (std::size (namedPatterns)); ++i)
        if (std::abs (value - namedPatterns[i].value) < 0.005f)
            return i;
    return -1;
}

} // namespace sf2::params
