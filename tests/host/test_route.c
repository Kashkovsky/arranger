/* Host tests for arranger/route.c (P5-A1..A4): the Guard, OP-1 calls, MIDI bytes, mode switch, notes reset and
 * same-key order. tests/host/fake_core.c (declared in fake_core.h) logs every op1_key_down / op1_key_up / op1_midi_send with the test's time and
 * counts calls that R246 would assert on (fcore_violations), doubled note-ons and stray note-offs.
 * Timeline tests drive the real engine (engine.c with a model) through route_emit; one "block" here is route_tick
 * followed by one engine tick, and the log time is engine_now() (24 ticks = one 1/16 step).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "test_util.h"
#include "engine.h"
#include "route.h"
#include "r246.h"
#include "op1_feature.h"
#include "fake_core.h"

#define SY MODEL_PART_SYNTH
#define DR MODEL_PART_DRUM
#define NONE ENGINE_HANDLE_NONE

static model_project_t proj;
static engine_t eng;
static route_t rt;
static uint32_t next_id;

static void setup(int mode)
{
    fcore_reset(mode);
    model_init(&proj);
    route_init(&rt);
    engine_init(&eng, &proj, route_emit, &rt);
    next_id = 1;
}

/* ---- direct events ---- */
static int32_t on(int part, int key, int vel, int offset)
{
    engine_event_t ev;
    ev.type = ENGINE_EV_NOTE_ON; ev.part = (uint8_t)part; ev.key = (uint8_t)key; ev.vel = (uint8_t)vel;
    ev.offset = (int8_t)offset; ev.id = next_id++; ev.handle = 0;
    return route_emit(&rt, &ev);
}

static void off(int part, int key, int32_t h)
{
    engine_event_t ev;
    ev.type = ENGINE_EV_NOTE_OFF; ev.part = (uint8_t)part; ev.key = (uint8_t)key; ev.vel = 0; ev.offset = 0;
    ev.id = 0; ev.handle = h;
    route_emit(&rt, &ev);
}

/* ---- the glue's block: route_tick, then one engine tick ---- */
static void block(void)
{
    fcore_time = engine_now(&eng);
    if (route_tick(&rt) & ROUTE_RELEASE) engine_release_all(&eng);
    engine_tick(&eng);
}

static void run_to(uint32_t t) { while (engine_playing(&eng) && engine_now(&eng) < t) block(); }

static void stop_and_settle(void)
{
    fcore_time = engine_now(&eng);
    engine_stop(&eng);
    route_tick(&rt);
}

/* ---- log queries ---- */
static int count_kind(int kind, int from)
{
    int i, n = 0;
    for (i = from; i < fcore_nlog; i++) n += fcore_log[i].kind == kind;
    return n;
}

static int is_down(int i, int note) { return fcore_log[i].kind == FCORE_DOWN && fcore_log[i].n.note == note; }
static int is_up(int i, int note) { return fcore_log[i].kind == FCORE_UP && fcore_log[i].n.note == note; }

static int is_midi(int i, int status, int note)
{
    return fcore_log[i].kind == FCORE_MIDI && fcore_log[i].len == 3 && fcore_log[i].msg[0] == status && fcore_log[i].msg[1] == note;
}

/* exact OP-1 call fields */
static void check_down(int i, int note, int vel, int extra, int param)
{
    CHECK(i < fcore_nlog);
    if (i >= fcore_nlog) return;
    CHECK_EQ(fcore_log[i].kind, FCORE_DOWN);
    CHECK_EQ(fcore_log[i].n.note, note);
    CHECK_EQ(fcore_log[i].n.velocity, vel);
    CHECK_EQ(fcore_log[i].n.send_midi, 0);
    CHECK_EQ(fcore_log[i].n.pad[0] | fcore_log[i].n.pad[1] | fcore_log[i].n.pad[2], 0);
    CHECK_EQ(fcore_log[i].n.extra, extra);
    CHECK_EQ(fcore_log[i].param, param);
}

static void check_up(int i, int note, int extra)
{
    CHECK(i < fcore_nlog);
    if (i >= fcore_nlog) return;
    CHECK_EQ(fcore_log[i].kind, FCORE_UP);
    CHECK_EQ(fcore_log[i].n.note, note);
    CHECK_EQ(fcore_log[i].n.velocity, 0);
    CHECK_EQ(fcore_log[i].n.send_midi, 0);
    CHECK_EQ(fcore_log[i].n.extra, extra);
}

static void check_midi(int i, int b0, int b1, int b2)
{
    CHECK(i < fcore_nlog);
    if (i >= fcore_nlog) return;
    CHECK_EQ(fcore_log[i].kind, FCORE_MIDI);
    CHECK_EQ(fcore_log[i].len, 3);
    CHECK_EQ(fcore_log[i].msg[0], b0);
    CHECK_EQ(fcore_log[i].msg[1], b1);
    if (b2 >= 0) CHECK_EQ(fcore_log[i].msg[2], b2);
}

/* nothing left on (OP-1 or MIDI), no call R246 would assert on, every MIDI note-on matched by one note-off
 * (two MIDI notes of one channel and note may overlap: each gets its own note-off) */
static void check_clean(int line)
{
    int bad = 0;
    if (fcore_overflow || fcore_violations || fcore_double_on || fcore_stray_off || fcore_midi_stray_off || fcore_held_count() || fcore_midi_held_count() || route_live(&rt) || route_waiting(&rt)) {
        fprintf(stderr, "line %d: overflow %d violations %d double_on %d stray_off %d midi_double_on %d "
                "midi_stray_off %d held %d midi_held %d live %d waiting %d\n", line, fcore_overflow, fcore_violations,
                fcore_double_on, fcore_stray_off, fcore_midi_double_on, fcore_midi_stray_off, fcore_held_count(),
                fcore_midi_held_count(), route_live(&rt), route_waiting(&rt));
        bad = 1;
    }
    CHECK(!bad);
    CHECK_EQ(route_stats(&rt)->midi_on, route_stats(&rt)->midi_off);
    CHECK_EQ(route_stats(&rt)->op1_on,
             route_stats(&rt)->op1_off + route_stats(&rt)->op1_forgot + route_stats(&rt)->op1_wait_dropped);
    CHECK_EQ(route_stats(&rt)->full, 0);
}
#define CHECK_CLEAN() check_clean(__LINE__)

/* ================= P5-A1: one case per Guard branch ================= */

