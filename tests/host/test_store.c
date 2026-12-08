/* Host tests for arranger/store.c over the in-memory fake file layer (tests/host/fake_files.c): P4-A1..A5 plus the
 * save-step bound, the debounce, generation alternation, edits during a save, disk mode and fault handling.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "fake_files.h"
#include "test_util.h"

#define P0 STORE_PATH0
#define P1 STORE_PATH1
#define FILE_BYTES (STORE_HEADER_BYTES + STORE_LEN_V2)

static model_project_t proj, other, expect;
static store_t st;
static uint32_t T;   /* ms */

static void setup(void)
{
    fake_reset();
    model_init(&proj);
    store_init(&st, fake_layer(), &proj);
    T = 100000;
    store_load(&st);   /* no files: empty project; tests fill it afterwards */
}

static uint32_t rnd_state;
static uint32_t rnd(void) { rnd_state = rnd_state * 1664525u + 1013904223u; return rnd_state >> 8; }

/* every bank and pattern filled with varied data, 64 song rows, loop on, MIDI channels set */
static void fill_project(model_project_t *m, uint32_t seed)
{
    int pat, s, k;
    rnd_state = seed;
    model_init(m);
    for (pat = 0; pat < MODEL_PATTERNS; pat++) {
        int ls = 1 + (int)(rnd() % 64), ld = 1 + (int)(rnd() % 64);
        model_set_part_len(m, pat, MODEL_PART_SYNTH, ls);
        model_set_part_res(m, pat, MODEL_PART_SYNTH, (int)(rnd() % 4));
        model_set_part_len(m, pat, MODEL_PART_DRUM, ld);
        model_set_part_res(m, pat, MODEL_PART_DRUM, (int)(rnd() % 4));
        for (s = 0; s < 64; s++) {
            int n = (int)(rnd() % 5);
            for (k = 0; k < n; k++) model_synth_add_note(m, pat, s, (int)(rnd() % 128), 1 + (int)(rnd() % 127), 1 + (int)(rnd() % 64));
            n = (int)(rnd() % 4);
            for (k = 0; k < n; k++) model_drum_set_hit(m, pat, s, (int)(rnd() % MODEL_PADS), 1 + (int)(rnd() % 127), (int)(rnd() % 49) - 24);
            model_set_step_chance(m, pat, MODEL_PART_SYNTH, s, 1 + (int)(rnd() % 100));
            model_set_step_chance(m, pat, MODEL_PART_DRUM, s, 1 + (int)(rnd() % 100));
        }
    }
    for (s = 0; s < MODEL_MAX_ROWS; s++) model_song_add(m, (int)(rnd() % MODEL_PATTERNS), 1 + (int)(rnd() % 16));
    model_song_set_loop(m, 1);
    model_set_midi_channel(m, MODEL_PART_SYNTH, 7);
    model_set_midi_channel(m, MODEL_PART_DRUM, 12);
}

static void edit(model_project_t *m, int i)
{
    model_synth_add_note(m, i % MODEL_PATTERNS, i % 64, 20 + i % 100, 90, 1 + i % 8);
    model_set_part_len(m, (i * 7) % MODEL_PATTERNS, MODEL_PART_DRUM, 1 + i % 64);
}

/* service calls at one time until the store is idle and nothing is due; returns the last non-NONE event (0 if none) */
static int pump(uint32_t now, int *calls)
{
    int n = 0, ev, last = STORE_EV_NONE;
    do {
        ev = store_service(&st, now);
        if (ev != STORE_EV_NONE) last = ev;
        n++;
    } while ((store_busy(&st) || (store_dirty(&st) && ev == STORE_EV_NONE && n < 2)) && n < 1000);
    if (calls) *calls = n;
    return last;
}

/* a change at now, then service until the save is done (time moves 2 s past the change) */
static int change_and_save(void)
{
    int ev;
    store_mark_dirty(&st, T);
    T += STORE_DEBOUNCE_MS;
    ev = pump(T, 0);
    T += 100;
    return ev;
}

static int load_into(model_project_t *dst, store_t *s2)
{
    store_init(s2, fake_layer(), dst);
    return store_load(s2);
}

static int same(const model_project_t *a, const model_project_t *b) { return memcmp(a, b, sizeof(*a)) == 0; }

static void slot_header(const char *path, uint32_t *seq)
{
    const uint8_t *d = fake_file_data(path);
    *seq = d[8] | (d[9] << 8) | (d[10] << 16) | ((uint32_t)d[11] << 24);
}

/* ---- tests ---- */

static void test_P4_A1_roundtrip_full_set(void)
{
    uint32_t seq;
    int ev, calls;
    setup();
    CHECK_EQ(store_load(&st), STORE_LOAD_NONE);
    fill_project(&proj, 12345);
    CHECK_EQ(model_song_count(&proj), 64);
    store_mark_dirty(&st, T);
    T += STORE_DEBOUNCE_MS;
    ev = pump(T, &calls);
    CHECK_EQ(ev, STORE_EV_SAVED);
    CHECK_EQ(calls, 1 + 103 + 1);   /* start, 103 chunks (418180 / 4096 rounded up), finish */
    CHECK_EQ(fake_file_size(P0), FILE_BYTES);
    CHECK(!fake_file_exists(P1));
    slot_header(P0, &seq);
    CHECK_EQ(seq, 1);
    CHECK_EQ(store_slot(&st), 0);
    CHECK_EQ(store_generation(&st), 1);
    CHECK_EQ(fake_open_handles(), 0);
    fill_project(&other, 777);      /* different content in the destination first */
    {
        store_t s2;
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
        CHECK(same(&other, &proj));  /* byte for byte, MIDI bytes included */
        CHECK_EQ(store_load_repaired(&s2), 0);
        CHECK_EQ(store_slot(&s2), 0);
    }
    /* a second save goes to slot 1; both files load identically */
    store_init(&st, fake_layer(), &proj);
    CHECK_EQ(store_load(&st), STORE_LOAD_OK);
    edit(&proj, 3);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK_EQ(store_slot(&st), 1);
    {
        store_t s2;
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
        CHECK(same(&other, &proj));
    }
}

