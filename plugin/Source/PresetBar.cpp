#include "PresetBar.h"
#include "Look.h"

namespace sf2ui
{
namespace
{
    using sf2::presets::Manager;

    void showError (const juce::String& message)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Preset", message);
    }

    void saveWithName (Manager& presets, const juce::String& name, juce::Component* parent)
    {
        const auto file = Manager::getUserFolder().getChildFile (juce::File::createLegalFileName (name.trim())
                                                                 + sf2::presets::fileSuffix);
        auto doSave = [&presets, name]
        {
            juce::String error;
            if (! presets.saveAs (name, error))
                showError (error);
        };

        if (! file.existsAsFile())
        {
            doSave();
            return;
        }

        auto options = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon)
                           .withTitle ("Replace preset?")
                           .withMessage ("A preset called \"" + name.trim() + "\" already exists. Replace it?")
                           .withButton ("Replace", 1).withButton ("Cancel", 0).withAssociatedComponent (parent);
        juce::AlertWindow::showAsync (options, [doSave] (int result)
        {
            if (result == 1)
                doSave();
        });
    }
} // namespace

//==============================================================================
void askToSavePresetAs (Manager& presets, juce::Component* parent)
{
    auto* window = new juce::AlertWindow ("Save Preset", "Name the preset. It is saved with SF2's presets, "
                                          "for the plug-ins and the app.", juce::MessageBoxIconType::NoIcon, parent);
    window->addTextEditor ("name", presets.isCurrentUserPreset() ? presets.getCurrentName() : juce::String(), "Name");
    window->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    if (auto* editor = window->getTextEditor ("name"))
        editor->selectAll();

    juce::Component::SafePointer<juce::Component> safeParent (parent);
    window->enterModalState (true, juce::ModalCallbackFunction::create ([window, &presets, safeParent] (int result)
    {
        const auto name = window->getTextEditorContents ("name").trim();
        if (result == 1 && name.isNotEmpty())
            saveWithName (presets, name, safeParent.getComponent());
    }), true);
}

void savePreset (Manager& presets, juce::Component* parent)
{
    if (! presets.isCurrentUserPreset() || ! presets.save())
        askToSavePresetAs (presets, parent);
}

void askToImportPreset (Manager& presets, std::unique_ptr<juce::FileChooser>& chooser)
{
    chooser = std::make_unique<juce::FileChooser> ("Open an SF2 preset", Manager::getUserFolder(),
                                                   juce::String ("*") + sf2::presets::fileSuffix);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [&presets] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file == juce::File())
            return;
        juce::String error;
        if (! presets.loadFile (file, error))
            showError (error);
    });
}

juce::PopupMenu buildPresetMenu (Manager& presets, juce::Component* parent, std::unique_ptr<juce::FileChooser>& chooser)
{
    juce::PopupMenu m;
    const auto& entries = presets.refresh();
    const auto current = presets.getCurrentName();
    const bool user = presets.isCurrentUserPreset();

    m.addSectionHeader ("Factory");
    bool anyUser = false;
    for (const auto& e : entries)
    {
        if (! e.isFactory() && ! anyUser)
        {
            m.addSectionHeader ("Yours");
            anyUser = true;
        }
        const bool ticked = e.name == current && e.isFactory() != user;
        m.addItem (e.name, true, ticked, [&presets, e] { presets.load (e); });
    }

    juce::Component::SafePointer<juce::Component> safeParent (parent);
    m.addSeparator();
    m.addItem ("Save", user, false, [&presets, safeParent] { savePreset (presets, safeParent.getComponent()); });
    m.addItem ("Save As...", [&presets, safeParent] { askToSavePresetAs (presets, safeParent.getComponent()); });
    m.addItem (user ? "Delete \"" + current + "\"..." : juce::String ("Delete"), user, false, [&presets, current, safeParent]
    {
        auto options = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon)
                           .withTitle ("Delete preset?")
                           .withMessage ("Delete \"" + current + "\"? This can't be undone.")
                           .withButton ("Delete", 1).withButton ("Cancel", 0).withAssociatedComponent (safeParent.getComponent());
        juce::AlertWindow::showAsync (options, [&presets] (int result)
        {
            if (result == 1)
                presets.deleteCurrent();
        });
    });
    m.addSeparator();
    m.addItem ("Open Preset File...", [&presets, &chooser] { askToImportPreset (presets, chooser); });
    m.addItem ("Show Presets Folder", [] { Manager::getUserFolder().revealToUser(); });
    m.addSeparator();
    m.addItem ("Include Mic Setup When Loading", true, presets.getLoadsSetup(),
               [&presets] { presets.setLoadsSetup (! presets.getLoadsSetup()); });
    return m;
}

//==============================================================================
/** The preset name, drawn like a drop-down, with a star for unsaved changes. */
class PresetBar::NameButton final : public juce::Button
{
public:
    NameButton() : Button ("Preset")
    {
        setTitle ("Preset");
        setTooltip ("Presets: pick one, or save the current settings. A star means unsaved changes.");
    }

