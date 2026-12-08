/* Host tests for arranger/record.c: S4, S6, S38, S39 at model level (input pitches are the post-Scale/Chord pitches),
 * plus the playback check of S6/S38/S39 through the engine.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "test_fixture.h"   /* proj, eng, lg/nlg, reset(), run_to(), on_ticks() */
#include "record.h"

#define IN RECORD_SRC_INPUT
#define SELF RECORD_SRC_SELF

static record_t rec;

static void reset_rec(void)
{
    reset();
    record_init(&rec, &proj);
}

/* what the glue does: the position of `part` from the engine */
static void pos_of(int part, record_pos_t *pos)
{
    uint32_t ph = engine_part_phase(&eng, part);
    pos->pat = (uint8_t)engine_play_pattern(&eng);
    pos->step = (uint8_t)engine_part_step(&eng, part);
    pos->phase = (uint16_t)(ph > 0xFFFFu ? 0xFFFFu : ph);
    pos->now = engine_now(&eng);
}

/* S4: step 5 selected; C, E, G pressed together and released: step 5 holds the three notes with velocity 100 and
 * length 1, and the selection moves to step 6 when the last key is released */
static void test_s4(void)
{
    model_synth_step_t s;
    record_result_t r;
    reset_rec();
    CHECK_EQ(record_step_select(&rec, 0, SY, 4), MODEL_OK);
    CHECK_EQ(record_step_note_on(&rec, 60, IN, &r), 1);
    CHECK_EQ(r.step, 4);
    CHECK_EQ(record_step_note_on(&rec, 64, IN, &r), 1);
    CHECK_EQ(record_step_note_on(&rec, 67, IN, &r), 1);
    CHECK_EQ(record_step_key_off(&rec, 60, IN), 0);
    CHECK_EQ(record_step_selected(&rec), 4);
    CHECK_EQ(record_step_key_off(&rec, 64, IN), 0);
    CHECK_EQ(record_step_selected(&rec), 4);
    CHECK_EQ(record_step_key_off(&rec, 67, IN), 1);
    CHECK_EQ(record_step_selected(&rec), 5);
    model_synth_get(&proj, 0, 4, &s);
    CHECK_EQ(s.count, 3);
    CHECK_EQ(s.note[0].pitch, 60); CHECK_EQ(s.note[1].pitch, 64); CHECK_EQ(s.note[2].pitch, 67);
    CHECK_EQ(s.note[0].vel, 100); CHECK_EQ(s.note[1].vel, 100); CHECK_EQ(s.note[2].vel, 100);
    CHECK_EQ(s.note[0].len, 1); CHECK_EQ(s.note[1].len, 1); CHECK_EQ(s.note[2].len, 1);
    CHECK_EQ(s.chance, 100);
    CHECK_EQ(model_step_empty(&proj, 0, SY, 5), 1);

    /* the plugin's own notes are not recorded and do not count as held keys */
    CHECK_EQ(record_step_note_on(&rec, 72, SELF, &r), 0);
    CHECK_EQ(r.step, -1);
    CHECK_EQ(model_step_empty(&proj, 0, SY, 5), 1);
    CHECK_EQ(record_step_key_off(&rec, 72, SELF), 0);
    CHECK_EQ(record_step_key_off(&rec, 72, IN), 0);   /* no key held: nothing moves */
    CHECK_EQ(record_step_selected(&rec), 5);

    /* a chord of 5 sounding notes (Chord on): the 5th replaces the oldest (review note 3) */
    CHECK_EQ(record_step_note_on(&rec, 48, IN, &r), 1); CHECK_EQ(r.replaced, 0);
    record_step_note_on(&rec, 52, IN, &r);
    record_step_note_on(&rec, 55, IN, &r);
    record_step_note_on(&rec, 59, IN, &r); CHECK_EQ(r.replaced, 0);
    CHECK_EQ(record_step_note_on(&rec, 62, IN, &r), 1); CHECK_EQ(r.replaced, 1);
    model_synth_get(&proj, 0, 5, &s);
    CHECK_EQ(s.count, 4);
    CHECK_EQ(s.note[0].pitch, 52); CHECK_EQ(s.note[3].pitch, 62);
    record_step_key_off(&rec, 48, IN); record_step_key_off(&rec, 52, IN); record_step_key_off(&rec, 55, IN);
    record_step_key_off(&rec, 59, IN);
    CHECK_EQ(record_step_selected(&rec), 5);
    CHECK_EQ(record_step_key_off(&rec, 62, IN), 1);
    CHECK_EQ(record_step_selected(&rec), 6);

    /* the selection wraps at the part length */
    model_set_part_len(&proj, 0, SY, 8);
    CHECK_EQ(record_step_select(&rec, 0, SY, 8), MODEL_ERR);
    CHECK_EQ(record_step_select(&rec, 0, SY, 7), MODEL_OK);
    record_step_note_on(&rec, 70, IN, &r);
    record_step_key_off(&rec, 70, IN);
    CHECK_EQ(record_step_selected(&rec), 0);
    /* a drum note is not written into a synth step selection */
    CHECK_EQ(record_step_drum_on(&rec, 1, IN, &r), 0);

    /* drum step recording (spec 5c): pad with velocity 100 and pitch offset 0; the drum octave is not recorded */
    {
        model_drum_step_t d;
        CHECK_EQ(record_step_select(&rec, 0, DR, 2), MODEL_OK);
        CHECK_EQ(record_step_drum_on(&rec, 2, IN, &r), 1);
        CHECK_EQ(r.step, 2);
        CHECK_EQ(record_step_drum_on(&rec, 7, IN, &r), 1);
        CHECK_EQ(record_step_drum_on(&rec, 9, IN, &r), 1);
        CHECK_EQ(record_step_drum_on(&rec, 3, SELF, &r), 0);   /* own note */
        CHECK_EQ(record_step_note_on(&rec, 60, IN, &r), 0);    /* synth note into a drum selection */
        model_drum_get(&proj, 0, 2, &d);
        CHECK_EQ(d.vel[2], 100); CHECK_EQ(d.offset[2], 0);
        CHECK_EQ(d.vel[7], 100); CHECK_EQ(d.offset[7], 0);
        CHECK_EQ(d.vel[9], 100); CHECK_EQ(d.offset[9], 0);
        CHECK_EQ(d.vel[3], 0);
        record_step_key_off(&rec, 2, IN); record_step_key_off(&rec, 7, IN);
        CHECK_EQ(record_step_key_off(&rec, 9, IN), 1);
        CHECK_EQ(record_step_selected(&rec), 3);
    }
}