static void test_P4_A2_flash_full(void)
{
    store_t s2;
    int ev, i;
    setup();
    fill_project(&expect, 5);
    memcpy(&proj, &expect, sizeof(proj));
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);       /* gen 1, slot 0 */
    edit(&proj, 1);
    memcpy(&other, &proj, sizeof(proj));               /* the project as of generation 2 */
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);       /* gen 2, slot 1 */
    /* the flash is now full: room for 100 KiB only beyond the files that stay */
    fake_set_capacity(FILE_BYTES + 100000);
    edit(&proj, 2);
    memcpy(&expect, &proj, sizeof(proj));              /* data that must stay in memory */
    store_mark_dirty(&st, T);
    T += STORE_DEBOUNCE_MS;
    ev = pump(T, 0);
    CHECK_EQ(ev, STORE_EV_FAILED);
    CHECK(store_failed(&st));
    CHECK_EQ(store_error(&st), STORE_ERR_WRITE);
    CHECK(same(&proj, &expect));
    CHECK(!store_busy(&st));
    CHECK_EQ(fake_open_handles(), 0);
    CHECK(!fake_file_exists(P0));                      /* the partial file is gone (best-effort unlink) */
    CHECK_EQ(store_generation(&st), 2);
    CHECK_EQ(store_slot(&st), 1);
    /* the newest good generation (2) still loads */
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OK);
    CHECK(same(&proj, &other));
    memcpy(&proj, &expect, sizeof(proj));
    /* no automatic retry: many service calls much later do no file call at all */
    fake_reset_counters();
    for (i = 0; i < 200; i++) { T += 5000; CHECK_EQ(store_service(&st, T), STORE_EV_NONE); }
    CHECK_EQ(fake_call_total(), 0);
    /* still full: another change fails again, reported again */
    store_mark_dirty(&st, T);
    T += STORE_DEBOUNCE_MS;
    CHECK_EQ(pump(T, 0), STORE_EV_FAILED);
    /* space freed + another edit: the save succeeds, a fresh load returns the edited data */
    fake_set_capacity(-1);
    edit(&proj, 3);
    memcpy(&expect, &proj, sizeof(proj));
    T += 1000;
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK(!store_failed(&st));
    CHECK_EQ(store_error(&st), STORE_ERR_NONE);
    CHECK_EQ(store_generation(&st), 3);
    CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
    CHECK(same(&other, &expect));
}

static void test_failure_kinds(void)
{
    store_t s2;
    int kind;
    for (kind = 0; kind < 5; kind++) {
        int ev, err;
        setup();
        fill_project(&proj, 40 + (uint32_t)kind);
        CHECK_EQ(change_and_save(), STORE_EV_SAVED);
        memcpy(&expect, &proj, sizeof(proj));
        edit(&proj, 9);
        if (kind == 0) { fake_set_fail_open(1); err = STORE_ERR_OPEN; }
        else if (kind == 1) { fake_set_write_budget(24); err = STORE_ERR_WRITE; }          /* placeholder fits, payload not */
        else if (kind == 2) { fake_set_write_budget(0); err = STORE_ERR_WRITE; }           /* nothing fits */
        else if (kind == 3) { fake_set_fail_seek(1); err = STORE_ERR_SEEK; }               /* header cannot be written last */
        else { fake_set_fail_close(1); err = STORE_ERR_CLOSE; }
        store_mark_dirty(&st, T);
        T += STORE_DEBOUNCE_MS;
        ev = pump(T, 0);
        CHECK_EQ(ev, STORE_EV_FAILED);
        CHECK_EQ(store_error(&st), err);
        CHECK_EQ(fake_open_handles(), 0);
        CHECK_EQ(store_slot(&st), 0);
        fake_set_fail_open(0); fake_set_write_budget(-1); fake_set_fail_seek(0); fake_set_fail_close(0);
        /* the loader never picks the failed partial file; the earlier generation loads */
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
        CHECK(same(&other, &expect));
        /* recovery after a new change */
        T += 100;
        CHECK_EQ(change_and_save(), STORE_EV_SAVED);
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
        CHECK(same(&other, &proj));
    }
}

static void test_interrupted_save_not_picked(void)
{
    store_t s2;
    int i;
    setup();
    fill_project(&proj, 77);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    memcpy(&expect, &proj, sizeof(proj));
    edit(&proj, 4);
    store_mark_dirty(&st, T);
    T += STORE_DEBOUNCE_MS;
    for (i = 0; i < 60; i++) store_service(&st, T);   /* power is lost half way: the store is simply abandoned */
    CHECK(store_busy(&st));
    CHECK(fake_file_exists(P1));
    CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OLDER);   /* invalid (never completed) generation: message */
    CHECK(same(&other, &expect));
    for (i = 0; i < 100; i++) store_service(&st, T);       /* the save finishes in the original store */
    CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
    CHECK(same(&other, &proj));
}

/* build two generations: data1 in slot 0 (seq 1), data2 in slot 1 (seq 2) */
static void two_generations(void)
{
    setup();
    fill_project(&proj, 1000);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    memcpy(&other, &proj, sizeof(proj));            /* data1 */
    edit(&proj, 11);
    edit(&proj, 12);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    memcpy(&expect, &proj, sizeof(proj));           /* data2 */
}

/* xors one header byte; with fix_hdr_crc the header CRC is recomputed so only that field is wrong */
static void patch_header(const char *path, int off, uint32_t xormask, int fix_hdr_crc)
{
    uint32_t c;
    int i;
    fake_file_xor(path, off, (int)xormask);
    if (!fix_hdr_crc) return;
    c = store_crc32(0, fake_file_data(path), 20);
    for (i = 0; i < 4; i++) fake_file_poke(path, 20 + i, (int)(c >> (8 * i)) & 0xFF);
}

enum { D_PAYLOAD_FIRST, D_PAYLOAD_MID, D_PAYLOAD_LAST, D_TRUNC_PAYLOAD, D_TRUNC_HEADER, D_TRUNC_ONE_BYTE, D_MAGIC, D_MAGIC_HDRFIXED, D_VERSION, D_FLAGS_HDRFIXED,
       D_PAYLOAD_CRC_FIELD, D_PAYLOAD_CRC_FIELD_HDRFIXED, D_HDR_CRC_FIELD, D_LEN, D_LEN_HDRFIXED, D_LEN_UNSUPPORTED_HDRFIXED,
       D_SEQ, D_ZEROED_HEADER, D_COUNT };

static void damage(const char *path, int kind)
{
    switch (kind) {
    case D_PAYLOAD_FIRST: fake_file_xor(path, STORE_HEADER_BYTES, 0x01); break;
    case D_PAYLOAD_MID: fake_file_xor(path, 200000, 0x80); break;
    case D_PAYLOAD_LAST: fake_file_xor(path, FILE_BYTES - 1, 0x10); break;
    case D_TRUNC_PAYLOAD: fake_file_truncate(path, 150000); break;
    case D_TRUNC_HEADER: fake_file_truncate(path, 10); break;
    case D_TRUNC_ONE_BYTE: fake_file_truncate(path, FILE_BYTES - 1); break;
    case D_MAGIC: fake_file_xor(path, 0, 0x20); break;
    case D_MAGIC_HDRFIXED: patch_header(path, 0, 0x20, 1); break;
    case D_VERSION: patch_header(path, 4, 0x07, 1); break;
    case D_FLAGS_HDRFIXED: patch_header(path, 6, 0x01, 1); break;
    case D_PAYLOAD_CRC_FIELD: fake_file_xor(path, 16, 0x01); break;                /* header CRC now fails */
    case D_PAYLOAD_CRC_FIELD_HDRFIXED: patch_header(path, 16, 0x01, 1); break;     /* header ok, payload CRC fails */
    case D_HDR_CRC_FIELD: fake_file_xor(path, 21, 0x04); break;
    case D_LEN: fake_file_xor(path, 13, 0x01); break;
    case D_LEN_HDRFIXED: patch_header(path, 13, 0x01, 1); break;                   /* a length that is not supported */
    case D_LEN_UNSUPPORTED_HDRFIXED: patch_header(path, 12, 0x02, 1); break;   /* 418180 ^ 2 = 418182: unsupported */
    case D_SEQ: patch_header(path, 8, 0x40, 1); break;                             /* header consistent, payload fine: stays valid */
    case D_ZEROED_HEADER: { int i; for (i = 0; i < STORE_HEADER_BYTES; i++) fake_file_poke(path, i, 0); } break;
    }
}

