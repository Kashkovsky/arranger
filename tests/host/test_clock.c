/* Host tests for arranger/clock.c (P6-A2, S13 timing): the clock stays within one block of the beat clock over 10
 * minutes of simulated MIDI clock with jitter, runs at len while the beat clock stands still, absorbs beat clock jumps
 * (tape start, MIDI START restarts on a beat) without moving the engine, and reports tape start and stop from op1_beat_t.
 * One "block" is one call of clk_observe + clk_advance with the block's op1_beat_t (64 samples, step 0x100000 at real
 * time). Beat clock positions are in Q16 ticks (96 per beat), as clock.h.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "test_util.h"
#include "clock.h"
#include "engine.h"

#define SR        44100
#define BLOCK     64
#define TEN_MIN   ((600 * SR + BLOCK - 1) / BLOCK)       /* 413438 blocks */
#define LEN_BPM(bpm) ((int32_t)((2646000.0 / (bpm)) * 16384.0))

static int64_t sim_phase(int32_t len, int32_t next) { return ((int64_t)(len - next) * CLK_BEAT) / len; }

/* ---- a steady beat clock (OP-1 BPM, or the tape at a speed) ---- */
typedef struct { op1_beat_t b; int64_t beats; } steady_t;

static void steady_init(steady_t *s, int32_t len, int32_t next, int32_t step, int follows)
{
    memset(s, 0, sizeof *s);
    s->b.len = len; s->b.next = next; s->b.step = step; s->b.follows_tape = (uint8_t)follows;
}
static int64_t steady_pos(const steady_t *s) { return s->beats * CLK_BEAT + sim_phase(s->b.len, s->b.next); }
static void steady_block(steady_t *s)
{
    s->b.next -= s->b.step;
    while (s->b.next < 0) { s->b.next += s->b.len; s->beats++; }
}

/* ---- simulated external MIDI clock, 24 per beat with jitter, and the OP-1 beat clock following it. The stock beat
 * clock is a phase that counts down and wraps by the beat length (tape/countin.c:51-52); the beat length is
 * re-estimated from each beat's clocks (every 24 clocks, op1_feature_midi.h). With `resync` the phase also restarts on
 * each beat clock pulse (an early pulse jumps forward, a late one back): a harder test than the stock clock needs. ----
 */
typedef struct {
    double period, t0, jitter;     /* true clock period and start, samples; jitter +- samples */
    uint32_t rng;
    long np;                       /* next pulse index */
    double arr;                    /* its arrival time */
    double last_beat;
    int32_t len, next;
    int64_t beat;                  /* the beat clock's beat count */
    int resync;                    /* restart the phase on each beat pulse */
    long change_np;                /* from this pulse on (0: never) the clock runs at period2 */
    double period2, t_change;
    op1_beat_t b;
} midi_t;

static double rnd(midi_t *m)       /* -1 .. 1 */
{
    m->rng ^= m->rng << 13; m->rng ^= m->rng >> 17; m->rng ^= m->rng << 5;
    return (double)(m->rng & 0xFFFFFF) / (double)0x800000 - 1.0;
}
static void midi_arrival(midi_t *m)
{
    double t = m->change_np && m->np >= m->change_np ? m->t_change + (double)(m->np - m->change_np) * m->period2
                                                     : m->t0 + (double)m->np * m->period;
    m->arr = t + m->jitter * rnd(m);
}
/* a tempo change at a beat pulse: the clock source runs at bpm2 from there on */
static void midi_change(midi_t *m, long beat, double bpm2)
{
    m->change_np = beat * 24;
    m->t_change = m->t0 + (double)m->change_np * m->period;
    m->period2 = (double)SR * 60.0 / (bpm2 * 24.0);
}

static void midi_init(midi_t *m, double bpm, double jitter_ms, uint32_t seed)
{
    memset(m, 0, sizeof *m);
    m->period = (double)SR * 60.0 / (bpm * 24.0);
    m->t0 = 1000.0;
    m->jitter = jitter_ms * SR / 1000.0;
    m->rng = seed;
    m->len = LEN_BPM(bpm);         /* as if it had been following for a while */
    m->next = 0;
    m->beat = -1;
    m->last_beat = m->t0 - 24.0 * m->period;
    midi_arrival(m);
}

