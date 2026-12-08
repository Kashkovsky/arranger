# Changelog

## 0.7.0 (2026-12-08)

The first public release. For hundekraft 3.3.2, built from the hundekraft 3.2 source SDK. Release record and hardware
results: [docs/release.md](docs/release.md). User manual: [docs/manual.md](docs/manual.md).

### Features

- A pattern and song sequencer for the OP-1, selected on the SEQ screen like the stock sequencers.
- 8 banks of 16 patterns. Each pattern has a synth part and a drum part, each up to 64 steps, with its own length and
  resolution (1/8, 1/16, 1/16T, 1/32).
- Up to 4 synth notes per step with velocity and length; drum hits on 24 pads with velocity and pitch offset; a chance
  per step.
- The current mode's part sounds on the OP-1; the other part goes out as USB MIDI (default channels: synth 1, drums
  10; each can be changed or turned off).
- Step recording and live recording, after Scale; live hits are quantized to the nearest step.
- Hold a keyboard key to show only the steps with its note, or to edit only that note of a chord.
- Queued pattern changes, copy and paste, clear, with a confirm dialog.
- A song of up to 64 rows with repeats, a start row and loop.
- Follows the tape (PLAY, REC + PLAY records from step 1) and MIDI clock, START and STOP.
- SEQ off stops the arranger in its own mode, as with the stock sequencers.
- Saves itself on the OP-1 in two generations; a damaged save falls back to the older one.
- Only stock core exports and 10 read-only R246 addresses (23 words and bytes); no core change.

### Fixed during the hardware run (2026-12-08, hundekraft 3.3.2)

- Boot crash with a save on the flash: the store's file buffer was at an odd address, and the flash file system
  asserts on that. The buffer is now 4-byte aligned.
- SEQ off was ignored: the arranger kept playing and kept its bright screen. It now stops, releases every note and
  draws its screen dim while SEQ is off for its mode.
- With SEQ off, the arranger's lines crossed the core's `OFF` text. It now keeps the middle of the screen clear.
- REC + red push never reached the arranger (holding REC shows the tape view), so that start was removed. Record to
  tape with the stock REC + PLAY.
