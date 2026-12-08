/* Playback engine (see engine.h for the threading, time and routing contracts).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "engine.h"

#define DEFAULT_SEED 0x2545F491u
#define PARTS_ALL    3u

/* ---- note ledger ---- */
static void emit_off(engine_t *e, const engine_note_t *n)
{
    engine_event_t ev;
    ev.type = ENGINE_EV_NOTE_OFF;
    ev.part = n->part;
    ev.key = n->key;
    ev.vel = 0;
    ev.offset = 0;
    ev.id = n->id;
    ev.handle = n->handle;
    if (e->emit) e->emit(e->ctx, &ev);
}

/* the earlier of `have` (valid when `any`) and `t`, in wrapping tick arithmetic */
static uint32_t earlier(uint32_t have, int any, uint32_t t) { return (!any || (int32_t)(t - have) < 0) ? t : have; }

/* Removes (oldest first) every note whose part bit is in `parts` and, when `due` is set, whose end has come; emits a
 * note-off for each when `emit` is set. With `due`, next_end becomes the earliest remaining end. */
static void drop(engine_t *e, unsigned parts, int due, int emit)
{
    uint16_t i, j = 0;
    uint32_t next = 0;
    for (i = 0; i < e->nnotes; i++) {
        engine_note_t *n = &e->notes[i];
        if (((parts >> n->part) & 1u) && (!due || (int32_t)(e->now - n->end) >= 0)) {
            if (emit) emit_off(e, n);
        } else {
            next = earlier(next, j != 0, n->end);
            if (j != i) e->notes[j] = *n;
            j++;
        }
    }
    e->nnotes = j;
    if (due) e->next_end = next;
}

static void note_on(engine_t *e, int part, int key, int vel, int offset, uint32_t dur)
{
    engine_event_t ev;
    engine_note_t *n;
    uint16_t i;
    /* R13: a pitch or pad that one of our notes still holds is released before it starts again; therefore the
     * ledger holds at most one note per key and cannot overflow */
    for (i = 0; i < e->nnotes; i++) {
        if (e->notes[i].part == part && e->notes[i].key == key) {
            emit_off(e, &e->notes[i]);
            for (i++; i < e->nnotes; i++) e->notes[i - 1] = e->notes[i];
            e->nnotes--;
            break;
        }
    }
    ev.type = ENGINE_EV_NOTE_ON;
    ev.part = (uint8_t)part;
    ev.key = (uint8_t)key;
    ev.vel = (uint8_t)vel;
    ev.offset = (int8_t)offset;
    ev.id = e->next_id++;
    if (!e->next_id) e->next_id = 1;
    ev.handle = 0;
    n = &e->notes[e->nnotes++];
    n->id = ev.id;
    n->part = (uint8_t)part;
    n->key = (uint8_t)key;
    n->end = e->now + dur;
    e->next_end = earlier(e->next_end, e->nnotes > 1, n->end);
    n->handle = e->emit ? e->emit(e->ctx, &ev) : 0;
}

static int bad_part(int part) { return part != MODEL_PART_SYNTH && part != MODEL_PART_DRUM; }

void engine_release_all(engine_t *e) { drop(e, PARTS_ALL, 0, 1); }

void engine_release_part(engine_t *e, int part)
{
    if (!bad_part(part)) drop(e, 1u << part, 0, 1);
}

void engine_ledger_clear(engine_t *e) { e->nnotes = 0; }

void engine_ledger_forget_part(engine_t *e, int part)
{
    if (!bad_part(part)) drop(e, 1u << part, 0, 0);
}

int engine_ledger_count(const engine_t *e) { return e->nnotes; }

int engine_ledger_count_part(const engine_t *e, int part)
{
    int i, n = 0;
    for (i = 0; i < e->nnotes; i++) n += e->notes[i].part == part;
    return n;
}

/* ---- chance ---- */
static int roll(engine_t *e, int chance)
{
    uint32_t x;
    if (chance >= 100) return 1;
    x = e->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    e->rng = x;
    return (int)((((x >> 16) & 0xFFFFu) * 100u) >> 16) < chance;   /* 0..99 without a division */
}

