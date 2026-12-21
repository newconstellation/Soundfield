#include "PlayerPanel.h"
#include "RecorderPanel.h"

#include "../Exporter.h"
#include "../Look.h"
#include "../Parameters.h"
#include "../PluginProcessor.h"

#include <sf2/Engine.h>

namespace sf2app
{

using namespace sf2ui;

namespace
{
const juce::Colour playColour = colour::direct;
std::atomic<int> openPanels { 0 };   // Play tabs open now (the chip lets a finished take go when there are none)

juce::String dot()  { return juce::String::fromUTF8 (" \xc2\xb7 "); }
juce::String dash() { return juce::String::fromUTF8 ("\xe2\x80\x93"); }

juce::String rateText (double rate)
{
    return juce::String (rate / 1000.0, std::fmod (rate, 1000.0) < 0.5 ? 0 : 1) + " kHz";
}

juce::String badgeFor (const sf2::TakeInfo& t)
{
    if (! t.playable() && t.channels > 0 && t.channels != 4)
        return juce::String (t.channels) + " ch";
    switch (t.format)
    {
        case sf2::TakeFormat::aFormat: return "A-fmt";
        case sf2::TakeFormat::ambiX:   return "AmbiX";
        case sf2::TakeFormat::fuMa:    return "FuMa";
        case sf2::TakeFormat::unknown: break;
    }
    return "4 ch";
}

juce::String formatName (sf2::TakeFormat f)
{
    switch (f)
    {
        case sf2::TakeFormat::aFormat: return "A-format";
        case sf2::TakeFormat::ambiX:   return "B-format AmbiX";
        case sf2::TakeFormat::fuMa:    return "B-format FuMa";
        case sf2::TakeFormat::unknown: break;
    }
    return "Unknown format";
}

/** "RØDE NT-SF1 · Upright · A-format" from a take's saved setup. */
juce::String describeSetup (SF2AudioProcessor& p, const sf2::TakeInfo& t)
{
    if (! t.setup.has_value())
        return t.format == sf2::TakeFormat::unknown ? juce::String()
                                                    : formatName (t.format) + " (from the file name); mic and mounting as now";
    juce::StringArray parts;
    auto choiceText = [&p, &t] (const char* id) -> juce::String
    {
        const auto v = t.setup->get (id);
        auto* param = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (id));
        if (! v.has_value() || param == nullptr)
            return {};
        const int index = juce::jlimit (0, param->choices.size() - 1, juce::roundToInt (*v));
        return param->choices[index];
    };
    if (t.format == sf2::TakeFormat::aFormat)
        parts.add (choiceText (sf2::params::micModel));
    parts.add (choiceText (sf2::params::orientation));
    parts.add (formatName (t.format));
    parts.removeEmptyStrings();
    return parts.joinIntoString (dot());
}

/** "RØDE NT-SF1 · Upright · A-format" for the live input's mic setup. */
juce::String describeLiveSetup (SF2AudioProcessor& p)
{
    auto choiceText = [&p] (const juce::String& id) -> juce::String
    {
        auto* param = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (id));
        if (param == nullptr)
            return {};
        return param->choices[juce::jlimit (0, param->choices.size() - 1, juce::roundToInt (p.getLiveMicSetupValue (id)))];
    };
    juce::StringArray parts;
    const bool aFormat = juce::roundToInt (p.getLiveMicSetupValue (sf2::params::inputFormat)) == static_cast<int> (sf2::InputFormat::AFormat);
    if (aFormat)
        parts.add (choiceText (sf2::params::micModel));
    parts.add (choiceText (sf2::params::orientation));
    parts.add (choiceText (sf2::params::inputFormat));
    parts.removeEmptyStrings();
    return parts.joinIntoString (dot());
}

/** The newest playable take: this session's first, then today's folder. */
std::optional<sf2::TakeInfo> newestTake (SF2AudioProcessor& p, juce::PropertySet* props)
{
    auto& recorder = p.getRecorder();
    for (std::size_t i = 0; i < recorder.getTakes().size(); ++i)
    {
        if (i == 0 && recorder.isRecording())
            continue;
        for (const auto& f : recorder.getTakes()[i].files)
            if (sf2::TakeInfo::splitTakeName (f.getFileNameWithoutExtension(), "Mic").first.isNotEmpty())
                if (auto info = sf2::TakeInfo::probe (f); info.playable())
                    return info;
    }
    for (const auto& f : sf2::TakeInfo::findTakes (RecorderSettings::load (props).folderForToday()))
        if (auto info = sf2::TakeInfo::probe (f); info.playable())
            return info;
    return std::nullopt;
}

//==============================================================================
/** Round transport buttons: previous, play/pause, stop, next. */
class RoundButton final : public juce::Button
{
public:
    enum class Symbol { previous, play, stop, next };

    RoundButton (Symbol s, const juce::String& name) : juce::Button (name), symbol (s) { setTitle (name); }

    void setPlaying (bool on)
    {
        if (on != playing)
        {
            playing = on;
            setTitle (on ? "Pause" : "Play");
            setTooltip (on ? "Pause (Space)" : "Play (Space)");
            repaint();
        }
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat();
        const float size = juce::jmin (r.getWidth(), r.getHeight()) - 2.0f;
        auto circle = r.withSizeKeepingCentre (size, size);
        const bool main = symbol == Symbol::play;
        const bool enabled = isEnabled();

        if (main)
        {
            auto fill = enabled ? playColour : colour::faint;
            if (down) fill = fill.darker (0.25f);
            else if (highlighted) fill = fill.brighter (0.1f);
            g.setColour (fill);
            g.fillEllipse (circle);
        }
        else
        {
            g.setColour (down ? colour::raised.darker (0.2f) : colour::raised);
            g.fillEllipse (circle);
            g.setColour (highlighted && enabled ? colour::dim : colour::line);
            g.drawEllipse (circle.reduced (0.5f), 1.0f);
        }

        const auto ink = main ? colour::shell : (enabled ? colour::text : colour::faint);
        g.setColour (ink);
        const float s = size * (main ? 0.30f : 0.28f);
        const auto c = circle.getCentre();
        juce::Path path;
        auto triangle = [&path] (float x, float y, float w, float h, bool right)
        {
            if (right) path.addTriangle (x, y, x, y + h, x + w, y + h * 0.5f);
            else       path.addTriangle (x + w, y, x + w, y + h, x, y + h * 0.5f);
        };
        switch (symbol)
        {
            case Symbol::play:
                if (playing)
                {
                    g.fillRoundedRectangle (c.x - s * 0.62f, c.y - s * 0.75f, s * 0.42f, s * 1.5f, 2.0f);
                    g.fillRoundedRectangle (c.x + s * 0.20f, c.y - s * 0.75f, s * 0.42f, s * 1.5f, 2.0f);
                }
                else
                {
                    triangle (c.x - s * 0.55f, c.y - s * 0.8f, s * 1.45f, s * 1.6f, true);
                }
                break;
            case Symbol::stop:
                g.fillRoundedRectangle (c.x - s * 0.6f, c.y - s * 0.6f, s * 1.2f, s * 1.2f, 2.0f);
                break;
            case Symbol::previous:
                g.fillRect (c.x - s * 0.85f, c.y - s * 0.65f, s * 0.22f, s * 1.3f);
                triangle (c.x - s * 0.6f, c.y - s * 0.65f, s * 1.3f, s * 1.3f, false);
                break;
            case Symbol::next:
                triangle (c.x - s * 0.7f, c.y - s * 0.65f, s * 1.3f, s * 1.3f, true);
                g.fillRect (c.x + s * 0.63f, c.y - s * 0.65f, s * 0.22f, s * 1.3f);
                break;
        }
        if (! path.isEmpty())
            g.fillPath (path);
    }

private:
    Symbol symbol;
    bool playing = false;
};