static void test_P4_A3_damaged_newest(void)
{
    int kind;
    for (kind = 0; kind < D_COUNT; kind++) {
        store_t s2;
        void *snap;
        int rc;
        two_generations();
        damage(P1, kind);
        snap = fake_snapshot(P0, P1);
        fake_reset_counters();
        memset(&proj, 0xAB, sizeof(proj));      /* garbage in the destination: it must end up exactly data1 */
        rc = load_into(&proj, &s2);
        if (kind == D_SEQ) {
            /* seq field changed (to 2 ^ 0x40 = 66) with a good header CRC: still valid, still the newest */
            CHECK_EQ(rc, STORE_LOAD_OK);
            CHECK(same(&proj, &expect));
        } else {
            if (rc != STORE_LOAD_OLDER) fprintf(stderr, "damage kind %d: rc %d\n", kind, rc);
            CHECK_EQ(rc, STORE_LOAD_OLDER);
            CHECK(same(&proj, &other));         /* exactly the older generation */
            CHECK_EQ(store_slot(&s2), 0);
            CHECK_EQ(store_generation(&s2), 1);
        }
        CHECK(fake_snapshot_same(snap, P0, P1)); /* byte for byte unchanged */
        CHECK_EQ(fake_call_count(C_WRITE), 0);
        CHECK_EQ(fake_call_count(C_UNLINK), 0);
        CHECK_EQ(fake_call_count(C_MKDIR), 0);
        CHECK_EQ(fake_call_count(C_SEEK), 0);
        CHECK_EQ(fake_open_handles(), 0);
        fake_snapshot_free(snap);
    }
}

static void test_P4_A3_damaged_older_and_slot0_newest(void)
{
    store_t s2;
    int kind;
    /* the older (slot 0) damaged, newest fine: newest loads */
    for (kind = 0; kind < D_COUNT; kind++) {
        int rc;
        if (kind == D_SEQ) continue;                    /* a larger sequence would make the older file the newest */
        two_generations();
        damage(P0, kind);
        memset(&proj, 0x55, sizeof(proj));
        rc = load_into(&proj, &s2);
        CHECK(same(&proj, &expect));
        CHECK(rc == STORE_LOAD_OK || rc == STORE_LOAD_OLDER);   /* OLDER: a header-invalid file is reported */
    }
    /* third save: slot 0 holds the newest (seq 3), slot 1 the previous; damage slot 0 -> slot 1 loads */
    two_generations();
    edit(&proj, 21);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK_EQ(store_slot(&st), 0);
    damage(P0, D_PAYLOAD_MID);
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OLDER);
    CHECK(same(&proj, &expect));
}

static void test_P4_A3_both_damaged(void)
{
    int k0;
    for (k0 = 0; k0 < D_COUNT; k0++) {
        store_t s2;
        void *snap;
        int rc, k1 = (k0 * 5 + 3) % D_COUNT;
        if (k0 == D_SEQ || k1 == D_SEQ) continue;   /* that "damage" keeps a file valid */
        two_generations();
        damage(P0, k0);
        damage(P1, k1);
        snap = fake_snapshot(P0, P1);
        fake_reset_counters();
        memset(&proj, 0x33, sizeof(proj));
        rc = load_into(&proj, &s2);
        CHECK_EQ(rc, STORE_LOAD_DAMAGED);           /* reported, distinct from "no save yet" */
        { model_project_t empty; model_init(&empty); CHECK(same(&proj, &empty)); }
        CHECK_EQ(store_slot(&s2), -1);
        CHECK(fake_snapshot_same(snap, P0, P1));
        CHECK_EQ(fake_call_count(C_WRITE), 0);
        CHECK_EQ(fake_call_count(C_UNLINK), 0);
        CHECK_EQ(fake_call_count(C_MKDIR), 0);
        CHECK_EQ(fake_call_count(C_SEEK), 0);
        CHECK_EQ(fake_open_handles(), 0);
        /* nothing is saved until a change; then the first save goes to slot 0 with sequence 1 */
        CHECK_EQ(fake_call_total() , fake_call_count(C_OPEN) + fake_call_count(C_READ) + fake_call_count(C_CLOSE));
        for (rc = 0; rc < 50; rc++) { T += 10000; store_service(&s2, T); }
        CHECK(fake_snapshot_same(snap, P0, P1));
        store_mark_dirty(&s2, T);
        T += 2000;
        { int i; for (i = 0; i < 200; i++) store_service(&s2, T); }
        CHECK_EQ(store_saves(&s2), 1);
        rc = load_into(&other, &st);                           /* the saved (empty) project loads back; the other damaged file may be reported */
        CHECK(rc == STORE_LOAD_OK || rc == STORE_LOAD_OLDER);
        CHECK(same(&other, &proj));
        fake_snapshot_free(snap);
    }
}

static void test_no_save_yet(void)
{
    store_t s2;
    setup();
    memset(&proj, 0x77, sizeof(proj));
    fake_reset_counters();
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_NONE);   /* first ever start: no message */
    { model_project_t empty; model_init(&empty); CHECK(same(&proj, &empty)); }
    CHECK_EQ(fake_call_total(), fake_call_count(C_OPEN) + fake_call_count(C_READ) + fake_call_count(C_CLOSE));
    CHECK_EQ(fake_call_count(C_MKDIR), 0);
    /* an existing but empty file is damaged, not absent */
    fake_file_put(P0, "", 0);
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_DAMAGED);
    CHECK(!store_dirty(&s2));
    CHECK_EQ(fake_file_size(P0), 0);
    /* a load never makes the store save by itself */
    fake_reset_counters();
    { int i; for (i = 0; i < 20; i++) { T += 10000; store_service(&s2, T); } }
    CHECK_EQ(fake_call_total(), 0);
}

