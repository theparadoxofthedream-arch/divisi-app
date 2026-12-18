#include "Bridge.h"

#include "BinaryData.h"

namespace divisi
{
namespace
{
juce::WebBrowserComponent::Resource makeResource (const void* data, size_t size, const juce::String& mime)
{
    juce::WebBrowserComponent::Resource resource;
    resource.data.resize (size);
    std::memcpy (resource.data.data(), data, size);
    resource.mimeType = mime;
    return resource;
}

/** The page stays byte-identical on disk; only a script tag is added when it is served,
    so the WebView can reach the engine without changing a single pixel. */
juce::String pageWithBridge()
{
    auto html = juce::String::fromUTF8 (BinaryData::divisi_ui_html, BinaryData::divisi_ui_htmlSize);
    const juce::String tag ("<script src=\"/bridge.js\"></script>");

    if (html.containsIgnoreCase ("</body>"))
        html = html.replace ("</body>", tag + "</body>");
    else
        html += tag;

    return html;
}

juce::WebBrowserComponent::Options buildOptions (Bridge* self)
{
    using Options = juce::WebBrowserComponent::Options;

    auto options = Options {}
        .withBackend (Options::Backend::webview2)
        .withNativeIntegrationEnabled()
        .withEventListener (juce::Identifier ("divisi"), [self] (const juce::var& value)
        {
            self->handleEvent (value);
        })
        .withResourceProvider ([self] (const juce::String& url)
        {
            return self->resource (url);
        });

   #if JUCE_WINDOWS
    options = options.withWinWebView2Options (
        Options::WinWebView2 {}.withUserDataFolder (
            juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                .getChildFile ("Divisi/WebView2")));
   #endif

    return options;
}
}

Bridge::Bridge (Engine& e)
    : engine (e), web (buildOptions (this))
{
    addAndMakeVisible (web);
    setWantsKeyboardFocus (true);

    web.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    startTimerHz (12);

    engine.onBanksChanged = [this] { pushBanks(); };

    engine.scanPlugins ([this] (juce::String message) { toast (message); });
    engine.scanBanks();
}

Bridge::~Bridge()
{
    stopTimer();
    engine.onBanksChanged = nullptr;
}

void Bridge::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff001942));
}

void Bridge::resized()
{
    web.setBounds (getLocalBounds());
}

bool Bridge::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress (',', juce::ModifierKeys::ctrlModifier, 0))
    {
        showAudioSettings();
        return true;
    }

    return false;
}

std::optional<juce::WebBrowserComponent::Resource> Bridge::resource (const juce::String& url)
{
    if (url.isEmpty() || url == "/" || url == "/index.html")
    {
        static const auto page = pageWithBridge();
        const auto utf8 = page.toRawUTF8();
        return makeResource (utf8, std::strlen (utf8), "text/html; charset=utf-8");
    }

    if (url == "/bridge.js")
        return makeResource (BinaryData::bridge_js, (size_t) BinaryData::bridge_jsSize,
                             "text/javascript; charset=utf-8");

    return std::nullopt;
}

void Bridge::timerCallback()
{
    pushState();
}

void Bridge::pushState()
{
    auto* state = new juce::DynamicObject();
    state->setProperty ("playing", engine.isPlaying());
    state->setProperty ("ticks", engine.getBeats() * 4.0);
    state->setProperty ("bpm", engine.getTempo());
    state->setProperty ("selected", engine.selectedTrack);
    state->setProperty ("banks", (int) engine.banks.size());

    juce::Array<juce::var> trackArray;

    for (auto& track : engine.tracks)
    {
        auto* item = new juce::DynamicObject();
        item->setProperty ("name", track->name);
        item->setProperty ("level", (double) track->level.load());
        item->setProperty ("mute", track->mute.load());
        item->setProperty ("plugin", track->hasPlugin() ? track->plugin->getName() : juce::String());
        item->setProperty ("bank", track->loadedBank);
        trackArray.add (juce::var (item));
    }

    state->setProperty ("tracks", trackArray);

    auto json = juce::JSON::toString (juce::var (state), true);
    web.evaluateJavascript ("window.__divisiOnState && window.__divisiOnState(" + json + ");", nullptr);
}

void Bridge::pushBanks()
{
    auto* root = new juce::DynamicObject();
    juce::Array<juce::var> libraries;

    for (auto& library : engine.banks)
    {
        auto* item = new juce::DynamicObject();
        item->setProperty ("ed", library.maker);
        item->setProperty ("n", library.name);
        item->setProperty ("eng", library.engine);
        item->setProperty ("size", library.size);
        item->setProperty ("path", library.path);
        item->setProperty ("ok", library.ok);

        juce::Array<juce::var> instruments;

        for (auto& instrument : library.instruments)
        {
            auto* entry = new juce::DynamicObject();
            entry->setProperty ("name", instrument.name);
            entry->setProperty ("path", instrument.path);
            entry->setProperty ("size", instrument.size);
            entry->setProperty ("art", instrument.articulations);
            entry->setProperty ("mics", instrument.mics);
            entry->setProperty ("loaded", instrument.loaded);
            instruments.add (juce::var (entry));
        }

        item->setProperty ("ins", instruments);
        libraries.add (juce::var (item));
    }

    root->setProperty ("libraries", libraries);

    auto json = juce::JSON::toString (juce::var (root), true);
    web.evaluateJavascript ("window.__divisiBanks && window.__divisiBanks(" + json + ");", nullptr);
}

void Bridge::toast (const juce::String& message)
{
    web.evaluateJavascript ("window.__divisiToast && window.__divisiToast("
                                + juce::JSON::toString (juce::var (message)) + ");",
                            nullptr);
}

