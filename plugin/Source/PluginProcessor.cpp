#include "PluginProcessor.h"
#include "Parameters.h"
#include "PluginEditor.h"

#if SF2_WITH_SOFA
 #include <sf2/SofaFile.h>
#endif

#include <optional>

namespace
{
using CT = juce::AudioChannelSet::ChannelType;

struct RoleMapping { CT type; sf2::SpeakerRole role; };

constexpr RoleMapping roleMappings[] = {
    { CT::left, sf2::SpeakerRole::Left },                           { CT::right, sf2::SpeakerRole::Right },
    { CT::centre, sf2::SpeakerRole::Centre },                       { CT::LFE, sf2::SpeakerRole::LFE },
    { CT::LFE2, sf2::SpeakerRole::LFE2 },
    { CT::leftSurround, sf2::SpeakerRole::LeftSurround },           { CT::rightSurround, sf2::SpeakerRole::RightSurround },
    { CT::leftSurroundSide, sf2::SpeakerRole::LeftSurroundSide },   { CT::rightSurroundSide, sf2::SpeakerRole::RightSurroundSide },
    { CT::leftSurroundRear, sf2::SpeakerRole::LeftSurroundRear },   { CT::rightSurroundRear, sf2::SpeakerRole::RightSurroundRear },
    { CT::leftCentre, sf2::SpeakerRole::LeftCentre },               { CT::rightCentre, sf2::SpeakerRole::RightCentre },
    { CT::centreSurround, sf2::SpeakerRole::CentreSurround },
    { CT::wideLeft, sf2::SpeakerRole::WideLeft },                   { CT::wideRight, sf2::SpeakerRole::WideRight },
    { CT::topFrontLeft, sf2::SpeakerRole::TopFrontLeft },           { CT::topFrontCentre, sf2::SpeakerRole::TopFrontCentre },
    { CT::topFrontRight, sf2::SpeakerRole::TopFrontRight },
    { CT::topSideLeft, sf2::SpeakerRole::TopSideLeft },             { CT::topSideRight, sf2::SpeakerRole::TopSideRight },
    { CT::topRearLeft, sf2::SpeakerRole::TopRearLeft },             { CT::topRearCentre, sf2::SpeakerRole::TopRearCentre },
    { CT::topRearRight, sf2::SpeakerRole::TopRearRight },           { CT::topMiddle, sf2::SpeakerRole::TopMiddle },
};

std::optional<sf2::SpeakerRole> roleFor (CT type) noexcept
{
    for (const auto& m : roleMappings)
        if (m.type == type)
            return m.role;
    return std::nullopt;
}

// The standalone Output menu. Index 2 (Binaural) is stereo with the binaural stereo type.
struct StandaloneOutput { const char* name; juce::AudioChannelSet set; };

const std::vector<StandaloneOutput>& standaloneOutputs()
{
    using S = juce::AudioChannelSet;
    static const std::vector<StandaloneOutput> list {
        { "Mono",        S::mono() },
        { "Stereo",      S::stereo() },
        { "Binaural",    S::stereo() },
        { "Quad",        S::quadraphonic() },
        { "5.0",         S::create5point0() },
        { "5.1",         S::create5point1() },
        { "7.1",         S::create7point1() },
        { "5.1.2",       S::create5point1point2() },
        { "5.1.4",       S::create5point1point4() },
        { "7.1.2",       S::create7point1point2() },
        { "7.1.4",       S::create7point1point4() },
        { "B-format",    S::ambisonic (1) },
    };
    return list;
}

constexpr int binauralIndex = 2;

bool isSpeakerLayout (const juce::AudioChannelSet& set)
{
    if (set.isDisabled() || set.isDiscreteLayout() || set.size() > sf2::Engine::maxOutputs)
        return false;
    for (auto type : set.getChannelTypes())
        if (! roleFor (type).has_value())
            return false;
    return true;
}
} // namespace

