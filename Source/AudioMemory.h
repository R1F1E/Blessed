#pragma once
#include <juce_audio_devices/juce_audio_devices.h>

namespace fjord
{
// JUCE's createStateXml describes the last explicit choice. A driver may
// have changed its buffer in its own control panel since that choice.
struct AudioMemory
{
    using Setup = juce::AudioDeviceManager::AudioDeviceSetup;

    static bool sameDevice (const juce::XmlElement& xml, const juce::String& type, const Setup& setup)
    {
        const auto name = xml.getStringAttribute ("audioDeviceName");
        return xml.getStringAttribute ("deviceType") == type
            && xml.getStringAttribute ("audioInputDeviceName", name) == setup.inputDeviceName
            && xml.getStringAttribute ("audioOutputDeviceName", name) == setup.outputDeviceName;
    }

    static bool remember (juce::PropertySet& saved, juce::AudioDeviceManager& manager, bool starting)
    {
        auto* device = manager.getCurrentAudioDevice();
        if (device == nullptr || ! device->isOpen() || ! device->isPlaying()) return false;
        auto setup = manager.getAudioDeviceSetup();
        setup.sampleRate = device->getCurrentSampleRate();
        setup.bufferSize = device->getCurrentBufferSizeSamples();
        setup.inputChannels = device->getActiveInputChannels();
        setup.outputChannels = device->getActiveOutputChannels();
        return store (saved, manager.getCurrentAudioDeviceType(), setup, manager.createStateXml(), starting);
    }

    static bool store (juce::PropertySet& saved, const juce::String& type, const Setup& setup,
                       std::unique_ptr<juce::XmlElement> chosen, bool starting)
    {
        if (setup.sampleRate <= 0 || setup.bufferSize <= 0
            || (setup.inputChannels.isZero() && setup.outputChannels.isZero())) return false;
        const auto previous = saved.getXmlValue ("audioSetup");

        // On failure JUCE can open a temporary default device. Only a new,
        // explicit choice may replace a different working interface.
        if (previous && ! sameDevice (*previous, type, setup)
            && (starting || ! chosen || ! sameDevice (*chosen, type, setup)))
            return false;

        if (! chosen) chosen = std::make_unique<juce::XmlElement> ("DEVICESETUP");
        chosen->removeAttribute ("audioDeviceName");
        chosen->setAttribute ("deviceType", type);
        chosen->setAttribute ("audioInputDeviceName", setup.inputDeviceName);
        chosen->setAttribute ("audioOutputDeviceName", setup.outputDeviceName);
        chosen->setAttribute ("audioDeviceRate", setup.sampleRate);
        chosen->setAttribute ("audioDeviceBufferSize", setup.bufferSize);
        chosen->setAttribute ("audioDeviceInChans", setup.inputChannels.toString (2));
        chosen->setAttribute ("audioDeviceOutChans", setup.outputChannels.toString (2));
        saved.setValue ("audioSetup", chosen.get());
        return true;
    }
};
}
