# Arranger control map

_Approved by the player (plan P6, P6-A7; spec Q2): revision 1 on 2026-12-07, revision 2 on 2026-12-07, revision 3 on
2026-12-08. Implemented in `arranger/screen.c` (dispatch in `arranger/arranger.c`). Spec: revision 5c. Toast texts below
are written in capitals; the OP-1 shows them in lowercase (for example `song empty - drop adds a row`), because the
toast font draws capital letters as icons. User manual: `docs/manual.md`._

## Purpose

This file maps every arranger action to OP-1 keys and encoders. The player approved it before `arranger/screen.c` was
written. It uses no mode key, no T1 to T4, no sound-slot key and no Shift on its own. Left and right stay the octave keys.

Marks: **[V]** = verified in the SDK source. **[U]** = not yet verified; the choice depends on it (see Open questions).

## Input facts

SDK paths are relative to `hundekraft-3.2-source/ext/kennel/synth_sdk/`.

| # | Fact | Source |
|---|---|---|
| F1 | The plugin screen replaces finger's screen in slot 0x2D while the plugin is the mode's sequencer. Our callbacks run only while that screen is shown. | op1_feature_seq.h:13-14; kennel/kn_seq.c:195-200 |
| F2 | On that screen the core takes left (0x24) and right (0x25) for the octave. We never see them. | kennel/kn_seq.c:226 |
| F3 | Encoder pushes 0x3B-0x3E go to `press(mode, knob, shift)`, knob 0..3 = blue, green, white, red. Only the press is reported; the release is swallowed. So "hold a push" cannot be detected. | kennel/kn_seq.c:227-230; op1_feature_seq.h:37 |
| F4 | Turns go to `turn(mode, knob, delta, shift)`, 1024 per detent. | kennel/kn_seq.c:235-241; op1_feature.h:76 |
| F5 | Every other key code goes to `key(mode, code, pressed, shift)` first. Return 1 = consumed; return 0 = the stock code gets it. | kennel/kn_seq.c:231; dispatcher.c:1167, 1191 |
| F6 | The 24 keyboard keys are KeyHandler codes too (0x0D-0x0F, 0x16-0x20, 0x27-0x2A, 0x30-0x35 map to key 0..23). So on our screen `key()` sees keyboard presses and releases. | plugins/latch/latch.c:54-63; plugins/trail/trail.c:101-108 |
| F7 | Other codes: help 0x00, metronome 0x01, SYNTH 0x02, DRUM 0x03, TAPE 0x04, MIXER 0x05, T1-T4 0x06-0x09, lift 0x0A, drop 0x0B, scissors 0x0C, sound keys 1-5 0x10-0x14 and 6-8 0x2D-0x2F, SEQ 0x15, REC 0x21, PLAY 0x22, STOP 0x23, Shift 0x26, mic 0x2B, COM 0x2C. | kennel/kn_ccmap.c:68-71; plugins/undo/undo.c:35-50 |
| F8 | A keyboard key that the stock code receives plays its note. The player's `key_down(0..23)` gets keyboard and USB MIDI note-ons on any screen; return 1 = consumed (silent). `key_up` comes only for consumed keys. | op1_feature_seq.h:26-28, 43-46 |
| F9 | Stock-style step entry (dots): with its screen shown, a keyboard key writes the note at the cursor and the key still sounds (not consumed). Blue moves the cursor. | seq/dots.c:5-11, 808-825 |
| F10 | A consumed keyboard press must have its release consumed too. A swallowed release whose press reached the stock code leaves a "sounding" flag set, and the next press of that key halts the OP-1. | plugins/latch/latch.c:10-15 |
| F11 | Stock sequencers use lift / drop / scissors as copy / paste / cut on their screen. | plugins/euclid/euclid_feature.c:7-11; plugins/dots/dots_feature.c:9-12 |
| F12 | The stock pattern sequencer starts from the red encoder. dots and euclid start with red turns or Shift + C#. | dispatcher.c:1213-1216; seq/dots.c:5-7; plugins/euclid/euclid_feature.c:13-17 |
| F13 | A start with REC held: the sequencer calls `op1_seq_press_play()`; after the key event the core presses PLAY without Shift, so the tape records. dots, euclid, peal and oracle do this. On the OP-1 with the arranger, holding REC shows the tape view, so the arranger screen never gets the push (hardware, 2026-12-08): the arranger does not use F13 (revision 3). | op1_feature_seq.h:64; kennel/kn_seq.c:243-254; seq/dots.c:815-816 |
| F14 | A feature's `input()` sees every key and encoder event first, with the Shift state and the screen id. composer and trail watch STOP there without consuming it. | op1_feature.h:68-79; plugins/composer/composer.c:668; plugins/trail/trail.c:106-110 |
| F15 | "Shift page" convention: labels change while Shift is held. | plugins/composer/composer.c:12-15; plugins/trail/trail.c:145 |
| F16 | Earlier handlers that could take keys on the SEQ screen: SEQ is held back for the SEQ + TAPE view; synth key + scissors opens the sample editor; Shift + help is the clock view. The clock pages act only in clock mode. Randomiser's Shift + lift / drop is off on screen 0x2D. | kennel/kn_midi.c:355-372; dispatcher.c:1131; kennel/kn_pages.c:112-115, 161-185; plugins/randomiser/rn_fw.c:58, 186-190 |
| F17 | Latch, while on, swallows the key-up of synth keyboard keys in its input filter. | plugins/latch/latch.c:4-7 |
| F18 | A key combo used off the plugin screen needs a `key:<mode>:<combo>` claim. | op1_feature.h:89-94 |
| F19 | `op1_toast()` shows a short message over every screen for about 2 s. | op1_feature.h:147 |