//==============================================================================
/** A radio choice drawn as a card: a dot, a title and a line under it. */
class ChoiceCard final : public juce::Button
{
public:
    ChoiceCard (const juce::String& title, int group) : juce::Button (title)
    {
        setTitle (title);
        setClickingTogglesState (true);
        setRadioGroupId (group);
    }

    juce::String detail;

    void paintButton (juce::Graphics& g, bool highlighted, bool) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = getToggleState();
        const bool enabled = isEnabled();
        g.setColour (on ? playColour.withAlpha (0.10f) : colour::panel);
        g.fillRoundedRectangle (r, space::radius);
        g.setColour (on && enabled ? playColour.withAlpha (0.8f) : (highlighted ? colour::dim : colour::line));
        g.drawRoundedRectangle (r, space::radius, 1.0f);

        auto area = getLocalBounds().reduced (12, 8);
        auto dotArea = area.removeFromLeft (16).removeFromTop (20).toFloat().withSizeKeepingCentre (14.0f, 14.0f);
        g.setColour (on && enabled ? playColour : colour::faint);
        g.drawEllipse (dotArea, 1.6f);
        if (on)
            g.fillEllipse (dotArea.reduced (3.5f));
        area.removeFromLeft (10);

        g.setColour (enabled ? colour::text : colour::faint);
        g.setFont (uiFont (13.0f));
        g.drawFittedText (getButtonText(), area.removeFromTop (20), juce::Justification::centredLeft, 1, 0.85f);
        g.setColour (enabled ? colour::dim : colour::faint);
        g.setFont (uiFont (11.5f));
        g.drawFittedText (detail, area, juce::Justification::topLeft, 2, 0.85f);
    }
};

/** One half of a two-way switch. */
class SegmentButton final : public juce::Button
{
public:
    SegmentButton (const juce::String& name, int group, bool left) : juce::Button (name), isLeft (left)
    {
        setTitle (name);
        setClickingTogglesState (true);
        setRadioGroupId (group);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = getToggleState();
        const bool enabled = isEnabled();
        juce::Path shape;
        shape.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), space::radius, space::radius,
                                   isLeft, ! isLeft, isLeft, ! isLeft);
        // The side that's playing is filled solid, so which one you hear can't be mistaken.
        g.setColour (on ? (enabled ? playColour : colour::faint)
                        : (highlighted && enabled ? colour::raised.brighter (0.06f) : colour::raised));
        g.fillPath (shape);
        g.setColour (on ? (enabled ? playColour : colour::faint) : colour::line);
        g.strokePath (shape, juce::PathStrokeType (1.0f));
        g.setColour (on ? colour::well : (enabled ? colour::dim : colour::faint));
        g.setFont (uiFont (13.0f, on));
        auto textArea = getLocalBounds();
        if (on)
        {
            // A tick in front of the name, as on a menu.
            const auto tick = textArea.removeFromLeft (28).toFloat().withSizeKeepingCentre (10.0f, 8.0f).translated (8.0f, 0.0f);
            juce::Path p;
            p.startNewSubPath (tick.getX(), tick.getCentreY());
            p.lineTo (tick.getX() + tick.getWidth() * 0.38f, tick.getBottom());
            p.lineTo (tick.getRight(), tick.getY());
            g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            textArea.removeFromRight (14);
        }
        g.drawText (getButtonText(), textArea, juce::Justification::centred);
    }

private:
    bool isLeft;
};

//==============================================================================
/** The take's waveform: click to jump, drag to mark a loop. */
class WaveformView final : public juce::Component,
                           public juce::SettableTooltipClient
{
public:
    explicit WaveformView (sf2::Player& p) : player (p)
    {
        setTitle ("Waveform");
        setTooltip ("Click to jump there. Drag to mark a loop");
        setMouseCursor (juce::MouseCursor::IBeamCursor);
    }

    std::function<void()> onLoopChanged;

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (colour::well);
        g.fillRoundedRectangle (r, space::radius);

        const double length = player.getLength();
        if (! player.isOpen() || length <= 0.0)
        {
            g.setColour (colour::faint);
            g.setFont (uiFont (13.0f));
            g.drawText ("Pick a take from the playlist", getLocalBounds(), juce::Justification::centred);
            return;
        }

        const float w = r.getWidth();
        const float mid = r.getCentreY();
        const float half = r.getHeight() * 0.44f;
        const double pos = dragging && ! loopDrag ? dragTime : player.getPosition();
        const float playX = static_cast<float> (pos / length) * w;
        const float ready = player.getOverviewProgress();

        // Loop region.
        double loopA = player.getLoopStart(), loopB = player.getLoopEnd();
        bool loopShown = player.isLooping();
        if (dragging && loopDrag)
        {
            loopA = juce::jmin (dragStart, dragTime);
            loopB = juce::jmax (dragStart, dragTime);
            loopShown = true;
        }
        const bool wholeTake = loopA <= 0.0 && loopB >= length - 1.0e-6;
        if (loopShown && ! wholeTake)
        {
            const float a = static_cast<float> (loopA / length) * w, b = static_cast<float> (loopB / length) * w;
            g.setColour (playColour.withAlpha (0.08f));
            g.fillRect (a, r.getY(), b - a, r.getHeight());
            g.setColour (playColour.withAlpha (0.9f));
            g.fillRect (a, r.getY(), 1.5f, r.getHeight());
            g.fillRect (b - 1.5f, r.getY(), 1.5f, r.getHeight());
            g.setFont (uiFont (10.0f, true));
            g.drawText ("LOOP", juce::Rectangle<float> (a + 5.0f, r.getY() + 3.0f, 60.0f, 12.0f), juce::Justification::centredLeft);
        }

        // Bars: the loudest sample under each column.
        const int columns = juce::jmax (1, getWidth() / 3);
        for (int col = 0; col < columns; ++col)
        {
            const int firstBin = col * sf2::Player::overviewBins / columns;
            const int lastBin = juce::jmax (firstBin + 1, (col + 1) * sf2::Player::overviewBins / columns);
            float peak = 0.0f;
            for (int b = firstBin; b < lastBin; ++b)
                peak = juce::jmax (peak, player.getOverview (b));
            if (static_cast<float> (firstBin) / sf2::Player::overviewBins > ready)
                break;
            const float db = juce::Decibels::gainToDecibels (peak, -60.0f);
            const float h = juce::jmax (1.0f, half * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f));
            const float x = static_cast<float> (col * 3);
            g.setColour (x < playX ? playColour : colour::faint.withAlpha (0.8f));
            g.fillRoundedRectangle (x, mid - h, 2.0f, 2.0f * h, 1.0f);
        }
        if (ready < 1.0f)
        {
            g.setColour (colour::faint);
            g.setFont (uiFont (11.0f));
            g.drawText ("Reading the take... " + juce::String (juce::roundToInt (ready * 100.0f)) + "%",
                        getLocalBounds().reduced (8, 4), juce::Justification::bottomRight);
        }

        // Playhead.
        g.setColour (juce::Colours::white.withAlpha (0.9f));
        g.fillRect (playX - 0.75f, r.getY(), 1.5f, r.getHeight());
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! player.isOpen())
            return;
        dragging = true;
        loopDrag = false;
        dragStart = dragTime = timeAt (e.x);
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging)
            return;
        dragTime = timeAt (e.x);
        if (e.getDistanceFromDragStart() > 4)
            loopDrag = true;
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (! dragging)
            return;
        dragging = false;
        if (loopDrag)
        {
            player.setLoop (true, juce::jmin (dragStart, dragTime), juce::jmax (dragStart, dragTime));
            player.seek (player.getLoopStart());
            if (onLoopChanged)
                onLoopChanged();
        }
        else
        {
            player.seek (dragTime);
        }
        repaint();
    }

