# MIA SEQ

MIA SEQ is an eight-channel tracker and synthesizer that runs in a terminal. Each track has sixteen patterns, its own step division, and a choice of sine, square, noise, or a wav sample. Kits, scenes, pattern chains, LFOs, envelopes, and a mixer sit on the same page map as the tracks.

It builds on macOS. Sound goes out through AudioToolbox at 44.1 kHz. The screen is ncurses.

## Build

From `m1/`:

```sh
make
./mia
```

`mia` needs a real terminal. `./mia --help` prints a short key list and does not start the screen.

`make test` builds `test_ui` and runs the screen tests. `make clean` removes both binaries.

## What is in the tree

| Path | What it is |
| --- | --- |
| `m1/` | Sources. `engine.c` is the sequencer and synth. `ui.c` and `term.c` are the screen. |
| `kick.wav`, `hoover.wav` | 16-bit, 44.1 kHz samples. Load one with `o` on a track or kit. |
| `MIA SEQ`, `MIA SEQ2` | Saved songs. Open them with ctrl-O. |

Samples have to be 16-bit PCM at 44.1 kHz, mono or stereo. A stereo file keeps its left and right. A project file embeds its samples, so a saved song opens with the sounds it was written with.

## Playing

`i` `j` `k` `l` move. The arrow keys do the same. Option changes the value under the cursor: option-i and option-k by 1, option-j and option-l by 10 (one octave on a note). Shift types a note (`A`–`G`, `T` for a tie) or a number.

Space pauses, or continues from the marked step. Ctrl-space starts at the cursor. Shift-space starts at the first step.

`1` through `8` jump to that track from any page. Ctrl-i, ctrl-j, ctrl-k, and ctrl-l walk the page map: kits on the top row, tracks in the middle, and mix, Jam Sync, scene, chain, help, and wav export along the bottom.

`` ` `` opens the full key list inside the program. `q` quits.

## Saving and export

Ctrl-S saves the song in the current directory. Ctrl-O opens one. Files use a big-endian `MiaS` project format. Versions 1 through 12 still load.

`~` opens the wav page. Pick a scene, how many times the longest pattern plays, a tail in seconds, and a file name. Return writes 16-bit stereo at 44.1 kHz.

## Clock

Each scene has its own tempo. Changing scene applies that tempo when the scene starts. The jam page can follow Jam Sync instead, which then owns tempo, meter, and start. A BPM command on a step moves the clock until the next scene, and does not move the tempo while Jam Sync is in charge.