SF2AudioProcessor::SF2AudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Mic In", juce::AudioChannelSet::ambisonic (1), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          // Raw capsule (or B-format) signals for recording alongside the mix. Off by
                          // default so existing sessions keep their routing; hosts can switch it on.
                          .withOutput ("Mic Direct", juce::AudioChannelSet::ambisonic (1), false)),
      apvts (*this, nullptr, "PARAMS", sf2::params::createLayout()),
      presets (apvts, [this] { beginParameterJump(); })
{
    namespace p = sf2::params;
    inputFormat = apvts.getRawParameterValue (p::inputFormat);
    micModel    = apvts.getRawParameterValue (p::micModel);
    orientation = apvts.getRawParameterValue (p::orientation);
    yaw         = apvts.getRawParameterValue (p::yaw);
    pitch       = apvts.getRawParameterValue (p::pitch);
    roll        = apvts.getRawParameterValue (p::roll);
    pattern     = apvts.getRawParameterValue (p::pattern);
    stereoAngle = apvts.getRawParameterValue (p::stereoAngle);
    gain        = apvts.getRawParameterValue (p::gain);
    lfeCutoff   = apvts.getRawParameterValue (p::lfeCutoff);
    bFormatOut  = apvts.getRawParameterValue (p::bFormatOut);
    shotgunFocus = apvts.getRawParameterValue (p::shotgunFocus);
    shotgunOn    = apvts.getRawParameterValue (p::shotgun);
    spacingCorrection = apvts.getRawParameterValue (p::spacingCorrection);
    windHighPass = apvts.getRawParameterValue (p::windHighPass);
    stereoType   = apvts.getRawParameterValue (p::stereoType);
    abSpacing    = apvts.getRawParameterValue (p::abSpacing);
    liveMode     = apvts.getRawParameterValue (p::liveMode);
    limiterOn      = apvts.getRawParameterValue (p::limiterOn);
    limiterCeiling = apvts.getRawParameterValue (p::limiterCeiling);
    limiterRelease = apvts.getRawParameterValue (p::limiterRelease);
    for (int c = 0; c < 4; ++c)
    {
        capsuleTrim[static_cast<std::size_t> (c)]   = apvts.getRawParameterValue (p::capsuleTrim (c + 1));
        capsuleInvert[static_cast<std::size_t> (c)] = apvts.getRawParameterValue (p::capsuleInvert (c + 1));
    }

    startTimerHz (10);
}

bool SF2AudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (layouts.getMainInputChannels() != 4)
        return false;

    // Mic Direct bus: off, or the four input channels under whatever 4-channel name the host
    // gives them. The standalone app keeps it off and routes direct outs on its main bus instead.
    if (layouts.outputBuses.size() > 1)
    {
        const auto& direct = layouts.outputBuses.getReference (1);
        if (! direct.isDisabled() && (isStandalone() || direct.size() != sf2::DirectOuts::numChannels))
            return false;
    }

    // The standalone app decodes to the layout picked in its Output menu and copies it to however
    // many outputs the audio device has, so its bus only has to match the device's channel count.
    if (isStandalone())
        return layouts.getMainOutputChannels() >= 1 && layouts.getMainOutputChannels() <= sf2::Engine::maxOutputs;

    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::ambisonic (1) || isSpeakerLayout (out);
}

juce::AudioChannelSet SF2AudioProcessor::getOutputLayout() const
{
    return isStandalone() ? standaloneLayout : getChannelLayoutOfBus (false, 0);
}

int SF2AudioProcessor::getStandaloneOutputChannels (int index)
{
    const auto& list = standaloneOutputs();
    return index >= 0 && index < static_cast<int> (list.size()) ? list[static_cast<std::size_t> (index)].set.size() : 0;
}

juce::StringArray SF2AudioProcessor::getStandaloneOutputNames()
{
    juce::StringArray names;
    for (const auto& o : standaloneOutputs())
        names.add (o.name);
    return names;
}

int SF2AudioProcessor::getStandaloneOutput() const
{
    const bool binaural = juce::roundToInt (stereoType->load()) == static_cast<int> (sf2::StereoType::Binaural);
    const auto& list = standaloneOutputs();
    for (int i = 0; i < static_cast<int> (list.size()); ++i)
        if (list[static_cast<std::size_t> (i)].set == standaloneLayout
            && (list[static_cast<std::size_t> (i)].set != juce::AudioChannelSet::stereo() || binaural == (i == binauralIndex)))
            return i;
    return 1;
}

