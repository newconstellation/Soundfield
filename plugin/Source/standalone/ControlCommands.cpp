#include "ControlCommands.h"

#include "../Parameters.h"
#include "../PluginProcessor.h"

#include <cmath>

namespace sf2app::control
{
namespace
{
    enum Id : juce::CommandID
    {
        rotateLeft = firstCommand, rotateRight, rotateReset,
        tiltDown, tiltUp, tiltReset,
        tumbleLeft, tumbleRight, tumbleReset,
        patternTowardsOmni, patternTowardsFigure8, patternNextNamed,
        angleNarrower, angleWider, angleReset,
        gainDown, gainUp, gainReset,
        hpfDown, hpfUp, hpfOff,
        stereoTypePrevious, stereoTypeNext,
        mountUpright, mountInverted, mountEndFire,
        nextInputFormat, nextOutputFormat, toggleLiveMode, toggleLimiter, nextMicModel,
        limiterCeilingDown, limiterCeilingUp,
        patternOmni, patternWideCardioid, patternCardioid, patternSupercardioid, patternHypercardioid, patternFigure8,
        abToggle, abRecallA, abRecallB, abCopy, presetPrevious, presetNext,
        endOfCommands
    };

    // The limiter is added by its own change; until then its command is disabled.
    constexpr const char* limiterParamId = "limiterOn";
    constexpr const char* limiterCeilingId = "limiterCeiling";

    // Named first-order patterns, by figure-8 share (as in Parameters.cpp).
    constexpr float namedPatterns[] = { 0.0f, 0.3f, 0.5f, 0.63f, 0.75f, 1.0f };

    struct Def
    {
        const char* name;
        const char* description;
        int key;          // character, or a juce::KeyPress key code
        int modifiers;
    };

    constexpr int ctrlAlt    = juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::altModifier;
    constexpr int ctrlAltCmd = ctrlAlt | juce::ModifierKeys::commandModifier;

    Def definition (juce::CommandID id)
    {
        switch (id)
        {
            case rotateLeft:            return { "Rotate Left",              "Turn the scene left (yaw)",                   'q', ctrlAlt };
            case rotateRight:           return { "Rotate Right",             "Turn the scene right (yaw)",                  'w', ctrlAlt };
            case rotateReset:           return { "Reset Rotate",             "Rotate back to 0",                            'e', ctrlAlt };
            case tiltDown:              return { "Tilt Down",                "Tilt the scene down (pitch)",                 'a', ctrlAlt };
            case tiltUp:                return { "Tilt Up",                  "Tilt the scene up (pitch)",                   's', ctrlAlt };
            case tiltReset:             return { "Reset Tilt",               "Tilt back to 0",                              'd', ctrlAlt };
            case tumbleLeft:            return { "Tumble Left",              "Roll the scene left",                         'z', ctrlAlt };
            case tumbleRight:           return { "Tumble Right",             "Roll the scene right",                        'x', ctrlAlt };
            case tumbleReset:           return { "Reset Tumble",             "Tumble back to 0",                            'c', ctrlAlt };
            case patternTowardsOmni:    return { "Pattern Towards Omni",     "Widen the virtual mics' pickup",              'r', ctrlAlt };
            case patternTowardsFigure8: return { "Pattern Towards Figure-8", "Narrow the virtual mics' pickup",             't', ctrlAlt };
            case patternNextNamed:      return { "Next Named Pattern",       "Step through Omni to Figure-8",               'y', ctrlAlt };
            case angleNarrower:         return { "Narrower Stereo Angle",    "Close the angle between the virtual mics",   'f', ctrlAlt };
            case angleWider:            return { "Wider Stereo Angle",       "Open the angle between the virtual mics",    'g', ctrlAlt };
            case angleReset:            return { "Reset Stereo Angle",       "Stereo angle back to 90 degrees",             'h', ctrlAlt };
            case gainDown:              return { "Output Gain Down",         "0.5 dB quieter",                              'v', ctrlAlt };
            case gainUp:                return { "Output Gain Up",           "0.5 dB louder",                               'b', ctrlAlt };
            case gainReset:             return { "Reset Output Gain",        "Output gain back to 0 dB",                    'n', ctrlAlt };
            case hpfDown:               return { "HPF Down",                 "Lower the high-pass frequency",               'u', ctrlAlt };
            case hpfUp:                 return { "HPF Up",                   "Raise the high-pass frequency",               'i', ctrlAlt };
            case hpfOff:                return { "HPF Off",                  "Turn the high-pass filter off",               'o', ctrlAlt };
            case stereoTypePrevious:    return { "Previous Stereo Output",   "Coincident, AB, ORTF, NOS, DIN, Binaural",    'j', ctrlAlt };
            case stereoTypeNext:        return { "Next Stereo Output",       "Coincident, AB, ORTF, NOS, DIN, Binaural",    'k', ctrlAlt };
            case mountUpright:          return { "Mounting: Upright",        "Mic mounted upright",                         '1', ctrlAlt };
            case mountInverted:         return { "Mounting: Inverted",       "Mic hung upside down",                        '2', ctrlAlt };
            case mountEndFire:          return { "Mounting: End-fire",       "Mic pointing at the source",                  '3', ctrlAlt };
            case nextInputFormat:       return { "Next Input Format",        "A-format, B-format FuMa, B-format AmbiX",     '4', ctrlAlt };
            case nextOutputFormat:      return { "Next Output Format",       "Next format the output device can play",      '5', ctrlAlt };
            case toggleLiveMode:        return { "Live Mode",                "Switch between Studio and Live",              '6', ctrlAlt };
            case toggleLimiter:         return { "Output Limiter",           "Turn the output limiter on or off",           '7', ctrlAlt };
            case nextMicModel:          return { "Next Microphone",          "Step through the A-format mic models",        '8', ctrlAlt };
            case limiterCeilingDown:    return { "Limiter Ceiling Down",     "Lower the limiter's ceiling 0.5 dB",          'l', ctrlAlt };
            case limiterCeilingUp:      return { "Limiter Ceiling Up",       "Raise the limiter's ceiling 0.5 dB",          'p', ctrlAlt };
            case patternOmni:           return { "Omni",                     "Polar pattern preset",                        '1', ctrlAltCmd };
            case patternWideCardioid:   return { "Wide Cardioid",            "Polar pattern preset",                        '2', ctrlAltCmd };
            case patternCardioid:       return { "Cardioid",                 "Polar pattern preset",                        '3', ctrlAltCmd };
            case patternSupercardioid:  return { "Supercardioid",            "Polar pattern preset",                        '4', ctrlAltCmd };
            case patternHypercardioid:  return { "Hypercardioid",            "Polar pattern preset",                        '5', ctrlAltCmd };
            case patternFigure8:        return { "Figure-8",                 "Polar pattern preset",                        '6', ctrlAltCmd };
            case abToggle:              return { "Switch A/B",               "Swap between the A and B settings",           'm', ctrlAlt };
            case abRecallA:             return { "Recall A",                 "Listen to the A settings",                    'a', ctrlAltCmd };
            case abRecallB:             return { "Recall B",                 "Listen to the B settings",                    'b', ctrlAltCmd };
            case abCopy:                return { "Copy to Other Slot",       "Copy A to B, or B to A",                      'c', ctrlAltCmd };
            case presetPrevious:        return { "Previous Preset",          "Load the previous preset",                    '9', ctrlAlt };
            case presetNext:            return { "Next Preset",              "Load the next preset",                        '0', ctrlAlt };
            default:                    return { "", "", 0, 0 };
        }
    }

