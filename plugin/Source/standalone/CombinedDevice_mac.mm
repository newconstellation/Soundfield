#include "CombinedDevice.h"

#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <unistd.h>

namespace sf2app::combined
{

namespace
{
AudioObjectID current = kAudioObjectUnknown;
juce::StringArray currentNames;

AudioObjectPropertyAddress address (AudioObjectPropertySelector selector,
                                    AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal)
{
    return { selector, scope, 0 };   // element 0: kAudioObjectPropertyElementMain
}

std::vector<AudioObjectID> allDevices()
{
    const auto addr = address (kAudioHardwarePropertyDevices);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize (kAudioObjectSystemObject, &addr, 0, nullptr, &size) != noErr)
        return {};
    std::vector<AudioObjectID> ids (size / sizeof (AudioObjectID));
    if (AudioObjectGetPropertyData (kAudioObjectSystemObject, &addr, 0, nullptr, &size, ids.data()) != noErr)
        return {};
    ids.resize (size / sizeof (AudioObjectID));
    return ids;
}

juce::String stringProperty (AudioObjectID id, AudioObjectPropertySelector selector)
{
    const auto addr = address (selector);
    CFStringRef value = nullptr;
    UInt32 size = sizeof (value);
    if (AudioObjectGetPropertyData (id, &addr, 0, nullptr, &size, &value) != noErr || value == nullptr)
        return {};
    const auto result = juce::String::fromCFString (value);
    CFRelease (value);
    return result;
}

int channelCount (AudioObjectID id, bool input)
{
    const auto addr = address (kAudioDevicePropertyStreamConfiguration,
                               input ? kAudioObjectPropertyScopeInput : kAudioObjectPropertyScopeOutput);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize (id, &addr, 0, nullptr, &size) != noErr || size == 0)
        return 0;
    juce::HeapBlock<char> data (size, true);
    auto* list = reinterpret_cast<AudioBufferList*> (data.get());
    if (AudioObjectGetPropertyData (id, &addr, 0, nullptr, &size, list) != noErr)
        return 0;
    int n = 0;
    for (UInt32 i = 0; i < list->mNumberBuffers; ++i)
        n += static_cast<int> (list->mBuffers[i].mNumberChannels);
    return n;
}

AudioObjectID findByName (const juce::String& name)
{
    for (auto id : allDevices())
        if (id != current && stringProperty (id, kAudioDevicePropertyDeviceNameCFString) == name)
            return id;
    return kAudioObjectUnknown;
}

/** Owns a Core Foundation object. */
template <typename T>
struct CF
{
    T ref = nullptr;
    explicit CF (T r) : ref (r) {}
    ~CF() { if (ref != nullptr) CFRelease (ref); }
    CF (const CF&) = delete;
    CF& operator= (const CF&) = delete;
};

std::vector<SubDevice> describe (const juce::StringArray& names, const std::vector<AudioObjectID>& ids)
{
    std::vector<SubDevice> subs;
    for (size_t i = 0; i < ids.size(); ++i)
        subs.push_back ({ names[static_cast<int> (i)], channelCount (ids[i], true), channelCount (ids[i], false) });
    return subs;
}
} // namespace

juce::String deviceName() { return "SF2 Combined Device"; }
bool isSupported() { return true; }

std::vector<SubDevice> create (const juce::StringArray& names, juce::String& error)
{
    std::vector<AudioObjectID> ids;
    std::vector<juce::String> uids;
    for (const auto& name : names)
    {
        const auto id = findByName (name);
        const auto uid = id != kAudioObjectUnknown ? stringProperty (id, kAudioDevicePropertyDeviceUID) : juce::String();
        if (uid.isEmpty())
        {
            error = "Couldn't find " + name + ".";
            return {};
        }
        ids.push_back (id);
        uids.push_back (uid);
    }
    if (ids.empty())
    {
        error = "No devices to combine.";
        return {};
    }

    if (current != kAudioObjectUnknown && names == currentNames)
        return describe (names, ids);

    destroy();

    CF<CFMutableArrayRef> subList (CFArrayCreateMutable (kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks));
    for (size_t i = 0; i < uids.size(); ++i)
    {
        CF<CFMutableDictionaryRef> sub (CFDictionaryCreateMutable (kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                                   &kCFTypeDictionaryValueCallBacks));
        CF<CFStringRef> uid (uids[i].toCFString());
        CFDictionarySetValue (sub.ref, CFSTR (kAudioSubDeviceUIDKey), uid.ref);
        const int drift = i == 0 ? 0 : 1;   // the first is the clock
        CF<CFNumberRef> driftValue (CFNumberCreate (kCFAllocatorDefault, kCFNumberIntType, &drift));
        CFDictionarySetValue (sub.ref, CFSTR (kAudioSubDeviceDriftCompensationKey), driftValue.ref);
        CFArrayAppendValue (subList.ref, sub.ref);
    }

    CF<CFMutableDictionaryRef> description (CFDictionaryCreateMutable (kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                                       &kCFTypeDictionaryValueCallBacks));
    CF<CFStringRef> name (deviceName().toCFString());
    CF<CFStringRef> uid (("org.sf2.combined." + juce::String (static_cast<int> (getpid()))).toCFString());
    CF<CFStringRef> clock (uids.front().toCFString());
    const int one = 1, zero = 0;
    CF<CFNumberRef> isPrivate (CFNumberCreate (kCFAllocatorDefault, kCFNumberIntType, &one));
    CF<CFNumberRef> stacked (CFNumberCreate (kCFAllocatorDefault, kCFNumberIntType, &zero));
    CFDictionarySetValue (description.ref, CFSTR (kAudioAggregateDeviceNameKey), name.ref);
    CFDictionarySetValue (description.ref, CFSTR (kAudioAggregateDeviceUIDKey), uid.ref);
    CFDictionarySetValue (description.ref, CFSTR (kAudioAggregateDeviceIsPrivateKey), isPrivate.ref);
    CFDictionarySetValue (description.ref, CFSTR (kAudioAggregateDeviceIsStackedKey), stacked.ref);
    CFDictionarySetValue (description.ref, CFSTR (kAudioAggregateDeviceSubDeviceListKey), subList.ref);
   #if defined (kAudioAggregateDeviceMainSubDeviceKey)
    CFDictionarySetValue (description.ref, CFSTR (kAudioAggregateDeviceMainSubDeviceKey), clock.ref);
   #else
    CFDictionarySetValue (description.ref, CFSTR (kAudioAggregateDeviceMasterSubDeviceKey), clock.ref);
   #endif
    CFDictionarySetValue (description.ref, CFSTR (kAudioAggregateDeviceClockDeviceKey), clock.ref);

    AudioObjectID made = kAudioObjectUnknown;
    const auto status = AudioHardwareCreateAggregateDevice (description.ref, &made);
    if (status != noErr || made == kAudioObjectUnknown)
    {
        error = "macOS couldn't combine the devices (error " + juce::String (static_cast<int> (status)) + ").";
        return {};
    }

    // The new device's sub-devices settle asynchronously; give Core Audio a moment, as Apple's
    // own samples do, before anything opens it.
    CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.1, false);

    current = made;
    currentNames = names;
    return describe (names, ids);
}

void destroy()
{
    if (current != kAudioObjectUnknown)
        AudioHardwareDestroyAggregateDevice (current);
    current = kAudioObjectUnknown;
    currentNames.clear();
}

} // namespace sf2app::combined
