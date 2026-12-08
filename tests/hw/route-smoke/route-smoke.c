/* route-smoke: P5 hardware smoke test of the routing layer (arranger/route.c) on the STOCK hundekraft 3.2 core.
 * Never shipped. Results of the P5 run: docs/release.md.
 *
 * It does nothing until the player triggers it. Trigger: hold STOP and push the red encoder (STOP 0x23 held + 0x3E):
 * once to start, once more to stop; it stops by itself after 12 minutes. Hold STOP and push the blue encoder (0x3B) to
 * switch the speed between "dense" (default) and "tempo". STOP keeps its stock function; the pushes are taken only
 * while STOP is held, and any other key press or about 3 s ends the hold (as the P2 spike, core/c1-spike).
 *
 * While it runs, the feature tick (audio thread, every 64-sample block) plays a built-in 16-step pattern with a synth
 * part and a drum part through route_emit, the same event interface the engine uses (unique IDs, the same key released
 * before it starts again, note-offs carry the note-on's handle). route.c sends the part of the current mode to the
 * OP-1 through the Guard (op1_key_down / op1_key_up) and the other part to USB MIDI (synth channel 1, drums channel 10).
 *  - dense: a synth step every 4 blocks and a drum step every 4 blocks (2 blocks later); synth notes last 5, 7, 9 or
 *    11 blocks, drum hits 3 blocks, so a note-on or note-off is due on every block (S46). It sounds as a fast buzz.
 *  - tempo: both parts step in 1/16 notes at the OP-1 tempo; synth notes last 1 or 2 steps, drum hits 1 step. Slow
 *    enough to read the MIDI monitor and to hear which part plays.
 * Events: OP1_EV_NOTES_RESET posts a notes reset to route.c; OP1_EV_DISK (disk mode starts) stops the run and
 * releases every note, and the run cannot start again until disk mode ends ("rs disk mode").
 * No allocation, no file access, no raw firmware access except the reads in arranger/r246.h.
 * Toasts (lowercase and decimal: the native font draws uppercase as icons):
 * "rs on dense", "rs off", "rs dense"/"rs tempo"; while running every ~4 s alternately "rs o.. u.. n.. f.." and
 * "rs x.. w.. q.. r.. k.. m.."; after a stop "rs end o.. u.. n.. f.." and "rs end h.. l.. x.. w.. q.. r.. k..".
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_feature.h"
#include "route.h"
#include "r246.h"

#define KEY_STOP       0x23
#define KEY_BLUE_PUSH  0x3B
#define KEY_RED_PUSH   0x3E
#define STOP_TIMEOUT   2000u                 /* STOP counts as held for at most about 3 s */
#define MAX_BLOCKS     (12u * 60u * 689u)    /* 12 minutes of 64-sample blocks at 44.1 kHz */
#define TOAST_EVERY    2756u                 /* about 4 s */
#define TOAST_GAP      1700u                 /* about 2.5 s between the end toasts */
#define LEDGER         32
#define NO             0xFF

enum { DENSE = 0, TEMPO = 1 };
enum { T_NONE, T_ON, T_OFF, T_DISK, T_DENSE, T_TEMPO, T_COUNTS, T_STATE, T_END_COUNTS, T_END_STATE };

/* ---- the built-in pattern (16 steps) ---- */
static const uint8_t s_pitch[16][2] = {           /* 0 = none; repeats on steps 3-4, 7-8 and 15-16 retrigger */
    { 60, 67 }, { 62, 0 }, { 64, 0 }, { 64, 0 }, { 65, 72 }, { 67, 0 }, { 69, 0 }, { 69, 0 },
    { 71, 0 }, { 72, 64 }, { 74, 0 }, { 72, 0 }, { 71, 67 }, { 69, 0 }, { 67, 0 }, { 67, 0 } };
static const uint8_t s_vel[16] = { 100, 80, 90, 70, 100, 80, 90, 70, 100, 80, 90, 70, 100, 80, 90, 110 };
static const uint8_t d_pad[16][2] = {             /* NO = none */
    { 0, NO }, { 4, NO }, { 1, 12 }, { 4, NO }, { 0, 7 }, { 4, NO }, { 1, 23 }, { 4, NO },
    { 0, NO }, { 4, 9 }, { 1, NO }, { 4, NO }, { 0, 7 }, { 4, NO }, { 1, 12 }, { 5, 4 } };
static const int8_t d_off[16][2] = {
    { 0, 0 }, { 0, 0 }, { 3, 0 }, { 0, 0 }, { 0, -2 }, { 0, 0 }, { 0, 1 }, { 0, 0 },
    { 0, 0 }, { 0, 2 }, { 0, 0 }, { 0, 0 }, { 0, -2 }, { 0, 0 }, { 3, 0 }, { 1, 0 } };
