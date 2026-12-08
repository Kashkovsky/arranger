# arranger 0.7.0: release checklist and record

This file is the release checklist of arranger 0.7.0 and the only record of its hardware results. The developer docs
that held the hardware procedures were retired on 2026-12-08, and the public history starts at 0.7.0; their results
are kept here.

## The release

| Item | Value |
|---|---|
| Version | **0.7.0**, the first public release (`"version": "0.7"` in `arranger/plugin.json`; tag `v0.7.0`) |
| Target core | hundekraft **3.3.2** |
| Built from | the hundekraft **3.2** source SDK, `hundekraft-3.2-source.tar.gz`, SHA-256 `7dac42580bac7ea0c44c88b07b39020f3f33a237a18789809b69bc701bcdb614` (checked by `scripts/fetch-sdk.sh`) |
| Toolchain | binutils 2.42 and GCC 13.3.0 for `bfin-elf` (`scripts/build-toolchain.sh`, source SHA-256 values in the script) |
| File | `arranger.knl`, one kennel feature with a sequencer type, 56,120 bytes |
| Imports | 20, all stock core exports: `op1_screen_draw_cached`, `op1_file_mkdir`, `op1_file_unlink`, `op1_file_close`, `op1_file_seek`, `op1_file_write`, `op1_file_read`, `op1_file_open`, `op1_toast`, `op1_note_source`, `op1_note_off`, `op1_note_on`, `sq_line`, `sq_text`, `sq_cat`, `sq_num`, `op1_tape_transport`, `op1_key_up`, `op1_midi_send`, `op1_key_down` |
| Claims | none (`"claims": []`) |
| Memory | one declared buffer of 429,792 bytes from the core's 1 MiB plugin buffer pool |
| Licence | GPL-3.0-or-later with the OP-1 firmware permission (`LICENSE`); keep `NOTICE` with the binary |
| Download | <https://github.com/Kashkovsky/arranger/releases> |

**Tested build.** 0.7.0 equals the hardware-tested build `572867e5` except the version string (packed with version
"0.6", the 0.7.0 sources give `572867e5d39e00c6b063e5a66b5fb084237643a6cb0d991a4ac79fc1459c187d` byte for byte).

## Build from a clean clone

You need Python 3, `make`, a C compiler, `curl`, `tar` and `patch` (see the README). The toolchain build takes 30 to 90
minutes and about 2.3 GB of disk at its peak.

```sh
git clone https://github.com/Kashkovsky/arranger.git
cd arranger
git checkout v0.7.0
make sdk              # downloads the SDK bundle and stops unless its SHA-256 is 7dac4258...db614
make toolchain        # bfin-elf binutils + GCC -> build/toolchain
make check            # check-tree, host tests, screenshot tool build, import checks
make knl knl-imports  # build/arranger.knl; 20 imports, 0 unknown
make werror
python3 -I build/sdk-base/ext/kennel/synth_sdk/harness/svg_check.py arranger
shasum -a 256 build/arranger.knl
```

The SHA-256 of `build/arranger.knl` (56,120 bytes) must be
`8f0804cfc19eb897fdf6d4f03d68c5e21d96405c46eb931444d5f85cac8459d8`. The same sources, SDK and toolchain give the
same bytes. If you download `arranger.knl` from the releases page, check the same hash before you install it.

## Install, upgrade and remove

