#pragma once

// The SF2 linear engine: A-format or B-format in, virtual microphones out.
//
// Signal path (docs/DESIGN.md, "DSP architecture"):
//   input -> capsule trim, polarity, wind high-pass -> A-to-B matrix -> capsule spacing correction
//         -> [mic-frame B-format] -> mount orientation -> scene rotation -> gain
//         -> virtual mics per output (speakers, coincident stereo), spaced pair, binaural,
//            shotgun (mono) or B-format out -> LFE low-pass -> optional true-peak limiter
//
// The first stage runs on the four input channels. After it, every output that is a plain mix of
// B-format (speakers, coincident stereo, B-format) collapses to one (numOutputs x 4) gain matrix
// that is recomputed per block and interpolated sample by sample, so automation is zipper-free.
// Spaced pairs, binaural and shotgun work on the world-frame B-format instead.
//
// Real-time safety: prepare() and setOutputLayout() may allocate and must be called off the audio
// thread (e.g. from prepareToPlay). process() never allocates, locks or does I/O.

#include "AFormat.h"
#include "ArrayCorrection.h"
#include "Binaural.h"
#include "Fir.h"
#include "MicProfiles.h"
#include "Shotgun.h"
#include "SpacedPair.h"
#include "Speakers.h"
#include "TruePeakLimiter.h"

#include <array>
#include <atomic>
#include <vector>

namespace sf2
{

enum class InputFormat : int { AFormat = 0, FuMa, AmbiX };

enum class MountOrientation : int { Upright = 0, Inverted, EndFire };

enum class OutputMode : int
{
    Speakers,   ///< One virtual mic aimed at each speaker; a single centre speaker gives mono.
    Stereo,     ///< Two channels; EngineParams::stereoType picks coincident, spaced or binaural.
    AmbiX,      ///< First-order B-format, ACN/SN3D.
    FuMa        ///< First-order B-format, W X Y Z with W at -3 dB.
};

/** What a two-channel output renders. */
enum class StereoType : int
{
    Coincident = 0,   ///< virtual pair at +/- stereoAngle / 2 with the chosen pattern
    AB,               ///< spaced omnis, spacing from abSpacingCm
    ORTF,             ///< cardioids, 110 degrees, 17 cm
    NOS,              ///< cardioids, 90 degrees, 30 cm
    DIN,              ///< cardioids, 90 degrees, 20 cm
    Binaural          ///< headphones
};

struct EngineParams
{
    InputFormat      inputFormat   = InputFormat::AFormat;
    MicModel         micModel      = MicModel::RodeNTSF1;
    MountOrientation orientation   = MountOrientation::Upright;

    /** A-format only: per-capsule level trim, polarity and a 4th-order wind high-pass (0 = off). */
    std::array<double, 4> capsuleTrimDb {};
    std::array<bool, 4>   capsuleInvert {};
    double windHighPassHz = 0.0;

    /** A-format only: correct the capsule spacing (frequency-dependent A-to-B). Adds a short delay. */
    bool spacingCorrection = false;

    double yawDeg   = 0.0;
    double pitchDeg = 0.0;
    double rollDeg  = 0.0;

    /** Virtual mic pattern: 0 = omni, 0.5 = cardioid, 1 = figure-8. */
    double pattern        = 0.5;
    double stereoAngleDeg = 90.0;
    StereoType stereoType = StereoType::Coincident;
    double abSpacingCm    = 40.0;

    double gainDb         = 0.0;
    double lfeCutoffHz    = 120.0;

    /** Shotgun focus for mono output when shotgun mode is on: 0 = plain virtual mic, 1 = narrowest beam. */
    double shotgunFocus   = 0.0;

    /** Live (low-latency) mode, for monitoring and live sound. Spacing correction is skipped
        (0 instead of 32 samples at 48 kHz), spaced pairs and shotgun use a 256-point STFT instead
        of 1024 (5.3 ms instead of 21.3 ms) and binaural uses a 0.4 ms bulk delay instead of 1 ms
        (set on the Binaural object from the message thread). Coincident, speaker and B-format
        outputs have no latency either way. */
    bool liveMode = false;

