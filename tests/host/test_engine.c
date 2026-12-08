/* Host tests for arranger/engine.c: timelines and event logs for P3-A1..A5.
 * Ticks are engine_now() values: tick 0 is the first tick after a start; 24 ticks are one 1/16 step.
 * The event-log fixture (proj, eng, lg/nlg, reset, run_to, EXPECT_LOG, CHECK_BALANCED, ...) is in test_fixture.h.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "test_fixture.h"

static model_pattern_t clip;

/* ================= P3-A1 ================= */

/* S3: synth 12 steps, drum 16 steps, both 1/16, pattern mode, no queue: after 48 steps the synth part has done 4
 * cycles and the drum part 3, and both are at step 1 again at step 49 (tick 1152). */
static void test_s3(void)
{
    static ev_t o[64];
    int k, n;
    reset();
    fill_synth(0, 12, 60);
    fill_drum(0, 16, 0);
    CHECK_EQ(model_pattern_ticks(&proj, 0), 384);
    CHECK_EQ(engine_start(&eng), ENGINE_OK);
    run_to(1152);
    CHECK_EQ(count_on(SY, 60, 0, 1152), 4);   /* synth cycles 1-4 start at 0, 288, 576, 864 */
    CHECK_EQ(count_on(DR, 0, 0, 1152), 3);    /* drum cycles 1-3 start at 0, 384, 768 */
    run_to(1153);
    CHECK_EQ(engine_part_step(&eng, SY), 0);
    CHECK_EQ(engine_part_step(&eng, DR), 0);
    n = ons(SY, o, 64);
    CHECK_EQ(n, 49);
    for (k = 0; k < n; k++) { CHECK_EQ(o[k].t, 24u * (uint32_t)k); CHECK_EQ(o[k].key, 60 + k % 12); }
    n = ons(DR, o, 64);
    CHECK_EQ(n, 49);
    for (k = 0; k < n; k++) { CHECK_EQ(o[k].t, 24u * (uint32_t)k); CHECK_EQ(o[k].key, k % 16); }
    {   /* order inside a tick: due note-offs, then synth, then drum */
        static const exp_t x[] = { {0, ON, SY, 60}, {0, ON, DR, 0}, {24, OFF, SY, 60}, {24, OFF, DR, 0},
                                   {24, ON, SY, 61}, {24, ON, DR, 1} };
        int keep = nlg;
        nlg = 6;
        EXPECT_LOG(x, 0);
        nlg = keep;
    }
    engine_stop(&eng);
    CHECK_BALANCED();
    CHECK_EQ(engine_ledger_count(&eng), 0);
}