All three go through the hundekraft workshop. The full steps, and what to do if the OP-1 crashes at boot, are in the
manual: [docs/manual.md](manual.md#install).

- **Install.** Back up the OP-1's user data. In the workshop open **Your plugins**, add `arranger.knl`, press
  **Review changes**, then **Send to OP-1**, then **T1** on the OP-1. Pick **arranger** on the SEQ screen.
- **Upgrade.** Add the new `arranger.knl` the same way. The same plugin ID replaces the old file. Patterns and the
  song stay: the save format is unchanged since the hardware run.
- **Remove.** Remove arranger in **Your plugins**, **Review changes**, **Send to OP-1**. Sounds that used it run with
  the stock finger sequencer. The save files stay on the OP-1 and come back with a later install.

## Checklist

Checked on 2026-12-08 on the 0.7.0 tree, before the tag.

- [x] Host tests: `make host-test`, 8 test binaries pass (ASan and UBSan).
- [x] `make check` passes (check-tree, host tests, the screenshot tool build, check-imports, -neg, -pos).
- [x] `make knl-imports`: 20 imports, 0 unknown. Every import is a stock core export of the unpatched SDK.
- [x] `make werror`: every source in `arranger/plugin.json` compiles with `-Werror`.
- [x] svg_check: 1 SVG in `arranger`, ok.
- [x] `make screenshots` exits 0, and the 25 images in `docs/images/` match the rendered ones.
- [x] No firmware in git: `make check-tree` (`scripts/check-tree.py`) reads the committed files and finds no
      firmware image, R246 file, build output, toolchain binary or other binary file (except the PNGs in
      `docs/images/`), and no file over 1 MB.
- [x] Hardware results recorded (below) for every hardware check of P2, P5 and P6.
- [x] `CHANGELOG.md` has the 0.7.0 entry.
- [x] The SHA-256 above is the one of the release build.
- [ ] Tag `v0.7.0`; GitHub release with `arranger.knl` and its SHA-256.

## Hardware results

All results are as the player reported them. **No measured values were sent:** no interval errors, no audio busy
maximum, no onset or clock delays, no checksums, no toast counters (except the P2 readings below) and no photos. The
pass rules that needed numbers were judged by the player, not from numbers.

### P2: C1 feasibility spike (2026-12-07, stock hundekraft 3.2)

The test feature `core/c1-spike` (never shipped), SHA-256
`cb9df60e460e3d732c0f96ec9b1650bee6081af29ca70074e2980a325b435510`. It called the R246 note sinks directly, behind
guards, to see if both instruments could sound at once. None of the rows froze the OP-1.

| # | Check | Result |
|---|---|---|
| H1 | Install on stock 3.2 | pass |
| H2 | Synth mode, 30 s: synth note every beat, no drum | pass (heard); counters unexplained, not used as evidence |
| H3 | Switch to drum mode while running: notes reset, drum every beat, no synth | pass (heard; notes reset count went 0 to 1); counters unexplained, not used as evidence |
| H4 | Drum kit change: hits go on | reported pass, no counters |
| H5 | Synth slot change: notes go on, no hang | reported pass, no counters |
| H6a | Own key held on the spike's pitch: own note keeps sounding | reported pass, no counters |
| H6b | Own key pressed just after a spike note: it stops with the spike's note-off | reported pass, no counters |
| H7 | Assert enable byte | read 1 (asserts on) |
| H8 | Drum voice objects in synth / drum mode | 12 / 12 |
| H9 | 10-minute soak, synth mode | reported pass, no counters |
| H10 | 10-minute soak, drum mode | reported pass, no counters |
| H11 | Stop, remove, restart | reported pass, no counters |

Outcome: **no-go** for both parts sounding on the OP-1 at once. All four R246 note sinks assert unless the DSP play
mode is their instrument, and an R246 assert locks the OP-1. The player decided (2026-12-07): no core change; the
current mode's part sounds on the OP-1 and the other part goes out as USB MIDI.

### P5: routing smoke test, P5-A5 (2026-12-07, stock hundekraft 3.2)

The test feature `tests/hw/route-smoke` (never shipped) ran the plugin's routing layer `arranger/route.c` with a
built-in pattern. SHA-256 handed to the player:
`deb327911f59245bcd4deb031d97ca0a6abcf2c0facfeaf1543d36a3f7555ba7`. The player reported pass or fail only; the end
toast values and the MIDI monitor readings were not sent.

| # | Check | Result |
|---|---|---|
| RS1 | Install on stock 3.2 | reported pass |
| RS2 | Tempo, synth mode: synth on the OP-1, drums on MIDI channel 10 only | reported pass |
| RS3 | Tempo, switch to drum and back: the parts swap from the next step, no note left on | reported pass |
| RS4 | 10-minute soak, synth mode, dense | reported pass |
| RS5 | 10-minute soak, drum mode, dense | reported pass |
| RS6 | 20 rapid mode switches, dense: no freeze, no note left on | reported pass |
| RS6b | (optional) 20 switches as fast as possible | not reported |
| RS7 | (optional) Disk mode during a run | reported pass |
| RS8 | Stop, remove, restart | reported pass |

P5-A5 (RS1 to RS6 and RS8) passed on the player's report.

### P6: hardware checklist (2026-12-08, hundekraft 3.3.2)

The run used `arranger.knl` build `ce8b6ba29dabed50c113f39520985d5d5b21c7ab499ba940be19562c745fbf4f` and the pool
fillers `afill1` (`964a9787...95aa9`) and `afill2` (`1ccb6b3b...199d8a`) from `tests/hw`. The player reported a pass
for every step: "I tested everything, seems fine". Then the player ran B7, B7a, B7b and a play-through on the final
P6 build `572867e5` (the 0.7.0 code, see "Tested build" above): "All passed".

| # | Check | Result |
|---|---|---|
| H0 | Install verified; arranger in both SEQ lists | pass |
| A1 | Mode switch while playing: the timing holds across it; no MIDI note left on | pass |
| A2 | Octave change, then STOP: the long note stops | pass |
| A3 | Synth slot change: synth notes stop, drum MIDI notes keep their length, the synth part goes on | pass |
| A4 | Randomiser notes reset: the arranger's notes stop; a held key keeps sounding | pass |
| A5 | 20 rapid mode switches, dense: no freeze, no note left on | pass |
| A6 | 20 synth slot and 20 kit changes (Gin or drum+ included): no freeze, no note left on | pass |
| A7 | Load, 5 minutes per mode: no shed voices, audio busy below 85 % | pass |
| B1 | Red push starts at step 1 and stops; song start row | pass |
| B2 | REC + PLAY records the arranger from step 1; song mode from the start row | pass |
| B3 | REC + PLAY while playing: no restart, no jump | pass |
| B4 | Tape PLAY starts at step 1; STOP stops and releases | pass |
| B5 | Tape stop stops playback | pass |
| B6 | MIDI clock, START and STOP: follows the clock; STOP releases | pass |
| B7 | SEQ off: `OFF` clean, screen dim, silent at once, stopped; keys play the synth; no start; SEQ on: normal | pass on `ce8b6ba2` (re-run after the two SEQ-off findings) and on `572867e5` |
| B7a | SEQ off in drum mode only: switching into drum mode stops it; synth mode plays | pass on `572867e5` |
| B7b | Selecting the arranger as the drum sequencer while it plays, then finger again: keeps playing | pass on `572867e5` |
| - | Play-through on the final build | pass on `572867e5` |
| C1 | Live drums: hits land on steps 9 and 1, once per cycle | pass |
| C2 | Live, nothing played for 4 cycles: no step changes | pass |
| C3 | Scale on: the step stores the Scale pitch; plays with Scale on and off | pass |
| C4 | Chord on, STEP: only the played note is stored; the chord sounds on playback | pass |
| C5 | Drum octave +1: pad stored with offset 0; follows the drum octave | pass |
| C6 | The other mode has another sequencer: playback goes on | pass |
| D1 | Restart: banks and song kept | pass |
| D2 | Song end: rows play, then playback stops | pass |
| D3 | MIDI channel kept after restart | pass |
| D4 | Drum channel off: no drum MIDI | pass |
| D5 | Drum note numbers on MIDI (pad, offset, velocity) | pass |
| D6 | Disk mode while playing: silent, no stuck note, the edit kept | pass |
| D7 | (optional) Flash full: the save-failed toast, data kept | pass |
| D8 | Damaged saves (with `afill1`): empty start with the toast; files unchanged until the next edit | pass |
| D9 | Remove and reinstall: finger with the name, then back with the data | pass |
| D10 | Refused buffer (with `afill1` and `afill2`): not loaded; back after removal | pass |
| E1 | First open: A01, SYNTH, page 1, step 1 | pass |
| E2 | Drum part; playing page underlined | pass |
| E3 | Step recording with the encoders | pass |
| E4 | Queued pattern: changes at the end, no gap | pass |
| E5 | Copy and paste with the dialog | pass |
| E6 | Clear while playing; the dialog closes on no or a mode switch | pass |
| E7 | Empty song: no start, the toast, SONG | pass |
| E8 | Every control of the map; reserved keys stay stock | pass |
| E9 | Beat emphasis per resolution, across pages | pass |
| E10 | Velocity as brightness; filtered-out steps | pass |
| E11 | Hold-a-note filter (record off only; Scale; drum pad) | pass |
| E12 | Edit one note with a held key; chance; note not in step | pass |
| F1 | First and second save survive restarts | pass |
| F2 | Disk mode close before host access, three times | pass |
| F3 | Shift + key selects silently; release pairing off screen | pass |
| F4 | REC + PLAY in sync, no restart | pass |

### Hardware findings

All three were found on hundekraft 3.3.2 on 2026-12-08 and fixed during the run.

| Finding | Cause | Fix | Checked by |
|---|---|---|---|
| **Boot crash on alignment.** With a save on the flash, the OP-1 stopped at boot in the yaffs assert `te_yflash2.c:600 !((unsigned int)data & 1)`. | The store's 4 KiB chunk buffer sat at an odd address, and YAFFS asserts on an odd data pointer. | The buffer is 4-byte aligned, with static asserts; misaligned reads go through an aligned bounce buffer. The host file fake refuses odd pointers, so `test_store` fails on the old layout. | D1, D8 and the rest of the run on `ce8b6ba2` |
| **SEQ off ignored.** With SEQ off the core showed `OFF`, but the arranger kept its bright screen and kept playing. | The core's stop and reset calls look the same for SEQ off and a mode switch, and playback runs from the feature tick. | The arranger reads R246's per-mode SEQ-on bytes and player slots (see "Firmware reads"). While SEQ is off for its mode it stops, releases every note, takes no key or turn and draws its screen dim. | B7 on `ce8b6ba2` and `572867e5`; B7a, B7b on `572867e5` |
| **OFF text corrupt.** With SEQ off the arranger's grey cell lines crossed the core's `OFF` letters. | The feature overlay draws after the core's screens. | With SEQ off the arranger draws nothing in the middle band (y 42 to 108), where the core draws `OFF`. `test_glue` checks every screen. | B7 on `ce8b6ba2` and `572867e5` |

The user-facing list of these fixes, with the control change of the run (REC + red push removed), is in
[CHANGELOG.md](../CHANGELOG.md).

## Developer-only limits

The limits a player meets are in the manual: [Known limits](manual.md#known-limits) (and its Troubleshooting). These
are the ones it leaves out.

- R246's held-note list takes no lock, so the audio thread can interrupt a key event half way, as with the stock
  sequencers.
- A notes reset that another plugin starts (the randomiser) does not set the core's busy byte, so the routing guard
  cannot wait for it. That is the cause of the manual's notes-reset limit.
- Notes that another feature plays with `op1_key_down` are never recorded, and an arranger note played while a
  keyboard or MIDI key-down is half way can be labelled as a feature note and not recorded.
- A beat clock jump of more than 1/8 beat (or more than 8 blocks in the 0.5 s after a start or tape start) is
  absorbed; a smaller one is followed.
- **SEQ-off debounce.** The arranger acts on SEQ off after about 0.5 s (344 audio blocks) of steady reads, because
  selecting a sequencer also turns the SEQ byte off for a moment. 0.5 s is an estimate: no hardware timing of that
  window exists. Selecting another kennel sequencer on a fresh boot, during flash garbage collection, could take
  longer; the arranger would then stop, which is safe.
- The arranger finds itself in the core's player slots by its player object. A core that wrapped player objects would
  make SEQ off not stop it (the behaviour before the fix), a safe fallback.

## Firmware reads

The plugin reads 10 R246 addresses (23 words and bytes) and never writes or calls through a raw address.
`arranger/r246.h` is the only place with these addresses, and it cites the disassembly for each. All were checked
against the hundekraft 3.3.2 image (diagnostic run, 2026-12-08): the same bytes at every cited range.

| # | Address | What |
|---|---|---|
| 1 | `0x01DE4C40` | mode word (`shared::next_playmode`, UI; key_down routes on it) |
| 2 | `0xFF801038` | `core_playMode` (DSP core; the note sinks assert on it) |
| 3 | `0x01AB314C` | VoiceCtl busy byte: slot select or set_playmode running |
| 4 | `0x01DFE730` | VoiceCtl lock byte: synth note-off asserts while it is set |
| 5 | `0xFF8016D8` | current drum kit slot (UI) |
| 6 | `0x01AAAC10` | kit slot loaded in the DSP engine |
| 7 | `0x01AAAD30` | drum voice objects [12] |
| 8 | `0x01DFF134` | held-note list length (capacity 128) |
| 9 | `0x01AB3138` | PlayerManager player objects: [0] drum, [1] synth (`0x01AB313C`) |
| 10 | `0x01AB3140` | PlayerManager SEQ-on bytes: [0] drum, [1] synth (`0x01AB3141`) |

The repository holds no firmware image and no R246 data (`make check-tree`). `make firmware` needs your own
unmodified R246 file, which must never be committed.

## Developer notes

Code comments and tests use labels from the retired developer docs: requirements R1 to R26, scenarios S1 to S47, spec
revisions 5c and 5d, phases P1 to P7, and check IDs (H1, RS1, A1 and so on). They are labels only; the results behind
them are in this file.

Future cleanup: `was_off` in `arranger/arranger.c` is stored once per block, although it follows from `off_run`
(`off_run >= SEQ_OFF_BLOCKS`). Deriving it would be simpler, but it changes the hardware-tested binary, so 0.7.0 keeps
it.