**Consequences.** All arranger controls live on the plugin screen, so no claim is needed (F18). Shift is read from
`input()` or the `shift` argument, not from raw words outside the spec's read list (F14). Recording to tape is the stock
REC + PLAY; the arranger follows the tape start (revision 3). The plugin never consumes
codes 0x00-0x09, 0x10-0x15, 0x21-0x26, 0x2B-0x2F. Keyboard keys pass to the stock code (they sound), except Shift +
keyboard key shortcuts, which `key()` consumes on press and release (F10).

## Screens

There are three screens and one dialog. Two controls work the same on every screen:

- **Red push: start / stop** (R17). To record to tape, use the stock **REC + PLAY**: the arranger starts at step 1 with
  the tape (revision 3).
- **Shift + keyboard key: pattern select** (R7). Keys 0-15 (F to G#, chromatic) = pattern 1-16 of the shown bank.
  Keys 16-23 (A to E) = bank A-H with the same pattern number.

While Shift is held, the bottom labels show the Shift page. Turning an encoder does nothing until it passes one detent.

### Screen 1: PATTERN (default)

Shows the edited pattern and the edited part (synth part in synth mode, drum part in drum mode; R3, R18). Top line:
edited pattern, queued pattern, part, play mode, play state, record mode. Second line: page tabs (only pages within the
part length), the playing page marked. Middle: 16 step cells of the page. Filled = notes; dim = beyond length; cursor
box; playhead bar when the edited pattern plays. Since revision 2: the first step of each beat has a bright frame and a
tick above it; a filled cell's brightness shows the velocity (4 levels); with record OFF, while keyboard keys are held,
only the steps holding a held note are lit (hold-a-note filter; a hidden step is one faint dash). Info line: the
selected step's notes (synth) or hits (drums) and their values; the note the encoders edit is blue (`KEY` while a held
key names it; `KEY` dim when no held note is in the step). Bottom: four labels in
encoder colours.

```
y 14 +------------------------------------------------+
     | A01 > A02   SYNTH   PAT   PLAY        STEP REC |
     | PAGE [1] 2 (3) .            16/48 STEPS  1/16  |
     |                                                |
     | [#][ ][ ][ ][#][ ][ ][ ][#][ ][|][ ][#][ ][ ][ ]|
     |              ^cursor             ^playhead     |
     | STEP 05  C4 E4 G4   ALL   VEL 100 LEN 1  100%  |
     |                                                |
y138 | STEP      VEL       LEN       CHANCE           |
     +------------------------------------------------+
       blue      green     white     red
```

