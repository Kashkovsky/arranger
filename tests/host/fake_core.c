/* Host fake of the core calls that the routing layer makes (op1_key_down, op1_key_up, op1_midi_send) and of the R246
 * words in arranger/r246.h. Linked into every host test binary (the Makefile links every non-test_*.c helper); only
 * test_route.c looks at it. tests/harness/op1_host.h mocks none of these, so nothing clashes.
 * The fake logs every call with the test's time stamp (fcore_time), and it checks each OP-1 call against the R246 state
 * at that moment the way R246 would: a call that the real core would assert on, or one made while the busy byte is set,
 * counts as a violation. It also keeps a held set per note (as R246's pitch-keyed held list) and per MIDI channel and
 * note, so that tests can see doubled note-ons, stray note-offs and notes left on. Declarations: fake_core.h.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdint.h>
#include <string.h>
#include "fake_core.h"

volatile int32_t r246_host_mode_word, r246_host_play_mode, r246_host_drum_slot, r246_host_engine_kit;
volatile int32_t r246_host_held_len;
volatile uint8_t r246_host_busy, r246_host_lock;
volatile uintptr_t r246_host_drum_voice[R246_DRUM_VOICES];
volatile uintptr_t r246_host_player[2];                 /* PlayerManager [0] drum, [1] synth (r246.h) */
volatile uint8_t r246_host_seq_on[2];

fcore_call_t fcore_log[FCORE_LOG_MAX];
int fcore_nlog, fcore_overflow;
uint32_t fcore_time;
int fcore_violations;
int fcore_double_on, fcore_stray_off;
int fcore_midi_double_on, fcore_midi_stray_off;
int fcore_midi_fail;
uint8_t fcore_held[128];
uint8_t fcore_midi_held[16][128];

static void log_call(const fcore_call_t *c)
{
    if (fcore_nlog >= FCORE_LOG_MAX) { fcore_overflow = 1; return; }
    fcore_log[fcore_nlog] = *c;
    fcore_log[fcore_nlog].t = fcore_time;
    fcore_nlog++;
}

/* the R246 checks of key_down / key_up and the four note sinks: they assert unless the mode word equals the DSP play
 * mode and is the note's instrument, the busy byte is clear, the lock byte is clear for a synth note-off, and a drum
 * note is in 0x35..0x4C (arranger/r246.h, route.h) */
static int core_ok(const op1_note *n, int up)
{
    int synth = n->extra == OP1_NOTE_SCALE_FINAL, v;
    int32_t mode = r246_host_mode_word;
    if (mode != r246_host_play_mode || r246_host_busy) return 0;
    if (synth) return mode == R246_PM_SYNTH && !(up && r246_host_lock) && n->note >= 0 && n->note < 128;
    if (mode != R246_PM_DRUM || n->note < 0x35 || n->note > 0x4C) return 0;
    if (((uint32_t)r246_host_drum_slot & 7u) != (uint32_t)r246_host_engine_kit) return 0;
    for (v = 0; v < R246_DRUM_VOICES; v++) if (!r246_host_drum_voice[v]) return 0;
    if (!up && r246_host_held_len >= R246_HELD_CAP) return 0;
    return 1;
}

void op1_key_down(const op1_note *n, int param)
{
    fcore_call_t c;
    memset(&c, 0, sizeof c);
    c.kind = FCORE_DOWN; c.n = *n; c.param = param;
    log_call(&c);
    if (!core_ok(n, 0)) fcore_violations++;
    if (n->note >= 0 && n->note < 128) {
        if (fcore_held[n->note]) fcore_double_on++;
        fcore_held[n->note] = 1;
    }
}

void op1_key_up(const op1_note *n)
{
    fcore_call_t c;
    memset(&c, 0, sizeof c);
    c.kind = FCORE_UP; c.n = *n;
    log_call(&c);
    if (!core_ok(n, 1)) fcore_violations++;
    if (n->note >= 0 && n->note < 128) {
        if (!fcore_held[n->note]) fcore_stray_off++;
        fcore_held[n->note] = 0;
    }
}

int op1_midi_send(const uint8_t *msg, int len)
{
    fcore_call_t c;
    if (fcore_midi_fail) return -1;
    memset(&c, 0, sizeof c);
    c.kind = FCORE_MIDI; c.len = len;
    memcpy(c.msg, msg, len > 3 ? 3 : (size_t)len);
    log_call(&c);
    if (len == 3 && (msg[0] & 0xE0) == 0x80) {
        uint8_t *h = &fcore_midi_held[msg[0] & 15][msg[1] & 127];
        if ((msg[0] & 0xF0) == 0x90) { if (*h) fcore_midi_double_on++; (*h)++; }
        else if (*h) (*h)--;
        else fcore_midi_stray_off++;
    }
    return 0;
}

void fcore_reset(int mode)
{
    int v;
    fcore_nlog = fcore_overflow = 0;
    fcore_time = 0;
    fcore_violations = fcore_double_on = fcore_stray_off = fcore_midi_double_on = fcore_midi_stray_off = 0;
    fcore_midi_fail = 0;
    memset(fcore_held, 0, sizeof fcore_held);
    memset(fcore_midi_held, 0, sizeof fcore_midi_held);
    r246_host_mode_word = r246_host_play_mode = mode;
    r246_host_busy = r246_host_lock = 0;
    r246_host_drum_slot = 3;
    r246_host_engine_kit = 3;
    r246_host_held_len = 0;
    for (v = 0; v < R246_DRUM_VOICES; v++) r246_host_drum_voice[v] = 0x1000u + (uintptr_t)v * 16u;
    r246_host_player[0] = r246_host_player[1] = 0;      /* no player of ours; SEQ on in both modes */
    r246_host_seq_on[0] = r246_host_seq_on[1] = 1;
}

void fcore_notes_reset(void) { memset(fcore_held, 0, sizeof fcore_held); }

void fcore_set_mode(int mode) { r246_host_mode_word = r246_host_play_mode = mode; }

void fcore_set_seq(int mode, uintptr_t player, int on)
{
    r246_host_player[mode == R246_PM_DRUM ? 0 : 1] = player;
    r246_host_seq_on[mode == R246_PM_DRUM ? 0 : 1] = (uint8_t)(on != 0);
}

int fcore_held_count(void)
{
    int i, n = 0;
    for (i = 0; i < 128; i++) n += fcore_held[i];
    return n;
}

int fcore_midi_held_count(void)
{
    int c, i, n = 0;
    for (c = 0; c < 16; c++) for (i = 0; i < 128; i++) n += fcore_midi_held[c][i];
    return n;
}