void SF2AudioProcessor::setStandaloneOutput (int index)
{
    const auto& list = standaloneOutputs();
    if (! isStandalone() || index < 0 || index >= static_cast<int> (list.size()))
        return;

    auto* typeParam = apvts.getParameter (sf2::params::stereoType);
    const int binaural = static_cast<int> (sf2::StereoType::Binaural);
    if (index == binauralIndex)
        typeParam->setValueNotifyingHost (typeParam->convertTo0to1 (static_cast<float> (binaural)));
    else if (index == 1 && juce::roundToInt (stereoType->load()) == binaural)
        typeParam->setValueNotifyingHost (typeParam->convertTo0to1 (static_cast<float> (sf2::StereoType::Coincident)));

    const auto& wanted = list[static_cast<std::size_t> (index)].set;
    if (wanted == standaloneLayout)
        return;

    // Holds the callback lock, so no block runs while the engine is reconfigured.
    suspendProcessing (true);
    standaloneLayout = wanted;
    if (prepared)
    {
        configureEngineForLayout();
        engine.reset();
    }
    suspendProcessing (false);
}

void SF2AudioProcessor::configureEngineForLayout()
{
    const auto out = getOutputLayout();
    outputIsBFormat = (out == juce::AudioChannelSet::ambisonic (1));

    if (outputIsBFormat)
    {
        engine.setOutputLayout (bFormatOut->load() > 0.5f ? sf2::OutputMode::FuMa : sf2::OutputMode::AmbiX);
    }
    else if (out == juce::AudioChannelSet::stereo())
    {
        engine.setOutputLayout (sf2::OutputMode::Stereo);
    }
    else
    {
        std::vector<sf2::Speaker> speakers;
        for (auto type : out.getChannelTypes())
            speakers.push_back (sf2::speakerForRole (roleFor (type).value_or (sf2::SpeakerRole::Centre)));
        engine.setOutputLayout (sf2::OutputMode::Speakers, speakers);
    }
}

void SF2AudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    engine.getBinaural().setLowLatency (liveMode->load() > 0.5f);
    engine.prepare (sampleRate, samplesPerBlock);
    configureEngineForLayout();
    if (isStandalone())
        standaloneScratch.setSize (sf2::Engine::maxOutputs, juce::jmax (1, samplesPerBlock));
    directOuts.prepare (sampleRate, samplesPerBlock);
    prepared = true;
    engine.setShotgunEnabled (shotgunOn->load() > 0.5f);
    lastParams = readParams();
    lastShotgun = shotgunOn->load() > 0.5f;
    jump = Jump::none;
    const int latency = engine.getLatencySamples (lastParams);
    wantedLatency.store (latency);
    setLatencySamples (latency);
}

void SF2AudioProcessor::reset()
{
    engine.reset();
    jump = Jump::none;
    directOuts.reset();
}

sf2::EngineParams SF2AudioProcessor::readParams() const noexcept
{
    sf2::EngineParams p;
    p.inputFormat    = static_cast<sf2::InputFormat> (juce::roundToInt (inputFormat->load()));
    p.micModel       = static_cast<sf2::MicModel> (juce::roundToInt (micModel->load()));
    p.orientation    = static_cast<sf2::MountOrientation> (juce::roundToInt (orientation->load()));
    p.yawDeg         = yaw->load();
    p.pitchDeg       = pitch->load();
    p.rollDeg        = roll->load();
    p.pattern        = pattern->load();
    p.stereoAngleDeg = stereoAngle->load();
    p.gainDb         = gain->load();
    p.lfeCutoffHz    = lfeCutoff->load();
    p.shotgunFocus   = shotgunFocus->load() / 100.0;
    p.spacingCorrection = spacingCorrection->load() > 0.5f;
    p.windHighPassHz = windHighPass->load() < 10.0f ? 0.0 : windHighPass->load();
    p.stereoType     = static_cast<sf2::StereoType> (juce::roundToInt (stereoType->load()));
    p.abSpacingCm    = abSpacing->load();
    p.liveMode       = liveMode->load() > 0.5f;
    p.limiterOn        = limiterOn->load() > 0.5f;
    p.limiterCeilingDb = limiterCeiling->load();
    p.limiterReleaseMs = limiterRelease->load();
    for (std::size_t c = 0; c < 4; ++c)
    {
        p.capsuleTrimDb[c] = capsuleTrim[c]->load();
        p.capsuleInvert[c] = capsuleInvert[c]->load() > 0.5f;
    }
    return p;
}