/* passing Guard, synth: exactly op1_key_down(&{pitch, vel, 0, OP1_NOTE_SCALE_FINAL}, 0), then op1_key_up */
static void test_a1_pass_synth(void)
{
    int32_t h;
    setup(SY);
    h = on(SY, 60, 100, 0);
    CHECK(h >= 0);
    CHECK_EQ(fcore_nlog, 1);
    check_down(0, 60, 100, OP1_NOTE_SCALE_FINAL, 0);
    off(SY, 60, h);
    CHECK_EQ(fcore_nlog, 2);
    check_up(1, 60, OP1_NOTE_SCALE_FINAL);
    h = on(SY, 0, 1, 0);       /* range ends */
    off(SY, 0, h);
    h = on(SY, 127, 127, 0);
    off(SY, 127, h);
    check_down(2, 0, 1, OP1_NOTE_SCALE_FINAL, 0);
    check_down(4, 127, 127, OP1_NOTE_SCALE_FINAL, 0);
    h = on(SY, 61, 90, 5);     /* an offset on a synth event: param stays 0 */
    check_down(6, 61, 90, OP1_NOTE_SCALE_FINAL, 0);
    off(SY, 61, h);
    CHECK_EQ(count_kind(FCORE_MIDI, 0), 0);
    CHECK_CLEAN();
}

/* passing Guard, drums: op1_key_down(&{pad + 0x35, vel, 0, 0}, offset), then op1_key_up(&{pad + 0x35, 0, 0, 0}) */
static void test_a1_pass_drum(void)
{
    int32_t h, h2;
    setup(DR);
    h = on(DR, 2, 90, 1);
    CHECK(h >= 0);
    CHECK_EQ(fcore_nlog, 1);
    check_down(0, 0x37, 90, 0, 1);
    off(DR, 2, h);
    check_up(1, 0x37, 0);
    h = on(DR, 0, 127, -24);
    h2 = on(DR, 23, 5, 24);
    check_down(2, 0x35, 127, 0, -24);
    check_down(3, 0x4C, 5, 0, 24);
    off(DR, 23, h2);
    off(DR, 0, h);
    check_up(4, 0x4C, 0);
    check_up(5, 0x35, 0);
    CHECK_EQ(fcore_nlog, 6);
    CHECK_CLEAN();
}

/* mode word or play mode different from the part's mode: note-on dropped; a note-off waits */
static void test_a1_mode_mismatch(void)
{
    int part, which;
    for (part = SY; part <= DR; part++) {
        for (which = 0; which < 2; which++) {
            int32_t h;
            setup(part);
            if (which == 0) r246_host_mode_word = 1 - part; else r246_host_play_mode = 1 - part;
            CHECK_EQ(on(part, 5, 100, 0), NONE);
            CHECK_EQ(fcore_nlog, 0);
            CHECK_EQ(route_stats(&rt)->op1_on_dropped, 1);
            fcore_set_mode(part);
            h = on(part, 5, 100, 0);
            CHECK(h >= 0);
            CHECK_EQ(fcore_nlog, 1);
            if (which == 0) r246_host_mode_word = 1 - part; else r246_host_play_mode = 1 - part;
            off(part, 5, h);
            CHECK_EQ(fcore_nlog, 1);                    /* waits */
            CHECK_EQ(route_waiting(&rt), 1);
            fcore_set_mode(part);
            route_tick(&rt);                           /* the mode word is the latched one again: no mode change */
            CHECK_EQ(fcore_nlog, 2);
            CHECK(is_up(1, part == SY ? 5 : 0x35 + 5));
            CHECK_CLEAN();
        }
    }
}

/* busy byte set: note-ons of both parts dropped, note-offs wait */
static void test_a1_busy(void)
{
    int part;
    for (part = SY; part <= DR; part++) {
        int32_t h;
        setup(part);
        r246_host_busy = 1;
        CHECK_EQ(on(part, 7, 100, 0), NONE);
        CHECK_EQ(fcore_nlog, 0);
        r246_host_busy = 0;
        h = on(part, 7, 100, 0);
        r246_host_busy = 1;
        off(part, 7, h);
        route_tick(&rt);
        CHECK_EQ(fcore_nlog, 1);
        CHECK_EQ(route_waiting(&rt), 1);
        r246_host_busy = 0;
        route_tick(&rt);
        CHECK_EQ(fcore_nlog, 2);
        CHECK_EQ(fcore_log[1].kind, FCORE_UP);
        CHECK_EQ(route_stats(&rt)->op1_off_waited, 1);
        CHECK_CLEAN();
    }
}

/* lock byte: a synth note-on is dropped (as the P2 spike), a synth note-off waits; drum calls go out */
static void test_a1_lock(void)
{
    int32_t h;
    setup(SY);
    r246_host_lock = 1;
    CHECK_EQ(on(SY, 64, 80, 0), NONE);
    CHECK_EQ(fcore_nlog, 0);
    CHECK_EQ(route_stats(&rt)->op1_on_dropped, 1);
    r246_host_lock = 0;
    h = on(SY, 64, 80, 0);
    CHECK(h >= 0);
    check_down(0, 64, 80, OP1_NOTE_SCALE_FINAL, 0);
    r246_host_lock = 1;
    off(SY, 64, h);
    route_tick(&rt);
    CHECK_EQ(fcore_nlog, 1);
    CHECK_EQ(route_waiting(&rt), 1);
    r246_host_lock = 0;
    route_tick(&rt);
    check_up(1, 64, OP1_NOTE_SCALE_FINAL);
    CHECK_CLEAN();

    setup(DR);
    r246_host_lock = 1;
    h = on(DR, 4, 80, 0);
    off(DR, 4, h);
    CHECK_EQ(fcore_nlog, 2);
    check_down(0, 0x39, 80, 0, 0);
    check_up(1, 0x39, 0);
    r246_host_lock = 0;
    CHECK_CLEAN();
}

/* engine kit != drum slot: drum note-on dropped, drum note-off waits; the slot is compared & 7; synth unaffected */
static void test_a1_kit(void)
{
    int32_t h;
    setup(DR);
    r246_host_engine_kit = 4;
    CHECK_EQ(on(DR, 1, 100, 0), NONE);
    CHECK_EQ(fcore_nlog, 0);
    r246_host_engine_kit = 3;
    r246_host_drum_slot = 8 + 3;                   /* & 7 == 3: loaded */
    h = on(DR, 1, 100, 0);
    CHECK(h >= 0);
    r246_host_drum_slot = 5;                       /* kit change: the engine kit still 3 */
    off(DR, 1, h);
    route_tick(&rt);
    CHECK_EQ(fcore_nlog, 1);
    r246_host_engine_kit = 5;
    route_tick(&rt);
    CHECK_EQ(fcore_nlog, 2);
    check_up(1, 0x36, 0);
    CHECK_CLEAN();

    setup(SY);
    r246_host_engine_kit = 6;
    h = on(SY, 50, 100, 0);
    off(SY, 50, h);
    CHECK_EQ(fcore_nlog, 2);
    r246_host_engine_kit = 3;
    CHECK_CLEAN();
}

