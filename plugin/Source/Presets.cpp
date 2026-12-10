#include "Presets.h"
#include "Parameters.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sf2::presets
{
namespace
{
    namespace p = sf2::params;

    struct Change { const char* id; float value; };
    struct Factory { const char* name; std::vector<Change> changes; };

    // Changes from the defaults. Stereo type: 0 Coincident, 1 Spaced AB, 2 ORTF, 3 NOS, 4 DIN, 5 Binaural.
    const std::vector<Factory>& factory()
    {
        static const std::vector<Factory> list {
            { "Default",                    {} },
            { "Blumlein (figure-8, 90\xc2\xb0)", { { p::pattern, 1.0f }, { p::stereoAngle, 90.0f } } },
            { "Wide XY (supercardioid, 120\xc2\xb0)", { { p::pattern, 0.63f }, { p::stereoAngle, 120.0f } } },
            { "Close XY (hypercardioid, 100\xc2\xb0)", { { p::pattern, 0.75f }, { p::stereoAngle, 100.0f } } },
            { "ORTF",                       { { p::stereoType, 2.0f } } },
            { "NOS",                        { { p::stereoType, 3.0f } } },
            { "DIN",                        { { p::stereoType, 4.0f } } },
            { "Spaced AB 40 cm",            { { p::stereoType, 1.0f }, { p::abSpacing, 40.0f } } },
            { "Spaced AB 60 cm",            { { p::stereoType, 1.0f }, { p::abSpacing, 60.0f } } },
            { "Binaural (headphones)",      { { p::stereoType, 5.0f } } },
            { "Outdoors (HPF 80 Hz, limiter)", { { p::windHighPass, 80.0f }, { p::limiterOn, 1.0f } } },
            { "Mono shotgun",               { { p::shotgun, 1.0f }, { p::shotgunFocus, 70.0f }, { p::pattern, 0.75f } } },
        };
        return list;
    }

    bool nearlyEqual (float a, float b, const juce::RangedAudioParameter& param)
    {
        const auto& range = param.getNormalisableRange();
        const float tolerance = juce::jmax (1.0e-4f, 1.0e-4f * (range.end - range.start));
        return std::abs (a - b) <= tolerance;
    }

    juce::String safeFileName (const juce::String& name)
    {
        return juce::File::createLegalFileName (name.trim()).substring (0, 120);
    }

    /** Reads <PARAM id value> children into a map, from either an SF2 preset section or a
        plug-in state (the same layout). */
    juce::NamedValueSet readParams (const juce::XmlElement& parent)
    {
        juce::NamedValueSet values;
        for (auto* e : parent.getChildWithTagNameIterator ("PARAM"))
            if (e->hasAttribute ("id") && e->hasAttribute ("value"))
                values.set (e->getStringAttribute ("id"), e->getDoubleAttribute ("value"));
        return values;
    }
} // namespace

//==============================================================================
const juce::StringArray& soundParameterIds()
{
    static const juce::StringArray ids { p::yaw, p::pitch, p::roll, p::pattern, p::stereoAngle, p::stereoType,
                                         p::abSpacing, p::windHighPass, p::spacingCorrection, p::gain, p::lfeCutoff,
                                         p::shotgun, p::shotgunFocus, p::limiterOn, p::limiterCeiling, p::limiterRelease };
    return ids;
}

const juce::StringArray& setupParameterIds()
{
    static const juce::StringArray ids = []
    {
        juce::StringArray s { p::inputFormat, p::micModel, p::orientation };
        for (int c = 1; c <= 4; ++c)
            s.addArray ({ p::capsuleTrim (c), p::capsuleInvert (c) });
        return s;
    }();
    return ids;
}

//==============================================================================
Manager::Manager (juce::AudioProcessorValueTreeState& state, std::function<void()> onSwitch)
    : apvts (state), beginSwitch (std::move (onSwitch))
{
    // Before any state is loaded both slots are the defaults, and the default preset.
    for (auto& s : slots)
    {
        s.values = defaults (soundParameterIds());
        s.presetName = getFactoryNames()[0];
        s.reference = s.values;
    }
}

juce::StringArray Manager::getFactoryNames()
{
    juce::StringArray names;
    for (const auto& f : factory())
        names.add (juce::String (juce::CharPointer_UTF8 (f.name)));
    return names;
}

Values Manager::defaults (const juce::StringArray& ids) const
{
    Values v;
    v.reserve (static_cast<std::size_t> (ids.size()));
    for (const auto& id : ids)
    {
        auto* param = apvts.getParameter (id);
        v.push_back (param != nullptr ? param->convertFrom0to1 (param->getDefaultValue()) : 0.0f);
    }
    return v;
}

Values Manager::factoryValues (int index) const
{
    const auto& ids = soundParameterIds();
    auto v = defaults (ids);
    if (index >= 0 && index < static_cast<int> (factory().size()))
        for (const auto& c : factory()[static_cast<std::size_t> (index)].changes)
        {
            const int i = ids.indexOf (c.id);
            if (i >= 0)
                v[static_cast<std::size_t> (i)] = c.value;
        }
    return v;
}

Values Manager::capture (const juce::StringArray& ids) const
{
    Values v;
    v.reserve (static_cast<std::size_t> (ids.size()));
    for (const auto& id : ids)
    {
        auto* param = apvts.getParameter (id);
        v.push_back (param != nullptr ? param->convertFrom0to1 (param->getValue()) : 0.0f);
    }
    return v;
}

void Manager::apply (const juce::StringArray& ids, const Values& values)
{
    for (int i = 0; i < ids.size() && i < static_cast<int> (values.size()); ++i)
    {
        auto* param = apvts.getParameter (ids[i]);
        if (param == nullptr)
            continue;
        const float target = param->convertTo0to1 (values[static_cast<std::size_t> (i)]);
        if (std::abs (target - param->getValue()) < 1.0e-6f)
            continue;
        param->beginChangeGesture();
        param->setValueNotifyingHost (target);
        param->endChangeGesture();
    }
}

void Manager::applySound (const Values& values)
{
    if (values == capture (soundParameterIds()))
        return;
    if (beginSwitch)
        beginSwitch();
    apply (soundParameterIds(), values);
}

//==============================================================================
juce::File Manager::getUserFolder()
{
   #if JUCE_MAC
    auto folder = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                      .getChildFile ("Library/Audio/Presets/SF2/SF2");
   #else
    auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                      .getChildFile ("SF2/Presets");
   #endif
    folder.createDirectory();
    return folder;
}

const std::vector<Manager::Entry>& Manager::refresh()
{
    entries.clear();
    const auto names = getFactoryNames();
    for (int i = 0; i < names.size(); ++i)
        entries.push_back ({ names[i], {}, i });

    auto files = getUserFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + fileSuffix);
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
    {
        return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension()) < 0;
    });
    for (const auto& f : files)
        entries.push_back ({ f.getFileNameWithoutExtension(), f, -1 });
    return entries;
}

