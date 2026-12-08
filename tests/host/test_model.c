/* Host tests for arranger/model.c: packed layout, invariants, copy/paste/clear (S9), song edits (S10).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "model.h"
#include "test_util.h"

static model_project_t proj, snap;

static void test_defaults(void)
{
    model_synth_step_t s;
    model_drum_step_t d;
    int pat, part;
    model_init(&proj);
    for (pat = 0; pat < MODEL_PATTERNS; pat += 37) {
        for (part = 0; part < MODEL_PARTS; part++) {
            CHECK_EQ(model_part_len(&proj, pat, part), 16);
            CHECK_EQ(model_part_res(&proj, pat, part), MODEL_RES_16);
            CHECK_EQ(model_part_tps(&proj, pat, part), 24);
            CHECK_EQ(model_step_chance(&proj, pat, part, 63), 100);
            CHECK_EQ(model_step_empty(&proj, pat, part, 0), 1);
        }
        CHECK_EQ(model_pattern_ticks(&proj, pat), 16 * 24);
        CHECK_EQ(model_pattern_empty(&proj, pat), 1);
    }
    CHECK_EQ(model_synth_get(&proj, 0, 0, &s), MODEL_OK);
    CHECK_EQ(s.count, 0);
    CHECK_EQ(s.chance, 100);
    CHECK_EQ(model_drum_get(&proj, 0, 0, &d), MODEL_OK);
    CHECK_EQ(d.vel[0], 0);
    CHECK_EQ(d.chance, 100);
    CHECK_EQ(model_song_count(&proj), 0);
    CHECK_EQ(model_song_loop(&proj), 0);
    CHECK_EQ(model_midi_channel(&proj, MODEL_PART_SYNTH), 1);    /* all-zero project: synth channel 1 */
    CHECK_EQ(model_midi_channel(&proj, MODEL_PART_DRUM), 10);    /* drum channel 10 */
    CHECK_EQ(model_pattern_id(0, 0), 0);
    CHECK_EQ(model_pattern_id(2, 3), 35);          /* C4 */
    CHECK_EQ(model_pattern_id(7, 15), 127);
    CHECK_EQ(model_pattern_id(8, 0), MODEL_ERR);
    CHECK_EQ(model_pattern_id(0, 16), MODEL_ERR);
    printf("sizeof(model_project_t) = %u bytes (%u.%u KiB), model_pattern_t = %u bytes\n",
           (unsigned)sizeof(model_project_t), (unsigned)(sizeof(model_project_t) / 1024),
           (unsigned)((sizeof(model_project_t) % 1024) * 10 / 1024), (unsigned)sizeof(model_pattern_t));
    CHECK(sizeof(model_project_t) < 512u * 1024u);
}

static void test_parts(void)
{
    int len, res;
    static const int ticks[MODEL_RES_COUNT] = { 24, 12, 48, 16 };
    model_init(&proj);
    for (res = 0; res < MODEL_RES_COUNT; res++) CHECK_EQ(model_res_ticks(res), ticks[res]);
    CHECK_EQ(model_res_ticks(MODEL_RES_32), 12);
    CHECK_EQ(model_res_ticks(MODEL_RES_16T), 16);
    CHECK_EQ(model_res_ticks(MODEL_RES_8), 48);
    CHECK_EQ(model_res_ticks(4), MODEL_ERR);
    for (len = 1; len <= 64; len++) {
        for (res = 0; res < MODEL_RES_COUNT; res++) {
            CHECK_EQ(model_set_part_len(&proj, 5, MODEL_PART_DRUM, len), MODEL_OK);
            CHECK_EQ(model_set_part_res(&proj, 5, MODEL_PART_DRUM, res), MODEL_OK);
            CHECK_EQ(model_part_len(&proj, 5, MODEL_PART_DRUM), len);
            CHECK_EQ(model_part_res(&proj, 5, MODEL_PART_DRUM), res);
            CHECK_EQ(model_part_tps(&proj, 5, MODEL_PART_DRUM), ticks[res]);
        }
    }
    CHECK_EQ(model_part_len(&proj, 5, MODEL_PART_SYNTH), 16);   /* the other part is untouched */
    CHECK_EQ(model_set_part_len(&proj, 5, MODEL_PART_SYNTH, 0), MODEL_ERR);
    CHECK_EQ(model_set_part_len(&proj, 5, MODEL_PART_SYNTH, 65), MODEL_ERR);
    CHECK_EQ(model_set_part_res(&proj, 5, MODEL_PART_SYNTH, 4), MODEL_ERR);
    CHECK_EQ(model_set_part_len(&proj, 128, MODEL_PART_SYNTH, 8), MODEL_ERR);
    CHECK_EQ(model_set_part_len(&proj, 5, 2, 8), MODEL_ERR);

    /* pattern length = max over parts of steps x ticks per step (R2) */
    model_set_part_len(&proj, 7, MODEL_PART_SYNTH, 12);                 /* 12 x 24 = 288 */
    model_set_part_len(&proj, 7, MODEL_PART_DRUM, 16);
    model_set_part_res(&proj, 7, MODEL_PART_DRUM, MODEL_RES_16T);      /* 16 x 16 = 256 */
    CHECK_EQ(model_pattern_ticks(&proj, 7), 288);
    model_set_part_res(&proj, 7, MODEL_PART_DRUM, MODEL_RES_8);        /* 16 x 48 = 768 */
    CHECK_EQ(model_pattern_ticks(&proj, 7), 768);
    model_set_part_len(&proj, 7, MODEL_PART_DRUM, 64);
    CHECK_EQ(model_pattern_ticks(&proj, 7), 64 * 48);
    model_set_part_len(&proj, 7, MODEL_PART_DRUM, 1);
    model_set_part_res(&proj, 7, MODEL_PART_DRUM, MODEL_RES_32);
    model_set_part_len(&proj, 7, MODEL_PART_SYNTH, 1);
    model_set_part_res(&proj, 7, MODEL_PART_SYNTH, MODEL_RES_32);
    CHECK_EQ(model_pattern_ticks(&proj, 7), 12);
}

