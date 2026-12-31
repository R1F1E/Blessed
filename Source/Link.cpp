#include "Common.h"
#include "Controls.h"

namespace
{
using namespace juce;

class LinkedControl final : public AudioProcessorParameterWithID
{
public:
    explicit LinkedControl (HostedAudioProcessorParameter& param)
        : AudioProcessorParameterWithID (ParameterID { "link_" + param.getParameterID(), 1 },
                                         param.getName (128),
                                         AudioProcessorParameterWithIDAttributes()
                                             .withLabel (param.getLabel())
                                             .withAutomatable (param.isAutomatable())),
          source (param)
    {
        for (int n = 0; n < fjord::controlCount; ++n)
            if (name == fjord::controls[(size_t) n].name)
                index = n;
    }

    float getValue() const override { return source.getValue(); }
    float getDefaultValue() const override { return source.getDefaultValue(); }
    int getNumSteps() const override { return source.getNumSteps(); }
    bool isDiscrete() const override { return source.isDiscrete(); }
    bool isBoolean() const override { return source.getNumSteps() == 2; }
    void setValue (float v) override { source.setValue (v); }
    // Hosts can query automation text on a worker while the UI thread is blocked.
    float getValueForText (const String& s) const override
    {
        return index >= 0 ? fjord::parse (index, s) : s.getFloatValue();
    }
    String getText (float v, int n) const override
    {
        auto s = index >= 0 ? fjord::display (index, v) : String (v, 4);
        return n > 0 ? s.substring (0, n) : s;
    }

private:
    HostedAudioProcessorParameter& source;
    int index = -1;
};

class LinkEditor final : public AudioProcessorEditor, private ComponentListener
{
public:
    LinkEditor (AudioProcessor& owner, AudioPluginInstance* instance, const String& error)
        : AudioProcessorEditor (owner), inner (instance ? instance->createEditorIfNeeded() : nullptr),
          message (error)
    {
        if (inner != nullptr)
        {
            addAndMakeVisible (*inner);
            inner->addComponentListener (this);
            setSize (inner->getWidth(), inner->getHeight());
        }
        else
        {
            setSize (560, 152);
        }
    }

    ~LinkEditor() override
    {
        if (inner)
            inner->removeComponentListener (this);
    }

    void paint (Graphics& g) override
    {
        g.fillAll (Colour (0xff102528));
        if (! inner)
        {
            g.setColour (Colour (0xffe7cb87));
            g.setFont (FontOptions (20.0f));
            g.drawText ("FJORD LINK", 20, 10, 520, 42, Justification::centredLeft);
            g.setColour (Colours::white);
            g.setFont (FontOptions (15.0f));
            g.drawFittedText (message.isEmpty() ? "The thall amp editor could not be opened." : message,
                              20, 54, 520, 78, Justification::centredLeft, 4);
        }
    }

private:
    void componentMovedOrResized (Component& c, bool, bool resized) override
    {
        if (resized && c.getWidth() > 0 && c.getHeight() > 0)
            setSize (c.getWidth(), c.getHeight());
    }

    std::unique_ptr<AudioProcessorEditor> inner;
    String message;
};

class LinkProcessor final : public StereoEffect, private AudioProcessorListener
{
public:
    LinkProcessor()
    {
        const auto file = File::getSpecialLocation (File::globalApplicationsDirectory)
            .getChildFile ("Common Files/VST3/Odeholm Audio/thall amp.vst3/Contents/x86_64-win/thall amp.vst3");
        OwnedArray<PluginDescription> plugins;
        format.findAllTypesForFile (plugins, file.getFullPathName());
        for (auto* desc : plugins)
        {
            if (desc->name == "thall amp" && desc->manufacturerName == "Odeholm Audio")
            {
                inner = format.createInstanceFromDescription (*desc, 48000, 512, error);
                break;
            }
        }
        if (inner == nullptr)
        {
            error = "Install Odeholm Audio thall amp VST3 to use this link. Audio is passing through.\n"
                    + file.getFullPathName() + "\n" + error;
            return;
        }
        for (auto* param : inner->getParameters())
        {
            auto* linked = new LinkedControl (*inner->getHostedParameter (param->getParameterIndex()));
            addParameter (linked);
            if (param == inner->getBypassParameter())
                bypass = linked;
        }
        inner->addListener (this);
        setLatencySamples (inner->getLatencySamples());
    }

    ~LinkProcessor() override
    {
        if (inner)
        {
            inner->removeListener (this);
            inner->setPlayHead (nullptr);
        }
    }

    AudioProcessorParameter* getBypassParameter() const override { return bypass; }
    AudioProcessorEditor* createEditor() override
    {
        return new LinkEditor (*this, inner.get(), error);
    }
    double getTailLengthSeconds() const override { return inner ? inner->getTailLengthSeconds() : 0; }

    void prepareToPlay (double sampleRate, int blockSize) override
    {
        if (! inner)
            return;
        auto layout = inner->getBusesLayout();
        const auto channels = getBusesLayout().getMainOutputChannelSet();
        layout.getChannelSet (true, 0) = layout.getChannelSet (false, 0) = channels;
        inner->setBusesLayout (layout);
        inner->setNonRealtime (isNonRealtime());
        inner->prepareToPlay (sampleRate, blockSize);
        setLatencySamples (inner->getLatencySamples());
    }

    void releaseResources() override
    {
        if (inner)
        {
            inner->setPlayHead (nullptr);
            inner->releaseResources();
        }
    }

    void reset() override
    {
        if (inner)
            inner->reset();
    }

    void processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi) override
    {
        ScopedNoDenormals guard;
        expandMono (buffer);
        if (inner)
        {
            inner->setPlayHead (getPlayHead());
            inner->processBlock (buffer, midi);
            inner->setPlayHead (nullptr);
        }
    }

    void getStateInformation (MemoryBlock& data) override
    {
        if (inner)
            inner->getStateInformation (data);
        else
            data = pending;
    }

    void setStateInformation (const void* data, int size) override
    {
        if (size <= 0 || data == nullptr)
            return;
        if (inner)
            inner->setStateInformation (data, size);
        else
            pending.replaceAll (data, (size_t) size);
    }

private:
    void audioProcessorParameterChanged (AudioProcessor*, int index, float value) override
    {
        if (auto* param = getParameters()[index])
            param->sendValueChangedMessageToListeners (value);
    }

    void audioProcessorParameterChangeGestureBegin (AudioProcessor*, int index) override
    {
        if (auto* param = getParameters()[index])
            param->beginChangeGesture();
    }

    void audioProcessorParameterChangeGestureEnd (AudioProcessor*, int index) override
    {
        if (auto* param = getParameters()[index])
            param->endChangeGesture();
    }

    void audioProcessorChanged (AudioProcessor* processor, const AudioProcessorListener::ChangeDetails& details) override
    {
        if (details.latencyChanged)
            setLatencySamples (processor->getLatencySamples());
        updateHostDisplay (details);
    }

    VST3PluginFormat format;
    std::unique_ptr<AudioPluginInstance> inner;
    AudioProcessorParameter* bypass = nullptr;
    String error;
    MemoryBlock pending;
};
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LinkProcessor();
}