/* S6 at model level: nearest step; the last half step of the part goes to step 1 */
static void test_s6_quantize(void)
{
    static const int tps_of[MODEL_RES_COUNT] = { 24, 12, 48, 16 };
    record_pos_t pos;
    record_result_t r;
    model_drum_step_t d;
    int res;
    reset_rec();
    pos.pat = 0; pos.now = 0;
    /* a quarter step before step 9: during step 8 (index 7), 18 of 24 ticks in */
    pos.step = 7; pos.phase = 18;
    CHECK_EQ(record_live_drum_hit(&rec, &pos, 2, 100, IN, &r), 1);
    CHECK_EQ(r.step, 8); CHECK_EQ(r.ahead, 1);
    /* the last quarter of step 16 goes to step 1 */
    pos.step = 15; pos.phase = 18;
    CHECK_EQ(record_live_drum_hit(&rec, &pos, 5, 100, IN, &r), 1);
    CHECK_EQ(r.step, 0); CHECK_EQ(r.ahead, 0);
    model_drum_get(&proj, 0, 8, &d); CHECK_EQ(d.vel[2], 100);
    model_drum_get(&proj, 0, 0, &d); CHECK_EQ(d.vel[5], 100);
    /* the boundary is the half step, at every resolution */
    for (res = 0; res < MODEL_RES_COUNT; res++) {
        int tps = tps_of[res];
        model_set_part_res(&proj, 1, DR, res);
        pos.pat = 1; pos.step = 3;
        pos.phase = (uint16_t)(tps / 2 - 1);
        record_live_drum_hit(&rec, &pos, 0, 100, IN, &r);
        CHECK_EQ(r.step, 3); CHECK_EQ(r.ahead, 0);
        pos.phase = (uint16_t)(tps / 2);
        record_live_drum_hit(&rec, &pos, 0, 100, IN, &r);
        CHECK_EQ(r.step, 4); CHECK_EQ(r.ahead, 1);
        pos.phase = 0;
        record_live_drum_hit(&rec, &pos, 0, 100, IN, &r);
        CHECK_EQ(r.step, 3);
    }
    /* a part shorter than the reported playhead wraps to step 1 */
    model_set_part_len(&proj, 2, SY, 4);
    pos.pat = 2; pos.step = 9; pos.phase = 0;
    CHECK_EQ(record_live_note_on(&rec, &pos, 60, 100, IN, &r), 1);
    CHECK_EQ(r.step, 0);
    /* own notes and zero velocity are not recorded */
    CHECK_EQ(record_live_drum_hit(&rec, &pos, 3, 100, SELF, &r), 0);
    CHECK_EQ(record_live_note_on(&rec, &pos, 61, 100, SELF, &r), 0);
    CHECK_EQ(record_live_note_on(&rec, &pos, 61, 0, IN, &r), 0);
    CHECK_EQ(record_live_drum_hit(&rec, &pos, 24, 100, IN, &r), 0);
}