    //==============================================================================
    // A Stream Deck dial sends one keystroke per detent. Turned quickly, the keystrokes arrive
    // close together; after a few in a row the step grows, so a fast spin covers the range.
    float acceleration (juce::CommandID id)
    {
        static juce::CommandID lastId = 0;
        static juce::uint32 lastTime = 0;
        static int streak = 0;

        const auto now = juce::Time::getMillisecondCounter();
        streak = (id == lastId && now - lastTime < 120) ? streak + 1 : 0;
        lastId = id;
        lastTime = now;
        return streak >= 4 ? 5.0f : 1.0f;
    }

    juce::RangedAudioParameter* param (SF2AudioProcessor& p, const juce::String& id)
    {
        return p.apvts.getParameter (id);
    }

    float valueOf (juce::RangedAudioParameter& rp)
    {
        return rp.convertFrom0to1 (rp.getValue());
    }

    void set (juce::RangedAudioParameter& rp, float value)
    {
        rp.beginChangeGesture();
        rp.setValueNotifyingHost (rp.convertTo0to1 (value));
        rp.endChangeGesture();
    }

    bool setValue (SF2AudioProcessor& p, const char* id, float value)
    {
        if (auto* rp = param (p, id))
        {
            set (*rp, value);
            return true;
        }
        return false;
    }

    /** Adds step (scaled by acceleration) and clamps, or wraps round for angles that go all the way round. */
    bool nudge (SF2AudioProcessor& p, juce::CommandID id, const char* paramId, float step, bool wrap = false)
    {
        auto* rp = param (p, paramId);
        if (rp == nullptr)
            return false;

        const auto& range = rp->getNormalisableRange();
        float v = valueOf (*rp) + step * acceleration (id);
        if (wrap)
        {
            const float span = range.end - range.start;
            while (v > range.end)    v -= span;
            while (v < range.start)  v += span;
        }
        set (*rp, juce::jlimit (range.start, range.end, v));
        return true;
    }