/* the four resolutions (12, 16, 24, 48 ticks per step); the pattern length is the longer part */
static void test_resolutions(void)
{
    static ev_t o[128];
    int k, n;
    reset();
    fill_synth(0, 8, 60);  model_set_part_res(&proj, 0, SY, MODEL_RES_8);    /* 8 x 48 = 384 */
    fill_drum(0, 16, 0);   model_set_part_res(&proj, 0, DR, MODEL_RES_32);   /* 16 x 12 = 192 */
    fill_synth(1, 12, 80); model_set_part_res(&proj, 1, SY, MODEL_RES_16T);  /* 12 x 16 = 192 */
    fill_drum(1, 1, 20);                                                       /* 1 x 24 */
    CHECK_EQ(model_pattern_ticks(&proj, 0), 384);
    CHECK_EQ(model_pattern_ticks(&proj, 1), 192);
    engine_start(&eng);
    run_to(10);
    engine_select_pattern(&eng, 1);
    run_to(384 + 192 + 1);
    n = ons(SY, o, 128);
    CHECK_EQ(n, 8 + 12 + 1);
    for (k = 0; k < 8; k++) { CHECK_EQ(o[k].t, 48u * (uint32_t)k); CHECK_EQ(o[k].key, 60 + k); }
    for (k = 0; k < 12; k++) { CHECK_EQ(o[8 + k].t, 384u + 16u * (uint32_t)k); CHECK_EQ(o[8 + k].key, 80 + k); }
    CHECK_EQ(o[20].t, 576); CHECK_EQ(o[20].key, 80);
    n = ons(DR, o, 128);
    CHECK_EQ(n, 32 + 8 + 1);
    for (k = 0; k < 32; k++) { CHECK_EQ(o[k].t, 12u * (uint32_t)k); CHECK_EQ(o[k].key, k % 16); }  /* free-running */
    for (k = 0; k < 9; k++) { CHECK_EQ(o[32 + k].t, 384u + 24u * (uint32_t)k); CHECK_EQ(o[32 + k].key, 20); }
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* S37: row 1 is A1 x2 (synth 12, drum 16 at 1/16): the row lasts 32 steps, the synth part does not restart at step 17
 * (it is on its step 5), and row 2 (A1 again) starts all parts at step 1, releasing the notes of row 1. */
static void test_s37(void)
{
    static ev_t o[64];
    int n;
    reset();
    fill_synth(0, 12, 60);
    model_synth_add_note(&proj, 0, 7, 67, 100, 4);    /* step 8 now holds a 4-step note (same pitch, updated) */
    fill_drum(0, 16, 0);
    engine_song_add(&eng, 0, 2);
    engine_song_add(&eng, 0, 1);
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    CHECK_EQ(engine_start(&eng), ENGINE_OK);
    run_to(385);
    CHECK_EQ(engine_row(&eng), 0);
    CHECK_EQ(engine_repeat(&eng), 1);
    CHECK_EQ(engine_part_step(&eng, SY), 4);     /* step 17 of the row = synth step 5 */
    CHECK_EQ(engine_part_step(&eng, DR), 0);
    CHECK_EQ(count_on(SY, 64, 384, 385), 1);
    run_to(768);
    CHECK_EQ(engine_row(&eng), 0);
    {
        int from = nlg;
        static const exp_t x[] = { {768, OFF, DR, 15}, {768, OFF, SY, 67}, {768, ON, SY, 60}, {768, ON, DR, 0} };
        run_to(769);
        EXPECT_LOG(x, from);
    }
    CHECK_EQ(engine_row(&eng), 1);
    CHECK_EQ(engine_repeat(&eng), 0);
    CHECK_EQ(engine_part_step(&eng, SY), 0);
    CHECK_EQ(engine_part_step(&eng, DR), 0);
    n = ons(SY, o, 64);
    CHECK_EQ(n, 33);   /* 32 steps of row 1 + step 1 of row 2 */
    CHECK_EQ(o[31].t, 744); CHECK_EQ(o[31].key, 67);
    run_to(2000);
    CHECK(!engine_playing(&eng));   /* row 2 ends at 1152 and the song stops */
    CHECK_EQ(engine_now(&eng), 1152);
    CHECK_BALANCED();
}

/* ================= P3-A2 ================= */

/* S7: A1 (16 steps) plays and is on step 10; A2 is selected: it is queued, A1 plays to its end, A2 starts on the tick
 * after A1 ends (tick 384) with no gap. */
static void test_s7(void)
{
    static const exp_t x[] = { {360, OFF, SY, 74}, {360, ON, SY, 75}, {384, OFF, SY, 75}, {384, ON, SY, 80} };
    int from;
    reset();
    fill_synth(0, 16, 60);
    fill_synth(1, 16, 80);
    engine_start(&eng);
    run_to(220);
    CHECK_EQ(engine_part_step(&eng, SY), 9);   /* step 10 */
    CHECK_EQ(engine_select_pattern(&eng, 1), ENGINE_OK);
    CHECK_EQ(engine_queued(&eng), 1);
    CHECK_EQ(engine_edit_pattern(&eng), 1);
    CHECK_EQ(engine_play_pattern(&eng), 0);
    run_to(360);
    from = nlg;
    run_to(385);
    EXPECT_LOG(x, from);
    CHECK_EQ(engine_play_pattern(&eng), 1);
    CHECK_EQ(engine_current_pattern(&eng), 1);
    CHECK_EQ(engine_queued(&eng), ENGINE_NONE);
    CHECK_EQ(engine_part_step(&eng, SY), 0);
    /* selecting the playing pattern again cancels a queue */
    engine_select_pattern(&eng, 0);
    CHECK_EQ(engine_queued(&eng), 0);
    engine_select_pattern(&eng, 1);
    CHECK_EQ(engine_queued(&eng), ENGINE_NONE);
    run_to(800);
    CHECK_EQ(count_on(SY, 60, 0, 800), 1);   /* A1 never came back */
    CHECK_EQ(count_on(SY, 80, 0, 800), 2);   /* 384, 768 */
    /* a stop with a queued pattern makes it the current pattern */
    engine_select_pattern(&eng, 0);
    engine_stop(&eng);
    CHECK_EQ(engine_current_pattern(&eng), 0);
    CHECK_EQ(engine_queued(&eng), ENGINE_NONE);
    CHECK_BALANCED();
}

/* S8: stopped, select C4: it is the current pattern at once */
static void test_s8(void)
{
    const int c4 = model_pattern_id(2, 3);
    reset();
    model_synth_add_note(&proj, c4, 0, 50, 100, 1);
    CHECK_EQ(engine_select_pattern(&eng, c4), ENGINE_OK);
    CHECK_EQ(engine_current_pattern(&eng), c4);
    CHECK_EQ(engine_play_pattern(&eng), c4);
    CHECK_EQ(engine_edit_pattern(&eng), c4);
    CHECK_EQ(engine_queued(&eng), ENGINE_NONE);
    engine_start(&eng);
    run_to(1);
    CHECK_EQ(nlg, 1);
    CHECK_EQ(lg[0].t, 0); CHECK_EQ(lg[0].key, 50);
    engine_stop(&eng);
    /* stopped in song mode: only the edited pattern changes */
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    engine_select_pattern(&eng, 7);
    CHECK_EQ(engine_edit_pattern(&eng), 7);
    CHECK_EQ(engine_current_pattern(&eng), c4);
    CHECK_EQ(engine_select_pattern(&eng, 128), ENGINE_ERR_ARG);
}

/* S11: song A1 x2, B1 x1, loop off: A1 twice, B1 once, stop; no note keeps sounding */
static void test_s11(void)
{
    static const exp_t x[] = {
        {0, ON, SY, 60}, {24, OFF, SY, 60}, {360, ON, SY, 61}, {384, ON, SY, 60}, {408, OFF, SY, 60},
        {456, OFF, SY, 61}, {744, ON, SY, 61}, {768, OFF, SY, 61}, {768, ON, SY, 70}, {792, OFF, SY, 70},
        {1128, ON, SY, 71}, {1152, OFF, SY, 71} };
    const int a1 = 0, b1 = 16;
    reset();
    model_synth_add_note(&proj, a1, 0, 60, 100, 1);
    model_synth_add_note(&proj, a1, 15, 61, 100, 4);   /* runs over the repeat, cut by the row change */
    model_synth_add_note(&proj, b1, 0, 70, 100, 1);
    model_synth_add_note(&proj, b1, 15, 71, 100, 8);   /* cut by the end of the song */
    engine_song_add(&eng, a1, 2);
    engine_song_add(&eng, b1, 1);
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    CHECK_EQ(engine_start(&eng), ENGINE_OK);
    CHECK_EQ(engine_row(&eng), 0);
    run_to(1152);
    CHECK(engine_playing(&eng));
    CHECK_EQ(engine_row(&eng), 1);
    run(1);
    CHECK(!engine_playing(&eng));
    CHECK_EQ(engine_now(&eng), 1152);
    run(1000);
    EXPECT_LOG(x, 0);
    CHECK_EQ(engine_ledger_count(&eng), 0);
    CHECK_EQ(engine_row(&eng), 0);   /* playhead back on the start row */
    CHECK_BALANCED();
}

/* S12: 5 rows, row 3 selected: playback starts at row 3, step 1 */
static void test_s12(void)
{
    static ev_t o[8];
    int i;
    reset();
    for (i = 0; i < 5; i++) { model_synth_add_note(&proj, i, 0, 60 + i, 100, 1); engine_song_add(&eng, i, 1); }
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    CHECK_EQ(engine_set_start_row(&eng, 2), ENGINE_OK);
    CHECK_EQ(engine_set_start_row(&eng, 5), ENGINE_ERR_ARG);
    CHECK_EQ(engine_start(&eng), ENGINE_OK);
    CHECK_EQ(engine_row(&eng), 2);
    CHECK_EQ(engine_play_pattern(&eng), 2);
    run_to(1);
    CHECK_EQ(engine_part_step(&eng, SY), 0);
    run_to(2000);
    CHECK_EQ(ons(SY, o, 8), 3);
    CHECK_EQ(o[0].t, 0); CHECK_EQ(o[0].key, 62);
    CHECK_EQ(o[1].t, 384); CHECK_EQ(o[1].key, 63);
    CHECK_EQ(o[2].t, 768); CHECK_EQ(o[2].key, 64);
    CHECK(!engine_playing(&eng));
    CHECK_EQ(engine_row(&eng), 2);   /* stop puts the playhead on the selected row */
    CHECK_BALANCED();
}

/* S30: an empty song does not start */
static void test_s30(void)
{
    reset();
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    CHECK_EQ(engine_start(&eng), ENGINE_ERR_EMPTY_SONG);
    CHECK(!engine_playing(&eng));
    run(1000);
    CHECK_EQ(nlg, 0);
    /* pattern mode still starts an empty pattern */
    engine_set_mode(&eng, ENGINE_MODE_PATTERN);
    CHECK_EQ(engine_start(&eng), ENGINE_OK);
    CHECK(engine_playing(&eng));
}

/* song loop on: after the last row, row 1 again */
static void test_loop(void)
{
    static ev_t o[8];
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 1);
    model_synth_add_note(&proj, 16, 0, 70, 100, 1);
    engine_song_add(&eng, 0, 1);
    engine_song_add(&eng, 16, 1);
    model_song_set_loop(&proj, 1);
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    engine_start(&eng);
    run_to(1537);
    CHECK(engine_playing(&eng));
    CHECK_EQ(ons(SY, o, 8), 5);
    CHECK_EQ(o[2].t, 768); CHECK_EQ(o[2].key, 60);
    CHECK_EQ(o[4].t, 1536); CHECK_EQ(o[4].key, 60);
    CHECK_EQ(engine_row(&eng), 0);
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* ================= P3-A3 ================= */

/* S25: synth 16 steps, playhead on step 14; length set to 8: step 1 plays next, then 8 steps */
static void test_s25(void)
{
    static ev_t o[64];
    int k, n;
    reset();
    fill_synth(0, 16, 60);
    engine_start(&eng);
    run_to(313);
    CHECK_EQ(engine_part_step(&eng, SY), 13);
    model_set_part_len(&proj, 0, SY, 8);
    run_to(529);
    n = ons(SY, o, 64);
    CHECK_EQ(n, 14 + 9);
    for (k = 0; k < 9; k++) {
        CHECK_EQ(o[14 + k].t, 336u + 24u * (uint32_t)k);
        CHECK_EQ(o[14 + k].key, 60 + (k % 8));
    }
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* S26: on step 3, a note added to step 6 sounds when step 6 plays in this cycle; an edit of a step that already
 * played sounds from the next cycle */
static void test_s26(void)
{
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 1);
    engine_start(&eng);
    run_to(49);
    CHECK_EQ(engine_part_step(&eng, SY), 2);
    model_synth_add_note(&proj, 0, 5, 90, 100, 1);
    model_synth_add_note(&proj, 0, 1, 91, 100, 1);
    run_to(505);
    CHECK_EQ(count_on(SY, 90, 0, 505), 2);
    CHECK_EQ(count_on(SY, 90, 120, 121), 1);
    CHECK_EQ(count_on(SY, 90, 504, 505), 1);
    CHECK_EQ(count_on(SY, 91, 0, 384), 0);
    CHECK_EQ(count_on(SY, 91, 408, 409), 1);
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* song with A1 x1 (60), B1 x2 (70), C1 x1 (80), [D1 x1 (90)], one note on step 1 of each */
static void song_abcd(int with_d)
{
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 1);
    model_synth_add_note(&proj, 16, 0, 70, 100, 1);
    model_synth_add_note(&proj, 32, 0, 80, 100, 1);
    model_synth_add_note(&proj, 48, 0, 90, 100, 1);
    engine_song_add(&eng, 0, 1);
    engine_song_add(&eng, 16, 2);
    engine_song_add(&eng, 32, 1);
    if (with_d) engine_song_add(&eng, 48, 1);
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    engine_start(&eng);
}

static void expect_step1_ons(const uint32_t *t, const uint8_t *key, int n, int line)
{
    static ev_t o[64];
    int i, got = ons(SY, o, 64), bad = got != n;
    for (i = 0; i < n && i < got; i++) if (o[i].t != t[i] || o[i].key != key[i]) bad = 1;
    if (bad) {
        fprintf(stderr, "line %d: note-ons:", line);
        for (i = 0; i < got; i++) fprintf(stderr, " %u:%u", (unsigned)o[i].t, o[i].key);
        fprintf(stderr, "\n");
    }
    CHECK(!bad);
}

/* S27: song mode plays row 2 (B1 x2); selecting D1 changes only the edited pattern */
static void test_s27(void)
{
    static const uint32_t t[] = { 0, 384, 768, 1152 };
    static const uint8_t k[] = { 60, 70, 70, 80 };
    song_abcd(0);
    run_to(400);
    CHECK_EQ(engine_row(&eng), 1);
    engine_select_pattern(&eng, 48);
    CHECK_EQ(engine_edit_pattern(&eng), 48);
    CHECK_EQ(engine_play_pattern(&eng), 16);
    CHECK_EQ(engine_queued(&eng), ENGINE_NONE);
    run_to(5000);
    expect_step1_ons(t, k, 4, __LINE__);
    CHECK(!engine_playing(&eng));
    CHECK_EQ(engine_now(&eng), 1536);   /* the song stopped there */
    CHECK_BALANCED();
}

/* S28: playing row 2 (B1 x2) of A1, B1, C1, D1; row 4 moves to position 3: B1 finishes its 2 repeats, then D1, then C1 */
static void test_s28(void)
{
    static const uint32_t t[] = { 0, 384, 768, 1152, 1536 };
    static const uint8_t k[] = { 60, 70, 70, 90, 80 };
    song_abcd(1);
    run_to(400);
    CHECK_EQ(engine_song_move(&eng, 3, 2), ENGINE_OK);
    CHECK_EQ(engine_row(&eng), 1);
    run_to(5000);
    expect_step1_ons(t, k, 5, __LINE__);
    CHECK_EQ(engine_now(&eng), 1920);
    CHECK_BALANCED();
    /* moving the playing row itself: it finishes, then the row after its new place */
    song_abcd(1);
    run_to(400);
    CHECK_EQ(engine_song_move(&eng, 1, 3), ENGINE_OK);   /* A1 C1 D1 B1 */
    CHECK_EQ(engine_row(&eng), 3);
    run_to(5000);
    {
        static const uint32_t t2[] = { 0, 384, 768 };
        static const uint8_t k2[] = { 60, 70, 70 };
        expect_step1_ons(t2, k2, 3, __LINE__);   /* B1 was the last row now: the song ends after it */
    }
    CHECK_EQ(engine_now(&eng), 1152);
    CHECK_BALANCED();
}

/* R20 insert / duplicate while playing: rows before the playing row shift it; the duplicate of the playing row plays
 * after it, from step 1 */
static void test_insert_duplicate(void)
{
    static const uint32_t t[] = { 0, 384, 768, 1152, 1536, 1920 };
    static const uint8_t k[] = { 60, 70, 70, 70, 70, 80 };
    song_abcd(0);
    run_to(400);
    CHECK_EQ(engine_song_insert(&eng, 0, 48, 1), ENGINE_OK);   /* D1 A1 B1 C1 */
    CHECK_EQ(engine_row(&eng), 2);
    CHECK_EQ(engine_song_duplicate(&eng, 2), ENGINE_OK);       /* D1 A1 B1 B1 C1 */
    CHECK_EQ(engine_row(&eng), 2);
    run_to(5000);
    expect_step1_ons(t, k, 6, __LINE__);
    CHECK_EQ(engine_now(&eng), 2304);
    CHECK_BALANCED();
    /* a row inserted right after the playing row plays next */
    song_abcd(0);
    run_to(400);
    engine_song_insert(&eng, 2, 48, 1);   /* A1 B1 D1 C1 */
    run_to(5000);
    {
        static const uint32_t t2[] = { 0, 384, 768, 1152, 1536 };
        static const uint8_t k2[] = { 60, 70, 70, 90, 80 };
        expect_step1_ons(t2, k2, 5, __LINE__);
    }
    CHECK_BALANCED();
}

/* S29: playing row 2 (B1, here x2) of A1, B1, C1 is deleted: B1 plays to the end of its current pattern length,
 * then C1 starts at step 1 with no gap */
static void test_s29(void)
{
    static const uint32_t t[] = { 0, 384, 744, 768 };
    static const uint8_t k[] = { 60, 70, 71, 80 };
    song_abcd(0);
    model_synth_add_note(&proj, 16, 15, 71, 100, 4);
    run_to(484);
    CHECK_EQ(engine_song_delete(&eng, 1), ENGINE_OK);
    CHECK_EQ(engine_play_pattern(&eng), 16);
    run_to(768);
    {
        int from = nlg;
        static const exp_t x[] = { {768, OFF, SY, 71}, {768, ON, SY, 80} };
        run_to(769);
        EXPECT_LOG(x, from);
    }
    CHECK_EQ(engine_row(&eng), 1);
    CHECK_EQ(engine_play_pattern(&eng), 32);
    CHECK_EQ(engine_part_step(&eng, SY), 0);
    run_to(5000);
    expect_step1_ons(t, k, 4, __LINE__);
    CHECK_EQ(engine_now(&eng), 1152);
    CHECK_BALANCED();
    /* deleting a row before the playing row keeps the order */
    song_abcd(0);
    run_to(400);
    engine_song_delete(&eng, 0);   /* B1 C1 */
    CHECK_EQ(engine_row(&eng), 0);
    run_to(5000);
    {
        static const uint32_t t2[] = { 0, 384, 768, 1152 };
        static const uint8_t k2[] = { 60, 70, 70, 80 };
        expect_step1_ons(t2, k2, 4, __LINE__);
    }
    /* deleting the playing last row ends the song at the end of its pattern */
    reset();
    model_synth_add_note(&proj, 16, 0, 70, 100, 1);
    engine_song_add(&eng, 0, 1);
    engine_song_add(&eng, 16, 3);
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    engine_start(&eng);
    run_to(400);
    engine_song_delete(&eng, 1);
    run_to(767);
    CHECK(engine_playing(&eng));
    run_to(769);
    CHECK(!engine_playing(&eng));
    CHECK_EQ(engine_now(&eng), 768);
    CHECK_EQ(count_on(SY, 70, 0, 5000), 1);
    CHECK_BALANCED();
}

/* S31: clearing the playing pattern stops its sounding notes at once and it plays silence; a paste over it does the same */
static void test_s31(void)
{
    static const exp_t x[] = { {0, ON, SY, 60}, {24, ON, SY, 62}, {50, OFF, SY, 60}, {50, OFF, SY, 62} };
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 16);
    model_synth_add_note(&proj, 0, 1, 62, 100, 16);
    model_drum_set_hit(&proj, 0, 8, 3, 100, 0);
    engine_start(&eng);
    run_to(50);
    CHECK_EQ(engine_ledger_count(&eng), 2);
    CHECK_EQ(engine_clear_pattern(&eng, 0), ENGINE_OK);
    CHECK_EQ(engine_ledger_count(&eng), 0);
    run_to(50 + 3 * 384);
    EXPECT_LOG(x, 0);
    CHECK(engine_playing(&eng));
    engine_stop(&eng);
    CHECK_BALANCED();

    /* paste over the playing pattern: release at once, new content from the next step that plays it */
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 16);
    model_synth_add_note(&proj, 16, 4, 70, 100, 1);
    model_pattern_copy(&proj, 16, &clip);
    engine_start(&eng);
    run_to(50);
    CHECK_EQ(engine_paste(&eng, &clip, 0), ENGINE_OK);
    CHECK_EQ(nlg, 2);
    CHECK_EQ(lg[1].type, OFF); CHECK_EQ(lg[1].t, 50); CHECK_EQ(lg[1].key, 60);
    run_to(97);
    CHECK_EQ(nlg, 3);
    CHECK_EQ(lg[2].type, ON); CHECK_EQ(lg[2].t, 96); CHECK_EQ(lg[2].key, 70);
    /* paste or clear of another pattern does not touch the sounding notes */
    model_synth_add_note(&proj, 0, 5, 72, 100, 8);
    run_to(121);
    CHECK_EQ(engine_ledger_count(&eng), 1);
    engine_clear_pattern(&eng, 5);
    engine_paste(&eng, &clip, 6);
    CHECK_EQ(engine_ledger_count(&eng), 1);
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* ================= P3-A4 ================= */