static void test_synth_steps(void)
{
    model_synth_step_t s;
    int i, step;
    model_init(&proj);
    /* field round trip at the extremes, every step, no bleed between neighbours */
    for (step = 0; step < 64; step++) {
        s.count = 4;
        for (i = 0; i < 4; i++) {
            s.note[i].pitch = (uint8_t)((step * 4 + i * 31) & 127);
            s.note[i].vel = (uint8_t)(1 + ((step + i * 50) % 127));
            s.note[i].len = (uint8_t)(1 + ((step * 3 + i) & 63));
        }
        s.chance = (uint8_t)(1 + (step % 100));
        CHECK_EQ(model_synth_put(&proj, 9, step, &s), MODEL_OK);
    }
    for (step = 0; step < 64; step++) {
        CHECK_EQ(model_synth_get(&proj, 9, step, &s), MODEL_OK);
        CHECK_EQ(s.count, 4);
        for (i = 0; i < 4; i++) {
            CHECK_EQ(s.note[i].pitch, (step * 4 + i * 31) & 127);
            CHECK_EQ(s.note[i].vel, 1 + ((step + i * 50) % 127));
            CHECK_EQ(s.note[i].len, 1 + ((step * 3 + i) & 63));
        }
        CHECK_EQ(s.chance, 1 + (step % 100));
    }
    CHECK_EQ(model_pattern_empty(&proj, 8), 1);
    CHECK_EQ(model_pattern_empty(&proj, 10), 1);
    CHECK_EQ(model_part_len(&proj, 9, MODEL_PART_SYNTH), 16);   /* step data does not touch the header */

    /* extremes */
    model_step_clear(&proj, 9, MODEL_PART_SYNTH, 0);
    CHECK_EQ(model_synth_add_note(&proj, 9, 0, 0, 1, 1), 0);
    CHECK_EQ(model_synth_add_note(&proj, 9, 0, 127, 127, 64), 0);
    model_synth_get(&proj, 9, 0, &s);
    CHECK_EQ(s.count, 2);
    CHECK_EQ(s.note[0].pitch, 0); CHECK_EQ(s.note[0].vel, 1); CHECK_EQ(s.note[0].len, 1);
    CHECK_EQ(s.note[1].pitch, 127); CHECK_EQ(s.note[1].vel, 127); CHECK_EQ(s.note[1].len, 64);
    CHECK_EQ(s.chance, 100);
    CHECK_EQ(model_synth_add_note(&proj, 9, 0, 128, 100, 1), MODEL_ERR);
    CHECK_EQ(model_synth_add_note(&proj, 9, 0, 60, 0, 1), MODEL_ERR);
    CHECK_EQ(model_synth_add_note(&proj, 9, 0, 60, 128, 1), MODEL_ERR);
    CHECK_EQ(model_synth_add_note(&proj, 9, 0, 60, 100, 0), MODEL_ERR);
    CHECK_EQ(model_synth_add_note(&proj, 9, 0, 60, 100, 65), MODEL_ERR);
    CHECK_EQ(model_synth_add_note(&proj, 9, 64, 60, 100, 1), MODEL_ERR);

    /* 4-note limit: the 5th note replaces the oldest; the same pitch updates in place */
    model_step_clear(&proj, 9, MODEL_PART_SYNTH, 1);
    CHECK_EQ(model_synth_add_note(&proj, 9, 1, 60, 100, 1), 0);
    CHECK_EQ(model_synth_add_note(&proj, 9, 1, 64, 100, 1), 0);
    CHECK_EQ(model_synth_add_note(&proj, 9, 1, 67, 100, 1), 0);
    CHECK_EQ(model_synth_add_note(&proj, 9, 1, 71, 100, 1), 0);
    CHECK_EQ(model_synth_add_note(&proj, 9, 1, 74, 90, 2), 1);
    model_synth_get(&proj, 9, 1, &s);
    CHECK_EQ(s.count, 4);
    CHECK_EQ(s.note[0].pitch, 64); CHECK_EQ(s.note[1].pitch, 67); CHECK_EQ(s.note[2].pitch, 71);
    CHECK_EQ(s.note[3].pitch, 74); CHECK_EQ(s.note[3].vel, 90); CHECK_EQ(s.note[3].len, 2);
    CHECK_EQ(model_synth_add_note(&proj, 9, 1, 67, 50, 3), 2);
    model_synth_get(&proj, 9, 1, &s);
    CHECK_EQ(s.count, 4);
    CHECK_EQ(s.note[1].pitch, 67); CHECK_EQ(s.note[1].vel, 50); CHECK_EQ(s.note[1].len, 3);
    CHECK_EQ(model_synth_set_note_len(&proj, 9, 1, 71, 9), MODEL_OK);
    CHECK_EQ(model_synth_set_note_len(&proj, 9, 1, 72, 9), MODEL_ERR);
    CHECK_EQ(model_synth_remove_note(&proj, 9, 1, 64), MODEL_OK);
    model_synth_get(&proj, 9, 1, &s);
    CHECK_EQ(s.count, 3);
    CHECK_EQ(s.note[0].pitch, 67); CHECK_EQ(s.note[1].pitch, 71); CHECK_EQ(s.note[1].len, 9);
    CHECK_EQ(s.note[2].pitch, 74);
    CHECK_EQ(model_synth_remove_note(&proj, 9, 1, 64), MODEL_ERR);

    /* chance clamps to 1..100 */
    CHECK_EQ(model_set_step_chance(&proj, 9, MODEL_PART_SYNTH, 1, 0), MODEL_OK);
    CHECK_EQ(model_step_chance(&proj, 9, MODEL_PART_SYNTH, 1), 1);
    CHECK_EQ(model_set_step_chance(&proj, 9, MODEL_PART_SYNTH, 1, 150), MODEL_OK);
    CHECK_EQ(model_step_chance(&proj, 9, MODEL_PART_SYNTH, 1), 100);
    CHECK_EQ(model_set_step_chance(&proj, 9, MODEL_PART_SYNTH, 1, 50), MODEL_OK);
    model_synth_get(&proj, 9, 1, &s);
    CHECK_EQ(s.chance, 50);
    CHECK_EQ(s.count, 3);
    CHECK_EQ(model_step_empty(&proj, 9, MODEL_PART_SYNTH, 1), 0);
    CHECK_EQ(model_step_clear(&proj, 9, MODEL_PART_SYNTH, 1), MODEL_OK);
    CHECK_EQ(model_step_empty(&proj, 9, MODEL_PART_SYNTH, 1), 1);
    CHECK_EQ(model_step_chance(&proj, 9, MODEL_PART_SYNTH, 1), 100);
}

