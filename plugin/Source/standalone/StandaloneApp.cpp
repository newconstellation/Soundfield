// SF2's standalone app (JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP). JUCE's stock app puts an
// "Options" button in the title bar and keeps the input muted behind a yellow banner. SF2 exists to
// listen to a mic, so this app opens unmuted, puts the input and output choices in a strip under the
// plug-in, gives the Mac a proper menu bar, and asks for microphone access up front.

#include <juce_audio_plugin_client/juce_audio_plugin_client.h>

#if JucePlugin_Build_Standalone && JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

#include "ControlCommands.h"
#include "DeviceBar.h"
#include "MicPermission.h"
#include "../Look.h"
#include "../PluginProcessor.h"
#include "../PresetBar.h"

namespace sf2app
{

namespace command
{
    enum : juce::CommandID
    {
        about = 0x5f2001,
        audioSettings,
        openPreset,
        savePreset,
        resetToDefault,
        muteInput,
        savePresetAs
    };
}

//==============================================================================
/** The plug-in's editor with the device strip under it. */
class AppContent final : public juce::Component,
                         private juce::ComponentListener
{
public:
    AppContent (juce::StandalonePluginHolder& h, juce::LookAndFeel& look)
        : holder (h),
          bar (h.deviceManager, h.getMuteInputValue(), [this, &look] { showAudioSettings (holder.deviceManager, look); })
    {
        bar.setLookAndFeel (&look);
        addAndMakeVisible (bar);
        createEditor();
    }

    ~AppContent() override
    {
        deleteEditor();
        bar.setLookAndFeel (nullptr);
    }

    void createEditor()
    {
        auto* processor = holder.processor.get();
        editor.reset (processor->hasEditor() ? processor->createEditorAndMakeActive()
                                             : new juce::GenericAudioProcessorEditor (*processor));
        editor->setResizable (true, false);   // the window's own edge resizes it; a corner grip would sit on the strip
        addAndMakeVisible (editor.get());
        setSize (editor->getWidth(), editor->getHeight() + DeviceBar::height);
        resized();
    }

    void deleteEditor()
    {
        if (editor != nullptr)
        {
            holder.processor->editorBeingDeleted (editor.get());
            editor = nullptr;
        }
    }

    /** The smallest and largest the window's content may be. */
    std::pair<juce::Point<int>, juce::Point<int>> sizeLimits() const
    {
        if (editor != nullptr)
            if (auto* c = editor->getConstrainer())
                return { { c->getMinimumWidth(), c->getMinimumHeight() + DeviceBar::height },
                         { c->getMaximumWidth(), c->getMaximumHeight() + DeviceBar::height } };
        return { { 400, 300 }, { 4000, 3000 } };
    }

    void resized() override
    {
        auto r = getLocalBounds();
        bar.setBounds (r.removeFromBottom (DeviceBar::height));
        if (editor != nullptr)
            editor->setBounds (r);
    }

private:
    juce::StandalonePluginHolder& holder;
    DeviceBar bar;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
};

//==============================================================================
class MainWindow final : public juce::DocumentWindow,
                         public juce::ApplicationCommandTarget,
                         public juce::MenuBarModel
{
public:
    MainWindow (const juce::String& name, std::unique_ptr<juce::StandalonePluginHolder> h, juce::PropertySet& props)
        : DocumentWindow (name, sf2ui::colour::shell, allButtons),
          holder (std::move (h)),
          settings (props)
    {
        setUsingNativeTitleBar (true);
        setLookAndFeel (&look);

        commands.registerAllCommandsForTarget (this);
        commands.setFirstCommandTarget (this);
        addKeyListener (commands.getKeyMappings());
        setApplicationCommandManagerToWatch (&commands);

        installContent();
        setResizable (true, false);

       #if JUCE_MAC
        appleMenu.addCommandItem (&commands, command::about);
        appleMenu.addSeparator();
        appleMenu.addCommandItem (&commands, command::audioSettings);
        juce::MenuBarModel::setMacMainMenu (this, &appleMenu);
       #else
        setMenuBar (this);
       #endif

        const auto saved = settings.getValue ("windowState");
        if (saved.isEmpty() || ! restoreWindowStateFromString (saved))
            centreWithSize (getWidth(), getHeight());
    }

    ~MainWindow() override
    {
        settings.setValue ("windowState", getWindowStateAsString());
       #if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu (nullptr);
       #else
        setMenuBar (nullptr);
       #endif
        holder->stopPlaying();
        clearContentComponent();
        holder = nullptr;
        setLookAndFeel (nullptr);
    }

    juce::StandalonePluginHolder& getHolder() { return *holder; }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

    //==============================================================================
    juce::StringArray getMenuBarNames() override { return { "File", "Presets", "Audio", "Control" }; }

    juce::PopupMenu getMenuForIndex (int, const juce::String& menuName) override
    {
        juce::PopupMenu m;
        if (menuName == "File")
        {
            m.addCommandItem (&commands, command::savePreset);
            m.addCommandItem (&commands, command::savePresetAs);
            m.addCommandItem (&commands, command::openPreset);
            m.addSeparator();
            m.addCommandItem (&commands, command::resetToDefault);
           #if ! JUCE_MAC
            m.addSeparator();
            m.addCommandItem (&commands, juce::StandardApplicationCommandIDs::quit);
           #endif
        }
        else if (menuName == "Presets")
        {
            if (auto* p = sf2Processor())
                m = sf2ui::buildPresetMenu (p->presets, this, presetChooser);
        }
        else if (menuName == "Audio")
        {
            auto& dm = holder->deviceManager;
            const auto setup = dm.getAudioDeviceSetup();

            if (auto* type = dm.getCurrentDeviceTypeObject())
            {
                auto deviceMenu = [&] (bool input, const juce::String& current)
                {
                    juce::PopupMenu sub;
                    for (const auto& name : type->getDeviceNames (input))
                        sub.addItem (name, true, name == current, [&dm, input, name] { DeviceBar::selectDevice (dm, input, name); });
                    if (sub.getNumItems() == 0)
                        sub.addItem ("None found", false, false, nullptr);
                    return sub;
                };
                m.addSubMenu ("Input Device", deviceMenu (true, setup.inputDeviceName));
                m.addSubMenu ("Output Device", deviceMenu (false, setup.outputDeviceName));
                m.addSeparator();
            }
            if (auto* p = sf2Processor())
                m.addSubMenu ("Mic Direct Outs", directOutsMenu (*p, dm));
            m.addSeparator();
            m.addCommandItem (&commands, command::muteInput);
            m.addSeparator();
            m.addCommandItem (&commands, command::audioSettings);
        }
        else if (menuName == "Control")
        {
            m = control::buildMenu (commands);
        }
        return m;
    }

    void menuItemSelected (int, int) override {}

    /** Where the four raw mic channels go, on the device's own output numbers. */
    static juce::PopupMenu directOutsMenu (SF2AudioProcessor& p, juce::AudioDeviceManager& dm)
    {
        constexpr int four = sf2::DirectOuts::numChannels;
        int firstDeviceOut = 0;
        if (auto* device = dm.getCurrentAudioDevice())
            firstDeviceOut = juce::jmax (0, device->getActiveOutputChannels().findNextSetBit (0));

        const int outs = p.getTotalNumOutputChannels();       // outputs SF2 has open on the device
        const int mainSpan = juce::jmin (p.getStandaloneMainSpan(), outs);
        const int current = p.getStandaloneDirectOuts();

        auto range = [firstDeviceOut] (int first)
        {
            return "Out " + juce::String (firstDeviceOut + first + 1) + "-" + juce::String (firstDeviceOut + first + four);
        };

        juce::PopupMenu sub;
        sub.addItem ("Off", true, current == SF2AudioProcessor::directOutsOff,
                     [&p] { p.setStandaloneDirectOuts (SF2AudioProcessor::directOutsOff); });

        const int after = p.getStandaloneMainSpan();
        const bool afterFits = after + four <= outs;
        sub.addItem ("After the Main Output (" + range (after) + ")"
                         + (afterFits ? juce::String() : "  (needs " + juce::String (after + four) + " outputs)"),
                     true, current == SF2AudioProcessor::directOutsAfterMain,
                     [&p] { p.setStandaloneDirectOuts (SF2AudioProcessor::directOutsAfterMain); });

        if (outs > four)
        {
            sub.addSeparator();
            sub.addSectionHeader ("Fixed outputs");
            for (int first = 1; first + four <= outs; ++first)
            {
                const bool overlaps = first < mainSpan;
                sub.addItem (range (first) + (overlaps ? "  (overlaps the main output)" : ""), ! overlaps, current == first,
                             [&p, first] { p.setStandaloneDirectOuts (first); });
            }
        }

        sub.addSeparator();
        sub.addItem ("The four mic inputs, untouched and delayed to line up with the main output", false, false, nullptr);
        return sub;
    }

    //==============================================================================
    juce::ApplicationCommandTarget* getNextCommandTarget() override { return nullptr; }

    void getAllCommands (juce::Array<juce::CommandID>& ids) override
    {
        ids.addArray ({ command::about, command::audioSettings, command::openPreset, command::savePreset,
                        command::savePresetAs, command::resetToDefault, command::muteInput });
        ids.addArray (control::allCommands());
    }

    void getCommandInfo (juce::CommandID id, juce::ApplicationCommandInfo& info) override
    {
        using juce::ModifierKeys;
        if (control::isControlCommand (id))
        {
            control::getInfo (id, info, sf2Processor());
            return;
        }

        switch (id)
        {
            case command::about:
                info.setInfo ("About SF2", "Version and credits", "App", 0);
                break;
            case command::audioSettings:
               #if JUCE_MAC
                info.setInfo ("Settings...", "Audio devices, channels, sample rate and buffer size", "App", 0);
                info.addDefaultKeypress (',', ModifierKeys::commandModifier);
               #else
                info.setInfo ("Audio Settings...", "Audio devices, channels, sample rate and buffer size", "Audio", 0);
               #endif
                break;
            case command::openPreset:
                info.setInfo ("Open Preset File...", "Load an SF2 preset file from anywhere", "File", 0);
                info.addDefaultKeypress ('o', ModifierKeys::commandModifier);
                info.setActive (sf2Processor() != nullptr);
                break;
            case command::savePreset:
                info.setInfo ("Save Preset", "Save over the current preset, or as a new one", "File", 0);
                info.addDefaultKeypress ('s', ModifierKeys::commandModifier);
                info.setActive (sf2Processor() != nullptr);
                break;
            case command::savePresetAs:
                info.setInfo ("Save Preset As...", "Save the current settings as a new preset", "File", 0);
                info.addDefaultKeypress ('s', ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
                info.setActive (sf2Processor() != nullptr);
                break;
            case command::resetToDefault:
                info.setInfo ("Reset to Default Settings", "Put every control back to its default", "File", 0);
                break;
            case command::muteInput:
                info.setInfo ("Mute Input", "Silence the mic", "Audio", 0);
                info.setTicked (holder->getMuteInputValue().getValue());
                info.addDefaultKeypress ('m', ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
                break;
            default:
                break;
        }
    }

    bool perform (const InvocationInfo& info) override
    {
        if (control::isControlCommand (info.commandID))
        {
            auto* p = sf2Processor();
            const bool done = p != nullptr && control::perform (info.commandID, *p);
            commands.commandStatusChanged();   // ticks for Live mode, the limiter and A/B
            return done;
        }

        switch (info.commandID)
        {
            case command::about:          showAbout(); return true;
            case command::audioSettings:  showAudioSettings (holder->deviceManager, look); return true;
            case command::openPreset:
            case command::savePreset:
            case command::savePresetAs:
            {
                auto* p = sf2Processor();
                if (p == nullptr)
                    return false;
                if (info.commandID == command::openPreset)  sf2ui::askToImportPreset (p->presets, presetChooser);
                if (info.commandID == command::savePreset)  sf2ui::savePreset (p->presets, this);
                if (info.commandID == command::savePresetAs) sf2ui::askToSavePresetAs (p->presets, this);
                return true;
            }
            case command::resetToDefault: resetToDefault(); return true;
            case command::muteInput:
            {
                auto& v = holder->getMuteInputValue();
                v = ! static_cast<bool> (v.getValue());
                commands.commandStatusChanged();
                return true;
            }
            default:
                return false;
        }
    }

    juce::ApplicationCommandManager commands;

private:
    SF2AudioProcessor* sf2Processor() const
    {
        return holder != nullptr ? dynamic_cast<SF2AudioProcessor*> (holder->processor.get()) : nullptr;
    }

    void installContent()
    {
        auto* content = new AppContent (*holder, look);
        setContentOwned (content, true);
        const auto [minSize, maxSize] = content->sizeLimits();
        setResizeLimits (minSize.x, minSize.y, maxSize.x, maxSize.y);   // native title bar: no frame to add
    }

    void resetToDefault()
    {
        holder->stopPlaying();
        clearContentComponent();
        holder->deletePlugin();
        if (auto* props = holder->settings.get())
            props->removeValue ("filterState");
        holder->createPlugin();
        installContent();
        holder->startPlaying();
    }

    void showAbout()
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "SF2 " JucePlugin_VersionString,
            "Ambisonic microphone decoder for A-format and B-format mics.\n\n"
            "The same engine as the SF2 VST3 and Audio Unit plug-ins.");
    }

    sf2ui::Look look;
    std::unique_ptr<juce::StandalonePluginHolder> holder;
    juce::PropertySet& settings;
    juce::PopupMenu appleMenu;
    std::unique_ptr<juce::FileChooser> presetChooser;
};

//==============================================================================
class App final : public juce::JUCEApplication
{
public:
    App()
    {
        // Same settings file as JUCE's stock app, so earlier SF2 app settings carry over.
        juce::PropertiesFile::Options options;
        options.applicationName     = JucePlugin_Name;
        options.filenameSuffix      = ".settings";
        options.osxLibrarySubFolder = "Application Support";
       #if JUCE_LINUX || JUCE_BSD
        options.folderName          = "~/.config";
       #endif
        properties.setStorageParameters (options);
    }