/* S15: a note of 8 steps plays; STOP before it ends releases exactly that note (by ID, not by pitch or octave) */
static void test_s15(void)
{
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 8);
    engine_start(&eng);
    run_to(100);
    CHECK_EQ(nlg, 1);
    engine_stop(&eng);
    CHECK_EQ(nlg, 2);
    CHECK_EQ(lg[1].type, OFF); CHECK_EQ(lg[1].t, 100); CHECK_EQ(lg[1].key, 60);
    CHECK_EQ(lg[1].id, lg[0].id); CHECK_EQ(lg[1].handle, 5000 + (int32_t)lg[0].id);
    CHECK_EQ(engine_ledger_count(&eng), 0);
    run(1000);
    CHECK_EQ(nlg, 2);
    CHECK_BALANCED();
}

/* S17 (spec 5c): steps 1 and 2 hold C4 with length 2: the first C4 stops when step 2 starts (same-key retrigger), the
 * second stops at the end of its own length; IDs stay distinct and no C4 sounds after step 3 */
static void test_s17(void)
{
    static const exp_t x[] = { {0, ON, SY, 60}, {24, OFF, SY, 60}, {24, ON, SY, 60}, {72, OFF, SY, 60} };
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 2);
    model_synth_add_note(&proj, 0, 1, 60, 100, 2);
    engine_start(&eng);
    run_to(73);
    EXPECT_LOG(x, 0);
    CHECK(lg[0].id != lg[2].id);
    CHECK_EQ(lg[1].id, lg[0].id);   /* the first C4's note-off comes before the second C4's note-on */
    CHECK_EQ(lg[3].id, lg[2].id);
    CHECK_EQ(engine_ledger_count(&eng), 0);   /* no C4 sounds after step 3 (ends at tick 72) */
    run_to(384);
    CHECK_EQ(nlg, 4);
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* same-key retrigger for drum pads and across a pattern loop; other keys are not touched */
static void test_retrigger(void)
{
    static const exp_t x[] = {
        {0, ON, SY, 60}, {0, ON, SY, 64}, {0, ON, DR, 3},
        {12, OFF, DR, 3}, {12, ON, DR, 3},                 /* drum 1/32: pad 3 on steps 1 and 2 */
        {24, OFF, DR, 3},
        {48, OFF, SY, 60}, {48, ON, SY, 60},               /* 60 again on step 3 while the first 60 sounds */
        {72, OFF, SY, 60}, {96, OFF, SY, 64} };
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 8);
    model_synth_add_note(&proj, 0, 0, 64, 100, 4);
    model_synth_add_note(&proj, 0, 2, 60, 90, 1);
    model_set_part_res(&proj, 0, DR, MODEL_RES_32);
    model_drum_set_hit(&proj, 0, 0, 3, 100, 0);
    model_drum_set_hit(&proj, 0, 1, 3, 80, 5);
    engine_start(&eng);
    run_to(100);
    EXPECT_LOG(x, 0);
    CHECK_EQ(lg[4].vel, 80); CHECK_EQ(lg[4].off, 5);
    CHECK_EQ(lg[7].vel, 90);
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* events carry the part, and the fields each part needs (spec 5c routing) */
static void test_event_fields(void)
{
    int i;
    reset();
    model_synth_add_note(&proj, 0, 0, 61, 33, 1);
    model_drum_set_hit(&proj, 0, 0, 23, 44, -7);
    engine_start(&eng);
    run_to(30);
    CHECK_EQ(nlg, 4);
    CHECK_EQ(lg[0].type, ON); CHECK_EQ(lg[0].part, SY); CHECK_EQ(lg[0].key, 61); CHECK_EQ(lg[0].vel, 33);
    CHECK_EQ(lg[0].off, 0);
    CHECK_EQ(lg[1].type, ON); CHECK_EQ(lg[1].part, DR); CHECK_EQ(lg[1].key, 23); CHECK_EQ(lg[1].vel, 44);
    CHECK_EQ(lg[1].off, -7);
    CHECK_EQ(lg[2].type, OFF); CHECK_EQ(lg[2].part, SY); CHECK_EQ(lg[2].key, 61);
    CHECK_EQ(lg[3].type, OFF); CHECK_EQ(lg[3].part, DR); CHECK_EQ(lg[3].key, 23);
    for (i = 0; i < 4; i++) CHECK_EQ(lg[i].t, i < 2 ? 0u : 24u);
    /* a synth pitch and a drum pad with the same number are different keys */
    reset();
    model_synth_add_note(&proj, 0, 0, 5, 100, 4);
    model_drum_set_hit(&proj, 0, 1, 5, 100, 0);
    engine_start(&eng);
    run_to(30);
    CHECK_EQ(nlg, 2);
    CHECK_EQ(engine_ledger_count(&eng), 2);
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* 10 overlapping synth notes (more than the 6 voices, R16): one note-off each, at their ends and on stop */
static void test_overlap10(void)
{
    static const uint8_t keys[10] = { 60, 62, 64, 65, 67, 69, 71, 72, 74, 76 };
    int i, from;
    reset();
    for (i = 0; i < 10; i++) model_synth_add_note(&proj, 0, i < 4 ? 0 : (i < 8 ? 1 : 2), keys[i], 100, 16);
    engine_start(&eng);
    run_to(200);
    CHECK_EQ(nlg, 10);
    CHECK_EQ(engine_ledger_count(&eng), 10);
    for (i = 0; i < 10; i++) {
        CHECK_EQ(lg[i].type, ON); CHECK_EQ(lg[i].key, keys[i]);
        CHECK_EQ(lg[i].t, i < 4 ? 0u : (i < 8 ? 24u : 48u));
    }
    engine_stop(&eng);
    CHECK_EQ(nlg, 20);
    for (i = 0; i < 10; i++) {   /* oldest first, all at the stop tick */
        CHECK_EQ(lg[10 + i].type, OFF); CHECK_EQ(lg[10 + i].t, 200); CHECK_EQ(lg[10 + i].id, lg[i].id);
    }
    CHECK_BALANCED();

    /* the same notes running to their own ends across the pattern loop */
    reset();
    for (i = 0; i < 10; i++) model_synth_add_note(&proj, 0, i < 4 ? 0 : (i < 8 ? 1 : 2), keys[i], 100, 16);
    engine_start(&eng);
    run_to(384);
    from = nlg;
    run_to(433);
    {
        static const exp_t x[] = {
            {384, OFF, SY, 60}, {384, OFF, SY, 62}, {384, OFF, SY, 64}, {384, OFF, SY, 65},
            {384, ON, SY, 60}, {384, ON, SY, 62}, {384, ON, SY, 64}, {384, ON, SY, 65},
            {408, OFF, SY, 67}, {408, OFF, SY, 69}, {408, OFF, SY, 71}, {408, OFF, SY, 72},
            {408, ON, SY, 67}, {408, ON, SY, 69}, {408, ON, SY, 71}, {408, ON, SY, 72},
            {432, OFF, SY, 74}, {432, OFF, SY, 76}, {432, ON, SY, 74}, {432, ON, SY, 76} };
        EXPECT_LOG(x, from);
    }
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* pattern change releases the notes of the old pattern (R13) */
static void test_pattern_change_release(void)
{
    static const exp_t x[] = { {0, ON, SY, 60}, {0, ON, DR, 5}, {24, OFF, DR, 5}, {384, OFF, SY, 60}, {384, ON, SY, 70} };
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 32);
    model_drum_set_hit(&proj, 0, 0, 5, 90, -12);
    model_synth_add_note(&proj, 1, 0, 70, 100, 1);
    engine_start(&eng);
    run_to(10);
    CHECK_EQ(lg[1].vel, 90);
    CHECK_EQ(lg[1].off, -12);
    engine_select_pattern(&eng, 1);
    run_to(385);
    EXPECT_LOG(x, 0);
    engine_stop(&eng);
    CHECK_BALANCED();
}

/* synth slot change releases synth notes only; drum hits keep their length (S16 engine part); ledger clear */
static void test_release_part_and_clear(void)
{
    static const exp_t x[] = { {0, ON, SY, 60}, {0, ON, DR, 2}, {5, OFF, SY, 60}, {24, OFF, DR, 2} };
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 8);
    model_drum_set_hit(&proj, 0, 0, 2, 100, 0);
    engine_start(&eng);
    run_to(5);
    engine_release_part(&eng, SY);
    run_to(30);
    EXPECT_LOG(x, 0);
    engine_stop(&eng);
    CHECK_BALANCED();

    /* after a core voice reset the ledger is cleared without note-offs */
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 8);
    engine_start(&eng);
    run_to(5);
    engine_ledger_clear(&eng);
    CHECK_EQ(engine_ledger_count(&eng), 0);
    engine_stop(&eng);
    CHECK_EQ(nlg, 1);
}