    /** Steps a choice parameter, wrapping round. */
    bool cycle (SF2AudioProcessor& p, const char* paramId, int direction)
    {
        auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param (p, paramId));
        if (choice == nullptr)
            return false;
        const int n = choice->choices.size();
        set (*choice, static_cast<float> ((choice->getIndex() + direction + n) % n));
        return true;
    }

    bool toggle (SF2AudioProcessor& p, const char* paramId)
    {
        auto* rp = param (p, paramId);
        if (rp == nullptr)
            return false;
        set (*rp, rp->getValue() > 0.5f ? 0.0f : 1.0f);
        return true;
    }

    bool isOn (SF2AudioProcessor* p, const char* paramId)
    {
        if (p == nullptr)
            return false;
        auto* rp = param (*p, paramId);
        return rp != nullptr && rp->getValue() > 0.5f;
    }

    bool hpf (SF2AudioProcessor& p, juce::CommandID id, int direction)
    {
        // 0 is Off and the filter starts at 10 Hz, so the first step up from Off lands on 10 Hz.
        auto* rp = param (p, sf2::params::windHighPass);
        if (rp == nullptr)
            return false;
        const float v = valueOf (*rp);
        float next = v + static_cast<float> (direction) * 5.0f * acceleration (id);
        if (direction > 0 && v < 10.0f)  next = 10.0f;
        if (direction < 0 && next < 10.0f) next = 0.0f;
        set (*rp, juce::jlimit (0.0f, 200.0f, next));
        return true;
    }

    bool nextNamedPattern (SF2AudioProcessor& p)
    {
        auto* rp = param (p, sf2::params::pattern);
        if (rp == nullptr)
            return false;
        const float v = valueOf (*rp);
        for (auto named : namedPatterns)
            if (named > v + 0.005f)
            {
                set (*rp, named);
                return true;
            }
        set (*rp, namedPatterns[0]);
        return true;
    }

    bool nextOutput (SF2AudioProcessor& p)
    {
        if (! p.isStandalone())
            return false;
        const int n = SF2AudioProcessor::getStandaloneOutputNames().size();
        const int outs = p.getDeviceOutputs();
        const int current = p.getStandaloneOutput();
        for (int k = 1; k <= n; ++k)
        {
            const int i = (current + k) % n;
            if (SF2AudioProcessor::getStandaloneOutputChannels (i) <= outs)
            {
                p.setStandaloneOutput (i);
                return true;
            }
        }
        return false;
    }
} // namespace

//==============================================================================
juce::Array<juce::CommandID> allCommands()
{
    juce::Array<juce::CommandID> ids;
    for (juce::CommandID id = firstCommand; id < endOfCommands; ++id)
        ids.add (id);
    return ids;
}

bool isControlCommand (juce::CommandID id)
{
    return id >= firstCommand && id < endOfCommands;
}

void getInfo (juce::CommandID id, juce::ApplicationCommandInfo& info, SF2AudioProcessor* processor)
{
    const auto d = definition (id);
    info.setInfo (d.name, d.description, "Control", 0);
    info.addDefaultKeypress (d.key, juce::ModifierKeys (d.modifiers));

    const bool hasLimiter = processor != nullptr && processor->apvts.getParameter (limiterParamId) != nullptr;
    if (id == limiterCeilingDown || id == limiterCeilingUp)
    {
        info.setActive (processor != nullptr && processor->apvts.getParameter (limiterCeilingId) != nullptr);
    }
    else if (id == toggleLimiter)
    {
        info.setActive (hasLimiter);
        info.setTicked (isOn (processor, limiterParamId));
    }
    else if (id == toggleLiveMode)
    {
        info.setTicked (isOn (processor, sf2::params::liveMode));
    }
    else if (id == nextOutputFormat)
    {
        info.setActive (processor != nullptr && processor->isStandalone());
    }
    else if (processor != nullptr && (id == abRecallA || id == abRecallB))
    {
        info.setTicked (processor->presets.getActiveSlot() == (id == abRecallA ? 0 : 1));
    }
    else if (processor != nullptr && id == abCopy)
    {
        const int slot = processor->presets.getActiveSlot();
        info.shortName = "Copy " + sf2::presets::Manager::slotName (slot) + " to " + sf2::presets::Manager::slotName (1 - slot);
    }

    if (processor == nullptr)
        info.setActive (false);
}

