<p align="center"><img src="res/icon/melon_128x128.png" width="128"></p>
<h2 align="center"><b>melonDS+</b></h2>
<p align="center">
An unofficial fork of <a href="https://github.com/melonDS-emu/melonDS">melonDS</a>, focused on a smoother day-to-day playing experience.
<br><br>
<a href="https://github.com/melonDS-emu/melonDS"><img src="https://img.shields.io/badge/based%20on-melonDS%201.1-%235c913b.svg"></a>
<a href="https://www.gnu.org/licenses/gpl-3.0"><img src="https://img.shields.io/badge/License-GPL%20v3-%23ff554d.svg"></a>
<img src="https://img.shields.io/badge/platform-Windows-%230078d4.svg">
<br><br>
<b>English</b> · <a href="README.fr.md">Français</a>
</p>

---

> [!IMPORTANT]
> melonDS+ is **not affiliated with the melonDS team**. It is a personal fork made to improve the playing experience, mostly tested on Pokémon games, but nothing in it is specific to Pokémon: it is meant to work with any DS game.
> For the official emulator, bug reports about emulation itself and support, head to the [melonDS project](https://github.com/melonDS-emu/melonDS).

## Features

### 📚 Game library
The start screen lists your DS games with their icons. Choose a ROM folder or drop `.nds` files in, then double-click a game to play. Games are grouped by folder, and there is a search box.

### 💾 Save protection
Stock melonDS rewrites the save file in place. If the emulator is closed or crashes at the wrong moment, the `.sav` can end up empty, and the game may then overwrite it with a blank save on the next boot. melonDS+ prevents this:

- Saves are written **atomically** (to a temporary file, then swapped in), so a `.sav` is never left half-written or empty.
- The previous version is kept as **`.sav.bak`** on every write.
- If a write would erase most of an existing save, the old one is also kept as a dated **`.sav.pre-erase-<date>.bak`** that is never overwritten.
- If the `.sav` is empty or blank at boot but a `.bak` exists, **the backup is loaded** instead.
- What the game saved right before the emulator was closed is still written to disk.

### ⏩ Game speed
- **Add-ons → Speed**: ×1 to ×5 (60 to 300 fps) or Unlimited. This replaces the old *Limit framerate* option.
- Keyboard shortcuts **1–5** and **0** (Unlimited). A digit that is already bound to a DS button or a hotkey is left alone.
- New hotkeys **Speed up** / **Speed down** (Config → Input and hotkeys).
- The window title shows the current speed.

<p align="center"><img src="docs/speed-menu.png"></p>

### 🎵 Audio at ×1
With **Add-ons → Audio at ×1** enabled, music and sound effects play **exactly as at normal speed** (same tempo, same pitch) while the game runs at ×2–×5. Ideal for grinding or hatching without the chipmunk music.

It works by slowing down the game's own sound driver (Nintendo's NitroSDK sound library, used by the vast majority of DS games) and giving the sound chip its own audio clock. Games that don't use that library simply keep the regular sped-up audio.

### 🔊 Crackle-free fast-forward
When audio follows the game speed (Audio at ×1 off, fast-forward, Unlimited), sound is time-stretched instead of being chopped into pieces, which removes the harsh crackling of stock melonDS.

### 🎚️ Separate music and sound effects volumes
Two sliders in **Add-ons**: *Music volume* and *Sound effects volume*. Lower the music to listen to your own playlist while keeping the cries and menu sounds, or the other way around.

Each sound channel is classified by the sound driver player that drives it: multi-track players are music (including short jingles such as "item obtained"), one- or two-track players are sound effects and cries. Like Audio at ×1, this needs a game using the NitroSDK sound library.

<p align="center"><img src="docs/addons-menu.png"></p>

### 🕒 PC clock sync
**System → Date and time → Always follow the PC clock** keeps the DS clock on your PC's time, even after hours spent at ×5 (which otherwise makes the in-game clock run ahead). Handy for day/night cycles, seasons and daily events. It is on by default. Like the rest of this dialog, it can only be changed while no game is running.

<p align="center"><img src="docs/date-time.png"></p>

### 🔁 Turbo A / Turbo B
Two extra bindings in **Config → Input and hotkeys**: hold one to press A or B repeatedly, as fast as the game allows.

### 💬 Discord status
Shows the game you are playing on your Discord profile. On by default, turn it off with **Config → Show game on Discord**.

### ⬇️ Automatic updates
melonDS+ asks GitHub for a newer release at startup and offers to install it. Nothing is downloaded without your OK. You can turn the check off, or run it yourself, in the **Help** menu. Windows only.

### 🛠️ Other changes
- Hotkeys can be a single modifier key (Ctrl, Shift, Alt).
- **Single executable**: the Windows build is fully static, no DLLs to carry around.
- **JIT recompiler enabled by default** for better performance.
- Fixed the menu bar hover highlight not matching the menu item size with the Windows 11 theme.
- New name and icon, so it is easy to tell apart from stock melonDS.

## Installation
1. Download `melonDS+.exe` from the [Releases](../../releases) page.
2. Put it anywhere, or next to an existing melonDS: it reads and writes the same `melonDS.toml` config, so your settings, BIOS/firmware paths and key bindings carry over.
3. Run it. BIOS/firmware requirements are the same as melonDS: see the [melonDS documentation](https://github.com/melonDS-emu/melonDS#how-to-use).

## Building
melonDS+ builds like melonDS: see [BUILD.md](BUILD.md).

For the single-file Windows build, install MSYS2 with the UCRT64 toolchain, the melonDS dependencies and `mingw-w64-ucrt-x86_64-qt6-static`, then run from a UCRT64 shell:
```sh
./tools/build-windows-static.sh
```
The executable is written to `build-static/melonDS+.exe`.

Only Windows is tested. Other platforms should build the same way as melonDS, but are untested.

## Credits
- **[melonDS](https://github.com/melonDS-emu/melonDS)** by Arisotura and the melonDS team: this fork is entirely built on their work.
- melonDS+ changes developed with the help of Claude (Anthropic).

## License
Like melonDS, melonDS+ is licensed under the [GNU GPL v3](LICENSE).
