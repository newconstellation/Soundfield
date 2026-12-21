#include "OrientationView.h"
#include "Look.h"
#include "Parameters.h"

#include <cmath>

namespace
{
namespace p = sf2::params;
namespace colour = sf2ui::colour;

const juce::Identifier lookProperty { "orientationLook" };

// One colour per axis, used for its ring, marker and dial.
const juce::Colour axisColour[3] = { colour::accent, juce::Colour (0xff4fc1d6), juce::Colour (0xff8fb3ff) };
const char* const axisName[3] = { "Rotate", "Tilt", "Tumble" };

constexpr int headerHeight = 24;
constexpr float snapDegrees = 2.0f;

float rad (float d) noexcept { return d * juce::MathConstants<float>::pi / 180.0f; }
float deg (float r) noexcept { return r * 180.0f / juce::MathConstants<float>::pi; }

float wrap (float d) noexcept
{
    while (d > 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

struct V3 { float x, y, z; };

V3 rotZ (float a, V3 v) noexcept { const float c = std::cos (a), s = std::sin (a); return { c * v.x - s * v.y, s * v.x + c * v.y, v.z }; }
V3 rotY (float a, V3 v) noexcept { const float c = std::cos (a), s = std::sin (a); return { c * v.x + s * v.z, v.y, -s * v.x + c * v.z }; }
V3 rotX (float a, V3 v) noexcept { const float c = std::cos (a), s = std::sin (a); return { v.x, c * v.y - s * v.z, s * v.y + c * v.z }; }
float dot (V3 a, V3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross (V3 a, V3 b) noexcept { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
V3 scaled (V3 v, float k) noexcept { return { v.x * k, v.y * k, v.z * k }; }
V3 normalised (V3 v) noexcept { const float l = std::sqrt (dot (v, v)); return scaled (v, 1.0f / l); }

/** Orthographic view from behind and above the listening position (x front, y left, z up),
    so left on screen is left in the scene. */
struct Camera
{
    juce::Point<float> centre;
    float radius;
    V3 toViewer, right, up;

    Camera (juce::Point<float> c, float r) : centre (c), radius (r)
    {
        const float az = rad (205.0f), el = rad (24.0f);
        toViewer = { std::cos (el) * std::cos (az), std::cos (el) * std::sin (az), std::sin (el) };
        const V3 forward = scaled (toViewer, -1.0f);
        right = normalised (cross (forward, { 0.0f, 0.0f, 1.0f }));
        up = cross (right, forward);
    }

    juce::Point<float> screen (V3 v) const noexcept { return { centre.x + radius * dot (v, right), centre.y - radius * dot (v, up) }; }
    bool facing (V3 v) const noexcept { return dot (v, toViewer) >= -0.02f; }
};

/** The 2D dials. Screen angles are degrees clockwise from straight up. */
struct DialSpec
{
    float zeroAt;     // where 0 sits
    float sign;       // screen angle = zeroAt + sign * value
    const char* viewName;
    std::initializer_list<std::pair<const char*, float>> labels;
};

const DialSpec dials[3] = {
    { 0.0f, -1.0f, "Top view", { { "FRONT", 0.0f }, { "L", -90.0f }, { "R", 90.0f }, { "BACK", 180.0f } } },
    { 90.0f, -1.0f, "Side view", { { "FRONT", 90.0f }, { "UP", 0.0f }, { "DOWN", 180.0f } } },
    { 0.0f, 1.0f, "Rear view", { { "TOP", 0.0f }, { "L", -90.0f }, { "R", 90.0f } } },
};

juce::Point<float> onCircle (juce::Point<float> c, float r, float screenDeg) noexcept
{
    return { c.x + r * std::sin (rad (screenDeg)), c.y - r * std::cos (rad (screenDeg)) };
}

void drawArrowTo (juce::Graphics& g, juce::Point<float> from, juce::Point<float> to, float thickness, float head)
{
    juce::Path arrow;
    arrow.addArrow ({ from, to }, thickness, head, head);
    g.fillPath (arrow);
}
} // namespace

//==============================================================================
OrientationView::OrientationView (juce::AudioProcessorValueTreeState& state) : apvts (state)
{
    params = { state.getParameter (p::yaw), state.getParameter (p::pitch), state.getParameter (p::roll) };
    setTitle ("Orientation");
    setDescription ("Drag to set Rotate, Tilt and Tumble. The knobs below set exact values.");

    ballButton.setTooltip ("3D: one ball with a ring per axis");
    splitButton.setTooltip ("2D: separate top, side and rear views with fixed zero lines");
    for (auto* b : { &ballButton, &splitButton })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1);
        addAndMakeVisible (*b);
    }
    ballButton.onClick = [this] { if (ballButton.getToggleState()) setLook (Look::Ball); };
    splitButton.onClick = [this] { if (splitButton.getToggleState()) setLook (Look::Split); };

    const char* lockNames[] = { "Free", "Rotate", "Tilt", "Tumble" };
    const char* lockTips[] = { "Drag turns Rotate and Tilt", "Drag turns Rotate only", "Drag turns Tilt only", "Drag turns Tumble only" };
    for (int i = 0; i < 4; ++i)
    {
        auto& b = lockButtons[static_cast<std::size_t> (i)];
        b.setButtonText (lockNames[i]);
        b.setTooltip (lockTips[i]);
        b.setClickingTogglesState (true);
        b.setRadioGroupId (2);
        b.onClick = [this, i, &b] { if (b.getToggleState()) setLock (static_cast<Lock> (i)); };
        addChildComponent (b);
    }
    lockButtons[0].setToggleState (true, juce::dontSendNotification);

    setLook (apvts.state.getProperty (lookProperty).toString() == "2D" ? Look::Split : Look::Ball);
}

void OrientationView::setLook (Look newLook)
{
    look = newLook;
    ballButton.setToggleState (look == Look::Ball, juce::dontSendNotification);
    splitButton.setToggleState (look == Look::Split, juce::dontSendNotification);
    for (auto& b : lockButtons)
        b.setVisible (look == Look::Ball);
    const auto wanted = look == Look::Split ? "2D" : "3D";
    if (apvts.state.getProperty (lookProperty).toString() != wanted)
        apvts.state.setProperty (lookProperty, wanted, nullptr);
    if (auto* parent = getParentComponent())
        parent->resized();   // the knobs move under the 2D dials
    repaint();
}

void OrientationView::setLock (Lock newLock)
{
    lock = newLock;
}

void OrientationView::refresh()
{
    // The saved look may arrive with a preset or session after the editor opened.
    const auto saved = apvts.state.getProperty (lookProperty).toString();
    if (saved.isNotEmpty() && (saved == "2D") != (look == Look::Split))
        setLook (saved == "2D" ? Look::Split : Look::Ball);

    bool changed = false;
    for (int a = 0; a < 3; ++a)
    {
        const float v = value (a);
        if (std::abs (v - shown[static_cast<std::size_t> (a)]) > 0.05f)
        {
            shown[static_cast<std::size_t> (a)] = v;
            changed = true;
        }
    }
    if (changed)
        repaint();
}

float OrientationView::value (int axis) const
{
    auto* param = params[static_cast<std::size_t> (axis)];
    return param != nullptr ? param->convertFrom0to1 (param->getValue()) : 0.0f;
}

void OrientationView::setValue (int axis, float degrees)
{
    auto* param = params[static_cast<std::size_t> (axis)];
    if (param == nullptr)
        return;
    degrees = axis == 1 ? juce::jlimit (-90.0f, 90.0f, degrees) : wrap (degrees);
    param->setValueNotifyingHost (param->convertTo0to1 (degrees));
}

//==============================================================================
void OrientationView::resized()
{
    auto header = getLocalBounds().removeFromTop (headerHeight);
    splitButton.setBounds (header.removeFromRight (34));
    header.removeFromRight (2);
    ballButton.setBounds (header.removeFromRight (34));
    header.removeFromRight (sf2ui::space::medium);
    const int w = juce::jmin (58, header.getWidth() / 4);
    for (auto& b : lockButtons)
    {
        b.setBounds (header.removeFromLeft (w - 2));
        header.removeFromLeft (2);
    }
}

juce::Rectangle<int> OrientationView::drawArea() const
{
    return getLocalBounds().withTrimmedTop (headerHeight + sf2ui::space::small);
}

juce::Rectangle<int> OrientationView::columnFor (int axis) const
{
    auto r = drawArea();
    const int w = r.getWidth() / 3;
    return r.withX (r.getX() + axis * w).withWidth (w);
}

juce::Rectangle<float> OrientationView::dialFor (int axis) const
{
    auto col = columnFor (axis).toFloat();
    col.removeFromTop (14.0f);   // view name
    const float size = juce::jmin (col.getWidth() - 4.0f, col.getHeight());
    return col.withSizeKeepingCentre (size, size).withY (col.getY());
}

//==============================================================================
void OrientationView::paint (juce::Graphics& g)
{
    if (look == Look::Ball)
    {
        paintBall (g, drawArea().toFloat());
        return;
    }

    sf2ui::drawHeading (g, "Orientation", getLocalBounds().removeFromTop (headerHeight).withTrimmedRight (90));
    for (int a = 0; a < 3; ++a)
    {
        g.setColour (colour::faint);
        g.setFont (sf2ui::uiFont (10.0f, true));
        g.drawText (juce::String (dials[a].viewName).toUpperCase(), columnFor (a).removeFromTop (14), juce::Justification::centred);
        paintDial (g, a, dialFor (a));
    }
}

juce::Point<float> OrientationView::ballCentre() const
{
    return drawArea().toFloat().getCentre();
}

float OrientationView::ballRadius() const
{
    const auto area = drawArea().toFloat();
    return juce::jmin (area.getWidth(), area.getHeight()) * 0.5f / 1.2f;   // room for the arrow and the labels
}

void OrientationView::paintBall (juce::Graphics& g, juce::Rectangle<float> area) const
{
    const float size = juce::jmin (area.getWidth(), area.getHeight());
    const float radius = size * 0.5f / 1.2f;   // room for the arrow and the labels (matches ballRadius)
    const Camera cam (area.getCentre(), radius);

    const float yawR = rad (value (0)), pitchR = rad (value (1)), rollR = rad (value (2));
    auto orient = [&] (V3 v) { return rotZ (yawR, rotY (-pitchR, rotX (rollR, v))); };

    // Each ring as a front path and a back path.
    struct Ring { juce::Path front, back; };
    auto ring = [&] (auto pointAt)
    {
        Ring r;
        bool started[2] = { false, false };
        bool prevFront = true;
        for (int i = 0; i <= 96; ++i)
        {
            const V3 v = pointAt (juce::MathConstants<float>::twoPi * static_cast<float> (i) / 96.0f);
            const auto s = cam.screen (v);
            const bool front = cam.facing (v);
            auto& path = front ? r.front : r.back;
            auto& began = started[front ? 0 : 1];
            if (! began || front != prevFront)
                path.startNewSubPath (s);
            else
                path.lineTo (s);
            began = true;
            prevFront = front;
        }
        return r;
    };

    const float radii[3] = { 1.0f, 0.86f, 0.72f };
    const Ring rings[3] = {
        ring ([&] (float t) { return V3 { radii[0] * std::cos (t), radii[0] * std::sin (t), 0.0f }; }),
        ring ([&] (float t) { return rotZ (yawR, V3 { radii[1] * std::cos (t), 0.0f, radii[1] * std::sin (t) }); }),
        ring ([&] (float t) { return orient ({ 0.0f, radii[2] * std::cos (t), radii[2] * std::sin (t) }); }),
    };

    const float dashes[] = { 3.0f, 5.0f };
    for (int a = 0; a < 3; ++a)
    {
        juce::Path dashed;
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, rings[a].back, dashes, 2);
        g.setColour (axisColour[a].withAlpha (0.35f));
        g.fillPath (dashed);
    }

    const auto ball = juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (cam.centre);
    g.setGradientFill (juce::ColourGradient (colour::raised.brighter (0.15f), ball.getX() + ball.getWidth() * 0.35f, ball.getY() + ball.getHeight() * 0.3f,
                                             colour::well, ball.getRight(), ball.getBottom(), true));
    g.fillEllipse (ball);
    g.setColour (colour::line);
    g.drawEllipse (ball, 1.0f);

    for (int a = 0; a < 3; ++a)
    {
        g.setColour (axisColour[a]);
        g.strokePath (rings[a].front, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Compass labels on the horizon.
    g.setFont (sf2ui::uiFont (10.0f, true));
    const struct { const char* text; V3 at; } compass[] = {
        { "FRONT", { 1.13f, 0.0f, 0.0f } }, { "BACK", { -1.13f, 0.0f, 0.0f } }, { "L", { 0.0f, 1.1f, 0.0f } }, { "R", { 0.0f, -1.1f, 0.0f } } };
    for (const auto& c : compass)
    {
        g.setColour (colour::dim.withAlpha (cam.facing (c.at) ? 1.0f : 0.5f));
        g.drawText (c.text, juce::Rectangle<float> (44.0f, 14.0f).withCentre (cam.screen (c.at)), juce::Justification::centred);
    }

    // Where the recording's top and front end up.
    const auto centre = cam.centre;
    const auto top = cam.screen (orient ({ 0.0f, 0.0f, 0.55f }));
    g.setColour (axisColour[2]);
    g.drawLine ({ centre, top }, 2.0f);
    g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (top));

    const V3 front = orient ({ 1.0f, 0.0f, 0.0f });
    g.setColour (colour::text.withAlpha (cam.facing (front) ? 1.0f : 0.75f));
    drawArrowTo (g, centre, cam.screen (scaled (front, 1.2f)), 3.0f, 12.0f);

    g.setColour (colour::shell);
    g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (centre));
    g.setColour (colour::text);
    g.drawEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (centre), 1.5f);