bool perform (juce::CommandID id, SF2AudioProcessor& p)
{
    using namespace sf2::params;
    switch (id)
    {
        case rotateLeft:            return nudge (p, id, yaw, -1.0f, true);
        case rotateRight:           return nudge (p, id, yaw, 1.0f, true);
        case rotateReset:           return setValue (p, yaw, 0.0f);
        case tiltDown:              return nudge (p, id, pitch, -1.0f);
        case tiltUp:                return nudge (p, id, pitch, 1.0f);
        case tiltReset:             return setValue (p, pitch, 0.0f);
        case tumbleLeft:            return nudge (p, id, roll, -1.0f, true);
        case tumbleRight:           return nudge (p, id, roll, 1.0f, true);
        case tumbleReset:           return setValue (p, roll, 0.0f);
        case patternTowardsOmni:    return nudge (p, id, pattern, -0.01f);
        case patternTowardsFigure8: return nudge (p, id, pattern, 0.01f);
        case patternNextNamed:      return nextNamedPattern (p);
        case angleNarrower:         return nudge (p, id, stereoAngle, -1.0f);
        case angleWider:            return nudge (p, id, stereoAngle, 1.0f);
        case angleReset:            return setValue (p, stereoAngle, 90.0f);
        case gainDown:              return nudge (p, id, gain, -0.5f);
        case gainUp:                return nudge (p, id, gain, 0.5f);
        case gainReset:             return setValue (p, gain, 0.0f);
        case hpfDown:               return hpf (p, id, -1);
        case hpfUp:                 return hpf (p, id, 1);
        case hpfOff:                return setValue (p, windHighPass, 0.0f);
        case stereoTypePrevious:    return cycle (p, stereoType, -1);
        case stereoTypeNext:        return cycle (p, stereoType, 1);
        case mountUpright:          return setValue (p, orientation, 0.0f);
        case mountInverted:         return setValue (p, orientation, 1.0f);
        case mountEndFire:          return setValue (p, orientation, 2.0f);
        case nextInputFormat:       return cycle (p, inputFormat, 1);
        case nextOutputFormat:      return nextOutput (p);
        case toggleLiveMode:        return toggle (p, liveMode);
        case toggleLimiter:         return toggle (p, limiterParamId);
        case nextMicModel:          return cycle (p, micModel, 1);
        case limiterCeilingDown:    return nudge (p, id, limiterCeilingId, -0.5f);
        case limiterCeilingUp:      return nudge (p, id, limiterCeilingId, 0.5f);
        case patternOmni:
        case patternWideCardioid:
        case patternCardioid:
        case patternSupercardioid:
        case patternHypercardioid:
        case patternFigure8:        return setValue (p, pattern, namedPatterns[id - patternOmni]);
        case abToggle:              p.presets.toggleSlot(); return true;
        case abRecallA:             p.presets.selectSlot (0); return true;
        case abRecallB:             p.presets.selectSlot (1); return true;
        case abCopy:                p.presets.copyActiveToOther(); return true;
        case presetPrevious:        p.presets.step (-1); return true;
        case presetNext:            p.presets.step (1); return true;
        default:                    return false;
    }
}

juce::PopupMenu buildMenu (juce::ApplicationCommandManager& commands)
{
    auto group = [&commands] (std::initializer_list<juce::CommandID> ids)
    {
        juce::PopupMenu m;
        for (auto id : ids)
            m.addCommandItem (&commands, id);
        return m;
    };

    juce::PopupMenu m;
    m.addSubMenu ("Mounting", group ({ mountUpright, mountInverted, mountEndFire }));
    m.addCommandItem (&commands, nextInputFormat);
    m.addCommandItem (&commands, nextMicModel);
    m.addSeparator();
    m.addSubMenu ("Rotate", group ({ rotateLeft, rotateRight, rotateReset }));
    m.addSubMenu ("Tilt", group ({ tiltDown, tiltUp, tiltReset }));
    m.addSubMenu ("Tumble", group ({ tumbleLeft, tumbleRight, tumbleReset }));
    m.addSeparator();
    m.addSubMenu ("Polar Pattern", group ({ patternOmni, patternWideCardioid, patternCardioid, patternSupercardioid,
                                            patternHypercardioid, patternFigure8, patternNextNamed,
                                            patternTowardsOmni, patternTowardsFigure8 }));
    m.addSubMenu ("Stereo Angle", group ({ angleNarrower, angleWider, angleReset }));
    m.addSubMenu ("Stereo Output", group ({ stereoTypePrevious, stereoTypeNext }));
    m.addSubMenu ("Output Gain", group ({ gainDown, gainUp, gainReset }));
    m.addSubMenu ("HPF", group ({ hpfDown, hpfUp, hpfOff }));
    m.addSeparator();
    m.addSubMenu ("A/B Compare", group ({ abToggle, abRecallA, abRecallB, abCopy }));
    m.addSubMenu ("Presets", group ({ presetPrevious, presetNext }));
    m.addSeparator();
    m.addCommandItem (&commands, nextOutputFormat);
    m.addCommandItem (&commands, toggleLiveMode);
    m.addSubMenu ("Limiter", group ({ toggleLimiter, limiterCeilingDown, limiterCeilingUp }));
    return m;
}

} // namespace sf2app::control