static const uint8_t d_vel[16] = { 110, 70, 90, 70, 110, 70, 90, 70, 110, 70, 90, 70, 110, 70, 90, 120 };
static const uint8_t dense_len[4] = { 5, 7, 9, 11 };

/* ---- shared state (other threads only post) ---- */
static volatile uint8_t stop_held, red_taken, blue_taken, toggle_req, speed_req, toast_req, running, speed;
static volatile uint32_t blocks, stop_at;
static volatile uint8_t disk_on;                   /* OP1_EV_DISK: 1 while disk mode is on */

/* ---- audio-thread state ---- */
typedef struct { uint8_t used, part, key; int32_t handle; uint32_t id, end; } gen_note;
static route_t rt;
static gen_note led[LEDGER];
static uint8_t inited, end_stage, s_step, d_step, alt;
static uint32_t next_id = 1, run_blocks, cd_synth, cd_drum, period, next_toast, end_at;
static route_stats_t base;                         /* route stats at the start of the run */

/* ---- generator: the engine's event contract ---- */
static void gen_off(gen_note *g)
{
    engine_event_t ev;
    ev.type = ENGINE_EV_NOTE_OFF; ev.part = g->part; ev.key = g->key; ev.vel = 0; ev.offset = 0;
    ev.id = g->id; ev.handle = g->handle;
    g->used = 0;
    route_emit(&rt, &ev);
}

static void gen_on(int part, int key, int vel, int offset, uint32_t len)
{
    engine_event_t ev;
    gen_note *g = 0;
    int i;
    for (i = 0; i < LEDGER; i++)                       /* R13: the same key is released before it starts again */
        if (led[i].used && led[i].part == part && led[i].key == key) gen_off(&led[i]);
    for (i = 0; i < LEDGER && !g; i++) if (!led[i].used) g = &led[i];
    if (!g) return;                                   /* cannot happen: at most ~8 notes sound at once */
    ev.type = ENGINE_EV_NOTE_ON; ev.part = (uint8_t)part; ev.key = (uint8_t)key; ev.vel = (uint8_t)vel;
    ev.offset = (int8_t)offset; ev.id = next_id++; ev.handle = 0;
    if (!next_id) next_id = 1;
    g->used = 1; g->part = (uint8_t)part; g->key = (uint8_t)key; g->id = ev.id; g->end = blocks + len;
    g->handle = route_emit(&rt, &ev);
}

static void release_all(void)
{
    int i;
    for (i = 0; i < LEDGER; i++) if (led[i].used) gen_off(&led[i]);
}

static void synth_step(void)
{
    int k, i = s_step;
    for (k = 0; k < 2; k++) {
        if (!s_pitch[i][k]) continue;
        gen_on(MODEL_PART_SYNTH, s_pitch[i][k], s_vel[i], 0,
               speed == DENSE ? dense_len[(i + k) & 3] : period * (uint32_t)(1 + ((i + k) & 1)));
    }
    s_step = (uint8_t)((s_step + 1) & 15);
}

static void drum_step(void)
{
    int k, i = d_step;
    for (k = 0; k < 2; k++) {
        if (d_pad[i][k] == NO) continue;
        gen_on(MODEL_PART_DRUM, d_pad[i][k], d_vel[i], d_off[i][k], speed == DENSE ? 3u : period);
    }
    d_step = (uint8_t)((d_step + 1) & 15);
}

static uint32_t tempo_period(const op1_beat_t *b)  /* a 1/16 note in blocks: beat length (1/16384 samples) >> 20 >> 2 */
{
    uint32_t p = b->len > 0 ? (uint32_t)b->len >> 22 : 86u;
    return p < 8 ? 8 : p > 750 ? 750 : p;
}

static void start_run(void)
{
    base = *route_stats(&rt);
    run_blocks = 0; s_step = d_step = 0; end_stage = 0; alt = 0;
    cd_synth = 1; cd_drum = 3; next_toast = blocks + TOAST_EVERY;
    running = 1; toast_req = T_ON;
}

static void stop_run(void)
{
    running = 0;
    release_all();
    toast_req = T_OFF; end_stage = 1; end_at = blocks + TOAST_GAP;
}