private:
    double timeAt (int x) const
    {
        return juce::jlimit (0.0, player.getLength(), player.getLength() * x / juce::jmax (1, getWidth()));
    }

    sf2::Player& player;
    bool dragging = false, loopDrag = false;
    double dragStart = 0.0, dragTime = 0.0;
};

//==============================================================================
/** One playlist row: a group heading or a take. */
struct PlaylistRow
{
    juce::String heading;            // set for a heading row
    sf2::TakeInfo take;
    bool isHeading() const { return heading.isNotEmpty(); }
};

class PlayerPanel final : public juce::Component,
                          public juce::FileDragAndDropTarget,
                          private juce::ListBoxModel,
                          private juce::Timer
{
public:
    PlayerPanel (SF2AudioProcessor& p, juce::PropertySet* props)
        : processor (p), player (p.getPlayer()), properties (props), settings (PlayerSettings::load (props)), waveform (p.getPlayer())
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        ++openPanels;

        if (player.isOpen())
            current = sf2::TakeInfo::probe (player.getFile());

        playButton.onClick = [this]
        {
            if (! player.isOpen())
            {
                if (const auto first = firstPlayableRow(); first >= 0)
                    open (rows[static_cast<std::size_t> (first)].take, true);
                return;
            }
            if (player.isPlaying()) player.pause();
            else                    player.play();
            refreshButtons();
        };
        stopButton.setTooltip ("Stop and go back to the start");
        stopButton.onClick = [this]
        {
            player.pause();
            player.seek (player.isLooping() ? player.getLoopStart() : 0.0);
            refreshButtons();
        };
        previousButton.setTooltip ("Previous take (or the start of this one)");
        previousButton.onClick = [this]
        {
            if (player.getPosition() > 2.0 || ! step (-1))
                player.seek (player.isLooping() ? player.getLoopStart() : 0.0);
        };
        nextButton.setTooltip ("Next take");
        nextButton.onClick = [this] { step (1); };

        loopButton.setClickingTogglesState (true);
        loopButton.setTooltip ("Play the marked stretch over and over (L). Drag on the waveform to mark it");
        loopButton.onClick = [this]
        {
            player.setLoop (loopButton.getToggleState(), player.getLoopStart(), player.getLoopEnd());
            refreshButtons();
        };

        playNextButton.setButtonText ("Play next take");
        playNextButton.setClickingTogglesState (true);
        playNextButton.setTooltip ("At the end of a take, carry on with the next one in the list");
        playNextButton.setToggleState (settings.playNext, juce::dontSendNotification);
        playNextButton.onClick = [this] { settings.playNext = playNextButton.getToggleState(); save(); };

        liveButton.setButtonText ("Back to Live Mic");
        liveButton.setTooltip ("Close the take: the live input and your live mic setup come back");
        liveButton.onClick = [this]
        {
            stopPlayback (processor);
            current = {};
            refreshButtons();
        };

        takeSetupCard.setTooltip ("Decode with the mic, mounting and format saved in the take (or told by its file name)");
        currentSetupCard.setTooltip ("Decode with the mic, mounting and format you use for the live input");
        (settings.useTakeSetup ? takeSetupCard : currentSetupCard).setToggleState (true, juce::dontSendNotification);
        // Each choice acts only when it's the one turned on: a radio group turns the other one off
        // first, and reading the pair at that moment could give the opposite of what was clicked.
        takeSetupCard.onClick    = [this] { if (takeSetupCard.getToggleState()) chooseDecode (true); };
        currentSetupCard.onClick = [this] { if (currentSetupCard.getToggleState()) chooseDecode (false); };
        chooseDecode = [this] (bool useTake)
        {
            if (useTake == settings.useTakeSetup)
                return;
            settings.useTakeSetup = useTake;
            save();
            if (player.isOpen())
            {
                if (useTake && hasSetup (current)) processor.applyTakeSetup (current);
                else                                processor.restoreLiveMicSetup();
            }
            syncChoices();
            repaint();
        };

        redecodeButton.setTooltip ("Hear the take's mic channels decoded now, with SF2's settings as they are");
        asRecordedButton.setTooltip ("Hear the take's output file: what you heard when it was recorded, in sync");
        (processor.isListeningAsRecorded() ? asRecordedButton : redecodeButton).setToggleState (true, juce::dontSendNotification);
        redecodeButton.onClick   = [this] { if (redecodeButton.getToggleState()) chooseListen (false); };
        asRecordedButton.onClick = [this] { if (asRecordedButton.getToggleState()) chooseListen (true); };

        exportButton.setButtonText ("Export Decode...");
        exportButton.setTooltip ("Render the take with the current settings to a new file, faster than real time");
        exportButton.onClick = [this] { exportOrCancel(); };

        exportFormat.setTitle ("Export format");
        exportFormat.setTooltip ("The output format of the exported file");
        exportFormat.addItemList (SF2AudioProcessor::getStandaloneOutputNames(), 1);
        exportFormat.setSelectedItemIndex (settings.exportFormat >= 0 ? settings.exportFormat : processor.getStandaloneOutput(),
                                           juce::dontSendNotification);
        exportFormat.onChange = [this] { settings.exportFormat = exportFormat.getSelectedItemIndex(); save(); };

        loopOnly.setButtonText ("Loop only");
        loopOnly.setTooltip ("Export just the marked loop");

        addFiles.setButtonText ("Add Files...");
        addFiles.setTooltip ("Pick WAV files (and folders) to add to the playlist. Cmd-click or Shift-click picks several. You can also drop them here");
        addFiles.onClick = [this] { askForFiles (false); };
        openFolder.setButtonText ("Add Folder...");
        openFolder.setTooltip ("Pick one or more folders: every take inside them, and in their folders, goes in the playlist");
        openFolder.onClick = [this] { askForFiles (true); };

        list.setModel (this);
        list.setRowHeight (30);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list.setOutlineThickness (0);
        list.setTitle ("Playlist");

        waveform.onLoopChanged = [this] { refreshButtons(); };

        for (auto* c : std::initializer_list<juce::Component*> { &previousButton, &playButton, &stopButton, &nextButton, &loopButton,
                                                              &playNextButton, &liveButton, &takeSetupCard, &currentSetupCard,
                                                              &redecodeButton, &asRecordedButton, &exportButton, &exportFormat,
                                                              &loopOnly, &addFiles, &openFolder, &list, &waveform })
            addAndMakeVisible (c);

        setSize (960, 600);
        rescan();
        refreshButtons();
        startTimerHz (20);
    }

    ~PlayerPanel() override
    {
        list.setModel (nullptr);
        --openPanels;
        // Closed with the take paused: give the live mic back. A playing take carries on (the
        // device strip shows it) and lets go when it ends.
        if (player.isOpen() && ! player.isPlaying())
            stopPlayback (processor);
    }

    //==============================================================================
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::shell);
        for (auto card : { nowCard, decodeCard, listCard })
        {
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card.toFloat(), 8.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (card.toFloat().reduced (0.5f), 8.0f, 1.0f);
        }
        paintNowPlaying (g);
        paintDecode (g);
        drawHeading (g, "Playlist", listHeading);
        if (dropHover)
        {
            g.setColour (playColour.withAlpha (0.8f));
            g.drawRoundedRectangle (listCard.toFloat().reduced (2.0f), 8.0f, 2.0f);
        }
        g.setColour (colour::line);
        const float dashes[] = { 4.0f, 3.0f };
        juce::Path box;
        box.addRoundedRectangle (dropArea.toFloat().reduced (0.5f), space::radius);
        juce::Path dashed;
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, box, dashes, 2);
        g.fillPath (dashed);
        const bool showAdded = addedNotice.isNotEmpty() && juce::Time::getMillisecondCounter() - addedNoticeTime < 6000;
        g.setColour (dropHover ? playColour : (showAdded ? colour::text : colour::faint));
        g.setFont (uiFont (12.0f));
        g.drawFittedText (dropHover ? juce::String ("Let go to add to the playlist")
                                    : showAdded ? addedNotice : juce::String ("Drop 4-channel WAV files or folders here"),
                          dropArea.reduced (8, 2), juce::Justification::centred, 2, 0.85f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (20);
        listCard = r.removeFromRight (330);
        r.removeFromRight (20);
        nowCard = r.removeFromTop (330);
        r.removeFromTop (20);
        decodeCard = r;

        // Now playing.
        auto n = nowCard.reduced (20);
        auto top = n.removeFromTop (62);
        timeArea = top.removeFromRight (170);
        nowHeading = top.removeFromTop (18);
        titleArea = top.removeFromTop (24);
        infoArea = top;
        n.removeFromTop (10);
        waveform.setBounds (n.removeFromTop (100));
        rulerArea = n.removeFromTop (16);
        n.removeFromTop (6);
        meterArea = n.removeFromTop (22);
        n.removeFromTop (10);
        auto transport = n.removeFromTop (60);
        previousButton.setBounds (transport.removeFromLeft (44).withSizeKeepingCentre (42, 42));
        transport.removeFromLeft (8);
        playButton.setBounds (transport.removeFromLeft (60).withSizeKeepingCentre (58, 58));
        transport.removeFromLeft (8);
        stopButton.setBounds (transport.removeFromLeft (44).withSizeKeepingCentre (42, 42));
        transport.removeFromLeft (8);
        nextButton.setBounds (transport.removeFromLeft (44).withSizeKeepingCentre (42, 42));
        transport.removeFromLeft (16);
        auto toggles = transport.withSizeKeepingCentre (transport.getWidth(), 28);
        loopButton.setBounds (toggles.removeFromLeft (140));
        liveButton.setBounds (toggles.removeFromRight (128));

        // Decode with / Listen to.
        auto d = decodeCard.reduced (20, 18);
        auto left = d.removeFromLeft ((d.getWidth() - 24) / 2);
        d.removeFromLeft (24);
        auto right = d;
        decodeHeading = left.removeFromTop (18);
        left.removeFromTop (10);
        takeSetupCard.setBounds (left.removeFromTop (56));
        left.removeFromTop (8);
        currentSetupCard.setBounds (left.removeFromTop (44));
        left.removeFromTop (6);
        decodeNote = left;

        listenHeading = right.removeFromTop (18);
        right.removeFromTop (10);
        auto seg = right.removeFromTop (30);
        redecodeButton.setBounds (seg.removeFromLeft (seg.getWidth() / 2));
        asRecordedButton.setBounds (seg);
        right.removeFromTop (4);
        listenNote = right.removeFromTop (34);
        right.removeFromTop (6);
        exportLabel = right.removeFromTop (16);
        right.removeFromTop (6);
        auto ex = right.removeFromTop (28);
        exportButton.setBounds (ex.removeFromLeft (ex.getWidth() / 2 - 4));
        ex.removeFromLeft (8);
        exportFormat.setBounds (ex);
        right.removeFromTop (6);
        auto ex2 = right.removeFromTop (22);
        loopOnly.setBounds (ex2.removeFromLeft (110));
        exportStatus = ex2;

        // Playlist.
        auto l = listCard.reduced (16, 18);
        auto lh = l.removeFromTop (26);
        openFolder.setBounds (lh.removeFromRight (96));
        lh.removeFromRight (6);
        addFiles.setBounds (lh.removeFromRight (96));
        listHeading = lh;
        l.removeFromTop (8);
        dropArea = l.removeFromBottom (44);
        l.removeFromBottom (10);
        playNextButton.setBounds (l.removeFromBottom (24));
        l.removeFromBottom (8);
        list.setBounds (l);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::spaceKey)
        {
            playButton.triggerClick();
            return true;
        }
        if (key.getTextCharacter() == 'l' || key.getTextCharacter() == 'L')
        {
            if (player.isOpen())
                loopButton.triggerClick();
            return true;
        }
        return false;
    }

    //==============================================================================
    // Drop files and folders on the panel.
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        for (const auto& path : files)
            if (const juce::File f (path); f.isDirectory() || f.hasFileExtension ("wav"))
                return true;
        return false;
    }
    void fileDragMove (const juce::StringArray&, int, int) override { if (! dropHover) { dropHover = true; repaint(); } }
    void fileDragEnter (const juce::StringArray&, int, int) override { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropHover = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override
    {
        dropHover = false;
        juce::Array<juce::File> list_;
        for (const auto& path : files)
            list_.add (juce::File (path));
        addToPlaylist (list_);
    }

private:
    //==============================================================================
    void save() { settings.save (properties); }

    static bool hasSetup (const sf2::TakeInfo& t) { return t.setup.has_value() || t.format != sf2::TakeFormat::unknown; }

    void open (const sf2::TakeInfo& take, bool play)
    {
        const bool keepPlaying = play || player.isPlaying();
        notice = openTake (processor, properties, take, keepPlaying);
        if (notice.isEmpty())
            current = take;
        if (current.reference == juce::File())
        {
            processor.setListenAsRecorded (false);
            redecodeButton.setToggleState (true, juce::dontSendNotification);
        }
        refreshButtons();
        list.repaint();
    }

    /** Opens the take `delta` rows away in the playlist. */
    bool step (int delta)
    {
        int index = currentRow();
        for (int i = index + delta; i >= 0 && i < static_cast<int> (rows.size()); i += delta)
        {
            const auto& row = rows[static_cast<std::size_t> (i)];
            if (! row.isHeading() && row.take.playable())
            {
                open (row.take, false);
                return true;
            }
        }
        return false;
    }

    int currentRow() const
    {
        if (! player.isOpen())
            return -1;
        for (int i = 0; i < static_cast<int> (rows.size()); ++i)
            if (! rows[static_cast<std::size_t> (i)].isHeading() && rows[static_cast<std::size_t> (i)].take.mic == player.getFile())
                return i;
        return -1;
    }

    int firstPlayableRow() const
    {
        for (int i = 0; i < static_cast<int> (rows.size()); ++i)
            if (! rows[static_cast<std::size_t> (i)].isHeading() && rows[static_cast<std::size_t> (i)].take.playable())
                return i;
        return -1;
    }

    void askForFiles (bool foldersOnly)
    {
        auto start = RecorderSettings::load (properties).baseFolder;
        if (! start.isDirectory())
            start = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        chooser = std::make_unique<juce::FileChooser> (foldersOnly ? "Add folders to the playlist" : "Add takes to the playlist",
                                                       start, foldersOnly ? juce::String() : juce::String ("*.wav;*.WAV"));
        const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectMultipleItems
                        | juce::FileBrowserComponent::canSelectDirectories
                        | (foldersOnly ? 0 : juce::FileBrowserComponent::canSelectFiles);
        chooser->launchAsync (flags,
                              [safe = juce::Component::SafePointer<PlayerPanel> (this)] (const juce::FileChooser& fc)
                              {
                                  if (safe != nullptr && ! fc.getResults().isEmpty())
                                      safe->addToPlaylist (fc.getResults());
                              });
    }

    void addToPlaylist (const juce::Array<juce::File>& files)
    {
        // Folders are searched all the way down (a whole recordings folder with its day folders
        // works). A take's output file is left out: it plays as the take's "As recorded".
        constexpr int maxAdded = 200;
        juce::Array<juce::File> wavs;
        auto addWav = [&wavs] (const juce::File& f)
        {
            if (wavs.size() < maxAdded && ! wavs.contains (f))
                wavs.add (f);
        };
        for (const auto& f : files)
        {
            if (f.isDirectory())
            {
                for (const auto& entry : juce::RangedDirectoryIterator (f, true, "*.wav", juce::File::findFiles))
                    if (! sf2::TakeInfo::splitTakeName (entry.getFile().getFileNameWithoutExtension(), "Out").first.isNotEmpty())
                        addWav (entry.getFile());
            }
            else if (f.hasFileExtension ("wav"))
            {
                addWav (f);
            }
        }

        if (wavs.isEmpty())
        {
            showAdded ("No WAV files found in what you added");
            return;
        }

        // Newest first, in the order they were picked.
        for (int i = wavs.size(); --i >= 0;)
        {
            settings.addedFiles.removeString (wavs[i].getFullPathName());
            settings.addedFiles.insert (0, wavs[i].getFullPathName());
        }
        while (settings.addedFiles.size() > maxAdded)
            settings.addedFiles.remove (settings.addedFiles.size() - 1);
        save();
        rescan();

        // Show where they went: select the first one (it may be listed under a recording folder).
        for (int i = 0; i < static_cast<int> (rows.size()); ++i)
        {
            if (! rows[static_cast<std::size_t> (i)].isHeading() && rows[static_cast<std::size_t> (i)].take.mic == wavs.getFirst())
            {
                list.selectRow (i);
                list.scrollToEnsureRowIsOnscreen (i);
                break;
            }
        }
        showAdded (wavs.size() == 1 ? "Added " + wavs.getFirst().getFileName()
                                    : "Added " + juce::String (wavs.size()) + " files"
                                          + (wavs.size() >= maxAdded ? " (the most it takes at once)" : juce::String()));
    }

    void chooseListen (bool asRecorded)
    {
        processor.setListenAsRecorded (asRecorded && player.getReferenceFile() != juce::File());
        syncChoices();
        repaint();
    }

    void showAdded (const juce::String& text)
    {
        addedNotice = text;
        addedNoticeTime = juce::Time::getMillisecondCounter();
        repaint (dropArea);
    }

    /** The radio buttons follow what's really happening, which the menus, the Stream Deck and
        Back to Live Mic can change without going through them. */
    void syncChoices()
    {
        auto set = [] (juce::Button& b, bool on)
        {
            if (b.getToggleState() != on)
                b.setToggleState (on, juce::dontSendNotification);
        };
        const bool recorded = processor.isListeningAsRecorded();
        set (asRecordedButton, recorded);
        set (redecodeButton, ! recorded);
        set (takeSetupCard, settings.useTakeSetup);
        set (currentSetupCard, ! settings.useTakeSetup);
    }

    /** Rebuilds the playlist: this session's takes, the recent recording folders, added files. */
    void rescan()
    {
        rows.clear();
        juce::Array<juce::File> seen;
        auto addGroup = [&] (const juce::String& heading, const juce::Array<juce::File>& files)
        {
            bool headed = false;
            for (const auto& f : files)
            {
                if (seen.contains (f))
                    continue;
                seen.add (f);
                if (! headed)
                {
                    rows.push_back ({ heading, {} });
                    headed = true;
                }
                rows.push_back ({ {}, sf2::TakeInfo::probe (f) });
            }
        };

        auto& recorder = processor.getRecorder();
        juce::Array<juce::File> session;
        for (std::size_t i = 0; i < recorder.getTakes().size(); ++i)
        {
            if (i == 0 && recorder.isRecording())
                continue;
            for (const auto& f : recorder.getTakes()[i].files)
                if (sf2::TakeInfo::splitTakeName (f.getFileNameWithoutExtension(), "Mic").first.isNotEmpty())
                    session.add (f);
        }
        addGroup ("This session" + dot() + "recent takes", session);

        const auto rs = RecorderSettings::load (properties);
        juce::Array<juce::File> folders;
        folders.add (rs.folderForToday());
        if (rs.dayFolders && rs.baseFolder.isDirectory())
        {
            auto days = rs.baseFolder.findChildFiles (juce::File::findDirectories, false);
            std::sort (days.begin(), days.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName() > b.getFileName(); });
            for (const auto& d : days)
                if (folders.size() < 4 && ! folders.contains (d))
                    folders.add (d);
        }
        for (const auto& folder : folders)
        {
            auto takes = sf2::TakeInfo::findTakes (folder);
            while (takes.size() > 40)
                takes.removeLast();
            addGroup (prettyFolder (folder), takes);
        }

        juce::Array<juce::File> added;
        for (const auto& path : settings.addedFiles)
            if (juce::File::isAbsolutePath (path))
                added.add (juce::File (path));
        addGroup ("Added files", added);

        shownTakeCount = recorder.getTakes().size();
        shownRecording = recorder.isRecording();
        list.updateContent();
        list.repaint();
    }

    static juce::String prettyFolder (const juce::File& f)
    {
        const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName();
        auto path = f.getFullPathName();
        if (path.startsWith (home))
            path = "~" + path.substring (home.length());
        // Keep the end of a long path: the date folder is what matters.
        if (path.length() > 38)
            path = juce::String::fromUTF8 ("\xe2\x80\xa6") + path.getLastCharacters (37);
        return path;
    }

    //==============================================================================
    // ListBoxModel.
    int getNumRows() override { return static_cast<int> (rows.size()); }

    void paintListBoxItem (int index, juce::Graphics& g, int width, int height, bool) override
    {
        if (! juce::isPositiveAndBelow (index, static_cast<int> (rows.size())))
            return;
        const auto& row = rows[static_cast<std::size_t> (index)];
        auto r = juce::Rectangle<int> (0, 0, width, height);

        if (row.isHeading())
        {
            g.setColour (colour::faint);
            g.setFont (uiFont (10.5f, true));
            g.drawText (row.heading.toUpperCase(), r.withTrimmedLeft (6).withTrimmedTop (8), juce::Justification::centredLeft);
            return;
        }

        const auto& t = row.take;
        const bool now = player.isOpen() && t.mic == player.getFile();
        if (now)
        {
            g.setColour (playColour.withAlpha (0.12f));
            g.fillRoundedRectangle (r.toFloat().reduced (0.0f, 1.0f), 5.0f);
        }
        else
        {
            g.setColour (colour::line.withAlpha (0.6f));
            g.fillRect (r.removeFromTop (1));
        }

        auto marker = r.removeFromLeft (20);
        auto length = r.removeFromRight (58);
        auto badge = r.removeFromRight (54).reduced (2, 7);
        r.removeFromRight (6);

        if (now)
        {
            g.setColour (playColour);
            juce::Path tri;
            const auto c = marker.toFloat().getCentre().translated (2.0f, 0.0f);
            if (player.isPlaying())
                tri.addTriangle (c.x - 4.0f, c.y - 5.0f, c.x - 4.0f, c.y + 5.0f, c.x + 5.0f, c.y);
            else
            {
                tri.addRectangle (c.x - 4.0f, c.y - 4.5f, 3.0f, 9.0f);
                tri.addRectangle (c.x + 1.0f, c.y - 4.5f, 3.0f, 9.0f);
            }
            g.fillPath (tri);
        }
        else if (! t.playable())
        {
            g.setColour (colour::levelHot);
            g.setFont (uiFont (12.0f, true));
            g.drawText ("!", marker, juce::Justification::centred);
        }

        const auto textColour = ! t.playable() ? colour::faint : (now ? playColour : colour::text);
        g.setColour (textColour);
        if (t.playable())
        {
            g.setFont (uiFont (13.0f));
            g.drawFittedText (t.name, r, juce::Justification::centredLeft, 1, 0.8f);
        }
        else
        {
            g.setFont (uiFont (12.5f));
            g.drawFittedText (t.name, r.removeFromTop (height / 2 + 2).withTrimmedTop (2), juce::Justification::centredLeft, 1, 0.8f);
            g.setColour (colour::levelHot.withAlpha (0.8f));
            g.setFont (uiFont (10.5f));
            g.drawFittedText (t.problem, r, juce::Justification::centredLeft, 1, 0.8f);
        }

        g.setColour (now ? playColour : colour::line);
        g.drawRoundedRectangle (badge.toFloat(), 3.0f, 1.0f);
        g.setColour (now ? playColour : colour::dim);
        g.setFont (numberFont (10.5f));
        g.drawText (badgeFor (t), badge, juce::Justification::centred);

        g.setColour (colour::dim);
        g.setFont (numberFont (12.0f));
        g.drawText (formatPlayTime (t.seconds()).upToLastOccurrenceOf (".", false, false), length, juce::Justification::centredRight);
    }

    void listBoxItemClicked (int index, const juce::MouseEvent&) override
    {
        if (! juce::isPositiveAndBelow (index, static_cast<int> (rows.size())))
            return;
        const auto& row = rows[static_cast<std::size_t> (index)];
        if (row.isHeading())
            return;
        if (! row.take.playable())
        {
            notice = row.take.name + ": " + row.take.problem;
            repaint();
            return;
        }
        if (player.isOpen() && row.take.mic == player.getFile())
            return;
        open (row.take, false);
    }

    void listBoxItemDoubleClicked (int index, const juce::MouseEvent&) override
    {
        if (juce::isPositiveAndBelow (index, static_cast<int> (rows.size())))
            if (const auto& row = rows[static_cast<std::size_t> (index)]; ! row.isHeading() && row.take.playable())
                open (row.take, true);
    }

    void deleteKeyPressed (int index) override
    {
        // Removes an added file from the list (never deletes the file).
        if (! juce::isPositiveAndBelow (index, static_cast<int> (rows.size())))
            return;
        const auto path = rows[static_cast<std::size_t> (index)].take.mic.getFullPathName();
        if (settings.addedFiles.contains (path))
        {
            settings.addedFiles.removeString (path);
            save();
            rescan();
        }
    }

    juce::String getTooltipForRow (int index) override
    {
        if (! juce::isPositiveAndBelow (index, static_cast<int> (rows.size())) || rows[static_cast<std::size_t> (index)].isHeading())
            return {};
        const auto& t = rows[static_cast<std::size_t> (index)].take;
        return t.mic.getFullPathName() + (t.playable() ? "\nClick to load, double-click to play" : "\n" + t.problem);
    }

    //==============================================================================
    void refreshButtons()
    {
        const bool open = player.isOpen();
        playButton.setPlaying (open && player.isPlaying());
        for (auto* b : std::initializer_list<juce::Component*> { &stopButton, &loopButton, &liveButton })
            b->setEnabled (open);
        previousButton.setEnabled (open);
        nextButton.setEnabled (firstPlayableRow() >= 0);
        loopButton.setToggleState (open && player.isLooping(), juce::dontSendNotification);

        const double a = player.getLoopStart(), b = player.getLoopEnd();
        const bool whole = ! open || (a <= 0.0 && b >= player.getLength() - 1.0e-6);
        loopButton.setButtonText (whole ? "Loop whole take"
                                        : "Loop " + formatPlayTime (a).upToLastOccurrenceOf (".", false, false) + dash()
                                              + formatPlayTime (b).upToLastOccurrenceOf (".", false, false));
        loopOnly.setEnabled (open && player.isLooping() && ! whole);

        const bool hasRef = open && player.getReferenceFile() != juce::File();
        asRecordedButton.setEnabled (hasRef);
        redecodeButton.setEnabled (open);
        takeSetupCard.setEnabled (true);
        takeSetupCard.detail = open ? (hasSetup (current) ? describeSetup (processor, current) : "Nothing saved in this file: the live setup is used")
                                    : "Loaded when a take opens";
        currentSetupCard.detail = describeLiveSetup (processor);
        syncChoices();
        exportButton.setEnabled (open || exporter.isRunning());
        exportFormat.setEnabled (! exporter.isRunning());
        repaint();
    }

    void timerCallback() override
    {
        if (player.takeFinished())
        {
            if (! settings.playNext || ! stepAndPlay())
                player.seek (player.isLooping() ? player.getLoopStart() : 0.0);
            refreshButtons();
        }
        if (player.takeUnderrun())
            notice = "The disk fell behind for a moment";

        auto& recorder = processor.getRecorder();
        if (recorder.getTakes().size() != shownTakeCount || recorder.isRecording() != shownRecording)
            rescan();

        for (int c = 0; c < sf2::Player::micChannels; ++c)
            meters[static_cast<std::size_t> (c)] = juce::jmax (player.takePeak (c), meters[static_cast<std::size_t> (c)] * 0.8f);

        if (exporter.isRunning())
        {
            exportText = "Exporting... " + juce::String (juce::roundToInt (exporter.getProgress() * 100.0f)) + "%";
        }
        else
        {
            juce::String error;
            juce::File file;
            if (exporter.takeResult (error, file))
            {
                exportText = error.isEmpty() ? "Saved " + file.getFileName() : error;
                exportFailed = error.isNotEmpty();
                exportedFile = error.isEmpty() ? file : juce::File();
                exportButton.setButtonText ("Export Decode...");
                if (error.isEmpty())
                    rescan();
            }
        }

        const bool playing = player.isPlaying();
        if (playing != shownPlaying || player.isOpen() != shownOpen || exporter.isRunning() != shownExporting)
        {
            shownPlaying = playing;
            shownOpen = player.isOpen();
            shownExporting = exporter.isRunning();
            refreshButtons();
            list.repaint();
        }
        syncChoices();
        if (const auto live = describeLiveSetup (processor); live != currentSetupCard.detail)
        {
            currentSetupCard.detail = live;
            currentSetupCard.repaint();
        }
        repaint (nowCard);
        repaint (decodeCard);
        if (addedNotice.isNotEmpty() && juce::Time::getMillisecondCounter() - addedNoticeTime >= 6000)
        {
            addedNotice.clear();
            repaint (dropArea);
        }
    }

    bool stepAndPlay()
    {
        if (! step (1))
            return false;
        player.play();
        return true;
    }

    void exportOrCancel()
    {
        if (exporter.isRunning())
        {
            exporter.cancel();
            exportText = "Cancelled";
            exportButton.setButtonText ("Export Decode...");
            refreshButtons();
            return;
        }
        if (! player.isOpen())
            return;

        const int index = juce::jmax (0, exportFormat.getSelectedItemIndex());
        const auto names = SF2AudioProcessor::getStandaloneOutputNames();
        sf2::Exporter::Job job;
        job.mic = player.getFile();
        job.layout = SF2AudioProcessor::getStandaloneOutputLayout (index);
        job.params = processor.getEngineParams();
        job.params.liveMode = false;   // the best quality: there's no one waiting on the latency
        constexpr int binauralIndex = 2, stereoIndex = 1;
        if (index == binauralIndex)
            job.params.stereoType = sf2::StereoType::Binaural;
        else if (index == stereoIndex && job.params.stereoType == sf2::StereoType::Binaural)
            job.params.stereoType = sf2::StereoType::Coincident;
        job.shotgun = processor.isShotgunOn();
        if (auto* v = processor.apvts.getRawParameterValue (sf2::params::bFormatOut))
            job.bFormatFuMa = v->load() > 0.5f;
        job.sofa = processor.getSofaFile();
        job.floatSamples = RecorderSettings::load (properties).floatSamples;

        const bool loop = loopOnly.isEnabled() && loopOnly.getToggleState();
        if (loop)
        {
            job.start = static_cast<juce::int64> (player.getLoopStart() * player.getFileSampleRate());
            job.length = static_cast<juce::int64> ((player.getLoopEnd() - player.getLoopStart()) * player.getFileSampleRate());
        }

        auto label = names[index];
        if (job.layout == juce::AudioChannelSet::ambisonic (1))
            label = job.bFormatFuMa ? "FuMa" : "AmbiX";
        label = sf2::Recorder::safeFileName (label).replaceCharacters (" ", "-");

        auto folder = job.mic.getParentDirectory();
        if (! folder.hasWriteAccess())
            folder = RecorderSettings::load (properties).folderForToday();
        folder.createDirectory();
        const auto base = sf2::Recorder::safeFileName (current.name.isNotEmpty() ? current.name : job.mic.getFileNameWithoutExtension())
                        + "_Export-" + label + (loop ? "-loop" : "");
        job.out = folder.getChildFile (base + ".wav");
        for (int n = 2; job.out.exists(); ++n)
            job.out = folder.getChildFile (base + "-" + juce::String (n) + ".wav");
        job.description = "SF2 export (" + label + ") of " + job.mic.getFileName();

        exportFailed = false;
        exportedFile = juce::File();
        exportText = "Exporting...";
        exportButton.setButtonText ("Cancel Export");
        exporter.start (job);
        refreshButtons();
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        setMouseCursor (exportStatus.contains (e.getPosition()) && exportedFile.existsAsFile()
                            ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (exportStatus.contains (e.getPosition()) && exportedFile.existsAsFile())
            exportedFile.revealToUser();
    }

    //==============================================================================
    void paintNowPlaying (juce::Graphics& g)
    {
        drawHeading (g, "Now playing", nowHeading);
        const bool open = player.isOpen();

        g.setColour (open ? colour::text : colour::faint);
        g.setFont (uiFont (17.0f));
        g.drawFittedText (open ? current.name : juce::String ("Nothing loaded"), titleArea, juce::Justification::centredLeft, 1, 0.8f);

        g.setFont (numberFont (11.5f));
        juce::String info;
        auto infoColour = colour::dim;
        if (notice.isNotEmpty())
        {
            info = notice;
            infoColour = colour::levelHot;
        }
        else if (open)
        {
            info = player.getFile().getFileName() + dot() + "4 ch" + dot() + rateText (player.getFileSampleRate());
            const double device = processor.getCurrentSampleRate();
            if (std::abs (device - player.getFileSampleRate()) > 0.5)
                info << juce::String::fromUTF8 (" \xe2\x86\x92 ") << rateText (device);
            info << dot() << current.recorded.formatted ("%d %b %Y %H:%M");
        }
        else
        {
            info = "Click a take to load it, double-click to play. The take stands in for the live mic until you close it.";
        }
        g.setColour (infoColour);
        g.drawFittedText (info, infoArea, juce::Justification::centredLeft, 1, 0.75f);

        g.setColour (open ? colour::text : colour::faint);
        g.setFont (numberFont (34.0f));
        g.drawText (formatPlayTime (open ? player.getPosition() : 0.0), timeArea.withTrimmedBottom (20), juce::Justification::topRight);
        g.setColour (colour::dim);
        g.setFont (numberFont (12.0f));
        g.drawText ("of " + formatPlayTime (open ? player.getLength() : 0.0), timeArea.withTrimmedTop (42), juce::Justification::topRight);

        // Ruler.
        if (open && player.getLength() > 0.0)
        {
            g.setColour (colour::faint);
            g.setFont (numberFont (10.0f));
            const auto w = waveform.getBounds();
            for (int i = 0; i <= 5; ++i)
            {
                const double t = player.getLength() * i / 5.0;
                const int x = w.getX() + w.getWidth() * i / 5;
                auto label = formatPlayTime (t).upToLastOccurrenceOf (".", false, false);
                const auto just = i == 0 ? juce::Justification::centredLeft : (i == 5 ? juce::Justification::centredRight : juce::Justification::centred);
                const int lw = 60;
                const int lx = i == 0 ? x : (i == 5 ? x - lw : x - lw / 2);
                g.drawText (label, lx, rulerArea.getY(), lw, rulerArea.getHeight(), just);
            }
        }

        // Input meters.
        static const char* labels[] = { "Ch 1", "Ch 2", "Ch 3", "Ch 4" };
        auto m = meterArea;
        const int each = (m.getWidth() - 3 * 12) / 4;
        for (int c = 0; c < 4; ++c)
        {
            auto cell = m.removeFromLeft (each);
            m.removeFromLeft (12);
            g.setColour (colour::faint);
            g.setFont (numberFont (10.0f));
            g.drawText (labels[c], cell.removeFromLeft (34), juce::Justification::centredLeft);
            auto bar = cell.withSizeKeepingCentre (cell.getWidth(), 6).toFloat();
            g.setColour (colour::well);
            g.fillRoundedRectangle (bar, 3.0f);
            const float db = juce::Decibels::gainToDecibels (meters[static_cast<std::size_t> (c)], -60.0f);
            const float frac = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            if (frac > 0.0f)
            {
                g.setColour (db > -1.0f ? colour::levelClip : (db > -12.0f ? colour::levelHot : colour::levelOk));
                g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * frac), 3.0f);
            }
        }
    }

    void paintDecode (juce::Graphics& g)
    {
        drawHeading (g, "Decode with", decodeHeading);
        drawHeading (g, "Listen to", listenHeading);

        const bool open = player.isOpen();
        const bool recorded = open && processor.isListeningAsRecorded();
        g.setFont (uiFont (11.5f));
        if (recorded)
        {
            // The decode choice can't be heard while the output file plays.
            g.setColour (colour::levelHot);
            g.drawFittedText ("You're hearing the take as recorded, so this choice and the sound settings make no difference until you switch Listen to back to Decoded now.",
                              decodeNote, juce::Justification::topLeft, 3, 0.9f);
        }
        else
        {
            g.setColour (colour::dim);
            g.drawFittedText ("Sound settings (pattern, orientation, width, presets, A/B) stay live, so you can change them while it plays.",
                              decodeNote, juce::Justification::topLeft, 3, 0.9f);
        }

        // Say in words which one is playing.
        juce::String listen;
        if (! open)
            listen = "Nothing playing. \"As recorded\" plays a take's output file in sync, to compare with a new decode.";
        else if (recorded)
            listen = "Now hearing: " + player.getReferenceFile().getFileName() + ", as recorded.";
        else if (player.getReferenceFile() == juce::File())
            listen = "Now hearing: the mic channels, decoded now. This take has no output file to compare with.";
        else
            listen = "Now hearing: the mic channels, decoded now with SF2's settings.";
        if (recorded)
        {
            const int fmt = processor.getRecordOutputChannels();
            if (fmt != player.getReferenceChannels())
                listen << " It has " << player.getReferenceChannels() << " channels; the output format now has " << fmt << ".";
        }
        g.setColour (open ? colour::text : colour::dim);
        g.drawFittedText (listen, listenNote, juce::Justification::topLeft, 2, 0.85f);

        g.setColour (colour::dim);
        g.setFont (uiFont (12.0f));
        g.drawText ("Make a new file from this take", exportLabel, juce::Justification::centredLeft);

        g.setFont (uiFont (11.5f));
        if (exportedFile.existsAsFile() && ! exporter.isRunning())
        {
            // Saved next to the take: say so, with a link that shows it in Finder.
            auto r = exportStatus;
            g.setColour (playColour);
            const auto linkArea = r.removeFromRight (96);
            g.drawText ("Show in Finder", linkArea, juce::Justification::centredRight);
            g.fillRect (linkArea.getRight() - juce::GlyphArrangement::getStringWidthInt (uiFont (11.5f), "Show in Finder"),
                        linkArea.getCentreY() + 7, juce::GlyphArrangement::getStringWidthInt (uiFont (11.5f), "Show in Finder"), 1);
            g.setColour (colour::dim);
            g.drawFittedText ("Saved next to the take", r, juce::Justification::centredLeft, 1, 0.8f);
        }
        else
        {
            g.setColour (exportFailed ? colour::levelClip : colour::dim);
            g.drawFittedText (exportText.isNotEmpty() ? exportText : juce::String ("Saved next to the take"),
                              exportStatus, juce::Justification::centredLeft, 1, 0.8f);
        }
    }

    SF2AudioProcessor& processor;
    sf2::Player& player;
    juce::PropertySet* properties;
    PlayerSettings settings;
    sf2::TakeInfo current;
    std::vector<PlaylistRow> rows;

    WaveformView waveform;
    RoundButton previousButton { RoundButton::Symbol::previous, "Previous" }, playButton { RoundButton::Symbol::play, "Play" },
                stopButton { RoundButton::Symbol::stop, "Stop" }, nextButton { RoundButton::Symbol::next, "Next" };
    juce::TextButton loopButton, liveButton;
    juce::ToggleButton playNextButton, loopOnly;
    ChoiceCard takeSetupCard { "Mic setup saved with the take", 0x51 }, currentSetupCard { "Live mic setup", 0x51 };
    SegmentButton redecodeButton { "Decoded now", 0x52, true }, asRecordedButton { "As recorded", 0x52, false };
    juce::TextButton exportButton, addFiles, openFolder;
    juce::ComboBox exportFormat;
    juce::ListBox list;
    std::unique_ptr<juce::FileChooser> chooser;
    sf2::Exporter exporter;

    juce::Rectangle<int> nowCard, decodeCard, listCard;
    juce::Rectangle<int> nowHeading, titleArea, infoArea, timeArea, rulerArea, meterArea;
    juce::Rectangle<int> decodeHeading, decodeNote, listenHeading, listenNote, exportLabel, exportStatus;
    juce::Rectangle<int> listHeading, dropArea;

    std::array<float, sf2::Player::micChannels> meters {};
    juce::String notice, exportText, addedNotice;
    juce::uint32 addedNoticeTime = 0;
    std::function<void (bool)> chooseDecode;
    juce::File exportedFile;
    bool exportFailed = false, dropHover = false;
    std::size_t shownTakeCount = 0;
    bool shownRecording = false, shownPlaying = false, shownOpen = false, shownExporting = false;
};
} // namespace