    const V3 markers[3] = {
        { radii[0] * std::cos (yawR), radii[0] * std::sin (yawR), 0.0f },
        rotZ (yawR, V3 { radii[1] * std::cos (pitchR), 0.0f, radii[1] * std::sin (pitchR) }),
        orient ({ 0.0f, 0.0f, radii[2] }),
    };
    for (int a = 0; a < 3; ++a)
    {
        const auto m = juce::Rectangle<float> (10.0f, 10.0f).withCentre (cam.screen (markers[a]));
        g.setColour (axisColour[a]);
        g.fillEllipse (m);
        g.setColour (colour::shell);
        g.drawEllipse (m, 1.5f);
    }

    // Legend: the ring colours name the knobs below.
    auto legend = area.withHeight (54.0f).withY (area.getBottom() - 54.0f).removeFromLeft (70.0f);
    g.setFont (sf2ui::uiFont (11.0f));
    for (int a = 0; a < 3; ++a)
    {
        auto row = legend.removeFromTop (18.0f);
        g.setColour (axisColour[a]);
        g.fillEllipse (row.removeFromLeft (8.0f).withSizeKeepingCentre (8.0f, 8.0f));
        row.removeFromLeft (6.0f);
        g.setColour (colour::dim);
        g.drawText (axisName[a], row, juce::Justification::centredLeft);
    }
}