| Control | Action | Req |
|---|---|---|
| Blue turn | Select step (cursor). Crossing a page edge shows the next page. | R3, R5 |
| Blue push | Clear the selected step (notes or hits, chance 100). | R5 |
| Green turn | Velocity 1-127 of the focus (see white push), or of the held key's note (see below). | R4, R5 |
| Green push | Record mode: OFF > STEP > LIVE > OFF. | R5, R6 |
| White turn | Synth: note length 1-64 steps. Drums: pitch offset -24..+24. Of the focus, or of the held key's note. | R4, R5 |
| White push | Focus: synth ALL > note 1..n > ALL; drums cycles the pads that have a hit. | R5 |
| Red turn | Chance of the step, 1-100 % (5 % per detent, then 1). Chance is per step, also with a key held. | R4, R5 |
| Red push | Start / stop. (Tape recording: REC + PLAY, revision 3.) | R17 |
| Keyboard key (STEP) | Writes the note (synth, after Scale) or pad hit (drums, offset 0) into the selected step, velocity 100, length 1. The key sounds. When the last held key is released, the cursor moves to the next step. A 5th note replaces the oldest. | R5 |
| Keyboard key (LIVE) | Plays and records at the playhead (R6 rules). | R6 |
| Keyboard key (OFF) | Plays only. A drum pad key also sets the focus to that pad. While held: only the steps that hold its note are lit (revision 2). | |
| Hold keyboard key + green / white / red turn (OFF, STEP) | Edits only the held note (synth: the stored pitch equals the key's post-Scale pitch) or the held pad's hit (drums) in the step at the cursor; with several keys held, the most recently pressed one whose note is in the step. Red: the step's chance. No held note in the step: nothing changes, toast "NOTE NOT IN STEP". No key held, or LIVE: the turns edit the focus as usual. Blue with a key held moves the cursor. (Revision 2.) | R4, R5 |
| lift | Copy the edited pattern (both parts). Toast "COPIED A01". | R8 |
| drop | Paste over the edited pattern. Opens the confirm dialog. Empty clipboard: toast "NOTHING COPIED". | R8 |
| scissors | Clear the edited pattern. Opens the confirm dialog. | R8 |

Shift page (labels while Shift is held: PAGE, BANK, PATTERN, MODE):

| Control | Action | Req |
|---|---|---|
| Shift + blue turn | Page: cursor jumps 16 steps, same column, within the length. | R3 |
| Shift + blue push | Remove only the focused note or hit. Hint `PUSH DEL NOTE` (synth) / `PUSH DEL HIT` (drums). | R4, R5 |
| Shift + green turn | Bank A-H (keeps the pattern number). | R7 |
| Shift + green push | Not used (reserved). | |
| Shift + white turn | Pattern 1-16 in the shown bank. | R7 |
| Shift + white push | Open SETTINGS. | R2, R26 |
| Shift + red turn | Play mode: right = SONG, left = PATTERN. | R10, R20 |
| Shift + red push | Open SONG. | R9 |
| Shift + keyboard key | Pattern / bank select (see above). Does not sound, is not recorded. | R7 |
| Shift + lift / drop / scissors | Not used (reserved). | |

Pattern select rules (R7, R20, domain model). Pattern mode, playing: the selection is queued and becomes the edited
pattern at once. The top line shows "A01 > A02" until A02 starts; the step row then shows no playhead. Selecting the
playing pattern again cancels the queue. Stopped: the change is immediate. Song mode: only the edited pattern changes.

### Screen 2: SONG

Shows up to 6 rows of the song: number, pattern, repeats. Marks: `>` playing row, `*` start row, box = selected row.
The last line is "+ ADD". Top line: row count, loop, play mode, play state.

```
y 14 +------------------------------------------------+
     | SONG  5/64        LOOP OFF     SONG   PLAY     |
     |    01  A01  x4                                 |
     |  > 02  B03  x2                                 |
     |  * 03  A02  x1                                 |
     |  [ 04  C01  x8 ]                               |
     |    05  A01  x1                                 |
     |    + ADD                                       |
y138 | ROW       PATTERN   REPEAT    -                |
     +------------------------------------------------+
```

| Control | Action | Req |
|---|---|---|
| Blue turn | Select row (1..count, then "+ ADD"). | R9 |
| Blue push | Make the selected row the start row. | R10 |
| Shift + blue turn | Move the selected row up / down (it stays selected). | R9 |
| Green turn | Pattern of the row, A01..H16 in order. | R9 |
| Shift + green turn | Pattern of the row, one bank per detent. | R9 |
| Green push | Edit this row's pattern: it becomes the edited pattern and PATTERN opens. | R20 |
| White turn | Repeats 1-16. | R9 |
| White push | Song loop on / off (default off). | R10 |
| Red push | Start / stop (song mode starts at the start row). | R10, R17 |
| Shift + red turn | Play mode, as on PATTERN. | R10 |
| Shift + red push | Back to PATTERN. | |
| Shift + white push | Open SETTINGS. | |
| lift | Duplicate the selected row (the copy goes below it). | R9 |
| drop | Insert the edited pattern x1 above the selected row; on "+ ADD": append. Full song: toast "SONG FULL". | R9 |
| scissors | Delete the selected row. No dialog (see Q3). | R9 |

Empty song (S30): red push in song mode with no rows does not start playback. The toast "SONG EMPTY: DROP ADDS A ROW"
shows, and the SONG screen opens.

### Screen 3: SETTINGS (the SEQ settings page)

Shows the length and resolution of both parts of the edited pattern (the edited part highlighted) and both MIDI
channels.

```
y 14 +------------------------------------------------+
     | SETTINGS    A01                                |
     |   SYNTH PART   LENGTH 48    RES 1/16           |
     |   DRUM PART    LENGTH 16    RES 1/16           |
     |   MIDI  SYNTH CH 1     DRUM CH 10              |
y138 | LENGTH    RES       SYNTH CH  DRUM CH          |
     +------------------------------------------------+
```

| Control | Action | Req |
|---|---|---|
| Blue turn | Length 1-64 of the edited part. | R2, R19 |
| Green turn | Resolution of the edited part: 1/8, 1/16, 1/16T, 1/32. | R2 |
| White turn | Synth part MIDI channel: OFF, 1-16. | R26 |
| Red turn | Drum part MIDI channel: OFF, 1-16. | R26 |
| Red push | Start / stop. | R17 |
| Shift + white push | Back to PATTERN. | |
| Shift + red push | Open SONG. | |

### Dialog: confirm paste / clear (R8)

Drawn over PATTERN: "PASTE A01 OVER B03?" or "CLEAR A01?", with "YES" over red and "NO" over blue.

| Control | Action |
|---|---|
| Red push | Yes: paste or clear. If that pattern plays, its notes stop at once (S31). |
| Blue push, lift, drop, scissors | No: close the dialog. |
| Other turns and pushes | Ignored while the dialog shows. A mode switch or leaving the screen closes it (no). |

## Action index

| Action | Controls | Req |
|---|---|---|
| Start / stop | Red push (any arranger screen) | R17 |
| Start with tape record | REC + PLAY (the stock tape record); the arranger follows the tape start (revision 3) | R17 (S23, S41) |
| Start / stop from transport | Tape PLAY, STOP key, tape STOP (core keys, observed, not consumed) | R17 (S24) |
| Select step | Blue turn (PATTERN) | R5 |
| Change page | Shift + blue turn, or blue turn past the page edge | R3 |
| Step record on / off | Green push cycle (STEP) | R5 |
| Live record on / off | Green push cycle (LIVE) | R6 |
| Write notes | Keyboard keys with STEP on | R5 |
| Clear step | Blue push | R5 |
| Remove one note / hit | Shift + blue push | R4, R5 |
| Velocity / length / offset / chance | Green / white / red turns, focus by white push | R4, R5 |
| Edit one note of a multi-note step | Hold its keyboard key + green / white turn (OFF, STEP); red is the step's chance | R4, R5 |
| Show only the steps with one note | Hold its keyboard key (record OFF) | R3 |
| See the beats and the velocities | Bright frame on each beat's first step; cell brightness = velocity | R3, R4 |
| Pattern 1-16 | Shift + key 0-15, or Shift + white turn | R7 |
| Bank A-H | Shift + key 16-23, or Shift + green turn | R7 |
| Cancel queued pattern | Select the playing pattern again | R7 |
| Copy / paste / clear pattern | lift / drop + red push / scissors + red push | R8 |
| Pattern or song play mode | Shift + red turn | R10, R20 |
| Open SONG / SETTINGS | Shift + red push / Shift + white push | R9, R26 |
| Add / insert / delete / duplicate / move row | drop on "+ ADD" / drop / scissors / lift / Shift + blue turn (SONG) | R9 |
| Row pattern, repeats | Green turn (Shift: by bank), white turn (SONG) | R9 |
| Start row | Blue push (SONG) | R10 |
| Song loop | White push (SONG) | R10 |
| Part length, resolution | Blue turn, green turn (SETTINGS) | R2 |
| MIDI channel per part | White turn (synth), red turn (drum) (SETTINGS) | R26 |
| Octave | Left / right (core) | |
| Edited part | SYNTH / DRUM mode key (core); the screen follows | R3, R18 |
| Sequencer off / on | SEQ (core, never consumed): off stops the arranger, releases its notes, takes no key or turn and draws only the top lines and the labels, dim (the middle band is the core's `OFF`); on restores it, stopped | |

## Conflicts avoided

- Never consumed: mode keys (SYNTH, DRUM, TAPE, MIXER, mic, COM), T1-T4, sound keys 1-8, SEQ, help, metronome, Shift,
  REC, PLAY, STOP, left, right. `key()` returns 0 for them (F5, F7).
- Shift is only a modifier. REC belongs to the stock tape record; the arranger does not read it (revision 3).
- Keyboard keys sound as usual; only Shift + keyboard key is consumed, press and release together (F10).
- No control works off the arranger screen, so no `key:` claim and no clash with dots / euclid Shift + key shortcuts on
  other screens (F18).
- lift / drop / scissors follow the stock copy / paste / cut meaning (F11). Shift + lift / drop is left free;
  randomiser's use of it is off on this screen anyway (F16).
- The start push is red, as on the stock pattern sequencer (F12).

## Open questions

1. **Resolved (hardware 2026-12-08).** Keyboard codes reach `key()` on the SEQ screen with presses and releases (F6).
   Step advance on release (R5) and Shift + key select depend on it. Fallback: the note input observer's key-up
   (op1_feature.h:81-87). Hardware check F3 passed (player-reported); see `docs/release.md`.
2. **Resolved (revision 3, hardware 2026-12-08).** The question was whether REC + red push records the tape in sync
   (S23). Holding REC shows the tape view, so the push never reaches the arranger. The REC + red push start was
   removed; the arranger does not read REC. Recording to tape is the stock REC + PLAY only, and the arranger follows
   the tape start (hardware check F4, passed; see `docs/release.md`).
3. **Resolved (approved 2026-12-07): no dialog.** Delete a song row without a dialog? R8 asks for confirmation only
   for paste and clear. Proposal: no dialog.
4. **Resolved (approved 2026-12-07): as proposed.** Pattern keys: chromatic F to G# = 1-16, A to E = banks A-H. Or
   another layout?
5. **Resolved (approved 2026-12-07): ALL is the default.** Synth edits act on ALL notes of the step until white push
   picks one note. Is that the right default? (Revision 2 added hold a key + turn as a second way to edit one note.)
6. **Resolved (approved 2026-12-07): one green push cycle.** One green push cycle OFF > STEP > LIVE, or two separate
   controls?
7. **Resolved (approved 2026-12-07): keyboard keys only.** Step recording takes keyboard keys only; USB MIDI notes
   record only in LIVE (R5 names keyboard keys). Agree?
8. **Resolved (approved 2026-12-07): records nothing.** LIVE while stopped records nothing. Agree?
9. **Resolved (approved 2026-12-07): at the next start.** A play mode change while playing takes effect at the next
   start. The spec does not say. Agree?
10. **Resolved (approved 2026-12-07): accepted as a known limit** (see `docs/release.md`). With latch on, synth
    key-ups never arrive (F17), so STEP does not advance; the player can turn latch off or move with blue.
11. **Resolved (approved 2026-12-07): 5 % per detent.** Chance steps: 5 % per detent (100, 95 ... 5, then 1). Agree?
12. **Resolved (approved 2026-12-07): memory only.** The clipboard is kept in memory only; a restart empties it. Agree?

## Decision

- Approved by: the player (in chat)
- Date: 2026-12-07
- Changes requested: none — approved with the proposed defaults for open questions 3-12; questions 1-2 are hardware checks in P6-A4/A9.

## Revision 2 (2026-12-07)

The player asked for four changes after trying the plugin:

1. **Beat emphasis.** On the PATTERN step row the first step of each beat (quarter note) has a bright frame and a tick
   above it: a step whose tick offset from step 1 of the part is a multiple of 96, so every 4 steps at 1/16, 2 at 1/8,
   8 at 1/32 and 6 at 1/16T, counted from step 1 across pages.
2. **Velocity as brightness.** A filled step cell is drawn in one of 4 grey levels by velocity (1-32, 33-64, 65-96,
   97-127). Synth: the loudest note, or the focused note on the cursor step. Drums: the focused pad's hit, else the
   loudest hit. While the filter is on, a lit step shows the held note that counts for it (the rule in 4).
3. **Hold-a-note filter.** With record OFF (playing or stopped), while keyboard keys are held on the arranger screen,
   only the steps that hold a held note are lit (synth: the stored pitch equals the post-Scale pitch the key plays;
   drums: the key's pad). A step with notes but none of the held ones is drawn as one faint dash instead of its fill:
   darker than the dimmest velocity level and a different shape, so it cannot be taken for a quiet step; an empty step
   stays empty. On release the full view returns. The keys sound as before (never consumed); Shift + key still selects
   a pattern and is not a held note.
4. **Edit one note of a multi-note step.** Hold a keyboard key and turn green (velocity), white (synth length / drum
   offset) or red (chance) to edit only that note or that pad's hit in the step at the cursor, with record OFF or STEP.
   Chance is stored per step, so red changes the step's chance. One rule picks the note, the same for the edit, the
   info line and the filter's brightness: of the keys held when the encoder turns, the most recently pressed one whose
   note is in the step. If no held note is in the step, nothing changes and the toast "NOTE NOT IN STEP" shows; with no
   key held the turns edit the focus as before. White push focus stays as the second way. The info line shows the note
   the encoders edit and its values.

Decision: approved by the player in chat on 2026-12-07: filter only with record OFF; hold key + turn edits one note.
Revision 1's approval above stays as it is.

## Revision 3 (2026-12-08)

The hardware run showed that holding REC switches the OP-1 to the tape view, so the arranger screen (and its `key()`)
never sees a red push made while REC is held: REC + red push does nothing.

1. **Recording to tape is REC + PLAY only.** The stock tape record (hold REC, press PLAY) starts the tape; the arranger
   follows the tape start and plays from step 1 (pattern mode) or the start row (song mode) in the block in which the
   tape starts (S23). If the arranger already plays, the tape start does not restart it (S41).
2. **The REC + red push start is removed.** The red push is start / stop only, on every screen; the arranger no longer
   calls `op1_seq_press_play()` and does not read REC.

Decision: approved by the player in chat on 2026-12-08: keep REC + PLAY only.