bool Manager::load (const Entry& entry)
{
    if (entry.isFactory())
    {
        auto& slot = slots[static_cast<std::size_t> (active)];
        const auto values = factoryValues (entry.factoryIndex);
        applySound (values);
        slot.presetName = entry.name;
        slot.presetFile = juce::File();
        slot.reference = values;
        sendChangeMessage();
        return true;
    }
    juce::String error;
    return loadFile (entry.file, error);
}

bool Manager::loadFile (const juce::File& file, juce::String& error)
{
    std::unique_ptr<juce::XmlElement> xml;
    {
        juce::MemoryBlock data;
        if (! file.loadFileAsData (data) || data.isEmpty())
        {
            error = "Could not read " + file.getFileName() + ".";
            return false;
        }
        // v1.4's File > Save Preset As... wrote the plug-in state in JUCE's binary wrapping.
        xml = juce::AudioProcessor::getXmlFromBinary (data.getData(), static_cast<int> (data.getSize()));
        if (xml == nullptr)
            xml = juce::parseXML (data.toString());
    }

    const juce::XmlElement* sound = nullptr;
    const juce::XmlElement* setup = nullptr;
    if (xml != nullptr && xml->hasTagName ("SF2Preset"))
    {
        sound = xml->getChildByName ("Sound");
        setup = xml->getChildByName ("Setup");
    }
    else if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
    {
        sound = setup = xml.get();   // a whole plug-in state: every parameter in one list
    }

    if (sound == nullptr)
    {
        error = file.getFileName() + " is not an SF2 preset.";
        return false;
    }

    // Missing parameters (from older versions) take their defaults, so a preset always sounds
    // the same whatever was set before it.
    auto valuesFor = [this] (const juce::XmlElement& parent, const juce::StringArray& ids)
    {
        const auto saved = readParams (parent);
        auto v = defaults (ids);
        for (int i = 0; i < ids.size(); ++i)
            if (const auto* value = saved.getVarPointer (ids[i]))
                v[static_cast<std::size_t> (i)] = static_cast<float> (static_cast<double> (*value));
        return v;
    };

    const auto values = valuesFor (*sound, soundParameterIds());
    if (loadsSetup && setup != nullptr)
    {
        const auto setupValues = valuesFor (*setup, setupParameterIds());
        if (setupValues != capture (setupParameterIds()))
        {
            if (beginSwitch)
                beginSwitch();
            apply (setupParameterIds(), setupValues);
        }
    }
    applySound (values);

    auto& slot = slots[static_cast<std::size_t> (active)];
    slot.presetName = (xml->hasTagName ("SF2Preset") && xml->getStringAttribute ("name").isNotEmpty())
                          ? xml->getStringAttribute ("name") : file.getFileNameWithoutExtension();
    slot.presetFile = file.isAChildOf (getUserFolder()) ? file : juce::File();
    slot.reference = values;
    sendChangeMessage();
    return true;
}

