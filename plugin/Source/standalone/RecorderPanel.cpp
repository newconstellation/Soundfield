#include "RecorderPanel.h"
#include "PlayerPanel.h"

#include "../Look.h"
#include "../Parameters.h"
#include "../PluginProcessor.h"

#include <sf2/Engine.h>
#include <sf2/OutputRouting.h>

namespace sf2app
{

using namespace sf2ui;

namespace
{
const juce::Colour recordRed { 0xffff4d42 };

juce::String dot()  { return juce::String::fromUTF8 (" \xc2\xb7 "); }

juce::String prettyPath (const juce::File& f)
{
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName();
    auto path = f.getFullPathName();
    if (path.startsWith (home))
        path = "~" + path.substring (home.length());
    return path;
}

juce::String sizeText (double bytes)
{
    if (bytes >= 1.0e12) return juce::String (bytes / 1.0e12, 1) + " TB";
    if (bytes >= 1.0e9)  return juce::String (bytes / 1.0e9, bytes >= 1.0e11 ? 0 : 1) + " GB";
    return juce::String (bytes / 1.0e6, 0) + " MB";
}

juce::String hoursText (double seconds)
{
    if (seconds >= 2.0 * 3600.0) return juce::String (juce::roundToInt (seconds / 3600.0)) + " h";
    return juce::String (juce::roundToInt (seconds / 60.0)) + " min";
}

sf2::Recorder::Options optionsFor (const RecorderSettings& s, const SF2AudioProcessor& p)
{
    sf2::Recorder::Options o;
    o.folder = s.folderForToday();
    o.takeName = s.takeName;
    o.recordMic = s.recordMic;
    o.recordOutput = s.recordOutput;
    o.floatSamples = s.floatSamples;
    o.micLabel = micFileLabel (p, s.micSignal);
    o.outputLabel = outputFileLabel (p);
    o.micSetup = p.getTakeSetup (static_cast<sf2::DirectSignal> (s.micSignal)).toString();
    return o;
}

juce::String startRecording (SF2AudioProcessor& p, juce::PropertySet* props)
{
    const auto s = RecorderSettings::load (props);
    p.setRecordMicSignal (static_cast<sf2::DirectSignal> (s.micSignal));
    return p.getRecorder().start (optionsFor (s, p), p.getCurrentSampleRate(), p.getOutputLayout());
}

/** A level bar that falls back slowly. */
struct Meter
{
    float level = 0.0f;
    void feed (float peak) { level = juce::jmax (peak, level * 0.8f); }
};

void paintMeter (juce::Graphics& g, juce::Rectangle<int> area, float level)
{
    const auto r = area.toFloat();
    g.setColour (colour::well);
    g.fillRoundedRectangle (r, 3.0f);
    const float db = juce::Decibels::gainToDecibels (level, -60.0f);
    const float frac = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
    if (frac > 0.0f)
    {
        g.setColour (db > -1.0f ? colour::levelClip : (db > -12.0f ? colour::levelHot : colour::levelOk));
        g.fillRoundedRectangle (r.withWidth (r.getWidth() * frac), 3.0f);
    }
}

//==============================================================================
/** The big round Record / Stop button. */
class TransportButton final : public juce::Button
{
public:
    TransportButton() : juce::Button ("Record") { setTitle ("Record"); }

