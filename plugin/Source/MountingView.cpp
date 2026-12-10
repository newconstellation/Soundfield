#include "MountingView.h"
#include "Look.h"
#include "Parameters.h"

#include <cmath>

namespace sf2ui
{
namespace
{
// The scene is drawn on a 282 x 178 canvas, front to the right, and scaled to fit.
constexpr float sceneW = 282.0f, sceneH = 178.0f;
constexpr float micScale = 0.78f;

const juce::Colour standColour { 0xff4a505a };
const juce::Colour clampColour { 0xff3a404a };

/** Where the mic and the front source sit for one mounting. The mic is drawn grille up with the
    grille's centre at the origin, then rotated by `rotation` degrees (clockwise), flipped top to
    bottom when `flip` is -1, and moved to (x, y). */
struct Pose
{
    float x, y, rotation, flip;
    float sourceY, arrowFrom;
};

Pose poseFor (Mounting m)
{
    switch (m)
    {
        case Mounting::Inverted: return { 141.0f, 140.0f, 0.0f, -1.0f, 136.0f, 170.0f };
        case Mounting::EndFire:  return { 188.0f, 92.0f, 90.0f, -1.0f, 92.0f, 214.0f };
        case Mounting::Upright:
        default:                 return { 141.0f, 32.0f, 0.0f, 1.0f, 40.0f, 170.0f };
    }
}

float ease (float t) noexcept
{
    t = juce::jlimit (0.0f, 1.0f, t);
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow (-2.0f * t + 2.0f, 3.0f) / 2.0f;
}

juce::Path roundedRect (float x, float y, float w, float h, float r)
{
    juce::Path p;
    p.addRoundedRectangle (x, y, w, h, r);
    return p;
}

/** Floor or ceiling, and the stand or hanger, for one mounting. */
void drawStand (juce::Graphics& g, Mounting m, float alpha)
{
    if (alpha <= 0.001f)
        return;

    const auto stand = standColour.withMultipliedAlpha (alpha);
    const auto clamp = clampColour.withMultipliedAlpha (alpha);
    const juce::PathStrokeType legs (3.0f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded);

    auto tripod = [&] (float cx, float top, float spread)
    {
        juce::Path p;
        p.startNewSubPath (cx - spread, 165.0f);
        p.lineTo (cx, top);
        p.lineTo (cx + spread, 165.0f);
        g.setColour (stand);
        g.strokePath (p, legs);
    };

    if (m == Mounting::Inverted)
    {
        g.setColour (clamp.withMultipliedAlpha (0.35f));
        g.fillRect (0.0f, 9.0f, sceneW, 6.0f);
        g.setColour (clamp);
        g.drawLine (0.0f, 12.0f, sceneW, 12.0f, 1.0f);
        g.setColour (stand);
        g.fillRect (139.0f, 12.0f, 4.0f, 30.0f);
        g.setColour (clamp);
        g.fillPath (roundedRect (134.0f, 36.0f, 14.0f, 8.0f, 2.0f));
        return;
    }

    g.setColour (clamp);
    g.drawLine (0.0f, 166.0f, sceneW, 166.0f, 1.0f);

    if (m == Mounting::Upright)
    {
        tripod (141.0f, 146.0f, 23.0f);
        g.setColour (stand);
        g.fillRect (139.0f, 130.0f, 4.0f, 20.0f);
        g.setColour (clamp);
        g.fillPath (roundedRect (134.0f, 127.0f, 14.0f, 8.0f, 2.0f));
    }
    else
    {
        tripod (58.0f, 148.0f, 20.0f);
        g.setColour (stand);
        g.fillRect (56.0f, 94.0f, 4.0f, 56.0f);
        g.fillRect (40.0f, 90.0f, 50.0f, 4.0f);
        g.setColour (clamp);
        g.fillPath (roundedRect (82.0f, 86.0f, 10.0f, 12.0f, 2.0f));
    }
}

juce::ColourGradient across (float halfWidth, std::initializer_list<std::pair<double, juce::uint32>> stops)
{
    juce::ColourGradient grad;
    grad.point1 = { -halfWidth, 0.0f };
    grad.point2 = { halfWidth, 0.0f };
    grad.isRadial = false;
    for (const auto& [at, argb] : stops)
        grad.addColour (at, juce::Colour (argb));
    return grad;
}

/** A generic tetrahedral mic, grille up, grille centre at the origin (about 34 x 150 units). */
void drawMic (juce::Graphics& g)
{
    const auto metal = across (12.0f, { { 0.0, 0xff2a2f37 }, { 0.35, 0xff6d7480 }, { 0.55, 0xff4a505a }, { 1.0, 0xff1b1f25 } });
    const auto mesh  = across (17.0f, { { 0.0, 0xff3a3f47 }, { 0.4, 0xffb9c0ca }, { 0.6, 0xff8a919c }, { 1.0, 0xff2a2e35 } });

    // Body, its seam and the connector.
    g.setGradientFill (metal);
    g.fillPath (roundedRect (-12.0f, 24.0f, 24.0f, 96.0f, 3.0f));
    g.setColour (juce::Colour (0x990d0f12));
    g.fillRect (-12.0f, 104.0f, 24.0f, 3.0f);
    g.setColour (juce::Colour (0xff2a2f36));
    g.fillPath (roundedRect (-10.0f, 118.0f, 20.0f, 10.0f, 2.0f));

    // Collar.
    juce::Path collar;
    collar.addQuadrilateral (-15.0f, 17.0f, 15.0f, 17.0f, 12.0f, 26.0f, -12.0f, 26.0f);
    g.setGradientFill (metal);
    g.fillPath (collar);
    g.setColour (juce::Colour (0xff7d8591));
    g.fillRect (-15.5f, 15.0f, 31.0f, 3.0f);

    // Grille: a domed basket with a mesh and the four capsules showing through.
    const float halfPi = juce::MathConstants<float>::halfPi;
    juce::Path grille;
    grille.startNewSubPath (-17.0f, 18.0f);
    grille.lineTo (-17.0f, -6.0f);
    grille.addCentredArc (0.0f, -6.0f, 17.0f, 22.0f, 0.0f, -halfPi, halfPi, false);
    grille.lineTo (17.0f, 18.0f);
    grille.closeSubPath();
    g.setGradientFill (mesh);
    g.fillPath (grille);
    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (grille);
        g.setColour (juce::Colour (0xff0b0d10).withAlpha (0.55f));
        for (float d = -60.0f; d < 60.0f; d += 4.0f)
        {
            g.drawLine (d, -30.0f, d + 50.0f, 20.0f, 0.7f);
            g.drawLine (d + 50.0f, -30.0f, d, 20.0f, 0.7f);
        }
        const struct { float x, y, r, a; } capsules[] = { { -5.0f, -4.0f, 4.2f, 0.55f }, { 6.0f, -6.0f, 4.2f, 0.45f },
                                                          { 0.0f, 6.0f, 4.2f, 0.5f }, { 1.0f, -13.0f, 3.6f, 0.35f } };
        for (const auto& c : capsules)
        {
            g.setColour (juce::Colour (0xff1a1d22).withAlpha (c.a));
            g.fillEllipse (c.x - c.r, c.y - c.r, 2.0f * c.r, 2.0f * c.r);
        }
    }
    juce::Path shine;
    shine.addCentredArc (0.0f, -6.0f, 17.0f, 22.0f, 0.0f, -halfPi, halfPi, true);
    g.setColour (juce::Colour (0xffd8dde4).withAlpha (0.5f));
    g.strokePath (shine, juce::PathStrokeType (0.8f));