void Bridge::handleEvent (const juce::var& value)
{
    auto* object = value.getDynamicObject();
    if (object == nullptr)
        return;

    const auto command = object->getProperty ("cmd").toString();
    const auto index = (int) object->getProperty ("index");

    if (command == "ready" || command == "state")
    {
        pushState();
        pushBanks();
    }
    else if (command == "play")
    {
        engine.togglePlayback();
        pushState();
    }
    else if (command == "stop")
    {
        engine.stopPlayback();
        pushState();
    }
    else if (command == "rewind")
    {
        engine.rewind();
        pushState();
    }
    else if (command == "tempo")
    {
        engine.setTempo ((double) object->getProperty ("value"));
    }
    else if (command == "select")
    {
        engine.selectedTrack = juce::jlimit (0, (int) engine.tracks.size() - 1, index);
    }
    else if (command == "menu")
    {
        showTrackMenu (juce::jlimit (0, (int) engine.tracks.size() - 1, index));
    }
    else if (command == "scan")
    {
        engine.scanPlugins ([this] (juce::String message) { toast (message); });
    }
    else if (command == "settings")
    {
        showAudioSettings();
    }
    else if (command == "banks.scan")
    {
        engine.scanBanks();
    }
    else if (command == "bank.load")
    {
        const auto path = object->getProperty ("path").toString();
        const auto track = juce::jlimit (0, (int) engine.tracks.size() - 1,
                                         (int) object->getProperty ("track"));

        juce::String message;
        const bool ok = engine.loadBankInstrument (track, path, message);

        web.evaluateJavascript ("window.__divisiBankResult && window.__divisiBankResult("
                                    + juce::String (ok ? "true" : "false") + ","
                                    + juce::JSON::toString (juce::var (message)) + ");",
                                nullptr);

        if (ok)
            engine.scanBanks();

        pushState();
    }
    else if (command == "save")
    {
        saveProject (false);
    }
    else if (command == "saveAs")
    {
        saveProject (true);
    }
    else if (command == "open")
    {
        openProject();
    }
    else if (command == "note")
    {
        const int note = (int) object->getProperty ("note");
        const bool on = (bool) object->getProperty ("on");

        if (on) engine.keyboard.noteOn (1, note, 0.8f);
        else    engine.keyboard.noteOff (1, note, 0.0f);
    }
}

void Bridge::showTrackMenu (int trackIndex)
{
    juce::PopupMenu menu;
    juce::PopupMenu instruments;

    menuPlugins.clear();

    for (auto& description : engine.knownPlugins.getTypes())
    {
        if (! description.isInstrument)
            continue;

        menuPlugins.push_back (description);
        instruments.addItem ((int) menuPlugins.size(),
                             description.manufacturerName + " — " + description.name);
    }

    if (instruments.getNumItems() == 0)
        instruments.addItem (-1, "Aucun VST3 détecté — réanalyser", false, false);

    menu.addSectionHeader (engine.tracks[(size_t) trackIndex]->name);
    menu.addSubMenu ("Instrument (VST3)", instruments);
    menu.addItem (900, "Ouvrir l'interface de l'instrument",
                  engine.tracks[(size_t) trackIndex]->hasPlugin());
    menu.addItem (901, "Retirer l'instrument",
                  engine.tracks[(size_t) trackIndex]->hasPlugin());
    menu.addSeparator();
    menu.addItem (910, "Réanalyser les VST3");
    menu.addItem (911, "Réglages audio…");

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&web)
                                                    .withParentComponent (this),
                        [this, trackIndex] (int result)
                        {
                            if (result == 0)
                                return;

                            if (result >= 1 && result <= (int) menuPlugins.size())
                            {
                                const auto description = menuPlugins[(size_t) (result - 1)];

                                engine.loadPlugin (trackIndex, description, [this] (juce::String message)
                                {
                                    toast (message);
                                    pushState();
                                });
                            }
                            else if (result == 900)
                            {
                                engine.openPluginEditor (trackIndex);
                            }
                            else if (result == 901)
                            {
                                engine.unloadPlugin (trackIndex);
                                pushState();
                            }
                            else if (result == 910)
                            {
                                engine.scanPlugins ([this] (juce::String message) { toast (message); });
                            }
                            else if (result == 911)
                            {
                                showAudioSettings();
                            }
                        });
}

void Bridge::showAudioSettings()
{
    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (engine.getDeviceManager(),
                                                                          0, 2, 2, 2,
                                                                          true, true, true, false);
    selector->setSize (520, 420);

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (selector.release());
    options.dialogTitle = "Réglages audio";
    options.dialogBackgroundColour = juce::Colour (0xff001942);
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = true;
    options.componentToCentreAround = this;
    options.launchAsync();
}

void Bridge::saveProject (bool saveAs)
{
    if (! saveAs && currentProject != juce::File())
    {
        currentProject.replaceWithText (juce::JSON::toString (engine.toVar(), true));
        toast ("Projet enregistré");
        return;
    }

    auto start = currentProject != juce::File()
                    ? currentProject
                    : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                          .getChildFile ("Projet.divisi");

    chooser = std::make_unique<juce::FileChooser> ("Enregistrer le projet", start, "*.divisi");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();
                              if (file == juce::File())
                                  return;

                              currentProject = file.withFileExtension (".divisi");
                              currentProject.replaceWithText (juce::JSON::toString (engine.toVar(), true));
                              toast ("Projet enregistré");
                          });
}

void Bridge::openProject()
{
    chooser = std::make_unique<juce::FileChooser> ("Ouvrir le projet",
                                                   juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                   "*.divisi");
    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();
                              if (! file.existsAsFile())
                                  return;

                              currentProject = file;
                              engine.fromVar (juce::JSON::parse (file.loadFileAsString()));
                              pushState();
                              toast ("Projet ouvert");
                          });
}
}