/* each missing drum voice object: drum note-on dropped, note-off waits until it exists */
static void test_a1_voices(void)
{
    int v;
    for (v = 0; v < R246_DRUM_VOICES; v++) {
        int32_t h;
        uintptr_t keep;
        setup(DR);
        keep = r246_host_drum_voice[v];
        r246_host_drum_voice[v] = 0;
        CHECK_EQ(on(DR, 9, 100, 0), NONE);
        CHECK_EQ(fcore_nlog, 0);
        r246_host_drum_voice[v] = keep;
        h = on(DR, 9, 100, 0);
        r246_host_drum_voice[v] = 0;
        off(DR, 9, h);
        route_tick(&rt);
        CHECK_EQ(fcore_nlog, 1);
        r246_host_drum_voice[v] = keep;
        route_tick(&rt);
        CHECK_EQ(fcore_nlog, 2);
        CHECK(is_up(1, 0x35 + 9));
        CHECK_CLEAN();
    }
}

/* held-note list: note-on dropped at 120 or more entries (and on an unreadable length); note-offs are not bound */
static void test_a1_held(void)
{
    int part;
    for (part = SY; part <= DR; part++) {
        int32_t h;
        setup(part);
        r246_host_held_len = 119;
        h = on(part, 3, 100, 0);
        CHECK(h >= 0);
        CHECK_EQ(fcore_nlog, 1);
        r246_host_held_len = 120;
        CHECK_EQ(on(part, 4, 100, 0), NONE);
        r246_host_held_len = 127;
        CHECK_EQ(on(part, 4, 100, 0), NONE);
        r246_host_held_len = -1;
        CHECK_EQ(on(part, 4, 100, 0), NONE);
        CHECK_EQ(fcore_nlog, 1);
        CHECK_EQ(route_stats(&rt)->op1_on_dropped, 3);
        r246_host_held_len = 125;
        off(part, 3, h);                           /* a note-off still goes out */
        CHECK_EQ(fcore_nlog, 2);
        CHECK_EQ(fcore_log[1].kind, FCORE_UP);
        r246_host_held_len = 0;
        CHECK_CLEAN();
    }
}

/* waiting note-offs go out at the next route_tick after the Guard clears, oldest first; a note-off whose Guard holds
 * goes out at once (another key: the order between keys does not matter) */
static void test_a1_wait_sent_fifo(void)
{
    int32_t a, b, c;
    setup(SY);
    a = on(SY, 60, 100, 0); b = on(SY, 62, 100, 0); c = on(SY, 64, 100, 0);
    r246_host_busy = 1;
    off(SY, 62, b);
    off(SY, 60, a);
    route_tick(&rt);
    CHECK_EQ(route_waiting(&rt), 2);
    CHECK_EQ(fcore_nlog, 3);
    r246_host_busy = 0;
    off(SY, 64, c);
    CHECK_EQ(fcore_nlog, 4);
    CHECK(is_up(3, 64));
    CHECK_EQ(route_waiting(&rt), 2);
    route_tick(&rt);
    CHECK_EQ(fcore_nlog, 6);
    CHECK(is_up(4, 62)); CHECK(is_up(5, 60));
    CHECK_CLEAN();
}

/* a waiting note-off is dropped on a notes reset (requested from another thread, performed by route_tick) */
static void test_a1_wait_dropped_reset(void)
{
    int32_t h;
    setup(SY);
    h = on(SY, 60, 100, 0);
    r246_host_lock = 1;
    off(SY, 60, h);
    CHECK_EQ(route_waiting(&rt), 1);
    fcore_notes_reset();                       /* the core ended the note */
    route_request_notes_reset(&rt);
    CHECK_EQ(route_waiting(&rt), 1);               /* the request only posts */
    r246_host_lock = 0;
    route_tick(&rt);
    route_tick(&rt);
    CHECK_EQ(fcore_nlog, 1);                        /* no note-off */
    CHECK_EQ(route_waiting(&rt), 0);
    CHECK_EQ(route_stats(&rt)->op1_wait_dropped, 1);
    CHECK_EQ(route_stats(&rt)->resets, 1);
    CHECK_CLEAN();
}

/* a waiting note-off is dropped on a mode change, and stays dropped when the mode comes back */
static void test_a1_wait_dropped_mode(void)
{
    int part;
    for (part = SY; part <= DR; part++) {
        int32_t h;
        setup(part);
        h = on(part, 10, 100, 0);
        r246_host_busy = 1;
        off(part, 10, h);
        fcore_set_mode(1 - part);                   /* set_playmode: the core resets the notes */
        fcore_notes_reset();
        r246_host_busy = 0;
        route_tick(&rt);
        CHECK_EQ(route_waiting(&rt), 0);
        CHECK_EQ(route_stats(&rt)->mode_changes, 1);
        CHECK_EQ(route_stats(&rt)->op1_wait_dropped, 1);
        fcore_set_mode(part);
        route_tick(&rt);
        CHECK_EQ(fcore_nlog, 1);
        CHECK_EQ(count_kind(FCORE_UP, 0), 0);
        CHECK_CLEAN();
    }
}

/* a sounding OP-1 note at a mode change is forgotten: its later note-off sends nothing (stale handle) */
static void test_a1_live_forgotten_on_mode_change(void)
{
    int32_t h;
    setup(DR);
    h = on(DR, 0, 100, 0);
    fcore_set_mode(SY);
    fcore_notes_reset();
    route_tick(&rt);
    off(DR, 0, h);
    CHECK_EQ(fcore_nlog, 1);
    CHECK_EQ(count_kind(FCORE_MIDI, 0), 0);
    CHECK_EQ(route_stats(&rt)->op1_forgot, 1);
    CHECK_CLEAN();
}

/* a forgotten note's handle stays stale when its slot is handed out again: its late note-off (the engine still
 * emits it) must not end the new note in that slot */
static void test_a1_stale_handle_reused_slot(void)
{
    int32_t h1, h2;
    setup(SY);
    h1 = on(SY, 60, 100, 0);
    fcore_notes_reset();
    route_request_notes_reset(&rt);
    route_tick(&rt);
    h2 = on(SY, 62, 100, 0);
    CHECK_EQ(h1 & 0xFF, h2 & 0xFF);            /* the same slot */
    CHECK(h1 != h2);
    off(SY, 60, h1);
    CHECK_EQ(fcore_nlog, 2);                   /* nothing for the stale handle */
    CHECK_EQ(route_live(&rt), 1);
    off(SY, 62, h2);
    CHECK(is_up(2, 62));
    CHECK_CLEAN();
}