    void setRecording (bool on)
    {
        if (on != recording)
        {
            recording = on;
            setTooltip (on ? "Stop recording (Ctrl+Option+Cmd+R)" : "Start recording (Ctrl+Option+Cmd+R)");
            setTitle (on ? "Stop" : "Record");
            repaint();
        }
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat();
        const float size = juce::jmin (r.getWidth(), r.getHeight()) - 4.0f;
        auto ring = r.withSizeKeepingCentre (size, size);

        g.setColour (recordRed.withAlpha (recording ? 0.22f : 0.10f));
        g.fillEllipse (ring);
        g.setColour (recordRed.withAlpha (recording ? 0.8f : (highlighted ? 0.55f : 0.35f)));
        g.drawEllipse (ring.reduced (1.5f), 3.0f);

        auto colour = isEnabled() ? recordRed : colour::faint;
        if (down)
            colour = colour.darker (0.25f);
        g.setColour (colour);
        if (recording)
        {
            auto stop = ring.withSizeKeepingCentre (size * 0.34f, size * 0.34f);
            g.fillRoundedRectangle (stop, 6.0f);
        }
        else
        {
            g.fillEllipse (ring.reduced (size * 0.2f));
        }
    }

private:
    bool recording = false;
};

//==============================================================================
class RecorderPanel final : public juce::Component,
                            private juce::Timer
{
public:
    RecorderPanel (SF2AudioProcessor& p, juce::PropertySet* props)
        : processor (p), recorder (p.getRecorder()), properties (props), settings (RecorderSettings::load (props))
    {
        setOpaque (true);

        transport.onClick = [this]
        {
            if (recorder.isRecording())
            {
                recorder.stop();
            }
            else
            {
                save();
                notice = startRecording (processor, properties);
            }
            refresh();
        };

        takeName.setTitle ("Take name");
        takeName.setTooltip ("The start of each take's file names. The take number is added: _T01, _T02...");
        takeName.setText (settings.takeName, false);
        takeName.setInputRestrictions (60, {});
        takeName.onTextChange = [this] { settings.takeName = takeName.getText(); save(); repaint(); };
        takeName.onReturnKey = [this] { unfocusAllComponents(); };
        takeName.setFont (uiFont (14.0f));
        takeName.setIndents (8, 6);
        takeName.setColour (juce::TextEditor::backgroundColourId, colour::raised);
        takeName.setColour (juce::TextEditor::outlineColourId, colour::line);
        takeName.setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
        takeName.setColour (juce::TextEditor::textColourId, colour::text);

        chooseFolder.setButtonText ("Choose Folder...");
        chooseFolder.setTooltip ("Where takes are saved");
        chooseFolder.onClick = [this] { askForFolder(); };

        showFolder.setButtonText ("Show in Finder");
        showFolder.setTooltip ("Open the folder today's takes go in");
        showFolder.onClick = [this]
        {
            auto f = settings.folderForToday();
            if (! f.isDirectory())
                f = settings.baseFolder;
            f.createDirectory();
            f.startAsProcess();
        };

        dayFolders.setButtonText ("New folder each day");
        dayFolders.setTooltip ("Put each day's takes in a folder named by the date");
        dayFolders.setToggleState (settings.dayFolders, juce::dontSendNotification);
        dayFolders.onClick = [this] { settings.dayFolders = dayFolders.getToggleState(); save(); repaint(); };

        format.setTitle ("File format");
        format.setTooltip ("32-bit float can't clip in the file, whatever the level. 24-bit makes smaller files");
        format.addItem ("WAV (BWF)" + dot() + "32-bit float", 1);
        format.addItem ("WAV (BWF)" + dot() + "24-bit", 2);
        format.setSelectedId (settings.floatSamples ? 1 : 2, juce::dontSendNotification);
        format.onChange = [this] { settings.floatSamples = format.getSelectedId() == 1; save(); repaint(); };

        micOn.setTitle ("Record mic channels");
        micOn.setTooltip ("Record the four mic channels to a 4-channel file");
        micOn.setToggleState (settings.recordMic, juce::dontSendNotification);
        micOn.onClick = [this] { settings.recordMic = micOn.getToggleState(); save(); repaint(); };

        outOn.setTitle ("Record output");
        outOn.setTooltip ("Record the decoded output, in the current output format");
        outOn.setToggleState (settings.recordOutput, juce::dontSendNotification);
        outOn.onClick = [this] { settings.recordOutput = outOn.getToggleState(); save(); repaint(); };

        micSignal.setTitle ("Mic file signal");
        micSignal.setTooltip ("A-format raw: the capsules exactly as they arrive, to decode again later. "
                              "B-format: converted for the chosen mic (trims and polarity included; no wind filter, "
                              "spacing correction, mounting or rotation)");
        micSignal.addItem ("Raw (as it arrives)", 1);
        micSignal.addItem ("B-format AmbiX", 2);
        micSignal.addItem ("B-format FuMa", 3);
        micSignal.setSelectedId (settings.micSignal + 1, juce::dontSendNotification);
        micSignal.onChange = [this] { settings.micSignal = micSignal.getSelectedId() - 1; save(); repaint(); };

        openFolder.setButtonText ("Open Folder");
        openFolder.setTooltip ("Open the folder today's takes go in");
        openFolder.onClick = showFolder.onClick;

        for (auto* c : std::initializer_list<juce::Component*> { &transport, &takeName, &chooseFolder, &showFolder, &dayFolders,
                                                              &format, &micOn, &outOn, &micSignal, &openFolder })
            addAndMakeVisible (c);

        recorder.setMetering (true);
        setSize (960, 570);
        refresh();
        startTimerHz (15);
    }

    ~RecorderPanel() override
    {
        recorder.setMetering (false);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::shell);
        for (auto card : { transportCard, filesCard, takesCard })
        {
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card.toFloat(), 8.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (card.toFloat().reduced (0.5f), 8.0f, 1.0f);
        }
        paintTransport (g);
        paintFiles (g);
        paintTakes (g);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (20);
        transportCard = r.removeFromLeft (320);
        r.removeFromLeft (20);
        filesCard = r.removeFromTop (310);
        r.removeFromTop (20);
        takesCard = r;

        // Transport card.
        auto t = transportCard.reduced (22);
        transportHeading = t.removeFromTop (18);
        t.removeFromTop (10);
        transport.setBounds (t.removeFromTop (128).withSizeKeepingCentre (128, 128));
        t.removeFromTop (8);
        timeArea = t.removeFromTop (46);
        statusArea = t.removeFromTop (22);
        t.removeFromTop (6);
        infoArea = t.removeFromTop (18);
        t.removeFromTop (12);
        takeLabel = t.removeFromTop (18);
        takeName.setBounds (t.removeFromTop (30));
        t.removeFromTop (12);
        folderLabel = t.removeFromTop (18);
        folderArea = t.removeFromTop (30);
        t.removeFromTop (8);
        auto buttons = t.removeFromTop (28);
        chooseFolder.setBounds (buttons.removeFromLeft ((buttons.getWidth() - space::small) / 2));
        buttons.removeFromLeft (space::small);
        showFolder.setBounds (buttons);
        t.removeFromTop (10);
        dayFolders.setBounds (t.removeFromTop (24));

        // Files card.
        auto f = filesCard.reduced (22);
        auto head = f.removeFromTop (28);
        format.setBounds (head.removeFromRight (230));
        filesHeading = head;
        f.removeFromTop (12);
        micRow = f.removeFromTop (96);
        outRow = f.removeFromTop (96);
        noteArea = f;

        auto layoutRow = [] (juce::Rectangle<int> row, juce::ToggleButton& toggle)
        {
            toggle.setBounds (row.withTrimmedTop (14).removeFromTop (24).removeFromLeft (34));
        };
        layoutRow (micRow, micOn);
        layoutRow (outRow, outOn);
        micSignal.setBounds (micRow.getX() + 44, micRow.getY() + 62, 190, 26);

        // Takes card.
        auto k = takesCard.reduced (22, 18);
        auto th = k.removeFromTop (24);
        openFolder.setBounds (th.removeFromRight (110));
        takesHeading = th;
        k.removeFromTop (8);
        takesList = k;
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        for (const auto& [area, file] : revealAreas)
            if (area.contains (e.getPosition()))
            {
                file.revealToUser();
                return;
            }
        if (folderArea.contains (e.getPosition()) && ! recorder.isRecording())
            askForFolder();
    }

private:
    void save() { settings.save (properties); }

