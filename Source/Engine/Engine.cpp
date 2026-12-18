#include "Engine.h"

namespace divisi
{
namespace
{
const char* const defaultNames[] =
{
    "Violons 1", "Violons 2", "Altos", "Violoncelles", "Contrebasses", "Harpe",
    "Flûtes", "Hautbois", "Clarinettes", "Bassons",
    "Cors", "Trompettes", "Trombones", "Tuba",
    "Timbales", "Percussions"
};

juce::Colour colourFor (int i)
{
    if (i < 6)  return juce::Colour (0xff7bb661);
    if (i < 10) return juce::Colour (0xff2f8f9d);
    if (i < 14) return juce::Colour (0xffb98a2e);
    return juce::Colour (0xffa5523f);
}

class PluginEditorWindow : public juce::DocumentWindow
{
public:
    PluginEditorWindow (juce::AudioProcessorEditor* editor, const juce::String& title)
        : juce::DocumentWindow (title, juce::Colour (0xff001942), juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (editor, true);
        setResizable (true, false);
        centreWithSize (juce::jmax (420, getWidth()), juce::jmax (320, getHeight()));
        setVisible (true);
    }

    void closeButtonPressed() override { setVisible (false); }
};
}

Track::Track (int indexIn, juce::String nameIn, juce::Colour colourIn)
    : index (indexIn), name (std::move (nameIn)), colour (colourIn) {}

void Track::storePluginState()
{
    pluginState.reset();

    if (plugin != nullptr)
        plugin->getStateInformation (pluginState);
}

Engine::Engine()
{
    formats.addDefaultFormats();
}

Engine::~Engine()
{
    deviceManager.removeAudioCallback (this);
    deviceManager.removeMidiInputDeviceCallback (juce::String(), this);
    deviceManager.closeAudioDevice();
    pluginWindow.reset();

    for (auto& t : tracks)
        if (t->plugin != nullptr)
            t->plugin->releaseResources();
}

void Engine::resetDefaultTracks()
{
    tracks.clear();

    const int count = (int) juce::numElementsInArray (defaultNames);

    for (int i = 0; i < count; ++i)
        tracks.push_back (std::make_unique<Track> (i, juce::String::fromUTF8 (defaultNames[i]), colourFor (i)));
}

void Engine::initialise()
{
    resetDefaultTracks();

    auto error = deviceManager.initialiseWithDefaultDevices (0, 2);

    if (error.isNotEmpty())
        juce::Logger::writeToLog ("Audio: " + error);

    deviceManager.addAudioCallback (this);

    for (auto& device : juce::MidiInput::getAvailableDevices())
        deviceManager.setMidiInputDeviceEnabled (device.identifier, true);

    deviceManager.addMidiInputDeviceCallback (juce::String(), this);

    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        currentSampleRate = device->getCurrentSampleRate();
        currentBlockSize = device->getCurrentBufferSizeSamples();
    }

    preparePlugins();
}

void Engine::preparePlugins()
{
    for (auto& t : tracks)
    {
        if (t->plugin == nullptr)
            continue;

        t->plugin->setPlayConfigDetails (0, 2, currentSampleRate, currentBlockSize);
        t->plugin->prepareToPlay (currentSampleRate, currentBlockSize);
        t->buffer.setSize (2, juce::jmax (32, currentBlockSize), false, true, true);
    }
}

void Engine::startPlayback()  { playing = true; }
void Engine::stopPlayback()   { playing = false; }
void Engine::togglePlayback() { playing = ! playing.load(); }
void Engine::rewind()         { playhead = 0; }

void Engine::setTempo (double newTempo)
{
    tempo = juce::jlimit (20.0, 300.0, newTempo);
}

double Engine::getBeats() const
{
    const auto samples = (double) playhead.load();
    return samples / juce::jmax (1.0, currentSampleRate) * (tempo.load() / 60.0);
}

void Engine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    currentSampleRate = device->getCurrentSampleRate();
    currentBlockSize = device->getCurrentBufferSizeSamples();
    preparePlugins();
}