//==============================================================================
PlayerSettings PlayerSettings::load (juce::PropertySet* props)
{
    PlayerSettings s;
    if (props == nullptr)
        return s;
    s.useTakeSetup = props->getBoolValue ("playerTakeSetup", true);
    s.playNext     = props->getBoolValue ("playerPlayNext", false);
    s.exportFormat = props->getIntValue ("playerExportFormat", -1);
    s.addedFiles   = juce::StringArray::fromLines (props->getValue ("playerAddedFiles"));
    s.addedFiles.removeEmptyStrings();
    return s;
}

void PlayerSettings::save (juce::PropertySet* props) const
{
    if (props == nullptr)
        return;
    props->setValue ("playerTakeSetup", useTakeSetup);
    props->setValue ("playerPlayNext", playNext);
    props->setValue ("playerExportFormat", exportFormat);
    props->setValue ("playerAddedFiles", addedFiles.joinIntoString ("\n"));
}

juce::String formatPlayTime (double seconds)
{
    seconds = juce::jmax (0.0, seconds);
    const auto tenths = static_cast<juce::int64> (std::floor (seconds * 10.0));
    const auto s = tenths / 10;
    juce::String t;
    if (s >= 3600)
        t << juce::String (s / 3600) << ":" << juce::String ((s / 60) % 60).paddedLeft ('0', 2);
    else
        t << juce::String ((s / 60) % 60).paddedLeft ('0', 2);
    t << ":" << juce::String (s % 60).paddedLeft ('0', 2) << "." << juce::String (tenths % 10);
    return t;
}