/* state at the start of block i (sample t), after the clocks that arrived before t */
static void midi_block(midi_t *m, long i)
{
    double t = (double)i * BLOCK;
    while (m->arr < t) {
        if (m->np % 24 == 0) {
            m->len = (int32_t)((m->arr - m->last_beat) * 16384.0);
            m->last_beat = m->arr;
            if (m->resync) {
                m->beat = m->np / 24;
                m->next = m->len - (int32_t)((t - m->arr) * 16384.0);
                while (m->next < 0) { m->next += m->len; m->beat++; }
            }
        }
        m->np++;
        midi_arrival(m);
    }
    m->b.len = m->len; m->b.next = m->next; m->b.step = CLK_REALTIME; m->b.follows_tape = 0;
}
static int64_t midi_pos(const midi_t *m) { return m->beat * CLK_BEAT + sim_phase(m->len, m->next); }
static void midi_after(midi_t *m) { m->next -= CLK_REALTIME; while (m->next < 0) { m->next += m->len; m->beat++; } }

/* ---- the "within one block" check: tick k of the engine (k = 0 at the start) must be emitted within one block of the
 * block in which the beat clock, offset to the start, first reaches k ticks (its position at the end of the block is
 * >= k) or first passes them (> k; the two differ when it lands exactly on k). With `resync` the beat clock may step
 * back a little at a late pulse; "first" keeps the check on the first time it got there. ---- */
static int64_t apos[TEN_MIN + 64];
static int32_t tick_block[TEN_MIN * 2];

static int check_within_one_block(long nblocks, long nticks, int64_t start, int *maxerr)
{
    long k, jr = 0, jp = 0;
    int bad = 0;
    *maxerr = 0;
    for (k = 0; k < nticks; k++) {
        int64_t target = start + (int64_t)k * CLK_ONE;
        int e = 0;
        while (jr + 1 < nblocks && apos[jr + 1] < target) jr++;    /* reaches during block jr */
        while (jp + 1 < nblocks && apos[jp + 1] <= target) jp++;   /* passes during block jp */
        if (tick_block[k] < jr) e = (int)(jr - tick_block[k]);
        if (tick_block[k] > jp) e = (int)(tick_block[k] - jp);
        if (e > *maxerr) *maxerr = e;
        if (e > 1) bad++;
        if (apos[tick_block[k]] < target) bad++;                   /* played before the beat clock got there */
    }
    return bad;
}

/* P6-A2: 10 minutes of jittered MIDI clock (optionally with a tempo change after 5 minutes); the step clock is started
 * at block 2000. Returns the ticks; *maxerr the largest error against the beat clock (blocks), *most the most ticks in a
 * block, *jumps the jumps absorbed. */
static long midi_run(double bpm, double bpm2, double jitter_ms, uint32_t seed, int resync, int *maxerr, int *most,
                     uint32_t *jumps)
{
    static midi_t m;
    clk_t c;
    long i, nt = 0, start_block = 2000;
    int64_t start = 0;
    midi_init(&m, bpm, jitter_ms, seed);
    m.resync = resync;
    if (bpm2 > 0) midi_change(&m, (long)(bpm * 5.0), bpm2);       /* after about 5 minutes */
    clk_init(&c);
    *most = 0;
    for (i = 0; i < start_block + TEN_MIN; i++) {
        int n, k;
        midi_block(&m, i);
        clk_observe(&c, &m.b);
        if (i == start_block) { clk_restart(&c); start = midi_pos(&m); }
        n = clk_advance(&c, &m.b);
        if (i >= start_block) {
            apos[i - start_block] = midi_pos(&m);
            for (k = 0; k < n; k++) tick_block[nt++] = (int32_t)(i - start_block);
            if (n > *most) *most = n;
        }
        midi_after(&m);
    }
    CHECK_EQ(check_within_one_block(TEN_MIN, nt, start, maxerr), 0);
    /* no drift: the tick count is the beat clock's movement since the start, to the tick */
    CHECK((nt - (long)((apos[TEN_MIN - 1] - start) / CLK_ONE)) <= 2 && (nt - (long)((apos[TEN_MIN - 1] - start) / CLK_ONE)) >= -1);
    *jumps = c.jumps;
    return nt;
}