/* generation wrap: a slot at generation 0xFFFF wraps to 1 (0 is skipped); the old handles stay stale */
static void test_a1_generation_wrap(void)
{
    int32_t h1, h2;
    int idx;
    setup(2);                                  /* MIDI only: no Guard involved */
    idx = rt.free_idx[rt.nfree - 1];           /* the slot handed out next */
    rt.slot[idx].gen = 0xFFFE;
    h1 = on(SY, 60, 100, 0);
    CHECK_EQ(h1 & 0xFF, idx);
    CHECK_EQ((uint32_t)h1 >> 8, 0xFFFF);
    off(SY, 60, h1);
    h2 = on(SY, 61, 100, 0);                   /* the same slot again: 0xFFFF + 1 wraps, 0 is skipped */
    CHECK_EQ(h2 & 0xFF, idx);
    CHECK_EQ((uint32_t)h2 >> 8, 1);
    off(SY, 60, h1);                           /* stale */
    off(SY, 60, (int32_t)idx);                 /* generation 0: never handed out */
    CHECK_EQ(fcore_nlog, 3);
    CHECK_EQ(route_live(&rt), 1);
    off(SY, 61, h2);
    check_midi(3, 0x80, 61, -1);
    CHECK_CLEAN();
}

/* route_init is load-time only: it zeroes the whole route_t, whatever the memory held (here every byte 0xA5): no live
 * slot, no waiting note-off, no pending request, stats 0, default channels, the mode word latched; routing works */
static void test_a1_init_load_time(void)
{
    const route_stats_t *st;
    int32_t h;
    fcore_reset(SY);
    memset(&rt, 0xA5, sizeof rt);
    route_init(&rt);
    st = route_stats(&rt);
    CHECK_EQ(route_waiting(&rt), 0);
    CHECK_EQ(route_live(&rt), 0);
    CHECK_EQ(rt.mode, SY);
    CHECK_EQ(st->op1_on, 0); CHECK_EQ(st->op1_off, 0); CHECK_EQ(st->op1_on_dropped, 0);
    CHECK_EQ(st->op1_off_waited, 0); CHECK_EQ(st->op1_wait_dropped, 0); CHECK_EQ(st->op1_forgot, 0);
    CHECK_EQ(st->midi_on, 0); CHECK_EQ(st->midi_off, 0); CHECK_EQ(st->resets, 0); CHECK_EQ(st->mode_changes, 0);
    CHECK_EQ(st->full, 0);
    CHECK_EQ(route_tick(&rt), 0);                  /* no request pending */
    h = on(SY, 60, 100, 0);
    CHECK(h >= 0);
    off(SY, 60, h);
    h = on(DR, 0, 90, 0);                          /* drums to MIDI on the default channel 10 */
    CHECK(h >= 0);
    off(DR, 0, h);
    CHECK_EQ(fcore_nlog, 4);
    check_midi(2, 0x99, 53, 90);
    route_request_release(&rt);                    /* requests after it work */
    CHECK_EQ(route_tick(&rt), ROUTE_RELEASE);
    CHECK_EQ(route_tick(&rt), 0);
    CHECK_CLEAN();
}

/* note-on emitted after the mode word changed but before route_tick latched it: the Guard drops it */
static void test_a1_switch_before_tick(void)
{
    setup(SY);
    fcore_set_mode(DR);
    CHECK_EQ(on(SY, 60, 100, 0), NONE);            /* still the OP-1 target (latched synth), Guard fails */
    CHECK_EQ(on(DR, 0, 100, 0) >= 0, 1);           /* drums still go to MIDI until route_tick */
    CHECK_EQ(count_kind(FCORE_DOWN, 0), 0);
    check_midi(0, 0x99, 53, 100);
    CHECK_EQ(fcore_violations, 0);
}

/* out of range note-ons are dropped with no call, on both targets; a bad part is ignored */
static void test_a1_out_of_range(void)
{
    engine_event_t ev;
    int mode;
    for (mode = SY; mode <= DR; mode++) {      /* mode SY: synth on the OP-1, drums on MIDI; mode DR: the other way */
        setup(mode);
        CHECK_EQ(on(SY, 128, 100, 0), NONE);
        CHECK_EQ(on(SY, 255, 100, 0), NONE);
        CHECK_EQ(on(DR, MODEL_PADS, 100, 0), NONE);
        CHECK_EQ(on(DR, 0, 100, -54), NONE);   /* offset outside -24..+24 (MIDI note would be -1) */
        CHECK_EQ(on(DR, 23, 100, 52), NONE);   /* (MIDI note would be 128) */
        CHECK_EQ(on(DR, 0, 100, -25), NONE);
        CHECK_EQ(on(DR, 0, 100, 25), NONE);
        CHECK_EQ(on(SY, 60, 0, 0), NONE);
        CHECK_EQ(on(SY, 60, 128, 0), NONE);
        CHECK_EQ(on(DR, 1, 0, 0), NONE);
        CHECK_EQ(on(DR, 1, 200, 0), NONE);
        ev.type = ENGINE_EV_NOTE_ON; ev.part = 2; ev.key = 60; ev.vel = 100; ev.offset = 0; ev.id = 99; ev.handle = 0;
        CHECK_EQ(route_emit(&rt, &ev), NONE);
        ev.type = ENGINE_EV_NOTE_OFF; ev.handle = 256;
        route_emit(&rt, &ev);
        CHECK_EQ(fcore_nlog, 0);
        CHECK_EQ(route_live(&rt), 0);
        CHECK_CLEAN();
    }
}

/* ================= P5-A2: S14 routing timeline ================= */

/* Drum mode current, synth channel 1, drum channel 10; the player switches to synth mode in the middle of step 8.
 * Before: drums on the OP-1, synth on MIDI channel 1. From the next step (step 9, tick 192): synth on the OP-1, drums
 * on MIDI channel 10. The core's reset ended the OP-1 drum notes (no note-off for them); the synth MIDI notes that
 * started before the switch get their MIDI note-off on channel 1; no MIDI note stays on. */
