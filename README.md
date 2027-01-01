# Face Tracker pour OBS

[English instructions](#english) · [Téléchargements / Downloads](https://github.com/Sasameche/obs-face-tracker/releases)

Filtre natif pour OBS Studio 33.0.3 sous Windows x64. Il recadre une source vidéo asynchrone autour d’un visage à la fois, sans modifier la taille de la source dans la scène.

Le filtre utilise le détecteur de visages de Windows en local. Il analyse une image en niveaux de gris réduite à environ 320 pixels sur son plus grand côté. La cadence cible est de 10 Hz. Si le détecteur travaille encore, le filtre saute l’analyse suivante. Le rendu OBS continue à sa cadence habituelle.

Le recadrage monte progressivement à environ 1,5×. Quand le visage disparaît pendant 800 ms, le filtre revient progressivement au cadre entier. Les modes webcam SDR courants NV12, I420, YUY2, UYVY, BGRA et RGBA sont pris en charge.

La détection est plus fiable avec un visage assez grand dans l’image. Sur un essai grand-angle où le visage était petit, le détecteur ne l’a trouvé que sur 2 analyses sur 180.

## Installation

1. Fermez OBS.
2. Décompressez l’archive dans `%ProgramData%\obs-studio\plugins`. La DLL doit se trouver dans `%ProgramData%\obs-studio\plugins\face-tracker\face-tracker.dll`.
3. Rouvrez OBS. Dans **Filtres** sur la source **Périphérique de capture vidéo**, ajoutez **Face Tracker - Recadrage auto** sous **Filtres d’effet**.

Pour retirer le plugin, fermez OBS et supprimez le dossier `face-tracker` ajouté à l’étape 2.

## Réglages du filtre

| Réglage | Plage | Valeur par défaut |
| --- | --- | --- |
| Zoom | 1,1× à 2,5× | 1,5× |
| Rapidité du suivi | 0 (doux) à 100 (réactif) | 50 |
| Hauteur du visage | −20 % à +20 % | 0 % |
| Délai avant retour au plan large | 0 à 5 s | 0,8 s |

Une hauteur positive remonte le visage dans le cadre, jusqu’à la limite de l’image source. La rapidité agit sur les déplacements du cadre. Le zoom conserve sa propre transition douce. Si le visage revient pendant le délai, le suivi repart du cadrage courant.

Les réglages sont propres à chaque filtre. Le bouton **Rétablir les réglages par défaut** remet les quatre valeurs du filtre ouvert.

## Compilation

Prérequis Windows x64, Visual Studio Build Tools avec C++, Windows SDK avec C++/WinRT et OBS Studio 33.0.3 installé.

```powershell
git clone --depth 1 --branch 33.0.3 https://github.com/obsproject/obs-studio.git .build/obs
.\build.cmd
```

`OBS_HOME` permet de choisir le dossier d’installation d’OBS. `OBS_SOURCE` permet de choisir le dossier des sources OBS. `build.cmd benchmark` compile également le banc de mesure qui enregistre un fichier via libobs, x264 et le multiplexeur d’OBS.

## Mesure sur la machine de développement

Deux enregistrements MKV en 1280 × 720 à 30 i/s, x264 veryfast à 4 500 kb/s. Le banc a relu la même vidéo de test avec et sans filtre et mesuré 15 secondes après 2 secondes de stabilisation.

| Mesure | Sans filtre | Avec filtre |
| --- | ---: | ---: |
| Temps CPU du processus libobs sur 15 s | 7,02 s | 9,00 s |
| Images traitées pendant la mesure | 450 | 450 |
| Images en retard au rendu | 0 | 0 |
| Images sautées à la sortie vidéo | 0 | 0 |

Le filtre a détecté le visage sur les 180 analyses comptées pendant l’ensemble de cette session de référence. La version avec réglages a aussi été validée par l’auteur dans OBS avec une Logitech C922. Les chiffres ci-dessus décrivent l’essai sur la vidéo de référence avec la version initiale du filtre.

## English

Face Tracker is a Windows x64 filter for OBS Studio. It follows one face per video source, runs detection locally at about 10 Hz, and smoothly crops the frame. Tested with OBS Studio 33.0.3 and a Logitech C922.

1. Download the Windows x64 ZIP from [GitHub Releases](https://github.com/Sasameche/obs-face-tracker/releases).
2. Close OBS and extract the ZIP into `%ProgramData%\obs-studio\plugins`. The expected DLL is `%ProgramData%\obs-studio\plugins\face-tracker\face-tracker.dll`.
3. Reopen OBS, open **Filters** on your webcam source, and add **Face Tracker - Recadrage auto** under **Effect Filters**.

The filter exposes zoom, tracking speed, vertical framing, and the delay before returning to the wide shot. The current OBS controls are in French. To uninstall, close OBS and remove the `face-tracker` folder created above.

To build from source, install Visual Studio C++ Build Tools, the Windows SDK with C++/WinRT, and OBS Studio 33.0.3. Follow the commands under **Compilation**.

## Licence / License

GPL-2.0-or-later. See [LICENSE](LICENSE).
