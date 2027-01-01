#include "Amp.h"
#include "AudioMemory.h"
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

namespace
{
using namespace juce;
using fjord::AmpProcessor;

// JUCE handles the native audio settings dialog, the player and the plug-in window.
// Keep its exit-time snapshot in a separate PropertySet: after a failed open
// it can refer to an automatically selected fallback device.
class BlessedHolder final : public StandalonePluginHolder, private ChangeListener
{
public:
    BlessedHolder (PropertySet& session, PropertiesFile& preferences)
        : StandalonePluginHolder (&session, false), saved (preferences)
    {
        connectPanel();
        deviceManager.addChangeListener (this);
        updateDevice (true);
    }

    ~BlessedHolder() override
    {
        deviceManager.removeChangeListener (this);
        // A close immediately after an ASIO control-panel edit may beat
        // the pending asynchronous device-change notification.
        if (ready) fjord::AudioMemory::remember (saved, deviceManager, false);
        saveInput();
    }

    void createPlugin() override
    {
        StandalonePluginHolder::createPlugin();
        connectPanel();
        updateDevice (false);
    }

    void valueChanged (Value& value) override
    {
        StandalonePluginHolder::valueChanged (value);
        if (ready) saveInput();
    }

private:
    AmpProcessor& amp() { return static_cast<AmpProcessor&> (*processor); }

    void connectPanel()
    {
        amp().setLowLatency (saved.getBoolValue ("lowLatency", true));
        const int last = saved.getIntValue ("guitarInput", (int) amp().getInputSource());
        amp().selectInputSource ((AmpProcessor::InputSource) jlimit (0, (int) AmpProcessor::InputSource::monoSum, last));
        auto& panel = amp().audioInterface;
        panel.settings = [this] { showAudioSettingsDialog(); };
        panel.saveInput = [this] { saveInput(); };
        panel.retry = [this]
        {
            if (auto xml = saved.getXmlValue ("audioSetup"))
                deviceManager.initialise (2, 2, xml.get(), false);
            else
                deviceManager.initialiseWithDefaultDevices (2, 2);
            updateDevice (true);
        };
    }

    void saveInput()
    {
        saved.setValue ("lowLatency", amp().lowLatency());
        saved.setValue ("guitarInput", (int) amp().getInputSource());
        if (ready) saved.setValue ("shouldMuteInput", (bool) shouldMuteInput.getValue());
        if (! saved.saveIfNeeded())
        {
            amp().audioInterface.warning = "Settings could not be saved";
            ++amp().uiRevision;
        }
    }

    void changeListenerCallback (ChangeBroadcaster*) override { updateDevice (false); }

    void updateDevice (bool starting)
    {
        auto& panel = amp().audioInterface;
        const bool wasReady = ready;
        ready = fjord::AudioMemory::remember (saved, deviceManager, starting);
        if (ready)
        {
            if (! wasReady) shouldMuteInput = saved.getBoolValue ("shouldMuteInput", true);
            const auto setup = deviceManager.getAudioDeviceSetup();
            panel.first = setup.inputChannels.findNextSetBit (0) + 1;
            panel.second = setup.inputChannels.findNextSetBit (panel.first) + 1;
            panel.description = deviceManager.getCurrentAudioDeviceType() + "   /   "
                              + deviceManager.getCurrentAudioDevice()->getName() + "   /   "
                              + String (roundToInt (setup.sampleRate)) + " Hz   /   " + String (setup.bufferSize);
            panel.warning = panel.first == 0 ? "Enable an input in Audio Settings" : String();
            saveInput();
        }
        else
        {
            shouldMuteInput = true;
            panel.first = panel.second = 0;
            panel.description.clear();
            panel.warning = "Audio device unavailable. Open Input to retry or select a device";
        }
        ++amp().uiRevision;
    }

    PropertiesFile& saved;
    bool ready = false;
};

class BlessedApplication final : public JUCEApplication
{
public:
    const String getApplicationName() override { return JucePlugin_Name; }
    const String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override { return false; }
    void anotherInstanceStarted (const String&) override
    {
        if (window != nullptr)
        {
            window->setMinimised (false);
            window->toFront (true);
        }
    }

    void initialise (const String&) override
    {
        PropertiesFile::Options options;
        options.applicationName = getApplicationName();
        options.filenameSuffix = ".settings";
       #if JUCE_MAC
        options.osxLibrarySubFolder = "Application Support";
       #endif
        const bool firstRun = ! options.getDefaultFile().existsAsFile();
        saved = std::make_unique<PropertiesFile> (options);
        if (firstRun)
        {
            // Reuse the local interface, never a preset's input jack.
            auto legacy = options;
            legacy.applicationName = "WORM";
            if (legacy.getDefaultFile().existsAsFile())
            {
                PropertiesFile previous (legacy);
                for (auto key : { "audioSetup", "shouldMuteInput", "guitarInput" })
                    if (previous.containsKey (key)) saved->setValue (key, previous.getValue (key));
            }
        }
        session.addAllPropertiesFrom (*saved);
        // Restore monitoring only after confirming the selected interface.
        session.setValue ("shouldMuteInput", true);
        auto holder = std::make_unique<BlessedHolder> (session, *saved);
        window = std::make_unique<StandaloneFilterWindow> (getApplicationName(), Colour (0xff191d22),
                                                          std::move (holder));
        window->setVisible (true);
    }

    void shutdown() override
    {
        if (window == nullptr) return;
        window->pluginHolder->savePluginState();
        window.reset();
        for (auto key : { "audioSetup", "shouldMuteInput", "guitarInput", "lowLatency" })
            session.removeValue (key);
        saved->addAllPropertiesFrom (session);
        saved->saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (ModalComponentManager::getInstance()->cancelAllModalComponents())
        {
            Timer::callAfterDelay (100, []
            {
                if (auto* app = JUCEApplicationBase::getInstance()) app->systemRequestedQuit();
            });
        }
        else quit();
    }

private:
    PropertySet session;
    std::unique_ptr<PropertiesFile> saved;
    std::unique_ptr<StandaloneFilterWindow> window;
};
}

START_JUCE_APPLICATION (BlessedApplication)
