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
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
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

    // The standalone app decodes to the layout picked in its Output menu and routes it (and the mic
    // direct outs) to the device's open outputs, so its bus only has to match how many are open.
    if (isStandalone())
        return layouts.getMainOutputChannels() >= 1 && layouts.getMainOutputChannels() <= sf2::maxRoutedOutputs;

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
    configureEngine (engine, out, bFormatOut->load() > 0.5f);
}

void SF2AudioProcessor::configureEngine (sf2::Engine& e, const juce::AudioChannelSet& out, bool bFormatFuMa)
{
    if (out == juce::AudioChannelSet::ambisonic (1))
    {
        e.setOutputLayout (bFormatFuMa ? sf2::OutputMode::FuMa : sf2::OutputMode::AmbiX);
    }
    else if (out == juce::AudioChannelSet::stereo())
    {
        e.setOutputLayout (sf2::OutputMode::Stereo);
    }
    else
    {
        std::vector<sf2::Speaker> speakers;
        for (auto type : out.getChannelTypes())
            speakers.push_back (sf2::speakerForRole (roleFor (type).value_or (sf2::SpeakerRole::Centre)));
        e.setOutputLayout (sf2::OutputMode::Speakers, speakers);
    }
}

juce::AudioChannelSet SF2AudioProcessor::getStandaloneOutputLayout (int index)
{
    const auto& list = standaloneOutputs();
    return index >= 0 && index < static_cast<int> (list.size()) ? list[static_cast<std::size_t> (index)].set
                                                                 : juce::AudioChannelSet::stereo();
}