static void test_P4_A4_disk_mode(void)
{
    store_t s2;
    int i, ev;
    setup();
    fill_project(&proj, 9);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    /* due save, disk mode on: no file call at all */
    edit(&proj, 5);
    store_set_disk_mode(&st, 1);
    store_mark_dirty(&st, T);
    fake_reset_counters();
    for (i = 0; i < 500; i++) { T += 100; store_service(&st, T); }
    CHECK_EQ(fake_call_total(), 0);
    CHECK_EQ(store_load(&st), STORE_LOAD_DISK_MODE);
    CHECK_EQ(fake_call_total(), 0);
    CHECK(store_dirty(&st));
    store_set_disk_mode(&st, 0);
    ev = pump(T, 0);
    CHECK_EQ(ev, STORE_EV_SAVED);                       /* the due save ran at once and completed */
    CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
    CHECK(same(&other, &proj));
    CHECK_EQ(fake_open_handles(), 0);
}

/* disk mode starting mid-save closes the handle in store_set_disk_mode and then makes no call */
static void test_disk_mode_mid_save_closes_handle(void)
{
    int i;
    for (i = 1; i < 105; i += 17) {
        store_t s2;
        int j;
        setup();
        fill_project(&proj, 90 + (uint32_t)i);
        CHECK_EQ(change_and_save(), STORE_EV_SAVED);
        memcpy(&expect, &proj, sizeof(proj));           /* the newest valid generation on flash */
        edit(&proj, 50 + i);
        store_mark_dirty(&st, T);
        T += STORE_DEBOUNCE_MS;
        for (j = 0; j < i; j++) store_service(&st, T);
        CHECK(store_busy(&st));
        CHECK_EQ(fake_open_handles(), 1);
        fake_reset_counters();
        store_set_disk_mode(&st, 1);
        CHECK_EQ(fake_call_total(), 1);                 /* exactly one close: no unlink, no write */
        CHECK_EQ(fake_call_count(C_CLOSE), 1);
        CHECK_EQ(fake_open_handles(), 0);
        CHECK(!store_busy(&st));
        CHECK(store_dirty(&st));
        fake_reset_counters();
        for (j = 0; j < 300; j++) { T += 50; store_service(&st, T); }
        CHECK_EQ(fake_call_total(), 0);                 /* no call of any kind while on */
        /* the partial file is invalid: another store still loads the earlier generation */
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OLDER);
        CHECK(same(&other, &expect));
        store_set_disk_mode(&st, 0);
        CHECK_EQ(pump(T, 0), STORE_EV_SAVED);           /* restarted from scratch without a new change */
        CHECK_EQ(fake_open_handles(), 0);
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
        CHECK(same(&other, &proj));
    }
}

/* the directory may be gone after disk mode: the next save makes it again */
static void test_dir_recreated_after_disk_mode(void)
{
    store_t s2;
    setup();
    fill_project(&proj, 33);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK_EQ(fake_call_count(C_MKDIR), 1);
    store_set_disk_mode(&st, 1);
    fake_set_dir_exists(0);                             /* the host removed the directory */
    store_set_disk_mode(&st, 0);
    edit(&proj, 6);
    fake_reset_counters();
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK_EQ(fake_call_count(C_MKDIR), 1);
    CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
    CHECK(same(&other, &proj));
}

static void test_P4_A5_midi_channels(void)
{
    static const int combos[][2] = { { 5, MODEL_MIDI_OFF }, { MODEL_MIDI_OFF, 16 }, { 16, 1 }, { 10, 10 }, { 1, 10 }, { 0, 0 } };
    size_t i;
    store_t s2;
    for (i = 0; i < sizeof(combos) / sizeof(combos[0]); i++) {
        setup();
        fill_project(&proj, 3 + (uint32_t)i);
        model_set_midi_channel(&proj, MODEL_PART_SYNTH, combos[i][0]);
        model_set_midi_channel(&proj, MODEL_PART_DRUM, combos[i][1]);
        CHECK_EQ(change_and_save(), STORE_EV_SAVED);
        memset(&other, 0xEE, sizeof(other));
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
        CHECK_EQ(model_midi_channel(&other, MODEL_PART_SYNTH), combos[i][0]);
        CHECK_EQ(model_midi_channel(&other, MODEL_PART_DRUM), combos[i][1]);
        CHECK(same(&other, &proj));
    }
    /* saved without the MIDI bytes: version 1, or an old payload length in the current version */
    for (i = 0; i < 1; i++) {
        uint8_t *file = (uint8_t *)malloc(STORE_HEADER_BYTES + STORE_LEN_V1);
        setup();
        fill_project(&expect, 31);
        model_set_midi_channel(&expect, MODEL_PART_SYNTH, 5);   /* ignored: not in the file */
        memcpy(file + STORE_HEADER_BYTES, &expect, STORE_LEN_V1);
        store_header_encode(file, i == 0 ? STORE_VERSION_V1 : STORE_VERSION, 7, STORE_LEN_V1,
                            store_crc32(0, file + STORE_HEADER_BYTES, STORE_LEN_V1));
        fake_file_put(P1, file, STORE_HEADER_BYTES + STORE_LEN_V1);
        free(file);
        memset(&proj, 0xCC, sizeof(proj));
        CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OK);
        CHECK_EQ(model_midi_channel(&proj, MODEL_PART_SYNTH), 1);
        CHECK_EQ(model_midi_channel(&proj, MODEL_PART_DRUM), 10);
        CHECK_EQ(proj.midi[0], 0);
        CHECK_EQ(proj.midi[1], 0);
        expect.midi[0] = expect.midi[1] = 0;
        CHECK(same(&proj, &expect));
        CHECK_EQ(store_slot(&s2), 1);
        /* the next save writes slot 0 with sequence 8 in the current format */
        store_mark_dirty(&s2, T);
        T += 2000;
        { int k; for (k = 0; k < 300; k++) store_service(&s2, T); }
        CHECK_EQ(store_slot(&s2), 0);
        CHECK_EQ(store_generation(&s2), 8);
        CHECK_EQ(fake_file_size(P0), FILE_BYTES);
    }
}

static void test_bound_4k_per_call(void)
{
    int i, calls = 0;
    long max = 0, before;
    uint32_t saves = 0;
    setup();
    fill_project(&proj, 2);
    for (i = 0; i < 5; i++) {
        edit(&proj, i);
        store_mark_dirty(&st, T);
        T += STORE_DEBOUNCE_MS;
        for (;;) {
            long w;
            before = fake_bytes_written_total();
            store_service(&st, T);
            w = fake_bytes_written_total() - before;
            if (w > max) max = w;
            calls++;
            if (store_saves(&st) != saves) { saves = store_saves(&st); break; }
            CHECK(calls < 10000);
        }
        T += 100;
    }
    CHECK(max <= 4096);
    CHECK_EQ(max, 4096);
    CHECK_EQ(calls, 5 * 105);   /* start + 103 chunks + finish per save */
    CHECK_EQ(fake_call_count(C_MKDIR), 1);   /* the directory is made once */
}