/* the ledger bound: at most one note per key, so 128 synth pitches + 24 pads fill it exactly and never overflow, even
 * when a resolution change makes old notes outlive their step's next play */
static void test_ledger_bound(void)
{
    int s_, i, ons_n = 0;
    reset();
    model_set_part_len(&proj, 0, SY, 32);
    model_set_part_res(&proj, 0, SY, MODEL_RES_32);
    for (s_ = 0; s_ < 32; s_++) for (i = 0; i < 4; i++) model_synth_add_note(&proj, 0, s_, s_ * 4 + i, 100, 64);
    for (i = 0; i < MODEL_PADS; i++) model_drum_set_hit(&proj, 0, 0, i, 100, 0);
    model_set_part_len(&proj, 0, DR, 1);
    model_set_part_res(&proj, 0, DR, MODEL_RES_8);
    engine_start(&eng);
    run_to(32 * 12);
    CHECK_EQ(engine_ledger_count(&eng), 128 + 24);
    CHECK_EQ(max_ledger, ENGINE_LEDGER);
    model_set_part_res(&proj, 0, SY, MODEL_RES_8);   /* new notes last 64 x 48 ticks */
    run_to(5000);
    CHECK(max_ledger <= ENGINE_LEDGER);
    engine_stop(&eng);
    for (i = 0; i < nlg; i++) ons_n += lg[i].type == ON;
    CHECK_EQ(nlg, 2 * ons_n);
    CHECK_BALANCED();
}

