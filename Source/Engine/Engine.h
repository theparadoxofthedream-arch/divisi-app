#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#if JUCE_WINDOWS
 #include <windows.h>
 #include <shellapi.h>
#endif

namespace divisi
{
struct BankInstrument
{
    juce::String name;
    juce::String path;
    juce::String size;
    juce::String articulations;
    juce::String mics;
    bool loaded = false;
};

struct BankLibrary
{
    juce::String maker;
    juce::String name;
    juce::String engine;
    juce::String size;
    juce::String path;
    bool ok = false;
    std::vector<BankInstrument> instruments;
};

/** One slot of a track effect chain. Order in the vector is the audio order. */
struct InsertSlot
{
    juce::PluginDescription description;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    bool bypass = false;

    juce::String displayName() const
    {
        if (plugin != nullptr)
            return plugin->getName();

        return description.name;
    }
};

struct Track
{
    Track (int indexIn, juce::String nameIn, juce::Colour colourIn);

    int index = 0;
    juce::String name;
    juce::Colour colour;
    std::atomic<float> gain { 1.0f }, pan { 0.0f }, level { 0.0f };
    std::atomic<bool> mute { false }, solo { false };

    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::PluginDescription description;
    juce::MemoryBlock pluginState;
    juce::AudioBuffer<float> buffer;
    juce::String loadedBank;
    juce::String instrumentFile;

    /** False when the instrument instance exists but its state has not been restored,
        which is how a template loads a section without paying for its samples. */
    bool instrumentLoaded = true;

    std::vector<std::unique_ptr<InsertSlot>> inserts;

    bool hasPlugin() const { return plugin != nullptr; }
    void storePluginState();
};

/** Owns the audio device, the track list, the transport, the VST3 hosting and the chains. */
class Engine : public juce::AudioIODeviceCallback,
               public juce::MidiInputCallback
{
public:
    Engine();
    ~Engine() override;

    void initialise();
    juce::AudioDeviceManager& getDeviceManager() { return deviceManager; }

    void startPlayback();
    void stopPlayback();
    void togglePlayback();
    void rewind();
    bool isPlaying() const { return playing.load(); }

    double getBeats() const;
    void setTempo (double newTempo);
    void setBeats (double beats);
    void setMasterGain (float gain);
    float getMasterGain() const { return masterGain.load(); }
    int addTrack (const juce::String& name);
    double getTempo() const { return tempo.load(); }

    std::vector<std::unique_ptr<Track>> tracks;

    // --- notes of the arrangement, shared by playback, recording and export ---
    struct SeqNote
    {
        int track = 0;
        int pitch = 60;
        double start = 0.0;     // in beats
        double length = 1.0;    // in beats
        float velocity = 0.8f;
    };

    void setNotes (const juce::var& list);
    juce::var getNotes() const;
    double lengthInBeats() const;

    void startRecording();
    void stopRecording();
    bool isRecording() const { return recording.load(); }

    /** Renders the arrangement to a 24-bit stereo WAV without touching the audio device. */
    bool exportWav (const juce::File& target, juce::String& error);
    int selectedTrack = 0;
    juce::MidiKeyboardState keyboard;

    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList knownPlugins;

    void scanPlugins (std::function<void (juce::String)> onDone);
    void loadPlugin (int trackIndex, const juce::PluginDescription&, std::function<void (juce::String)> onDone = {});
    void unloadPlugin (int trackIndex);
    void openPluginEditor (int trackIndex);

    // --- effect chain, one chain per track, order is the processing order ---
    bool addInsert (int trackIndex, const juce::PluginDescription&);
    void removeInsert (int trackIndex, int slotIndex);
    bool moveInsert (int trackIndex, int fromIndex, int toIndex);
    void setInsertBypass (int trackIndex, int slotIndex, bool bypass);
    void openInsertEditor (int trackIndex, int slotIndex);

    // --- orchestral sections: 0 strings, 1 woodwinds, 2 brass, 3 percussion ---
    static int sectionOf (int trackIndex);
    static juce::String sectionName (int section);
    void unloadSection (int section);
    bool loadSection (int section, juce::String& message);

    /** Bibliothèques Kontakt lues dans le registre Windows, avec les .nki trouvés sur disque. */
    std::vector<BankLibrary> banks;
    std::function<void()> onBanksChanged;
    void scanBanks();
    bool loadBankInstrument (int trackIndex, const juce::String& nkiPath, juce::String& message);

    juce::var toVar() const;
    void fromVar (const juce::var&);
    /** Loads a project or template, restoring only the selected sections.
        An unselected track keeps its plugin instance but receives no state. */
    void fromVarSelective (const juce::var&, bool sections[4]);

private:
    juce::AudioDeviceManager deviceManager;
    std::atomic<bool> playing { false };
    std::atomic<double> tempo { 140.0 };
    std::atomic<juce::int64> playhead { 0 };
    std::atomic<float> masterGain { 0.85f };
    std::atomic<bool> recording { false };
    std::atomic<bool> panicPending { false };

    juce::CriticalSection noteLock;
    std::vector<SeqNote> notes;
    int recordPitch = -1;
    double recordStart = 0.0;
    juce::AudioBuffer<float> mixBuffer;

    void renderBlock (juce::AudioBuffer<float>& mix, int numSamples);
    void buildMidiFor (int trackIndex, double startBeat, double endBeat, int numSamples, juce::MidiBuffer& out);
    double currentSampleRate = 48000.0;
    int currentBlockSize = 512;
    std::unique_ptr<juce::Component> pluginWindow;
    std::vector<std::unique_ptr<juce::Component>> insertWindows;

    void resetDefaultTracks();
    void preparePlugins();
    void engineLoadPluginWithState (int trackIndex, const juce::PluginDescription&, const juce::String& state);
    void postDropToPluginWindow (const juce::String& path);
    void dropBankWithRetries (const juce::String& path, int attemptsLeft);
    void focusPluginWindow();

    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Engine)
};
}