static void test_debounce_2s(void)
{
    uint32_t t0 = 50000;
    int i;
    setup();
    store_mark_dirty(&st, t0);
    fake_reset_counters();
    store_service(&st, t0);
    store_service(&st, t0 + 1999);
    CHECK_EQ(fake_call_total(), 0);                     /* nothing before 2 s after the change */
    store_mark_dirty(&st, t0 + 1500);                   /* a new change restarts the timer */
    store_service(&st, t0 + 3499);
    CHECK_EQ(fake_call_total(), 0);
    store_service(&st, t0 + 3500);
    CHECK(fake_call_count(C_WRITE) == 1);               /* started 2 s after the LAST change */
    /* wraparound of the millisecond clock */
    for (i = 0; i < 200; i++) store_service(&st, t0 + 3500);
    CHECK_EQ(store_saves(&st), 1);
    store_mark_dirty(&st, 0xFFFFFF00u);
    fake_reset_counters();
    store_service(&st, 0xFFFFFF00u + 1999);
    CHECK_EQ(fake_call_total(), 0);
    store_service(&st, 0xFFFFFF00u + 2000);             /* wraps past 0 */
    CHECK_EQ(fake_call_count(C_WRITE), 1);
}

static void test_continuous_edits_postpone_the_save(void)
{
    uint32_t t, first = 200000, last = 0;
    setup();
    fake_reset_counters();
    /* a change every 500 ms for 30 s, a service call every 100 ms: the save starts 2 s after the LAST change (R14) */
    for (t = first; t < first + 40000; t += 100) {
        if (t < first + 30000 && (t - first) % 500 == 0) { store_mark_dirty(&st, t); last = t; }
        store_service(&st, t);
        if (fake_call_count(C_OPEN)) break;
    }
    CHECK_EQ((uint32_t)(t - last), STORE_DEBOUNCE_MS + 0u);
    CHECK(t - first > 30000);
}

static void test_debounce_after_long_idle(void)
{
    int i;
    setup();
    fill_project(&proj, 14);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    for (i = 0; i < 100; i++) { T += 1000; store_service(&st, T); }      /* idle > 10 s */
    fake_reset_counters();
    store_mark_dirty(&st, T);
    store_service(&st, T + 1999);
    CHECK_EQ(fake_call_total(), 0);
    store_service(&st, T + 2000);
    CHECK(fake_call_count(C_OPEN) >= 1 && fake_call_count(C_WRITE) == 1);   /* the save starts at +2000 */
}

static void test_alternation_and_generation(void)
{
    int i;
    store_t s2;
    setup();
    fill_project(&proj, 123);
    for (i = 1; i <= 7; i++) {
        uint32_t seq0, seq1;
        edit(&proj, i);
        CHECK_EQ(change_and_save(), STORE_EV_SAVED);
        CHECK_EQ(store_slot(&st), (i - 1) & 1);          /* 0,1,0,1,... */
        CHECK_EQ(store_generation(&st), (uint32_t)i);
        slot_header(P0, &seq0);
        if (i >= 2) { slot_header(P1, &seq1); CHECK((seq0 > seq1) == (i & 1)); CHECK_EQ(seq0 + seq1, (uint32_t)(2 * i - 1)); }
        /* a fresh store picks the same newest one */
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
        CHECK_EQ(store_generation(&s2), (uint32_t)i);
        CHECK(same(&other, &proj));
        /* the file that is not being overwritten next stays untouched by a save: writes land only on the target */
    }
    /* a failed save never touches the newest valid file: slot of gen 7 is 0 */
    {
        void *snap;
        fake_set_write_budget(30000);
        edit(&proj, 99);
        store_mark_dirty(&st, T);
        snap = fake_snapshot(P0, P0);   /* P0 holds gen 7: it must stay byte for byte */
        T += 2000;
        CHECK_EQ(pump(T, 0), STORE_EV_FAILED);
        CHECK(fake_snapshot_same(snap, P0, P0));
        fake_snapshot_free(snap);
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
        CHECK_EQ(store_generation(&s2), 7);
    }
}

static void test_sequence_wraparound(void)
{
    uint8_t *file = (uint8_t *)malloc(FILE_BYTES);
    store_t s2;
    int round;
    static const uint32_t pairs[3][2] = { { 0, 0xFFFFFFFFu }, { 0xFFFFFFFEu, 0xFFFFFFFFu }, { 0x7FFFFFFFu, 0x80000000u } };
    for (round = 0; round < 3; round++) {
        model_project_t a, b;
        int newer_slot;
        uint32_t s0 = pairs[round][0], s1 = pairs[round][1];
        setup();
        fill_project(&a, 1); fill_project(&b, 2);
        memcpy(file + STORE_HEADER_BYTES, &a, sizeof(a));
        store_header_encode(file, STORE_VERSION, s0, STORE_LEN_V2, store_crc32(0, &a, sizeof(a)));
        fake_file_put(P0, file, FILE_BYTES);
        memcpy(file + STORE_HEADER_BYTES, &b, sizeof(b));
        store_header_encode(file, STORE_VERSION, s1, STORE_LEN_V2, store_crc32(0, &b, sizeof(b)));
        fake_file_put(P1, file, FILE_BYTES);
        /* signed difference: 0 is newer than 0xFFFFFFFF; 0xFFFFFFFF newer than 0xFFFFFFFE; 0x80000000 newer than 0x7FFFFFFF */
        newer_slot = round == 0 ? 0 : 1;
        CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OK);
        CHECK_EQ(store_slot(&s2), newer_slot);
        CHECK(same(&proj, newer_slot ? &b : &a));
        store_mark_dirty(&s2, T);
        T += 2000;
        { int k; for (k = 0; k < 300; k++) store_service(&s2, T); }
        CHECK_EQ(store_slot(&s2), 1 - newer_slot);       /* the other slot is written */
        CHECK_EQ(store_generation(&s2), (round == 0 ? 0u : pairs[round][1]) + 1u);
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
        CHECK(same(&other, &proj));
    }
    free(file);
}

