/* Pattern model: 8 banks x 16 patterns, each with a synth part and a drum part, and one song of up to 64 rows.
 * Pure C (freestanding, integer only, no libc). The whole project lives in one caller-provided struct with a packed
 * bit layout; an all-zero struct is a valid empty project (every part 16 steps at 1/16, chance 100, no notes, empty
 * song, loop off, MIDI channel 1 for the synth part and 10 for the drum part), so a cleared declared buffer needs
 * no further init.
 * Threading: model_* edits run on the audio thread, as engine_tick() does (see engine.h); the main loop posts edits.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef ARRANGER_MODEL_H
#define ARRANGER_MODEL_H
#include <stddef.h>
#include <stdint.h>

#define MODEL_BANKS            8
#define MODEL_PATTERNS_PER_BANK 16
#define MODEL_PATTERNS         (MODEL_BANKS * MODEL_PATTERNS_PER_BANK)   /* pattern id = bank * 16 + number */
#define MODEL_MAX_STEPS        64
#define MODEL_DEFAULT_STEPS    16
#define MODEL_NOTES            4      /* notes per synth step */
#define MODEL_PADS             24     /* drum pads */
#define MODEL_MAX_ROWS         64
#define MODEL_MAX_REPEATS      16
#define MODEL_MAX_NOTE_LEN     64     /* synth note length in steps */
#define MODEL_OFFSET_MIN       (-24)  /* drum pitch offset, semitones */
#define MODEL_OFFSET_MAX       24
#define MODEL_DEFAULT_VEL      100
#define MODEL_DEFAULT_CHANCE   100
#define MODEL_TICKS_PER_BEAT   96

enum { MODEL_PART_SYNTH = 0, MODEL_PART_DRUM = 1, MODEL_PARTS = 2 };

/* Step resolution. 0 is the default (1/16) so that a zeroed part is the default part. */
enum { MODEL_RES_16 = 0, MODEL_RES_32 = 1, MODEL_RES_8 = 2, MODEL_RES_16T = 3, MODEL_RES_COUNT = 4 };

/* Return codes */
#define MODEL_OK        0
#define MODEL_CLAMPED   1     /* drum offset was outside -24..+24 and was clamped */
#define MODEL_ERR      (-1)   /* bad argument or full; nothing changed */

/* Packed storage. Synth step (87 of 88 bits): 4 notes x {pitch 7, velocity 7 (0 = empty slot), length-1 6} in
 * insertion order (slot 0 is the oldest), then 100-chance in 7 bits. Drum step (319 of 320 bits): 24 pads x
 * {velocity 7 (0 = no hit), offset 6 (two's complement)}, then 100-chance in 7 bits. Part header byte:
 * ((length-1) ^ 15) in bits 0-5, resolution in bits 6-7. */
#define MODEL_SYNTH_STEP_BYTES 11
#define MODEL_DRUM_STEP_BYTES  40

typedef struct {
    uint8_t hdr[MODEL_PARTS];
    uint8_t synth[MODEL_MAX_STEPS][MODEL_SYNTH_STEP_BYTES];
    uint8_t drum[MODEL_MAX_STEPS][MODEL_DRUM_STEP_BYTES];
} model_pattern_t;

typedef struct {
    uint8_t row[MODEL_MAX_ROWS][2];   /* [0] pattern id 0..127, [1] repeats-1 0..15 */
    uint8_t count;                    /* 0..64 */
    uint8_t loop;                     /* 0 = stop after the last row (default), 1 = go to row 1 */
} model_song_t;

/* MIDI channel of each part: 1..16, or MODEL_MIDI_OFF. Stored as (channel XOR default), so the all-zero project
 * has the defaults: channel 1 for the synth part, channel 10 for the drum part. */
#define MODEL_MIDI_OFF          0
#define MODEL_MIDI_SYNTH_DEFAULT 1
#define MODEL_MIDI_DRUM_DEFAULT  10

typedef struct {
    model_pattern_t pat[MODEL_PATTERNS];
    model_song_t song;
    uint8_t midi[MODEL_PARTS];        /* channel ^ default, see above */
} model_project_t;

/* The layout is the in-memory and (inside P4's versioned envelope) the on-flash format; the struct itself has no
 * version field. All members are bytes, so the struct needs no alignment. */
_Static_assert(sizeof(model_pattern_t) == 3266, "model_pattern_t layout changed");
_Static_assert(offsetof(model_project_t, song) == MODEL_PATTERNS * 3266, "model_project_t.song moved");
_Static_assert(offsetof(model_project_t, midi) == MODEL_PATTERNS * 3266 + 130, "model_project_t.midi moved");
_Static_assert(sizeof(model_project_t) == 418180, "model_project_t layout changed");

/* Unpacked views (small, on the stack) */
typedef struct { uint8_t pitch, vel, len; } model_note_t;            /* vel 1..127, len 1..64 steps */
typedef struct {
    model_note_t note[MODEL_NOTES];   /* note[0..count-1], oldest first */
    uint8_t count;                    /* 0..4 */
    uint8_t chance;                   /* 1..100 */
} model_synth_step_t;
typedef struct {
    uint8_t vel[MODEL_PADS];          /* 0 = no hit, else 1..127 */
    int8_t offset[MODEL_PADS];        /* -24..+24 */
    uint8_t chance;                   /* 1..100 */
} model_drum_step_t;