void SF2AudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    engine.getBinaural().setLowLatency (liveMode->load() > 0.5f);
    engine.prepare (sampleRate, samplesPerBlock);
    configureEngineForLayout();
    if (isStandalone())
    {
        standaloneScratch.setSize (sf2::Engine::maxOutputs, juce::jmax (1, samplesPerBlock));
        directOuts.prepare (sampleRate, samplesPerBlock);
        recordTap.prepare (sampleRate, samplesPerBlock);
        recordMic.setSize (sf2::Recorder::micChannels, juce::jmax (1, samplesPerBlock));
        recordOut.setSize (sf2::Engine::maxOutputs, juce::jmax (1, samplesPerBlock));
        playIn.setSize (sf2::Player::micChannels, juce::jmax (1, samplesPerBlock));
        playRef.setSize (sf2::Player::maxReferenceChannels, juce::jmax (1, samplesPerBlock));
        refRing.setSize (sf2::Player::maxReferenceChannels, 1 << 15);
        refRing.clear();
        refRingPos = 0;
        player.setDeviceRate (sampleRate);
    }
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
    recordTap.reset();
    refRing.clear();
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
    const bool recorded = listenRecorded.load (std::memory_order_relaxed);

    if (jumpRequested.exchange (false, std::memory_order_acq_rel))
    {
        switch (jump)
        {
            case Jump::none:      // fade out on the settings heard so far
                jump = Jump::fadeOut;
                jumpPos = 0;
                heldParams = lastParams;
                heldShotgun = lastShotgun;
                heldRecorded = lastRecorded;
                break;
            case Jump::fadeIn:    // fade back out from where the fade-in had got to
                jump = Jump::fadeOut;
                jumpPos = jumpLength - jumpPos;
                heldParams = lastParams;
                heldShotgun = lastShotgun;
                heldRecorded = lastRecorded;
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
    recordBlock = isStandalone() && prepared && recorder.wantsAudio() && total <= recordOut.getNumSamples();

    // A take playing replaces the live input for the whole block.
    playBlock = isStandalone() && prepared && player.isEngaged() && total <= playIn.getNumSamples();
    if (playBlock)
        player.pull (playIn.getArrayOfWritePointers(), playRef.getArrayOfWritePointers(), playRef.getNumChannels(), total);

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
        renderRecorded = old ? heldRecorded : recorded;
        if (len > 0)
            render (buffer, pos, len, p);
        lastParams = p;
        lastShotgun = old ? heldShotgun : shotgun;
        lastRecorded = renderRecorded;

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

            // The recorded output gets the same fades as what is heard.
            if (recordBlock)
            {
                for (int ch = 0; ch < getRecordOutputChannels(); ++ch)
                {
                    float* d = recordOut.getWritePointer (ch, pos);
                    for (int i = 0; i < len; ++i)
                    {
                        const double t = (jumpPos + i + 1) * inv;
                        const double g = jump == Jump::hold ? 0.0
                                       : 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (jump == Jump::fadeIn ? t : 1.0 - t));
                        d[i] *= static_cast<float> (g);
                    }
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

    if (recordBlock)
    {
        std::array<const float*, sf2::Recorder::micChannels> mic {};
        std::array<const float*, sf2::Engine::maxOutputs> out {};
        for (int c = 0; c < sf2::Recorder::micChannels; ++c)
            mic[static_cast<std::size_t> (c)] = recordMic.getReadPointer (c);
        const int outs = getRecordOutputChannels();
        for (int c = 0; c < outs; ++c)
            out[static_cast<std::size_t> (c)] = recordOut.getReadPointer (c);
        recorder.push (mic.data(), out.data(), outs, total);
    }
}

int SF2AudioProcessor::getRecordOutputChannels() const noexcept
{
    return juce::jlimit (1, juce::jmin (static_cast<int> (sf2::Engine::maxOutputs), sf2::Recorder::maxOutputChannels),
                         standaloneLayout.size());
}

void SF2AudioProcessor::render (juce::AudioBuffer<float>& buffer, int start, int length,
                                const sf2::EngineParams& params) noexcept
{
    const int numIn  = getTotalNumInputChannels();
    const int channels = buffer.getNumChannels();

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

    engine.process (ins.data(), usedIn, outs.data(), numOut, length, params);

    for (int ch = numOut; ch < channels; ++ch)
        buffer.clear (ch, start, length);
}

bool SF2AudioProcessor::isMixChannel (int ch) const noexcept
{
    return ! isStandalone() || ! blockMap.isDirectChannel (ch);
}

//==============================================================================
sf2::RoutingSettings SF2AudioProcessor::getStandaloneRouting() const noexcept
{
    sf2::RoutingSettings s;
    s.mainFirst    = routeMainFirst.load (std::memory_order_relaxed);
    s.mainChannels = juce::jlimit (1, sf2::Engine::maxOutputs, standaloneLayout.size());
    s.directOn     = routeDirectOn.load (std::memory_order_relaxed);
    s.directFirst  = routeDirectFirst.load (std::memory_order_relaxed);
    return s;
}

sf2::RoutingSettings SF2AudioProcessor::getStandaloneDeviceRouting() const noexcept
{
    auto s = getStandaloneRouting();
    s.mainFirst   += routeMainOffset.load (std::memory_order_relaxed);
    s.directFirst += routeDirectOffset.load (std::memory_order_relaxed);
    return s;
}

void SF2AudioProcessor::setStandaloneDeviceOffsets (int mainOffset, int directOffset) noexcept
{
    routeMainOffset.store (juce::jmax (0, mainOffset));
    routeDirectOffset.store (juce::jmax (0, directOffset));
}

void SF2AudioProcessor::setStandaloneDirectDevice (const juce::String& name)
{
    if (name == directDevice)
        return;
    directDevice = name;
    routingChanged();
}

void SF2AudioProcessor::setStandaloneDevices (const juce::String& input, const juce::String& main, bool notify)
{
    if (input == inputDevice && main == mainDevice)
        return;
    inputDevice = input;
    mainDevice = main;
    if (notify)
        routingChanged();
}

void SF2AudioProcessor::setStandaloneMainFirst (int deviceOutput)
{
    mainFirstKnown = true;
    routeMainFirst.store (juce::jmax (0, deviceOutput));
    routingChanged();
}

void SF2AudioProcessor::setStandaloneDirectOuts (bool on, int firstDeviceOutput)
{
    routeDirectFirst.store (juce::jmax (0, firstDeviceOutput));
    routeDirectOn.store (on);
    routingChanged();
}

sf2::DirectSignal SF2AudioProcessor::getStandaloneDirectSignal() const noexcept
{
    return static_cast<sf2::DirectSignal> (routeDirectSignal.load (std::memory_order_relaxed));
}

void SF2AudioProcessor::setStandaloneDirectSignal (sf2::DirectSignal signal)
{
    routeDirectSignal.store (juce::jlimit (0, 2, static_cast<int> (signal)));
    routingChanged();
}

void SF2AudioProcessor::setStandaloneActiveOutputs (const std::vector<int>& deviceOutputs)
{
    if (deviceOutputs == getStandaloneActiveOutputs())
        return;

    // Holds the callback lock, so no block sees half a list.
    suspendProcessing (true);
    numActiveOutputs = juce::jmin (static_cast<int> (deviceOutputs.size()), static_cast<int> (activeOutputs.size()));
    for (int i = 0; i < numActiveOutputs; ++i)
        activeOutputs[static_cast<std::size_t> (i)] = deviceOutputs[static_cast<std::size_t> (i)];
    suspendProcessing (false);
}

std::vector<int> SF2AudioProcessor::getStandaloneActiveOutputs() const
{
    return { activeOutputs.begin(), activeOutputs.begin() + numActiveOutputs };
}

sf2::RoutingMap SF2AudioProcessor::getStandaloneRoutingMap() const
{
    return sf2::mapRouting (getStandaloneDeviceRouting(), activeOutputs.data(), numActiveOutputs);
}

int SF2AudioProcessor::getDeviceOutputs() const
{
    if (! isStandalone())
        return getTotalNumOutputChannels();
    return numActiveOutputs > 0 ? getStandaloneRoutingMap().mainOpen : getTotalNumOutputChannels();
}

void SF2AudioProcessor::resolveStandaloneRouting (int firstOpenOutput)
{
    const int mainFirst = juce::jmax (0, firstOpenOutput);
    routeMainFirst.store (mainFirst);
    mainFirstKnown = true;

    // v1.5 kept the direct outs relative to the main output: 0 = straight after it, n = SF2's
    // output n + 1. Pin them where they were last heard.
    if (legacyDirectOuts >= 0)
    {
        const int span = getStandaloneRouting().mainSpan();
        routeDirectFirst.store (mainFirst + (legacyDirectOuts == 0 ? span : legacyDirectOuts));
        routeDirectOn.store (true);
    }
    legacyDirectOuts = -2;
    routingChanged();
}

float SF2AudioProcessor::takeDirectOutPeak (int index) noexcept
{
    if (index < 0 || index >= sf2::DirectOuts::numChannels)
        return 0.0f;
    return directPeak[static_cast<std::size_t> (index)].exchange (0.0f, std::memory_order_relaxed);
}

void SF2AudioProcessor::routingChanged()
{
    if (onStandaloneRoutingChanged)
        onStandaloneRoutingChanged();
}

void SF2AudioProcessor::processStandalone (juce::AudioBuffer<float>& buffer, int begin, int length, int numIn, int numOut,
                                           const sf2::EngineParams& params) noexcept
{
    // Decode to the chosen layout, then route it to the device's outputs (sf2/OutputRouting.h):
    // mono goes to every output of the main window, other layouts channel by channel (a layout
    // wider than what is open loses its extra channels). The mic direct outs keep their four
    // outputs; a main channel that wants one of them stays silent.
    const int formatChannels = juce::jmin (standaloneLayout.size(), standaloneScratch.getNumChannels());
    const int chunk = juce::jmax (1, standaloneScratch.getNumSamples());
    if (playBlock)
        numIn = 4;   // the take's four channels stand in for the device's inputs
    const int latency = wantedLatency.load (std::memory_order_relaxed);
    auto settings = getStandaloneDeviceRouting();
    settings.mainChannels = juce::jmax (1, formatChannels);

    if (numActiveOutputs == numOut)
    {
        blockMap = sf2::mapRouting (settings, activeOutputs.data(), numActiveOutputs);
    }
    else
    {
        // The device has just changed and the app hasn't passed in its outputs yet: play the main
        // output from the first open one and hold the direct outs back for now.
        std::array<int, sf2::maxRoutedOutputs> guess {};
        const int n = juce::jmin (numOut, sf2::maxRoutedOutputs);
        for (int i = 0; i < n; ++i)
            guess[static_cast<std::size_t> (i)] = settings.mainFirst + i;
        settings.directOn = false;
        blockMap = sf2::mapRouting (settings, guess.data(), n);
    }

    const bool mono = formatChannels == 1;
    const auto directMatrix = sf2::DirectOuts::signalMatrix (getStandaloneDirectSignal(), params);
    const auto recordMatrix = sf2::DirectOuts::signalMatrix (getRecordMicSignal(), params);

    std::array<const float*, 4> ins {};
    std::array<float*, sf2::Engine::maxOutputs> outs {};
    std::array<float*, sf2::DirectOuts::numChannels> directs {};

    for (int start = begin; start < begin + length; start += chunk)
    {
        const int len = juce::jmin (chunk, begin + length - start);
        for (int c = 0; c < numIn && c < 4; ++c)
            ins[static_cast<std::size_t> (c)] = playBlock ? playIn.getReadPointer (c, start) : buffer.getReadPointer (c, start);
        for (int c = 0; c < formatChannels; ++c)
            outs[static_cast<std::size_t> (c)] = standaloneScratch.getWritePointer (c);

        directOuts.write (ins.data(), juce::jmin (numIn, 4), len);
        recordTap.write (ins.data(), juce::jmin (numIn, 4), len);
        engine.process (ins.data(), juce::jmin (numIn, 4), outs.data(), formatChannels, len, params);

        if (playBlock)
            playReference (start, len, formatChannels, latency);

        if (recordBlock)
        {
            // The recorder's copy of this piece: the decoded output (before routing, so channels
            // that have no device output are still recorded) and the delayed mic channels.
            for (int c = 0; c < formatChannels && c < recordOut.getNumChannels(); ++c)
                recordOut.copyFrom (c, start, standaloneScratch, c, 0, len);
            std::array<float*, sf2::Recorder::micChannels> mic {};
            for (int c = 0; c < sf2::Recorder::micChannels; ++c)
                mic[static_cast<std::size_t> (c)] = recordMic.getWritePointer (c, start);
            recordTap.read (mic.data(), sf2::Recorder::micChannels, len, latency, recordMatrix);
        }

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            buffer.clear (ch, start, len);

        for (int k = 0; k < sf2::RoutingSettings::mainWindow; ++k)
        {
            const int ch = blockMap.main[static_cast<std::size_t> (k)];
            const int src = mono ? 0 : k;
            if (ch >= 0 && ch < numOut && src < formatChannels)
                buffer.copyFrom (ch, start, standaloneScratch, src, 0, len);
        }

        if (settings.directOn)
        {
            for (int c = 0; c < sf2::DirectOuts::numChannels; ++c)
            {
                const int ch = blockMap.direct[static_cast<std::size_t> (c)];
                directs[static_cast<std::size_t> (c)] = ch >= 0 && ch < numOut ? buffer.getWritePointer (ch, start) : nullptr;
            }
            directOuts.read (directs.data(), sf2::DirectOuts::numChannels, len, latency, directMatrix);

            for (int c = 0; c < sf2::DirectOuts::numChannels; ++c)
                if (const float* d = directs[static_cast<std::size_t> (c)])
                {
                    float peak = 0.0f;
                    for (int i = 0; i < len; ++i)
                        peak = juce::jmax (peak, std::abs (d[i]));
                    auto& meter = directPeak[static_cast<std::size_t> (c)];
                    if (peak > meter.load (std::memory_order_relaxed))
                        meter.store (peak, std::memory_order_relaxed);
                }
        }
    }
}

void SF2AudioProcessor::playReference (int start, int len, int formatChannels, int latency) noexcept
{
    // The output file goes through a delay as long as the engine's latency, so it lines up with
    // the decode of the mic file (which the recorder delayed by the same amount). The ring is kept
    // filled whichever is heard, so switching lines up at once.
    const int size = refRing.getNumSamples();
    const int refs = juce::jmin (player.getReferenceChannels(), refRing.getNumChannels());
    if (refs <= 0 || size <= len)
        return;

    for (int c = 0; c < refs; ++c)
    {
        const int first = juce::jmin (len, size - refRingPos);
        refRing.copyFrom (c, refRingPos, playRef, c, start, first);
        if (first < len)
            refRing.copyFrom (c, 0, playRef, c, start + first, len - first);
    }

    if (renderRecorded)
    {
        const int delay = juce::jlimit (0, size - len, latency);
        const int from = (refRingPos - delay + size) % size;
        for (int c = 0; c < formatChannels; ++c)
        {
            if (c >= refs)
            {
                standaloneScratch.clear (c, 0, len);
                continue;
            }
            const int first = juce::jmin (len, size - from);
            standaloneScratch.copyFrom (c, 0, refRing, c, from, first);
            if (first < len)
                standaloneScratch.copyFrom (c, first, refRing, c, 0, len - first);
        }
    }
    refRingPos = (refRingPos + len) % size;
}

sf2::TakeSetup SF2AudioProcessor::getTakeSetup (sf2::DirectSignal signal) const
{
    sf2::TakeSetup t;
    t.signal = static_cast<int> (signal);
    for (const auto& id : sf2::presets::setupParameterIds())
        if (auto* v = apvts.getRawParameterValue (id))
            t.values.emplace_back (id, v->load());
    return t;
}

void SF2AudioProcessor::setListenAsRecorded (bool shouldPlayRecording)
{
    if (shouldPlayRecording == listenRecorded.load())
        return;
    beginParameterJump();   // the flag first, so the change happens inside the fade
    listenRecorded.store (shouldPlayRecording, std::memory_order_relaxed);
}

void SF2AudioProcessor::applyTakeSetup (const sf2::TakeInfo& take)
{
    const auto& ids = sf2::presets::setupParameterIds();
    if (liveMicSetup.empty())
        for (const auto& id : ids)
            liveMicSetup.push_back (apvts.getRawParameterValue (id)->load());

    auto setParam = [this] (const juce::String& id, float value)
    {
        if (auto* rp = apvts.getParameter (id))
            rp->setValueNotifyingHost (rp->convertTo0to1 (value));
    };

    beginParameterJump();
    if (take.setup.has_value())
        for (const auto& [id, value] : take.setup->values)
            if (ids.contains (id))
                setParam (id, value);

    // What the file carries decides the input format (a B-format mic file was converted before
    // mounting and rotation, so the saved mounting still applies).
    switch (take.format)
    {
        case sf2::TakeFormat::aFormat: setParam (sf2::params::inputFormat, static_cast<float> (sf2::InputFormat::AFormat)); break;
        case sf2::TakeFormat::fuMa:    setParam (sf2::params::inputFormat, static_cast<float> (sf2::InputFormat::FuMa)); break;
        case sf2::TakeFormat::ambiX:   setParam (sf2::params::inputFormat, static_cast<float> (sf2::InputFormat::AmbiX)); break;
        case sf2::TakeFormat::unknown: break;
    }
}

float SF2AudioProcessor::getLiveMicSetupValue (const juce::String& paramId) const
{
    const int index = sf2::presets::setupParameterIds().indexOf (paramId);
    if (index >= 0 && index < static_cast<int> (liveMicSetup.size()))
        return liveMicSetup[static_cast<std::size_t> (index)];
    auto* v = apvts.getRawParameterValue (paramId);
    return v != nullptr ? v->load() : 0.0f;
}

void SF2AudioProcessor::restoreLiveMicSetup()
{
    if (liveMicSetup.empty())
        return;
    const auto& ids = sf2::presets::setupParameterIds();
    beginParameterJump();
    for (int i = 0; i < ids.size() && i < static_cast<int> (liveMicSetup.size()); ++i)
        if (auto* rp = apvts.getParameter (ids[i]))
            rp->setValueNotifyingHost (rp->convertTo0to1 (liveMicSetup[static_cast<std::size_t> (i)]));
    liveMicSetup.clear();
}

void SF2AudioProcessor::timerCallback()
{
    // Standalone: a format wider than the audio device can't be heard (and greys out the stereo
    // controls), so fall back to stereo, or mono on a one-output device.
    if (isStandalone() && prepared)
    {
        const int outs = getDeviceOutputs();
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

    // While a take's mic setup is on the controls, save the live one: that's the rig.
    if (! liveMicSetup.empty())
    {
        const auto& ids = sf2::presets::setupParameterIds();
        for (auto child : state)
        {
            const int index = ids.indexOf (child.getProperty ("id").toString());
            if (index >= 0 && index < static_cast<int> (liveMicSetup.size()))
                child.setProperty ("value", liveMicSetup[static_cast<std::size_t> (index)], nullptr);
        }
    }
    state.setProperty ("sofaFile", sofaFile.getFullPathName(), nullptr);
    if (isStandalone())
    {
        state.setProperty ("standaloneOutput", getStandaloneOutput(), nullptr);
        if (! mainFirstKnown && legacyDirectOuts >= 0)
        {
            state.setProperty ("standaloneDirectOuts", legacyDirectOuts, nullptr);   // not resolved yet: keep it
        }
        else
        {
            if (mainFirstKnown)
                state.setProperty ("routeMainFirst", routeMainFirst.load(), nullptr);
            state.setProperty ("directOutsOn", routeDirectOn.load(), nullptr);
            state.setProperty ("directOutsFirst", routeDirectFirst.load(), nullptr);
            state.setProperty ("directOutsSignal", routeDirectSignal.load(), nullptr);
        }
        state.setProperty ("directOutsDevice", directDevice, nullptr);
        state.setProperty ("inputDevice", inputDevice, nullptr);
        state.setProperty ("mainDevice", mainDevice, nullptr);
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
    // Standalone routing. States from before v1.5 have none and leave the current one alone; v1.5
    // kept the direct outs relative to the main output, resolved once the device is known.
    juce::NamedValueSet routing;
    for (auto id : { "routeMainFirst", "directOutsOn", "directOutsFirst", "directOutsSignal", "standaloneDirectOuts",
                     "directOutsDevice", "inputDevice", "mainDevice" })
    {
        if (state.hasProperty (id))
            routing.set (id, state.getProperty (id));
        state.removeProperty (id, nullptr);
    }
    apvts.replaceState (state);
    if (savedOutput >= 0)
        setStandaloneOutput (savedOutput);
    if (isStandalone() && ! routing.isEmpty())
    {
        if (routing.contains ("directOutsDevice"))
        {
            directDevice = routing["directOutsDevice"].toString();
            inputDevice  = routing["inputDevice"].toString();
            mainDevice   = routing["mainDevice"].toString();
        }
        if (routing.contains ("routeMainFirst"))
        {
            routeMainFirst.store (juce::jmax (0, static_cast<int> (routing["routeMainFirst"])));
            mainFirstKnown = true;
        }
        if (routing.contains ("directOutsFirst"))
        {
            routeDirectOn.store (static_cast<bool> (routing["directOutsOn"]));
            routeDirectFirst.store (juce::jmax (0, static_cast<int> (routing["directOutsFirst"])));
            routeDirectSignal.store (juce::jlimit (0, 2, static_cast<int> (routing["directOutsSignal"])));
        }
        else if (routing.contains ("standaloneDirectOuts"))
        {
            legacyDirectOuts = routing["standaloneDirectOuts"];
            routeDirectOn.store (false);
            if (legacyDirectOuts >= 0)
                mainFirstKnown = false;   // pinned once the app knows where the main output starts
        }
        routingChanged();
    }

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