void OrientationView::paintDial (juce::Graphics& g, int axis, juce::Rectangle<float> area) const
{
    const auto& spec = dials[axis];
    const auto c = area.getCentre();
    const float outer = area.getWidth() * 0.5f - 26.0f;   // room for the labels beside the dial
    const float track = outer - 8.0f;
    const float v = value (axis);
    const bool centred = std::abs (v) < 0.05f;
    const float screen = spec.zeroAt + spec.sign * v;
    const auto col = axisColour[axis];

    g.setColour (colour::well);
    g.fillEllipse (juce::Rectangle<float> (outer * 2.0f, outer * 2.0f).withCentre (c));
    g.setColour (colour::line);
    g.drawEllipse (juce::Rectangle<float> (outer * 2.0f, outer * 2.0f).withCentre (c), 1.0f);

    auto arc = [&] (float from, float to)
    {
        juce::Path path;
        path.addCentredArc (c.x, c.y, track, track, 0.0f, rad (from), rad (to), true);
        return path;
    };
    if (axis == 1)   // Tilt only covers the front half
    {
        g.setColour (colour::line);
        g.strokePath (arc (0.0f, 180.0f), juce::PathStrokeType (6.0f));
    }
    if (! centred)
    {
        g.setColour (col.withAlpha (0.55f));
        g.strokePath (arc (juce::jmin (spec.zeroAt, screen), juce::jmax (spec.zeroAt, screen)), juce::PathStrokeType (6.0f));
    }

    for (int t = 0; t < 360; t += 15)
    {
        const bool major = t % 45 == 0;
        g.setColour (colour::faint);
        g.drawLine ({ onCircle (c, outer, static_cast<float> (t)), onCircle (c, outer - (major ? 8.0f : 4.0f), static_cast<float> (t)) },
                    major ? 1.5f : 1.0f);
    }

    // The zero line: fixed, and lit when the axis sits on it.
    {
        juce::Path zero;
        zero.startNewSubPath (onCircle (c, outer + 4.0f, spec.zeroAt));
        zero.lineTo (axis == 1 ? c : onCircle (c, outer + 4.0f, spec.zeroAt + 180.0f));
        juce::Path dashed;
        const float dashes[] = { 5.0f, 4.0f };
        juce::PathStrokeType (centred ? 2.0f : 1.2f).createDashedStroke (dashed, zero, dashes, 2);
        g.setColour (centred ? col : colour::dim.withAlpha (0.7f));
        g.fillPath (dashed);
    }

    g.setFont (sf2ui::uiFont (9.0f, true));
    for (const auto& [text, at] : spec.labels)
    {
        g.setColour (std::abs (at - spec.zeroAt) < 0.01f ? (centred ? col : colour::text) : colour::dim);
        g.drawText (text, juce::Rectangle<float> (40.0f, 12.0f).withCentre (onCircle (c, outer + 9.0f, at)), juce::Justification::centred);
    }

    // The microphone, drawn at zero and turned to the current angle.
    const float head = juce::jmax (8.0f, outer * 0.24f);
    juce::Graphics::ScopedSaveState save (g);
    g.addTransform (juce::AffineTransform::rotation (rad (screen - spec.zeroAt), c.x, c.y));
    if (axis != 0)
    {
        g.setColour (colour::raised.brighter (0.1f));
        g.fillRoundedRectangle (juce::Rectangle<float> (head * 0.7f, outer * 0.62f).withPosition (c.x - head * 0.35f, c.y), 3.0f);
    }
    g.setColour (colour::raised.brighter (0.2f));
    g.fillEllipse (juce::Rectangle<float> (head * 2.0f, head * 2.0f).withCentre (c));
    g.setColour (colour::dim);
    g.drawEllipse (juce::Rectangle<float> (head * 2.0f, head * 2.0f).withCentre (c), 1.5f);

    g.setColour (col);
    if (axis == 2)
    {
        const auto tip = onCircle (c, outer - 12.0f, 0.0f);
        g.drawLine ({ onCircle (c, head, 0.0f), tip }, 3.0f);
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (tip));
        g.setColour (colour::text);
        g.setFont (sf2ui::uiFont (9.0f, true));
        g.drawText ("L", juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ c.x - head * 0.5f, c.y }), juce::Justification::centred);
        g.drawText ("R", juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ c.x + head * 0.5f, c.y }), juce::Justification::centred);
    }
    else
    {
        drawArrowTo (g, onCircle (c, head, spec.zeroAt), onCircle (c, outer - 10.0f, spec.zeroAt), 3.0f, 10.0f);
    }
}

