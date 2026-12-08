# arranger: user manual

arranger is a pattern and song sequencer for the OP-1 on hundekraft firmware. You write patterns of up to 64 steps for
the synth and the drums, keep them in 8 banks of 16, and chain them into a song, as on a Elektron devices. This manual describes arranger 0.6.

## Contents

1. [What it is](#what-it-is)
2. [Requirements](#requirements)
3. [Install](#install)
4. [Open the sequencer](#open-the-sequencer)
5. [How this manual names the controls](#how-this-manual-names-the-controls)
6. [The PATTERN screen](#the-pattern-screen)
7. [Patterns, parts and pages](#patterns-parts-and-pages)
8. [Edit steps: notes, velocity, length, chance](#edit-steps-notes-velocity-length-chance)
9. [Record notes](#record-notes)
10. [Hold a key: filter and single-note edits](#hold-a-key-filter-and-single-note-edits)
11. [Drums](#drums)
12. [Banks: select and queue patterns](#banks-select-and-queue-patterns)
13. [Copy, paste and clear](#copy-paste-and-clear)
14. [Song mode](#song-mode)
15. [Settings](#settings)
16. [Play, stop and sync](#play-stop-and-sync)
17. [MIDI out](#midi-out)
18. [Saving](#saving)
19. [Cheat sheet](#cheat-sheet)
20. [Troubleshooting](#troubleshooting)
21. [Known limits](#known-limits)

## What it is

Every pattern has two parts: a **synth part** and a **drum part**. Each part has its own length (1 to 64 steps) and
its own step resolution.

The part of the current mode sounds on the OP-1. The other part goes out over USB as MIDI:

- In synth mode the synth part plays the current synth sound, and the drum part goes out as MIDI (channel 10 by
  default).
- In drum mode the drum part plays the current drum kit, and the synth part goes out as MIDI (channel 1 by default).
- In game mode neither part sounds on the OP-1; both go out as MIDI.

Switching modes does not stop playback. From the next step, the parts swap: the part of the new mode sounds on the
OP-1, the other one goes to MIDI.

The arranger keeps:

- 8 banks (A to H) of 16 patterns each, named `A01` to `H16`;
- one song of up to 64 rows; each row names a pattern and a repeat count (1 to 16);
- a MIDI channel for each part.

It saves all of this on the OP-1 by itself.

## Requirements

- An OP-1 running **hundekraft** firmware. The arranger is built from the hundekraft 3.2 SDK and is developed and
  checked on **hundekraft 3.3.2**. The author ran the hardware checklist on 3.3.2 and reported every step passing
  (see [release.md](release.md)). Keep a backup of your user data anyway.
- The hundekraft workshop, to install the plugin.
- For MIDI out: a USB connection to a computer or a USB MIDI host.
- About 420 KiB of the plugin buffer memory. Other plugins share this memory (see
  [Troubleshooting](#troubleshooting)).

## Install

You install `arranger.knl` with the hundekraft workshop, like any other kennel plugin. The workshop puts it in the
OP-1's internal plugin storage. Do not copy the file onto the disk-mode volume: the plugin folders are internal and
are not on that volume.

1. Back up your OP-1's user data, as the workshop recommends. Save any changed sounds and stop the tape.
2. In the workshop, open **Your plugins** and add `arranger.knl`.
3. Connect the OP-1 and press **Review changes**. Read the review.
4. Press **Send to OP-1**, then press **T1** on the OP-1. The OP-1 restarts.
5. After the restart the workshop checks the install by itself. Press **Check again** if it does not.

To update, add the new `arranger.knl` in the same way: the same plugin ID replaces the old file, and your patterns
and song stay.

To remove it, open **Your plugins** in the workshop, remove arranger, press **Review changes**, then **Send to OP-1**.
Sounds that used the arranger then run with the stock finger sequencer and keep the arranger's name. Your save files
stay on the OP-1. If you install the arranger again, those sounds use it again and your banks and song come back.

### If the OP-1 crashes at boot

If the OP-1 freezes while it starts, or within about 10 to 20 seconds after the screen comes up:

1. Turn the OP-1 off with its power switch. Wait a few seconds. Turn it on again.
2. This boot skips all plugin files, once. The OP-1 starts without the arranger (and without your other plugins).
3. During this boot, use the workshop to remove the arranger, or to install a fixed build.

Only that one boot is safe. If you restart again without removing or replacing the plugin, it loads again and can
crash again.

## Open the sequencer

1. Press **SYNTH** and choose a synth sound.
2. Press **SEQ** and pick **arranger** from the sequencer list, the same way you pick a stock sequencer.
3. The SEQ screen now shows the arranger. After power-on it opens on the PATTERN screen with pattern `A01`, the synth
   part, page 1 and step 1. Later it opens on the screen you left.

The sequencer choice is saved with each sound and each drum kit, as with the stock sequencers. To edit the drum part,
press **DRUM**, choose a kit, press **SEQ** and pick **arranger** for that kit too. Save your sound and kit so the
choice stays.

The arranger's screen is shown only while the arranger is the sequencer of the current sound or kit. Playback does
not depend on that: once started, it runs until you stop it, also when you switch to a mode whose sound uses another
sequencer.

## How this manual names the controls

- The four encoders are **blue**, **green**, **white** and **red**, from left to right.
- "Turn **blue**" means turn the blue encoder. One detent is one step of the value. A turn smaller than one detent
  does nothing by itself; small turns add up until they reach one detent.
- "Push **blue**" means press the blue encoder down.
- "**Shift** + push **white**" means hold **Shift** and push the white encoder.
- **lift**, **drop** and **scissors** are the three tool keys (copy, paste, cut on the stock sequencers).
- "Keyboard key" is one of the 24 keys of the OP-1's keyboard. Key 1 is the leftmost key (F), key 24 the rightmost
  (E).
- Text in `code` is what the screen shows. Short messages (toasts) show in lowercase, for example `copied a01`.

Hold **Shift** at any time to see the Shift page: the labels at the bottom change to what each encoder does with
**Shift**.

**left** and **right** keep their stock job (keyboard octave) on the arranger screen. The arranger never takes the
mode keys, **T1** to **T4**, the sound keys, **SEQ**, **REC**, **PLAY**, **STOP**, **Shift**, help or the metronome
key.

## The PATTERN screen

The PATTERN screen is the main screen. It shows one page (16 steps) of the edited part.

![PATTERN screen, synth part, step 1 selected](images/pattern-synth.png)

From top to bottom:

1. **Top line.**
   - `A01`: the edited pattern (bank A, pattern 1).
   - `SYNTH` or `DRUM`: the edited part. It follows the mode: synth mode edits the synth part, drum mode the drum part.
   - `PAT` or `SONG` (green): the play mode the next start uses.
   - `STOP` (dim) or `PLAY` (red): the play state.
   - At the right, when recording is on: `STEP REC` (green) or `LIVE REC` (red).
2. **Page line.**
   - `PAGE 1 2`: one tab per page of 16 steps, only as many as the part length needs. The blue box marks the page
     you see. A red line under a tab marks the page that plays now.
   - `01/32 STEPS`: the selected step and the part length.
   - `1/16`: the step resolution of the part.
3. **Step row.** The 16 steps of the page.
   - A small tick above a step and a brighter frame mark the first step of each beat (every 4 steps at 1/16).
   - Lines inside a step mean it has notes. The brighter the lines, the louder the step (4 levels: velocity 1-32,
     33-64, 65-96, 97-127). In the picture, step 1 (velocity 120) is bright and step 14 (velocity 30) is dim.
   - A step with only 3 lines instead of 5 has a chance below 100 % (step 11 and step 14 in the picture).
   - The blue box is the selected step (the cursor).
   - A red bar under a step is the playhead.
   - Past the part length, a step shows only a faint line at the bottom.
4. **Info line.** The selected step:
   - `STEP 01`, then its notes (`C4 D#4 G4`; C4 is MIDI note 60), or `EMPTY`.
   - `ALL` (blue): the encoders edit all notes of the step. When one note has the focus, that note is blue and `ALL`
     is dim. `KEY` shows while you hold a keyboard key with recording off or in `STEP REC` (see
     [Hold a key](#hold-a-key-filter-and-single-note-edits)).
   - `VEL 120` and `LEN 1`: velocity and length of the focused note (with `ALL`: of the first note).
   - `100%` (red, at the right): the chance of the step.
5. **Push hints** (dim): what each encoder push does.
6. **Labels**, in encoder colours: what each encoder turn does.

## Patterns, parts and pages

A part has 1 to 64 steps. The screen shows 16 steps at a time, so a part has up to 4 pages.

- Turn **blue** to move the cursor one step. Past the last step of a page, the next page shows.
- **Shift** + turn **blue** jumps 16 steps (one page) and keeps the column. If the page you jump to is shorter, the
  cursor stops at the last step.

![Page 2 of a 32-step part, step 17 selected](images/pattern-page2.png)

The two parts of a pattern run on their own. A 12-step synth part and a 16-step drum part each loop on their own
length. The pattern's length is the longer of the two (counted in time, so the resolution counts too). A queued
pattern, or the next song row, starts when that length ends.

You set the length and the resolution of each part on the [SETTINGS](#settings) screen.

An empty pattern has two parts of 16 steps at 1/16 and no notes.

## Edit steps: notes, velocity, length, chance

Select a step with **blue**, then:

| Control | What it does |
|---|---|
| Turn **green** | Velocity, 1 to 127, one per detent. |
| Turn **white** | Synth: note length, 1 to 64 steps. Drums: pitch offset (see [Drums](#drums)). |
| Turn **red** | Chance of the step: 100, 95, 90 ... 5, then 1 %. |
| Push **white** | Focus: `ALL` > note 1 > note 2 ... > `ALL`. |
| Push **blue** | Clear the step: no notes, chance back to 100 %. |
| **Shift** + push **blue** | Remove only the focused note (hint `PUSH DEL NOTE` on the Shift page). |

A synth step holds up to 4 notes. With `ALL`, green and white change every note of the step by the same amount. To
change one note, push **white** until that note is blue, then turn.

![Focus on the second note of a chord (D#4 in blue)](images/pattern-synth-focus.png)

Turning **blue** (without **Shift**) sets the focus back to `ALL`.

**Chance.** Each step has one chance value, shared by all its notes. At 70 %, the step plays in about 70 of 100
passes. The value shows in red at the right of the info line.

![Step 11 with a chance of 70 %](images/pattern-synth-chance.png)

You enter notes by recording them (next section). To get a rest, leave a step empty.

### The Shift page

Hold **Shift** to see the Shift page of the PATTERN screen:

![The Shift page: PAGE, BANK, PATTERN, MODE](images/pattern-shift-page.png)

| Control | What it does |
|---|---|
| **Shift** + turn **blue** | Page: jump 16 steps. |
| **Shift** + turn **green** | Bank A to H (keeps the pattern number). |
| **Shift** + turn **white** | Pattern 1 to 16 in the shown bank. |
| **Shift** + turn **red** | Play mode: right = `SONG`, left = `PAT`. |
| **Shift** + push **blue** | Remove the focused note (`PUSH DEL NOTE`; drums: the focused hit, `PUSH DEL HIT`). It does not remove the page. |
| **Shift** + push **white** | Open SETTINGS. |
| **Shift** + push **red** | Open SONG. |

**Shift** + push **green** does nothing.

## Record notes

Push **green** to cycle the record mode: off > `STEP REC` > `LIVE REC` > off.

### Step recording

![Step recording on](images/pattern-step-rec.png)

1. Push **green** once: `STEP REC` shows at the top right.
2. Turn **blue** to the step you want.
3. Press a keyboard key, or several keys together for a chord. Each key writes its note into the selected step, with
   velocity 100 and length 1. The keys sound as usual.
4. Release all keys. The cursor moves to the next step (after the last step, back to step 1).

- To skip a step, turn **blue**.
- A synth step holds 4 notes. A 5th note replaces the oldest one.
- Step recording works while stopped and while playing, and only on the PATTERN screen.
- Step recording takes the OP-1's keyboard only. USB MIDI notes record only in live recording.
- Synth notes are stored as they leave Scale, so with Scale on the step holds the scale note you heard.

### Live recording

![Live recording while the pattern plays](images/pattern-live-rec.png)

1. Push **green** twice: `LIVE REC` shows at the top right.
2. Start playback (push **red**).
3. Play the keyboard, or send notes over USB MIDI. The arranger writes them into the part of the current mode of the
   pattern that plays.

- A note goes to the nearest step. A note in the last half step of the part goes to step 1.
- A synth note's length is the time you hold the key, rounded to whole steps (1 to 64).
- A synth note keeps the velocity it was played with (the OP-1's keyboard plays velocity 127). A drum hit is stored
  at velocity 100.
- A note you record ahead of the playhead does not play again in the same pass: you already heard it.
- While stopped, live recording records nothing.
- The arranger never records its own notes.
- In song mode, live recording writes into the pattern of the playing row.
- Live recording also takes notes while another screen is shown, as long as the arranger is the sequencer of the
  current sound or kit.

Push **green** once more to turn recording off.

## Hold a key: filter and single-note edits

These two features work with keyboard keys you hold down. The keys still sound as usual.

### Show only the steps of one note

With recording off, hold a keyboard key. Only the steps that hold that key's note stay lit. The other steps with
notes show a faint dash. Empty steps stay empty. Release the key to see all steps again.

![C4 held: only the steps with a C4 are lit](images/pattern-held-filter.png)

The filter compares the pitch the key plays now (after the octave and Scale) with the stored notes. In drum mode it
shows the steps that hit the key's pad.

### Edit one note of a chord

With recording off or in `STEP REC`:

1. Turn **blue** to the step.
2. Hold the keyboard key of the note you want to change.
3. Turn **green** (velocity) or **white** (length; drums: pitch offset). Only that note changes.

The info line shows `KEY` in blue and the held note in blue, with its values.

![D#4 held: a green turn changed only its velocity, to 95](images/pattern-held-velocity.png)

- Turning **red** while you hold a key changes the step's chance (chance is per step, not per note).
- With several keys held, the arranger edits the most recently pressed one whose note is in the step.
- After you release the key, that note keeps the focus.
- If no held note is in the step, nothing changes, the toast `note not in step` shows, and `KEY` is dim.
- Turning **blue** with a key held moves the cursor as usual.
- In `LIVE REC`, held keys do not change what the encoders edit.

![G4 held on a step without G4: KEY is dim](images/pattern-held-absent.png)

## Drums

Press **DRUM** (with the arranger picked for the kit) to edit the drum part. The screen shows `DRUM`, and the labels
read STEP, VEL, PITCH, CHANCE.

![The drum part](images/drums-pattern.png)

A drum step holds hits on any of the 24 pads. Pad 1 is the leftmost keyboard key. The info line shows `HITS 2` (the
number of pads that hit) and, under it, 24 marks: a tall bar for each pad that hits, a short dash for each pad that
does not. The focused pad is blue.

The encoders edit the **focused pad**:

- Turn **blue** to a step: the first pad that hits in it gets the focus.
- Push **white** to move the focus to the next pad that hits.
- Press a pad's keyboard key: that pad gets the focus.

![Step 5, pad 9 in focus: velocity 90, pitch +0](images/drums-focus.png)

| Control | What it does |
|---|---|
| Turn **green** | Velocity of the focused pad's hit, 1 to 127. |
| Turn **white** | Pitch offset of the focused pad's hit, -24 to +24 semitones. |
| Turn **red** | Chance of the step. |
| Push **blue** | Clear the step (all hits). |
| **Shift** + push **blue** | Remove the focused pad's hit; the focus moves to the next hit. |

With `PAD -` (no focus) green and white do nothing.

The pitch offset is relative to the current drum octave: drums play at the kit's drum octave plus the offset, as with
the stock sequencers. Recorded hits have offset `+0`.

Step and live recording, the hold-a-key filter and the single-note edit work the same as for the synth. With a pad's
key held, the info line shows `KEY 9` instead of `PAD 9`.

![Pad 9 held: only the steps that hit pad 9 are lit](images/drums-held-pad.png)

## Banks: select and queue patterns

There are 8 banks (A to H) of 16 patterns. You can select a pattern in two ways.

**With the keyboard (on every arranger screen):** hold **Shift** and press a keyboard key.

| Keys | Selects |
|---|---|
| Keys 1 to 16 (F up to the second G#) | Pattern 1 to 16 of the shown bank. |
| Keys 17 to 24 (the second A up to the last E) | Bank A to H, same pattern number. |

**Shift** + keyboard key does not sound and is not recorded.

**With the encoders (PATTERN screen):** **Shift** + turn **green** for the bank, **Shift** + turn **white** for the
pattern.

What happens depends on the play mode and the play state:

- **Stopped, pattern mode:** the selected pattern is the current pattern at once.
- **Playing in pattern mode:** the selected pattern is queued. It starts when the playing pattern ends, with no gap.
  You edit the new pattern at once. The top line shows the playing and the queued pattern, `A01 > B01`, until the new
  one starts. While it waits, the step row shows no playhead. Select the playing pattern again to cancel the queue.
- **Song mode** (playing or stopped): only the edited pattern changes. Playback follows the song.

![A01 plays, B01 is queued and shown for editing](images/pattern-select-queued.png)

## Copy, paste and clear

On the PATTERN screen:

- **lift** copies the edited pattern (both parts, with their lengths and resolutions). The toast `copied a01` shows.
- **drop** pastes it over the edited pattern. A dialog asks first.
- **scissors** clears the edited pattern. A dialog asks first.

![Paste dialog](images/dialog-paste.png)

![Clear dialog](images/dialog-clear.png)

In the dialog:

- Push **red**: yes.
- Push **blue**, or press **lift**, **drop** or **scissors**: no.
- Turns, other pushes and **Shift** + keyboard keys do nothing.
- A mode switch, or leaving the screen, closes the dialog (no).

A paste replaces the whole target pattern. A cleared pattern is empty: two parts of 16 steps at 1/16. If the pattern
plays, its sounding notes stop at once.

**drop** with nothing copied shows `nothing copied`. The copy is kept in memory only: a restart empties it.

**Shift** + **lift**, **drop** or **scissors** are not used by the arranger; they keep their stock function.

## Song mode

The song is a list of up to 64 rows. Each row plays one pattern a number of times (1 to 16). A row names the pattern,
it does not copy it: when you edit a pattern, every row that names it changes.

Open the SONG screen with **Shift** + push **red** (from PATTERN or SETTINGS).

![An empty song](images/song-empty.png)

The top line shows `SONG 6/64` (rows used), `LOOP ON` or `LOOP OFF`, the play mode and the play state. Right of
the list, `EDIT A01` is the edited pattern. The list shows 6 rows at a time and scrolls with the selection. Its last
entry is `+ ADD`.

![A song of 6 rows; row 3 selected, row 4 is the start row](images/song-rows.png)

Each row shows its number, its pattern and its repeats (`X4`). The blue box is the selected row. A green `*` marks the
start row.

### Build a song

1. Select the pattern you want on the PATTERN screen (for example **Shift** + a keyboard key).
2. Open SONG (**Shift** + push **red**).
3. Turn **blue** to `+ ADD` and press **drop**. A row with the edited pattern, x1, is added. The selection stays on
   `+ ADD`, so you can press **drop** again to add more.
4. Turn **blue** to a row. Turn **green** to change its pattern and **white** to change its repeats.

### SONG controls

| Control | What it does |
|---|---|
| Turn **blue** | Select a row (or `+ ADD`). |
| **Shift** + turn **blue** | Move the selected row up or down. It stays selected. |
| Turn **green** | Pattern of the row, `A01` to `H16` in order. |
| **Shift** + turn **green** | Pattern of the row, one bank per detent. |
| Turn **white** | Repeats, 1 to 16. |
| Push **blue** | Make the selected row the start row. |
| Push **green** | Edit the row's pattern: it becomes the edited pattern and PATTERN opens. |
| Push **white** | Song loop on / off. |
| Push **red** | Start / stop. |
| **Shift** + turn **red** | Play mode: right = `SONG`, left = `PAT`. |
| **Shift** + push **white** | Open SETTINGS. |
| **Shift** + push **red** | Back to PATTERN. |
| **drop** | Insert the edited pattern, x1, above the selected row. On `+ ADD`: add it at the end. |
| **lift** | Duplicate the selected row. The copy goes below it. |
| **scissors** | Delete the selected row. There is no dialog. |

A full song (64 rows) shows `song full` on **drop** or **lift**.

Push **green** on a row selects its pattern like any other selection. In pattern mode while playing, that also queues
the pattern.

### Play the song

1. **Shift** + turn **red** right: the play mode shows `SONG`.
2. Push **blue** on the row to start from (the start row). Without this, the song starts at row 1.
3. Push **red**.

![The song plays row 4, repeat 1](images/song-playing.png)

- A red `>` marks the playing row. `ROW 04 REP 1` shows the playing row and its repeat.
- Each row plays its pattern (repeats x pattern length). Every new row starts all parts at step 1.
- After the last row, playback stops (`LOOP OFF`) or goes on at row 1 (`LOOP ON`).
- If the song has no rows, push **red** does not start; the toast `song empty - drop adds a row` shows and the SONG
  screen opens.
- A play mode change while playing takes effect at the next start.

While the song plays, the PATTERN screen of the synth part shows the playing row and repeat under the info line:

![PATTERN screen while the song plays](images/pattern-song-playing.png)

You can edit the song while it plays:

- If you move, insert or delete rows, the playing row finishes its repeats, then the song goes on with the row that
  follows it in the new order.
- If you delete the playing row, it plays to the end of its pattern, then the row that took its place starts at
  step 1.

## Settings

Open SETTINGS with **Shift** + push **white** (from PATTERN or SONG).

![SETTINGS in synth mode](images/settings.png)

The screen shows the length and the resolution of both parts of the edited pattern, and both MIDI channels. A blue
`>` marks the part you edit: the synth part in synth mode, the drum part in drum mode.

| Control | What it does |
|---|---|
| Turn **blue** | Length of the marked part, 1 to 64 steps. |
| Turn **green** | Resolution of the marked part: 1/8, 1/16, 1/16T (triplet), 1/32. |
| Turn **white** | MIDI channel of the synth part: OFF, 1 to 16. |
| Turn **red** | MIDI channel of the drum part: OFF, 1 to 16. |
| Push **red** | Start / stop. |
| **Shift** + push **white** | Back to PATTERN. |
| **Shift** + push **red** | Open SONG. |

- Length and resolution belong to each pattern and each part. To change the drum part, press **DRUM** first.
- The MIDI channels are one setting for the whole project.
- If you shorten a part while it plays past the new end, it goes on at step 1.
- The default is 16 steps at 1/16. The beat marks on the step row follow the resolution: every 2 steps at 1/8, 4 at
  1/16, 6 at 1/16T, 8 at 1/32.

## Play, stop and sync

Playback follows the OP-1 tempo: the BPM setting, or MIDI clock when the OP-1 follows MIDI clock.

**Start and stop.**

- Push **red** on PATTERN, SONG or SETTINGS: start, or stop.
- Pattern mode starts the current pattern at step 1. Song mode starts at the start row.
- The **STOP** key stops the arranger, on any screen.
- A stop ends all notes at once.

![Playing: PLAY in red, the playhead under step 7, page 1 underlined](images/pattern-playing.png)

**Tape.**

- Tape **PLAY** starts the arranger at step 1 (or the start row) if it is stopped. If it already plays, it goes on
  without a restart or a jump.
- Tape stop stops the arranger.
- Tape **PLAY** starts the arranger only after a sound or kit that uses it was selected once since power-on.

**Record to tape: REC + PLAY.** Hold **REC** and press **PLAY**, as for any tape recording. The tape records and the
arranger starts at step 1 (or the start row) with it. Holding **REC** shows the tape view; **REC** + push **red** does
nothing, so always use **REC** + **PLAY**.

- For a take from step 1, stop the arranger first. If it already plays when the tape starts, it does not restart.
- Press **STOP** to end the take. The tape and the arranger stop.

**MIDI.**

- MIDI START starts the arranger at step 1 (or the start row). If it already plays, it restarts at step 1, unless it
  started less than about 0.1 s before (then START counts as the same start).
- MIDI STOP stops it.
- Like tape **PLAY**, MIDI START works only after a sound or kit that uses the arranger was selected once since
  power-on.

**Other events.**

- A mode switch does not stop playback.
- Changing the synth sound ends the synth part's sounding notes; the part goes on with the new sound from its next
  step. Changing the drum kit does the same for the drum part.
- Disk mode stops playback.
- SEQ off: see [Turning the sequencer off](#turning-the-sequencer-off).

### Turning the sequencer off

Press **SEQ** on the arranger's screen to turn the sequencer off, as with any OP-1 sequencer:

- The OP-1 shows `OFF` in the middle of the screen. The arranger keeps only its top lines (pattern, mode, play state,
  pages) and the bottom labels, all in one dim grey; the middle stays empty for `OFF` (the picture shows the
  arranger's part only, without the OP-1's `OFF`).
- The arranger goes silent at once: every note it plays ends, on the OP-1 and over MIDI, and it starts no new note.
  About half a second later it stops (the play state shows `STOP`); turning SEQ on again within that half second
  lets it play on. Nothing records. (The wait is there because the OP-1 also turns SEQ off for a moment while you
  select a sequencer; the arranger must not stop then.)
- The keyboard plays the instrument as usual; **Shift** + key, the pushes, the turns and lift / drop / scissors do
  nothing in the arranger. PLAY, REC + PLAY and MIDI START do not start it.
- Press **SEQ** again: the normal screen comes back. The arranger is stopped; start it as usual (push **red**, tape
  **PLAY**, **REC** + **PLAY** or MIDI START).

![SEQ off: only the top lines and the labels, dimmed; the middle is left to the OP-1's OFF](images/seq-off.png)

SEQ is on or off per mode. What counts is the mode in which the arranger is the sequencer: if the arranger is the
synth sequencer and the drum kit uses another sequencer, turning SEQ off in drum mode turns that other sequencer off,
not the arranger. If the arranger is the sequencer of both modes and SEQ is off in only one of them, switching into
that mode stops it, just as pressing SEQ off there would; in the other mode it plays as usual. Selecting the arranger
as the second mode's sequencer while it plays does not stop it.

## MIDI out

The part that does not sound on the OP-1 goes out over USB MIDI, on its channel:

| Part | Default channel | MIDI note |
|---|---|---|
| Synth | 1 | the stored note (C4 = 60) |
| Drums | 10 | 53 + pad number - 1 + pitch offset (pad 1 = 53) |

- Note velocity is the stored velocity. Each note-on gets its note-off.
- Set a channel to `OFF` on the SETTINGS screen to send nothing for that part.
- The part that sounds on the OP-1 is not sent as MIDI.
- Drum MIDI notes do not follow the drum octave; the kit on the OP-1 does.
- In game mode both parts go out as MIDI.
- The arranger takes USB MIDI notes only for live recording, plus MIDI clock, START and STOP.

## Saving

The arranger saves by itself. You never press save.

- It saves 2 seconds after your last change: banks, song (rows and loop) and MIDI channels.
- It keeps **two save generations** on the OP-1: `/yaffs2/user/arranger/gen0.bin` and `gen1.bin`. Each save goes
  to the older one, so the newest complete save is never overwritten while a save runs.
- It does not save in disk mode. A save that was due runs after disk mode ends.
- The disk-mode volume does not show these files.

Not saved (they reset at every start): the copy (**lift**), the play mode (`PAT`), the start row (row 1), the record
mode (off), the edited pattern (`A01`) and the cursor.

**Power loss.** Wait about 5 seconds after your last edit before you turn the OP-1 off. If the power goes during a
save, the other generation is still complete. At the next start the arranger loads the newest complete save. If that
is the older generation, the toast `arranger loaded the older save` shows, and the edits after that save are lost.

If neither file can be read, the arranger starts empty and shows `arranger save damaged - empty start`. It leaves both
files as they are until your next edit starts a save.

If a save fails (for example, the flash is full), the toast `arranger save failed - kept in memory` shows. Your work
stays in memory. Free some space in disk mode, then edit something: the next save runs 2 seconds later.

## Cheat sheet

Shift = hold **Shift**. "Any" = PATTERN, SONG and SETTINGS (not while the paste / clear dialog shows). Keys and
encoders not listed do nothing on that screen, or keep their stock function.

| Screen | Control | Action |
|---|---|---|
| Any | Push **red** | Start / stop |
| Any | Shift + keys 1-16 | Pattern 1-16 of the shown bank |
| Any | Shift + keys 17-24 | Bank A-H, same pattern number |
| Any | **REC** + **PLAY** | Record to tape; the arranger starts with the tape |
| Any | **STOP** | Stop |
| PATTERN | Turn **blue** | Select step |
| PATTERN | Turn **green** | Velocity |
| PATTERN | Turn **white** | Synth: length. Drums: pitch offset |
| PATTERN | Turn **red** | Chance of the step |
| PATTERN | Push **blue** | Clear step |
| PATTERN | Push **green** | Record: off > STEP > LIVE > off |
| PATTERN | Push **white** | Focus next note / pad |
| PATTERN | Shift + turn **blue** | Page (16 steps) |
| PATTERN | Shift + turn **green** | Bank |
| PATTERN | Shift + turn **white** | Pattern |
| PATTERN | Shift + turn **red** | Play mode: right SONG, left PAT |
| PATTERN | Shift + push **blue** | Remove focused note / hit |
| PATTERN | Shift + push **white** | SETTINGS |
| PATTERN | Shift + push **red** | SONG |
| PATTERN | Hold key (record off) | Show only the steps with that note |
| PATTERN | Hold key + turn **green** / **white** (off, STEP) | Edit only that note |
| PATTERN | **lift** / **drop** / **scissors** | Copy / paste / clear (push **red** to confirm) |
| Dialog | Push **red** / push **blue** | Yes / no |
| SONG | Turn **blue** | Select row |
| SONG | Shift + turn **blue** | Move row |
| SONG | Turn **green** (Shift: by bank) | Row pattern |
| SONG | Turn **white** | Repeats 1-16 |
| SONG | Push **blue** | Start row |
| SONG | Push **green** | Edit the row's pattern |
| SONG | Push **white** | Loop on / off |
| SONG | Shift + turn **red** | Play mode |
| SONG | Shift + push **white** / **red** | SETTINGS / PATTERN |
| SONG | **drop** / **lift** / **scissors** | Insert (or add on `+ ADD`) / duplicate / delete row |
| SETTINGS | Turn **blue** / **green** | Length / resolution of the current part |
| SETTINGS | Turn **white** / **red** | Synth / drum MIDI channel |
| SETTINGS | Shift + push **white** / **red** | PATTERN / SONG |

## Troubleshooting

**The arranger is not in the sequencer list.**

- Check in the workshop that the install was verified.
- The OP-1 shows "not loaded" (plugin buffer memory full): other plugins use the shared plugin memory. Remove one of
  them and restart.
- The toast `arranger has no memory` shows: the same cause.
- Use hundekraft 3.3.2. A core that lacks a function the arranger needs does not load it.

**All my plugins are gone after a restart.** The previous start did not finish, so this boot skipped the plugin files.
Restart once more. If the arranger crashed the OP-1, see [If the OP-1 crashes at boot](#if-the-op-1-crashes-at-boot).

**Tape PLAY or MIDI START does not start the arranger.** Select a sound or kit that uses the arranger once after
power-on.

**The tape recording does not start at step 1.** The arranger already played when you pressed **REC** + **PLAY**.
Stop it first.

**Song mode does not start.** The song has no rows (`song empty - drop adds a row`). Add a row with **drop** on
`+ ADD`.

**Step recording does not move to the next step.** Latch is on: with latch, key releases do not arrive. Turn latch
off, or move with **blue**. USB MIDI notes do not step-record; use live recording for them.

**Live recording records nothing.** Playback must run, and the arranger must be the sequencer of the current sound or
kit.

**"note not in step" when I hold a key and turn.** The key's note is not in the selected step. The arranger compares
the pitch the key plays now, after octave and Scale. Check the octave (**left** / **right**).

**The filter stays on, or a turn edits a note, with no key held.** The arranger missed a key release (for example, a
text entry opened while you held the key). Press and release that key once.

**My own held note stops when the arranger plays the same note.** The OP-1 keeps one list of held notes for all
sources, so the arranger's note-off also ends your key. This is a known limit.

**MIDI notes on the receiver cut each other off.** Two notes on the same channel and note number (two drum pads whose
offsets land on the same note, or both parts on one channel) end together. Give the parts different channels.

**A toast I do not know.**

| Toast | Meaning |
|---|---|
| `copied a01` | **lift** copied the pattern. |
| `nothing copied` | **drop** with an empty copy. |
| `song full` | The song has 64 rows. |
| `song empty - drop adds a row` | Song mode with no rows. |
| `note not in step` | The held key's note is not in the selected step. |
| `arranger loaded the older save` | The newest save was damaged; the previous one loaded. |
| `arranger save damaged - empty start` | No save could be read. |
| `arranger save failed - kept in memory` | The save failed; your work is still in memory. |
| `arranger has no memory` | The arranger did not get its memory. |

## Known limits

- Only the part of the current mode sounds on the OP-1. Both parts never sound on the OP-1 at the same time.
- Only the current synth sound plays the synth part; there is no track per synth slot.
- Synth notes are stored as they leave Scale and pass Chord again on playback. A step-recorded C4 with Chord on plays
  the chord, as you heard it while recording; with Chord off it plays C4 only.
- Live drum hits are stored at velocity 100, also from USB MIDI.
- With latch on, step recording does not advance (see [Troubleshooting](#troubleshooting)).
- The arranger's note-off can end your own held key of the same pitch.
- After a core notes reset (for example from the randomiser plugin), a note started in the short moment before the
  reset reaches the arranger can keep sounding until the next reset.
- Tape **PLAY** and MIDI START start the arranger after it was selected once since power-on, until the next restart,
  even if you have picked other sequencers since.
- A MIDI START and STOP that arrive within about 1.5 ms of each other in that order still leave the arranger playing
  (it starts, or restarts).
- Each step sounds at most 64 samples (1.5 ms) late.
- The copy (**lift**) is lost at a restart.
- One song and one project.