void SF2AudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    if (outputIsBFormat)
    {
        // Switching AmbiX/FuMa does not allocate, so it is safe here.
        const auto wanted = bFormatOut->load() > 0.5f ? sf2::OutputMode::FuMa : sf2::OutputMode::AmbiX;
        if (engine.getOutputMode() != wanted)
            engine.setOutputLayout (wanted);
    }

    // Read the parameters before the jump flag: the message thread raises the flag before it
    // changes them, so any block that sees a new value also sees the flag.
    const auto params = readParams();
    const bool shotgun = shotgunOn->load() > 0.5f;

    if (jumpRequested.exchange (false, std::memory_order_acq_rel))
    {
        switch (jump)
        {
            case Jump::none:      // fade out on the settings heard so far
                jump = Jump::fadeOut;
                jumpPos = 0;
                heldParams = lastParams;
                heldShotgun = lastShotgun;
                break;
            case Jump::fadeIn:    // fade back out from where the fade-in had got to
                jump = Jump::fadeOut;
                jumpPos = jumpLength - jumpPos;
                heldParams = lastParams;
                heldShotgun = lastShotgun;
                break;
            case Jump::hold:      // already silent: start the pause again for the newest settings
                engine.setShotgunEnabled (shotgun);
                engine.reset();
                jumpPos = 0;
                jumpLength = engine.getLatencySamples (params) + 1;
                break;
            case Jump::fadeOut:   // keep fading out on the old settings
                break;
        }
        if (jump == Jump::fadeOut)
            jumpLength = fadeSamples();
    }

    const int total = buffer.getNumSamples();
    for (int pos = 0; pos < total;)
    {
        int len = total - pos;
        if (jump != Jump::none)
            len = juce::jmin (len, jumpLength - jumpPos);

        const bool old = jump == Jump::fadeOut;
        const auto& p = old ? heldParams : params;
        // Shotgun, spacing correction, Live mode, the limiter and the stereo type change the latency;
        // the engine handles the switch in real time and the timer reports the new latency to the host.
        engine.setShotgunEnabled (old ? heldShotgun : shotgun);
        if (len > 0)
            render (buffer, pos, len, p);
        lastParams = p;
        lastShotgun = old ? heldShotgun : shotgun;

        if (jump != Jump::none && len > 0)
        {
            // Raised-cosine fades; silence while holding. The mic direct outs are raw recordings
            // and carry on untouched.
            const double inv = 1.0 / jumpLength;
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            {
                if (! isMixChannel (ch))
                    continue;
                float* d = buffer.getWritePointer (ch, pos);
                for (int i = 0; i < len; ++i)
                {
                    const double t = (jumpPos + i + 1) * inv;
                    const double g = jump == Jump::hold ? 0.0
                                   : 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (jump == Jump::fadeIn ? t : 1.0 - t));
                    d[i] *= static_cast<float> (g);
                }
            }
        }

        pos += len;
        if (jump == Jump::none)
            continue;
        jumpPos += len;
        if (jumpPos < jumpLength)
            continue;

        jumpPos = 0;
        if (jump == Jump::fadeOut)
        {
            // Silent now: change over and clear what the old settings left in the filters. Stay
            // silent for the new settings' latency, so their first audio arrives inside the fade-in.
            engine.setShotgunEnabled (shotgun);
            engine.reset();
            jump = Jump::hold;
            jumpLength = engine.getLatencySamples (params) + 1;
        }
        else if (jump == Jump::hold)
        {
            jump = Jump::fadeIn;
            jumpLength = fadeSamples();
        }
        else
        {
            jump = Jump::none;
        }
    }

    wantedLatency.store (engine.getLatencySamples (params), std::memory_order_relaxed);
}