static void test_drum_steps(void)
{
    model_drum_step_t d;
    int pad, step;
    model_init(&proj);
    /* every pad of every step, with every offset in range */
    for (step = 0; step < 64; step++) {
        for (pad = 0; pad < MODEL_PADS; pad++) {
            int vel = 1 + ((step * 24 + pad) % 127), off = ((step + pad * 7) % 49) - 24;
            CHECK_EQ(model_drum_set_hit(&proj, 3, step, pad, vel, off), MODEL_OK);
        }
        model_set_step_chance(&proj, 3, MODEL_PART_DRUM, step, 100 - step);
    }
    for (step = 0; step < 64; step++) {
        CHECK_EQ(model_drum_get(&proj, 3, step, &d), MODEL_OK);
        for (pad = 0; pad < MODEL_PADS; pad++) {
            CHECK_EQ(d.vel[pad], 1 + ((step * 24 + pad) % 127));
            CHECK_EQ(d.offset[pad], ((step + pad * 7) % 49) - 24);
        }
        CHECK_EQ(d.chance, 100 - step);
    }
    CHECK_EQ(model_pattern_empty(&proj, 2), 1);
    CHECK_EQ(model_pattern_empty(&proj, 4), 1);
    CHECK_EQ(model_part_len(&proj, 3, MODEL_PART_DRUM), 16);

    /* offset clamp reported (review note 2) */
    CHECK_EQ(model_drum_set_hit(&proj, 0, 0, 2, 100, 36), MODEL_CLAMPED);
    model_drum_get(&proj, 0, 0, &d);
    CHECK_EQ(d.vel[2], 100);
    CHECK_EQ(d.offset[2], 24);
    CHECK_EQ(model_drum_set_hit(&proj, 0, 0, 2, 100, -25), MODEL_CLAMPED);
    model_drum_get(&proj, 0, 0, &d);
    CHECK_EQ(d.offset[2], -24);
    CHECK_EQ(model_drum_set_hit(&proj, 0, 0, 2, 100, -24), MODEL_OK);
    CHECK_EQ(model_drum_set_hit(&proj, 0, 0, 2, 100, 24), MODEL_OK);
    CHECK_EQ(model_drum_set_hit(&proj, 0, 0, 24, 100, 0), MODEL_ERR);
    CHECK_EQ(model_drum_set_hit(&proj, 0, 0, 2, 0, 0), MODEL_ERR);
    CHECK_EQ(model_drum_set_hit(&proj, 0, 0, 2, 128, 0), MODEL_ERR);
    CHECK_EQ(model_step_empty(&proj, 0, MODEL_PART_DRUM, 0), 0);
    CHECK_EQ(model_drum_clear_hit(&proj, 0, 0, 2), MODEL_OK);
    CHECK_EQ(model_step_empty(&proj, 0, MODEL_PART_DRUM, 0), 1);
    CHECK_EQ(model_pattern_empty(&proj, 0), 1);   /* a cleared hit leaves no trace */

    /* put() reports a clamp too */
    model_drum_get(&proj, 0, 1, &d);
    d.vel[23] = 10; d.offset[23] = 40;
    CHECK_EQ(model_drum_put(&proj, 0, 1, &d), MODEL_CLAMPED);
    model_drum_get(&proj, 0, 1, &d);
    CHECK_EQ(d.vel[23], 10); CHECK_EQ(d.offset[23], 24);
}