void Manager::step (int direction)
{
    if (entries.empty())
        refresh();
    if (entries.empty())
        return;

    const auto& slot = slots[static_cast<std::size_t> (active)];
    int current = -1;
    for (int i = 0; i < static_cast<int> (entries.size()); ++i)
    {
        const auto& e = entries[static_cast<std::size_t> (i)];
        if (slot.presetFile != juce::File() ? e.file == slot.presetFile : (e.isFactory() && e.name == slot.presetName))
            current = i;
    }

    const int n = static_cast<int> (entries.size());
    const int next = current < 0 ? (direction > 0 ? 0 : n - 1) : (current + direction + n) % n;
    load (entries[static_cast<std::size_t> (next)]);
}

bool Manager::writeFile (const juce::File& file, const juce::String& name, juce::String& error) const
{
    juce::XmlElement root ("SF2Preset");
    root.setAttribute ("name", name);
    root.setAttribute ("formatVersion", 1);
    root.setAttribute ("savedBy", "SF2 " JucePlugin_VersionString);

    auto addSection = [this, &root] (const char* tag, const juce::StringArray& ids)
    {
        auto* section = root.createNewChildElement (tag);
        const auto values = capture (ids);
        for (int i = 0; i < ids.size(); ++i)
        {
            auto* e = section->createNewChildElement ("PARAM");
            e->setAttribute ("id", ids[i]);
            e->setAttribute ("value", values[static_cast<std::size_t> (i)]);
        }
    };
    addSection ("Sound", soundParameterIds());
    addSection ("Setup", setupParameterIds());

    if (! root.writeTo (file))
    {
        error = "Could not write " + file.getFullPathName() + ".";
        return false;
    }
    return true;
}

bool Manager::save()
{
    auto& slot = slots[static_cast<std::size_t> (active)];
    if (slot.presetFile == juce::File())
        return false;
    juce::String error;
    if (! writeFile (slot.presetFile, slot.presetName, error))
        return false;
    slot.reference = capture (soundParameterIds());
    sendChangeMessage();
    return true;
}

bool Manager::saveAs (const juce::String& name, juce::String& error)
{
    const auto fileName = safeFileName (name);
    if (fileName.isEmpty())
    {
        error = "Give the preset a name.";
        return false;
    }
    const auto file = getUserFolder().getChildFile (fileName + fileSuffix);
    if (! writeFile (file, name.trim(), error))
        return false;

    auto& slot = slots[static_cast<std::size_t> (active)];
    slot.presetName = name.trim();
    slot.presetFile = file;
    slot.reference = capture (soundParameterIds());
    refresh();
    sendChangeMessage();
    return true;
}

bool Manager::deleteCurrent()
{
    auto& slot = slots[static_cast<std::size_t> (active)];
    if (slot.presetFile == juce::File() || ! slot.presetFile.deleteFile())
        return false;
    for (auto& s : slots)
        if (s.presetFile == slot.presetFile)
        {
            s.presetFile = juce::File();
            s.reference.clear();
        }
    refresh();
    sendChangeMessage();
    return true;
}

juce::String Manager::getCurrentName() const
{
    return slots[static_cast<std::size_t> (active)].presetName;
}