void SF2AudioProcessor::render (juce::AudioBuffer<float>& buffer, int start, int length,
                                const sf2::EngineParams& params) noexcept
{
    const int numIn  = getTotalNumInputChannels();
    const int channels = buffer.getNumChannels();
    const int latency = wantedLatency.load (std::memory_order_relaxed);

    if (isStandalone())
    {
        processStandalone (buffer, start, length, juce::jmin (numIn, channels), juce::jmin (getTotalNumOutputChannels(), channels), params);
        return;
    }

    constexpr int maxChannels = 32;
    std::array<const float*, maxChannels> ins {};
    std::array<float*, maxChannels> outs {};
    const int usedIn  = juce::jmin (numIn, channels, maxChannels);
    const int numOut  = juce::jmin (getMainBusNumOutputChannels(), channels, maxChannels);
    for (int c = 0; c < usedIn; ++c)
        ins[static_cast<std::size_t> (c)] = buffer.getReadPointer (c, start);
    for (int c = 0; c < numOut; ++c)
        outs[static_cast<std::size_t> (c)] = buffer.getWritePointer (c, start);

    // The engine works in place, so keep the raw inputs for the direct outs first.
    directOuts.write (ins.data(), juce::jmin (usedIn, sf2::DirectOuts::numChannels), length);

    engine.process (ins.data(), usedIn, outs.data(), numOut, length, params);

    for (int ch = numOut; ch < channels; ++ch)
        buffer.clear (ch, start, length);

    if (auto* direct = getBus (false, 1); direct != nullptr && direct->isEnabled())
    {
        std::array<float*, sf2::DirectOuts::numChannels> directs {};
        const int first = getChannelIndexInProcessBlockBuffer (false, 1, 0);
        for (int c = 0; c < direct->getNumberOfChannels() && c < sf2::DirectOuts::numChannels; ++c)
            if (first + c < channels)
                directs[static_cast<std::size_t> (c)] = buffer.getWritePointer (first + c, start);
        directOuts.read (directs.data(), sf2::DirectOuts::numChannels, length, latency);
    }
}

bool SF2AudioProcessor::isMixChannel (int ch) const noexcept
{
    if (! isStandalone())
        return ch < getMainBusNumOutputChannels();

    const int formatChannels = juce::jmin (standaloneLayout.size(), standaloneScratch.getNumChannels());
    const int mainSpan = formatChannels == 1 ? 2 : formatChannels;
    const int directFirst = getStandaloneDirectOutsFirst (standaloneDirectOuts.load (std::memory_order_relaxed));
    return ! (directFirst >= 0 && ch >= juce::jmax (directFirst, mainSpan) && ch < directFirst + sf2::DirectOuts::numChannels);
}

bool SF2AudioProcessor::isDirectBusEnabled() const
{
    auto* direct = getBus (false, 1);
    return direct != nullptr && direct->isEnabled();
}

int SF2AudioProcessor::getStandaloneMainSpan() const
{
    return standaloneLayout.size() == 1 ? 2 : standaloneLayout.size();
}

int SF2AudioProcessor::getStandaloneDirectOutsFirst (int setting) const
{
    if (setting == directOutsAfterMain)
        return getStandaloneMainSpan();
    return setting >= 1 ? setting : -1;
}

void SF2AudioProcessor::setStandaloneDirectOuts (int setting)
{
    standaloneDirectOuts.store (juce::jlimit (directOutsOff, sf2::Engine::maxOutputs - 1, setting));
}