/* S9: copy A1, paste over an empty B1: same parts, lengths, resolutions and steps; A1 unchanged */
static void test_s9_copy_paste(void)
{
    static model_pattern_t clip;
    model_synth_step_t s;
    model_drum_step_t d;
    const int a1 = model_pattern_id(0, 0), b1 = model_pattern_id(1, 0);
    model_init(&proj);
    model_set_part_len(&proj, a1, MODEL_PART_SYNTH, 12);
    model_set_part_res(&proj, a1, MODEL_PART_SYNTH, MODEL_RES_16T);
    model_set_part_len(&proj, a1, MODEL_PART_DRUM, 32);
    model_set_part_res(&proj, a1, MODEL_PART_DRUM, MODEL_RES_32);
    model_synth_add_note(&proj, a1, 0, 60, 100, 2);
    model_synth_add_note(&proj, a1, 0, 64, 90, 1);
    model_synth_add_note(&proj, a1, 11, 72, 80, 8);
    model_set_step_chance(&proj, a1, MODEL_PART_SYNTH, 11, 40);
    model_drum_set_hit(&proj, a1, 31, 23, 127, -12);
    model_drum_set_hit(&proj, a1, 0, 0, 100, 0);
    CHECK_EQ(model_pattern_empty(&proj, b1), 1);
    model_bytes_copy(&snap, &proj, sizeof(proj));

    CHECK_EQ(model_pattern_copy(&proj, a1, &clip), MODEL_OK);
    CHECK_EQ(model_pattern_paste(&proj, &clip, b1), MODEL_OK);
    CHECK(memcmp(&proj.pat[b1], &proj.pat[a1], sizeof(model_pattern_t)) == 0);
    CHECK(memcmp(&proj.pat[a1], &snap.pat[a1], sizeof(model_pattern_t)) == 0);
    CHECK_EQ(model_part_len(&proj, b1, MODEL_PART_SYNTH), 12);
    CHECK_EQ(model_part_res(&proj, b1, MODEL_PART_SYNTH), MODEL_RES_16T);
    CHECK_EQ(model_part_len(&proj, b1, MODEL_PART_DRUM), 32);
    CHECK_EQ(model_part_res(&proj, b1, MODEL_PART_DRUM), MODEL_RES_32);
    model_synth_get(&proj, b1, 0, &s);
    CHECK_EQ(s.count, 2); CHECK_EQ(s.note[0].pitch, 60); CHECK_EQ(s.note[0].len, 2); CHECK_EQ(s.note[1].vel, 90);
    model_synth_get(&proj, b1, 11, &s);
    CHECK_EQ(s.note[0].pitch, 72); CHECK_EQ(s.note[0].len, 8); CHECK_EQ(s.chance, 40);
    model_drum_get(&proj, b1, 31, &d);
    CHECK_EQ(d.vel[23], 127); CHECK_EQ(d.offset[23], -12);
    /* nothing else changed */
    CHECK(memcmp(&proj.pat[0], &snap.pat[0], sizeof(model_pattern_t) * (size_t)b1) == 0);
    CHECK(memcmp(&proj.pat[b1 + 1], &snap.pat[b1 + 1], sizeof(model_pattern_t) * (size_t)(MODEL_PATTERNS - b1 - 1)) == 0);
    /* the clipboard is a snapshot: a later edit of A1 does not change a second paste */
    model_synth_add_note(&proj, a1, 5, 50, 100, 1);
    model_pattern_paste(&proj, &clip, b1 + 1);
    CHECK(memcmp(&proj.pat[b1 + 1], &snap.pat[a1], sizeof(model_pattern_t)) == 0);

    /* paste replaces the whole target pattern */
    model_synth_add_note(&proj, 40, 3, 99, 99, 1);
    model_set_part_len(&proj, 40, MODEL_PART_DRUM, 3);
    model_pattern_paste(&proj, &clip, 40);
    CHECK(memcmp(&proj.pat[40], &snap.pat[a1], sizeof(model_pattern_t)) == 0);

    /* clear */
    CHECK_EQ(model_pattern_clear(&proj, b1), MODEL_OK);
    CHECK_EQ(model_pattern_empty(&proj, b1), 1);
    CHECK_EQ(model_part_len(&proj, b1, MODEL_PART_DRUM), 16);
    CHECK_EQ(model_part_res(&proj, b1, MODEL_PART_DRUM), MODEL_RES_16);
    CHECK_EQ(model_pattern_copy(&proj, 128, &clip), MODEL_ERR);
    CHECK_EQ(model_pattern_paste(&proj, &clip, -1), MODEL_ERR);
    CHECK_EQ(model_pattern_clear(&proj, 128), MODEL_ERR);
}