/* ================= P3-A5 ================= */

/* S5: step 5 holds a chord with chance 50: over 100 cycles it sounds in 35..65 cycles, for each of 20 seeds */
static int chord_cycles(uint32_t seed, int chance)
{
    int n60;
    reset();
    model_synth_add_note(&proj, 0, 4, 60, 100, 1);
    model_synth_add_note(&proj, 0, 4, 64, 100, 1);
    model_synth_add_note(&proj, 0, 4, 67, 100, 1);
    model_set_step_chance(&proj, 0, SY, 4, chance);
    engine_set_seed(&eng, seed);
    engine_start(&eng);
    run_to(100 * 384);
    engine_stop(&eng);
    n60 = count_on(SY, 60, 0, 100 * 384);
    CHECK_EQ(count_on(SY, 64, 0, 100 * 384), n60);   /* the whole chord or nothing */
    CHECK_EQ(count_on(SY, 67, 0, 100 * 384), n60);
    CHECK_BALANCED();
    return n60;
}

static void test_s5(void)
{
    uint32_t seed;
    int n, lo = 100, hi = 0, first;
    for (seed = 1; seed <= 20; seed++) {
        n = chord_cycles(seed * 2654435761u, 50);
        CHECK(n >= 35 && n <= 65);
        if (n < lo) lo = n;
        if (n > hi) hi = n;
    }
    printf("S5: chance 50 over 100 cycles, 20 seeds: %d..%d cycles\n", lo, hi);
    first = chord_cycles(12345, 50);
    CHECK_EQ(chord_cycles(12345, 50), first);     /* deterministic for a seed */
    CHECK_EQ(chord_cycles(1, 100), 100);
    n = chord_cycles(1, 1);
    CHECK(n <= 5);
    /* drum steps use the same rule */
    reset();
    model_drum_set_hit(&proj, 0, 0, 0, 100, 0);
    model_drum_set_hit(&proj, 0, 0, 1, 100, 0);
    model_set_step_chance(&proj, 0, DR, 0, 50);
    engine_set_seed(&eng, 99);
    engine_start(&eng);
    run_to(100 * 384);
    n = count_on(DR, 0, 0, 100 * 384);
    CHECK(n >= 35 && n <= 65);
    CHECK_EQ(count_on(DR, 1, 0, 100 * 384), n);
}

