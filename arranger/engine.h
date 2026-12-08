/* Playback engine: clock-independent, driven by musical ticks (96 per beat). It reads the model at every step it plays,
 * keeps a ledger of the notes it started, and emits note events through a callback to the routing layer; it calls
 * nothing else.
 * Pure C (freestanding, integer only, no division in the tick path, no allocation, no locks).
 *
 * Threading contract. engine_tick() and every engine_*, model_* and record_* call that emits events or changes shared
 * state (the project, the engine, the recorder) run on ONE thread: the audio thread (the feature tick). Another thread
 * (main loop, key handler) must not call them; it posts a command that the audio thread applies at the start of a
 * tick, before engine_tick(). The emit callback must not call back into the engine. Read-only state getters may be
 * called from the same thread at any time.
 *
 * Time. engine_tick() is called once per musical tick (96 per beat), not once per audio block: the glue derives the
 * number of ticks of each block from its clock and calls engine_tick() that many times. engine_now() counts the ticks
 * processed since the last start, so tick 0 is the first step of a start. Calls made between ticks (stop, release,
 * paste, clear) emit their events at once.
 * Order inside one tick: (1) note-offs of notes whose length ends now, oldest first; (2) the pattern or row boundary
 * (releases every note on a pattern or row change, or stops at the end of the song); (3) the synth part plays its
 * step, then the drum part, notes in slot order and pads in pad order.
 *
 * Notes. Every note-on carries a new ID (never 0; unique until engine_init() is called again); its note-off carries
 * the same ID. A synth note lasts its length in steps of its part; a drum hit lasts one step of the drum part. Same key (R13):
 * before a note-on for a synth pitch or a drum pad that one of the engine's notes still holds, the engine emits that
 * note's note-off (same tick, just before the new note-on), so at most one note per key sounds.
 *
 * Routing contract. Events carry the part so that the routing layer can send each part as an OP-1 note or to MIDI:
 * synth events carry the pitch and the velocity, drum note-ons carry the pad, the velocity and the pitch offset.
 * The routing layer must record each note's full routing target at note-on (destination OP-1 or MIDI, MIDI channel,
 * final pitch or the OP-1 note's ID), either encoded in the handle that the callback returns or in a side table keyed by
 * the event ID, and release exactly that target at the note-off. It must not recompute the target from the current
 * settings at note-off: the MIDI channel, slot, octave or routing may have changed meanwhile. The engine hands back the
 * note-on's handle unchanged with the note-off. A handle of -1 means "the note never sounded": the routing layer must
 * ignore a note-off with handle -1 (the engine still emits it, so every note-on has exactly one note-off).
 *
 * Memory. engine_t holds 32-bit fields: place it 4-byte aligned when it lives inside a declared buffer.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef ARRANGER_ENGINE_H
#define ARRANGER_ENGINE_H
#include <stdint.h>
#include "model.h"

#define ENGINE_LEDGER   (128 + MODEL_PADS)   /* one note per key at most (same-key retrigger), so it cannot overflow */
#define ENGINE_SKIPS    16

enum { ENGINE_EV_NOTE_ON = 1, ENGINE_EV_NOTE_OFF = 2 };
enum { ENGINE_MODE_PATTERN = 0, ENGINE_MODE_SONG = 1 };

#define ENGINE_OK              0
#define ENGINE_ERR_EMPTY_SONG (-1)   /* S30: song mode with no rows does not start */
#define ENGINE_ERR_ARG        (-2)   /* bad argument, or the skip list is full */
#define ENGINE_NONE           (-1)   /* no queued pattern */
#define ENGINE_HANDLE_NONE    (-1)   /* a note-on handle meaning "did not sound" */

typedef struct {
    uint8_t type;     /* ENGINE_EV_NOTE_ON / ENGINE_EV_NOTE_OFF */
    uint8_t part;     /* MODEL_PART_SYNTH / MODEL_PART_DRUM */
    uint8_t key;      /* synth: MIDI pitch 0..127; drum: pad 0..23 */
    uint8_t vel;      /* note-on: 1..127 */
    int8_t offset;    /* drum note-on: pitch offset -24..+24 */
    uint32_t id;      /* unique per note-on; the note-off repeats it */
    int32_t handle;   /* note-off: the value the callback returned for the matching note-on */
} engine_event_t;

/* Returns the handle of a note-on (see the routing contract); the return value of a note-off is ignored. */
typedef int32_t (*engine_emit_fn)(void *ctx, const engine_event_t *ev);

typedef struct {
    uint32_t id;
    int32_t handle;
    uint32_t end;     /* engine_now() at which the note-off is due */
    uint8_t part, key;
} engine_note_t;

typedef struct {
    uint8_t step;     /* step that played last (0-based) */
    uint8_t next;     /* step to play next; wraps to 0 when it is >= the part length at that time (R19, S25) */
    uint16_t wait;    /* ticks until the next step */
    uint32_t fired;   /* engine_now() of the last step */
} engine_part_t;

