# Skipp

Firmware for the M-VAVE FM-1, a pocket groovebox with six tracks. Skipp is Klokwurk's version of
[Skiff](https://github.com/illuminus5/skiff) by illuminus5, which is built on
[Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita, Hügelton Instruments.

**Website: <https://klokwurk.github.io/skipp/>** (installer, editor, manual, and the firmware running in your browser)

This is a pre-release: 0.8. Skipp 4 and 6 have run on one FM-1; 0.8 has not yet. Install it at your own risk; the installer saves a backup of your music first.

## What it adds to Skiff 2.8

- **Variations** in place of the song page: hold OCT+ while a loop plays and tap an empty white key. The loop is copied there and plays on. Tap several, one after another, and they play in that order.
- **A button map of its own:** hold OCT- for the extra functions, OCT+ for the variations, HOME for the settings. Letting go after a long hold never does what a tap does.
- **Finer notes:** choose how far a click moves a note's start and length, from 1/64 of a step to a bar.
- **Sampling over USB** from a phone or computer (after [skiff-hybrid](https://github.com/voxelobj/skiff-hybrid)), and WAV files from a FAT32 thumb drive.
- **START and END** for a sample, per track, while the pattern runs.
- **What you play, at the top of the screen:** the selected track's note or chord by name, a drum's lane, a slice or a pad.
- **Your own drum kit:** DRUM's KIT USR1 to USR3 plays a bank you recorded or loaded from a drive, pads 1 to 8 on its eight lanes, with a level, pan, tune and decay for each.
- **Its own look:** the captain at the wheel, nodding to the beat, and the sea, and nine themes after [Lospec](https://lospec.com/palette-list) palettes: SAPPHIRE (*Sand + Sapphire* by Ruminino), REEF (*Coral Reef* by Xandre), PIRATE (*Ye Olde Pirate Modde* by Levellass, submitted by P-Tux7), KELP (*seaflower15* by un_deady), DUSK (*Pirate's Adventure* by Siegraas), HORIZON (*Sunset horizon* by pp nn), ATARDECER (*Atardecer* by sebastian rodriguez), SUNSET (*Sunset 8* by SamRI) and CALM (*Calm Sunset* by Paulina Riva).
- Left out to make room: Skiff's CRYPT, NEON and QUARK themes and its DRUM-X engine. A project that used DRUM-X plays DRUM in its place.
- The BREAK and FUNK loops moved out of the firmware to `assets/breaks/`.
- Fixes by rpekarsky and Skiff pull request 178.

## Build

`BUILDING.md` is Skiff's guide and still applies. The site: `web/make_site.py` (its header says how). The published site is the `gh-pages` branch.
Skiff's own README, for everything Skipp did not change, is [docs/SKIFF_README.md](docs/SKIFF_README.md).

## Licence

GPL-3.0-only, with parts under their own licences: see [LICENSING.md](LICENSING.md). Free and without warranty.
M-VAVE and FM-1 are trademarks of their owners; Skipp is not affiliated with them.