/* S6 with playback: hits recorded live sound once per cycle from the next cycle */
static void test_s6_playback(void)
{
    record_pos_t pos;
    record_result_t r;
    uint32_t t[16];
    reset_rec();
    model_drum_set_hit(&proj, 0, 0, 0, 100, 0);   /* a pattern that already plays something */
    engine_start(&eng);
    run_to(186);                                  /* a quarter step before step 9 (tick 192) */
    pos_of(DR, &pos);
    CHECK_EQ(pos.step, 7); CHECK_EQ(pos.phase, 18); CHECK_EQ(pos.now, 186); CHECK_EQ(pos.pat, 0);
    CHECK_EQ(record_live_drum_hit(&rec, &pos, 2, 110, IN, &r), 1);
    CHECK_EQ(r.step, 8); CHECK_EQ(r.ahead, 1);
    if (r.ahead) engine_skip_once(&eng, DR, r.step, 2);   /* the glue's part */
    run_to(378);                                  /* the last quarter of step 16 (360..383) */
    pos_of(DR, &pos);
    CHECK_EQ(pos.step, 15); CHECK_EQ(pos.phase, 18);
    CHECK_EQ(record_live_drum_hit(&rec, &pos, 5, 90, IN, &r), 1);
    CHECK_EQ(r.step, 0); CHECK_EQ(r.ahead, 0);
    run_to(4 * 384);
    CHECK_EQ(on_ticks(DR, 2, t, 16), 3);
    CHECK_EQ(t[0], 384 + 192); CHECK_EQ(t[1], 768 + 192); CHECK_EQ(t[2], 1152 + 192);
    CHECK_EQ(on_ticks(DR, 5, t, 16), 3);
    CHECK_EQ(t[0], 384); CHECK_EQ(t[1], 768); CHECK_EQ(t[2], 1152);
    CHECK_EQ(on_ticks(DR, 0, t, 16), 4);          /* the existing hit was not skipped */
    engine_stop(&eng);
}