    void askForFolder()
    {
        chooser = std::make_unique<juce::FileChooser> ("Save takes in", settings.baseFolder);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe = juce::Component::SafePointer<RecorderPanel> (this)] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr || fc.getResult() == juce::File())
                                      return;
                                  safe->settings.baseFolder = fc.getResult();
                                  safe->save();
                                  safe->repaint();
                              });
    }

    void refresh()
    {
        const bool rec = recorder.isRecording();
        transport.setRecording (rec);
        for (auto* c : std::initializer_list<juce::Component*> { &takeName, &chooseFolder, &dayFolders, &format, &micOn, &outOn, &micSignal })
            c->setEnabled (! rec);
        micSignal.setEnabled (! rec && settings.recordMic);

        {
            auto existing = settings.folderForToday();
            while (! existing.isDirectory() && existing.getParentDirectory() != existing)
                existing = existing.getParentDirectory();
            freeBytes = static_cast<double> (existing.getBytesFreeOnVolume());
        }
        if (! rec)
        {
            const auto folder = settings.folderForToday();
            nextTake = sf2::Recorder::safeFileName (settings.takeName) + "_T"
                     + juce::String (sf2::Recorder::nextTakeNumber (folder, settings.takeName)).paddedLeft ('0', 2);
        }
        repaint();
    }

    void timerCallback() override
    {
        if (const auto stopped = checkRecording (processor); stopped.isNotEmpty())
            notice = stopped;

        const bool rec = recorder.isRecording();
        if (rec != shownRecording)
        {
            shownRecording = rec;
            if (rec)
                notice.clear();
            refresh();
        }

        for (int c = 0; c < sf2::Recorder::micChannels; ++c)
            micMeters[static_cast<std::size_t> (c)].feed (recorder.takeMicPeak (c));
        for (int c = 0; c < sf2::Recorder::maxOutputChannels; ++c)
            outMeters[static_cast<std::size_t> (c)].feed (recorder.takeOutputPeak (c));

        // The labels follow the output format and input format while idle.
        if (++slowTick % 8 == 0)
            refresh();
        repaint();
    }

    //==============================================================================
    void paintTransport (juce::Graphics& g)
    {
        drawHeading (g, "Transport", transportHeading);
        const bool rec = recorder.isRecording();

        g.setColour (rec ? colour::text : colour::dim);
        g.setFont (numberFont (40.0f));
        g.drawText (formatRecordTime (rec ? recorder.getSecondsRecorded() : 0.0), timeArea, juce::Justification::centred);

        g.setFont (uiFont (13.0f, rec));
        if (rec)
        {
            g.setColour (recordRed);
            const auto name = recorder.getTakes().empty() ? juce::String() : recorder.getTakes().front().name;
            g.drawText (juce::String::fromUTF8 ("\xe2\x97\x8f Recording ") + name, statusArea, juce::Justification::centred);
        }
        else if (notice.isNotEmpty())
        {
            g.setColour (colour::levelClip);
            g.drawFittedText (notice, statusArea, juce::Justification::centred, 1, 0.75f);
        }
        else
        {
            g.setColour (colour::dim);
            g.drawText ("Next: " + nextTake, statusArea, juce::Justification::centred);
        }

        const double rate = rec ? recorder.getSampleRate() : processor.getCurrentSampleRate();
        const bool isFloat = settings.floatSamples;
        g.setColour (colour::dim);
        g.setFont (uiFont (12.0f));
        g.drawText (juce::String (rate / 1000.0, std::fmod (rate, 1000.0) < 0.5 ? 0 : 1) + " kHz" + dot()
                        + (isFloat ? "32-bit float" : "24-bit"),
                    infoArea, juce::Justification::centredLeft);

        const int channels = (settings.recordMic ? sf2::Recorder::micChannels : 0)
                           + (settings.recordOutput ? processor.getRecordOutputChannels() : 0);
        const double perSecond = sf2::Recorder::bytesPerSecond (rate, juce::jmax (1, channels), isFloat);
        if (freeBytes > 0.0)
            g.drawText ("Disk: " + sizeText (freeBytes) + " free " + juce::String::fromUTF8 ("\xe2\x89\x88 ")
                            + hoursText (freeBytes / perSecond),
                        infoArea, juce::Justification::centredRight);

        g.setColour (colour::dim);
        g.setFont (uiFont (12.0f));
        g.drawText ("Take name", takeLabel, juce::Justification::centredLeft);
        g.drawText ("Save to", folderLabel, juce::Justification::centredLeft);

        g.setColour (colour::raised);
        g.fillRoundedRectangle (folderArea.toFloat(), space::radius);
        g.setColour (colour::line);
        g.drawRoundedRectangle (folderArea.toFloat().reduced (0.5f), space::radius, 1.0f);
        g.setColour (rec ? colour::dim : colour::text);
        g.setFont (uiFont (13.0f));
        g.drawFittedText (prettyPath (settings.folderForToday()), folderArea.reduced (8, 0), juce::Justification::centredLeft, 1, 0.7f);
    }

    void paintFileRow (juce::Graphics& g, juce::Rectangle<int> row, bool on, const juce::String& file,
                       const juce::String& description, const std::vector<std::pair<juce::String, float>>& meters)
    {
        g.setColour (colour::line);
        g.fillRect (row.removeFromTop (1));

        auto text = row.withTrimmedLeft (44);
        auto meterArea = text.removeFromRight (230).reduced (0, 12);
        text.removeFromRight (12);

        g.setColour (on ? colour::text : colour::faint);
        g.setFont (numberFont (13.0f));
        g.drawFittedText (file, text.getX(), row.getY() + 14, text.getWidth(), 22, juce::Justification::centredLeft, 1, 0.7f);
        g.setColour (on ? colour::dim : colour::faint);
        g.setFont (uiFont (12.0f));
        g.drawFittedText (description, text.getX(), row.getY() + 36, text.getWidth(), 22, juce::Justification::centredLeft, 1, 0.8f);

        // Meters: one row per channel, squeezed to fit.
        const int n = static_cast<int> (meters.size());
        if (n == 0)
            return;
        const int rowHeight = juce::jmax (4, juce::jmin (16, meterArea.getHeight() / n));
        auto m = meterArea.withSizeKeepingCentre (meterArea.getWidth(), rowHeight * n);
        for (const auto& [label, level] : meters)
        {
            auto line = m.removeFromTop (rowHeight);
            if (rowHeight >= 10)
            {
                g.setColour (colour::faint);
                g.setFont (numberFont (10.0f));
                g.drawText (label, line.removeFromLeft (36), juce::Justification::centredLeft);
            }
            else
            {
                line.removeFromLeft (36);
            }
            paintMeter (g, line.withSizeKeepingCentre (line.getWidth(), juce::jmax (2, juce::jmin (7, rowHeight - 3))), on ? level : 0.0f);
        }
    }

    void paintFiles (juce::Graphics& g)
    {
        drawHeading (g, "What gets recorded", filesHeading);

        const bool rec = recorder.isRecording();
        const auto take = rec && ! recorder.getTakes().empty() ? recorder.getTakes().front().name : nextTake;
        const auto micLabel = micFileLabel (processor, settings.micSignal);
        const auto outLabel = outputFileLabel (processor);

        std::vector<std::pair<juce::String, float>> mic, out;
        for (int c = 0; c < sf2::Recorder::micChannels; ++c)
            mic.emplace_back ("Ch " + juce::String (c + 1), micMeters[static_cast<std::size_t> (c)].level);

        const auto layout = processor.getOutputLayout();
        const int outs = processor.getRecordOutputChannels();
        for (int c = 0; c < outs; ++c)
        {
            auto name = juce::AudioChannelSet::getAbbreviatedChannelTypeName (layout.getTypeOfChannel (c));
            if (layout == juce::AudioChannelSet::ambisonic (1) || name.isEmpty())
                name = juce::String (c + 1);
            out.emplace_back (name, outMeters[static_cast<std::size_t> (c)].level);
        }

        const bool raw = settings.micSignal == 0;
        paintFileRow (g, micRow, settings.recordMic, take + "_Mic-" + micLabel + ".wav",
                      "4 channels" + dot() + (raw ? "the inputs as they arrive, before any processing"
                                                  : "B-format from the capsules, before mounting and rotation"),
                      mic);
        paintFileRow (g, outRow, settings.recordOutput, take + "_Out-" + outLabel + ".wav",
                      juce::String (outs) + (outs == 1 ? " channel" : " channels") + dot()
                          + processor.getOutputDescription() + ", after the limiter: exactly what you hear",
                      out);

        auto note = noteArea.withTrimmedTop (10);
        juce::String text;
        auto ledColour = colour::direct;
        if (rec && recorder.hasDropped())
        {
            text = "Some audio was dropped: the disk couldn't keep up. Try a faster drive or 24-bit.";
            ledColour = colour::levelClip;
        }
        else if (rec && recorder.outputChangedDuringTake())
        {
            text = "The output format changed during this take. The output file keeps its "
                   + juce::String (recorder.getOutputChannels()) + " channels; stop and start a new take for the new format.";
            ledColour = colour::levelHot;
        }
        else
        {
            text = "Both files start on the same sample and are written from the same audio block, so they line up "
                   "exactly in a DAW. The mic file is delayed by SF2's latency to match the output, and both carry "
                   "the same BWF timestamp.";
        }
        g.setColour (ledColour);
        g.fillEllipse (note.getX() + 1.0f, note.getY() + 6.0f, 8.0f, 8.0f);
        g.setColour (colour::dim);
        g.setFont (uiFont (12.5f));
        g.drawFittedText (text, note.withTrimmedLeft (18), juce::Justification::topLeft, 3, 1.0f);
    }

    void paintTakes (juce::Graphics& g)
    {
        drawHeading (g, "Recent takes", takesHeading);
        revealAreas.clear();

        const auto& takes = recorder.getTakes();
        auto r = takesList;
        if (takes.empty())
        {
            g.setColour (colour::faint);
            g.setFont (uiFont (13.0f));
            g.drawText ("Takes recorded since SF2 opened appear here.", r.removeFromTop (30), juce::Justification::centredLeft);
            return;
        }

        const int rowHeight = 30;
        for (std::size_t i = 0; i < takes.size() && r.getHeight() >= rowHeight; ++i)
        {
            const auto& take = takes[i];
            auto row = r.removeFromTop (rowHeight);
            g.setColour (colour::line);
            g.fillRect (row.removeFromTop (1));

            const bool live = i == 0 && recorder.isRecording();
            auto reveal = row.removeFromRight (70);
            auto files = row.removeFromRight (90);
            auto length = row.removeFromRight (90);

            g.setFont (uiFont (13.0f));
            g.setColour (live ? recordRed : colour::text);
            g.drawFittedText ((live ? juce::String::fromUTF8 ("\xe2\x97\x8f ") : juce::String()) + take.name
                                  + (take.dropped ? "  (audio dropped)" : ""),
                              row, juce::Justification::centredLeft, 1, 0.8f);

            g.setFont (numberFont (12.0f));
            g.setColour (colour::dim);
            g.drawText (formatRecordTime (live ? recorder.getSecondsRecorded() : take.seconds), length, juce::Justification::centredLeft);
            g.drawText (juce::String (take.files.size()) + (take.files.size() == 1 ? " file" : " files"), files,
                        juce::Justification::centredLeft);

            if (! take.files.isEmpty() && ! live)
            {
                g.setColour (colour::direct);
                g.setFont (uiFont (13.0f));
                g.drawText ("Reveal", reveal, juce::Justification::centredRight);
                revealAreas.emplace_back (reveal, take.files.getFirst());
            }
        }
    }

    SF2AudioProcessor& processor;
    sf2::Recorder& recorder;
    juce::PropertySet* properties;
    RecorderSettings settings;

    TransportButton transport;
    juce::TextEditor takeName;
    juce::TextButton chooseFolder, showFolder, openFolder;
    juce::ToggleButton dayFolders, micOn, outOn;
    juce::ComboBox format, micSignal;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<int> transportCard, filesCard, takesCard;
    juce::Rectangle<int> transportHeading, timeArea, statusArea, infoArea, takeLabel, folderLabel, folderArea;
    juce::Rectangle<int> filesHeading, micRow, outRow, noteArea, takesHeading, takesList;
    std::vector<std::pair<juce::Rectangle<int>, juce::File>> revealAreas;

    std::array<Meter, sf2::Recorder::micChannels> micMeters;
    std::array<Meter, sf2::Recorder::maxOutputChannels> outMeters;
    juce::String nextTake, notice;
    double freeBytes = 0.0;
    bool shownRecording = false;
    int slowTick = 0;
};