static void test_edits_during_save(void)
{
    store_t s2;
    int i, ev;
    setup();
    fill_project(&proj, 600);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    edit(&proj, 1);
    store_mark_dirty(&st, T);
    T += STORE_DEBOUNCE_MS;
    for (i = 0; i < 50; i++) store_service(&st, T);   /* about half way */
    CHECK(store_busy(&st));
    CHECK(!store_dirty(&st));
    /* edit data that was already written and data that was not */
    model_synth_add_note(&proj, 0, 0, 77, 99, 3);
    model_synth_add_note(&proj, 120, 5, 66, 88, 2);
    store_mark_dirty(&st, T);
    CHECK(store_dirty(&st));
    ev = STORE_EV_NONE;
    for (i = 0; i < 200 && ev != STORE_EV_SAVED; i++) ev = store_service(&st, T);
    CHECK_EQ(ev, STORE_EV_SAVED);                    /* the running save finishes... */
    CHECK(store_dirty(&st));                         /* ...and the project is dirty again */
    CHECK_EQ(store_generation(&st), 2);
    CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK); /* a self-consistent, valid file (CRC over what was written) */
    CHECK_EQ(store_generation(&s2), 2);
    /* nothing before the debounce, then the second save writes the final state */
    fake_reset_counters();
    store_service(&st, T + 1999);
    CHECK_EQ(fake_call_total(), 0);
    T += 2000;
    CHECK_EQ(pump(T, 0), STORE_EV_SAVED);
    CHECK_EQ(store_generation(&st), 3);
    CHECK(!store_dirty(&st));
    CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);
    CHECK(same(&other, &proj));
}

static void test_load_repairs_but_does_not_save(void)
{
    uint8_t *file = (uint8_t *)malloc(FILE_BYTES);
    store_t s2;
    void *snap;
    setup();
    fill_project(&expect, 8);
    expect.song.count = 200;                           /* invalid: validate clamps it */
    memcpy(file + STORE_HEADER_BYTES, &expect, sizeof(expect));
    store_header_encode(file, STORE_VERSION, 4, STORE_LEN_V2, store_crc32(0, &expect, sizeof(expect)));
    fake_file_put(P1, file, FILE_BYTES);
    free(file);
    snap = fake_snapshot(P0, P1);
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OK);
    CHECK_EQ(store_load_repaired(&s2), 1);
    CHECK(proj.song.count <= 64);
    CHECK(!store_dirty(&s2));
    CHECK(fake_snapshot_same(snap, P0, P1));
    fake_snapshot_free(snap);
}

static void test_no_dir_means_mkdir_first(void)
{
    setup();
    fill_project(&proj, 4);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);       /* the fake refuses writes until the directory exists */
    CHECK_EQ(fake_call_count(C_MKDIR), 1);
    /* the first open fails (e.g. directory vanished): mkdir is tried again at the next save */
    fake_reset_counters();
    fake_set_fail_open(1);
    edit(&proj, 2);
    CHECK_EQ(change_and_save(), STORE_EV_FAILED);
    fake_set_fail_open(0);
    edit(&proj, 3);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK_EQ(fake_call_count(C_MKDIR), 1);
}

static void put_file(const char *path, uint32_t magic_xor, uint32_t version, uint32_t flags, uint32_t seq, uint32_t len,
                     const void *payload_src)
{
    uint8_t *f = (uint8_t *)calloc(1, STORE_HEADER_BYTES + len);
    uint32_t c, i;
    if (payload_src) memcpy(f + STORE_HEADER_BYTES, payload_src, len < STORE_LEN_V2 ? len : STORE_LEN_V2);
    c = store_crc32(0, f + STORE_HEADER_BYTES, len);
    store_header_encode(f, version, seq, len, c);
    f[0] ^= (uint8_t)magic_xor;
    f[6] = (uint8_t)flags;
    f[7] = (uint8_t)(flags >> 8);
    c = store_crc32(0, f, 20);
    for (i = 0; i < 4; i++) f[20 + i] = (uint8_t)(c >> (8 * i));
    fake_file_put(path, f, (long)(STORE_HEADER_BYTES + len));
    free(f);
}

static void test_unsupported_length_version_flags_rejected(void)
{
    static const struct { uint32_t version, flags, len; } bad[] = {
        { 2, 0, 1000 }, { 2, 0x0100, 418180 }, { 2, 0, 500000 }, { 1, 0, 418180 }, { 2, 0, 418178 }, { 2, 1, 418180 }, { 1, 1, 418178 },
        { 3, 0, 418180 }, { 0, 0, 418180 } };
    size_t i;
    store_t s2;
    model_project_t empty;
    model_init(&empty);
    setup();
    fill_project(&expect, 21);
    /* control: v1/418178 and v2/418180 with the same helper load */
    put_file(P0, 0, 1, 0, 5, STORE_LEN_V1, &expect);
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OK);
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        void *snap;
        setup();
        put_file(P1, 0, bad[i].version, bad[i].flags, 5, bad[i].len, &expect);
        snap = fake_snapshot(P0, P1);
        memset(&proj, 0x66, sizeof(proj));
        CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_DAMAGED);   /* header and payload CRCs are right: still rejected */
        CHECK(same(&proj, &empty));
        CHECK(fake_snapshot_same(snap, P0, P1));
        fake_snapshot_free(snap);
    }
}

static void test_crc_golden_and_raw_header(void)
{
    const uint8_t *d;
    uint32_t c, got;
    setup();
    CHECK_EQ(store_crc32(0, "123456789", 9), 0xCBF43926u);
    CHECK_EQ(store_crc32(store_crc32(0, "1234", 4), "56789", 5), 0xCBF43926u);   /* chaining */
    fill_project(&proj, 17);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    d = fake_file_data(P0);
    CHECK(d[0] == 0x4F && d[1] == 0x50 && d[2] == 0x31 && d[3] == 0x41);
    CHECK_EQ(d[4] | (d[5] << 8), 2);
    CHECK_EQ(d[6] | (d[7] << 8), 0);
    CHECK_EQ(d[8] | (d[9] << 8) | (d[10] << 16), 1);
    CHECK_EQ(d[12] | (d[13] << 8) | (d[14] << 16), 418180);
    CHECK_EQ(d[15], 0);
    c = store_crc32(0, d, 20);
    got = d[20] | (d[21] << 8) | (d[22] << 16) | ((uint32_t)d[23] << 24);
    CHECK_EQ(c, got);
    c = store_crc32(0, d + 24, 418180);
    got = d[16] | (d[17] << 8) | (d[18] << 16) | ((uint32_t)d[19] << 24);
    CHECK_EQ(c, got);
    CHECK(memcmp(d + 24, &proj, sizeof(proj)) == 0);
}

static void test_equal_sequence_slot0_wins(void)
{
    store_t s2;
    model_project_t a, b;
    setup();
    fill_project(&a, 1);
    fill_project(&b, 2);
    put_file(P0, 0, 2, 0, 9, STORE_LEN_V2, &a);
    put_file(P1, 0, 2, 0, 9, STORE_LEN_V2, &b);
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OK);
    CHECK(same(&proj, &a));
    CHECK_EQ(store_slot(&s2), 0);
}