/* live synth notes: length = held time rounded to whole steps, minimum 1; 4-note limit */
static void test_live_length(void)
{
    static const struct { uint32_t held; int len; } cases[] = {
        { 0, 1 }, { 5, 1 }, { 11, 1 }, { 12, 1 }, { 35, 1 }, { 36, 2 }, { 50, 2 }, { 59, 2 }, { 60, 3 },
        { 24 * 63, 63 }, { 24 * 64, 64 }, { 24 * 200, 64 } };
    model_synth_step_t s;
    record_pos_t pos;
    record_result_t r;
    unsigned i;
    reset_rec();
    pos.pat = 0; pos.step = 3; pos.phase = 2;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        pos.now = 1000 + i * 10000;
        model_step_clear(&proj, 0, SY, 3);
        CHECK_EQ(record_live_note_on(&rec, &pos, 60, 77, IN, &r), 1);
        CHECK_EQ(r.step, 3); CHECK_EQ(r.ahead, 0);
        CHECK_EQ(record_live_note_off(&rec, 60, IN, pos.now + cases[i].held), 1);
        model_synth_get(&proj, 0, 3, &s);
        CHECK_EQ(s.count, 1);
        CHECK_EQ(s.note[0].vel, 77);
        CHECK_EQ(s.note[0].len, cases[i].len);
    }
    CHECK_EQ(record_live_note_off(&rec, 60, IN, 5), 0);   /* not held */
    /* 1/8 resolution: 48 ticks per step */
    model_set_part_res(&proj, 1, SY, MODEL_RES_8);
    pos.pat = 1; pos.now = 0;
    record_live_note_on(&rec, &pos, 62, 200, IN, &r);
    record_live_note_off(&rec, 62, IN, 100);
    model_synth_get(&proj, 1, 3, &s);
    CHECK_EQ(s.note[0].len, 2);
    CHECK_EQ(s.note[0].vel, 127);
    /* own note-offs do not end a held note */
    pos.pat = 0; pos.now = 0;
    model_step_clear(&proj, 0, SY, 3);
    record_live_note_on(&rec, &pos, 64, 100, IN, &r);
    CHECK_EQ(record_live_note_off(&rec, 64, SELF, 240), 0);
    CHECK_EQ(record_live_note_off(&rec, 64, IN, 96), 1);
    model_synth_get(&proj, 0, 3, &s);
    CHECK_EQ(s.note[0].len, 4);

    /* five held notes into one step: the new note replaces the oldest; the replaced note's key-up changes nothing */
    model_step_clear(&proj, 0, SY, 3);
    record_live_note_on(&rec, &pos, 50, 100, IN, &r); CHECK_EQ(r.replaced, 0);
    record_live_note_on(&rec, &pos, 52, 100, IN, &r);
    record_live_note_on(&rec, &pos, 54, 100, IN, &r);
    record_live_note_on(&rec, &pos, 56, 100, IN, &r); CHECK_EQ(r.replaced, 0);
    record_live_note_on(&rec, &pos, 58, 100, IN, &r); CHECK_EQ(r.replaced, 1);
    CHECK_EQ(record_live_note_off(&rec, 50, IN, 48), 1);
    CHECK_EQ(record_live_note_off(&rec, 58, IN, 72), 1);
    model_synth_get(&proj, 0, 3, &s);
    CHECK_EQ(s.count, 4);
    CHECK_EQ(s.note[0].pitch, 52); CHECK_EQ(s.note[0].len, 1);
    CHECK_EQ(s.note[3].pitch, 58); CHECK_EQ(s.note[3].len, 3);
}

/* S38: Scale (C minor) maps the key to E flat 4; the recorder gets the sounding pitch 63, stores it, and the engine plays
 * 63 whatever Scale does later (the engine has no Scale stage; C1 sends notes past it) */
static void test_s38(void)
{
    model_synth_step_t s;
    record_pos_t pos;
    record_result_t r;
    uint32_t t[8];
    int i;
    reset_rec();
    engine_start(&eng);
    run_to(100);                                    /* step 5 (index 4) started at 96 */
    pos_of(SY, &pos);
    CHECK_EQ(pos.step, 4); CHECK_EQ(pos.phase, 4);
    CHECK_EQ(record_live_note_on(&rec, &pos, 63, 100, IN, &r), 1);
    CHECK_EQ(r.step, 4); CHECK_EQ(r.ahead, 0);
    run_to(150);
    CHECK_EQ(record_live_note_off(&rec, 63, IN, engine_now(&eng)), 1);   /* held 50 ticks -> 2 steps */
    model_synth_get(&proj, 0, 4, &s);
    CHECK_EQ(s.count, 1); CHECK_EQ(s.note[0].pitch, 63); CHECK_EQ(s.note[0].len, 2);
    /* the plugin's own note 63 coming back through the note stage is not recorded again (S35 hook) */
    pos_of(SY, &pos);
    CHECK_EQ(record_live_note_on(&rec, &pos, 63, 100, SELF, &r), 0);
    run_to(3 * 384);
    CHECK_EQ(on_ticks(SY, 63, t, 8), 2);
    CHECK_EQ(t[0], 384 + 96); CHECK_EQ(t[1], 768 + 96);
    for (i = 0; i < nlg; i++) if (lg[i].part == SY) CHECK_EQ(lg[i].key, 63);
    model_synth_get(&proj, 0, 4, &s);
    CHECK_EQ(s.count, 1);
    engine_stop(&eng);
}

/* S39 (spec 5c): with drum octave +1, live recording of pad 3 stores pad 3 with pitch offset 0 (the recorder takes no
 * octave; drums follow the current drum octave on playback, which is the core's business). Playback sends offset 0.
 * The offset field still holds encoder edits, clamped to -24..+24 by the model. */
