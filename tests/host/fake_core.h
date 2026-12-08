/* Host fake of the core calls that the routing layer makes and of the R246 words (tests/host/fake_core.c).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef FAKE_CORE_H
#define FAKE_CORE_H
#include <stdint.h>
#include "op1_feature.h"
#include "r246.h"

enum { FCORE_DOWN = 1, FCORE_UP = 2, FCORE_MIDI = 3 };
typedef struct {
    uint32_t t;            /* fcore_time at the call */
    uint8_t kind;          /* FCORE_DOWN / FCORE_UP / FCORE_MIDI */
    op1_note n;            /* DOWN / UP: the note as passed */
    int param;             /* DOWN: the param */
    uint8_t msg[3];        /* MIDI */
    int len;
} fcore_call_t;

#define FCORE_LOG_MAX 65536
extern fcore_call_t fcore_log[FCORE_LOG_MAX];
extern int fcore_nlog, fcore_overflow;
extern uint32_t fcore_time;                          /* set by the test; stamped on every call */
extern int fcore_violations;                         /* calls R246 would assert on (or made while busy) */
extern int fcore_double_on, fcore_stray_off;         /* OP-1: note-on of a held note, note-off of a note not held */
extern int fcore_midi_double_on, fcore_midi_stray_off;   /* MIDI: note-on of a note that is on (allowed), stray off */
extern int fcore_midi_fail;                          /* 1: op1_midi_send fails */
extern uint8_t fcore_held[128];                      /* OP-1 held set, keyed by note (as R246's held list) */
extern uint8_t fcore_midi_held[16][128];             /* MIDI note-ons minus note-offs per channel and note */

void fcore_reset(int mode);        /* a settled core in `mode` where every Guard condition holds; empty logs */
void fcore_notes_reset(void);      /* what the core's notes reset does: the held set is empty */
void fcore_set_mode(int mode);     /* mode word and play mode */
void fcore_set_seq(int mode, uintptr_t player, int on);   /* PlayerManager: the mode's player object and SEQ on / off */
int fcore_held_count(void);
int fcore_midi_held_count(void);
#endif