    const juce::String getApplicationName() override    { return JucePlugin_Name; }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void anotherInstanceStarted (const juce::String&) override
    {
        if (window != nullptr)
            window->toFront (true);
    }

    void initialise (const juce::String&) override
    {
        auto& settings = *properties.getUserSettings();

        // Listening is the point of the app, so the input starts live (Mute input is one click away).
        if (! settings.containsKey ("shouldMuteInput"))
            settings.setValue ("shouldMuteInput", false);

        auto holder = std::make_unique<juce::StandalonePluginHolder> (&settings, false);
        auto* holderPtr = holder.get();

        // JUCE opens only as many outputs as the plug-in's default bus (stereo). Open them all the
        // first time, so 5.1, 7.1.4 and B-format reach the interface; later the user's choice stands.
        if (! settings.getBoolValue ("outputsOpened") && holder->deviceManager.getCurrentAudioDevice() != nullptr)
        {
            DeviceBar::selectOutputs (holder->deviceManager, 0);
            settings.setValue ("outputsOpened", true);
        }
        window = std::make_unique<MainWindow> (getApplicationName(), std::move (holder), settings);
        window->setVisible (true);

        // macOS hands an app silence from the mic until the user allows it, and only asks once.
        // Ask now, and reopen the device once allowed so the input comes alive without a restart.
        if (mic::access() == mic::Access::notAsked)
        {
            mic::request ([this, holderPtr] (bool granted)
            {
                if (granted && window != nullptr && &window->getHolder() == holderPtr)
                {
                    auto& dm = holderPtr->deviceManager;
                    dm.closeAudioDevice();
                    dm.restartLastAudioDevice();
                }
            });
        }
    }

    void shutdown() override
    {
        if (window != nullptr)
            window->getHolder().savePluginState();
        window = nullptr;
        properties.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (window != nullptr)
            window->getHolder().savePluginState();

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
            juce::Timer::callAfterDelay (100, [] { if (auto* app = getInstance()) app->systemRequestedQuit(); });
        else
            quit();
    }

private:
    juce::ApplicationProperties properties;
    std::unique_ptr<MainWindow> window;
};

} // namespace sf2app

juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication() { return new sf2app::App(); }

#endif
