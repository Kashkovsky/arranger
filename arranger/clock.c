/* Step clock (see clock.h for the phase, lock and tape rules).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "clock.h"

#define MIN_LEN   (256 << 14)          /* shorter beat lengths are not a clock (as plugins/in_a_room/sitting.c) */
#define MAX_STEP  (4 * CLK_REALTIME)   /* faster than 4x real time is not a clock either */

static int32_t wrap(int32_t x)         /* -> -CLK_BEAT/2 .. CLK_BEAT/2 (x is within a few beats) */
{
    while (x > CLK_BEAT / 2) x -= CLK_BEAT;
    while (x <= -(CLK_BEAT / 2)) x += CLK_BEAT;
    return x;
}

/* the beat clock's position in its beat (len - next of len), Q16 ticks 0..CLK_BEAT */
static int32_t phase(int32_t len, int32_t next) { return (int32_t)(((uint64_t)(uint32_t)(len - next) * CLK_BEAT) / (uint32_t)len); }

/* one block's advance at `step` (1/16384 samples per block), Q16 ticks */
static int32_t advance_of(int32_t step, int32_t len) { return (int32_t)(((uint64_t)(uint32_t)step * CLK_BEAT) / (uint32_t)len); }

static int moving(const op1_beat_t *b)
{
    return b->len >= MIN_LEN && b->step > 0 && b->step <= MAX_STEP && b->next >= 0 && b->next <= b->len;
}

void clk_init(clk_t *c)
{
    c->len = CLK_DEFAULT_LEN;
    c->ph = 0;
    c->off = 0;
    c->kn = 0;
    c->moved = 0;
    c->restart = 0;
    c->have_prev = 0;
    c->prev_follow = 0;
    c->prev_step = 0;
    c->anchor = 0;
    c->jumps = 0;
}

void clk_restart(clk_t *c)
{
    c->ph = 0;
    c->kn = 0;
    c->restart = 1;
    c->anchor = CLK_ANCHOR_BLOCKS;
}

void clk_anchor(clk_t *c) { c->anchor = CLK_ANCHOR_BLOCKS; }

int clk_observe(clk_t *c, const op1_beat_t *b)
{
    int out = 0;
    if (c->have_prev && c->prev_follow && b->follows_tape) {
        if (c->prev_step == 0 && b->step > 0) out |= CLK_TAPE_START;
        if (c->prev_step > 0 && b->step == 0) out |= CLK_TAPE_STOP;
    }
    c->have_prev = 1;
    c->prev_follow = b->follows_tape;
    c->prev_step = b->step;
    return out;
}

/* emits the ticks at or before the position (the clock has reached them), at most CLK_MAX_TICKS */
static int emit(clk_t *c)
{
    int n = 0;
    while (n < CLK_MAX_TICKS && ((int32_t)c->kn << 16) <= c->ph) {
        n++;
        if (c->kn == CLK_TICKS_PER_BEAT) { c->kn = 1; c->ph -= CLK_BEAT; }   /* tick 0 of the next beat */
        else c->kn++;
    }
    return n;
}

int clk_advance(clk_t *c, const op1_beat_t *b)
{
    int32_t d;
    int mv = moving(b), n;
    if (b->len >= MIN_LEN) c->len = b->len;
    if (mv) {
        int32_t diff = wrap(phase(b->len, b->next) + c->off - c->ph);
        d = advance_of(b->step, b->len);
        if (c->restart || !c->moved) {
            c->off = wrap(c->off - diff);                 /* a start, or moving again: our position stays */
        } else {
            int32_t lim = c->anchor ? CLK_ANCHOR_TOL * d : CLK_JUMP;
            if (lim > CLK_JUMP) lim = CLK_JUMP;
            if (diff > lim || diff < -lim) { c->off = wrap(c->off - diff); c->jumps++; }   /* a jump: absorbed */
            else c->ph += diff;                                                         /* locked */
        }
    } else {
        d = advance_of(CLK_REALTIME, c->len);             /* standing still: our own phase at len */
    }
    c->moved = (uint8_t)mv;
    c->restart = 0;
    if (c->anchor) c->anchor--;
    n = emit(c);
    c->ph += d;                                           /* where the next block starts */
    return n;
}