void SF2AudioProcessor::processStandalone (juce::AudioBuffer<float>& buffer, int begin, int length, int numIn, int numOut,
                                           const sf2::EngineParams& params) noexcept
{
    // Decode to the chosen layout, then copy it to the device's outputs: mono goes to every
    // output, other layouts channel by channel (a layout wider than the device loses its extra channels).
    // Mic direct outs, when on, take four more outputs; where they would overlap the decoded mix
    // (not counting mono's extra copies) the mix wins.
    const int formatChannels = juce::jmin (standaloneLayout.size(), standaloneScratch.getNumChannels());
    const int chunk = juce::jmax (1, standaloneScratch.getNumSamples());
    const int mainSpan = formatChannels == 1 ? 2 : formatChannels;
    const int directFirst = getStandaloneDirectOutsFirst (standaloneDirectOuts.load (std::memory_order_relaxed));
    const int latency = wantedLatency.load (std::memory_order_relaxed);

    auto isDirect = [&] (int ch) { return directFirst >= 0 && ch >= juce::jmax (directFirst, mainSpan)
                                          && ch < directFirst + sf2::DirectOuts::numChannels; };

    std::array<const float*, 4> ins {};
    std::array<float*, sf2::Engine::maxOutputs> outs {};
    std::array<float*, sf2::DirectOuts::numChannels> directs {};

    for (int start = begin; start < begin + length; start += chunk)
    {
        const int len = juce::jmin (chunk, begin + length - start);
        for (int c = 0; c < numIn && c < 4; ++c)
            ins[static_cast<std::size_t> (c)] = buffer.getReadPointer (c, start);
        for (int c = 0; c < formatChannels; ++c)
            outs[static_cast<std::size_t> (c)] = standaloneScratch.getWritePointer (c);

        directOuts.write (ins.data(), juce::jmin (numIn, 4), len);
        engine.process (ins.data(), juce::jmin (numIn, 4), outs.data(), formatChannels, len, params);

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            const int src = formatChannels == 1 ? 0 : ch;
            if (ch < numOut && src < formatChannels && ! isDirect (ch))
                buffer.copyFrom (ch, start, standaloneScratch, src, 0, len);
            else
                buffer.clear (ch, start, len);
        }

        if (directFirst >= 0)
        {
            for (int c = 0; c < sf2::DirectOuts::numChannels; ++c)
            {
                const int ch = directFirst + c;
                directs[static_cast<std::size_t> (c)] = ch < numOut && isDirect (ch) ? buffer.getWritePointer (ch, start) : nullptr;
            }
            directOuts.read (directs.data(), sf2::DirectOuts::numChannels, len, latency);
        }
    }
}

void SF2AudioProcessor::timerCallback()
{
    // Standalone: a format wider than the audio device can't be heard (and greys out the stereo
    // controls), so fall back to stereo, or mono on a one-output device.
    if (isStandalone() && prepared)
    {
        const int outs = getTotalNumOutputChannels();
        if (outs > 0 && standaloneLayout.size() > outs)
            setStandaloneOutput (outs >= 2 ? 1 : 0);
    }

    // Binaural filters for Live mode are redesigned here, off the audio thread; the audio thread
    // picks them up (and their shorter latency) through the usual hand-over.
    engine.getBinaural().setLowLatency (liveMode->load() > 0.5f);

    const int wanted = wantedLatency.load (std::memory_order_relaxed);
    if (wanted != getLatencySamples())
        setLatencySamples (wanted);

    engine.getBinaural().pumpPendingFilters();
}

juce::AudioProcessorEditor* SF2AudioProcessor::createEditor()
{
    return new SF2AudioProcessorEditor (*this);
}

bool SF2AudioProcessor::loadSofa (const juce::File& file, juce::String& error)
{
#if SF2_WITH_SOFA
    std::string why;
    const auto set = sf2::loadSofaFile (file.getFullPathName().toStdString(), why);
    if (! set.has_value() || ! engine.getBinaural().setHrirs (*set))
    {
        error = file.getFileName() + ": " + juce::String (why.empty() ? "no usable impulse responses" : why);
        return false;
    }
    sofaFile = file;
    hrtfProblem = {};
    return true;
#else
    juce::ignoreUnused (file);
    error = "This build has no SOFA support.";
    return false;
#endif
}

void SF2AudioProcessor::useHeadModel()
{
    engine.getBinaural().useHeadModel();
    sofaFile = juce::File();
    hrtfProblem = {};
}

