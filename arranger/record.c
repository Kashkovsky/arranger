/* Step and live recording (see record.h).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "record.h"

static void res_init(record_result_t *res)
{
    if (!res) return;
    res->step = -1;
    res->ahead = 0;
    res->replaced = 0;
}

void record_init(record_t *r, model_project_t *m)
{
    model_bytes_clear(r, sizeof(*r));
    r->m = m;
}

/* ---- step recording ---- */
static int held_test(const record_t *r, int key) { return (int)((r->held[key >> 5] >> (key & 31)) & 1u); }
static void held_set(record_t *r, int key) { r->held[key >> 5] |= 1u << (key & 31); }
static void held_clear(record_t *r, int key) { r->held[key >> 5] &= ~(1u << (key & 31)); }
static int held_any(const record_t *r) { return (r->held[0] | r->held[1] | r->held[2] | r->held[3]) != 0; }
static void held_reset(record_t *r) { r->held[0] = r->held[1] = r->held[2] = r->held[3] = 0; }

int record_step_select(record_t *r, int pat, int part, int step)
{
    if (pat < 0 || pat >= MODEL_PATTERNS || (part != MODEL_PART_SYNTH && part != MODEL_PART_DRUM)) return MODEL_ERR;
    if (step < 0 || step >= model_part_len(r->m, pat, part)) return MODEL_ERR;
    r->pat = (uint8_t)pat;
    r->part = (uint8_t)part;
    r->step = (uint8_t)step;
    held_reset(r);
    return MODEL_OK;
}

int record_step_selected(const record_t *r) { return r->step; }

int record_step_note_on(record_t *r, int pitch, int src, record_result_t *res)
{
    int rc;
    res_init(res);
    if (src != RECORD_SRC_INPUT || r->part != MODEL_PART_SYNTH || pitch < 0 || pitch > 127 || held_test(r, pitch))
        return 0;
    rc = model_synth_add_note(r->m, r->pat, r->step, pitch, RECORD_STEP_VEL, 1);
    if (rc < 0) return MODEL_ERR;
    held_set(r, pitch);
    if (res) { res->step = (int8_t)r->step; res->replaced = rc == 1; }
    return 1;
}

int record_step_drum_on(record_t *r, int pad, int src, record_result_t *res)
{
    res_init(res);
    if (src != RECORD_SRC_INPUT || r->part != MODEL_PART_DRUM || pad < 0 || pad >= MODEL_PADS || held_test(r, pad))
        return 0;
    if (model_drum_set_hit(r->m, r->pat, r->step, pad, RECORD_STEP_VEL, 0) < 0) return MODEL_ERR;
    held_set(r, pad);
    if (res) res->step = (int8_t)r->step;
    return 1;
}

int record_step_key_off(record_t *r, int key, int src)
{
    int len;
    if (src != RECORD_SRC_INPUT || key < 0 || key > 127 || !held_test(r, key)) return 0;
    held_clear(r, key);
    if (held_any(r)) return 0;
    len = model_part_len(r->m, r->pat, r->part);
    r->step = (uint8_t)(r->step + 1 >= len ? 0 : r->step + 1);
    return 1;
}

/* ---- live recording ---- */
/* nearest step; the last half step of the part goes to step 1 */
static int quantize(const record_t *r, const record_pos_t *pos, int part, uint8_t *ahead)
{
    int len = model_part_len(r->m, pos->pat, part), tps = model_part_tps(r->m, pos->pat, part), s = pos->step;
    *ahead = 0;
    if (len < 0 || tps < 0) return MODEL_ERR;
    if (s >= len) s = 0;
    if ((uint32_t)pos->phase * 2u >= (uint32_t)tps) {
        s++;
        if (s >= len) s = 0;   /* plays next at the start of the next cycle */
        else *ahead = 1;       /* plays later in this cycle */
    }
    return s;
}

int record_live_note_on(record_t *r, const record_pos_t *pos, int pitch, int vel, int src, record_result_t *res)
{
    int s, rc, i, slot = -1, oldest = 0;
    uint8_t ahead;
    res_init(res);
    if (src != RECORD_SRC_INPUT || pitch < 0 || pitch > 127 || vel < 1) return 0;
    if (vel > 127) vel = 127;
    s = quantize(r, pos, MODEL_PART_SYNTH, &ahead);
    if (s < 0) return MODEL_ERR;
    rc = model_synth_add_note(r->m, pos->pat, s, pitch, vel, 1);
    if (rc < 0) return MODEL_ERR;
    for (i = 0; i < RECORD_HELD; i++) {
        if (r->live[i].used && r->live[i].key == pitch) { slot = i; break; }   /* re-trigger of a held key */
        if (!r->live[i].used && slot < 0) slot = i;
        if (r->live[i].used && (int32_t)(r->live[i].start - r->live[oldest].start) < 0) oldest = i;
    }
    if (slot < 0) slot = oldest;   /* all slots held: the key held longest loses its length tracking */
    r->live[slot].used = 1;
    r->live[slot].key = (uint8_t)pitch;
    r->live[slot].pat = pos->pat;
    r->live[slot].step = (uint8_t)s;
    r->live[slot].start = pos->now;
    if (res) { res->step = (int8_t)s; res->ahead = ahead; res->replaced = rc == 1; }
    return 1;
}

int record_live_note_off(record_t *r, int pitch, int src, uint32_t now)
{
    int i, tps, n = 0;
    uint32_t t;
    if (src != RECORD_SRC_INPUT) return 0;
    for (i = 0; i < RECORD_HELD; i++) {
        if (!r->live[i].used || r->live[i].key != pitch) continue;
        r->live[i].used = 0;
        tps = model_part_tps(r->m, r->live[i].pat, MODEL_PART_SYNTH);
        if (tps <= 0) return MODEL_ERR;
        /* round(held / tps) by subtraction: at most 64 rounds, no division */
        t = (now - r->live[i].start) + ((uint32_t)tps >> 1);
        while (t >= (uint32_t)tps && n < MODEL_MAX_NOTE_LEN) { t -= (uint32_t)tps; n++; }
        if (n < 1) n = 1;
        /* the note may have been replaced or removed meanwhile; then there is nothing to update */
        model_synth_set_note_len(r->m, r->live[i].pat, r->live[i].step, pitch, n);
        return 1;
    }
    return 0;
}

int record_live_drum_hit(record_t *r, const record_pos_t *pos, int pad, int vel, int src, record_result_t *res)
{
    int s;
    uint8_t ahead;
    res_init(res);
    if (src != RECORD_SRC_INPUT || pad < 0 || pad >= MODEL_PADS || vel < 1) return 0;
    if (vel > 127) vel = 127;
    s = quantize(r, pos, MODEL_PART_DRUM, &ahead);
    if (s < 0) return MODEL_ERR;
    if (model_drum_set_hit(r->m, pos->pat, s, pad, vel, 0) < 0) return MODEL_ERR;
    if (res) { res->step = (int8_t)s; res->ahead = ahead; }
    return 1;
}
