#pragma once

// The Input panel's mounting picture and the Output panel's polar pattern menu.
//
// MountingView draws a generic multi-capsule mic, side on with the front to the right, in the
// mounting the Mounting menu is set to (upright on a stand, hung upside down, or end-fire on a
// boom pointing at the source). The orange dot is the mic's front mark. When the mounting changes
// the mic swings to its new pose over a quarter second. Clicking the picture picks the next
// mounting. The same drawing, small, labels each item of the Mounting menu.
//
// PatternMenu is a drop-down of the named polar patterns (Omni to Figure-8) under the polar
// pattern dial. Picking one sets the dial; turning the dial between names shows "Custom".

#include <juce_audio_processors/juce_audio_processors.h>

namespace sf2ui
{

/** The three mountings, in the orientation parameter's order. */
enum class Mounting { Upright = 0, Inverted = 1, EndFire = 2 };

/** Draws the mounting scene into `area`, keeping its proportions. `from`, `to` and `progress`
    (0 ... 1) draw the mic part way between two mountings; pass from == to for a still picture.
    `detailed` adds the background grid and the UP and FRONT labels (off for menu thumbnails). */
void drawMountingScene (juce::Graphics&, juce::Rectangle<float> area, Mounting from, Mounting to,
                        float progress, bool detailed);

/** The width / height ratio drawMountingScene keeps. */
inline constexpr float mountingSceneAspect = 282.0f / 178.0f;

/** Short descriptions for each mounting, shown under the menu items. */
const char* mountingHint (Mounting);

/** Puts a thumbnail of each mounting on the items of the Mounting combo box's menu. */
void addMountingThumbnails (juce::ComboBox&);

} // namespace sf2ui

/** The mounting picture: bound to the orientation parameter. */
class MountingView final : public juce::Component,
                           public juce::SettableTooltipClient,
                           private juce::Timer
{
public:
    explicit MountingView (juce::RangedAudioParameter& orientation);

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    sf2ui::Mounting current() const noexcept { return target; }
    void selectNext();

private:
    void parameterChanged (float value);
    void timerCallback() override;

    juce::RangedAudioParameter& param;
    juce::ParameterAttachment attachment;
    sf2ui::Mounting from = sf2ui::Mounting::Upright, target = sf2ui::Mounting::Upright;
    float progress = 1.0f;
    double startMs = 0.0;
    bool first = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MountingView)
};

/** Drop-down of the named polar patterns, bound to the pattern parameter. */
class PatternMenu final : public juce::Component
{
public:
    explicit PatternMenu (juce::RangedAudioParameter& pattern);

    void resized() override { box.setBounds (getLocalBounds()); }
    void enablementChanged() override { box.setEnabled (isEnabled()); }

    juce::ComboBox box;

private:
    void parameterChanged (float value);

    juce::ParameterAttachment attachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternMenu)
};
