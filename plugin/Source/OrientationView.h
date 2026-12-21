#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>

/** Draggable picture of the Rotate / Tilt / Tumble parameters, shown above their knobs.

    Two looks, switched with the 3D / 2D buttons and saved with the plug-in state:
      3D  a ball with one gimbal ring per axis and an arrow for where the recording's front ends up.
          Dragging turns Rotate and Tilt; the lock buttons limit a drag to one axis.
      2D  three flat dials side by side (top view = Rotate, side view = Tilt, rear view = Tumble),
          each with a fixed zero line; a drag snaps to 0 within 2 degrees.

    It shows the same scene rotation the engine applies (sf2::sceneRotation): yaw > 0 moves the
    front to the left, pitch > 0 moves it up, roll > 0 lifts the left side. */
class OrientationView final : public juce::Component
{
public:
    explicit OrientationView (juce::AudioProcessorValueTreeState&);

    /** Repaints if any of the three parameters moved. Call from the editor's timer. */
    void refresh();

    /** In 2D, the dial area for axis 0 (Rotate), 1 (Tilt) or 2 (Tumble), in this component's
        coordinates. The editor centres each knob under its dial. */
    juce::Rectangle<int> columnFor (int axis) const;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

private:
    enum class Look { Ball, Split };
    enum class Lock { Free, Rotate, Tilt, Tumble };

    juce::Rectangle<int> drawArea() const;
    juce::Rectangle<float> dialFor (int axis) const;
    void setLook (Look);
    void setLock (Lock);
    float value (int axis) const;
    void setValue (int axis, float degrees);
    int dialAt (juce::Point<float>) const;
    /** True only over something that can be dragged: the ball in 3D, a dial face in 2D.
        Clicks on the empty background around them do nothing. */
    bool isOnControl (juce::Point<float>) const;
    juce::Point<float> ballCentre() const;
    float ballRadius() const;
    float angleForDial (int axis, juce::Point<float>) const;

    void paintBall (juce::Graphics&, juce::Rectangle<float>) const;
    void paintDial (juce::Graphics&, int axis, juce::Rectangle<float>) const;

    juce::AudioProcessorValueTreeState& apvts;
    std::array<juce::RangedAudioParameter*, 3> params {};
    std::array<float, 3> shown { 1000.0f, 1000.0f, 1000.0f };

    Look look = Look::Ball;
    Lock lock = Lock::Free;
    juce::TextButton ballButton { "3D" }, splitButton { "2D" };
    std::array<juce::TextButton, 4> lockButtons;

    // Drag state.
    int dragAxis = -1;                        // 2D: the dial being dragged
    std::array<float, 3> dragStart {};        // 3D: values at mouse down
    std::array<bool, 3> inGesture {};
    bool armed = false;                       // the press landed on a control
    bool resetThisPress = false;              // a double-click zeroed it: ignore the rest of the press

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OrientationView)
};