static void test_a2_s14(void)
{
    int s, i, sw, first_down = -1, first_drum_midi = -1, synth_midi_offs_after = 0;
    uint32_t t_switch = 7 * 24 + 10;
    setup(DR);
    for (s = 0; s < 16; s++) {
        model_synth_add_note(&proj, 0, s, 60 + s, 100, 2);    /* overlapping: each note lasts 2 steps */
        model_drum_set_hit(&proj, 0, s, s % 4, 90, 0);
    }
    CHECK_EQ(rt.chan[SY], 1);
    CHECK_EQ(rt.chan[DR], 10);
    CHECK_EQ(engine_start(&eng), ENGINE_OK);
    run_to(t_switch);
    sw = fcore_nlog;
    for (i = 0; i < sw; i++) {
        if (fcore_log[i].kind == FCORE_MIDI) {
            CHECK((fcore_log[i].msg[0] == 0x90 || fcore_log[i].msg[0] == 0x80));   /* synth part, channel 1 */
            CHECK(fcore_log[i].msg[1] >= 60 && fcore_log[i].msg[1] < 76);
        } else {
            CHECK_EQ(fcore_log[i].n.extra, 0);                                   /* drum notes only */
            CHECK(fcore_log[i].n.note >= 0x35 && fcore_log[i].n.note <= 0x38);
        }
    }
    CHECK_EQ(count_kind(FCORE_DOWN, 0), 8);
    CHECK_EQ(count_kind(FCORE_UP, 0), 7);           /* the drum hit of step 8 still sounds */
    /* the switch: set_playmode writes the mode word, resets the notes (OP1_EV_NOTES_RESET), the core follows */
    r246_host_busy = 1;
    r246_host_mode_word = SY;
    fcore_notes_reset();
    route_request_notes_reset(&rt);
    block();
    r246_host_play_mode = SY;
    r246_host_busy = 0;
    run_to(24 * 16);
    stop_and_settle();
    for (i = sw; i < fcore_nlog; i++) {
        if (fcore_log[i].kind == FCORE_DOWN && first_down < 0) first_down = i;
        if (fcore_log[i].kind == FCORE_MIDI && (fcore_log[i].msg[0] & 0xF0) == 0x90 && first_drum_midi < 0) first_drum_midi = i;
        if (fcore_log[i].kind == FCORE_MIDI && fcore_log[i].msg[0] == 0x80) synth_midi_offs_after++;
        if (fcore_log[i].kind == FCORE_MIDI && (fcore_log[i].msg[0] & 0xF0) == 0x90) CHECK_EQ(fcore_log[i].msg[0], 0x99);
        if (fcore_log[i].kind == FCORE_DOWN || fcore_log[i].kind == FCORE_UP) CHECK_EQ(fcore_log[i].n.extra, OP1_NOTE_SCALE_FINAL);
    }
    CHECK(first_down >= 0 && first_drum_midi >= 0);
    if (first_down >= 0) { CHECK_EQ(fcore_log[first_down].t, 192); CHECK_EQ(fcore_log[first_down].n.note, 68); }
    if (first_drum_midi >= 0) { CHECK_EQ(fcore_log[first_drum_midi].t, 192); check_midi(first_drum_midi, 0x99, 53 + 0, 90); }
    CHECK_EQ(synth_midi_offs_after, 2);            /* synth notes of steps 7 and 8 end on MIDI channel 1 */
    CHECK_EQ(count_kind(FCORE_DOWN, sw), 8);        /* synth steps 9..16 */
    CHECK_EQ(route_stats(&rt)->op1_forgot, 1);     /* the drum hit of step 8 */
    CHECK_EQ(route_stats(&rt)->mode_changes, 1);
    CHECK_EQ(route_stats(&rt)->midi_on, 8 + 8);
    CHECK_CLEAN();
}

/* synth -> game -> drum with live OP-1 notes and MIDI notes: the OP-1 notes are forgotten at each switch (no stray
 * call), in game mode both parts go to MIDI, every MIDI note-on gets its note-off */
static void test_a2_game_mode_transition(void)
{
    int32_t s60, s64, d1, g62, g5, d3, s65;
    int i;
    setup(SY);
    s60 = on(SY, 60, 100, 0);
    s64 = on(SY, 64, 100, 0);
    d1 = on(DR, 1, 100, 0);                    /* MIDI ch 10 */
    r246_host_busy = 1;                         /* -> game mode */
    r246_host_mode_word = 2;
    fcore_notes_reset();
    route_request_notes_reset(&rt);
    route_tick(&rt);
    r246_host_play_mode = 2;
    r246_host_busy = 0;
    route_tick(&rt);
    CHECK_EQ(rt.mode, 2);
    g62 = on(SY, 62, 90, 0);                    /* both parts on MIDI */
    g5 = on(DR, 5, 90, 0);
    check_midi(3, 0x90, 62, 90);
    check_midi(4, 0x99, 58, 90);
    off(SY, 60, s60);                           /* forgotten: nothing */
    r246_host_busy = 1;                         /* -> drum mode */
    fcore_set_mode(DR);
    fcore_notes_reset();
    route_request_notes_reset(&rt);
    route_tick(&rt);
    r246_host_busy = 0;
    d3 = on(DR, 3, 80, 0);                      /* OP-1 drums */
    s65 = on(SY, 65, 80, 0);                    /* MIDI ch 1 */
    off(SY, 64, s64); off(DR, 1, d1); off(SY, 62, g62); off(DR, 5, g5); off(DR, 3, d3); off(SY, 65, s65);
    for (i = 0; i < fcore_nlog; i++) CHECK(!is_up(i, 60) && !is_up(i, 64));
    CHECK_EQ(count_kind(FCORE_DOWN, 0), 3);
    CHECK_EQ(count_kind(FCORE_UP, 0), 1);
    CHECK_EQ(route_stats(&rt)->op1_forgot, 2);
    CHECK_EQ(route_stats(&rt)->midi_on, 4);
    CHECK_CLEAN();
}

/* ================= P5-A3: MIDI bytes ================= */

/* S42: synth mode, drum channel off: no MIDI message for the drum part, only the synth part sounds */
static void test_a3_s42(void)
{
    int s;
    setup(SY);
    route_set_midi_channel(&rt, DR, MODEL_MIDI_OFF);
    for (s = 0; s < 16; s++) {
        model_drum_set_hit(&proj, 0, s, s % 24, 100, 0);
        if (!(s & 3)) model_synth_add_note(&proj, 0, s, 48 + s, 100, 1);
    }
    engine_start(&eng);
    run_to(24 * 32);
    stop_and_settle();
    CHECK_EQ(count_kind(FCORE_MIDI, 0), 0);
    CHECK_EQ(count_kind(FCORE_DOWN, 0), 8);
    CHECK_EQ(count_kind(FCORE_UP, 0), 8);
    CHECK_CLEAN();
}

