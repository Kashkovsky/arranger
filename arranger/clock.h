/* Step clock for the engine (plan P6, D4): turns the OP-1 beat clock (op1_beat_t, read once per 64-sample block in the
 * feature tick) into musical ticks, 96 per beat (engine.h). Pure C (freestanding, no allocation, no locks); it never
 * calls op1_beat_clock() itself: the caller passes the block's op1_beat_t (the host harness gives each translation unit
 * its own beat clock, tests/harness/op1_host.h).
 *
 * Phase. The clock keeps its own position in the beat (Q16 ticks) and an offset to the beat clock's position, fixed at
 * a start: the engine's step 1 starts in the block of the start, whatever the beat clock's phase (start control, MIDI
 * START), and on a beat when the beat clock restarts on one at the same moment (tape start).
 *  - While the beat clock moves (len > 0, step > 0, 0 <= next <= len) the position is LOCKED to it: every block the
 *    position is set to the beat clock's position (len - next) plus the offset. A small difference (MIDI clock jitter,
 *    a tempo change) is followed: ticks are caught up (at most CLK_MAX_TICKS per block) or held back, never repeated.
 *  - A large difference is a jump of the beat clock (it restarted on a beat: tape start, MIDI START, a locate). It is
 *    absorbed into the offset, so the engine's position does not jump (S41). "Large" is more than CLK_JUMP (1/8 beat),
 *    or, within CLK_ANCHOR_BLOCKS after clk_restart() / clk_anchor(), more than CLK_ANCHOR_TOL blocks of movement.
 *    A beat length change moves the position too (next stays, len changes): up to 1/8 beat (a tempo step of about
 *    12 %) it is followed, a larger instant step is absorbed.
 *  - When the beat clock starts to move after standing still, the difference is always absorbed.
 *  - While the beat clock stands still (it follows a stopped tape, or there is no clock yet) the clock runs on at its
 *    own phase at len (the last known beat length, else 120 BPM), in real time (0x100000 per block).
 * A tick is due at the first block start at which the position has reached it, so it is played never early and at
 * most one block late (onset delay 0..63 samples). Never early also holds when the beat clock steps back a little (a
 * late MIDI clock pulse): a tick is never played before the beat clock got to it. A start plays tick 0 in its block.
 *
 * Tape. clk_observe() reports the tape starting and stopping from op1_beat_t alone (not from the polled
 * OP1_EV_TRANSPORT): with follows_tape set, step going from 0 to moving is a tape start, from moving to 0 a tape stop.
 * Without follows_tape the beat clock does not show the tape; the glue then needs another source (see arranger.c).
 *
 * Threading: one thread (the audio thread, feature tick). No division in the hot path except two 64-bit divisions per
 * block (libgcc).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef ARRANGER_CLOCK_H
#define ARRANGER_CLOCK_H
#include <stdint.h>
#include "op1_plugin.h"

#define CLK_TICKS_PER_BEAT  96
#define CLK_ONE             65536                              /* one tick in Q16 */
#define CLK_BEAT            (CLK_TICKS_PER_BEAT * CLK_ONE)     /* one beat in Q16 ticks */
#define CLK_JUMP            (CLK_BEAT / 8)                     /* beat clock jumps larger than this are absorbed */
#define CLK_ANCHOR_BLOCKS   344                                /* ~0.5 s after a start / anchor request */
#define CLK_ANCHOR_TOL      8                                  /* in that window: jumps over 8 blocks of movement
                                                                  (11.6 ms; MIDI clock jitter of +-3 ms corrects by
                                                                  up to ~9 ms, test_clock) */
#define CLK_MAX_TICKS       8                                  /* most ticks per block (catch-up); the rest follow */
#define CLK_REALTIME        0x100000                           /* op1_beat_t.step at real time */
#define CLK_DEFAULT_LEN     (22050 << 14)                      /* 120 BPM when no beat length is known yet */

enum { CLK_TAPE_START = 1, CLK_TAPE_STOP = 2 };

typedef struct {
    int32_t len;          /* beat length in use, 1/16384 samples */
    int32_t ph;           /* position at the start of the next block (expected), Q16 ticks in the current beat (may
                             leave 0..CLK_BEAT by less than a beat while ticks are owed or held back) */
    int32_t off;          /* our position minus the beat clock's position, Q16 ticks, -CLK_BEAT/2 .. CLK_BEAT/2 */
    uint8_t kn;           /* next tick to emit in the current beat, 0..96 (96: tick 0 of the next beat) */
    uint8_t moved;        /* the beat clock moved in the last block */
    uint8_t restart;      /* clk_restart() pending: absorb at the next block */
    uint8_t have_prev, prev_follow;
    int32_t prev_step;
    uint16_t anchor;      /* blocks left in the anchor window */
    uint32_t jumps;       /* jumps absorbed (statistics, tests) */
} clk_t;

void clk_init(clk_t *c);
/* A start: the next clk_advance() returns tick 0 of the engine at once (step 1 in this block), and the anchor window
 * opens. Call it in the block of the start, before clk_advance(). */
void clk_restart(clk_t *c);
/* A beat clock jump is expected soon (the tape starts while the engine plays): open the anchor window only. */
void clk_anchor(clk_t *c);
/* Tape start / stop seen in this block's op1_beat_t: CLK_TAPE_* bits. Call once per block, before clk_advance(). */
int clk_observe(clk_t *c, const op1_beat_t *b);
/* Ticks due in this block (0..CLK_MAX_TICKS): call engine_tick() that many times. Call once per block. */
int clk_advance(clk_t *c, const op1_beat_t *b);
#endif