//==============================================================================
int OrientationView::dialAt (juce::Point<float> pos) const
{
    for (int a = 0; a < 3; ++a)
        if (columnFor (a).toFloat().contains (pos))
            return a;
    return -1;
}

bool OrientationView::isOnControl (juce::Point<float> pos) const
{
    if (pos.y < static_cast<float> (headerHeight))
        return false;

    if (look == Look::Split)
    {
        const int a = dialAt (pos);
        if (a < 0)
            return false;
        const auto dial = dialFor (a);
        const float d = pos.getDistanceFrom (dial.getCentre());
        return d >= 8.0f && d <= dial.getWidth() * 0.5f;
    }

    return pos.getDistanceFrom (ballCentre()) <= ballRadius();
}

void OrientationView::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (isOnControl (e.position) ? juce::MouseCursor::DraggingHandCursor
                                             : juce::MouseCursor::NormalCursor);
}

float OrientationView::angleForDial (int axis, juce::Point<float> pos) const
{
    const auto c = dialFor (axis).getCentre();
    const float s = deg (std::atan2 (pos.x - c.x, c.y - pos.y));   // clockwise from up
    const auto& spec = dials[axis];
    float v = wrap ((s - spec.zeroAt) * spec.sign);
    if (axis == 1)
        v = juce::jlimit (-90.0f, 90.0f, v);
    return std::abs (v) <= snapDegrees ? 0.0f : std::round (v);
}