/** Record and Play tabs, switched by a two-way control at the top. */
class RecorderTabs final : public juce::Component
{
public:
    static constexpr int barHeight = 44;

    RecorderTabs (SF2AudioProcessor& p, juce::PropertySet* props, int tab)
        : properties (props), record (std::make_unique<RecorderPanel> (p, props)), play (createPlayerPanel (p, props))
    {
        setOpaque (true);
        for (auto* b : { &recordTab, &playTab })
        {
            b->setClickingTogglesState (true);
            b->setRadioGroupId (0x50);
            addAndMakeVisible (b);
        }
        recordTab.setButtonText (juce::String::fromUTF8 ("\xe2\x97\x8f  Record"));
        playTab.setButtonText (juce::String::fromUTF8 ("\xe2\x96\xb6  Play"));
        recordTab.setTooltip ("Record takes (Cmd+Shift+R)");
        playTab.setTooltip ("Play takes back through SF2 (Cmd+Shift+P)");
        // Each side only acts when it's the one turned on. (A radio group turns the other side off
        // first, and reading "is Play on?" at that moment sent a click on Record back to Play.)
        recordTab.onClick = [this] { if (recordTab.getToggleState()) show (0); };
        playTab.onClick   = [this] { if (playTab.getToggleState()) show (1); };

        addChildComponent (*record);
        addChildComponent (*play);
        const int w = juce::jmax (record->getWidth(), play->getWidth());
        const int h = juce::jmax (record->getHeight(), play->getHeight());
        setSize (w, h + barHeight);
        show (tab >= 0 ? tab : (props != nullptr ? props->getIntValue ("recorderTab", 0) : 0));
    }