void engine_set_seed(engine_t *e, uint32_t seed) { e->rng = seed ? seed : DEFAULT_SEED; }

/* ---- skip-once list (live recording) ---- */
int engine_skip_once(engine_t *e, int part, int step, int key)
{
    if (bad_part(part) || step < 0 || step >= MODEL_MAX_STEPS || key < 0 ||
        key >= (part == MODEL_PART_DRUM ? MODEL_PADS : 128)) return ENGINE_ERR_ARG;
    if (e->nskips >= ENGINE_SKIPS) return ENGINE_ERR_ARG;
    e->skip[e->nskips][0] = (uint8_t)part;
    e->skip[e->nskips][1] = (uint8_t)step;
    e->skip[e->nskips][2] = (uint8_t)key;
    e->nskips++;
    return ENGINE_OK;
}

/* takes every skip entry of (part, step) into a 128-bit key mask */
static void take_skips(engine_t *e, int part, int step, uint32_t mask[4])
{
    uint8_t i, j = 0;
    mask[0] = mask[1] = mask[2] = mask[3] = 0;
    for (i = 0; i < e->nskips; i++) {
        if (e->skip[i][0] == part && e->skip[i][1] == step) {
            mask[e->skip[i][2] >> 5] |= 1u << (e->skip[i][2] & 31);
        } else {
            if (j != i) { e->skip[j][0] = e->skip[i][0]; e->skip[j][1] = e->skip[i][1]; e->skip[j][2] = e->skip[i][2]; }
            j++;
        }
    }
    e->nskips = j;
}

/* ---- steps ---- */
static void play_synth(engine_t *e, int step, uint32_t tps)
{
    model_synth_step_t s;
    uint32_t skip[4];
    int i;
    take_skips(e, MODEL_PART_SYNTH, step, skip);
    if (model_synth_get(e->m, e->play_pat, step, &s) != MODEL_OK || !s.count) return;
    if (!roll(e, s.chance)) return;
    for (i = 0; i < s.count; i++) {
        uint8_t p = s.note[i].pitch;
        if ((skip[p >> 5] >> (p & 31)) & 1u) continue;
        note_on(e, MODEL_PART_SYNTH, p, s.note[i].vel, 0, (uint32_t)s.note[i].len * tps);
    }
}

static void play_drum(engine_t *e, int step, uint32_t tps)
{
    model_drum_step_t d;
    uint32_t skip[4];
    int i;
    take_skips(e, MODEL_PART_DRUM, step, skip);
    if (model_step_empty(e->m, e->play_pat, MODEL_PART_DRUM, step)) return;   /* no unpacking for an empty step */
    if (model_drum_get(e->m, e->play_pat, step, &d) != MODEL_OK || !roll(e, d.chance)) return;
    for (i = 0; i < MODEL_PADS; i++) {
        if (!d.vel[i] || ((skip[0] >> i) & 1u)) continue;
        note_on(e, MODEL_PART_DRUM, i, d.vel[i], d.offset[i], tps);
    }
}

static void play_part(engine_t *e, int part)
{
    engine_part_t *ps = &e->part[part];
    int len, tps, s;
    if (ps->wait) { ps->wait--; return; }
    len = model_part_len(e->m, e->play_pat, part);
    tps = model_part_tps(e->m, e->play_pat, part);
    s = ps->next;
    if (s >= len) s = 0;   /* end of the part, or the part became shorter than its playhead (S25) */
    ps->step = (uint8_t)s;
    ps->next = (uint8_t)(s + 1);
    ps->fired = e->now;
    ps->wait = (uint16_t)(tps - 1);
    if (part == MODEL_PART_SYNTH) play_synth(e, s, (uint32_t)tps);
    else play_drum(e, s, (uint32_t)tps);
}

/* all parts to step 1 of a new pattern or row; stale skips go */
static void reset_parts(engine_t *e)
{
    int i;
    for (i = 0; i < MODEL_PARTS; i++) {
        e->part[i].step = 0;
        e->part[i].next = 0;
        e->part[i].wait = 0;
        e->part[i].fired = e->now;
    }
    e->pos = 0;
    e->nskips = 0;
}