juce::String SF2AudioProcessor::getHrtfName() const
{
    return sofaFile == juce::File() ? juce::String ("Built-in head model") : sofaFile.getFileNameWithoutExtension();
}

juce::String SF2AudioProcessor::getOutputDescription() const
{
    const auto out = getOutputLayout();
    if (out == juce::AudioChannelSet::ambisonic (1))
        return "B-format";
    if (out == juce::AudioChannelSet::mono())
        return "Mono";
    if (out == juce::AudioChannelSet::stereo())
        return "Stereo";
    return out.getDescription();
}

std::vector<SF2AudioProcessor::Marker> SF2AudioProcessor::getMarkers() const
{
    std::vector<Marker> markers;
    const auto out = getOutputLayout();
    if (out == juce::AudioChannelSet::ambisonic (1))
        return markers;

    const auto p = readParams();
    if (out == juce::AudioChannelSet::stereo())
    {
        if (p.stereoType == sf2::StereoType::Binaural)
            return { { 90.0, 0.0, "L ear" }, { -90.0, 0.0, "R ear" } };
        const auto cfg = sf2::pairConfigFor (p.stereoType, p.abSpacingCm, p.pattern, p.stereoAngleDeg);
        if (cfg.halfAngleDeg < 0.5)
            return { { 0.0, 0.0, "L+R" } };
        return { { cfg.halfAngleDeg, 0.0, "L" }, { -cfg.halfAngleDeg, 0.0, "R" } };
    }

    for (auto type : out.getChannelTypes())
    {
        const auto role = roleFor (type);
        if (! role.has_value())
            continue;
        const auto spk = sf2::speakerForRole (*role);
        if (! spk.isLfe)
            markers.push_back ({ spk.azimuthDeg, spk.elevationDeg, juce::AudioChannelSet::getAbbreviatedChannelTypeName (type) });
    }
    return markers;
}

void SF2AudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", stateVersion, nullptr);
    state.setProperty ("sofaFile", sofaFile.getFullPathName(), nullptr);
    if (isStandalone())
    {
        state.setProperty ("standaloneOutput", getStandaloneOutput(), nullptr);
        state.setProperty ("standaloneDirectOuts", getStandaloneDirectOuts(), nullptr);
    }
    state.removeChild (state.getChildWithName ("AB"), nullptr);
    presets.writeState (state);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void SF2AudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    // Version 1 states simply lack the v1.1 parameters, which then keep their defaults.
    auto state = juce::ValueTree::fromXml (*xml);
    const auto path = state.getProperty ("sofaFile").toString();
    state.removeProperty ("sofaFile", nullptr);
    const int savedOutput = state.getProperty ("standaloneOutput", -1);
    state.removeProperty ("standaloneOutput", nullptr);
    const auto ab = state.getChildWithName ("AB").createCopy();
    state.removeChild (state.getChildWithName ("AB"), nullptr);
    // Presets saved before v1.5 have no direct-out setting; they leave the current one alone.
    const bool hasDirect = state.hasProperty ("standaloneDirectOuts");
    const int savedDirect = state.getProperty ("standaloneDirectOuts", directOutsOff);
    state.removeProperty ("standaloneDirectOuts", nullptr);
    apvts.replaceState (state);
    if (savedOutput >= 0)
        setStandaloneOutput (savedOutput);
    if (isStandalone() && hasDirect)
        setStandaloneDirectOuts (savedDirect);

    // A/B slots and preset names (v1.5); older states start with B as a copy of A.
    {
        juce::ValueTree holder ("STATE");
        if (ab.isValid())
            holder.appendChild (ab, nullptr);
        presets.readState (holder);
    }

    if (path.isEmpty() || ! juce::File::isAbsolutePath (path))
    {
        if (sofaFile != juce::File())
            useHeadModel();
        return;
    }

    juce::String error;
    const juce::File file (path);
    if (! loadSofa (file, error))
    {
        useHeadModel();
        hrtfProblem = "Could not load " + file.getFileName() + ", using the head model. " + error;
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SF2AudioProcessor();
}
