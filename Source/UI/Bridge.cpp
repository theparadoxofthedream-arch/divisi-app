#include "Bridge.h"

#include "BinaryData.h"
#include "../Midi/MidiFile.h"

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
    state->setProperty ("recording", engine.isRecording());
    state->setProperty ("lengthBeats", engine.lengthInBeats());

    juce::Array<juce::var> trackArray;

    for (auto& track : engine.tracks)
    {
        auto* item = new juce::DynamicObject();
        item->setProperty ("name", track->name);
        item->setProperty ("level", (double) track->level.load());
        item->setProperty ("mute", track->mute.load());
        item->setProperty ("plugin", track->hasPlugin() ? track->plugin->getName() : juce::String());
        item->setProperty ("bank", track->loadedBank);
        item->setProperty ("loaded", track->instrumentLoaded);
        item->setProperty ("inserts", (int) track->inserts.size());

        juce::Array<juce::var> chain;

        for (auto& slot : track->inserts)
        {
            if (slot == nullptr)
                continue;

            auto* entry = new juce::DynamicObject();
            entry->setProperty ("name", slot->displayName());
            entry->setProperty ("bypass", slot->bypass);
            chain.add (juce::var (entry));
        }

        item->setProperty ("chain", chain);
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
    else if (command == "seek")
    {
        engine.setBeats ((double) object->getProperty ("beats"));
        pushState();
    }
    else if (command == "master.gain")
    {
        engine.setMasterGain ((float) (double) object->getProperty ("value"));
        pushState();
    }
    else if (command == "track.add")
    {
        engine.addTrack (object->getProperty ("name").toString());
        pushState();
    }
    else if (command == "inserts.menu")
    {
        showInsertMenu (index);
    }
    else if (command == "gain")
    {
        if (index >= 0 && index < (int) engine.tracks.size())
            engine.tracks[(size_t) index]->gain = (float) (double) object->getProperty ("value");

        pushState();
    }
    else if (command == "pan")
    {
        if (index >= 0 && index < (int) engine.tracks.size())
            engine.tracks[(size_t) index]->pan = (float) (double) object->getProperty ("value");

        pushState();
    }
    else if (command == "template.menu")
    {
        showTemplateMenu();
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
    else if (command == "midi.import")
    {
        importMidi();
    }
    else if (command == "midi.export")
    {
        exportMidi (object->getProperty ("data"));
    }
    else if (command == "plugins.get")
    {
        const auto types = engine.knownPlugins.getTypes();
        auto* root = new juce::DynamicObject();
        juce::Array<juce::var> list;

        for (int i = 0; i < types.size(); ++i)
        {
            const auto& d = types.getReference (i);
            auto* item = new juce::DynamicObject();
            item->setProperty ("i", i);
            item->setProperty ("n", d.name);
            item->setProperty ("ed", d.manufacturerName);
            item->setProperty ("cat", d.category);
            item->setProperty ("ins", d.isInstrument);
            list.add (juce::var (item));
        }

        root->setProperty ("plugins", list);
        root->setProperty ("selected", engine.selectedTrack);
        auto json = juce::JSON::toString (juce::var (root), true);
        web.evaluateJavascript ("window.__divisiPlugins && window.__divisiPlugins(" + json + ");", nullptr);
    }
    else if (command == "plugin.add")
    {
        const auto types = engine.knownPlugins.getTypes();

        if (index < 0 || index >= types.size())
            toast ("Plugin inconnu");
        else
        {
            const auto d = types.getReference (index);
            const int track = (int) object->getProperty ("track");

            if (d.isInstrument)
            {
                engine.loadPlugin (track, d, [this] (juce::String message)
                {
                    toast (message);
                    pushState();
                });
            }
            else if (engine.addInsert (track, d))
                toast (d.name + " insere sur la piste " + juce::String (track + 1));
            else
                toast ("Effet impossible a charger");

            pushState();
        }
    }
    else if (command == "bank.drag")
    {
        const juce::File file (object->getProperty ("path").toString());

        if (file.existsAsFile())
        {
            performExternalDragDropOfFiles (juce::StringArray (file.getFullPathName()), false, this,
                                            [this] { toast ("Depot termine"); });
        }
        else
        {
            toast ("Fichier introuvable : " + file.getFullPathName());
        }
    }
    else if (command == "bank.reveal")
    {
        const juce::File file (object->getProperty ("path").toString());

        if (file.existsAsFile())
            file.revealToUser();
        else
            toast ("Fichier introuvable");
    }
    else if (command == "notes.set")
    {
        engine.setNotes (object->getProperty ("notes"));
    }
    else if (command == "notes.get")
    {
        web.evaluateJavascript ("window.__divisiNotes && window.__divisiNotes("
                                    + juce::JSON::toString (engine.getNotes(), true) + ");",
                                nullptr);
    }
    else if (command == "record")
    {
        if (engine.isRecording())
            engine.stopRecording();
        else
            engine.startRecording();

        pushState();
    }
    else if (command == "export.wav")
    {
        chooser = std::make_unique<juce::FileChooser> ("Exporter l'audio",
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                                                           .getChildFile ("Divisi.wav"),
                                                       "*.wav");

        chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
        {
            auto file = fc.getResult();

            if (file == juce::File())
                return;

            file = file.withFileExtension (".wav");
            toast ("Rendu en cours...");

            juce::String error;

            if (engine.exportWav (file, error))
                toast ("Exporte : " + file.getFileName());
            else
                toast ("Echec : " + error);

            pushState();
        });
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
    menuEffects.clear();

    for (auto& description : engine.knownPlugins.getTypes())
    {
        if (! description.isInstrument)
            continue;

        menuPlugins.push_back (description);
        instruments.addItem ((int) menuPlugins.size(),
                             description.manufacturerName + " â " + description.name);
    }

    if (instruments.getNumItems() == 0)
        instruments.addItem (-1, "Aucun VST3 dÃ©tectÃ© â rÃ©analyser", false, false);

    menu.addSectionHeader (engine.tracks[(size_t) trackIndex]->name);
    menu.addSubMenu ("Instrument (VST3)", instruments);
    menu.addItem (900, "Ouvrir l'interface de l'instrument",
                  engine.tracks[(size_t) trackIndex]->hasPlugin());
    menu.addItem (901, "Retirer l'instrument",
                  engine.tracks[(size_t) trackIndex]->hasPlugin());
    menu.addSeparator();
    juce::PopupMenu effects;

    for (auto& description : engine.knownPlugins.getTypes())
    {
        if (description.isInstrument)
            continue;

        menuEffects.push_back (description);
        effects.addItem (1000 + (int) menuEffects.size(),
                         description.manufacturerName + " â " + description.name);
    }

    if (effects.getNumItems() == 0)
        effects.addItem (-1, "Aucun effet VST3 dÃ©tectÃ©", false, false);

    menu.addSubMenu ("Effets (VST3)", effects);
    menu.addItem (902, "ChaÃ®ne d'effetsâ¦", engine.tracks[(size_t) trackIndex]->inserts.size() > 0);

    const int section = Engine::sectionOf (trackIndex);
    bool sectionLoaded = false;

    for (auto& track : engine.tracks)
        if (Engine::sectionOf (track->index) == section && track->hasPlugin())
            sectionLoaded = true;

    menu.addItem (920, juce::String (sectionLoaded ? "DÃ©charger la section " : "Recharger la section ")
                        + Engine::sectionName (section));
    menu.addItem (910, "RÃ©analyser les VST3");
    menu.addItem (911, "RÃ©glages audioâ¦");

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
                            else if (result >= 1001 && result <= 1000 + (int) menuEffects.size())
                            {
                                const auto description = menuEffects[(size_t) (result - 1001)];

                                if (engine.addInsert (trackIndex, description))
                                    toast (description.name + " ajoutÃ© sur " + engine.tracks[(size_t) trackIndex]->name);
                                else
                                    toast ("Effet impossible Ã  charger");

                                pushState();
                            }
                            else if (result == 902)
                            {
                                showInsertMenu (trackIndex);
                            }
                            else if (result == 920)
                            {
                                const int section = Engine::sectionOf (trackIndex);
                                bool loaded = false;

                                for (auto& track : engine.tracks)
                                    if (Engine::sectionOf (track->index) == section && track->hasPlugin())
                                        loaded = true;

                                if (loaded)
                                {
                                    engine.unloadSection (section);
                                    toast ("Section " + Engine::sectionName (section) + " dÃ©chargÃ©e");
                                }
                                else
                                {
                                    juce::String message;
                                    engine.loadSection (section, message);
                                    toast (message);
                                }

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

void Bridge::showInsertMenu (int trackIndex)
{
    auto& track = *engine.tracks[(size_t) trackIndex];

    juce::PopupMenu chain;

    for (int i = 0; i < (int) track.inserts.size(); ++i)
    {
        auto* slot = track.inserts[(size_t) i].get();

        if (slot == nullptr)
            continue;

        juce::PopupMenu slotMenu;
        slotMenu.addItem (2000 + i * 10 + 1, "Ouvrir l'interface");
        slotMenu.addItem (2000 + i * 10 + 2, slot->bypass ? "RÃ©activer" : "Contourner");
        slotMenu.addItem (2000 + i * 10 + 3, "Monter", i > 0);
        slotMenu.addItem (2000 + i * 10 + 4, "Descendre", i < (int) track.inserts.size() - 1);
        slotMenu.addItem (2000 + i * 10 + 5, "Retirer");

        chain.addSubMenu (juce::String (i + 1) + ". " + slot->displayName()
                              + (slot->bypass ? " (contournÃ©)" : juce::String()), slotMenu);
    }

    if (chain.getNumItems() == 0)
        return;

    chain.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&web)
                                                     .withParentComponent (this),
                         [this, trackIndex] (int result)
                         {
                             if (result < 2001)
                                 return;

                             const int index = (result - 2000) / 10;
                             const int action = result % 10;
                             auto& inserts = engine.tracks[(size_t) trackIndex]->inserts;

                             if (index < 0 || index >= (int) inserts.size())
                                 return;

                             if (action == 1)
                                 engine.openInsertEditor (trackIndex, index);
                             else if (action == 2)
                                 engine.setInsertBypass (trackIndex, index, ! inserts[(size_t) index]->bypass);
                             else if (action == 3)
                                 engine.moveInsert (trackIndex, index, index - 1);
                             else if (action == 4)
                                 engine.moveInsert (trackIndex, index, index + 1);
                             else if (action == 5)
                                 engine.removeInsert (trackIndex, index);

                             pushState();
                         });
}

void Bridge::showTemplateMenu()
{
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("Divisi")
                   .getChildFile ("Templates");
    dir.createDirectory();

    juce::PopupMenu menu;
    menu.addItem (1, "Enregistrer ce projet comme template...");

    juce::Array<juce::File> files;

    for (const auto& entry : juce::RangedDirectoryIterator (dir, false, "*.divisi"))
        files.add (entry.getFile());

    menu.addSeparator();

    if (files.isEmpty())
        menu.addItem (2, "Aucun template enregistre", false, false);

    for (int i = 0; i < files.size(); ++i)
        menu.addItem (100 + i, files[i].getFileNameWithoutExtension());

    juce::Component::SafePointer<Bridge> safe (this);
    auto snapshot = files;

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                        [safe, dir, snapshot] (int result) mutable
    {
        if (safe == nullptr || result == 0)
            return;

        if (result == 1)
        {
            safe->chooser = std::make_unique<juce::FileChooser> ("Nom du template",
                                                                 dir.getChildFile ("Mon template.divisi"),
                                                                 "*.divisi");

            safe->chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                            | juce::FileBrowserComponent::canSelectFiles,
                                        [safe] (const juce::FileChooser& fc)
            {
                if (safe == nullptr)
                    return;

                auto file = fc.getResult();

                if (file == juce::File())
                    return;

                file = file.withFileExtension (".divisi");
                file.replaceWithText (juce::JSON::toString (juce::var (safe->engine.toVar()), true));
                safe->toast ("Template enregistre : " + file.getFileNameWithoutExtension());
            });

            return;
        }

        const int which = result - 100;

        if (which >= 0 && which < snapshot.size())
        {
            auto parsed = juce::JSON::parse (snapshot[which].loadFileAsString());

            if (parsed.isObject())
            {
                safe->engine.fromVar (parsed);
                safe->pushState();
                safe->toast ("Template charge : " + snapshot[which].getFileNameWithoutExtension());
            }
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
    options.dialogTitle = "RÃ©glages audio";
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
        toast ("Projet enregistrÃ©");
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
                              toast ("Projet enregistrÃ©");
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

                              juce::PopupMenu sections;
                              sections.addSectionHeader ("Que charger dans ce projet ?");
                              sections.addItem (1, "Tout");
                              sections.addItem (2, "Cordes seulement");
                              sections.addItem (3, "Bois seulement");
                              sections.addItem (4, "Cuivres seulement");
                              sections.addItem (5, "Percussions seulement");
                              sections.addItem (6, "Structure seule â rien n'est chargÃ©");

                              sections.showMenuAsync (juce::PopupMenu::Options()
                                                          .withTargetComponent (&web)
                                                          .withParentComponent (this),
                                                      [this, file] (int choice)
                                                      {
                                                          if (choice == 0)
                                                              return;

                                                          bool load[4] = { false, false, false, false };

                                                          if (choice == 1)
                                                              load[0] = load[1] = load[2] = load[3] = true;
                                                          else if (choice >= 2 && choice <= 5)
                                                              load[choice - 2] = true;

                                                          engine.fromVarSelective (juce::JSON::parse (file.loadFileAsString()),
                                                                                   load);
                                                          pushState();
                                                          toast (choice == 6 ? "Structure chargÃ©e, instruments vides"
                                                                             : "Projet ouvert");
                                                      });
                          });
}

