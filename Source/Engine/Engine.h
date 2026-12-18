#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

namespace divisi
{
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

    bool hasPlugin() const { return plugin != nullptr; }
    void storePluginState();
};

/** Owns the audio device, the track list, the transport and the VST3 hosting. */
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
    double getTempo() const { return tempo.load(); }

    std::vector<std::unique_ptr<Track>> tracks;
    int selectedTrack = 0;
    juce::MidiKeyboardState keyboard;

    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList knownPlugins;

    void scanPlugins (std::function<void (juce::String)> onDone);
    void loadPlugin (int trackIndex, const juce::PluginDescription&, std::function<void (juce::String)> onDone = {});
    void unloadPlugin (int trackIndex);
    void openPluginEditor (int trackIndex);

    juce::var toVar() const;
    void fromVar (const juce::var&);

private:
    juce::AudioDeviceManager deviceManager;
    std::atomic<bool> playing { false };
    std::atomic<double> tempo { 140.0 };
    std::atomic<juce::int64> playhead { 0 };
    double currentSampleRate = 48000.0;
    int currentBlockSize = 512;
    std::unique_ptr<juce::Component> pluginWindow;

    void resetDefaultTracks();
    void preparePlugins();
    void engineLoadPluginWithState (int trackIndex, const juce::PluginDescription&, const juce::String& state);

    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Engine)
};
}