juce::String openTake (SF2AudioProcessor& p, juce::PropertySet* props, const sf2::TakeInfo& take, bool play)
{
    if (! take.playable())
        return take.name + ": " + take.problem;
    auto& player = p.getPlayer();
    if (const auto error = player.open (take.mic, take.reference); error.isNotEmpty())
        return error;

    const auto settings = PlayerSettings::load (props);
    if (settings.useTakeSetup && (take.setup.has_value() || take.format != sf2::TakeFormat::unknown))
        p.applyTakeSetup (take);
    else
        p.restoreLiveMicSetup();
    if (take.reference == juce::File())
        p.setListenAsRecorded (false);
    if (play)
        player.play();
    return {};
}

void togglePlayback (SF2AudioProcessor& p, juce::PropertySet* props)
{
    auto& player = p.getPlayer();
    if (player.isOpen())
    {
        if (player.isPlaying()) player.pause();
        else                    player.play();
        return;
    }
    if (const auto take = newestTake (p, props))
    {
        if (const auto error = openTake (p, props, *take, true); error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't play the take", error);
        return;
    }
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Nothing to play",
                                            "There are no takes yet. Record one, or add files in File > Player.");
}

void stopPlayback (SF2AudioProcessor& p)
{
    p.getPlayer().close();
    p.setListenAsRecorded (false);
    p.restoreLiveMicSetup();
}