static void test_s39(void)
{
    model_drum_step_t d;
    record_pos_t pos;
    record_result_t r;
    int i, n = 0;
    const int pad3 = 2;   /* pads are 0-based: pad 3 is index 2 */
    reset_rec();
    engine_start(&eng);
    run_to(30);
    pos_of(DR, &pos);
    CHECK_EQ(record_live_drum_hit(&rec, &pos, pad3, 100, IN, &r), 1);   /* drum octave +1 at the time: not an input */
    CHECK_EQ(r.step, 1); CHECK_EQ(r.ahead, 0);
    model_drum_get(&proj, 0, 1, &d);
    CHECK_EQ(d.vel[pad3], 100); CHECK_EQ(d.offset[pad3], 0);
    run_to(2 * 384 + 30);
    for (i = 0; i < nlg; i++) {
        if (lg[i].type != ENGINE_EV_NOTE_ON) continue;
        CHECK_EQ(lg[i].part, DR); CHECK_EQ(lg[i].key, pad3); CHECK_EQ(lg[i].off, 0);
        CHECK_EQ(lg[i].t, n ? 792u : 408u);   /* step 2 had played (tick 24): from the next cycle */
        n++;
    }
    CHECK_EQ(n, 2);
    engine_stop(&eng);
    /* an encoder edit of the offset is kept and clamped; re-recording the pad keeps velocity/offset rules */
    CHECK_EQ(model_drum_set_hit(&proj, 0, 1, pad3, 100, 30), MODEL_CLAMPED);
    model_drum_get(&proj, 0, 1, &d);
    CHECK_EQ(d.offset[pad3], 24);
    pos.now = 0; pos.step = 1; pos.phase = 0;
    CHECK_EQ(record_live_drum_hit(&rec, &pos, pad3, 90, IN, &r), 1);
    model_drum_get(&proj, 0, 1, &d);
    CHECK_EQ(d.vel[pad3], 90); CHECK_EQ(d.offset[pad3], 0);
}

/* F6: step recording tracks held keys: a repeated note-on of a held key and a key-off of a key not held are ignored */
static void test_step_held_keys(void)
{
    model_synth_step_t st;
    record_result_t r;
    reset_rec();
    record_step_select(&rec, 0, SY, 0);
    CHECK_EQ(record_step_note_on(&rec, 60, IN, &r), 1);
    CHECK_EQ(record_step_note_on(&rec, 60, IN, &r), 0);    /* repeated note-on: ignored */
    CHECK_EQ(r.step, -1);
    CHECK_EQ(record_step_key_off(&rec, 61, IN), 0);         /* not held: ignored, no advance */
    CHECK_EQ(record_step_selected(&rec), 0);
    CHECK_EQ(record_step_note_on(&rec, 64, IN, &r), 1);
    CHECK_EQ(record_step_key_off(&rec, 60, IN), 0);
    CHECK_EQ(record_step_key_off(&rec, 60, IN), 0);         /* released twice: the second is ignored */
    CHECK_EQ(record_step_selected(&rec), 0);
    CHECK_EQ(record_step_key_off(&rec, 64, IN), 1);         /* the mask is empty: advance */
    CHECK_EQ(record_step_selected(&rec), 1);
    model_synth_get(&proj, 0, 0, &st);
    CHECK_EQ(st.count, 2);
    /* a new selection forgets held keys */
    record_step_note_on(&rec, 70, IN, &r);
    record_step_select(&rec, 0, SY, 5);
    CHECK_EQ(record_step_key_off(&rec, 70, IN), 0);
    CHECK_EQ(record_step_selected(&rec), 5);
    /* drum pads use the same mask */
    record_step_select(&rec, 0, DR, 3);
    CHECK_EQ(record_step_drum_on(&rec, 23, IN, &r), 1);
    CHECK_EQ(record_step_drum_on(&rec, 23, IN, &r), 0);
    CHECK_EQ(record_step_drum_on(&rec, 24, IN, &r), 0);
    CHECK_EQ(record_step_key_off(&rec, 23, IN), 1);
    CHECK_EQ(record_step_selected(&rec), 4);
}

/* F9: 17 held live notes: the 17th takes the slot of the key held longest, whose note keeps length 1 */
static void test_live_slots_full(void)
{
    model_synth_step_t st;
    record_pos_t pos;
    record_result_t r;
    int k;
    reset_rec();
    model_set_part_len(&proj, 0, SY, 32);
    pos.pat = 0; pos.phase = 0;
    for (k = 0; k <= RECORD_HELD; k++) {
        pos.step = (uint8_t)k; pos.now = (uint32_t)k * 10;
        CHECK_EQ(record_live_note_on(&rec, &pos, 40 + k, 100, IN, &r), 1);
        CHECK_EQ(r.step, k);
    }
    CHECK_EQ(record_live_note_off(&rec, 40, IN, 1000), 0);   /* no longer tracked */
    model_synth_get(&proj, 0, 0, &st);
    CHECK_EQ(st.note[0].len, 1);
    for (k = 1; k <= RECORD_HELD; k++) {
        CHECK_EQ(record_live_note_off(&rec, 40 + k, IN, 1000), 1);
        model_synth_get(&proj, 0, k, &st);
        CHECK_EQ(st.note[0].len, (1000 - 10 * k + 12) / 24);
    }
}