    void show (int tab)
    {
        tab = juce::jlimit (0, 1, tab);
        recordTab.setToggleState (tab == 0, juce::dontSendNotification);
        playTab.setToggleState (tab == 1, juce::dontSendNotification);
        record->setVisible (tab == 0);
        play->setVisible (tab == 1);
        if (properties != nullptr)
            properties->setValue ("recorderTab", tab);
        if (auto* w = findParentComponentOfClass<juce::DocumentWindow>())
            w->setName (tab == 1 ? "Player" : "Recorder");
        if (tab == 1 && isShowing())
            play->grabKeyboardFocus();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::shell);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (barHeight).withSizeKeepingCentre (240, 28).translated (0, 6);
        recordTab.setBounds (bar.removeFromLeft (120));
        playTab.setBounds (bar);
        record->setBounds (r);
        play->setBounds (r);
    }

private:
    /** One side of the tab switch. */
    class Tab final : public juce::Button
    {
    public:
        Tab (bool left, juce::Colour c) : juce::Button ({}), isLeft (left), tint (c) {}

        void paintButton (juce::Graphics& g, bool highlighted, bool) override
        {
            auto r = getLocalBounds().toFloat().reduced (0.5f);
            const bool on = getToggleState();
            juce::Path shape;
            shape.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), space::radius, space::radius,
                                       isLeft, ! isLeft, isLeft, ! isLeft);
            g.setColour (on ? colour::raised.brighter (0.12f) : (highlighted ? colour::raised : colour::panel));
            g.fillPath (shape);
            g.setColour (colour::line);
            g.strokePath (shape, juce::PathStrokeType (1.0f));
            g.setColour (on ? tint : colour::dim);
            g.setFont (uiFont (13.0f, on));
            g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred);
        }

    private:
        bool isLeft;
        juce::Colour tint;
    };

    juce::PropertySet* properties;
    std::unique_ptr<juce::Component> record, play;
    Tab recordTab { true, recordRed }, playTab { false, colour::direct };
};