typedef struct {
    model_project_t *m;
    engine_emit_fn emit;
    void *ctx;
    uint8_t playing, mode, play_mode;
    uint8_t cur_pat;      /* pattern mode: the pattern that plays (or starts) */
    uint8_t play_pat;     /* the pattern that plays now */
    uint8_t edit_pat;     /* the edited pattern (screen) */
    int16_t queued;       /* pattern mode: pattern that starts at the end of the playing one, or ENGINE_NONE */
    uint8_t start_row;    /* song mode: selected start row */
    uint8_t row;          /* song mode, playing: playing row, or (row_gone) the row that took the deleted row's place */
    uint8_t rep;          /* repeats of the playing row done so far */
    uint8_t row_gone;     /* the playing row was deleted: change row at the end of the current pattern length */
    uint32_t pos;         /* ticks into the playing pattern */
    uint32_t now;         /* ticks since start */
    uint32_t next_id;
    uint32_t rng;
    uint32_t next_end;    /* earliest end in the ledger (may be early, never late) */
    engine_part_t part[MODEL_PARTS];
    uint16_t nnotes;
    engine_note_t notes[ENGINE_LEDGER];   /* oldest first */
    uint8_t nskips;
    uint8_t skip[ENGINE_SKIPS][3];        /* part, step, key: do not play this once (live recording) */
} engine_t;

void engine_init(engine_t *e, model_project_t *m, engine_emit_fn emit, void *ctx);
void engine_set_seed(engine_t *e, uint32_t seed);   /* chance PRNG (xorshift32); 0 selects a fixed non-zero seed */
void engine_set_mode(engine_t *e, int mode);        /* used by the next start; a running playback keeps its mode */
int engine_set_start_row(engine_t *e, int row);

int engine_start(engine_t *e);   /* pattern mode: current pattern at step 1; song mode: start row, step 1 */
void engine_stop(engine_t *e);   /* releases every note; the playhead goes to step 1 of the current pattern / start row */
void engine_tick(engine_t *e);   /* one musical tick */

/* Pattern selection (R7, R20): makes `pat` the edited pattern. Pattern mode playing: queues it (selecting the
 * playing pattern again cancels the queue); stopped in pattern mode: it is the current pattern at once (S8);
 * song mode: only the edited pattern changes (S27). */
int engine_select_pattern(engine_t *e, int pat);

/* Note ledger */
void engine_release_all(engine_t *e);               /* note-off for every sounding note */
void engine_release_part(engine_t *e, int part);    /* note-offs for one part (synth slot change / drum kit change) */
/* Forgetting notes (no note-offs). On OP1_EV_NOTES_RESET (only) the glue calls route_request_notes_reset() (route.h);
 * a mode switch needs no glue call because route_tick sees the mode word, and nothing is posted on OP1_EV_MODE
 * (screen changes). The routing layer forgets its OP-1 notes per handle, the engine keeps their
 * ledger entries and later emits their note-offs with stale handles, which the routing layer ignores; MIDI notes of
 * either part keep sounding until their own note-off. So engine_ledger_count_part() also counts such forgotten OP-1
 * notes. engine_ledger_forget_part() and engine_ledger_clear() are not for that event; clear is only for a full
 * engine reset after the notes were released. */
void engine_ledger_clear(engine_t *e);
void engine_ledger_forget_part(engine_t *e, int part);
int engine_ledger_count(const engine_t *e);
int engine_ledger_count_part(const engine_t *e, int part);

/* Edits that affect playback. Use these instead of the model_* calls while the engine may run. */
int engine_paste(engine_t *e, const model_pattern_t *clip, int dst);   /* playing pattern: release its notes at once */
int engine_clear_pattern(engine_t *e, int pat);                        /* same */
int engine_song_add(engine_t *e, int pat, int repeats);
int engine_song_insert(engine_t *e, int pos, int pat, int repeats);
int engine_song_delete(engine_t *e, int pos);
int engine_song_duplicate(engine_t *e, int pos);
int engine_song_move(engine_t *e, int from, int to);

/* Live recording: the next time `step` of `part` plays, skip `key` once (the player already heard it, S6). Skips are
 * dropped on a pattern or row change, a stop and a paste or clear of the playing pattern. ENGINE_ERR_ARG when the list
 * (16 entries) is full or an argument is out of range. */
int engine_skip_once(engine_t *e, int part, int step, int key);

/* State */
int engine_playing(const engine_t *e);
uint32_t engine_now(const engine_t *e);
int engine_play_pattern(const engine_t *e);
int engine_current_pattern(const engine_t *e);
int engine_edit_pattern(const engine_t *e);
int engine_queued(const engine_t *e);
int engine_row(const engine_t *e);          /* song mode: playing row; stopped: the start row */
int engine_repeat(const engine_t *e);       /* song mode: repeat of the playing row, 0-based */
int engine_part_step(const engine_t *e, int part);        /* step that played last, 0-based */
uint32_t engine_part_phase(const engine_t *e, int part);  /* ticks since that step started */
#endif
