#include "CombinedDevice.h"

namespace sf2app::combined
{

juce::String deviceName() { return "SF2 Combined Device"; }
bool isSupported() { return false; }

std::vector<SubDevice> create (const juce::StringArray&, juce::String& error)
{
    error = "Sending the direct outs to another device needs macOS.";
    return {};
}

void destroy() {}

} // namespace sf2app::combined
