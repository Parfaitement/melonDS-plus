<p align="center"><img src="res/icon/melon_128x128.png" width="128"></p>
<h2 align="center"><b>melonDS+</b></h2>
<p align="center">
Une fork non officielle de <a href="https://github.com/melonDS-emu/melonDS">melonDS</a>, pensée pour rendre le jeu au quotidien plus agréable.
<br><br>
<a href="https://github.com/melonDS-emu/melonDS"><img src="https://img.shields.io/badge/bas%C3%A9%20sur-melonDS%201.1-%235c913b.svg"></a>
<a href="https://www.gnu.org/licenses/gpl-3.0"><img src="https://img.shields.io/badge/Licence-GPL%20v3-%23ff554d.svg"></a>
<img src="https://img.shields.io/badge/plateforme-Windows-%230078d4.svg">
<br><br>
<a href="README.md">English</a> · <b>Français</b>
</p>

---

> [!IMPORTANT]
> melonDS+ **n'est pas lié à l'équipe de melonDS**. C'est une fork personnelle faite pour améliorer l'expérience de jeu, testée surtout sur les jeux Pokémon, mais rien n'y est propre à Pokémon : elle doit marcher avec n'importe quel jeu DS.
> Pour l'émulateur officiel, les bugs d'émulation et le support, direction le [projet melonDS](https://github.com/melonDS-emu/melonDS).

## Fonctionnalités

### 📚 Bibliothèque de jeux
L'écran d'accueil liste tes jeux DS avec leurs icônes. Choisis un dossier de ROMs ou glisse des fichiers `.nds` dedans, puis double-clique sur un jeu pour jouer. Les jeux sont regroupés par dossier, et il y a une barre de recherche.

### 💾 Protection des sauvegardes
melonDS réécrit le fichier de save directement à sa place. Si l'émulateur est fermé ou plante au mauvais moment, le `.sav` peut se retrouver vide, et le jeu peut ensuite l'écraser avec une save vierge au démarrage suivant. melonDS+ empêche ça :

- Les saves sont écrites de façon **atomique** (dans un fichier temporaire, puis échangées), un `.sav` n'est donc jamais à moitié écrit ou vide.
- La version précédente est gardée en **`.sav.bak`** à chaque écriture.
- Si une écriture devait effacer la majeure partie d'une save existante, l'ancienne est aussi gardée en **`.sav.pre-erase-<date>.bak`**, jamais écrasé.
- Si le `.sav` est vide ou vierge au démarrage mais qu'un `.bak` existe, **c'est la copie de secours qui est chargée**.
- Ce que le jeu a sauvegardé juste avant la fermeture de l'émulateur est bien écrit sur le disque.

### ⏩ Vitesse du jeu
- **Add-ons → Speed** : de ×1 à ×5 (60 à 300 fps) ou Unlimited. Remplace l'ancienne option *Limit framerate*.
- Raccourcis clavier **1–5** et **0** (Unlimited). Un chiffre déjà assigné à un bouton DS ou à un hotkey n'est pas touché.
- Nouveaux hotkeys **Speed up** / **Speed down** (Config → Input and hotkeys).
- La vitesse actuelle s'affiche dans le titre de la fenêtre.

<p align="center"><img src="docs/speed-menu.png"></p>

### 🎵 Audio at ×1
Avec **Add-ons → Audio at ×1**, la musique et les bruitages sont joués **exactement comme à vitesse normale** (même tempo, même hauteur) pendant que le jeu tourne en ×2–×5. Parfait pour le farm ou l'éclosion d'œufs sans musique en accéléré.

Le principe : le moteur son du jeu (la bibliothèque son NitroSDK de Nintendo, utilisée par la grande majorité des jeux DS) est ralenti, et la puce son reçoit sa propre horloge audio. Les jeux qui n'utilisent pas cette bibliothèque gardent simplement l'audio accéléré habituel.

### 🔊 Avance rapide sans grésillements
Quand l'audio suit la vitesse du jeu (Audio at ×1 désactivé, avance rapide, Unlimited), le son est étiré dans le temps au lieu d'être découpé en morceaux, ce qui supprime les grésillements de melonDS.

### 🎚️ Volumes séparés musique / bruitages
Deux curseurs dans **Add-ons** : *Music volume* et *Sound effects volume*. Baisse la musique pour écouter ta propre playlist en gardant les cris et les sons des menus, ou l'inverse.

Chaque voie son est classée selon le lecteur du moteur son qui la pilote : les lecteurs à plusieurs pistes sont de la musique (y compris les petites fanfares comme « objet obtenu »), ceux à une ou deux pistes sont des bruitages et des cris. Comme Audio at ×1, ça demande un jeu qui utilise la bibliothèque son NitroSDK.

<p align="center"><img src="docs/addons-menu.png"></p>

### 🕒 Synchronisation avec l'horloge du PC
**System → Date and time → Always follow the PC clock** garde l'horloge de la DS à l'heure du PC, même après des heures en ×5 (qui sinon font avancer l'horloge du jeu). Pratique pour les cycles jour/nuit, les saisons et les événements quotidiens. Activé par défaut. Comme le reste de cette fenêtre, ça ne se règle que quand aucun jeu n'est lancé.

<p align="center"><img src="docs/date-time.png"></p>

### 🔁 Turbo A / Turbo B
Deux touches en plus dans **Config → Input and hotkeys** : reste appuyé pour enchaîner les appuis sur A ou B, aussi vite que le jeu le permet.

### 💬 Statut Discord
Affiche le jeu en cours sur ton profil Discord. Activé par défaut, il se coupe avec **Config → Show game on Discord**.

### ⬇️ Mises à jour automatiques
Au lancement, melonDS+ demande à GitHub s'il y a une version plus récente et propose de l'installer. Rien n'est téléchargé sans ton accord. La vérification se coupe, ou se lance à la main, dans le menu **Help**. Windows uniquement.

### 🛠️ Autres changements
- Les raccourcis acceptent une touche Ctrl, Shift ou Alt seule.
- **Un seul exécutable** : la version Windows est entièrement statique, aucune DLL à trimballer.
- **Recompilateur JIT activé par défaut** pour de meilleures performances.
- Correction du surlignage de la barre de menus qui ne correspondait pas à la taille de l'onglet avec le thème Windows 11.
- Nouveau nom et nouvelle icône, pour ne pas le confondre avec melonDS.

## Installation
1. Télécharge `melonDS+.exe` depuis la page [Releases](../../releases).
2. Mets-le où tu veux, ou à côté d'un melonDS existant : il lit et écrit le même fichier de config `melonDS.toml`, donc tes réglages, chemins BIOS/firmware et touches sont repris.
3. Lance-le. Les besoins en BIOS/firmware sont les mêmes que melonDS : voir la [documentation de melonDS](https://github.com/melonDS-emu/melonDS#how-to-use).

## Compilation
melonDS+ se compile comme melonDS : voir [BUILD.md](BUILD.md).

Pour l'exécutable Windows en un seul fichier, installe MSYS2 avec la chaîne UCRT64, les dépendances de melonDS et `mingw-w64-ucrt-x86_64-qt6-static`, puis lance depuis un terminal UCRT64 :
```sh
./tools/build-windows-static.sh
```
L'exécutable est créé dans `build-static/melonDS+.exe`.

Seul Windows est testé. Les autres plateformes devraient se compiler comme melonDS, mais n'ont pas été testées.

## Crédits
- **[melonDS](https://github.com/melonDS-emu/melonDS)** par Arisotura et l'équipe melonDS : cette fork repose entièrement sur leur travail.
- Modifications de melonDS+ développées avec l'aide de Claude (Anthropic).

## Licence
Comme melonDS, melonDS+ est sous licence [GNU GPL v3](LICENSE).