class RecorderWindow final : public juce::DocumentWindow
{
public:
    RecorderWindow (SF2AudioProcessor& p, juce::PropertySet* props, juce::LookAndFeel& look, int tab)
        : DocumentWindow ("Recorder", colour::shell, closeButton)
    {
        setUsingNativeTitleBar (true);
        tabs = new RecorderTabs (p, props, tab);
        tabs->setLookAndFeel (&look);
        setContentOwned (tabs, true);
        setResizable (false, false);
        centreWithSize (getWidth(), getHeight());
        tabs->show (tab >= 0 ? tab : (props != nullptr ? props->getIntValue ("recorderTab", 0) : 0));
    }

    ~RecorderWindow() override
    {
        if (auto* c = getContentComponent())
            c->setLookAndFeel (nullptr);
    }

    void showTab (int tab) { if (tab >= 0) tabs->show (tab); }

    void closeButtonPressed() override { delete this; }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            delete this;
            return true;
        }
        return DocumentWindow::keyPressed (key);
    }

private:
    RecorderTabs* tabs = nullptr;
};
} // namespace

//==============================================================================
juce::File RecorderSettings::defaultFolder()
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("SF2 Recordings");
}

RecorderSettings RecorderSettings::load (juce::PropertySet* props)
{
    RecorderSettings s;
    s.baseFolder = defaultFolder();
    if (props == nullptr)
        return s;

    const auto folder = props->getValue ("recorderFolder");
    if (folder.isNotEmpty() && juce::File::isAbsolutePath (folder))
        s.baseFolder = juce::File (folder);
    s.dayFolders   = props->getBoolValue ("recorderDayFolders", true);
    s.takeName     = props->getValue ("recorderTakeName", "SF2");
    s.recordMic    = props->getBoolValue ("recorderMic", true);
    s.recordOutput = props->getBoolValue ("recorderOutput", true);
    s.floatSamples = props->getBoolValue ("recorderFloat", true);
    s.micSignal    = juce::jlimit (0, 2, props->getIntValue ("recorderMicSignal", 0));
    if (s.takeName.trim().isEmpty())
        s.takeName = "SF2";
    return s;
}

