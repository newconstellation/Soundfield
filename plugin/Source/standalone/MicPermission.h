#pragma once

// macOS microphone privacy (standalone app only). Without the user's permission CoreAudio still
// opens the input but delivers silence, so the app asks up front and says so when access is off.

#include <functional>

namespace sf2app::mic
{

enum class Access { granted, denied, notAsked };

/** Current permission. Always `granted` where the platform has no such setting. */
Access access();

/** Shows the system prompt if the user hasn't answered it yet. `done` runs on the message thread. */
void request (std::function<void (bool granted)> done);

/** Opens System Settings at Privacy & Security > Microphone. */
void openPrivacySettings();

} // namespace sf2app::mic