void Engine::audioDeviceStopped()
{
    for (auto& t : tracks)
        if (t->plugin != nullptr)
            t->plugin->releaseResources();
}

void Engine::audioDeviceIOCallbackWithContext (const float* const*, int,
                                               float* const* outputChannelData, int numOutputChannels,
                                               int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    for (int ch = 0; ch < numOutputChannels; ++ch)
        juce::FloatVectorOperations::clear (outputChannelData[ch], numSamples);

    juce::MidiBuffer midi;
    keyboard.processNextMidiBuffer (midi, 0, numSamples, true);

    const bool anySolo = std::any_of (tracks.begin(), tracks.end(),
                                      [] (auto& t) { return t->solo.load(); });

    for (auto& t : tracks)
    {
        auto* processor = t->plugin.get();

        if (processor == nullptr || t->mute.load() || (anySolo && ! t->solo.load()))
            continue;

        t->buffer.setSize (2, numSamples, false, false, true);
        t->buffer.clear();

        juce::MidiBuffer trackMidi (midi);
        processor->processBlock (t->buffer, trackMidi);
        t->buffer.applyGain (t->gain.load());

        for (int ch = 0; ch < numOutputChannels; ++ch)
            juce::FloatVectorOperations::add (outputChannelData[ch],
                                              t->buffer.getReadPointer (juce::jmin (ch, 1)),
                                              numSamples);

        t->level = t->buffer.getRMSLevel (0, 0, numSamples);
    }

    if (playing.load())
        playhead += numSamples;
}

void Engine::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& message)
{
    if (message.isNoteOn())
        keyboard.noteOn (message.getChannel(), message.getNoteNumber(), message.getFloatVelocity());
    else if (message.isNoteOff())
        keyboard.noteOff (message.getChannel(), message.getNoteNumber(), 0.0f);
    else if (message.isAllNotesOff() || message.isAllSoundOff())
        keyboard.allNotesOff (message.getChannel(), false);
}

void Engine::scanPlugins (std::function<void (juce::String)> onDone)
{
    juce::Thread::launch ([this, onDone]
    {
        juce::VST3PluginFormat vst3;
        const auto paths = vst3.getDefaultLocationsToSearch();
        const auto deadMansPedal = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                      .getChildFile ("divisi-plugin-scan.txt");

        juce::PluginDirectoryScanner scanner (knownPlugins, vst3, paths, true, deadMansPedal, false);
        juce::String name;

        while (scanner.scanNextFile (false, name)) {}

        const auto total = knownPlugins.getNumTypes();

        juce::MessageManager::callAsync ([onDone, total]
        {
            if (onDone != nullptr)
                onDone (juce::String (total) + " VST3 disponibles");
        });
    });
}

void Engine::loadPlugin (int trackIndex, const juce::PluginDescription& description,
                         std::function<void (juce::String)> onDone)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
        return;

    struct Loader
    {
        std::unique_ptr<juce::AudioPluginInstance> instance;
        juce::String error;
        bool finished = false;
    };

    auto loader = std::make_shared<Loader>();

    formats.createPluginInstance (description, currentSampleRate, currentBlockSize,
                                  [loader] (std::unique_ptr<juce::AudioPluginInstance> instance,
                                            const juce::String& error)
                                  {
                                      loader->instance = std::move (instance);
                                      loader->error = error;
                                      loader->finished = true;
                                  });

    auto poll = std::make_shared<std::function<void()>>();
    *poll = [this, trackIndex, loader, onDone, poll]
    {
        if (! loader->finished)
        {
            juce::Timer::callAfterDelay (150, [poll] { (*poll)(); });
            return;
        }

        if (loader->instance == nullptr)
        {
            if (onDone != nullptr)
                onDone ("Impossible de charger : " + loader->error);

            return;
        }

        auto& track = *tracks[(size_t) trackIndex];
        track.plugin = std::move (loader->instance);
        track.description = description;
        track.plugin->setPlayConfigDetails (0, 2, currentSampleRate, currentBlockSize);
        track.plugin->prepareToPlay (currentSampleRate, currentBlockSize);
        track.buffer.setSize (2, juce::jmax (32, currentBlockSize), false, true, true);

        selectedTrack = trackIndex;

        if (onDone != nullptr)
            onDone (description.name + " chargé sur " + track.name);

        openPluginEditor (trackIndex);
    };

    (*poll)();
}

