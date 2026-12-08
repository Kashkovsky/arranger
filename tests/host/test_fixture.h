/* Shared host-test fixture for the engine and recorder tests: one project, one engine, and an event log that records
 * every engine event with its tick. Helpers are static inline so that a test file that does not use one gets no
 * warning. Include it once per test binary; it includes engine.h and test_util.h itself.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef TEST_FIXTURE_H
#define TEST_FIXTURE_H
#include "engine.h"
#include "test_util.h"

#define ON  ENGINE_EV_NOTE_ON
#define OFF ENGINE_EV_NOTE_OFF
#define SY  MODEL_PART_SYNTH
#define DR  MODEL_PART_DRUM

typedef struct { uint32_t t; uint8_t type, part, key, vel; int8_t off; uint32_t id; int32_t handle; } ev_t;
typedef struct { uint32_t t; uint8_t type, part, key; } exp_t;

#define LOG_MAX 8192
static ev_t lg[LOG_MAX];
static int nlg, log_overflow, max_ledger;
static model_project_t proj;
static engine_t eng;

static inline int32_t emit(void *ctx, const engine_event_t *ev)
{
    engine_t *e = (engine_t *)ctx;
    ev_t *x;
    if (nlg >= LOG_MAX) { log_overflow = 1; return -1; }
    x = &lg[nlg++];
    x->t = engine_now(e);
    x->type = ev->type; x->part = ev->part; x->key = ev->key; x->vel = ev->vel; x->off = ev->offset;
    x->id = ev->id; x->handle = ev->handle;
    return ev->type == ON ? (int32_t)(5000 + ev->id) : 0;
}

static inline void reset(void)
{
    model_init(&proj);
    engine_init(&eng, &proj, emit, &eng);
    nlg = 0;
    log_overflow = 0;
    max_ledger = 0;
}

/* process ticks until engine_now() == t (or playback stops) */
static inline void run_to(uint32_t t)
{
    while (engine_playing(&eng) && engine_now(&eng) < t) {
        engine_tick(&eng);
        if (engine_ledger_count(&eng) > max_ledger) max_ledger = engine_ledger_count(&eng);
    }
}

static inline void run(uint32_t n) { while (n--) engine_tick(&eng); }

static inline void expect_log(const exp_t *x, int n, int from, int line)
{
    int i, bad = 0;
    if (nlg - from != n) { fprintf(stderr, "line %d: %d events, expected %d\n", line, nlg - from, n); bad = 1; }
    for (i = 0; i < n && from + i < nlg; i++) {
        const ev_t *g = &lg[from + i];
        if (g->t != x[i].t || g->type != x[i].type || g->part != x[i].part || g->key != x[i].key) {
            fprintf(stderr, "line %d: event %d is t=%u %s part %u key %u, expected t=%u %s part %u key %u\n", line, i,
                    (unsigned)g->t, g->type == ON ? "on" : "off", g->part, g->key, (unsigned)x[i].t,
                    x[i].type == ON ? "on" : "off", x[i].part, x[i].key);
            bad = 1;
        }
    }
    CHECK(!bad);
}
#define EXPECT_LOG(x, from) expect_log((x), (int)(sizeof(x) / sizeof((x)[0])), (from), __LINE__)

/* exactly one note-off per note-on: same id, part, key and the handle the note-on returned; no stray note-offs */
static inline void check_balanced(int line)
{
    int i, j, bad = 0;
    CHECK(!log_overflow);
    for (i = 0; i < nlg; i++) {
        int n = 0;
        if (lg[i].type == ON) {
            CHECK(lg[i].id != 0);
            for (j = 0; j < nlg; j++) {
                if (lg[j].type == ON && j != i && lg[j].id == lg[i].id) bad = 1;   /* id reused */
                if (lg[j].type != OFF || lg[j].id != lg[i].id) continue;
                n++;
                if (j < i || lg[j].handle != (int32_t)(5000 + lg[i].id) || lg[j].part != lg[i].part || lg[j].key != lg[i].key)
                    bad = 1;
            }
            if (n != 1) { fprintf(stderr, "line %d: note id %u has %d note-offs\n", line, (unsigned)lg[i].id, n); bad = 1; }
        } else {
            for (j = 0; j < nlg; j++) if (lg[j].type == ON && lg[j].id == lg[i].id) n++;
            if (n != 1) { fprintf(stderr, "line %d: note-off id %u has %d note-ons\n", line, (unsigned)lg[i].id, n); bad = 1; }
        }
    }
    CHECK(!bad);
}
#define CHECK_BALANCED() check_balanced(__LINE__)

static inline int count_on(int part, int key, uint32_t t0, uint32_t t1)
{
    int i, n = 0;
    for (i = 0; i < nlg; i++)
        if (lg[i].type == ON && lg[i].part == part && lg[i].key == key && lg[i].t >= t0 && lg[i].t < t1) n++;
    return n;
}

/* the note-ons of one part, in order */
static inline int ons(int part, ev_t *out, int max)
{
    int i, n = 0;
    for (i = 0; i < nlg && n < max; i++) if (lg[i].type == ON && lg[i].part == part) out[n++] = lg[i];
    return n;
}

/* one note per step: pitch base + step, length 1 */
static inline void fill_synth(int pat, int len, int base)
{
    int s;
    model_set_part_len(&proj, pat, SY, len);
    for (s = 0; s < len; s++) model_synth_add_note(&proj, pat, s, base + s, 100, 1);
}

static inline void fill_drum(int pat, int len, int pad0)
{
    int s;
    model_set_part_len(&proj, pat, DR, len);
    for (s = 0; s < len; s++) model_drum_set_hit(&proj, pat, s, (pad0 + s) % MODEL_PADS, 100, 0);
}

/* the ticks at which `key` of `part` started */
static inline int on_ticks(int part, int key, uint32_t *out, int max)
{
    int i, n = 0;
    for (i = 0; i < nlg && n < max; i++) if (lg[i].type == ON && lg[i].part == part && lg[i].key == key) out[n++] = lg[i].t;
    return n;
}
#endif