static void test_midi_jitter_10min(void)
{
    static const uint32_t seeds[3] = { 0x1234567u, 0xC0FFEE1u, 0x5EED5EEDu };
    int maxerr, most, s;
    uint32_t jumps;
    long nt;
    for (s = 0; s < 3; s++) {                                  /* +-1 ms on every clock, three seeds */
        nt = midi_run(123.4, 0, 1.0, seeds[s], 1, &maxerr, &most, &jumps);
        CHECK(maxerr <= 1); CHECK(most <= 2); CHECK_EQ(jumps, 0);
        CHECK(nt > 118000 && nt < 119000);                     /* 600 s x 123.4 / 60 x 96 = 118464 */
        printf("midi jitter 1 ms, seed %d: %ld ticks, max error %d block(s), max %d ticks per block\n", s, nt, maxerr, most);
    }
    /* +-3 ms: a beat pulse can correct the phase forward by up to ~9 ms (the jitter plus the drift of a beat length
     * estimated from two jittered pulses) = 1.8 ticks, so a block may carry 3 ticks */
    nt = midi_run(123.4, 0, 3.0, 0xABCDEF1u, 1, &maxerr, &most, &jumps);
    CHECK(maxerr <= 1); CHECK(most <= 3); CHECK_EQ(jumps, 0);
    printf("midi jitter 3 ms: %ld ticks, max error %d block(s), max %d ticks per block\n", nt, maxerr, most);
    /* 123.4 -> 118 BPM after 5 minutes, the stock clock (phase wraps, the length follows the clocks): the new length
     * moves the beat fraction by up to 4.4 % of a beat, which is followed (caught up or held), not absorbed */
    nt = midi_run(123.4, 118.0, 1.0, 0x7E3907u, 0, &maxerr, &most, &jumps);
    CHECK(maxerr <= 1); CHECK(most <= 5); CHECK_EQ(jumps, 0);
    CHECK(nt > 115500 && nt < 116300);                         /* 5 min at 123.4 + 5 min at 118: 59232 + 56640 */
    printf("midi jitter 1 ms, 123.4 -> 118 BPM: %ld ticks, max error %d block(s), max %d ticks per block\n", nt, maxerr, most);
}

/* a steady OP-1 tempo for 10 minutes: exact, no error */
static void test_steady_10min(void)
{
    static steady_t s;
    clk_t c;
    long i, nt = 0;
    int maxerr;
    int64_t start;
    steady_init(&s, LEN_BPM(120.0), LEN_BPM(120.0) / 3, CLK_REALTIME, 0);
    clk_init(&c);
    start = steady_pos(&s);
    clk_restart(&c);
    for (i = 0; i < TEN_MIN; i++) {
        int n, k;
        clk_observe(&c, &s.b);
        apos[i] = steady_pos(&s);
        n = clk_advance(&c, &s.b);
        for (k = 0; k < n; k++) tick_block[nt++] = (int32_t)i;
        steady_block(&s);
    }
    CHECK_EQ(check_within_one_block(TEN_MIN, nt, start, &maxerr), 0);
    CHECK_EQ(maxerr, 1);                                   /* each tick at the first block start after the clock got there */
    CHECK_EQ(c.jumps, 0);
    CHECK_EQ(nt, 600 * 2 * 96);                            /* ticks 0 .. 115199 (tick 115200 falls inside the last block) */
}

/* the beat clock stands still (it follows a stopped tape): the clock runs on at len, in real time */
static void test_stand_still_runs_at_len(void)
{
    op1_beat_t b;
    clk_t c;
    long i, nt = 0;
    const long blocks = 3446;                              /* 5 s: 10 beats at 120 BPM */
    memset(&b, 0, sizeof b);
    b.len = LEN_BPM(120.0); b.next = 12345; b.step = 0; b.follows_tape = 1;
    clk_init(&c);
    clk_restart(&c);
    for (i = 0; i < blocks; i++) { CHECK_EQ(clk_observe(&c, &b), 0); nt += clk_advance(&c, &b); }
    CHECK(nt >= 960 && nt <= 961);
    /* 90 BPM: 7.5 beats in 5 s */
    b.len = LEN_BPM(90.0);
    clk_restart(&c);
    for (nt = 0, i = 0; i < blocks; i++) nt += clk_advance(&c, &b);
    CHECK(nt >= 720 && nt <= 721);
    /* no clock at all (len 0): the last known length (90 BPM) stays */
    b.len = 0;
    clk_restart(&c);
    for (nt = 0, i = 0; i < blocks; i++) nt += clk_advance(&c, &b);
    CHECK(nt >= 720 && nt <= 721);
    /* never a clock: 120 BPM */
    clk_init(&c);
    clk_restart(&c);
    for (nt = 0, i = 0; i < blocks; i++) nt += clk_advance(&c, &b);
    CHECK(nt >= 960 && nt <= 961);
}

