#pragma once

#include <juce_gui_extra/juce_gui_extra.h>

#include "../Engine/Engine.h"

namespace divisi
{
/** Hosts the exact Cloudflare page in a WebView and bridges it to the engine. */
class Bridge : public juce::Component,
               public juce::DragAndDropContainer,
               private juce::Timer
{
public:
    explicit Bridge (Engine&);
    ~Bridge() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    // Called by the WebView options
    void handleEvent (const juce::var&);
    std::optional<juce::WebBrowserComponent::Resource> resource (const juce::String&);

private:
    Engine& engine;
    juce::WebBrowserComponent web;
    juce::File currentProject;
    std::unique_ptr<juce::FileChooser> chooser;
    std::vector<juce::PluginDescription> menuPlugins;
    std::vector<juce::PluginDescription> menuEffects;

    void pushState();
    void pushBanks();
    void toast (const juce::String&);
    void showTrackMenu (int trackIndex);
    void showInsertMenu (int trackIndex);
    void showTemplateMenu();
    void showAudioSettings();
    void saveProject (bool saveAs);
    void openProject();
    void importMidi();
    void exportMidi (const juce::var&);
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Bridge)
};
}