void Engine::unloadPlugin (int trackIndex)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
        return;

    auto& track = *tracks[(size_t) trackIndex];

    if (track.plugin == nullptr)
        return;

    track.storePluginState();
    track.plugin->releaseResources();
    track.plugin.reset();
    track.description = {};
    track.pluginState.reset();
    pluginWindow.reset();
}

void Engine::openPluginEditor (int trackIndex)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
        return;

    auto& track = *tracks[(size_t) trackIndex];

    if (track.plugin == nullptr || ! track.plugin->hasEditor())
        return;

    pluginWindow.reset();

    if (auto* editor = track.plugin->createEditorIfNeeded())
        pluginWindow = std::make_unique<PluginEditorWindow> (editor, track.name + " \u2014 " + track.plugin->getName());
}

juce::var Engine::toVar() const
{
    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty ("tempo", tempo.load());
    root->setProperty ("beats", getBeats());

    juce::Array<juce::var> trackArray;

    for (auto& t : tracks)
    {
        auto item = std::make_unique<juce::DynamicObject>();
        item->setProperty ("name", t->name);
        item->setProperty ("gain", t->gain.load());
        item->setProperty ("pan", t->pan.load());
        item->setProperty ("mute", t->mute.load());
        item->setProperty ("solo", t->solo.load());

        if (t->plugin != nullptr)
        {
            juce::MemoryBlock state;
            t->plugin->getStateInformation (state);

            if (auto xml = t->description.createXml())
                item->setProperty ("plugin", xml->toString (juce::XmlElement::TextFormat().singleLine()));

            item->setProperty ("state", state.toBase64Encoding());
        }

        trackArray.add (juce::var (item.release()));
    }

    root->setProperty ("tracks", trackArray);
    return juce::var (root.release());
}

void Engine::fromVar (const juce::var& data)
{
    auto* root = data.getDynamicObject();

    if (root == nullptr)
        return;

    setTempo ((double) root->getProperty ("tempo"));

    auto trackArray = root->getProperty ("tracks");

    if (auto* array = trackArray.getArray())
    {
        for (int i = 0; i < juce::jmin (array->size(), (int) tracks.size()); ++i)
        {
            auto* item = (*array)[i].getDynamicObject();

            if (item == nullptr)
                continue;

            auto& track = *tracks[(size_t) i];
            track.gain = (float) (double) item->getProperty ("gain");
            track.pan = (float) (double) item->getProperty ("pan");
            track.mute = (bool) item->getProperty ("mute");
            track.solo = (bool) item->getProperty ("solo");

            const auto xml = item->getProperty ("plugin").toString();

            if (xml.isEmpty())
                continue;

            juce::PluginDescription description;

            if (auto element = juce::parseXML (xml))
                description.loadFromXml (*element);

            const auto state = item->getProperty ("state").toString();

            engineLoadPluginWithState (i, description, state);
        }
    }
}

void Engine::engineLoadPluginWithState (int trackIndex, const juce::PluginDescription& description,
                                        const juce::String& state)
{
    loadPlugin (trackIndex, description, [this, trackIndex, state] (juce::String)
    {
        if (state.isEmpty())
            return;

        auto& track = *tracks[(size_t) trackIndex];

        if (track.plugin == nullptr)
            return;

        const auto memory = juce::Base64::convertFromBase64 (state);

        if (memory.getSize() > 0)
            track.plugin->setStateInformation (memory.getData(), (int) memory.getSize());
    });
}
}