    // Front mark.
    g.setColour (colour::accent.withAlpha (0.18f));
    g.fillEllipse (5.0f, 29.0f, 10.0f, 10.0f);
    g.setColour (colour::accent);
    g.fillEllipse (7.4f, 31.4f, 5.2f, 5.2f);
}

/** A small loudspeaker facing left: the sound source at the front. */
void drawSource (juce::Graphics& g, float x, float y)
{
    const auto c = clampColour.withAlpha (0.9f);
    juce::Path box;
    box.startNewSubPath (x + 7.0f, y - 5.0f);
    box.lineTo (x + 2.0f, y - 5.0f);
    box.lineTo (x - 5.0f, y - 11.0f);
    box.lineTo (x - 5.0f, y + 11.0f);
    box.lineTo (x + 2.0f, y + 5.0f);
    box.lineTo (x + 7.0f, y + 5.0f);
    box.closeSubPath();
    g.setColour (c);
    g.fillPath (box);

    juce::Path waves;
    waves.startNewSubPath (x - 10.0f, y - 7.0f);
    waves.quadraticTo (x - 15.7f, y, x - 10.0f, y + 7.0f);
    waves.startNewSubPath (x - 14.0f, y - 11.0f);
    waves.quadraticTo (x - 22.8f, y, x - 14.0f, y + 11.0f);
    g.strokePath (waves, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void drawFrontArrow (juce::Graphics& g, float x1, float x2, float y, bool label)
{
    const auto c = colour::accent.withAlpha (0.9f);
    g.setColour (c);
    const float dashes[] = { 3.0f, 3.0f };
    g.drawDashedLine (juce::Line<float> (x1, y, x2, y), dashes, 2, 1.4f);
    juce::Path head;
    head.startNewSubPath (x2 - 6.0f, y - 4.0f);
    head.lineTo (x2, y);
    head.lineTo (x2 - 6.0f, y + 4.0f);
    g.strokePath (head, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (label)
    {
        g.setFont (uiFont (9.0f, true).withExtraKerningFactor (0.1f));
        g.drawText ("FRONT", juce::Rectangle<float> (x2 - 62.0f, y - 19.0f, 60.0f, 12.0f), juce::Justification::bottomRight);
    }
}

void drawUp (juce::Graphics& g)
{
    g.setColour (colour::faint);
    g.drawLine (20.0f, 150.0f, 20.0f, 128.5f, 1.2f);
    juce::Path head;
    head.startNewSubPath (16.0f, 133.0f);
    head.lineTo (20.0f, 128.0f);
    head.lineTo (24.0f, 133.0f);
    g.strokePath (head, juce::PathStrokeType (1.2f));
    g.setFont (uiFont (8.5f).withExtraKerningFactor (0.1f));
    g.drawText ("UP", juce::Rectangle<float> (8.0f, 152.0f, 24.0f, 11.0f), juce::Justification::centred);
}

/** Thumbnail item for the Mounting menu: the picture, the name and a short hint. */
class MountingMenuItem final : public juce::PopupMenu::CustomComponent
{
public:
    MountingMenuItem (juce::ComboBox& owner, Mounting m, juce::String itemName)
        : box (&owner), mounting (m), name (std::move (itemName))
    {
        setTitle (name);
    }

    void getIdealSize (int& w, int& h) override
    {
        w = 230;
        h = 46;
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (2.0f, 1.0f);
        const bool selected = box != nullptr && box->getSelectedItemIndex() == static_cast<int> (mounting);
        if (isItemHighlighted())
        {
            g.setColour (colour::accentDeep);
            g.fillRoundedRectangle (r, 4.0f);
        }
        if (selected)
        {
            g.setColour (colour::accent);
            g.fillRoundedRectangle (r.withWidth (3.0f).reduced (0.0f, 6.0f), 1.5f);
        }

        r.removeFromLeft (8.0f);
        auto thumb = r.removeFromLeft (52.0f).withSizeKeepingCentre (52.0f, 36.0f);
        g.setColour (colour::well);
        g.fillRoundedRectangle (thumb, 3.0f);
        g.setColour (colour::line);
        g.drawRoundedRectangle (thumb.reduced (0.5f), 3.0f, 1.0f);
        drawMountingScene (g, thumb.reduced (2.0f), mounting, mounting, 1.0f, false);

        r.removeFromLeft (10.0f);
        auto top = r.removeFromTop (r.getHeight() * 0.55f);
        g.setColour (colour::text);
        g.setFont (uiFont (13.0f, selected));
        g.drawText (name, top, juce::Justification::bottomLeft);
        g.setColour (colour::dim);
        g.setFont (uiFont (10.5f));
        g.drawText (mountingHint (mounting), r.translated (0.0f, 1.0f), juce::Justification::topLeft);
    }

private:
    juce::Component::SafePointer<juce::ComboBox> box;
    Mounting mounting;
    juce::String name;
};

} // namespace

const char* mountingHint (Mounting m)
{
    switch (m)
    {
        case Mounting::Inverted: return "Grille down, hung from above";
        case Mounting::EndFire:  return "Grille points at the source";
        case Mounting::Upright:
        default:                 return "Grille up, on a stand";
    }
}

void drawMountingScene (juce::Graphics& g, juce::Rectangle<float> area, Mounting from, Mounting to,
                        float progress, bool detailed)
{
    if (area.isEmpty())
        return;

    const auto fit = juce::RectanglePlacement (juce::RectanglePlacement::centred)
                         .getTransformToFit ({ 0.0f, 0.0f, sceneW, sceneH }, area);
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (area.getSmallestIntegerContainer());
    g.addTransform (fit);

    if (detailed)
    {
        g.setColour (colour::line.withAlpha (0.25f));
        for (float x = 0.0f; x < sceneW; x += 20.0f)
            g.drawVerticalLine (juce::roundToInt (x), 0.0f, sceneH);
        for (float y = 0.0f; y < sceneH; y += 20.0f)
            g.drawHorizontalLine (juce::roundToInt (y), 0.0f, sceneW);
        drawUp (g);
    }

    const float t = from == to ? 1.0f : ease (progress);
    const auto a = poseFor (from), b = poseFor (to);
    auto mix = [t] (float u, float v) { return u + (v - u) * t; };

    if (from != to)
        drawStand (g, from, 1.0f - t);
    drawStand (g, to, t);

    const float sourceY = mix (a.sourceY, b.sourceY);
    drawSource (g, 266.0f, sourceY);
    drawFrontArrow (g, mix (a.arrowFrom, b.arrowFrom), 244.0f, sourceY, detailed);

    {
        juce::Graphics::ScopedSaveState micState (g);
        const float flip = mix (a.flip, b.flip);
        g.addTransform (juce::AffineTransform::rotation (juce::degreesToRadians (mix (a.rotation, b.rotation)))
                            .scaled (micScale, micScale * (std::abs (flip) < 0.02f ? 0.02f : flip))
                            .translated (mix (a.x, b.x), mix (a.y, b.y)));
        drawMic (g);
    }
}

void addMountingThumbnails (juce::ComboBox& box)
{
    auto* menu = box.getRootMenu();
    if (menu == nullptr)
        return;
    for (juce::PopupMenu::MenuItemIterator it (*menu); it.next();)
    {
        auto& item = it.getItem();
        if (item.itemID >= 1 && item.itemID <= 3)
            item.customComponent = new MountingMenuItem (box, static_cast<Mounting> (item.itemID - 1), item.text);
    }
}

} // namespace sf2ui

//==============================================================================
namespace
{
const char* const mountingNames[] = { "Upright", "Inverted", "End-fire" };
constexpr double swingMs = 250.0;
}

MountingView::MountingView (juce::RangedAudioParameter& orientation)
    : param (orientation),
      attachment (orientation, [this] (float v) { parameterChanged (v); }, nullptr)
{
    setTitle ("Mounting picture");
    setTooltip ("How the mic is mounted, seen from the side with the front to the right. Click for the next mounting.");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setWantsKeyboardFocus (true);
    attachment.sendInitialUpdate();
}

void MountingView::parameterChanged (float value)
{
    const auto next = static_cast<sf2ui::Mounting> (juce::jlimit (0, 2, juce::roundToInt (value)));
    setDescription (mountingNames[static_cast<int> (next)] + juce::String (": ") + sf2ui::mountingHint (next));

    if (first || ! isShowing())
    {
        // No swing for the first picture, or while hidden.
        first = false;
        from = target = next;
        progress = 1.0f;
        repaint();
        return;
    }
    if (next == target)
        return;

    from = progress < 0.5f ? from : target;
    target = next;
    progress = 0.0f;
    startMs = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (60);
    repaint();
}

void MountingView::timerCallback()
{
    progress = static_cast<float> ((juce::Time::getMillisecondCounterHiRes() - startMs) / swingMs);
    if (progress >= 1.0f)
    {
        progress = 1.0f;
        from = target;
        stopTimer();
    }
    repaint();
}

void MountingView::selectNext()
{
    attachment.setValueAsCompleteGesture (static_cast<float> ((static_cast<int> (target) + 1) % 3));
}

void MountingView::paint (juce::Graphics& g)
{
    namespace colour = sf2ui::colour;
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colour::well);
    g.fillRoundedRectangle (r, sf2ui::space::radius);

    sf2ui::drawMountingScene (g, r.reduced (4.0f), from, target, progress, true);

    g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
    g.drawRoundedRectangle (r, sf2ui::space::radius, 1.0f);

    g.setColour (colour::accent);
    g.setFont (sf2ui::uiFont (11.0f, true));
    g.drawText (mountingNames[static_cast<int> (target)], getLocalBounds().reduced (10, 7).removeFromTop (14),
                juce::Justification::centredLeft);
}

void MountingView::mouseUp (const juce::MouseEvent& e)
{
    if (isEnabled() && e.mouseWasClicked() && getLocalBounds().contains (e.getPosition()))
        selectNext();
}

bool MountingView::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::spaceKey || key == juce::KeyPress::returnKey)
    {
        selectNext();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> MountingView::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler> (
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction (juce::AccessibilityActionType::press, [this] { selectNext(); }));
}

//==============================================================================
PatternMenu::PatternMenu (juce::RangedAudioParameter& pattern)
    : attachment (pattern, [this] (float v) { parameterChanged (v); }, nullptr)
{
    int id = 1;
    for (const auto& named : sf2::params::namedPatterns)
        box.addItem (named.name, id++);
    box.setTitle ("Polar pattern preset");
    box.setTooltip ("Jump the polar pattern to a named shape. Turn the dial for anything in between.");
    box.onChange = [this]
    {
        const int selected = box.getSelectedId();
        if (selected >= 1 && selected <= static_cast<int> (std::size (sf2::params::namedPatterns)))
            attachment.setValueAsCompleteGesture (sf2::params::namedPatterns[selected - 1].value);
    };
    addAndMakeVisible (box);
    attachment.sendInitialUpdate();
}

void PatternMenu::parameterChanged (float value)
{
    const int named = sf2::params::namedPatternIndex (value);
    if (named >= 0)
        box.setSelectedId (named + 1, juce::dontSendNotification);
    else
        box.setText ("Custom (" + juce::String (value, 2) + ")", juce::dontSendNotification);
}