void RecorderSettings::save (juce::PropertySet* props) const
{
    if (props == nullptr)
        return;
    props->setValue ("recorderFolder", baseFolder.getFullPathName());
    props->setValue ("recorderDayFolders", dayFolders);
    props->setValue ("recorderTakeName", takeName);
    props->setValue ("recorderMic", recordMic);
    props->setValue ("recorderOutput", recordOutput);
    props->setValue ("recorderFloat", floatSamples);
    props->setValue ("recorderMicSignal", micSignal);
}

juce::File RecorderSettings::folderForToday() const
{
    return dayFolders ? baseFolder.getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d")) : baseFolder;
}

juce::String micFileLabel (const SF2AudioProcessor& p, int micSignal)
{
    if (micSignal == static_cast<int> (sf2::DirectSignal::AmbiX)) return "AmbiX";
    if (micSignal == static_cast<int> (sf2::DirectSignal::FuMa))  return "FuMa";

    // Raw: whatever the mic sends.
    if (auto* v = p.apvts.getRawParameterValue (sf2::params::inputFormat))
    {
        switch (static_cast<sf2::InputFormat> (juce::roundToInt (v->load())))
        {
            case sf2::InputFormat::FuMa:  return "FuMa-in";
            case sf2::InputFormat::AmbiX: return "AmbiX-in";
            case sf2::InputFormat::AFormat: break;
        }
    }
    return "Aformat";
}

juce::String outputFileLabel (const SF2AudioProcessor& p)
{
    const auto layout = p.getOutputLayout();
    if (layout == juce::AudioChannelSet::stereo())
        if (auto* v = p.apvts.getRawParameterValue (sf2::params::stereoType))
            if (static_cast<sf2::StereoType> (juce::roundToInt (v->load())) == sf2::StereoType::Binaural)
                return "Binaural";
    if (layout == juce::AudioChannelSet::ambisonic (1))
    {
        if (auto* v = p.apvts.getRawParameterValue (sf2::params::bFormatOut))
            return v->load() > 0.5f ? "FuMa" : "AmbiX";
        return "Bformat";
    }
    return sf2::Recorder::safeFileName (p.getOutputDescription()).replaceCharacters (" ", "-");
}

