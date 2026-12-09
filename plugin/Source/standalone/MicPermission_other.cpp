#include "MicPermission.h"

#include <juce_events/juce_events.h>

namespace sf2app::mic
{

Access access() { return Access::granted; }

void request (std::function<void (bool)> done)
{
    juce::MessageManager::callAsync ([done] { if (done) done (true); });
}

void openPrivacySettings() {}

} // namespace sf2app::mic