/* tape start and stop from op1_beat_t: only while the beat clock follows the tape */
static void test_tape_observe(void)
{
    op1_beat_t b;
    clk_t c;
    memset(&b, 0, sizeof b);
    b.len = LEN_BPM(120.0); b.next = 1000; b.follows_tape = 1; b.step = 0;
    clk_init(&c);
    CHECK_EQ(clk_observe(&c, &b), 0);                      /* the first block has nothing to compare with */
    CHECK_EQ(clk_observe(&c, &b), 0);
    b.step = CLK_REALTIME;
    CHECK_EQ(clk_observe(&c, &b), CLK_TAPE_START);
    CHECK_EQ(clk_observe(&c, &b), 0);
    b.step = CLK_REALTIME / 2;                             /* varispeed: still playing */
    CHECK_EQ(clk_observe(&c, &b), 0);
    b.step = 0;
    CHECK_EQ(clk_observe(&c, &b), CLK_TAPE_STOP);
    CHECK_EQ(clk_observe(&c, &b), 0);
    b.follows_tape = 0; b.step = CLK_REALTIME;             /* free running: no tape information */
    CHECK_EQ(clk_observe(&c, &b), 0);
    b.step = 0;
    CHECK_EQ(clk_observe(&c, &b), 0);
    /* a start right at boot (no previous block) is not reported */
    clk_init(&c);
    b.follows_tape = 1; b.step = CLK_REALTIME;
    CHECK_EQ(clk_observe(&c, &b), 0);
}

/* runs `blocks` blocks of a steady clock, returns the ticks; the largest gap between ticks (blocks) in *gap */
static long run_steady(clk_t *c, steady_t *s, long blocks, long *last_tick_block, long base, int *gapmax, int *most)
{
    long i, nt = 0;
    for (i = 0; i < blocks; i++) {
        int n;
        clk_observe(c, &s->b);
        n = clk_advance(c, &s->b);
        if (n) {
            int gap = (int)(base + i - *last_tick_block);
            if (*last_tick_block >= 0 && gap > *gapmax) *gapmax = gap;
            *last_tick_block = base + i;
        }
        if (n > *most) *most = n;
        nt += n;
        steady_block(s);
    }
    return nt;
}

/* S41 / S24: the engine plays (started at its own phase); the tape starts and the beat clock restarts on a beat: the
 * jump is absorbed, so no tick is skipped or repeated and the spacing stays even */
static void test_tape_start_restart_absorbed(void)
{
    static steady_t s;
    clk_t c;
    long last = -1, nt;
    int gap = 0, most = 0;
    const int32_t len = LEN_BPM(120.0);                    /* one tick: 3.59 blocks */
    steady_init(&s, len, len / 2 + 777, CLK_REALTIME, 1);
    clk_init(&c);
    clk_restart(&c);
    nt = run_steady(&c, &s, 2000, &last, 0, &gap, &most);
    /* REC + start: the tape starts a few blocks after the push and the clock restarts on a beat */
    clk_anchor(&c);
    s.b.next = len;
    nt += run_steady(&c, &s, 2000, &last, 2000, &gap, &most);
    CHECK_EQ(c.jumps, 1);
    CHECK(gap <= 4);                                       /* 3.59 blocks per tick: never a 5-block hole */
    CHECK(most <= 1);                                      /* never a burst */
    CHECK(nt >= 1114 && nt <= 1116);                       /* 4000 blocks = 1114.6 ticks, unchanged by the jump */
    /* tape stop: the clock stands still at the same tempo; then the tape starts again elsewhere */
    s.b.step = 0;
    nt = run_steady(&c, &s, 1000, &last, 4000, &gap, &most);
    CHECK(nt >= 278 && nt <= 279);
    s.b.step = CLK_REALTIME; s.b.next = 100;               /* moving again: absorbed without the anchor window */
    nt = run_steady(&c, &s, 1000, &last, 5000, &gap, &most);
    CHECK(gap <= 4);
    CHECK(most <= 1);
    CHECK(nt >= 278 && nt <= 279);
    CHECK_EQ(c.jumps, 1);                                  /* (moving again is not counted as a jump) */
}

