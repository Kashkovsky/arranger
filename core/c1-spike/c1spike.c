/* c1-spike: P2 feasibility probe for contract C1 (no-go: the four R246 note sinks assert on the DSP play mode, so
 * only the current mode's instrument can sound; results in docs/release.md). Never shipped.
 *
 * Loads on the STOCK hundekraft 3.2 core. Imports only op1_toast; everything else is a raw R246 address from the R246
 * disassembly (the ones the arranger reads are in arranger/r246.h). It does nothing until the player triggers it.
 *
 * Trigger: hold STOP and push the red encoder (STOP 0x23 held + 0x3E). Again: off. It stops by itself after 12 min.
 * While on, once per beat (OP-1 tempo; 120 BPM without a clock) on the feature tick (audio thread) it asks for
 *   - a synth note (MIDI 72) through voicectl_synth_note_on 0x01A84604, and
 *   - a drum hit (pad 0, pitch offset 0) through the drum note-on 0x01A84BA0,
 * and releases each after half a beat through 0x01A85058 / 0x01A84DAC.
 * Every guard below avoids a known R246 assert, and an R246 assert locks the OP-1 (0x01919AA8):
 *   - a sink is called only while the DSP core play mode (0xFF801038) is its instrument (VoiceCtl.cpp:243/387/447/534);
 *     a request for the other instrument is counted (x) and not sent;
 *   - the synth note-off waits while the VoiceCtl lock byte 0x01DFE730 is set (VoiceCtl.cpp:443 "Info: ... locked");
 *   - the drum note-off waits until all 12 drum voice objects exist and the kit is loaded (Core.cpp:1334);
 *   - nothing touches the held list while slot select or set_playmode runs (busy byte 0x01AB314C): they walk it
 *     with loops that end only at its end, so a list shrinking under them would run them through memory.
 * A note is released only while its own held-list entry (pitch, velocity, voice) is still there: a notes reset or
 * another source's note-off may have removed it. No MIDI (send_midi = 0), no allocation, no file access.
 * Toasts (lowercase, decimal): "c1 on", "c1 off", "c1 s.. d.. x.. f..", "c1 r. k. a. v. m."; after a stop the last two
 * again as "c1 end ...". s / d: synth notes / drum hits that sounded; x: requests for the other instrument, not sent;
 * f: requests a guard refused; r: notes resets; k: kit changes; a: the assert byte; v: drum voice objects; m: play mode.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (as the SDK).
 */
#include "op1_feature.h"
#pragma GCC optimize("no-tree-loop-distribute-patterns")          /* the firmware has no memcpy / memset */

/* ---- R246 state (the disassembly cited above) ---- */
#define CORE_PLAYMODE  (*(volatile const int32_t *)0xFF801038)   /* DSP core play mode: 0 synth, 1 drum, 2 game */
#define NEXT_PLAYMODE  (*(volatile const int32_t *)0x01DE4C40)   /* UI play mode (key_down routes on it) */
#define SYNTH_SLOT     (*(volatile const int32_t *)0xFF8016D4)
#define KIT_SLOT       (*(volatile const int32_t *)0xFF8016D8)   /* UI drum kit slot (OP1_DRUM_SLOT_CUR) */
#define ENGINE_KIT     (*(volatile const int32_t *)0x01AAAC10)   /* kit the DSP has loaded (dp_fw.c DRUM_SLOT) */
#define HELD           ((volatile const int32_t *)0x01DFE734)    /* held notes: 20-byte entries {note, vel, midi, extra, voice} */
#define HELD_COUNT     (*(volatile const int32_t *)0x01DFF134)   /* = HELD + 0xA00, FixedVector length (max 128) */
#define VC_LOCKED      (*(volatile const uint8_t *)0x01DFE730)   /* synth note-on returns, synth note-off asserts */
#define VC_BUSY        (*(volatile const uint8_t *)0x01AB314C)   /* slot select / set_playmode running (0x01A0CEF0) */
#define DRUM_VOICE     ((void *const volatile *)0x01AAAD30)      /* drum voice objects [12] */
#define ASSERTS_ON     (*(volatile const uint8_t *)0xFF9002F4)   /* R246 assert handler halts while nonzero */
#define SYNTH_ON       ((void (*)(const op1_note *))0x01A84604)
#define SYNTH_OFF      ((void (*)(const op1_note *))0x01A85058)
#define DRUM_ON        ((void (*)(const op1_note *, int))0x01A84BA0)
#define DRUM_OFF       ((void (*)(const op1_note *))0x01A84DAC)

