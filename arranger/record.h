/* Step and live recording into the model (R5, R6, R23). Pure C (freestanding, integer only, no division, no locks).
 * Synth pitches are given by the caller (spec 5c: recorded after Scale, before Chord); they are stored and later played
 * unchanged. Drum hits store the pad with pitch offset 0: the drum octave is not recorded, drums follow the current
 * drum octave on playback (spec 5c). The offset field stays for encoder edits (model_drum_set_hit clamps it).
 * Every input carries a source: RECORD_SRC_SELF marks the plugin's own notes, which are never recorded (S35).
 *
 * Threading contract (as engine.h): every record_* call writes the project and runs on the audio thread, the same
 * thread as engine_tick(); key input from another thread is posted and applied at the start of a tick.
 *
 * The recorder does not depend on the engine: the caller fills record_pos_t from the engine state of the target part
 * (engine_play_pattern, engine_part_step, engine_part_phase, engine_now) and, when a result says `ahead`, calls
 * engine_skip_once(). This keeps record.c testable at model level and the dependency one-way (glue -> both).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef ARRANGER_RECORD_H
#define ARRANGER_RECORD_H
#include <stdint.h>
#include "model.h"

enum { RECORD_SRC_INPUT = 0, RECORD_SRC_SELF = 1 };   /* keyboard / USB MIDI; the plugin's own playback */

#define RECORD_HELD        16   /* live synth keys tracked for their length */
#define RECORD_STEP_VEL    MODEL_DEFAULT_VEL

/* Where the target part plays when a live note arrives */
typedef struct {
    uint8_t pat;       /* pattern that plays: engine_play_pattern() */
    uint8_t step;      /* step of the target part that played last, 0-based: engine_part_step() */
    uint16_t phase;    /* ticks since that step started: engine_part_phase() (saturate at 65535) */
    uint32_t now;      /* engine_now() */
} record_pos_t;

typedef struct {
    int8_t step;       /* step written, or -1 */
    uint8_t ahead;     /* 1: the step plays later in this cycle; the caller skips it once (engine_skip_once) so the
                          note sounds once per cycle from the next cycle (S6) */
    uint8_t replaced;  /* a full synth step dropped its oldest note */
} record_result_t;

typedef struct {
    model_project_t *m;
    /* step recording */
    uint8_t pat, part, step;
    uint32_t held[4];      /* keys (synth pitch or drum pad) held since the last advance, one bit per key */
    /* live recording: held synth keys and where they were written */
    struct { uint8_t used, key, pat, step; uint32_t start; } live[RECORD_HELD];
} record_t;

void record_init(record_t *r, model_project_t *m);

/* Step recording (R5, S4): notes go into the selected step with velocity 100 and length 1 (drum hits: velocity 100,
 * offset 0); at most 4 notes, a new note replaces the oldest. A note-on of a key that is already held and a key-off of
 * a key that is not held are ignored. The selection moves to the next step (wrapping at the part length) when the
 * last held key is released. Returns 1 when written / advanced, 0 when ignored, MODEL_ERR. */
int record_step_select(record_t *r, int pat, int part, int step);
int record_step_selected(const record_t *r);
int record_step_note_on(record_t *r, int pitch, int src, record_result_t *res);
int record_step_drum_on(record_t *r, int pad, int src, record_result_t *res);
int record_step_key_off(record_t *r, int key, int src);   /* synth pitch or drum pad */

/* Live recording (R6): a note goes to the nearest step; the last half step of the part goes to step 1 (S6).
 * A synth note is written with length 1 at once; its key-up sets the length to the held time rounded to whole steps,
 * minimum 1, maximum 64. Up to 16 held synth keys are tracked; a 17th held key takes the slot of the key held longest,
 * whose note then keeps its length of 1 step (its key-up changes nothing). */
int record_live_note_on(record_t *r, const record_pos_t *pos, int pitch, int vel, int src, record_result_t *res);
int record_live_note_off(record_t *r, int pitch, int src, uint32_t now);
int record_live_drum_hit(record_t *r, const record_pos_t *pos, int pad, int vel, int src, record_result_t *res);
#endif