/* S43: synth mode, drum channel 10, step 1 pad 2 offset +1 velocity 90: 0x99 56 90, and 0x89 56 one step later */
static void test_a3_s43(void)
{
    setup(SY);
    model_drum_set_hit(&proj, 0, 0, 2, 90, 1);
    engine_start(&eng);
    run_to(24 * 2);
    CHECK_EQ(fcore_nlog, 2);
    check_midi(0, 0x99, 56, 90);
    CHECK_EQ(fcore_log[0].t, 0);
    check_midi(1, 0x89, 56, -1);
    CHECK_EQ(fcore_log[1].t, 24);
    stop_and_settle();
    CHECK_CLEAN();
}

/* channel 16, synth pitch numbers as stored, drum note range 53 + pad + offset, the target kept at note-on */
static void test_a3_channels_and_numbers(void)
{
    int32_t h[6];
    setup(DR);                                     /* synth part on MIDI */
    route_set_midi_channel(&rt, SY, 16);
    h[0] = on(SY, 0, 1, 0); h[1] = on(SY, 64, 100, 0); h[2] = on(SY, 127, 127, 0);
    check_midi(0, 0x9F, 0, 1); check_midi(1, 0x9F, 64, 100); check_midi(2, 0x9F, 127, 127);
    route_set_midi_channel(&rt, SY, 3);          /* a channel change does not move sounding notes */
    off(SY, 64, h[1]); off(SY, 0, h[0]); off(SY, 127, h[2]);
    check_midi(3, 0x8F, 64, 64); check_midi(4, 0x8F, 0, -1); check_midi(5, 0x8F, 127, -1);
    h[3] = on(SY, 64, 100, 0);
    check_midi(6, 0x92, 64, 100);
    off(SY, 64, h[3]);
    check_midi(7, 0x82, 64, -1);
    CHECK_CLEAN();

    setup(SY);                                     /* drum part on MIDI */
    route_set_midi_channel(&rt, DR, 1);
    h[0] = on(DR, 0, 50, -24); h[1] = on(DR, 23, 60, 24); h[2] = on(DR, 5, 70, 0);
    check_midi(0, 0x90, 29, 50); check_midi(1, 0x90, 100, 60); check_midi(2, 0x90, 58, 70);
    off(DR, 0, h[0]); off(DR, 23, h[1]); off(DR, 5, h[2]);
    check_midi(3, 0x80, 29, -1); check_midi(4, 0x80, 100, -1); check_midi(5, 0x80, 58, -1);
    CHECK_EQ(count_kind(FCORE_DOWN, 0) + count_kind(FCORE_UP, 0), 0);
    CHECK_CLEAN();

    /* defaults after route_init (synth 1, drums 10); off and invalid values */
    fcore_reset(SY);
    route_init(&rt);
    h[0] = on(DR, 1, 99, 0);
    check_midi(0, 0x99, 54, 99);
    off(DR, 1, h[0]);
    route_set_midi_channel(&rt, DR, 17);           /* ignored: channel 10 keeps playing */
    route_set_midi_channel(&rt, DR, 255);
    route_set_midi_channel(&rt, DR, -1);
    route_set_midi_channel(&rt, 2, 5);             /* bad part: ignored */
    CHECK_EQ(rt.chan[SY], 1);
    h[0] = on(DR, 1, 99, 0);
    check_midi(2, 0x99, 54, 99);
    off(DR, 1, h[0]);
    route_set_midi_channel(&rt, DR, MODEL_MIDI_OFF);
    CHECK_EQ(on(DR, 1, 99, 0), NONE);
    route_set_midi_channel(&rt, DR, 17);           /* ignored: stays off */
    CHECK_EQ(on(DR, 1, 99, 0), NONE);
    CHECK_EQ(fcore_nlog, 4);
    CHECK_CLEAN();
}

/* two pads that meet on one MIDI note (pad 2 + 0, pad 0 + 2 = note 55): each note-on gets its own note-off, in
 * the engine's order; a failed send gives no handle */
static void test_a3_overlapping_midi_note(void)
{
    int32_t a, b;
    setup(SY);
    a = on(DR, 2, 80, 0);
    b = on(DR, 0, 90, 2);
    check_midi(0, 0x99, 55, 80);
    check_midi(1, 0x99, 55, 90);
    off(DR, 2, a);
    check_midi(2, 0x89, 55, -1);
    off(DR, 0, b);
    check_midi(3, 0x89, 55, -1);
    CHECK_EQ(fcore_nlog, 4);
    fcore_midi_fail = 1;
    CHECK_EQ(on(DR, 0, 90, 2), NONE);
    fcore_midi_fail = 0;
    CHECK_EQ(route_live(&rt), 0);
    CHECK_CLEAN();
}

/* every MIDI note-on gets one note-off: both parts on MIDI (game mode), a dense pattern, stop in the middle */
static void test_a3_midi_balanced(void)
{
    int s;
    setup(2);
    CHECK_EQ(rt.mode, 2);
    route_set_midi_channel(&rt, DR, 1);          /* both parts on channel 1 as well */
    for (s = 0; s < 16; s++) {
        model_synth_add_note(&proj, 0, s, 50 + (s * 7) % 12, 64 + s, 1 + s % 5);
        model_synth_add_note(&proj, 0, s, 60 + (s * 5) % 7, 64 + s, 1 + s % 3);
        model_drum_set_hit(&proj, 0, s, s % 7, 100, (s % 5) - 2);
        model_drum_set_hit(&proj, 0, s, (s + 3) % 7, 100, 0);
    }
    engine_start(&eng);
    run_to(24 * 37 + 5);
    stop_and_settle();
    CHECK(route_stats(&rt)->midi_on > 100);
    CHECK_EQ(count_kind(FCORE_DOWN, 0), 0);
    CHECK_CLEAN();
}

/* ================= P5-A4: notes reset and same key ================= */

/* S45: synth mode, synth notes sound on the OP-1 and a drum note on MIDI channel 10; a notes reset (randomiser):
 * no later note-off for the OP-1 notes it ended, so a key that the player presses after the reset keeps sounding;
 * the MIDI note still gets its note-off; notes started after the reset get theirs */