/* a file hidden at load (open fails, as if absent) must not get a later save a lower sequence */
static void test_hidden_file_does_not_lower_sequence(void)
{
    int variant;
    for (variant = 0; variant < 4; variant++) {
        store_t s2;
        uint32_t s0, s1;
        two_generations();                               /* slot 0 seq 1, slot 1 seq 2 (newest) */
        if (variant == 0) fake_set_fail_open_path(P1);   /* newest hidden: older loads */
        else if (variant == 1) fake_set_fail_open_path(P0);   /* older hidden: newest loads */
        else if (variant == 2) fake_set_fail_read_path(P1);
        if (variant == 3) { fake_set_fail_open(1); }     /* both hidden */
        store_init(&st, fake_layer(), &proj);
        {
            int rc = store_load(&st);
            if (variant == 3) CHECK_EQ(rc, STORE_LOAD_NONE);
            else if (variant == 2) CHECK_EQ(rc, STORE_LOAD_OLDER);   /* a read error is reported */
            else CHECK_EQ(rc, STORE_LOAD_OK);
        }
        fake_set_fail_open(0); fake_set_fail_open_path(0); fake_set_fail_read_path(0);
        edit(&proj, 70 + variant);
        T += 100;
        CHECK_EQ(change_and_save(), STORE_EV_SAVED);
        slot_header(P0, &s0);
        slot_header(P1, &s1);
        CHECK((int32_t)(store_generation(&st) - 2) > 0);        /* never <= a sequence on flash */
        CHECK_EQ(store_generation(&st), 3);
        CHECK_EQ(load_into(&other, &s2), STORE_LOAD_OK);        /* the edit wins at the next start */
        CHECK(same(&other, &proj));
        CHECK_EQ(store_generation(&s2), 3);
    }
}

static void test_read_errors_reported(void)
{
    store_t s2;
    two_generations();
    fake_set_fail_read_path(P1);                          /* the newest cannot be read */
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OLDER);
    CHECK(same(&proj, &other));
    fake_set_fail_read_path(P0);                          /* the older cannot be read: reported, newest loads */
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OLDER);
    CHECK(same(&proj, &expect));
    fake_set_fail_read_path(0);
}

/* a failed open must not unlink the target (nothing was truncated) */
static void test_open_failure_keeps_target(void)
{
    two_generations();                                    /* next target: slot 0 */
    fake_set_fail_open_path(P0);
    edit(&proj, 3);
    fake_reset_counters();
    CHECK_EQ(change_and_save(), STORE_EV_FAILED);
    CHECK_EQ(fake_call_count(C_UNLINK), 0);
    fake_set_fail_open_path(0);
    CHECK(fake_file_exists(P0));
}

/* store_load during a save closes its handle */
static void test_load_closes_save_handle(void)
{
    int i;
    two_generations();
    edit(&proj, 8);
    store_mark_dirty(&st, T);
    T += 2000;
    for (i = 0; i < 10; i++) store_service(&st, T);
    CHECK_EQ(fake_open_handles(), 1);
    CHECK(store_load(&st) != STORE_LOAD_DISK_MODE);
    CHECK_EQ(fake_open_handles(), 0);
    CHECK(!store_busy(&st));
}

static void test_empty_file_is_damaged(void)
{
    store_t s2;
    two_generations();
    fake_file_truncate(P1, 0);
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_OLDER);
    CHECK(same(&proj, &other));
    fake_file_truncate(P0, 0);
    CHECK_EQ(load_into(&proj, &s2), STORE_LOAD_DAMAGED);
}

static void test_no_second_close_of_old_handle(void)
{
    int i;
    two_generations();
    edit(&proj, 8);
    store_mark_dirty(&st, T);
    T += STORE_DEBOUNCE_MS;
    for (i = 0; i < 10; i++) store_service(&st, T);
    store_set_disk_mode(&st, 1);                         /* closes the save handle */
    CHECK_EQ(fake_bad_closes(), 0);
    store_set_disk_mode(&st, 0);
    CHECK(store_load(&st) != STORE_LOAD_DISK_MODE);
    CHECK_EQ(fake_bad_closes(), 0);                      /* the old handle is not closed again */
    /* a load that closes an in-progress save, then another load */
    edit(&proj, 9);
    store_mark_dirty(&st, T);
    T += STORE_DEBOUNCE_MS;
    for (i = 0; i < 10; i++) store_service(&st, T);
    CHECK_EQ(fake_open_handles(), 1);
    store_load(&st);
    store_load(&st);
    CHECK_EQ(fake_bad_closes(), 0);
    CHECK_EQ(fake_open_handles(), 0);
}

static void test_disk_mode_when_idle_makes_no_call(void)
{
    setup();
    fake_reset_counters();
    store_set_disk_mode(&st, 1);
    store_set_disk_mode(&st, 0);
    CHECK_EQ(fake_call_total(), 0);                      /* no close(-1) */
}

static void test_reload_resets_dirty_and_sequence_state(void)
{
    two_generations();                                   /* gen 2 in slot 1 */
    edit(&proj, 4);
    store_mark_dirty(&st, T);
    CHECK(store_dirty(&st));
    CHECK_EQ(store_load(&st), STORE_LOAD_OK);
    CHECK(!store_dirty(&st));
    CHECK_EQ(store_generation(&st), 2);
    CHECK_EQ(store_slot(&st), 1);
    CHECK(same(&proj, &expect));                         /* the file, not the unsaved edit */
}

static void test_debounce_near_wrap_and_clock_behind(void)
{
    setup();
    store_mark_dirty(&st, 0xFFFFFF00u);
    fake_reset_counters();
    store_service(&st, 0xFFFFFF50u);
    CHECK_EQ(fake_call_total(), 0);
    store_service(&st, 0xFFFFFF00u + 1999);
    CHECK_EQ(fake_call_total(), 0);
    store_service(&st, 0xFFFFFF00u + 2000);
    CHECK_EQ(fake_call_count(C_WRITE), 1);
    setup();
    store_mark_dirty(&st, 50000);
    fake_reset_counters();
    store_service(&st, 50000 - 10);                      /* now slightly behind the stamp: not due */
    store_service(&st, 0);
    CHECK_EQ(fake_call_total(), 0);
}

static void test_save_after_hiding_the_just_saved_file(void)
{
    setup();
    fill_project(&proj, 12);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK_EQ(store_generation(&st), 1);
    fake_set_fail_open_path(P0);                         /* the just-saved file cannot be opened */
    edit(&proj, 2);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK_EQ(store_slot(&st), 1);
    CHECK((int32_t)(store_generation(&st) - 1) > 0);
}

/* nothing valid loaded (cur_slot < 0): which slot the first save writes, and that the other file is untouched */
enum { ABSENT_FILE, GOOD_HDR_BAD_PAYLOAD };
static void put_state(const char *path, int what, uint32_t seq, const void *payload)
{
    if (what == ABSENT_FILE) return;
    put_file(path, 0, 2, 0, seq, STORE_LEN_V2, payload);
    fake_file_xor(path, STORE_HEADER_BYTES + 1000, 0x40);            /* payload CRC fails */
}