/* MIDI channel per part (spec 5c): 1..16 or off, round trip, defaults from zero bytes */
static void test_midi_channels(void)
{
    int part, ch;
    model_init(&proj);
    for (part = 0; part < MODEL_PARTS; part++) {
        for (ch = 0; ch <= 16; ch++) {
            CHECK_EQ(model_set_midi_channel(&proj, part, ch), MODEL_OK);
            CHECK_EQ(model_midi_channel(&proj, part), ch);
        }
        CHECK_EQ(model_set_midi_channel(&proj, part, 17), MODEL_ERR);
        CHECK_EQ(model_set_midi_channel(&proj, part, -1), MODEL_ERR);
        CHECK_EQ(model_midi_channel(&proj, part), 16);
    }
    model_set_midi_channel(&proj, MODEL_PART_SYNTH, MODEL_MIDI_OFF);
    model_set_midi_channel(&proj, MODEL_PART_DRUM, 3);
    CHECK_EQ(model_midi_channel(&proj, MODEL_PART_SYNTH), MODEL_MIDI_OFF);
    CHECK_EQ(model_midi_channel(&proj, MODEL_PART_DRUM), 3);
    CHECK_EQ(model_set_midi_channel(&proj, 2, 1), MODEL_ERR);
    CHECK_EQ(model_midi_channel(&proj, 2), MODEL_ERR);
    /* the defaults are stored as zero bytes; a damaged byte reads as off */
    model_set_midi_channel(&proj, MODEL_PART_SYNTH, 1);
    model_set_midi_channel(&proj, MODEL_PART_DRUM, 10);
    CHECK_EQ(proj.midi[0], 0);
    CHECK_EQ(proj.midi[1], 0);
    proj.midi[1] = 0xFF;
    CHECK_EQ(model_midi_channel(&proj, MODEL_PART_DRUM), MODEL_MIDI_OFF);
    /* pattern edits do not touch the settings */
    model_set_midi_channel(&proj, MODEL_PART_DRUM, 7);
    model_pattern_clear(&proj, 127);
    model_song_add(&proj, 0, 1);
    CHECK_EQ(model_midi_channel(&proj, MODEL_PART_DRUM), 7);
    CHECK_EQ(model_midi_channel(&proj, MODEL_PART_SYNTH), 1);
}

static int row_is(int row, int pat, int rep) { return model_song_pattern(&proj, row) == pat && model_song_repeats(&proj, row) == rep; }