static void test_a4_s45(void)
{
    int i, at;
    setup(SY);
    model_synth_add_note(&proj, 0, 0, 60, 100, 8);
    model_synth_add_note(&proj, 0, 0, 64, 100, 8);
    model_synth_add_note(&proj, 0, 9, 67, 100, 1);
    model_drum_set_hit(&proj, 0, 2, 0, 100, 0);
    engine_start(&eng);
    run_to(50);
    CHECK_EQ(fcore_held_count(), 2);
    fcore_notes_reset();                       /* the randomiser resets the core (caller's thread) */
    route_request_notes_reset(&rt);                /* OP1_EV_NOTES_RESET */
    at = fcore_nlog;
    fcore_held[60] = 1;                             /* the player presses C (pitch 60) after the reset */
    run_to(24 * 12);
    for (i = at; i < fcore_nlog; i++) CHECK(!is_up(i, 60) && !is_up(i, 64));
    CHECK_EQ(fcore_held[60], 1);                    /* the player's key keeps sounding */
    CHECK(is_midi(at, 0x89, 53));                  /* the drum MIDI note (step 3) still ends, at tick 72 */
    CHECK_EQ(fcore_log[at].t, 72);
    CHECK(is_down(at + 1, 67)); CHECK_EQ(fcore_log[at + 1].t, 216);
    CHECK(is_up(at + 2, 67)); CHECK_EQ(fcore_log[at + 2].t, 240);
    CHECK_EQ(fcore_nlog, at + 3);
    CHECK_EQ(route_stats(&rt)->resets, 1);
    CHECK_EQ(route_stats(&rt)->op1_forgot, 2);
    stop_and_settle();
    CHECK_EQ(fcore_nlog, at + 3);
    fcore_held[60] = 0;
    CHECK_CLEAN();
}

/* S17: steps 1 and 2 hold C4 with length 2: the first C4 stops when step 2 starts (note-off before the new note-on),
 * the second stops at the end of its own length (tick 72); nothing is left on. Same for a drum pad. */
static void test_a4_s17(void)
{
    setup(SY);
    model_synth_add_note(&proj, 0, 0, 60, 100, 2);
    model_synth_add_note(&proj, 0, 1, 60, 100, 2);
    engine_start(&eng);
    run_to(24 * 4);
    stop_and_settle();
    CHECK_EQ(fcore_nlog, 4);
    CHECK(is_down(0, 60)); CHECK_EQ(fcore_log[0].t, 0);
    CHECK(is_up(1, 60)); CHECK_EQ(fcore_log[1].t, 24);
    CHECK(is_down(2, 60)); CHECK_EQ(fcore_log[2].t, 24);
    CHECK(is_up(3, 60)); CHECK_EQ(fcore_log[3].t, 72);
    CHECK_CLEAN();

    setup(DR);                                     /* drum hits last one step */
    model_drum_set_hit(&proj, 0, 0, 7, 100, 0);
    model_drum_set_hit(&proj, 0, 1, 7, 100, 3);
    engine_start(&eng);
    run_to(24 * 3);
    stop_and_settle();
    CHECK_EQ(fcore_nlog, 4);
    check_down(0, 0x3C, 100, 0, 0);
    check_up(1, 0x3C, 0);
    check_down(2, 0x3C, 100, 0, 3);
    check_up(3, 0x3C, 0);
    CHECK_EQ(fcore_log[2].t, 24);
    CHECK_CLEAN();
}

/* Same key across a waiting note-off: an OP-1 note-off of key K is never sent after a later note-on of K. */
static void test_a4_same_key_deferral(void)
{
    int32_t h1, h2;
    /* (a) the note-off still cannot go out: the new note-on is dropped; the note-off goes out later, once */
    setup(SY);
    h1 = on(SY, 60, 100, 0);
    r246_host_lock = 1;
    off(SY, 60, h1);
    h2 = on(SY, 60, 100, 0);
    CHECK_EQ(h2, NONE);
    off(SY, 60, h2);
    r246_host_lock = 0;
    route_tick(&rt);
    CHECK_EQ(fcore_nlog, 2);
    CHECK(is_down(0, 60)); CHECK(is_up(1, 60));
    CHECK_CLEAN();

    /* (b) the Guard cleared before the new note-on: the waiting note-off goes first, then the note-on */
    setup(DR);
    h1 = on(DR, 3, 100, 0);
    r246_host_busy = 1;
    off(DR, 3, h1);
    r246_host_busy = 0;
    h2 = on(DR, 3, 110, 0);
    CHECK(h2 >= 0);
    CHECK_EQ(fcore_nlog, 3);
    CHECK(is_down(0, 0x38)); CHECK(is_up(1, 0x38)); CHECK(is_down(2, 0x38));
    off(DR, 3, h2);
    CHECK(is_up(3, 0x38));
    CHECK_CLEAN();

    /* (c) another key is not held back by a waiting note-off (which goes out at the next route_tick) */
    setup(SY);
    h1 = on(SY, 60, 100, 0);
    r246_host_busy = 1;
    off(SY, 60, h1);
    r246_host_busy = 0;
    h2 = on(SY, 62, 100, 0);
    CHECK(h2 >= 0);
    route_tick(&rt);
    off(SY, 62, h2);
    CHECK_EQ(fcore_nlog, 4);
    CHECK(is_down(0, 60)); CHECK(is_down(1, 62)); CHECK(is_up(2, 60)); CHECK(is_up(3, 62));
    CHECK_CLEAN();

    /* (d) with the engine (S17 pattern): the lock byte is set at the step-2 retrigger and clears 6 ticks later */
    setup(SY);
    model_synth_add_note(&proj, 0, 0, 60, 100, 2);
    model_synth_add_note(&proj, 0, 1, 60, 100, 2);
    engine_start(&eng);
    run_to(24);
    r246_host_lock = 1;
    run_to(30);
    r246_host_lock = 0;
    run_to(24 * 4);
    stop_and_settle();
    CHECK_EQ(fcore_nlog, 2);
    CHECK(is_down(0, 60)); CHECK_EQ(fcore_log[0].t, 0);
    CHECK(is_up(1, 60)); CHECK_EQ(fcore_log[1].t, 30);
    CHECK_EQ(route_stats(&rt)->op1_on_dropped, 1);
    CHECK_CLEAN();
}

/* stop / reset callbacks of the core (another thread) only post; route_tick reports it and the glue releases */
static void test_a4_release_request(void)
{
    int s;
    setup(DR);
    for (s = 0; s < 16; s++) {
        model_synth_add_note(&proj, 0, s, 40 + s, 100, 8);
        model_drum_set_hit(&proj, 0, s, s % 3, 100, 0);
    }
    engine_start(&eng);
    run_to(24 * 5 + 3);
    CHECK(fcore_held_count() > 0);
    CHECK(fcore_midi_held_count() > 0);
    route_request_release(&rt);
    route_request_release(&rt);
    CHECK(fcore_midi_held_count() > 0);             /* nothing happens on the requesting thread */
    block();                                       /* route_tick returns ROUTE_RELEASE: engine_release_all */
    CHECK_EQ(route_tick(&rt), 0);                  /* once */
    CHECK_EQ(engine_ledger_count(&eng), 0);
    CHECK_EQ(fcore_held_count(), 0);
    CHECK_EQ(fcore_midi_held_count(), 0);
    stop_and_settle();
    CHECK_CLEAN();
}

/* ================= support: fuzz, table bounds ================= */

