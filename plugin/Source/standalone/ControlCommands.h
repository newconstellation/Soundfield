#pragma once

// Keyboard commands for the standalone app's Control menu, so SF2 can be played from a Stream Deck +
// (or any controller that sends keystrokes). Every shortcut uses Control+Option (Control+Option+Command
// for the polar pattern presets), which macOS and the app's own menus leave free.
//
// The full list, and the Stream Deck + profile that uses it, is in docs/STREAMDECK.md. Keep the two
// and tools/streamdeck/make_profile.py in step when a shortcut changes.

#include <juce_gui_basics/juce_gui_basics.h>

class SF2AudioProcessor;

namespace sf2app::control
{

/** First command ID; the Control menu's commands are numbered from here. */
inline constexpr juce::CommandID firstCommand = 0x5f2100;

/** All the Control menu's command IDs, in menu order. */
juce::Array<juce::CommandID> allCommands();

/** True if the ID belongs to the Control menu. */
bool isControlCommand (juce::CommandID id);

/** Name, description and default shortcut. processor may be null (the item is then disabled). */
void getInfo (juce::CommandID id, juce::ApplicationCommandInfo& info, SF2AudioProcessor* processor);

/** Runs the command. Returns false if the ID is not a Control command or cannot run now. */
bool perform (juce::CommandID id, SF2AudioProcessor& processor);

/** The Control menu, built from the commands. */
juce::PopupMenu buildMenu (juce::ApplicationCommandManager& commands);

} // namespace sf2app::control