/* S10 and the song invariants (R9) */
static void test_song(void)
{
    const int a1 = 0, a2 = 1, b1 = 16, c1 = 32;
    int i;
    model_init(&proj);
    /* S10: A1 x4, A2 x2; move row 2 above row 1 -> A2 x2, A1 x4 */
    CHECK_EQ(model_song_add(&proj, a1, 4), MODEL_OK);
    CHECK_EQ(model_song_add(&proj, a2, 2), MODEL_OK);
    CHECK_EQ(model_song_move(&proj, 1, 0), MODEL_OK);
    CHECK_EQ(model_song_count(&proj), 2);
    CHECK(row_is(0, a2, 2));
    CHECK(row_is(1, a1, 4));

    /* insert, duplicate, delete, move forward and back */
    CHECK_EQ(model_song_insert(&proj, 1, b1, 1), MODEL_OK);       /* A2 B1 A1 */
    CHECK(row_is(0, a2, 2)); CHECK(row_is(1, b1, 1)); CHECK(row_is(2, a1, 4));
    CHECK_EQ(model_song_duplicate(&proj, 1), MODEL_OK);           /* A2 B1 B1 A1 */
    CHECK_EQ(model_song_count(&proj), 4);
    CHECK(row_is(2, b1, 1)); CHECK(row_is(3, a1, 4));
    CHECK_EQ(model_song_set_row(&proj, 2, c1, 16), MODEL_OK);     /* A2 B1 C1x16 A1 */
    CHECK_EQ(model_song_move(&proj, 0, 3), MODEL_OK);             /* B1 C1 A1 A2 */
    CHECK(row_is(0, b1, 1)); CHECK(row_is(1, c1, 16)); CHECK(row_is(2, a1, 4)); CHECK(row_is(3, a2, 2));
    CHECK_EQ(model_song_move(&proj, 3, 1), MODEL_OK);             /* B1 A2 C1 A1 */
    CHECK(row_is(0, b1, 1)); CHECK(row_is(1, a2, 2)); CHECK(row_is(2, c1, 16)); CHECK(row_is(3, a1, 4));
    CHECK_EQ(model_song_move(&proj, 2, 2), MODEL_OK);
    CHECK(row_is(2, c1, 16));
    CHECK_EQ(model_song_delete(&proj, 0), MODEL_OK);              /* A2 C1 A1 */
    CHECK_EQ(model_song_count(&proj), 3);
    CHECK(row_is(0, a2, 2)); CHECK(row_is(1, c1, 16)); CHECK(row_is(2, a1, 4));
    CHECK_EQ(model_song_delete(&proj, 2), MODEL_OK);              /* A2 C1 */
    CHECK_EQ(model_song_pattern(&proj, 2), MODEL_ERR);
    CHECK_EQ(model_song_repeats(&proj, 2), MODEL_ERR);

    /* invalid edits change nothing */
    CHECK_EQ(model_song_add(&proj, a1, 0), MODEL_ERR);
    CHECK_EQ(model_song_add(&proj, a1, 17), MODEL_ERR);
    CHECK_EQ(model_song_add(&proj, 128, 1), MODEL_ERR);
    CHECK_EQ(model_song_insert(&proj, 3, a1, 1), MODEL_ERR);
    CHECK_EQ(model_song_insert(&proj, -1, a1, 1), MODEL_ERR);
    CHECK_EQ(model_song_delete(&proj, 2), MODEL_ERR);
    CHECK_EQ(model_song_duplicate(&proj, 2), MODEL_ERR);
    CHECK_EQ(model_song_move(&proj, 0, 2), MODEL_ERR);
    CHECK_EQ(model_song_move(&proj, 2, 0), MODEL_ERR);
    CHECK_EQ(model_song_set_row(&proj, 0, a1, 0), MODEL_ERR);
    CHECK_EQ(model_song_set_row(&proj, 2, a1, 1), MODEL_ERR);
    CHECK_EQ(model_song_count(&proj), 2);
    CHECK(row_is(0, a2, 2)); CHECK(row_is(1, c1, 16));

    /* at most 64 rows */
    for (i = 2; i < 64; i++) CHECK_EQ(model_song_add(&proj, i, 1 + (i & 15)), MODEL_OK);
    CHECK_EQ(model_song_count(&proj), 64);
    CHECK_EQ(model_song_add(&proj, a1, 1), MODEL_ERR);
    CHECK_EQ(model_song_insert(&proj, 0, a1, 1), MODEL_ERR);
    CHECK_EQ(model_song_duplicate(&proj, 5), MODEL_ERR);
    CHECK_EQ(model_song_count(&proj), 64);
    CHECK(row_is(63, 63, 1 + (63 & 15)));
    CHECK_EQ(model_song_move(&proj, 63, 0), MODEL_OK);
    CHECK(row_is(0, 63, 16)); CHECK(row_is(1, a2, 2)); CHECK(row_is(63, 62, 1 + (62 & 15)));
    while (model_song_count(&proj)) CHECK_EQ(model_song_delete(&proj, 0), MODEL_OK);
    CHECK_EQ(model_song_delete(&proj, 0), MODEL_ERR);

    /* loop flag */
    model_song_set_loop(&proj, 5);
    CHECK_EQ(model_song_loop(&proj), 1);
    model_song_set_loop(&proj, 0);
    CHECK_EQ(model_song_loop(&proj), 0);
}