    void setName (const juce::String& n, bool modified)
    {
        if (n == text && modified == star)
            return;
        text = n;
        star = modified;
        setDescription (n.isEmpty() ? juce::String ("No preset") : n + (star ? " (changed)" : ""));
        repaint();
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        auto fill = colour::well;
        if (down)             fill = fill.brighter (0.04f);
        else if (highlighted) fill = fill.brighter (0.08f);
        g.setColour (fill);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);

        juce::Path chevron;
        const float cx = r.getRight() - 14.0f, cy = r.getCentreY();
        chevron.startNewSubPath (cx - 4.0f, cy - 2.0f);
        chevron.lineTo (cx, cy + 2.0f);
        chevron.lineTo (cx + 4.0f, cy - 2.0f);
        g.setColour (colour::dim);
        g.strokePath (chevron, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        auto area = getLocalBounds().reduced (10, 0).withTrimmedRight (20);
        g.setFont (uiFont (13.0f, true));
        if (text.isEmpty())
        {
            g.setColour (colour::faint);
            g.drawText ("No preset", area, juce::Justification::centredLeft);
            return;
        }
        if (star)
        {
            g.setColour (colour::accent);
            g.drawText ("*", area.removeFromRight (10), juce::Justification::centredRight);
        }
        g.setColour (colour::text);
        g.drawFittedText (text, area, juce::Justification::centredLeft, 1, 0.8f);
    }

private:
    juce::String text;
    bool star = false;
};

//==============================================================================
PresetBar::PresetBar (Manager& m)
    : presets (m), name (std::make_unique<NameButton>())
{
    previous.setButtonText (juce::CharPointer_UTF8 ("\xe2\x80\xb9"));   // single angle quotes
    next.setButtonText (juce::CharPointer_UTF8 ("\xe2\x80\xba"));
    previous.setTitle ("Previous preset");
    next.setTitle ("Next preset");
    previous.setTooltip ("Previous preset");
    next.setTooltip ("Next preset");
    previous.onClick = [this] { presets.step (-1); };
    next.onClick = [this] { presets.step (1); };

    name->onClick = [this] { showMenu(); };

    save.setTooltip ("Save the current settings over this preset, or as a new one");
    save.onClick = [this] { savePreset (presets, this); };

    for (auto* b : { &slotA, &slotB })
    {
        b->setClickingTogglesState (false);
        b->setTooltip ("A/B compare: two sets of settings to switch between. "
                       "The controls show the lit one; switching fades over in a few milliseconds.");
    }
    slotA.setTitle ("Slot A");
    slotB.setTitle ("Slot B");
    slotA.onClick = [this] { presets.selectSlot (0); };
    slotB.onClick = [this] { presets.selectSlot (1); };
    slotA.setConnectedEdges (juce::Button::ConnectedOnRight);
    slotB.setConnectedEdges (juce::Button::ConnectedOnLeft);

    copy.setTooltip ("Copy the lit slot's settings to the other slot");
    copy.onClick = [this] { presets.copyActiveToOther(); };

    for (auto* c : std::initializer_list<juce::Component*> { &previous, &next, name.get(), &save, &slotA, &slotB, &copy })
        addAndMakeVisible (*c);

    presets.addChangeListener (this);
    presets.refresh();
    refresh();
}

PresetBar::~PresetBar()
{
    presets.removeChangeListener (this);
}

void PresetBar::refresh()
{
    name->setName (presets.getCurrentName(), presets.isModified());
    const int slot = presets.getActiveSlot();
    slotA.setToggleState (slot == 0, juce::dontSendNotification);
    slotB.setToggleState (slot == 1, juce::dontSendNotification);
    const auto copyText = "Copy " + Manager::slotName (slot) + juce::String (juce::CharPointer_UTF8 (" \xe2\x86\x92 ")) + Manager::slotName (1 - slot);
    if (copy.getButtonText() != copyText)
    {
        copy.setButtonText (copyText);
        copy.setTitle ("Copy " + Manager::slotName (slot) + " to " + Manager::slotName (1 - slot));
    }
}

void PresetBar::showMenu()
{
    buildPresetMenu (presets, this, chooser)
        .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (name.get()).withMinimumWidth (name->getWidth()));
}

void PresetBar::paint (juce::Graphics&) {}

void PresetBar::resized()
{
    auto r = getLocalBounds().withSizeKeepingCentre (getWidth(), 28);
    copy.setBounds (r.removeFromRight (78));
    r.removeFromRight (space::unit);
    slotB.setBounds (r.removeFromRight (34));
    slotA.setBounds (r.removeFromRight (34));
    r.removeFromRight (space::medium);
    previous.setBounds (r.removeFromLeft (26));
    r.removeFromLeft (2);
    next.setBounds (r.removeFromLeft (26));
    r.removeFromLeft (space::unit);
    save.setBounds (r.removeFromRight (52));
    r.removeFromRight (space::unit);
    name->setBounds (r);
}

} // namespace sf2ui