/* Project */
void model_init(model_project_t *m);                        /* empty project (all zero) */
/* Canonicalizes loaded bytes in place (for data read from flash): song count to 0..64, rows naming no pattern dropped,
 * repeats to 1..16, rows past the count zeroed, loop to 0/1, chance to 1..100, drum offsets to -24..+24 (0 without a
 * hit), synth notes packed with repeated pitches dropped, MIDI codes to valid ones (damaged = off), unused bits to 0.
 * Returns 1 when anything changed, else 0. Without it every accessor still reads damaged bytes as valid values. */
int model_validate(model_project_t *m);
int model_pattern_id(int bank, int number);                 /* bank 0..7, number 0..15 -> 0..127, or MODEL_ERR */

/* Parts. A part has 1..64 steps and a resolution; ticks per step at 96 per beat: 1/32 = 12, 1/16 = 24, 1/8 = 48,
 * 1/16 triplet = 16. Edits never touch step data beyond the length, so lengthening a part again restores it. */
int model_part_len(const model_project_t *m, int pat, int part);
int model_part_res(const model_project_t *m, int pat, int part);
int model_part_tps(const model_project_t *m, int pat, int part);          /* ticks per step */
int model_set_part_len(model_project_t *m, int pat, int part, int len);   /* 1..64 */
int model_set_part_res(model_project_t *m, int pat, int part, int res);
int model_res_ticks(int res);
uint32_t model_pattern_ticks(const model_project_t *m, int pat);  /* max over parts of steps x ticks per step */

/* Steps (step 0..63, any step may be edited, also beyond the current length) */
int model_synth_get(const model_project_t *m, int pat, int step, model_synth_step_t *out);
int model_synth_put(model_project_t *m, int pat, int step, const model_synth_step_t *in);  /* clamps the values */
/* Adds a note. The same pitch already in the step is updated in place (no duplicate); a full step drops its
 * oldest note. Returns 0 added, 1 replaced the oldest, 2 updated the same pitch, MODEL_ERR. */
int model_synth_add_note(model_project_t *m, int pat, int step, int pitch, int vel, int len);
int model_synth_set_note_len(model_project_t *m, int pat, int step, int pitch, int len);
int model_synth_remove_note(model_project_t *m, int pat, int step, int pitch);
int model_drum_get(const model_project_t *m, int pat, int step, model_drum_step_t *out);
int model_drum_put(model_project_t *m, int pat, int step, const model_drum_step_t *in);    /* MODEL_CLAMPED if any */
/* Sets a hit (vel 1..127) with its pitch offset; an offset outside -24..+24 is clamped and MODEL_CLAMPED returned. */
int model_drum_set_hit(model_project_t *m, int pat, int step, int pad, int vel, int offset);
int model_drum_clear_hit(model_project_t *m, int pat, int step, int pad);
int model_step_chance(const model_project_t *m, int pat, int part, int step);
int model_set_step_chance(model_project_t *m, int pat, int part, int step, int chance);    /* clamped to 1..100 */
int model_step_clear(model_project_t *m, int pat, int part, int step);    /* no notes/hits, chance 100 */
int model_step_empty(const model_project_t *m, int pat, int part, int step);

/* Patterns. A clipboard is a model_pattern_t that the caller owns. A paste replaces the whole target pattern. */
int model_pattern_copy(const model_project_t *m, int src, model_pattern_t *clip);
int model_pattern_paste(model_project_t *m, const model_pattern_t *clip, int dst);
int model_pattern_clear(model_project_t *m, int pat);
int model_pattern_empty(const model_project_t *m, int pat);   /* 1 when equal to the empty pattern */

/* Song. Row positions are 0-based. Every edit keeps count <= 64 and repeats 1..16, or returns MODEL_ERR. */
int model_song_count(const model_project_t *m);
int model_song_pattern(const model_project_t *m, int row);    /* pattern id, or MODEL_ERR */
int model_song_repeats(const model_project_t *m, int row);    /* 1..16, or MODEL_ERR */
int model_song_add(model_project_t *m, int pat, int repeats);                 /* append */
int model_song_insert(model_project_t *m, int pos, int pat, int repeats);     /* pos 0..count */
int model_song_delete(model_project_t *m, int pos);
int model_song_duplicate(model_project_t *m, int pos);        /* the copy goes to pos + 1 */
int model_song_move(model_project_t *m, int from, int to);    /* the row ends at index `to` */
int model_song_set_row(model_project_t *m, int row, int pat, int repeats);
int model_song_loop(const model_project_t *m);
void model_song_set_loop(model_project_t *m, int on);

/* MIDI channel settings (spec 5c): returns 1..16 or MODEL_MIDI_OFF; set takes 0 (off) or 1..16 */
int model_midi_channel(const model_project_t *m, int part);
int model_set_midi_channel(model_project_t *m, int part, int channel);

/* Tiny freestanding helpers shared by the arranger sources (no libc on the target) */
void model_bytes_copy(void *dst, const void *src, uint32_t n);
void model_bytes_clear(void *dst, uint32_t n);
#endif