#define PM_SYNTH 0
#define PM_DRUM  1
#define SYNTH_NOTE 72                                  /* C5 */
#define DRUM_NOTE  0x35                                /* pad 0: the drum sinks take pad + 0x35 (53..76) */
#define VEL 99                                         /* odd value: helps tell the spike's held entries from others */
#define MAX_BLOCKS (12u * 60u * 689u)                  /* 12 minutes of 64-sample blocks at 44.1 kHz */
#define TOAST_GAP 1700u                                /* about 2.5 s between the end toasts */
#define STOP_TIMEOUT 2000u                             /* STOP counts as held for at most about 3 s */
#define HELD_MAX 120                                   /* stay below the 128-entry FixedVector */
#define KEY_STOP 0x23
#define KEY_RED_PUSH 0x3E

enum { T_NONE, T_ON, T_OFF, T_COUNTS, T_STATE, T_END_COUNTS, T_END_STATE };

/* ---- shared state (tiny) ---- */
static volatile uint8_t stop_held, red_taken, toggle_req, toast_req, running;
static volatile uint32_t blocks, stop_at;
static volatile uint32_t reset_epoch, epoch0;          /* + 1 per OP1_EV_NOTES_RESET (caller thread) */
static volatile uint16_t c_synth, c_drum, c_cross, c_refused, c_kits;

/* ---- audio-thread state ---- */
typedef struct { uint8_t on, mode; int32_t note, vel, voice; uint32_t off_at; } spike_note;
static spike_note led[2];                              /* [0] synth note, [1] drum hit */
static uint32_t run_blocks, phase, beats, end_at;
static uint8_t end_stage;
static int32_t last_kit;

#define COUNT_CAP 9999u                                /* counters and toast numbers stop here (4 digits) */
static void inc(volatile uint16_t *c) { if (*c < COUNT_CAP) *c = (uint16_t)(*c + 1); }

static int entry_of(int32_t note)                      /* index of the held entry for note, -1 none, -2 list unreadable */
{
    int32_t n = HELD_COUNT;
    if (n < 0 || n > 128) return -2;
    for (int32_t i = 0; i < n; i++) if (HELD[i * 5] == note) return (int)i;
    return -1;
}

static int settled(void)                               /* core and UI agree on synth or drum, kit loaded */
{
    int32_t m = CORE_PLAYMODE;
    return m == NEXT_PLAYMODE && (m == PM_SYNTH || m == PM_DRUM) && (KIT_SLOT & 7) == ENGINE_KIT;
}

static int drum_voices(void)
{
    int n = 0;
    for (int i = 0; i < 12; i++) if (DRUM_VOICE[i]) n++;
    return n;
}

/* Due (or stopping): release the note if it is still ours; wait (keep it) while the sink would assert. */
static void release(spike_note *e)
{
    if (VC_BUSY) return;                               /* slot select / mode switch walking the list */
    if (CORE_PLAYMODE != e->mode || NEXT_PLAYMODE != e->mode) { e->on = 0; return; }   /* a switch resets notes */
    int i = entry_of(e->note);
    if (i == -2) return;                               /* unreadable now: try again next block */
    if (i < 0 || HELD[i * 5 + 1] != e->vel || HELD[i * 5 + 4] != e->voice) { e->on = 0; return; }   /* not ours */
    if (e->mode == PM_SYNTH ? VC_LOCKED != 0 : (!settled() || drum_voices() != 12)) return;
    e->on = 0;
    op1_note n = { e->note, 0, 0, { 0, 0, 0 }, 0 };
    if (e->mode == PM_SYNTH) SYNTH_OFF(&n); else DRUM_OFF(&n);
}

static void play(int inst, uint32_t len)
{
    spike_note *e = &led[inst];
    if (CORE_PLAYMODE != inst) { inc(&c_cross); return; }   /* never call the other instrument's sink */
    int32_t note = inst == PM_SYNTH ? SYNTH_NOTE : DRUM_NOTE, count = HELD_COUNT;
    if (e->on || VC_BUSY || !settled() || count < 0 || count >= HELD_MAX || entry_of(note) != -1) { inc(&c_refused); return; }
    if (inst == PM_SYNTH ? (VC_LOCKED || (uint32_t)SYNTH_SLOT > 7) : drum_voices() != 12) { inc(&c_refused); return; }
    op1_note n = { note, VEL, 0, { 0, 0, 0 }, 0 };
    if (inst == PM_SYNTH) SYNTH_ON(&n); else DRUM_ON(&n, 0);   /* drum: pitch param 0, no drum octave */
    int i = entry_of(note);
    if (i < 0) { inc(&c_refused); return; }            /* e.g. a synth voice mode that plays nothing */
    e->on = 1; e->mode = (uint8_t)inst; e->note = note; e->vel = HELD[i * 5 + 1]; e->voice = HELD[i * 5 + 4];
    e->off_at = blocks + len;
    inc(inst == PM_SYNTH ? &c_synth : &c_drum);
}