/* jumps outside the anchor window: up to 1/8 beat they are followed (caught up, at most CLK_MAX_TICKS a block, or held
 * back), larger ones are absorbed */
static void test_follow_and_jump(void)
{
    static steady_t s;
    clk_t c;
    long last = -1, nt;
    int gap = 0, most = 0, n;
    const int32_t len = LEN_BPM(120.0);
    steady_init(&s, len, len, CLK_REALTIME, 0);
    clk_init(&c);
    clk_restart(&c);
    run_steady(&c, &s, CLK_ANCHOR_BLOCKS + 10, &last, 0, &gap, &most);
    /* forward 11 ticks (under 1/8 beat): caught up, 8 then the rest */
    s.b.next -= 11 * (len / 96);
    clk_observe(&c, &s.b);
    n = clk_advance(&c, &s.b);
    CHECK_EQ(n, CLK_MAX_TICKS);
    steady_block(&s);
    clk_observe(&c, &s.b);
    n = clk_advance(&c, &s.b);
    CHECK(n >= 3 && n <= 4);
    steady_block(&s);
    CHECK_EQ(c.jumps, 0);
    /* back 5 ticks: held back, about 5 x 3.59 blocks without a tick */
    s.b.next += 5 * (len / 96);
    last = -1; gap = 0; most = 0;
    nt = run_steady(&c, &s, 40, &last, 0, &gap, &most);
    CHECK(nt <= 7);
    CHECK_EQ(c.jumps, 0);
    /* 30 ticks: a jump, absorbed */
    s.b.next = s.b.next > 30 * (len / 96) ? s.b.next - 30 * (len / 96) : s.b.next + len - 30 * (len / 96);
    last = -1; gap = 0; most = 0;
    nt = run_steady(&c, &s, 359, &last, 0, &gap, &most);
    CHECK_EQ(c.jumps, 1);
    CHECK(most <= 1);
    CHECK(nt >= 99 && nt <= 101);
}

/* a tempo change while locked (OP-1 BPM 120 -> 150): no jump, the tick rate follows */
static void test_tempo_change(void)
{
    static steady_t s;
    clk_t c;
    long last = -1, nt;
    int gap = 0, most = 0;
    int64_t p;
    steady_init(&s, LEN_BPM(120.0), 5000, CLK_REALTIME, 0);
    clk_init(&c);
    clk_restart(&c);
    run_steady(&c, &s, 1000, &last, 0, &gap, &most);
    p = sim_phase(s.b.len, s.b.next);                      /* the clock keeps its phase fraction */
    s.b.len = LEN_BPM(150.0);
    s.b.next = s.b.len - (int32_t)((p * s.b.len) / CLK_BEAT);
    nt = run_steady(&c, &s, 4134, &last, 1000, &gap, &most);   /* 6 s at 150 BPM = 15 beats = 1440 ticks */
    CHECK(nt >= 1439 && nt <= 1441);
    CHECK(most <= 1);
    CHECK_EQ(c.jumps, 0);
}

/* the tape at half speed (varispeed): the beat clock moves at step 0x80000, and so do the ticks */
static void test_varispeed(void)
{
    static steady_t s;
    clk_t c;
    long last = -1, nt;
    int gap = 0, most = 0;
    steady_init(&s, LEN_BPM(120.0), 9999, CLK_REALTIME / 2, 1);
    clk_init(&c);
    clk_restart(&c);
    nt = run_steady(&c, &s, 6891, &last, 0, &gap, &most);   /* 10 s at half speed: 10 beats */
    CHECK(nt >= 960 && nt <= 961);
}

/* ---- the anchor window: after clk_anchor() (tape start while playing) or clk_restart() (a start), a beat clock jump of
 * more than CLK_ANCHOR_TOL blocks of movement is absorbed for CLK_ANCHOR_BLOCKS blocks; outside the window only jumps
 * of more than CLK_JUMP are. `open`: 0 nothing, 1 clk_anchor, 2 clk_restart; the jump comes `wait` blocks later. ---- */