void toggleRecording (SF2AudioProcessor& p, juce::PropertySet* props)
{
    auto& recorder = p.getRecorder();
    if (recorder.isRecording())
    {
        recorder.stop();
        return;
    }
    if (const auto error = startRecording (p, props); error.isNotEmpty())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't start recording", error);
}

juce::String checkRecording (SF2AudioProcessor& p)
{
    auto& recorder = p.getRecorder();
    if (recorder.isRecording() && p.getCurrentSampleRate() > 0.0
        && std::abs (p.getCurrentSampleRate() - recorder.getSampleRate()) > 0.5)
    {
        recorder.stop();
        return "Stopped: the sample rate changed";
    }
    return {};
}

juce::String formatRecordTime (double seconds)
{
    const auto s = static_cast<int> (std::floor (juce::jmax (0.0, seconds)));
    return juce::String (s / 3600).paddedLeft ('0', 2) + ":" + juce::String ((s / 60) % 60).paddedLeft ('0', 2) + ":"
         + juce::String (s % 60).paddedLeft ('0', 2);
}

//==============================================================================
RecordButton::RecordButton (SF2AudioProcessor* p)
    : juce::Button ("Record"), processor (p)
{
    setTitle ("Recorder");
    setTooltip ("Open the Recorder and Player (Cmd+Shift+R records, Cmd+Shift+P plays; Ctrl+Option+Cmd+R starts and stops a take)");
    startTimerHz (4);
}

void RecordButton::timerCallback()
{
    if (processor == nullptr)
        return;
    if (const auto stopped = checkRecording (*processor); stopped.isNotEmpty())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Recording stopped",
                                                "The audio device's sample rate changed, so the take was stopped "
                                                "and its files closed. Start a new take to carry on.");

    auto& recorder = processor->getRecorder();
    const bool rec = recorder.isRecording();
    const auto time = rec ? formatRecordTime (recorder.getSecondsRecorded()) : juce::String();
    if (rec != wasRecording || time != shownTime)
    {
        wasRecording = rec;
        shownTime = time;
        repaint();
    }
}

void RecordButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    auto area = getLocalBounds().reduced (space::small + 2, 0);

    if (! wasRecording)
    {
        g.setColour (down ? colour::raised.darker (0.2f) : colour::raised);
        g.fillRoundedRectangle (r, space::radius);
        g.setColour (highlighted ? colour::dim : colour::line);
        g.drawRoundedRectangle (r, space::radius, 1.0f);

        const auto label = juce::String ("Rec / Play");
        g.setFont (uiFont (13.0f));
        const float textWidth = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), label);
        const float total = 8.0f + space::small + textWidth;
        auto inner = area.toFloat().withSizeKeepingCentre (total, static_cast<float> (area.getHeight()));
        g.setColour (recordRed.withAlpha (isEnabled() ? 1.0f : 0.4f));
        g.fillEllipse (inner.removeFromLeft (8.0f).withSizeKeepingCentre (8.0f, 8.0f));
        inner.removeFromLeft (static_cast<float> (space::small));
        g.setColour (colour::text);
        g.drawText (label, inner, juce::Justification::centredLeft);
        return;
    }

    g.setColour (recordRed.withAlpha (down ? 0.30f : (highlighted ? 0.24f : 0.17f)));
    g.fillRoundedRectangle (r, space::radius);
    g.setColour (recordRed.withAlpha (0.75f));
    g.drawRoundedRectangle (r, space::radius, 1.0f);

    const auto led = area.removeFromLeft (8).toFloat().withSizeKeepingCentre (8.0f, 8.0f);
    const bool blink = (juce::Time::getMillisecondCounter() / 500) % 2 == 0;
    g.setColour (recordRed.withAlpha (blink ? 1.0f : 0.45f));
    g.fillEllipse (led);
    area.removeFromLeft (space::small);
    g.setColour (recordRed.brighter (0.3f));
    g.setFont (numberFont (13.0f));
    g.drawFittedText ("REC " + shownTime, area, juce::Justification::centredLeft, 1, 0.8f);
}

void showRecorder (SF2AudioProcessor& p, juce::PropertySet* props, juce::LookAndFeel& look,
                   juce::Component::SafePointer<juce::DocumentWindow>& window, int tab)
{
    if (window == nullptr)
    {
        window = new RecorderWindow (p, props, look, tab);
        window->setVisible (true);
    }
    else if (auto* w = dynamic_cast<RecorderWindow*> (window.getComponent()))
    {
        w->showTab (tab);
    }
    window->toFront (true);
}

} // namespace sf2app