/* ================= review fixes ================= */

/* F2: forget one part's notes without note-offs; count per part */
static void test_forget_part(void)
{
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 8);
    model_synth_add_note(&proj, 0, 0, 64, 100, 8);
    model_drum_set_hit(&proj, 0, 0, 2, 100, 0);
    model_set_part_res(&proj, 0, DR, MODEL_RES_8);
    engine_start(&eng);
    run_to(5);
    CHECK_EQ(engine_ledger_count_part(&eng, SY), 2);
    CHECK_EQ(engine_ledger_count_part(&eng, DR), 1);
    CHECK_EQ(engine_ledger_count(&eng), 3);
    engine_ledger_forget_part(&eng, SY);     /* e.g. the core released the synth notes on a slot change */
    CHECK_EQ(engine_ledger_count_part(&eng, SY), 0);
    CHECK_EQ(engine_ledger_count_part(&eng, DR), 1);
    CHECK_EQ(nlg, 3);                        /* no note-off emitted */
    run_to(49);
    CHECK_EQ(nlg, 4);                        /* the drum hit still ends at its own length (tick 48) */
    CHECK_EQ(lg[3].type, OFF); CHECK_EQ(lg[3].part, DR); CHECK_EQ(lg[3].t, 48);
    engine_ledger_forget_part(&eng, 7);      /* bad part: nothing */
    engine_stop(&eng);
    CHECK_EQ(nlg, 4);
    CHECK_EQ(engine_ledger_count_part(&eng, DR), 0);
}

/* F3: the handle returned at note-on comes back unchanged with the note-off, even after the routing settings
 * (MIDI channel) changed in between; a note-on handle of -1 still gets its note-off, carrying -1 */