/* N2 (h2): a key in the top mask word (pitch 100) alone: its release advances the selection */
static void test_step_high_key(void)
{
    model_synth_step_t st;
    record_result_t r;
    reset_rec();
    record_step_select(&rec, 0, SY, 2);
    CHECK_EQ(record_step_note_on(&rec, 100, IN, &r), 1);
    CHECK_EQ(record_step_key_off(&rec, 100, IN), 1);
    CHECK_EQ(record_step_selected(&rec), 3);
    model_synth_get(&proj, 0, 2, &st);
    CHECK_EQ(st.count, 1); CHECK_EQ(st.note[0].pitch, 100);
    CHECK_EQ(record_step_note_on(&rec, 127, IN, &r), 1);    /* the last key of the mask */
    CHECK_EQ(record_step_key_off(&rec, 127, IN), 1);
    CHECK_EQ(record_step_selected(&rec), 4);
    /* a held high key keeps the selection while a low key is released */
    CHECK_EQ(record_step_note_on(&rec, 100, IN, &r), 1);
    CHECK_EQ(record_step_note_on(&rec, 60, IN, &r), 1);
    CHECK_EQ(record_step_key_off(&rec, 60, IN), 0);
    CHECK_EQ(record_step_selected(&rec), 4);
    CHECK_EQ(record_step_key_off(&rec, 100, IN), 1);
    CHECK_EQ(record_step_selected(&rec), 5);
}

/* N2 (h3): 17 held keys with distinct start times, the oldest not in slot 0: only the oldest key loses its length
 * tracking, every other key keeps it */
static void test_live_oldest_slot(void)
{
    model_synth_step_t st;
    record_pos_t pos;
    record_result_t r;
    int k;
    reset_rec();
    model_set_part_len(&proj, 0, SY, 32);
    pos.pat = 0; pos.phase = 0;
    for (k = 0; k < RECORD_HELD; k++) {               /* keys 40..55 in slots 0..15, started at 10k */
        pos.step = (uint8_t)k; pos.now = (uint32_t)(10 * k);
        record_live_note_on(&rec, &pos, 40 + k, 100, IN, &r);
    }
    CHECK_EQ(record_live_note_off(&rec, 40, IN, 300), 1);    /* frees slot 0 */
    pos.step = 16; pos.now = 400;
    record_live_note_on(&rec, &pos, 56, 100, IN, &r);         /* slot 0 now holds the newest key */
    pos.step = 17; pos.now = 410;
    record_live_note_on(&rec, &pos, 57, 100, IN, &r);         /* full: takes the slot of key 41 (started at 10) */
    CHECK_EQ(record_live_note_off(&rec, 41, IN, 1000), 0);
    model_synth_get(&proj, 0, 1, &st);
    CHECK_EQ(st.note[0].pitch, 41); CHECK_EQ(st.note[0].len, 1);
    for (k = 2; k < RECORD_HELD; k++) {
        CHECK_EQ(record_live_note_off(&rec, 40 + k, IN, 1000), 1);
        model_synth_get(&proj, 0, k, &st);
        CHECK_EQ(st.note[0].len, (1000 - 10 * k + 12) / 24);
    }
    CHECK_EQ(record_live_note_off(&rec, 56, IN, 1000), 1);
    model_synth_get(&proj, 0, 16, &st);
    CHECK_EQ(st.note[0].len, (600 + 12) / 24);
    CHECK_EQ(record_live_note_off(&rec, 57, IN, 1000), 1);
    model_synth_get(&proj, 0, 17, &st);
    CHECK_EQ(st.note[0].len, (590 + 12) / 24);
}

int main(void)
{
    printf("sizeof(record_t) = %u bytes\n", (unsigned)sizeof(record_t));
    test_s4();
    test_s6_quantize();
    test_s6_playback();
    test_live_length();
    test_s38();
    test_s39();
    test_step_held_keys();
    test_live_slots_full();
    test_step_high_key();
    test_live_oldest_slot();
    return TEST_DONE();
}