bool Manager::isCurrentUserPreset() const
{
    return slots[static_cast<std::size_t> (active)].presetFile != juce::File();
}

bool Manager::isModified() const
{
    const auto& slot = slots[static_cast<std::size_t> (active)];
    if (slot.reference.empty())
        return false;
    const auto& ids = soundParameterIds();
    const auto now = capture (ids);
    for (int i = 0; i < ids.size() && i < static_cast<int> (slot.reference.size()); ++i)
        if (auto* param = apvts.getParameter (ids[i]))
            if (! nearlyEqual (now[static_cast<std::size_t> (i)], slot.reference[static_cast<std::size_t> (i)], *param))
                return true;
    return false;
}

//==============================================================================
void Manager::selectSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    if (slot == active)
        return;
    slots[static_cast<std::size_t> (active)].values = capture (soundParameterIds());
    active = slot;
    applySound (slots[static_cast<std::size_t> (active)].values);
    sendChangeMessage();
}

void Manager::copyActiveToOther()
{
    auto& from = slots[static_cast<std::size_t> (active)];
    from.values = capture (soundParameterIds());
    slots[static_cast<std::size_t> (1 - active)] = from;
    sendChangeMessage();
}

//==============================================================================
void Manager::writeState (juce::ValueTree& state) const
{
    juce::ValueTree ab ("AB");
    ab.setProperty ("active", active, nullptr);
    ab.setProperty ("loadsSetup", loadsSetup, nullptr);
    const auto& ids = soundParameterIds();
    for (int s = 0; s < 2; ++s)
    {
        const auto& slot = slots[static_cast<std::size_t> (s)];
        const auto values = s == active ? capture (ids) : slot.values;
        juce::ValueTree t ("SLOT");
        t.setProperty ("presetName", slot.presetName, nullptr);
        if (slot.presetFile != juce::File())
            t.setProperty ("presetFile", slot.presetFile.getFullPathName(), nullptr);
        for (int i = 0; i < ids.size() && i < static_cast<int> (values.size()); ++i)
            t.setProperty (ids[i], values[static_cast<std::size_t> (i)], nullptr);
        if (! slot.reference.empty())
        {
            juce::ValueTree ref ("REFERENCE");
            for (int i = 0; i < ids.size() && i < static_cast<int> (slot.reference.size()); ++i)
                ref.setProperty (ids[i], slot.reference[static_cast<std::size_t> (i)], nullptr);
            t.appendChild (ref, nullptr);
        }
        ab.appendChild (t, nullptr);
    }
    state.appendChild (ab, nullptr);
}

void Manager::readState (const juce::ValueTree& state)
{
    const auto& ids = soundParameterIds();
    const auto ab = state.getChildWithName ("AB");
    const auto live = capture (ids);

    if (! ab.isValid() || ab.getNumChildren() < 2)
    {
        // A session from before A/B: both slots are what was saved, with no preset name.
        active = 0;
        for (auto& s : slots)
            s = Slot { live, {}, {}, {} };
        sendChangeMessage();
        return;
    }

    active = juce::jlimit (0, 1, static_cast<int> (ab.getProperty ("active", 0)));
    loadsSetup = ab.getProperty ("loadsSetup", false);
    for (int s = 0; s < 2; ++s)
    {
        const auto t = ab.getChild (s);
        auto& slot = slots[static_cast<std::size_t> (s)];
        slot.presetName = t.getProperty ("presetName").toString();
        const auto path = t.getProperty ("presetFile").toString();
        slot.presetFile = juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();

        // The active slot is the parameters themselves (the host may have automated them since).
        slot.values = defaults (ids);
        for (int i = 0; i < ids.size(); ++i)
            if (t.hasProperty (ids[i]))
                slot.values[static_cast<std::size_t> (i)] = static_cast<float> (static_cast<double> (t.getProperty (ids[i])));
        if (s == active)
            slot.values = live;

        slot.reference.clear();
        const auto ref = t.getChildWithName ("REFERENCE");
        if (ref.isValid())
        {
            slot.reference = defaults (ids);
            for (int i = 0; i < ids.size(); ++i)
                if (ref.hasProperty (ids[i]))
                    slot.reference[static_cast<std::size_t> (i)] = static_cast<float> (static_cast<double> (ref.getProperty (ids[i])));
        }
    }
    sendChangeMessage();
}

} // namespace sf2::presets