static int32_t route_handle[2048];
static int32_t emit_route(void *ctx, const engine_event_t *ev)
{
    int32_t h;
    (void)ctx;
    if (ev->id >= 2048) return -1;
    if (ev->type == OFF) { CHECK_EQ(ev->handle, route_handle[ev->id]); return 0; }
    if (ev->part == DR && ev->key == 23) h = ENGINE_HANDLE_NONE;   /* "did not sound" */
    else h = (int32_t)((model_midi_channel(&proj, ev->part) << 16) | (int32_t)ev->key);
    route_handle[ev->id] = h;
    return h;
}

static void test_handle_routing(void)
{
    static ev_t o[8];
    reset();
    engine_init(&eng, &proj, emit_route, &eng);
    model_synth_add_note(&proj, 0, 0, 60, 100, 8);
    model_drum_set_hit(&proj, 0, 0, 23, 100, 0);
    model_set_midi_channel(&proj, SY, 3);
    engine_start(&eng);
    run_to(10);
    CHECK_EQ(route_handle[1], (3 << 16) | 60);
    CHECK_EQ(route_handle[2], ENGINE_HANDLE_NONE);
    model_set_midi_channel(&proj, SY, 12);   /* changed while the note sounds */
    run_to(200);                             /* drum note-off (handle -1) at 24, synth note-off at 192 */
    engine_stop(&eng);
    /* the same with the logging fixture: every note-off has its note-on's handle */
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 8);
    engine_start(&eng);
    run_to(100);
    model_set_midi_channel(&proj, SY, MODEL_MIDI_OFF);
    engine_stop(&eng);
    CHECK_EQ(ons(SY, o, 8), 1);
    CHECK_EQ(lg[1].handle, 5000 + (int32_t)lg[0].id);
    CHECK_BALANCED();
}

/* F7: the start row follows its row through song edits while stopped */
static void test_start_row_edits(void)
{
    int i;
    reset();
    for (i = 0; i < 5; i++) { model_synth_add_note(&proj, i, 0, 60 + i, 100, 1); engine_song_add(&eng, i, 1); }
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    CHECK_EQ(engine_set_start_row(&eng, 2), ENGINE_OK);   /* row of pattern 2 */
    CHECK_EQ(engine_row(&eng), 2);
    engine_song_delete(&eng, 0);                          /* 1 2 3 4 */
    CHECK_EQ(engine_row(&eng), 1);
    engine_song_insert(&eng, 0, 9, 1);                    /* 9 1 2 3 4 */
    CHECK_EQ(engine_row(&eng), 2);
    engine_song_insert(&eng, 4, 8, 1);                    /* 9 1 2 3 8 4: after it, no change */
    CHECK_EQ(engine_row(&eng), 2);
    engine_song_move(&eng, 2, 5);                         /* 9 1 3 8 4 2: the start row moved itself */
    CHECK_EQ(engine_row(&eng), 5);
    engine_song_move(&eng, 0, 5);                         /* 1 3 8 4 2 9 */
    CHECK_EQ(engine_row(&eng), 4);
    engine_song_move(&eng, 5, 0);                         /* 9 1 3 8 4 2 */
    CHECK_EQ(engine_row(&eng), 5);
    CHECK_EQ(model_song_pattern(&proj, engine_row(&eng)), 2);
    engine_song_delete(&eng, 5);                          /* deleting the start row (last): clamps to the new last */
    CHECK_EQ(engine_row(&eng), 4);
    engine_song_duplicate(&eng, 0);                       /* 9 9 1 3 8 4 */
    CHECK_EQ(engine_row(&eng), 5);
    engine_start(&eng);
    run_to(1);
    CHECK_EQ(lg[0].key, 64);                              /* pattern 4 */
    engine_stop(&eng);
    while (model_song_count(&proj)) engine_song_delete(&eng, 0);
    CHECK_EQ(engine_row(&eng), 0);
    CHECK_EQ(engine_start(&eng), ENGINE_ERR_EMPTY_SONG);
}

/* F7: after the playing row was deleted, a row inserted at its place plays next; one inserted before does not */
static void test_row_gone_insert(void)
{
    static const uint32_t t[] = { 0, 384, 768, 1152 };
    static const uint8_t k[] = { 60, 70, 90, 80 };
    song_abcd(0);
    run_to(400);
    engine_song_delete(&eng, 1);              /* A1 C1, B1 finishes its pattern length */
    engine_song_insert(&eng, 1, 48, 1);       /* A1 D1 C1: D1 is at the deleted row's place */
    CHECK_EQ(engine_row(&eng), 1);
    run_to(5000);
    expect_step1_ons(t, k, 4, __LINE__);
    CHECK_BALANCED();
    song_abcd(0);
    run_to(400);
    engine_song_delete(&eng, 1);              /* A1 C1 */
    engine_song_insert(&eng, 0, 48, 1);       /* D1 A1 C1: before it, C1 still follows */
    CHECK_EQ(engine_row(&eng), 2);
    run_to(5000);
    {
        static const uint32_t t2[] = { 0, 384, 768 };
        static const uint8_t k2[] = { 60, 70, 80 };
        expect_step1_ons(t2, k2, 3, __LINE__);
    }
}

/* F7: synth skip-once, the 16-entry cap, bad arguments, and stale skips dropped on a pattern or row change */
static void test_skips(void)
{
    uint32_t t[8];
    int i;
    reset();
    model_synth_add_note(&proj, 0, 2, 60, 100, 1);
    model_synth_add_note(&proj, 0, 2, 64, 100, 1);
    engine_start(&eng);
    CHECK_EQ(engine_skip_once(&eng, SY, 2, 60), ENGINE_OK);
    run_to(800);
    CHECK_EQ(on_ticks(SY, 60, t, 8), 1); CHECK_EQ(t[0], 384 + 48);   /* skipped once, then each cycle */
    CHECK_EQ(on_ticks(SY, 64, t, 8), 2); CHECK_EQ(t[0], 48);
    for (i = 0; i < ENGINE_SKIPS; i++) CHECK_EQ(engine_skip_once(&eng, SY, 40, i), ENGINE_OK);
    CHECK_EQ(engine_skip_once(&eng, SY, 40, 99), ENGINE_ERR_ARG);   /* full */
    engine_stop(&eng);
    CHECK_EQ(engine_skip_once(&eng, DR, 0, 24), ENGINE_ERR_ARG);
    CHECK_EQ(engine_skip_once(&eng, SY, 0, 128), ENGINE_ERR_ARG);
    CHECK_EQ(engine_skip_once(&eng, SY, 64, 1), ENGINE_ERR_ARG);
    CHECK_EQ(engine_skip_once(&eng, 2, 0, 1), ENGINE_ERR_ARG);
    CHECK_EQ(engine_skip_once(&eng, DR, 0, 23), ENGINE_OK);         /* a stop dropped the full list */

    /* pattern change: a skip for step 4 that pattern 0 never reached is dropped; pattern 1 plays its step 4 */
    reset();
    model_synth_add_note(&proj, 0, 3, 50, 100, 1);
    model_synth_add_note(&proj, 1, 3, 50, 100, 1);
    engine_start(&eng);
    run_to(80);
    engine_select_pattern(&eng, 1);
    CHECK_EQ(engine_skip_once(&eng, SY, 3, 50), ENGINE_OK);
    run_to(900);
    CHECK_EQ(on_ticks(SY, 50, t, 8), 3);
    CHECK_EQ(t[0], 72); CHECK_EQ(t[1], 384 + 72); CHECK_EQ(t[2], 768 + 72);
    engine_stop(&eng);

    /* row change: same */
    reset();
    model_synth_add_note(&proj, 0, 3, 50, 100, 1);
    engine_song_add(&eng, 0, 1);
    engine_song_add(&eng, 0, 1);
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    engine_start(&eng);
    run_to(80);
    engine_skip_once(&eng, SY, 3, 50);
    run_to(800);
    CHECK_EQ(on_ticks(SY, 50, t, 8), 2);
    CHECK_EQ(t[0], 72); CHECK_EQ(t[1], 384 + 72);
}