    /** Optional output limiter (off by default): a linked true-peak limiter on every output
        channel. Adds the limiter's look-ahead to the latency while on (1.7 ms at 48 kHz, or
        0.7 ms in Live mode). */
    bool   limiterOn        = false;
    double limiterCeilingDb = -1.0;    ///< dBTP
    double limiterReleaseMs = 100.0;
};

/** The microphone pair a spaced stereo type uses. */
PairConfig pairConfigFor (StereoType type, double abSpacingCm, double pattern, double stereoAngleDeg) noexcept;

class Engine
{
public:
    static constexpr int maxOutputs = 16;
    static constexpr int numInputs  = 4;

    using GainMatrix = std::array<std::array<double, numInputs>, maxOutputs>;

    /** Sets the sample rate and largest block size. Allocates; not for the audio thread. */
    void prepare (double sampleRate, int maximumBlockSize);

    /** Sets the output layout. For OutputMode::Speakers pass one Speaker per output channel.
        Not for the audio thread (except switching between AmbiX and FuMa, which is safe). */
    void setOutputLayout (OutputMode mode, const std::vector<Speaker>& speakers = {});

    /** Clears filter state and snaps the next block straight to its target gains. */
    void reset() noexcept;

    /** Processes one block. Input and output pointers may alias (in-place host buffers).
        Missing inputs are treated as silence; outputs beyond getNumOutputs() are cleared. */
    void process (const float* const* inputs, int numInputChannels,
                  float* const* outputs, int numOutputChannels,
                  int numSamples, const EngineParams& params) noexcept;

    /** The (outputs x 4) matrix from raw input channels to outputs for the frequency-independent
        part of the path (no wind filter or spacing correction, no LFE filter). */
    GainMatrix computeGainMatrix (const EngineParams& params) const noexcept;

    int getNumOutputs() const noexcept { return numOutputs; }

    /** Turns shotgun mode on or off. Only mono output uses it. Real-time safe (no allocation).
        Switching changes the latency, so the host's delay compensation must be updated. */
    void setShotgunEnabled (bool shouldBeEnabled) noexcept;
    bool isShotgunEnabled() const noexcept { return shotgunEnabled; }

    /** Latency the host must compensate for the given parameters and the current layout. */
    int getLatencySamples (const EngineParams& params) const noexcept;

    /** Latency for the parameters of the most recent process() call. */
    int getLatencySamples() const noexcept { return getLatencySamples (lastParams); }

    /** Latency shotgun mode adds when it is on, for the current sample rate. */
    int getShotgunLatencySamples (bool live = false) const noexcept { return (live ? shotgunLive : shotgun).getLatencySamples(); }

    /** STFT size at 48 kHz for spaced pairs and shotgun, normally and in Live mode. */
    static constexpr int stftSize = 1024, liveStftSize = 256;

    bool isMonoOutput() const noexcept { return mode == OutputMode::Speakers && numOutputs == 1 && ! speakers[0].isLfe; }
    OutputMode getOutputMode() const noexcept { return mode; }

    /** Raw input channels to mic-frame AmbiX: capsule trims and polarity, then A-to-B (or FuMa import). */
    static Mat4 inputToMicAmbiX (const EngineParams& params) noexcept;

    /** Mic-frame AmbiX to world-frame AmbiX: mount orientation, then scene rotation. */
    static Mat4 micToWorld (const EngineParams& params) noexcept;

    /** Matrix from raw input channels to world-frame AmbiX, including orientation and rotation. */
    static Mat4 inputToAmbiX (const EngineParams& params) noexcept { return multiply (micToWorld (params), inputToMicAmbiX (params)); }

    /** Binaural renderer, for loading HRTF sets from the message thread. */
    Binaural& getBinaural() noexcept { return binaural; }