/* a shorter part keeps its step data; lengthening it again brings it back */
static void test_length_keeps_data(void)
{
    model_synth_step_t s;
    model_init(&proj);
    model_set_part_len(&proj, 0, MODEL_PART_SYNTH, 64);
    model_synth_add_note(&proj, 0, 40, 61, 100, 1);
    model_set_part_len(&proj, 0, MODEL_PART_SYNTH, 8);
    model_set_part_len(&proj, 0, MODEL_PART_SYNTH, 64);
    model_synth_get(&proj, 0, 40, &s);
    CHECK_EQ(s.count, 1);
    CHECK_EQ(s.note[0].pitch, 61);
}

/* raw bit writer for corrupting the packed layout (model.h documents it) */
static void setbits(uint8_t *b, unsigned pos, unsigned n, unsigned val)
{
    unsigned i;
    for (i = 0; i < n; i++) {
        unsigned q = pos + i;
        b[q >> 3] = (uint8_t)((b[q >> 3] & ~(1u << (q & 7))) | (((val >> i) & 1u) << (q & 7)));
    }
}

/* F1: model_validate canonicalizes every damaged field and reports it; a valid project is left as it is */
static void test_validate(void)
{
    static model_project_t want;
    model_synth_step_t s;
    model_drum_step_t d;
    int i;
    model_init(&proj);
    CHECK_EQ(model_validate(&proj), 0);
    /* a valid, busy project does not change */
    for (i = 0; i < 64; i++) {
        model_synth_add_note(&proj, i, i, i, 1 + i, 1 + i);
        model_drum_set_hit(&proj, i, 63 - i, i % 24, 127, (i % 49) - 24);
        model_set_step_chance(&proj, i, MODEL_PART_DRUM, i, 1 + i);
        model_set_part_len(&proj, i, MODEL_PART_SYNTH, 1 + i);
        model_set_part_res(&proj, i, MODEL_PART_DRUM, i & 3);
        model_song_add(&proj, 127 - i, 1 + (i & 15));
    }
    model_song_set_loop(&proj, 1);
    model_set_midi_channel(&proj, MODEL_PART_SYNTH, 16);
    model_set_midi_channel(&proj, MODEL_PART_DRUM, MODEL_MIDI_OFF);
    model_bytes_copy(&snap, &proj, sizeof(proj));
    CHECK_EQ(model_validate(&proj), 0);
    CHECK(memcmp(&snap, &proj, sizeof(proj)) == 0);

    /* synth step: chance field 127 and the unused top bit (byte 10) */
    model_init(&proj);
    model_synth_add_note(&proj, 0, 0, 60, 100, 2);
    proj.pat[0].synth[0][10] = 0xFF;
    /* synth step: slot 0 empty but slot 1 used, plus junk pitch/length bits in the empty slots */
    model_synth_add_note(&proj, 0, 1, 60, 100, 1);
    model_synth_add_note(&proj, 0, 1, 64, 90, 3);
    setbits(proj.pat[0].synth[1], 7, 7, 0);          /* slot 0 velocity 0 (its pitch bits stay 60) */
    setbits(proj.pat[0].synth[1], 60 + 0, 7, 99);    /* slot 3 pitch junk */
    /* synth step: the same pitch twice */
    model_synth_add_note(&proj, 0, 2, 60, 100, 1);
    model_synth_add_note(&proj, 0, 2, 64, 100, 1);
    setbits(proj.pat[0].synth[2], 20, 7, 60);        /* slot 1 pitch 64 -> 60 */
    /* drum step: offset +30, offset bits without a hit, chance 120, the unused top bit */
    model_drum_set_hit(&proj, 1, 0, 0, 100, 0);
    setbits(proj.pat[1].drum[0], 7, 6, 30);
    setbits(proj.pat[1].drum[0], 13 + 7, 6, 5);
    proj.pat[1].drum[0][39] = (uint8_t)(0x80 | 120);
    /* song and settings */
    proj.song.count = 70;
    for (i = 0; i < MODEL_MAX_ROWS; i++) { proj.song.row[i][0] = (uint8_t)i; proj.song.row[i][1] = 0; }
    proj.song.row[1][0] = 200;                       /* names no pattern: dropped */
    proj.song.row[2][1] = 40;                        /* repeats past 16 */
    proj.song.loop = 7;
    proj.midi[0] = 0xFF;
    proj.midi[1] = 0x55;

    /* the accessors read the damaged bytes as valid values even before validate */
    CHECK_EQ(model_step_chance(&proj, 0, MODEL_PART_SYNTH, 0), 1);
    model_synth_get(&proj, 0, 1, &s);
    CHECK_EQ(s.count, 1); CHECK_EQ(s.note[0].pitch, 64);
    model_synth_get(&proj, 0, 2, &s);
    CHECK_EQ(s.count, 1); CHECK_EQ(s.note[0].pitch, 60);
    model_drum_get(&proj, 1, 0, &d);
    CHECK_EQ(d.offset[0], 24); CHECK_EQ(d.offset[1], 0); CHECK_EQ(d.chance, 1);
    CHECK_EQ(model_song_count(&proj), 64);
    CHECK_EQ(model_song_pattern(&proj, 1), MODEL_ERR);
    CHECK_EQ(model_song_repeats(&proj, 2), 16);
    CHECK_EQ(model_song_loop(&proj), 1);
    CHECK_EQ(model_midi_channel(&proj, MODEL_PART_SYNTH), MODEL_MIDI_OFF);
    CHECK_EQ(model_midi_channel(&proj, MODEL_PART_DRUM), MODEL_MIDI_OFF);

    CHECK_EQ(model_validate(&proj), 1);
    CHECK_EQ(model_validate(&proj), 0);
    /* canonical bytes = what the edit calls would have written */
    model_init(&want);
    model_synth_add_note(&want, 0, 0, 60, 100, 2);
    model_set_step_chance(&want, 0, MODEL_PART_SYNTH, 0, 1);
    model_synth_add_note(&want, 0, 1, 64, 90, 3);
    model_synth_add_note(&want, 0, 2, 60, 100, 1);
    model_drum_set_hit(&want, 1, 0, 0, 100, 24);
    model_set_step_chance(&want, 1, MODEL_PART_DRUM, 0, 1);
    for (i = 0; i < 64; i++) if (i != 1) model_song_add(&want, i, i == 2 ? 16 : 1);
    model_song_set_loop(&want, 1);
    model_set_midi_channel(&want, MODEL_PART_SYNTH, MODEL_MIDI_OFF);
    model_set_midi_channel(&want, MODEL_PART_DRUM, MODEL_MIDI_OFF);
    CHECK(memcmp(&want.pat[0], &proj.pat[0], sizeof(model_pattern_t)) == 0);
    CHECK(memcmp(&want.pat[1], &proj.pat[1], sizeof(model_pattern_t)) == 0);
    CHECK(memcmp(&want.song, &proj.song, sizeof(model_song_t)) == 0);
    CHECK(memcmp(want.midi, proj.midi, sizeof(want.midi)) == 0);
    CHECK(memcmp(&want, &proj, sizeof(proj)) == 0);
    CHECK_EQ(model_song_count(&proj), 63);
    CHECK_EQ(model_song_pattern(&proj, 1), 2);
    CHECK_EQ(model_song_repeats(&proj, 1), 16);
    CHECK_EQ(proj.song.loop, 1);

    /* rows past the count are zeroed */
    model_init(&proj);
    model_song_add(&proj, 3, 2);
    proj.song.row[5][0] = 9;
    proj.song.row[63][1] = 4;
    CHECK_EQ(model_validate(&proj), 1);
    CHECK_EQ(proj.song.row[5][0], 0);
    CHECK_EQ(proj.song.row[63][1], 0);
    CHECK_EQ(model_song_count(&proj), 1);
}