static void new_pattern(engine_t *e, int pat)
{
    engine_release_all(e);
    e->play_pat = (uint8_t)pat;
    reset_parts(e);
}

static void enter_row(engine_t *e, int row)
{
    int pat = model_song_pattern(e->m, row);   /* MODEL_ERR for a bad row or pattern id: play pattern A1 */
    e->row = (uint8_t)row;
    e->rep = 0;
    e->row_gone = 0;
    new_pattern(e, pat < 0 ? 0 : pat);
}

/* pattern or row end; returns 0 when the song ended and playback stopped */
static int boundary(engine_t *e)
{
    int next, n;
    if (e->play_mode == ENGINE_MODE_PATTERN) {
        if (e->queued != ENGINE_NONE) {
            e->cur_pat = (uint8_t)e->queued;
            e->queued = ENGINE_NONE;
            new_pattern(e, e->cur_pat);
        } else {
            e->pos = 0;   /* the same pattern goes on; the parts keep their own cycles (S3) */
        }
        return 1;
    }
    if (e->row_gone) {
        next = e->row;    /* the row that took the deleted row's place, at its step 1 (S29) */
    } else {
        e->rep++;
        if (e->rep < model_song_repeats(e->m, e->row)) { e->pos = 0; return 1; }   /* parts run on (S37) */
        next = e->row + 1;
    }
    n = model_song_count(e->m);
    if (next >= n) {
        if (!n || !model_song_loop(e->m)) { engine_stop(e); return 0; }
        next = 0;
    }
    enter_row(e, next);
    return 1;
}

/* ---- control ---- */
void engine_init(engine_t *e, model_project_t *m, engine_emit_fn emit, void *ctx)
{
    model_bytes_clear(e, sizeof(*e));
    e->m = m;
    e->emit = emit;
    e->ctx = ctx;
    e->queued = ENGINE_NONE;
    e->next_id = 1;
    e->rng = DEFAULT_SEED;
}

void engine_set_mode(engine_t *e, int mode) { e->mode = mode == ENGINE_MODE_SONG ? ENGINE_MODE_SONG : ENGINE_MODE_PATTERN; }

int engine_set_start_row(engine_t *e, int row)
{
    if (row < 0 || row >= MODEL_MAX_ROWS || (row >= model_song_count(e->m) && row)) return ENGINE_ERR_ARG;
    e->start_row = (uint8_t)row;
    return ENGINE_OK;
}

static void clamp_start_row(engine_t *e)
{
    int n = model_song_count(e->m);
    if (e->start_row >= n) e->start_row = (uint8_t)(n ? n - 1 : 0);
}

int engine_start(engine_t *e)
{
    if (e->mode == ENGINE_MODE_SONG && model_song_count(e->m) == 0) return ENGINE_ERR_EMPTY_SONG;
    if (e->queued != ENGINE_NONE) { e->cur_pat = (uint8_t)e->queued; e->queued = ENGINE_NONE; }
    e->play_mode = e->mode;
    e->now = 0;
    if (e->play_mode == ENGINE_MODE_SONG) {
        clamp_start_row(e);
        enter_row(e, e->start_row);   /* releases any sounding note */
    } else {
        new_pattern(e, e->cur_pat);
    }
    e->playing = 1;
    return ENGINE_OK;
}

void engine_stop(engine_t *e)
{
    engine_release_all(e);
    if (e->queued != ENGINE_NONE) { e->cur_pat = (uint8_t)e->queued; e->queued = ENGINE_NONE; }
    e->playing = 0;
    clamp_start_row(e);
    e->rep = 0;
    e->row_gone = 0;
    e->play_pat = e->cur_pat;
    reset_parts(e);
}

void engine_tick(engine_t *e)
{
    if (!e->playing) return;
    if (e->nnotes && (int32_t)(e->now - e->next_end) >= 0) drop(e, PARTS_ALL, 1, 1);
    if (e->pos >= model_pattern_ticks(e->m, e->play_pat) && !boundary(e)) return;
    play_part(e, MODEL_PART_SYNTH);
    play_part(e, MODEL_PART_DRUM);
    e->pos++;
    e->now++;
}

