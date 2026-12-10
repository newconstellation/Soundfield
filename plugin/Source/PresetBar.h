#pragma once

// The preset and A/B strip in the window's header:
//
//   [<] [>] [ Preset name *      v ] [Save]   [ A | B ] [Copy A to B]
//
// The name opens the preset menu (factory and user presets, Save, Save As, Delete, Import, Show
// folder, "Include mic setup when loading"). A star marks unsaved changes.

#include "Presets.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace sf2ui
{

/** Asks for a name and saves the current settings as a user preset. */
void askToSavePresetAs (sf2::presets::Manager&, juce::Component* parent);
/** Saves over the current user preset, or asks for a name if there is none. */
void savePreset (sf2::presets::Manager&, juce::Component* parent);
/** Picks a preset file from anywhere and loads it. */
void askToImportPreset (sf2::presets::Manager&, std::unique_ptr<juce::FileChooser>& chooser);
/** The preset list and actions as a menu (also the standalone app's Presets menu). */
juce::PopupMenu buildPresetMenu (sf2::presets::Manager&, juce::Component* parent,
                                 std::unique_ptr<juce::FileChooser>& chooser);

class PresetBar final : public juce::Component,
                        private juce::ChangeListener
{
public:
    explicit PresetBar (sf2::presets::Manager&);
    ~PresetBar() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Call from a timer: the star for unsaved changes follows the controls. */
    void refresh();

    /** Width the bar wants at most; it shrinks the name to fit less. */
    static constexpr int preferredWidth = 500, minimumWidth = 380;

private:
    class NameButton;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void showMenu();

    sf2::presets::Manager& presets;
    juce::TextButton previous, next, save { "Save" }, slotA { "A" }, slotB { "B" }, copy;
    std::unique_ptr<NameButton> name;
    std::unique_ptr<juce::FileChooser> chooser;
};

} // namespace sf2ui