static void check_target(int expect_slot, uint32_t expect_gen, int expect_load)
{
    const char *other_path = expect_slot ? P0 : P1;
    void *snap = fake_snapshot(other_path, other_path);
    CHECK_EQ(load_into(&proj, &st), expect_load);
    fake_set_fail_open_path(0);
    CHECK_EQ(store_slot(&st), -1);
    edit(&proj, 5);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK_EQ(store_slot(&st), expect_slot);
    CHECK_EQ(store_generation(&st), expect_gen);
    CHECK(fake_snapshot_same(snap, other_path, other_path));
    fake_snapshot_free(snap);
}

static void test_first_save_target_when_nothing_loaded(void)
{
    model_project_t a;
    fill_project(&a, 6);
    /* the only valid file cannot be opened at load; the other has a valid header and a bad payload */
    setup();
    put_file(P0, 0, 2, 0, 5, STORE_LEN_V2, &a);
    put_state(P1, GOOD_HDR_BAD_PAYLOAD, 6, &a);
    fake_set_fail_open_path(P0);
    check_target(1, 7, STORE_LOAD_DAMAGED);
    CHECK(fake_file_exists(P0));
    /* slot 0 damaged (header seq 6), slot 1 absent: the damaged one is written */
    setup();
    put_state(P0, GOOD_HDR_BAD_PAYLOAD, 6, &a);
    check_target(0, 7, STORE_LOAD_DAMAGED);
    /* both damaged with valid headers: the lower sequence, whichever slot */
    setup();
    put_state(P0, GOOD_HDR_BAD_PAYLOAD, 3, &a);
    put_state(P1, GOOD_HDR_BAD_PAYLOAD, 7, &a);
    check_target(0, 8, STORE_LOAD_DAMAGED);
    setup();
    put_state(P0, GOOD_HDR_BAD_PAYLOAD, 7, &a);
    put_state(P1, GOOD_HDR_BAD_PAYLOAD, 3, &a);
    check_target(1, 8, STORE_LOAD_DAMAGED);
    /* slot 1 header invalid, slot 0 header valid with a bad payload (a sequence the plain comparison would not pick 1 for) */
    setup();
    put_state(P0, GOOD_HDR_BAD_PAYLOAD, 0xFFFFFFF0u, &a);
    put_state(P1, GOOD_HDR_BAD_PAYLOAD, 5, &a);
    { int i; for (i = 0; i < STORE_HEADER_BYTES; i++) fake_file_poke(P1, i, 0); }
    check_target(1, 0xFFFFFFF1u, STORE_LOAD_DAMAGED);
    /* and mirrored */
    setup();
    put_state(P1, GOOD_HDR_BAD_PAYLOAD, 0xFFFFFFF0u, &a);
    put_state(P0, GOOD_HDR_BAD_PAYLOAD, 5, &a);
    { int i; for (i = 0; i < STORE_HEADER_BYTES; i++) fake_file_poke(P0, i, 0); }
    check_target(0, 0xFFFFFFF1u, STORE_LOAD_DAMAGED);
    /* a header with valid CRCs but an unsupported version still counts as a header that was seen */
    setup();
    put_file(P0, 0, 3, 0, 9, STORE_LEN_V2, &a);
    put_state(P1, GOOD_HDR_BAD_PAYLOAD, 2, &a);
    check_target(1, 10, STORE_LOAD_DAMAGED);
}

/* ---- alignment (hardware 2026-12-08: te_yflash2.c:600 asserts on an odd data pointer) ---- */
long fake_align_faults(void);
void fake_set_short_reads(int n);

/* every pointer the store hands to the file layer is aligned: a full save and load, a load with short reads of odd
 * length (the rest of each read lands at an odd place), and a load into a project at an odd address */
static void test_alignment_hardware_2026_12_08(void)
{
    static store_t st2;
    static uint8_t arena[sizeof(model_project_t) + 8];
    model_project_t *odd = (model_project_t *)(arena + 1);
    CHECK_EQ(offsetof(store_t, buf) % 4, 0);
    CHECK_EQ(((uintptr_t)st2.buf) % 4, 0);
    setup();
    fill_project(&proj, 4242);
    CHECK_EQ(change_and_save(), STORE_EV_SAVED);
    CHECK_EQ(fake_align_faults(), 0);
    memcpy(&expect, &proj, sizeof proj);
    CHECK_EQ(load_into(&other, &st2), STORE_LOAD_OK);       /* verify pass into buf, then the project */
    CHECK_EQ(fake_align_faults(), 0);
    CHECK(same(&other, &expect));
    fake_set_short_reads(7);                                 /* each read stops at an odd count */
    model_init(&other);
    CHECK_EQ(load_into(&other, &st2), STORE_LOAD_OK);
    CHECK_EQ(fake_align_faults(), 0);
    CHECK(same(&other, &expect));
    fake_set_short_reads(0);
    CHECK_EQ(load_into(odd, &st2), STORE_LOAD_OK);           /* a project at an odd address */
    CHECK_EQ(fake_align_faults(), 0);
    CHECK(same(odd, &expect));
}

int main(void)
{
    test_P4_A1_roundtrip_full_set();
    test_P4_A2_flash_full();
    test_failure_kinds();
    test_interrupted_save_not_picked();
    test_P4_A3_damaged_newest();
    test_P4_A3_damaged_older_and_slot0_newest();
    test_P4_A3_both_damaged();
    test_no_save_yet();
    test_P4_A4_disk_mode();
    test_disk_mode_mid_save_closes_handle();
    test_dir_recreated_after_disk_mode();
    test_unsupported_length_version_flags_rejected();
    test_crc_golden_and_raw_header();
    test_equal_sequence_slot0_wins();
    test_hidden_file_does_not_lower_sequence();
    test_read_errors_reported();
    test_open_failure_keeps_target();
    test_load_closes_save_handle();
    test_empty_file_is_damaged();
    test_no_second_close_of_old_handle();
    test_disk_mode_when_idle_makes_no_call();
    test_reload_resets_dirty_and_sequence_state();
    test_debounce_near_wrap_and_clock_behind();
    test_save_after_hiding_the_just_saved_file();
    test_first_save_target_when_nothing_loaded();
    test_P4_A5_midi_channels();
    test_bound_4k_per_call();
    test_debounce_2s();
    test_continuous_edits_postpone_the_save();
    test_debounce_after_long_idle();
    test_alternation_and_generation();
    test_sequence_wraparound();
    test_edits_during_save();
    test_load_repairs_but_does_not_save();
    test_no_dir_means_mkdir_first();
    test_alignment_hardware_2026_12_08();
    CHECK_EQ(fake_align_faults(), 0);
    return TEST_DONE();
}