void OrientationView::mouseDown (const juce::MouseEvent& e)
{
    resetThisPress = false;
    armed = isOnControl (e.position);
    if (! armed)
        return;

    auto begin = [this] (int a)
    {
        if (auto* param = params[static_cast<std::size_t> (a)]; param != nullptr && ! inGesture[static_cast<std::size_t> (a)])
        {
            param->beginChangeGesture();
            inGesture[static_cast<std::size_t> (a)] = true;
        }
    };

    if (look == Look::Split)
    {
        dragAxis = dialAt (e.position);
        begin (dragAxis);
        // The second press of a double-click doesn't jump to the pointer: the double-click is
        // about to zero this dial.
        if (e.getNumberOfClicks() < 2)
            setValue (dragAxis, angleForDial (dragAxis, e.position));
        return;
    }

    for (int a = 0; a < 3; ++a)
        dragStart[static_cast<std::size_t> (a)] = value (a);
    if (lock == Lock::Free || lock == Lock::Rotate) begin (0);
    if (lock == Lock::Free || lock == Lock::Tilt) begin (1);
    if (lock == Lock::Tumble) begin (2);
}

void OrientationView::mouseDrag (const juce::MouseEvent& e)
{
    // After a double-click reset, a wobble on the second press must not move it off zero again.
    if (! armed || resetThisPress)
        return;

    if (look == Look::Split)
    {
        if (dragAxis >= 0 && inGesture[static_cast<std::size_t> (dragAxis)]
            && e.position.getDistanceFrom (dialFor (dragAxis).getCentre()) >= 8.0f)
            setValue (dragAxis, angleForDial (dragAxis, e.position));
        return;
    }

    // A plain click (or a hand wobble) on the ball changes nothing; only a real drag does.
    if (! e.mouseWasDraggedSinceMouseDown())
        return;

    // Half a degree per pixel; Shift for fine control.
    const float k = e.mods.isShiftDown() ? 0.1f : 0.5f;
    const float dx = static_cast<float> (e.getDistanceFromDragStartX()) * k;
    const float dy = static_cast<float> (e.getDistanceFromDragStartY()) * k;
    if (inGesture[0]) setValue (0, std::round (dragStart[0] - dx));   // drag right: the front moves right
    if (inGesture[1]) setValue (1, std::round (dragStart[1] - dy));   // drag up: the front moves up
    if (inGesture[2]) setValue (2, std::round (dragStart[2] + dx));   // drag right: the top leans right
}

void OrientationView::mouseUp (const juce::MouseEvent&)
{
    for (int a = 0; a < 3; ++a)
    {
        if (inGesture[static_cast<std::size_t> (a)])
        {
            params[static_cast<std::size_t> (a)]->endChangeGesture();
            inGesture[static_cast<std::size_t> (a)] = false;
        }
    }
    dragAxis = -1;
    armed = false;
    resetThisPress = false;
}

void OrientationView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! isOnControl (e.position))
        return;

    // 2D: zero that view. 3D: zero all three.
    const int only = look == Look::Split ? dialAt (e.position) : -1;
    if (look == Look::Split && only < 0)
        return;
    for (int a = 0; a < 3; ++a)
    {
        if (only >= 0 && a != only)
            continue;
        auto* param = params[static_cast<std::size_t> (a)];
        if (inGesture[static_cast<std::size_t> (a)])
        {
            setValue (a, 0.0f);   // already inside this press's gesture
        }
        else
        {
            param->beginChangeGesture();
            setValue (a, 0.0f);
            param->endChangeGesture();
        }
    }
    resetThisPress = true;
}
