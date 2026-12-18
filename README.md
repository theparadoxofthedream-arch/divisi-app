# Divisi

Application de musique à l'image : le moteur audio et l'hébergement VST3 viennent d'un code de type CDAW (JUCE), et l'interface est **exactement** la page publiée sur Cloudflare (`divisi-apercu.meridien.workers.dev`).

## Pourquoi l'interface est identique

La page n'est pas redessinée en C++ : elle est embarquée telle quelle (WebView2) et le code C++ se branche dessus par un pont natif. Les pixels, les couleurs, les icônes, les espaces Arrangement / Composition / Inspecteur / Mixage / Références / Banques / Partition restent ceux de la maquette, au byte près.

Le pont n'ajoute aucun élément visuel. Il branche :

- la lecture, le stop, le retour au début et le compteur `001.01.000` sur le moteur audio ;
- le tempo (badge BPM) sur l'horloge du moteur ;
- l'instrument VST3 chargé sur chaque piste (clic droit sur une piste) ;
- l'enregistrement, l'ouverture et la sauvegarde de projet ;
- les réglages audio (clic droit sur une piste, ou `Ctrl+,`).

## Kontakt et les autres VST3

Les instruments sont cherchés dans `C:\Program Files\Common Files\VST3` et dans les dossiers VST3 de l'utilisateur. Clic droit sur une piste, sous-menu **Instrument (VST3)**, choisir Kontakt : il se charge sur la piste, son interface s'ouvre, et les notes du clavier MIDI lui sont envoyées.

## Construire

L'interface est téléchargée et déchiffrée à la construction (elle vit chiffrée dans le dépôt public de l'aperçu, pour ne pas dupliquer deux versions).

```powershell
scripts\fetch-ui.ps1      # écrit assets/divisi_ui.html
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

## Licence

Le code d'engine réutilise des motifs de CDAW (AGPL-3.0). Divisi est donc distribué sous AGPL-3.0 : le code source doit rester disponible pour quiconque reçoit le binaire.