void Bridge::importMidi()
{
    chooser = std::make_unique<juce::FileChooser> ("Importer un fichier MIDI",
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.mid;*.midi");
    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();
                              if (! file.existsAsFile())
                                  return;

                              midi::File parsed;
                              juce::String error;

                              if (! midi::readFile (file, parsed, error))
                              {
                                  toast ("MIDI illisible : " + error);
                                  return;
                              }

                              const auto payload = juce::JSON::toString (midi::toVar (parsed), true);
                              web.evaluateJavascript ("window.__divisiMidiImport && window.__divisiMidiImport("
                                                          + payload + ");",
                                                      nullptr);
                              const double ticksPerBeat = (double) juce::jmax (1, parsed.ticksPerQuarter);
                              juce::Array<juce::var> noteArray;

                              for (size_t ti = 0; ti < parsed.tracks.size(); ++ti)
                              {
                                  const int engineTrack = juce::jlimit (0, juce::jmax (0, (int) engine.tracks.size() - 1), (int) ti);

                                  for (auto& n : parsed.tracks[ti].notes)
                                  {
                                      auto* object = new juce::DynamicObject();
                                      object->setProperty ("track", engineTrack);
                                      object->setProperty ("pitch", n.pitch);
                                      object->setProperty ("start", (double) n.start / ticksPerBeat);
                                      object->setProperty ("length", juce::jmax (0.05, (double) n.length / ticksPerBeat));
                                      object->setProperty ("velocity", juce::jlimit (0.05, 1.0, (double) n.velocity / 127.0));
                                      noteArray.add (juce::var (object));
                                  }
                              }

                              engine.setNotes (juce::var (noteArray));
                              engine.setTempo (parsed.tempo);
                              pushState();
                              toast (juce::String ((int) parsed.tracks.size()) + " piste(s) MIDI import\u00e9e(s)");
                          });
}

void Bridge::exportMidi (const juce::var& data)
{
    midi::File parsed;
    juce::String error;

    if (! midi::fromVar (data, parsed, error))
    {
        toast ("Export MIDI impossible : " + error);
        return;
    }

    chooser = std::make_unique<juce::FileChooser> ("Exporter en MIDI",
        juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Divisi.mid"),
        "*.mid");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, parsed] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();
                              if (file == juce::File())
                                  return;

                              juce::String writeError;
                              if (midi::writeFile (file.withFileExtension (".mid"), parsed, writeError))
                                  toast ("MIDI export\u00e9");
                              else
                                  toast ("Ecriture impossible : " + writeError);
                          });
}
}