int engine_select_pattern(engine_t *e, int pat)
{
    if (pat < 0 || pat >= MODEL_PATTERNS) return ENGINE_ERR_ARG;
    e->edit_pat = (uint8_t)pat;
    if (e->playing) {
        if (e->play_mode == ENGINE_MODE_PATTERN) e->queued = pat == e->play_pat ? ENGINE_NONE : pat;
    } else if (e->mode == ENGINE_MODE_PATTERN) {
        e->cur_pat = (uint8_t)pat;
        e->play_pat = (uint8_t)pat;
    }
    return ENGINE_OK;
}

/* ---- edits ---- */
int engine_paste(engine_t *e, const model_pattern_t *clip, int dst)
{
    if (model_pattern_paste(e->m, clip, dst) != MODEL_OK) return ENGINE_ERR_ARG;
    if (e->playing && dst == e->play_pat) { engine_release_all(e); e->nskips = 0; }
    return ENGINE_OK;
}

int engine_clear_pattern(engine_t *e, int pat)
{
    if (model_pattern_clear(e->m, pat) != MODEL_OK) return ENGINE_ERR_ARG;
    if (e->playing && pat == e->play_pat) { engine_release_all(e); e->nskips = 0; }
    return ENGINE_OK;
}

static int song_playing(const engine_t *e) { return e->playing && e->play_mode == ENGINE_MODE_SONG; }

int engine_song_insert(engine_t *e, int pos, int pat, int repeats)
{
    int old = model_song_count(e->m);
    if (model_song_insert(e->m, pos, pat, repeats) != MODEL_OK) return ENGINE_ERR_ARG;
    if (song_playing(e)) {
        /* the playing row moves down when a row goes before it; after a deleted playing row, a row inserted at its
         * place is the one that follows it in the new order */
        if (e->row_gone ? pos < e->row : pos <= e->row) e->row++;
    }
    if (old && pos <= e->start_row) e->start_row++;
    return ENGINE_OK;
}

int engine_song_add(engine_t *e, int pat, int repeats) { return engine_song_insert(e, model_song_count(e->m), pat, repeats); }

int engine_song_duplicate(engine_t *e, int pos)
{
    if (pos < 0 || pos >= model_song_count(e->m)) return ENGINE_ERR_ARG;
    return engine_song_insert(e, pos + 1, model_song_pattern(e->m, pos), model_song_repeats(e->m, pos));
}

int engine_song_delete(engine_t *e, int pos)
{
    if (model_song_delete(e->m, pos) != MODEL_OK) return ENGINE_ERR_ARG;
    if (song_playing(e)) {
        if (pos < e->row) e->row--;
        else if (pos == e->row) e->row_gone = 1;   /* finish the current pattern length, then the row in its place */
    }
    if (pos < e->start_row) e->start_row--;
    clamp_start_row(e);
    return ENGINE_OK;
}

static uint8_t moved_index(int idx, int from, int to)
{
    if (from == idx) return (uint8_t)to;
    if (from < idx) idx--;
    if (to <= idx) idx++;
    return (uint8_t)idx;
}

int engine_song_move(engine_t *e, int from, int to)
{
    if (model_song_move(e->m, from, to) != MODEL_OK) return ENGINE_ERR_ARG;
    if (song_playing(e)) e->row = moved_index(e->row, from, to);
    e->start_row = moved_index(e->start_row, from, to);
    return ENGINE_OK;
}

/* ---- state ---- */
int engine_playing(const engine_t *e) { return e->playing; }
uint32_t engine_now(const engine_t *e) { return e->now; }
int engine_play_pattern(const engine_t *e) { return e->play_pat; }
int engine_current_pattern(const engine_t *e) { return e->cur_pat; }
int engine_edit_pattern(const engine_t *e) { return e->edit_pat; }
int engine_queued(const engine_t *e) { return e->queued; }
int engine_row(const engine_t *e) { return song_playing(e) ? e->row : e->start_row; }
int engine_repeat(const engine_t *e) { return e->rep; }
int engine_part_step(const engine_t *e, int part) { return e->part[part != MODEL_PART_SYNTH].step; }
uint32_t engine_part_phase(const engine_t *e, int part) { return e->now - e->part[part != MODEL_PART_SYNTH].fired; }