    //==============================================================================
    /** Levels and sound-field statistics for displays. Written by the audio thread; read and
        cleared by the UI. Peaks are linear and hold until read. */
    struct Meters
    {
        std::array<std::atomic<float>, numInputs> inputPeak {};
        std::array<std::atomic<float>, maxOutputs> outputPeak {};

        /** Running sum of the world-frame AmbiX covariance (upper triangle, row major) and the
            number of samples in it. The UI reads it and sets resetCovariance to start again. */
        std::array<std::atomic<float>, 10> covariance {};
        std::atomic<float> covarianceSamples { 0.0f };
        std::atomic<bool> resetCovariance { false };

        /** Smallest gain the output limiter applied since the UI last read it (1 = none). The UI
            exchanges it with 1. */
        std::atomic<float> limiterGain { 1.0f };
    };

    Meters& getMeters() noexcept { return meters; }

private:
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;

        float process (float x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return static_cast<float> (y);
        }
        void clear() noexcept { z1 = z2 = 0.0; }
    };

    /** Mic-frame AmbiX to outputs, for the matrix-only output modes. */
    GainMatrix computeOutputMatrix (const EngineParams& params) const noexcept;

    /** The parameters as the signal path applies them: Live mode turns spacing correction off. */
    static EngineParams effective (const EngineParams& params) noexcept
    {
        auto p = params;
        if (p.liveMode)
            p.spacingCorrection = false;
        return p;
    }

    void updateLfeFilters (double cutoffHz) noexcept;
    void updateWindFilters (double cutoffHz) noexcept;
    void updateCorrectionTaps (const EngineParams& params) noexcept;
    bool usesShotgun() const noexcept { return shotgunEnabled && isMonoOutput(); }
    bool usesWorldPath (const EngineParams& params) const noexcept;

    void runInputStage (int len, const EngineParams& params, const Mat4& from, const Mat4& to, int start, double inv) noexcept;
    void runWorldStage (float* const* outputs, int numOutputChannels, int len, int start,
                        const Mat4& from, const Mat4& to, double inv, const EngineParams& params) noexcept;
    void accumulateCovariance (int len, const Mat4& toWorld) noexcept;
    void publishMeters (float* const* outputs, int numOutputChannels, int numSamples) noexcept;

    double sampleRate = 48000.0;
    int maxBlock = 0;

    OutputMode mode = OutputMode::Stereo;
    int numOutputs = 2;
    std::array<Speaker, maxOutputs> speakers {};

    std::vector<float> scratch;            // numInputs * maxBlock: input copy, then mic-frame AmbiX
    std::vector<float> worldScratch;       // numInputs * maxBlock: world-frame AmbiX
    GainMatrix current {};
    Mat4 currentInput {};                  // raw input -> mic-frame AmbiX (interpolated)
    Mat4 currentWorld {};                  // mic frame -> world, with gain (interpolated)
    bool snapToTarget = true;

    double lfeCutoff = -1.0;
    std::array<std::array<Biquad, 2>, maxOutputs> lfeFilters {};  // Linkwitz-Riley 4th order = 2 Butterworth stages

    double windCutoff = -1.0;
    std::array<std::array<Biquad, 2>, numInputs> windFilters {};  // 4th-order Butterworth high-pass

    std::array<ArrayCorrectionFilters, numMicModels> corrections;
    std::array<Fir, numInputs> correctionFirs;
    int correctionModel = -1;              // model whose taps are loaded
    int correctionDelay = 0;

    Shotgun shotgun, shotgunLive;          // both prepared, so Live mode switches without allocating
    bool shotgunEnabled = false;
    SpacedPair spaced, spacedLive;
    bool lastLive = false;
    Binaural binaural;

    TruePeakLimiter limiter;
    bool limiterWasOn = false;

    EngineParams lastParams;
    Meters meters;
    std::array<double, 10> covAccum {};
    double covCount = 0.0;
};

} // namespace sf2
