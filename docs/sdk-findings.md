# SDK findings for the pattern and song sequencer

Source: hundekraft 3.2 source bundle, SHA-256 `7dac42580bac7ea0c44c88b07b39020f3f33a237a18789809b69bc701bcdb614`,
unpacked at `../hundekraft-op1/hundekraft-3.2-source`. Paths are relative to `ext/kennel/synth_sdk/`.
"Read" means the claim was checked in the source. "Inferred" means it follows from what was read.

## Sequencer type

- Read: a sequencer registers through `op1_feature_t.seq` (`op1_seq_type_t`: name, alias, player, svg, screen, key,
  press, turn, shift_wants, midi_start) — `op1_feature_seq.h:29-41`. The manifest needs `"sequencer": true`.
- Read: the sequencer name must equal the plugin ID (`kennel/kn_boot.c:572`); at most 16 types (`kennel/kn_seq.c:24`).
- Read: the player is a vtable object: key_down(0..23), key_up, reset, tick (96 per beat, current mode's player
  only), stop — `op1_feature_seq.h:26-28`.
- Read: R246 calls stop and reset on SEQ off and on every synth/drum switch (`plugins/hold/hold.c:90-93`).
- Read: on the sequencer screen (slot 0x2D) the core takes left/right for the octave; encoder pushes go to
  `press`, turns to `turn` (1024 per detent), other keys to `key` first — `kennel/kn_seq.c:195-241`.

## Note routing (feasibility limit)

- Read: `op1_seq_note_on(mode, note, key, vel)` builds an `op1_note` and calls `op1_key_down`
  (`kennel/kn_seq.c:261-306`). `op1_note` has no slot or instrument field (`op1_feature.h:15`).
- Read: composer returns one player per mode, and its synth part returns early while the drum mode is current
  (`plugins/composer/composer.c:198-202, 661-662`).
- Inferred: notes reach only the instrument of the current mode and the current slot. Simultaneous synth and drum
  playback is unproven and needs an emulator or hardware test.
- Read: no exported service switches synth slots or loads a preset (`kennel/kn_exports.c`).
- Read: `op1_param_set` writes knob values into the saved sound (`op1_feature_midi.h:23-28`).

## Timing

- Read: tempo comes from the BPM setting or MIDI clock through `op1_beat_clock` (`op1_plugin.h`).
- Read: feature `tick(const op1_beat_t*)` runs on the audio thread every 64-sample block (`op1_feature.h:107`).
- Read: MIDI START reaches every type through `midi_start` (`kennel/kn_seq.c:256-259`).

## Storage

- Read: `sq_store` keeps one SQLite row per mode, each statement under 8 KB (`seq/seq_text.h:131-194`): too small.
- Read: `op1_file_open/read/write/seek/close/unlink/mkdir` are exported; `/yaffs2/user/` paths under 120 chars,
  8 handles, main loop only (`op1_feature.h:213-224`, `kennel/kn_files.c`).
- Read: `OP1_BIGBUF` gives up to 512 KiB per file from a 1 MiB pool; `op1_alloc` shares 128 KiB runtime budget
  (`op1_plugin.h`, `kn_mem.h:46-77`).
- Read: midiseq stores a song file `user/op1r_seq.mseq` from the main loop (`plugins/midiseq/midiseq.c:121-136`).

## Existing related plugins

| Plugin | Relation |
|---|---|
| composer | Generative sections A/B/C in a song form; not user-written patterns |
| dots | 6 slots x 64 steps, 4 patterns, switch only, no chaining |
| midiseq | Linear 4-track MIDI recorder on the tape timeline |
| trail | Seeded phrase generator with per-mode `sq_store` |

## UI facts

- Read: screen 320 x 160, OLED-safe y 14..138 (`plugins/trail/trail.c:150-152`); small SVG subset.
- Read: 24 keyboard keys (0..23), 4 encoders blue/green/white/red, pushes are key codes 0x3B-0x3E.
- Read: all clock pages and views already have built-in owners (sysmon, usbout, settings, chord, oblique, file,
  midiseq).
