# Skipp

Firmware for the M-VAVE FM-1, a pocket groovebox with six tracks. Skipp is Klokwurk's version of
[Skiff](https://github.com/illuminus5/skiff) by illuminus5, which is built on
[Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita, Hügelton Instruments.

**Website: <https://klokwurk.github.io/skipp/>** (installer, editor, manual, and the firmware running in your browser)

This is a pre-release: 0.9.6. Skipp 0.8 has run on one FM-1; 0.9.6 has not yet. Install it at your own risk; the installer saves a backup of your music first.

## What it adds to Skiff 2.8

- **Variations** in place of the song page: hold OCT+ while a loop plays and tap an empty white key. The loop is copied there and plays on. Tap EDIT there, then white keys one after another, and they play in that order; the black keys mute a place in it. With OCT+ held, the knobs pick a variation, move it in the order, set how many times it plays (or HOLD, until you tap its key again), and let it keep its own FX and envelope settings.
- **Euclidean drums you turn by hand** (SEQ › EUCLID, on a DRUM or SAMPLE track): the eight lanes as rings, with hits, steps and rotation on the knobs while it plays. A lane can have its own length, such as 5 against 16.
- **A button map of its own:** hold OCT- for the extra functions, OCT+ for the variations, HOME for the settings. Letting go after a long hold never does what a tap does.
- **Finer notes:** choose how far a click moves a note's start and length, from 1/64 of a step to a bar.
- **Chords a note at a time:** on the NOTES page, hold OCT- and tap a key to put its note into the step's chord, or take it out. Pick one note of a chord (its key) and KNOB 2 and KNOB 3 give it a start and a length of its own.
- **More play directions:** PING2, CONV (outside in), SKIP (every other step) and WALK, and any modulation source, such as an LFO, can change the direction while a pattern runs.
- **One key for all tracks:** set ROOT and SCALE once (hold SEL and tap a key), and any track can opt out. KEYS decides what the keyboard plays: every note, the nearest in the scale, the scale on the white keys, or only the notes of one chord. The page draws the keyboard with the note on each key.
- **Chords from single notes:** with CHORD's STEPS on, each single note in a pattern plays a whole chord, and turning CHORD or VOICING changes it while it runs. With PATTERN on LEAD, holding a key moves the whole pattern to it, in key.
- **Sampling over USB** from a phone or computer (after [skiff-hybrid](https://github.com/voxelobj/skiff-hybrid)), and WAV files from a FAT32 thumb drive.
- **Three kinds of slot for your own sounds.** TONAL is one sound played up and down the keys. DRUM is a kit on the eight lanes. BOARD is a sound board: every white key has a sound of its own, always at its own pitch and for its own length, however short the tap. Each sound on a BOARD can instead sound only while its key is held, or loop until you let go.
- **Record straight to a drum lane or a key:** choose where a cut goes by tapping its key. A lane holds two sounds, such as BD1 and BD2, and the grid shows which one a step plays. Any sound can be played faster, slower or backwards before you save it.
- **TIMING for each track** (hold REC, KNOB 4): STEP puts what you record on the nearest step, FREE keeps it where you played it.
- **START and END** for a sample, per track, while the pattern runs. Trimming a recording lands on a zero crossing, so a cut doesn't click, one take can be cut into several slots, and ENV shows the envelope over the sound.
- **What you play, at the top of the screen:** the selected track's note or chord by name, a drum's lane, a slice or a pad. Only what your hands play, not the pattern.
- **Your own drum kit:** DRUM's KIT USR1 to USR3 plays a bank you recorded or loaded from a drive, pads 1 to 8 on its eight lanes and pads 9 to 16 as their second sounds, with a level, pan, tune and decay for each.
- **Its own look:** the captain at the wheel, nodding on 2 and 4, and the sea, and five themes after [Lospec](https://lospec.com/palette-list) palettes: REEF (*Coral Reef* by Xandre), KELP (*seaflower15* by un_deady), DUSK (*Pirate's Adventure* by Siegraas), SUNSET (*Sunset 8* by SamRI) and CALM (*Calm Sunset* by Paulina Riva).
- **Less to get lost in:** Skiff's song playback (SONG ON, SONG ONCE), its RANDOM and COOK tools, and the FX pages that repeated GLO's delay and reverb are out. FX is one track's amounts; GLO is the delay and reverb all tracks share.
- Left out to make room: Skiff's CRYPT, NEON and QUARK themes and its DRUM-X engine. A project that used DRUM-X plays DRUM in its place.
- The BREAK and FUNK loops moved out of the firmware to `assets/breaks/`.
- Fixes by rpekarsky and Skiff pull request 178.

## Build

`BUILDING.md` is Skiff's guide and still applies. The site: `web/make_site.py` (its header says how). The published site is the `gh-pages` branch.
Skiff's own README, for everything Skipp did not change, is [docs/SKIFF_README.md](docs/SKIFF_README.md).

## Licence

GPL-3.0-only, with parts under their own licences: see [LICENSING.md](LICENSING.md). Free and without warranty.
M-VAVE and FM-1 are trademarks of their owners; Skipp is not affiliated with them.