static void stop_run(void)
{
    running = 0; toast_req = T_OFF; end_stage = 1; end_at = blocks + TOAST_GAP;
}

static void spike_tick(const op1_beat_t *b)
{
    uint32_t now = blocks + 1;
    blocks = now;
    if (stop_held && now - stop_at > STOP_TIMEOUT) stop_held = 0;
    if (toggle_req) {
        toggle_req = 0;
        if (running) stop_run();
        else {
            c_synth = c_drum = c_cross = c_refused = c_kits = 0;
            epoch0 = reset_epoch; run_blocks = 0; beats = 0; phase = 0; end_stage = 0;
            last_kit = KIT_SLOT & 7; running = 1; toast_req = T_ON;
        }
    }
    for (int i = 0; i < 2; i++) if (led[i].on && (!running || (int32_t)(now - led[i].off_at) >= 0)) release(&led[i]);
    if (end_stage && (int32_t)(now - end_at) >= 0) {
        toast_req = end_stage == 1 ? T_END_COUNTS : T_END_STATE;
        end_stage = end_stage == 1 ? 2 : 0;
        end_at = now + TOAST_GAP;
    }
    if (!running) return;
    int32_t kit = KIT_SLOT & 7;
    if (kit != last_kit) { last_kit = kit; inc(&c_kits); }
    if (++run_blocks >= MAX_BLOCKS) { stop_run(); return; }
    uint32_t period = b->len > 0 ? (uint32_t)b->len >> 20 : 345u;      /* beat length in 64-sample blocks */
    if (period < 60) period = 60;
    if (period > 3000) period = 3000;
    if (++phase < period) return;
    phase = 0;
    beats++;
    play(PM_SYNTH, period >> 1);
    play(PM_DRUM, period >> 1);
    if ((beats & 15) == 0) toast_req = T_COUNTS;
    else if ((beats & 15) == 8) toast_req = T_STATE;
}

/* ---- toasts (main loop): R246's native font, so lowercase ASCII and digits only ---- */
static char *put(char *o, const char *s) { while (*s) *o++ = *s++; return o; }
static char *dec(char *o, uint32_t v)                  /* no division: libgcc is not linked */
{
    static const uint32_t p10[4] = { 1000, 100, 10, 1 };
    int started = 0;
    if (v > COUNT_CAP) v = COUNT_CAP;
    for (int k = 0; k < 4; k++) {
        char d = '0';
        while (v >= p10[k]) { v -= p10[k]; d++; }
        if (d != '0' || started || k == 3) { *o++ = d; started = 1; }
    }
    return o;
}
static char *field(char *o, const char *label, uint32_t v) { o = put(o, label); return dec(o, v); }

static void show(uint8_t what)
{
    char m[40], *o = m;
    o = put(o, what == T_END_COUNTS || what == T_END_STATE ? "c1 end" : "c1");
    if (what == T_ON) o = put(o, " on");
    else if (what == T_OFF) o = put(o, " off");
    else if (what == T_COUNTS || what == T_END_COUNTS) {
        o = field(o, " s", c_synth); o = field(o, " d", c_drum); o = field(o, " x", c_cross); o = field(o, " f", c_refused);
    } else {
        o = field(o, " r", reset_epoch - epoch0); o = field(o, " k", c_kits); o = field(o, " a", ASSERTS_ON);
        o = field(o, " v", (uint32_t)drum_voices()); o = field(o, " m", (uint32_t)CORE_PLAYMODE);
    }
    *o = 0;
    op1_toast(m);
}

static void spike_event(int id, int32_t arg)
{
    (void)arg;
    if (id == OP1_EV_NOTES_RESET) reset_epoch++;
    else if (id == OP1_EV_SERVICE && toast_req) { uint8_t t = toast_req; toast_req = T_NONE; show(t); }
}

static int spike_input(const op1_input *in)                    /* KeyHandler thread, before every stock handler */
{
    if (in->type != OP1_IN_KEY) return 0;
    if (in->code == KEY_STOP) { if (in->pressed) stop_at = blocks; stop_held = in->pressed; return 0; }   /* STOP keeps its stock function */
    if (in->code != KEY_RED_PUSH) { if (in->pressed) stop_held = 0; return 0; }   /* any other key ends the combo */
    if (in->pressed && stop_held) { red_taken = 1; toggle_req = 1; return 1; }
    if (!in->pressed && red_taken) { red_taken = 0; return 1; }
    return 0;
}

const op1_feature_t FEATURE_c1spike = { .api = OP1_FEATURE_API, .priority = 1000, .name = "c1-spike",
                                        .tick = spike_tick, .event = spike_event, .input = spike_input };
