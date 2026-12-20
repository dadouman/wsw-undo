# WSW Undo – Retour arrière pour Wonderland Secret Worlds

[Français](#français) · [English](#english)

Mod non officiel pour **Wonderland Secret Worlds** (Midnight Synergy, 2005) qui ajoute une touche de retour arrière illimité pendant les niveaux.

Unofficial mod for **Wonderland Secret Worlds** (Midnight Synergy, 2005) that adds an unlimited in-level undo key.

---

## Français

### Ce que fait le mod

Appuie sur **U** pour revenir d'un pas en arrière, autant de fois que tu veux, dans le niveau en cours.

Tout l'état du niveau est mémorisé :
- position et direction des personnages ;
- caisses et boules, y compris celles tombées dans l'eau ou dans un trou ;
- caisses cassées et monstres tués, qui reviennent avec leur direction ;
- plaques de bois disparues ;
- objets ramassés (cristaux, pièces), boutons et barrières.

Les appuis enchaînés sur U reculent toujours d'un cran de plus, même juste après une mort (par exemple touché par un missile) ou si des objets ont bougé tout seuls entre-temps. La série s'arrête dès que tu reprends la main (flèches, Entrée, Espace, souris). Au début du niveau, un bip grave retentit et la caméra reste normale (pas de retour au survol d'introduction).

### Installation

1. Télécharge `dinput.dll` dans la [dernière release](../../releases/latest).
2. Copie-le dans le dossier du jeu, à côté de `wswgame.exe`.
3. Lance le jeu normalement. Un bip au démarrage indique que le mod est actif.

Aucun fichier du jeu n'est modifié. Le jeu charge cette DLL à la place de la `dinput.dll` de Windows, et elle transmet tout à la vraie.

**Désinstallation** : supprime `dinput.dll` du dossier du jeu.

Un journal est écrit dans `wsw_undo.log`, dans le dossier du jeu.

### Limites

- Le chronomètre du niveau n'est pas remis en arrière.
- Pas de « refaire » (redo).
- L'historique est effacé quand on recommence ou change de niveau.
- Les animations en cours redémarrent après un retour arrière.

### Compatibilité

- Testé avec la version PC complète de Wonderland Secret Worlds sous Windows 10/11.
- Le mod vérifie qu'il reconnaît bien le jeu avant d'agir. Sinon, il ne fait rien.
- Analyse VirusTotal de `dinput.dll` v2.1 : [rapport](https://www.virustotal.com/gui/file/cdf8ef697312b63e77ca235a6f2b79e3adfe26924eaf9f5d5a28e1fcb7ec641d). Un seul moteur sur 48 (Cynet, détection par apprentissage automatique) la signale : c'est une fausse alerte liée à la technique du mod (DLL proxy, modification du jeu en mémoire, lecture de la touche U). Le code source complet est dans ce dépôt.

### Variante sans installation

`launcher/WSW_Undo_Lancer.ps1` injecte `wsw_undo.dll` (fourni dans la release) dans le jeu déjà lancé, avant d'entrer dans un niveau :

    powershell -ExecutionPolicy Bypass -File .\WSW_Undo_Lancer.ps1

N'utilise pas les deux variantes en même temps.

---

## English

### What it does

Press **U** to step back one move, as many times as you like, within the current level.

The whole level state is saved:
- character positions and facing directions;
- boxes and boulders, including those that fell into water or holes;
- broken boxes and killed monsters, which come back facing the same way;
- vanished wooden floating planks;
- collected items (crystals, coins), buttons and gates.

Repeated U presses always go one step further back, even right after dying (e.g. hit by a missile) or if objects moved on their own in between. The chain ends as soon as you take control again (arrows, Enter, Space, mouse). At the start of the level a low beep sounds and the camera stays normal (no return to the intro fly-over).

### Installation

1. Download `dinput.dll` from the [latest release](../../releases/latest).
2. Copy it into the game folder, next to `wswgame.exe`.
3. Start the game as usual. A beep at startup means the mod is active.

No game file is modified. The game loads this DLL instead of the Windows `dinput.dll`, and it forwards everything to the real one.

**Uninstall**: delete `dinput.dll` from the game folder.

A log is written to `wsw_undo.log` in the game folder.

### Limitations

- The level timer is not rewound.
- No redo.
- History is cleared when you restart or change level.
- Running animations restart after an undo.

### Compatibility

- Tested with the full PC version of Wonderland Secret Worlds on Windows 10/11.
- The mod checks that it recognizes the game before doing anything; otherwise it stays inactive.
- VirusTotal scan of `dinput.dll` v2.1: [report](https://www.virustotal.com/gui/file/cdf8ef697312b63e77ca235a6f2b79e3adfe26924eaf9f5d5a28e1fcb7ec641d). Only 1 engine out of 48 (Cynet, machine-learning detection) flags it: a false positive caused by how the mod works (proxy DLL, in-memory game patching, reading the U key). The full source code is in this repository.

---

## Comment ça marche / How it works

- Une DLL proxy `dinput.dll` se charge avec le jeu et retrouve le module de jeu Blitz3D en mémoire (ancres + 24 contrôles).
- Elle redirige 259 appels du module vers des fonctions 3D du moteur (création, suppression, cacher/montrer, position, rotation, texture, animation) pour suivre les objets 3D et les cacher au lieu de les détruire.
- À chaque changement d'état au repos, elle mémorise les tableaux numériques du jeu, une liste de variables et les objets 3D (jusqu'à 600 pas). U restaure l'instantané précédent.

A proxy `dinput.dll` loads with the game, locates the Blitz3D game module in memory, hooks 259 engine calls to track 3D entities (hiding them instead of freeing them), snapshots the level state at rest (up to 600 steps), and restores it on U.

## Versions

- **2.1** : U enchaînés toujours un cran plus loin ; début de niveau sans le survol d'introduction. / Chained U always goes further back; level start without the intro fly-over.
- **2.0** : première version publique. / First public version.

## Compilation / Building

Avec [Zig](https://ziglang.org/) (ou `pip install ziglang`) :

    cd src
    zig cc -target x86-windows-gnu -mcpu=i686 -O2 -shared -DPROXY -o dinput.dll wsw_undo2.c dinput.def -luser32
    zig cc -target x86-windows-gnu -mcpu=i686 -O2 -shared -o wsw_undo.dll wsw_undo2.c -luser32

`tools/gen2.py` a servi à générer `src/wsw_v2.h` à partir d'une analyse du module du jeu ; il n'est pas nécessaire pour compiler. Aucun fichier du jeu n'est inclus dans ce dépôt.

`tools/gen2.py` was used to generate `src/wsw_v2.h` from an analysis of the game module; it is not needed to build. No game files are included in this repository.

## Mentions / Credits

- Wonderland Secret Worlds © Midnight Synergy. Ce projet n'est ni affilié ni approuvé par Midnight Synergy. / This project is not affiliated with or endorsed by Midnight Synergy.
- Mod : dadouman.
- Licence du code du mod : MIT (voir `LICENSE`).
