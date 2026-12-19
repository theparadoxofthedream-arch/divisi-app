#include "Engine.h"

#if JUCE_WINDOWS
 #include <windows.h>
#endif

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

juce::String humanSize (juce::int64 bytes)
{
    if (bytes <= 0)
        return "—";

    const double go = 1024.0 * 1024.0 * 1024.0;
    const double mo = 1024.0 * 1024.0;

    if ((double) bytes >= go)
        return juce::String ((double) bytes / go, 0) + " Go";

    return juce::String ((double) bytes / mo, 0) + " Mo";
}

/** Adds the .nki / .nkm files found under a library folder, bounded so a huge
    library cannot freeze the scan. */
void collectInstrumentFiles (const juce::File& folder, std::vector<juce::File>& out, int& budget, int depth = 0)
{
    if (budget <= 0 || depth > 6 || ! folder.isDirectory())
        return;

    juce::Array<juce::File> files;
    folder.findChildFiles (files, juce::File::findFiles, false, "*.nki;*.nkm");

    for (auto& file : files)
    {
        if (budget-- <= 0)
            return;

        out.push_back (file);
    }

    juce::Array<juce::File> children;
    folder.findChildFiles (children, juce::File::findDirectories, false);

    for (auto& child : children)
        collectInstrumentFiles (child, out, budget, depth + 1);
}

juce::int64 folderSize (const juce::File& folder, int& budget)
{
    if (budget <= 0 || ! folder.isDirectory())
        return 0;

    juce::int64 total = 0;
    juce::Array<juce::File> files;
    folder.findChildFiles (files, juce::File::findFiles, false);

    for (auto& file : files)
    {
        if (budget-- <= 0)
            return total;

        total += file.getSize();
    }

    juce::Array<juce::File> children;
    folder.findChildFiles (children, juce::File::findDirectories, false);

    for (auto& child : children)
        total += folderSize (child, budget);

    return total;
}