std::unique_ptr<juce::Component> createPlayerPanel (SF2AudioProcessor& p, juce::PropertySet* props)
{
    return std::make_unique<PlayerPanel> (p, props);
}

//==============================================================================
PlaybackChip::PlaybackChip (SF2AudioProcessor* p)
    : juce::Button ("Playback"), processor (p)
{
    setTitle ("Playback");
    setTooltip ("A take is standing in for the live mic. Click to open the player");
    startTimerHz (5);
}

void PlaybackChip::timerCallback()
{
    if (processor == nullptr)
        return;
    auto& player = processor->getPlayer();

    // A take that played to its end with the player closed lets go of the input.
    if (player.isOpen() && ! player.isPlaying() && player.hasReadToEnd() && player.getBufferedSamples() == 0
        && openPanels.load() == 0)
        stopPlayback (*processor);

    const bool open = player.isOpen();
    const bool isPlaying = open && player.isPlaying();
    auto label = open ? player.getFile().getFileNameWithoutExtension() : juce::String();
    if (const auto take = sf2::TakeInfo::splitTakeName (label, "Mic").first; take.isNotEmpty())
        label = take;

    if (open != shown)
    {
        shown = open;
        if (onShowChange)
            onShowChange (open);
    }
    if (isPlaying != playing || label != name)
    {
        playing = isPlaying;
        name = label;
        repaint();
    }
}

void PlaybackChip::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (playColour.withAlpha (down ? 0.28f : (highlighted ? 0.22f : 0.15f)));
    g.fillRoundedRectangle (r, space::radius);
    g.setColour (playColour.withAlpha (0.8f));
    g.drawRoundedRectangle (r, space::radius, 1.0f);

    auto area = getLocalBounds().reduced (space::small + 2, 0);
    auto icon = area.removeFromLeft (10).toFloat().withSizeKeepingCentre (10.0f, 10.0f);
    g.setColour (playColour);
    if (playing)
    {
        juce::Path tri;
        tri.addTriangle (icon.getX(), icon.getY(), icon.getX(), icon.getBottom(), icon.getRight(), icon.getCentreY());
        g.fillPath (tri);
    }
    else
    {
        g.fillRect (icon.withWidth (3.5f));
        g.fillRect (icon.withTrimmedLeft (6.5f));
    }
    area.removeFromLeft (space::small);
    g.setFont (uiFont (13.0f, true));
    g.drawFittedText ((playing ? "Playback" : "Paused") + dot() + name, area, juce::Justification::centredLeft, 1, 0.75f);
}

} // namespace sf2app