/* F1: the song edits never index past row[64], even with a damaged count and no validate (ASan checks it) */
static void test_song_bounds(void)
{
    model_init(&proj);
    proj.song.count = 255;
    CHECK_EQ(model_song_count(&proj), 64);
    CHECK_EQ(model_song_add(&proj, 0, 1), MODEL_ERR);
    CHECK_EQ(model_song_insert(&proj, 64, 0, 1), MODEL_ERR);
    CHECK_EQ(model_song_duplicate(&proj, 63), MODEL_ERR);
    CHECK_EQ(model_song_pattern(&proj, 64), MODEL_ERR);
    CHECK_EQ(model_song_repeats(&proj, 200), MODEL_ERR);
    CHECK_EQ(model_song_set_row(&proj, 64, 0, 1), MODEL_ERR);
    CHECK_EQ(model_song_move(&proj, 63, 0), MODEL_OK);
    CHECK_EQ(model_song_move(&proj, 64, 0), MODEL_ERR);
    CHECK_EQ(model_song_delete(&proj, 63), MODEL_OK);
    CHECK_EQ(model_song_count(&proj), 63);
    CHECK_EQ(proj.song.count, 63);
    CHECK_EQ(model_song_delete(&proj, 63), MODEL_ERR);
    CHECK_EQ(model_song_add(&proj, 1, 1), MODEL_OK);
    CHECK_EQ(model_song_count(&proj), 64);
    /* N2 (v4): validate clamps a count of 200 to 64 and reports the change */
    model_init(&proj);
    proj.song.count = 200;
    CHECK_EQ(model_validate(&proj), 1);
    CHECK_EQ(proj.song.count, 64);
    CHECK_EQ(model_song_count(&proj), 64);
    CHECK_EQ(model_validate(&proj), 0);
}

int main(void)
{
    test_defaults();
    test_parts();
    test_synth_steps();
    test_drum_steps();
    test_s9_copy_paste();
    test_song();
    test_midi_channels();
    test_length_keeps_data();
    test_validate();
    test_song_bounds();
    return TEST_DONE();
}