static uint32_t rng = 12345;
static uint32_t rnd(uint32_t n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng % n; }

/* a dense pattern under random, short Guard failures and mode switches (the switch as R246 does it: busy, mode word,
 * notes reset, then the core follows): no call R246 would assert on, no double note-on, no stray note-off, nothing
 * left on, and every OP-1 note-on accounted for */
enum { FZ_BUSY, FZ_LOCK, FZ_KIT, FZ_VOICE, FZ_HELD, FZ_COUNT };

static void fuzz_set(int what, int bad, uint32_t v)
{
    switch (what) {
    case FZ_BUSY: r246_host_busy = (uint8_t)bad; break;
    case FZ_LOCK: r246_host_lock = (uint8_t)bad; break;
    case FZ_KIT: r246_host_engine_kit = bad ? 2 : 3; break;
    case FZ_VOICE: r246_host_drum_voice[v % 12] = bad ? 0 : 0x2000u; break;
    default: r246_host_held_len = bad ? (int32_t)(120 + v % 8) : (int32_t)(v % 120); break;
    }
}

static void test_fuzz_guard(void)
{
    int s, round, k;
    for (round = 0; round < 6; round++) {
        uint32_t t, hold[FZ_COUNT] = { 0 }, voice = 0;
        int lag = 0, mode = (int)rnd(2);
        setup(mode);
        engine_set_seed(&eng, 1 + (uint32_t)round);
        model_set_part_res(&proj, 0, SY, MODEL_RES_32);
        model_set_part_len(&proj, 0, DR, 12);
        for (s = 0; s < 16; s++) {
            model_synth_add_note(&proj, 0, s, 36 + (int)rnd(48), 1 + (int)rnd(127), 1 + (int)rnd(6));
            model_synth_add_note(&proj, 0, s, 36 + (int)rnd(48), 1 + (int)rnd(127), 1 + (int)rnd(3));
            model_drum_set_hit(&proj, 0, s, (int)rnd(24), 1 + (int)rnd(127), (int)rnd(9) - 4);
            model_drum_set_hit(&proj, 0, s, (int)rnd(24), 1 + (int)rnd(127), 0);
        }
        engine_start(&eng);
        for (t = 0; t < 24 * 400; t++) {
            uint32_t x = rnd(1000);
            if (lag && !--lag) { r246_host_play_mode = mode; r246_host_busy = 0; }
            for (k = 0; k < FZ_COUNT; k++) if (hold[k] && !--hold[k]) fuzz_set(k, 0, k == FZ_VOICE ? voice : rnd(120));
            if (!lag) {
                if (x < 4) {                                   /* mode switch */
                    mode = 1 - mode;
                    r246_host_busy = 1;
                    hold[FZ_BUSY] = 0;
                    r246_host_mode_word = mode;
                    fcore_notes_reset();
                    route_request_notes_reset(&rt);
                    lag = 1 + (int)rnd(4);
                } else if (x < 4 + 5 * FZ_COUNT) {               /* one Guard condition fails for 1..40 ticks */
                    k = (int)((x - 4) / 5);
                    if (!hold[k]) {
                        if (k == FZ_VOICE) voice = rnd(12);
                        fuzz_set(k, 1, k == FZ_VOICE ? voice : rnd(8));
                        hold[k] = 1 + rnd(40);
                    }
                } else if (x < 33) { fcore_notes_reset(); route_request_notes_reset(&rt); }   /* randomiser */
                else if (x < 35) route_request_release(&rt);
            }
            block();
        }
        /* settle: a stable core, then stop */
        r246_host_play_mode = r246_host_mode_word = mode;
        for (k = 0; k < FZ_COUNT; k++) fuzz_set(k, 0, k == FZ_VOICE ? voice : 0);
        block();
        stop_and_settle();
        CHECK(route_stats(&rt)->op1_on > 500);
        CHECK(route_stats(&rt)->midi_on > 500);
        CHECK(route_stats(&rt)->op1_on_dropped > 0);
        CHECK(route_stats(&rt)->op1_off_waited > 0);
        CHECK(route_stats(&rt)->op1_wait_dropped + route_stats(&rt)->op1_forgot > 0);
        CHECK_CLEAN();
    }
}

/* the slot table is the engine ledger's size: 152 notes at once fit; one more note-on is dropped, not crashed */
static void test_slot_bounds(void)
{
    static int32_t h[ROUTE_SLOTS];
    int k;
    setup(2);                                      /* everything on MIDI */
    route_set_midi_channel(&rt, DR, 2);
    for (k = 0; k < 128; k++) h[k] = on(SY, k, 100, 0);
    for (k = 0; k < MODEL_PADS; k++) h[128 + k] = on(DR, k, 100, k > 11 ? 24 : -24);
    for (k = 0; k < ROUTE_SLOTS; k++) CHECK(h[k] >= 0);
    CHECK_EQ(route_live(&rt), ROUTE_SLOTS);
    CHECK_EQ(on(DR, 5, 100, 0), NONE);
    CHECK_EQ(route_stats(&rt)->full, 1);
    for (k = 0; k < 128; k++) off(SY, k, h[k]);
    for (k = 0; k < MODEL_PADS; k++) off(DR, k, h[128 + k]);
    off(SY, 5, h[5]);                              /* a second note-off of one handle: ignored */
    off(SY, 5, 0x7FFFFF00);                        /* a handle that never was: ignored */
    CHECK_EQ(route_live(&rt), 0);
    rt.st.full = 0;
    CHECK_CLEAN();
}

int main(void)
{
    /* P5-A1 */
    test_a1_pass_synth();
    test_a1_pass_drum();
    test_a1_mode_mismatch();
    test_a1_busy();
    test_a1_lock();
    test_a1_kit();
    test_a1_voices();
    test_a1_held();
    test_a1_wait_sent_fifo();
    test_a1_wait_dropped_reset();
    test_a1_wait_dropped_mode();
    test_a1_live_forgotten_on_mode_change();
    test_a1_stale_handle_reused_slot();
    test_a1_generation_wrap();
    test_a1_init_load_time();
    test_a1_switch_before_tick();
    test_a1_out_of_range();
    /* P5-A2 */
    test_a2_s14();
    test_a2_game_mode_transition();
    /* P5-A3 */
    test_a3_s42();
    test_a3_s43();
    test_a3_channels_and_numbers();
    test_a3_overlapping_midi_note();
    test_a3_midi_balanced();
    /* P5-A4 */
    test_a4_s45();
    test_a4_s17();
    test_a4_same_key_deferral();
    test_a4_release_request();
    /* support */
    test_fuzz_guard();
    test_slot_bounds();
    return TEST_DONE();
}