#if JUCE_WINDOWS
juce::String readStringValue (HKEY root, const std::wstring& subKey, const wchar_t* valueName)
{
    HKEY key = nullptr;

    if (RegOpenKeyExW (root, subKey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return {};

    wchar_t buffer[4096] = {};
    DWORD bytes = sizeof (buffer);
    DWORD type = 0;
    juce::String result;

    if (RegQueryValueExW (key, valueName, nullptr, &type, reinterpret_cast<LPBYTE> (buffer), &bytes) == ERROR_SUCCESS
        && (type == REG_SZ || type == REG_EXPAND_SZ))
        result = juce::String (buffer);

    RegCloseKey (key);
    return result;
}

/** Kontakt registers every installed library as a subkey holding ContentDir.
    Vendors sometimes nest one level, so the walk goes two levels deep. */
void collectLibraries (HKEY root, const std::wstring& path, std::vector<BankLibrary>& out, int depth)
{
    HKEY key = nullptr;

    if (RegOpenKeyExW (root, path.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return;

    std::vector<std::wstring> children;

    for (DWORD index = 0;; ++index)
    {
        wchar_t name[512] = {};
        DWORD length = (DWORD) (sizeof (name) / sizeof (wchar_t));

        if (RegEnumKeyExW (key, index, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;

        children.push_back (name);
    }

    RegCloseKey (key);

    for (auto& child : children)
    {
        const auto childPath = path + L"\\" + child;
        const auto contentDir = readStringValue (root, childPath, L"ContentDir");

        if (contentDir.isNotEmpty() && juce::File (contentDir).isDirectory())
        {
            BankLibrary library;
            library.name = juce::String (child.c_str());
            library.maker = depth > 0 ? juce::String (path.substr (path.find_last_of (L'\\') + 1).c_str())
                                      : juce::String ("Native Instruments");
            library.path = contentDir;
            library.engine = "Kontakt (VST3)";
            library.ok = true;
            out.push_back (std::move (library));
        }

        if (depth == 0)
            collectLibraries (root, childPath, out, depth + 1);
    }
}
#endif

struct DivisiDropHeader
{
    unsigned long pFiles;
    POINT pt;
    int fNC;
    int fWide;
};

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

#if JUCE_WINDOWS
/** Hands a file to a plugin editor exactly as Explorer would: the window is told
    a file was dropped on it, which is the only public way into Kontakt's browser. */
void sendDropFiles (HWND target, const juce::String& path)
{
    const std::wstring wide = path.toWideCharPointer();
    const size_t bytes = sizeof (DivisiDropHeader) + (wide.size() + 2) * sizeof (wchar_t);
    HGLOBAL memory = GlobalAlloc (GHND, bytes);

    if (memory == nullptr)
        return;

    auto* drop = static_cast<DivisiDropHeader*> (GlobalLock (memory));

    if (drop == nullptr)
    {
        GlobalFree (memory);
        return;
    }

    drop->pFiles = sizeof (DivisiDropHeader);
    drop->fWide = TRUE;
    drop->pt.x = 10;
    drop->pt.y = 10;

    auto* destination = reinterpret_cast<wchar_t*> (reinterpret_cast<char*> (drop) + sizeof (DivisiDropHeader));
    std::memcpy (destination, wide.c_str(), wide.size() * sizeof (wchar_t));
    destination[wide.size()] = 0;
    destination[wide.size() + 1] = 0;

    GlobalUnlock (memory);

    if (! PostMessageW (target, WM_DROPFILES, reinterpret_cast<WPARAM> (memory), 0))
        GlobalFree (memory);
}

BOOL CALLBACK collectChildWindow (HWND child, LPARAM parameter)
{
    reinterpret_cast<std::vector<HWND>*> (parameter)->push_back (child);
    return TRUE;
}
#endif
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

void Engine::setBeats (double beats)
{
    const double seconds = juce::jmax (0.0, beats) * 60.0 / juce::jmax (1.0, tempo.load());
    playhead = (juce::int64) (seconds * juce::jmax (1.0, currentSampleRate));
}

void Engine::setMasterGain (float gain)
{
    masterGain = juce::jlimit (0.0f, 2.0f, gain);
}

int Engine::addTrack (const juce::String& name)
{
    const int index = (int) tracks.size();
    const auto label = name.isNotEmpty() ? name : ("Piste " + juce::String (index + 1));
    tracks.push_back (std::make_unique<Track> (index, label, colourFor (index)));
    return index;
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

        for (auto& slot : t->inserts)
        {
            if (slot == nullptr || slot->plugin == nullptr || slot->bypass)
                continue;

            juce::MidiBuffer insertMidi;
            slot->plugin->processBlock (t->buffer, insertMidi);
        }

        t->buffer.applyGain (t->gain.load());

        const auto pan = juce::jlimit (-1.0f, 1.0f, t->pan.load());

        if (std::abs (pan) > 0.001f)
        {
            t->buffer.applyGain (0, 0, numSamples, juce::jmin (1.0f, 1.0f - pan));
            t->buffer.applyGain (1, 0, numSamples, juce::jmin (1.0f, 1.0f + pan));
        }

        for (int ch = 0; ch < numOutputChannels; ++ch)
            juce::FloatVectorOperations::add (outputChannelData[ch],
                                              t->buffer.getReadPointer (juce::jmin (ch, 1)),
                                              numSamples);

        t->level = t->buffer.getRMSLevel (0, 0, numSamples);
    }

    const auto master = masterGain.load();

    if (master < 0.999f)
        for (int ch = 0; ch < numOutputChannels; ++ch)
            juce::FloatVectorOperations::multiply (outputChannelData[ch], master, numSamples);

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
        keyboard.allNotesOff (message.getChannel());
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

void Engine::scanBanks()
{
    juce::Thread::launch ([this]
    {
        std::vector<BankLibrary> found;

       #if JUCE_WINDOWS
        collectLibraries (HKEY_LOCAL_MACHINE, L"SOFTWARE\\Native Instruments", found, 0);
        collectLibraries (HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Native Instruments", found, 0);
        collectLibraries (HKEY_CURRENT_USER, L"SOFTWARE\\Native Instruments", found, 0);
       #endif

        // A library registered in several hives appears once.
        std::vector<BankLibrary> unique;

        for (auto& library : found)
        {
            const bool seen = std::any_of (unique.begin(), unique.end(), [&library] (const BankLibrary& other)
            {
                return other.path.equalsIgnoreCase (library.path);
            });

            if (! seen)
                unique.push_back (std::move (library));
        }

        for (auto& library : unique)
        {
            const juce::File folder (library.path);
            std::vector<juce::File> files;
            int budget = 600;
            collectInstrumentFiles (folder.getChildFile ("Instruments"), files, budget);

            if (files.empty())
            {
                budget = 600;
                collectInstrumentFiles (folder, files, budget);
            }

            for (auto& file : files)
            {
                BankInstrument instrument;
                instrument.name = file.getFileNameWithoutExtension();
                instrument.path = file.getFullPathName();
                instrument.size = humanSize (file.getSize());
                instrument.articulations = "—";
                instrument.mics = "—";
                library.instruments.push_back (std::move (instrument));
            }

            int sizeBudget = 40000;
            library.size = humanSize (folderSize (folder, sizeBudget));
        }

        juce::MessageManager::callAsync ([this, unique]
        {
            banks = unique;

            for (auto& track : tracks)
                for (auto& library : banks)
                    for (auto& instrument : library.instruments)
                        if (instrument.path == track->loadedBank)
                            instrument.loaded = true;

            if (onBanksChanged != nullptr)
                onBanksChanged();
        });
    });
}

bool Engine::loadBankInstrument (int trackIndex, const juce::String& nkiPath, juce::String& message)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
    {
        message = "Pupitre inconnu";
        return false;
    }

    const juce::File file (nkiPath);

    if (! file.existsAsFile())
    {
        message = "Fichier introuvable : " + nkiPath;
        return false;
    }

    juce::PluginDescription kontakt;
    bool found = false;

    for (auto& description : knownPlugins.getTypes())
    {
        if (description.isInstrument && description.name.containsIgnoreCase ("Kontakt"))
        {
            kontakt = description;
            found = true;
            break;
        }
    }

    if (! found)
    {
        message = "Kontakt n'est pas indexé : réanalysez les VST3 (clic droit sur une piste).";
        return false;
    }

    auto& track = *tracks[(size_t) trackIndex];

    if (track.plugin == nullptr || ! track.plugin->getName().containsIgnoreCase ("Kontakt"))
    {
        juce::String error;
        auto instance = formats.createPluginInstance (kontakt, currentSampleRate, currentBlockSize, error);

        if (instance == nullptr)
        {
            message = "Chargement de Kontakt impossible : " + error;
            return false;
        }

        track.plugin = std::move (instance);
        track.description = kontakt;
        track.plugin->setPlayConfigDetails (0, 2, currentSampleRate, currentBlockSize);
        track.plugin->prepareToPlay (currentSampleRate, currentBlockSize);
        track.buffer.setSize (2, juce::jmax (32, currentBlockSize), false, true, true);
    }

    selectedTrack = trackIndex;
    track.loadedBank = nkiPath;
    openPluginEditor (trackIndex);

    juce::Timer::callAfterDelay (900, [this, nkiPath]
    {
        postDropToPluginWindow (nkiPath);
    });

    message = "« " + file.getFileNameWithoutExtension() + " » envoyé à Kontakt sur " + track.name;
    return true;
}

void Engine::postDropToPluginWindow (const juce::String& path)
{
   #if JUCE_WINDOWS
    if (pluginWindow == nullptr)
        return;

    auto* peer = pluginWindow->getPeer();

    if (peer == nullptr)
        return;

    auto* window = static_cast<HWND> (peer->getNativeHandle());

    std::vector<HWND> targets { window };
    EnumChildWindows (window, collectChildWindow, reinterpret_cast<LPARAM> (&targets));

    for (auto target : targets)
        sendDropFiles (target, path);
   #else
    juce::ignoreUnused (path);
   #endif
}

void Engine::loadPlugin (int trackIndex, const juce::PluginDescription& description,
                         std::function<void (juce::String)> onDone)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
        return;

    juce::String error;
    auto instance = formats.createPluginInstance (description, currentSampleRate, currentBlockSize, error);

    if (instance == nullptr)
    {
        if (onDone != nullptr)
            onDone ("Impossible de charger : " + error);

        return;
    }

    auto& track = *tracks[(size_t) trackIndex];
    track.plugin = std::move (instance);
    track.description = description;
    track.plugin->setPlayConfigDetails (0, 2, currentSampleRate, currentBlockSize);
    track.plugin->prepareToPlay (currentSampleRate, currentBlockSize);
    track.buffer.setSize (2, juce::jmax (32, currentBlockSize), false, true, true);

    selectedTrack = trackIndex;

    if (onDone != nullptr)
        onDone (description.name + " chargé sur " + track.name);

    openPluginEditor (trackIndex);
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
    track.loadedBank.clear();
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


int Engine::sectionOf (int trackIndex)
{
    if (trackIndex < 6)  return 0;
    if (trackIndex < 10) return 1;
    if (trackIndex < 14) return 2;
    return 3;
}

juce::String Engine::sectionName (int section)
{
    switch (section)
    {
        case 0:  return "Cordes";
        case 1:  return "Bois";
        case 2:  return "Cuivres";
        default: return "Percussions";
    }
}

bool Engine::addInsert (int trackIndex, const juce::PluginDescription& description)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
        return false;

    juce::String error;
    auto instance = formats.createPluginInstance (description, currentSampleRate, currentBlockSize, error);

    if (instance == nullptr)
        return false;

    instance->setPlayConfigDetails (2, 2, currentSampleRate, currentBlockSize);
    instance->prepareToPlay (currentSampleRate, currentBlockSize);

    auto slot = std::make_unique<InsertSlot>();
    slot->description = description;
    slot->plugin = std::move (instance);

    tracks[(size_t) trackIndex]->inserts.push_back (std::move (slot));
    return true;
}

void Engine::removeInsert (int trackIndex, int slotIndex)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
        return;

    auto& inserts = tracks[(size_t) trackIndex]->inserts;

    if (! juce::isPositiveAndBelow (slotIndex, (int) inserts.size()))
        return;

    if (inserts[(size_t) slotIndex] != nullptr && inserts[(size_t) slotIndex]->plugin != nullptr)
        inserts[(size_t) slotIndex]->plugin->releaseResources();

    inserts.erase (inserts.begin() + slotIndex);
}

bool Engine::moveInsert (int trackIndex, int fromIndex, int toIndex)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
        return false;

    auto& inserts = tracks[(size_t) trackIndex]->inserts;
    const int count = (int) inserts.size();

    if (! juce::isPositiveAndBelow (fromIndex, count) || ! juce::isPositiveAndBelow (toIndex, count))
        return false;

    if (fromIndex == toIndex)
        return true;

    auto moved = std::move (inserts[(size_t) fromIndex]);
    inserts.erase (inserts.begin() + fromIndex);
    inserts.insert (inserts.begin() + toIndex, std::move (moved));
    return true;
}

void Engine::setInsertBypass (int trackIndex, int slotIndex, bool bypass)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
        return;

    auto& inserts = tracks[(size_t) trackIndex]->inserts;

    if (juce::isPositiveAndBelow (slotIndex, (int) inserts.size()) && inserts[(size_t) slotIndex] != nullptr)
        inserts[(size_t) slotIndex]->bypass = bypass;
}

void Engine::openInsertEditor (int trackIndex, int slotIndex)
{
    if (! juce::isPositiveAndBelow (trackIndex, (int) tracks.size()))
        return;

    auto& track = *tracks[(size_t) trackIndex];

    if (! juce::isPositiveAndBelow (slotIndex, (int) track.inserts.size()))
        return;

    auto* slot = track.inserts[(size_t) slotIndex].get();

    if (slot == nullptr || slot->plugin == nullptr || ! slot->plugin->hasEditor())
        return;

    if (auto* editor = slot->plugin->createEditorIfNeeded())
        insertWindows.push_back (std::make_unique<PluginEditorWindow> (editor,
                                  track.name + " \u2014 " + slot->displayName()));
}

void Engine::unloadSection (int section)
{
    for (auto& track : tracks)
    {
        if (sectionOf (track->index) != section || track->plugin == nullptr)
            continue;

        track->storePluginState();
        track->plugin->releaseResources();
        track->plugin.reset();
        track->instrumentLoaded = false;
    }
}

bool Engine::loadSection (int section, juce::String& message)
{
    int restored = 0;

    for (auto& track : tracks)
    {
        if (sectionOf (track->index) != section || track->plugin != nullptr)
            continue;

        if (track->description.name.isEmpty())
            continue;

        juce::String error;
        auto instance = formats.createPluginInstance (track->description, currentSampleRate, currentBlockSize, error);

        if (instance == nullptr)
            continue;

        track->plugin = std::move (instance);
        track->plugin->setPlayConfigDetails (0, 2, currentSampleRate, currentBlockSize);
        track->plugin->prepareToPlay (currentSampleRate, currentBlockSize);
        track->buffer.setSize (2, juce::jmax (32, currentBlockSize), false, true, true);

        if (track->pluginState.getSize() > 0)
            track->plugin->setStateInformation (track->pluginState.getData(), (int) track->pluginState.getSize());

        track->instrumentLoaded = true;
        ++restored;
    }

    message = juce::String (restored) + " pupitre(s) rechargé(s) — " + sectionName (section);
    return restored > 0;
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
        item->setProperty ("bank", t->loadedBank);
        item->setProperty ("instrumentFile", t->instrumentFile);
        item->setProperty ("loaded", t->instrumentLoaded);

        juce::Array<juce::var> insertArray;

        for (auto& slot : t->inserts)
        {
            if (slot == nullptr)
                continue;

            auto insertObject = std::make_unique<juce::DynamicObject>();
            insertObject->setProperty ("bypass", slot->bypass);

            if (auto xml = slot->description.createXml())
                insertObject->setProperty ("plugin", xml->toString (juce::XmlElement::TextFormat().singleLine()));

            if (slot->plugin != nullptr)
            {
                juce::MemoryBlock insertState;
                slot->plugin->getStateInformation (insertState);
                insertObject->setProperty ("state", insertState.toBase64Encoding());
            }

            insertArray.add (juce::var (insertObject.release()));
        }

        item->setProperty ("inserts", insertArray);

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
    bool everything[4] = { true, true, true, true };
    fromVarSelective (data, everything);
}

void Engine::fromVarSelective (const juce::var& data, bool sections[4])
{
    auto* root = data.getDynamicObject();

    if (root == nullptr)
        return;

    setTempo ((double) root->getProperty ("tempo"));

    auto* array = root->getProperty ("tracks").getArray();

    if (array == nullptr)
        return;

    for (int i = 0; i < juce::jmin (array->size(), (int) tracks.size()); ++i)
    {
        auto* item = (*array)[i].getDynamicObject();

        if (item == nullptr)
            continue;

        auto& track = *tracks[(size_t) i];
        const bool wanted = sections[juce::jlimit (0, 3, sectionOf (i))];

        track.gain = (float) (double) item->getProperty ("gain");
        track.pan = (float) (double) item->getProperty ("pan");
        track.mute = (bool) item->getProperty ("mute");
        track.solo = (bool) item->getProperty ("solo");
        track.loadedBank = item->getProperty ("bank").toString();
        track.instrumentFile = item->getProperty ("instrumentFile").toString();

        // The instance always exists, even for an unchecked section: Kontakt waits empty
        // in the background and only costs what an empty plugin costs.
        const auto xml = item->getProperty ("plugin").toString();

        if (xml.isNotEmpty())
        {
            juce::PluginDescription description;

            if (auto element = juce::parseXML (xml))
                description.loadFromXml (*element);

            if (description.name.isNotEmpty())
            {
                juce::String error;
                auto instance = formats.createPluginInstance (description, currentSampleRate, currentBlockSize, error);

                if (instance != nullptr)
                {
                    track.plugin = std::move (instance);
                    track.description = description;
                    track.plugin->setPlayConfigDetails (0, 2, currentSampleRate, currentBlockSize);
                    track.plugin->prepareToPlay (currentSampleRate, currentBlockSize);
                    track.buffer.setSize (2, juce::jmax (32, currentBlockSize), false, true, true);

                    const auto state = item->getProperty ("state").toString();

                    if (wanted && state.isNotEmpty())
                    {
                        juce::MemoryBlock memory;
                        memory.fromBase64Encoding (state);

                        if (memory.getSize() > 0)
                            track.plugin->setStateInformation (memory.getData(), (int) memory.getSize());

                        track.instrumentLoaded = true;
                    }
                    else
                    {
                        track.instrumentLoaded = false;
                    }
                }
            }
        }

        for (auto& existing : track.inserts)
            if (existing != nullptr && existing->plugin != nullptr)
                existing->plugin->releaseResources();

        track.inserts.clear();

        if (! wanted)
            continue;

        if (auto* insertArray = item->getProperty ("inserts").getArray())
        {
            for (auto& insertVar : *insertArray)
            {
                auto* insertObject = insertVar.getDynamicObject();

                if (insertObject == nullptr)
                    continue;

                juce::PluginDescription insertDescription;

                if (auto element = juce::parseXML (insertObject->getProperty ("plugin").toString()))
                    insertDescription.loadFromXml (*element);
                else
                    continue;

                juce::String error;
                auto instance = formats.createPluginInstance (insertDescription, currentSampleRate, currentBlockSize, error);

                if (instance == nullptr)
                    continue;

                instance->setPlayConfigDetails (2, 2, currentSampleRate, currentBlockSize);
                instance->prepareToPlay (currentSampleRate, currentBlockSize);

                auto slot = std::make_unique<InsertSlot>();
                slot->description = insertDescription;
                slot->plugin = std::move (instance);
                slot->bypass = (bool) insertObject->getProperty ("bypass");

                const auto insertState = insertObject->getProperty ("state").toString();

                if (insertState.isNotEmpty())
                {
                    juce::MemoryBlock memory;
                    memory.fromBase64Encoding (insertState);

                    if (memory.getSize() > 0)
                        slot->plugin->setStateInformation (memory.getData(), (int) memory.getSize());
                }

                track.inserts.push_back (std::move (slot));
            }
        }
    }
}

void Engine::engineLoadPluginWithState (int trackIndex, const juce::PluginDescription& description,
                                        const juce::String& state)
{
    loadPlugin (trackIndex, description, [this, trackIndex, state] (juce::String)
    {
        auto& track = *tracks[(size_t) trackIndex];

        if (state.isEmpty() || track.plugin == nullptr)
            return;

        juce::MemoryBlock memory;
        memory.fromBase64Encoding (state);

        if (memory.getSize() > 0)
            track.plugin->setStateInformation (memory.getData(), (int) memory.getSize());
    });
}
}