static void jump_case(int open, int32_t jump_q16, long wait, uint32_t *jumps, int *most, int *gap)
{
    static steady_t s;
    clk_t c;
    long last = -1;
    const int32_t len = LEN_BPM(120.0);
    *most = 0; *gap = 0;
    steady_init(&s, len, len / 3, CLK_REALTIME, 1);
    clk_init(&c);
    clk_restart(&c);
    run_steady(&c, &s, 2000, &last, 0, gap, most);           /* the start's own window is long closed */
    if (open == 1) clk_anchor(&c);
    if (open == 2) clk_restart(&c);
    last = -1; *gap = 0; *most = 0;
    run_steady(&c, &s, wait, &last, 0, gap, most);
    s.b.next -= (int32_t)(((int64_t)jump_q16 * len) / CLK_BEAT);   /* the beat clock jumps forward */
    if (s.b.next < 0) s.b.next += len;
    run_steady(&c, &s, 400, &last, wait, gap, most);
    *jumps = c.jumps;
}

static void test_anchor_window(void)
{
    const int32_t d = (int32_t)(((int64_t)CLK_REALTIME * CLK_BEAT) / LEN_BPM(120.0));   /* one block of movement */
    uint32_t jumps;
    int most, gap;
    /* 8 ticks (about 29 blocks) inside the window, after clk_anchor and after clk_restart: absorbed, no burst, no hole */
    jump_case(1, 8 * CLK_ONE, 100, &jumps, &most, &gap);
    CHECK_EQ(jumps, 1); CHECK(most <= 1); CHECK(gap <= 4);
    jump_case(2, 8 * CLK_ONE, 100, &jumps, &most, &gap);
    CHECK_EQ(jumps, 1); CHECK(most <= 1); CHECK(gap <= 4);
    jump_case(1, 5 * CLK_ONE, 300, &jumps, &most, &gap);      /* late in the window */
    CHECK_EQ(jumps, 1); CHECK(most <= 1); CHECK(gap <= 4);
    /* the same jump outside the window (none opened, or opened and run out): followed */
    jump_case(0, 8 * CLK_ONE, 100, &jumps, &most, &gap);
    CHECK_EQ(jumps, 0); CHECK(most >= 8);
    jump_case(1, 8 * CLK_ONE, CLK_ANCHOR_BLOCKS + 10, &jumps, &most, &gap);
    CHECK_EQ(jumps, 0);
    /* the boundary: CLK_ANCHOR_TOL + 0.5 blocks of movement is a jump in the window, CLK_ANCHOR_TOL - 0.5 is followed */
    jump_case(1, d * (2 * CLK_ANCHOR_TOL + 1) / 2, 100, &jumps, &most, &gap);
    CHECK_EQ(jumps, 1);
    jump_case(1, d * (2 * CLK_ANCHOR_TOL - 1) / 2, 100, &jumps, &most, &gap);
    CHECK_EQ(jumps, 0);
    CHECK_EQ(CLK_ANCHOR_TOL, 8);                               /* the boundary cases above are at 7.5 and 8.5 blocks */
}

/* op1_beat_t values that are not a moving clock: next outside 0..len, step above 4x real time; and tape observation
 * needs the clock to follow the tape in both blocks */
static void test_not_a_clock(void)
{
    static steady_t s;
    clk_t c;
    op1_beat_t b;
    long last = -1, nt;
    int gap = 0, most = 0, i;
    const int32_t len = LEN_BPM(120.0);
    steady_init(&s, len, len / 2, CLK_REALTIME, 0);
    clk_init(&c);
    clk_restart(&c);
    run_steady(&c, &s, 500, &last, 0, &gap, &most);
    b = s.b; b.next = -5000;                                   /* next < 0: stands still, runs at len (~13.9 ticks) */
    for (nt = 0, i = 0; i < 50; i++) nt += clk_advance(&c, &b);
    CHECK(nt >= 13 && nt <= 15);
    b.next = len + 5000;                                       /* next > len: the same */
    for (nt = 0, i = 0; i < 50; i++) nt += clk_advance(&c, &b);
    CHECK(nt >= 13 && nt <= 15);
    b = s.b; b.step = 5 * CLK_REALTIME;                        /* faster than 4x: not a clock (real time) */
    for (nt = 0, i = 0; i < 50; i++) { nt += clk_advance(&c, &b); b.next -= b.step; while (b.next < 0) b.next += len; }
    CHECK(nt >= 13 && nt <= 15);
    /* tape start / stop only when the clock followed the tape in the previous block too */
    memset(&b, 0, sizeof b);
    b.len = len; b.next = 100;
    clk_init(&c);
    b.follows_tape = 0; b.step = 0; CHECK_EQ(clk_observe(&c, &b), 0);
    b.follows_tape = 1; b.step = CLK_REALTIME; CHECK_EQ(clk_observe(&c, &b), 0);
    b.follows_tape = 0; b.step = 0; CHECK_EQ(clk_observe(&c, &b), 0);
}