/* F1: a damaged project plays sanely, with or without model_validate */
static void test_damaged_project(void)
{
    static ev_t o[128];
    int i, n;
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 1);
    model_synth_add_note(&proj, 5, 0, 65, 100, 1);
    proj.song.count = 200;                         /* past the 64 rows */
    for (i = 0; i < MODEL_MAX_ROWS; i++) { proj.song.row[i][0] = 0; proj.song.row[i][1] = 0; }
    proj.song.row[0][0] = 5;
    proj.song.row[1][0] = 250;                     /* names no pattern */
    proj.song.row[1][1] = 200;                     /* repeats past 16 */
    proj.song.loop = 9;
    proj.pat[0].synth[0][10] = 0xFF;               /* chance field 127 (and the unused top bit) */
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    CHECK_EQ(model_song_count(&proj), 64);
    CHECK_EQ(model_song_pattern(&proj, 1), MODEL_ERR);
    CHECK_EQ(model_song_repeats(&proj, 1), 16);
    CHECK_EQ(model_song_loop(&proj), 1);
    CHECK_EQ(model_step_chance(&proj, 0, SY, 0), 1);
    /* without validate: row 2 (bad pattern) plays pattern A1 for 16 repeats, nothing leaves the struct (ASan) */
    CHECK_EQ(engine_set_start_row(&eng, 63), ENGINE_OK);
    CHECK_EQ(engine_start(&eng), ENGINE_OK);
    run_to(385);
    CHECK_EQ(engine_row(&eng), 0);                 /* loop on: back to row 1 after row 64 */
    CHECK_EQ(engine_play_pattern(&eng), 5);
    engine_set_start_row(&eng, 0);
    engine_stop(&eng);
    CHECK_BALANCED();
    /* with validate: the bad row is dropped, the rest stays */
    CHECK_EQ(model_validate(&proj), 1);
    CHECK_EQ(model_validate(&proj), 0);
    CHECK_EQ(model_song_count(&proj), 63);
    CHECK_EQ(model_song_pattern(&proj, 0), 5);
    CHECK_EQ(model_song_pattern(&proj, 1), 0);
    for (i = 1; i < 63; i++) proj.song.row[i][0] = 1;   /* empty pattern B: silence */
    model_song_set_loop(&proj, 0);
    nlg = 0;
    engine_start(&eng);
    run_to(100000);
    CHECK(!engine_playing(&eng));
    CHECK_EQ(engine_now(&eng), 63 * 384);
    n = ons(SY, o, 128);
    CHECK_EQ(n, 1);
    CHECK_EQ(o[0].key, 65);
    CHECK_BALANCED();
}

/* N2 (p6): the playing row (B1 x1) is deleted and a row is inserted at that same position: the inserted row plays
 * next, at the end of the current pattern length */
static void test_delete_then_insert_same_pos(void)
{
    reset();
    model_synth_add_note(&proj, 0, 0, 60, 100, 1);
    model_synth_add_note(&proj, 16, 0, 70, 100, 1);
    model_synth_add_note(&proj, 32, 0, 80, 100, 1);
    model_synth_add_note(&proj, 48, 0, 90, 100, 1);
    engine_song_add(&eng, 0, 1);
    engine_song_add(&eng, 16, 1);
    engine_song_add(&eng, 32, 1);
    engine_set_mode(&eng, ENGINE_MODE_SONG);
    engine_start(&eng);
    run_to(500);
    CHECK_EQ(engine_play_pattern(&eng), 16);
    CHECK_EQ(engine_song_delete(&eng, 1), ENGINE_OK);         /* A1 C1 */
    CHECK_EQ(engine_song_insert(&eng, 1, 48, 1), ENGINE_OK);  /* A1 D1 C1 */
    run_to(768);
    CHECK_EQ(engine_play_pattern(&eng), 16);                  /* B1 plays to its end */
    run_to(769);
    CHECK_EQ(engine_play_pattern(&eng), 48);                  /* then D1 */
    CHECK_EQ(engine_row(&eng), 1);
    CHECK_EQ(lg[nlg - 1].type, ON); CHECK_EQ(lg[nlg - 1].t, 768); CHECK_EQ(lg[nlg - 1].key, 90);
    run_to(1153);
    CHECK_EQ(engine_play_pattern(&eng), 32);                  /* then C1 */
    CHECK_EQ(count_on(SY, 80, 1152, 1153), 1);
    engine_stop(&eng);
    CHECK_BALANCED();
}

int main(void)
{
    printf("sizeof(engine_t) = %u bytes\n", (unsigned)sizeof(engine_t));
    test_s3();
    test_resolutions();
    test_s37();
    test_s7();
    test_s8();
    test_s11();
    test_s12();
    test_s30();
    test_loop();
    test_s25();
    test_s26();
    test_s27();
    test_s28();
    test_insert_duplicate();
    test_s29();
    test_s31();
    test_s15();
    test_s17();
    test_retrigger();
    test_event_fields();
    test_overlap10();
    test_pattern_change_release();
    test_release_part_and_clear();
    test_ledger_bound();
    test_s5();
    test_forget_part();
    test_handle_routing();
    test_start_row_edits();
    test_row_gone_insert();
    test_skips();
    test_damaged_project();
    test_delete_then_insert_same_pos();
    return TEST_DONE();
}