static void smoke_tick(const op1_beat_t *b)
{
    uint32_t now = blocks + 1;
    int i;
    blocks = now;
    if (!inited) { route_init(&rt); inited = 1; }              /* channels: synth 1, drums 10 (defaults) */
    if (stop_held && now - stop_at > STOP_TIMEOUT) stop_held = 0;
    if (disk_on && running) stop_run();
    if (toggle_req) {
        toggle_req = 0;
        if (running) stop_run();
        else if (!disk_on) start_run();
        else toast_req = T_DISK;                               /* no start while disk mode is on */
    }
    if (speed_req) { speed_req = 0; speed ^= 1; toast_req = speed == DENSE ? T_DENSE : T_TEMPO; }
    if (route_tick(&rt) & ROUTE_RELEASE) release_all();
    for (i = 0; i < LEDGER; i++) if (led[i].used && (int32_t)(now - led[i].end) >= 0) gen_off(&led[i]);   /* due offs first */
    if (end_stage && (int32_t)(now - end_at) >= 0) {
        toast_req = end_stage == 1 ? T_END_COUNTS : T_END_STATE;
        end_stage = end_stage == 1 ? 2 : 0;
        end_at = now + TOAST_GAP;
    }
    if (!running) return;
    if (++run_blocks >= MAX_BLOCKS) { stop_run(); return; }
    period = speed == DENSE ? 4u : tempo_period(b);
    if (--cd_synth == 0) { cd_synth = period; synth_step(); }
    if (--cd_drum == 0) { cd_drum = period; drum_step(); }
    if ((int32_t)(now - next_toast) >= 0) {
        alt ^= 1;
        toast_req = alt ? T_COUNTS : T_STATE;
        next_toast = now + TOAST_EVERY;
    }
}

/* ---- toasts (main loop) ---- */
static char *put(char *o, const char *s) { while (*s) *o++ = *s++; return o; }
static char *dec(char *o, uint32_t v)                          /* no division: libgcc helpers are not wanted */
{
    static const uint32_t p10[7] = { 1000000, 100000, 10000, 1000, 100, 10, 1 };
    int k, started = 0;
    if (v > 9999999u) v = 9999999u;
    for (k = 0; k < 7; k++) {
        char c = '0';
        while (v >= p10[k]) { v -= p10[k]; c++; }
        if (c != '0' || started || k == 6) { *o++ = c; started = 1; }
    }
    return o;
}
static char *field(char *o, const char *label, uint32_t v) { o = put(o, label); return dec(o, v); }


static void show(uint8_t what)
{
    const route_stats_t *st = route_stats(&rt);
    char m[64], *o = m;
    int live = route_live(&rt), midi = route_live_midi(&rt);
    o = put(o, what == T_END_COUNTS || what == T_END_STATE ? "rs end" : "rs");
    if (what == T_ON) o = put(o, speed == DENSE ? " on dense" : " on tempo");
    else if (what == T_OFF) o = put(o, " off");
    else if (what == T_DISK) o = put(o, " disk mode");
    else if (what == T_DENSE) o = put(o, " dense");
    else if (what == T_TEMPO) o = put(o, " tempo");
    else if (what == T_COUNTS || what == T_END_COUNTS) {
        o = field(o, " o", st->op1_on - base.op1_on); o = field(o, " u", st->op1_off - base.op1_off);
        o = field(o, " n", st->midi_on - base.midi_on); o = field(o, " f", st->midi_off - base.midi_off);
    } else {
        if (what == T_END_STATE) {
            o = field(o, " h", (uint32_t)midi);
            o = field(o, " l", (uint32_t)(live - midi + route_waiting(&rt)));
        }
        o = field(o, " x", st->op1_on_dropped - base.op1_on_dropped);
        o = field(o, " w", st->op1_off_waited - base.op1_off_waited);
        o = field(o, " q", st->op1_wait_dropped - base.op1_wait_dropped + st->op1_forgot - base.op1_forgot);
        o = field(o, " r", st->resets - base.resets); o = field(o, " k", st->mode_changes - base.mode_changes);
        if (what == T_STATE) o = field(o, " m", (uint32_t)r246_mode_word());
    }
    *o = 0;
    op1_toast(m);
}

static void smoke_event(int id, int32_t arg)
{
    if (id == OP1_EV_NOTES_RESET) route_request_notes_reset(&rt);
    else if (id == OP1_EV_DISK) disk_on = arg == 1;
    else if (id == OP1_EV_SERVICE && toast_req) { uint8_t t = toast_req; toast_req = T_NONE; show(t); }
}

static int smoke_input(const op1_input *in)                    /* KeyHandler thread, before every stock handler */
{
    if (in->type != OP1_IN_KEY) return 0;
    if (in->code == KEY_STOP) { if (in->pressed) stop_at = blocks; stop_held = in->pressed; return 0; }   /* STOP keeps its function */
    if (in->code == KEY_RED_PUSH) {
        if (in->pressed && stop_held) { red_taken = 1; toggle_req = 1; return 1; }
        if (!in->pressed && red_taken) { red_taken = 0; return 1; }
        return 0;
    }
    if (in->code == KEY_BLUE_PUSH) {
        if (in->pressed && stop_held) { blue_taken = 1; speed_req = 1; return 1; }
        if (!in->pressed && blue_taken) { blue_taken = 0; return 1; }
        return 0;
    }
    if (in->pressed) stop_held = 0;                            /* any other key ends the combination */
    return 0;
}

const op1_feature_t FEATURE_routesmoke = { .api = OP1_FEATURE_API, .priority = 1000, .name = "route-smoke",
                                           .tick = smoke_tick, .event = smoke_event, .input = smoke_input };