/* ---- S13 timing with the engine: MIDI START starts step 1 in the block of START, the pattern follows the MIDI clock
 * (the beat clock restarts on a beat one block after START), MIDI STOP releases every note in its block ---- */
static model_project_t proj;
static engine_t eng;
static long cur_block;
static long on_block[4096], off_block[4096];
static int non, noff;

static int32_t emit(void *ctx, const engine_event_t *ev)
{
    (void)ctx;
    if (ev->type == ENGINE_EV_NOTE_ON && non < 4096) on_block[non++] = cur_block;
    if (ev->type == ENGINE_EV_NOTE_OFF && noff < 4096) off_block[noff++] = cur_block;
    return 1;
}

static void test_s13_midi_start_stop(void)
{
    static midi_t m;
    clk_t c;
    long i, start_block = 3000, stop_block = 3000 + 60 * SR / BLOCK;   /* one minute */
    int k, bad = 0;
    double step_blocks;
    model_init(&proj);
    for (k = 0; k < 16; k++) CHECK_EQ(model_synth_add_note(&proj, 0, k, 60 + k, 100, 1), 0);   /* 16 x 1/16 */
    engine_init(&eng, &proj, emit, 0);
    midi_init(&m, 133.0, 1.0, 0xBEEF1u);
    m.resync = 1;                                          /* the OP-1 restarts its beat clock on START (assumed) */
    clk_init(&c);
    non = noff = 0;
    for (i = 0; i < stop_block + 10; i++) {
        int n;
        cur_block = i;
        if (i == start_block) {                            /* START 10 samples into this block; the clock source's */
            m.t0 = (double)i * BLOCK + 10.0;               /* beat 1 is its first clock after START, and the OP-1 */
            m.np = 0;                                      /* beat clock restarts on that beat, one block later */
            m.last_beat = m.t0 - 24.0 * m.period;
            midi_arrival(&m);
        }
        midi_block(&m, i);
        clk_observe(&c, &m.b);
        if (i == start_block) { CHECK_EQ(engine_start(&eng), ENGINE_OK); clk_restart(&c); }   /* MIDI START */
        if (i == stop_block) engine_stop(&eng);                                               /* MIDI STOP */
        n = clk_advance(&c, &m.b);
        while (n--) engine_tick(&eng);
        midi_after(&m);
    }
    CHECK(non > 0);
    CHECK_EQ(on_block[0], start_block);                    /* step 1 in the block of START */
    CHECK_EQ(c.jumps, 1);                                  /* the restart on a beat was absorbed */
    /* every step 24 ticks later; a step is 24 x 60 / 133 / 96 s = 0.1128 s = 77.7 blocks. Each step is within 3 blocks
     * of its place on the jittered MIDI clock (offset to START): one block of the step clock (test_midi_jitter_10min)
     * plus the simulated beat clock's own error (the beat length is estimated from two clocks of +-1 ms each) */
    step_blocks = 24.0 * 60.0 / 133.0 / 96.0 * SR / BLOCK;
    for (k = 1; k < non; k++) {
        double want = (m.t0 / BLOCK) + k * step_blocks;
        if (on_block[k] < want - 3.0 || on_block[k] > want + 3.0) bad++;
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(noff, non);                                   /* STOP: every note released */
    CHECK_EQ(off_block[noff - 1], stop_block);
    CHECK_EQ(engine_ledger_count(&eng), 0);
    CHECK(!engine_playing(&eng));
}

int main(void)
{
    test_steady_10min();
    test_midi_jitter_10min();
    test_stand_still_runs_at_len();
    test_tape_observe();
    test_tape_start_restart_absorbed();
    test_follow_and_jump();
    test_anchor_window();
    test_not_a_clock();
    test_tempo_change();
    test_varispeed();
    test_s13_midi_start_stop();
    return TEST_DONE();
}
