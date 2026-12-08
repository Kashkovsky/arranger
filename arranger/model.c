/* Pattern model: packed storage and edit operations (see model.h).
 * Every accessor bounds-checks its indexes and the stored song count, and decodes stored values into their valid
 * ranges, so damaged bytes can never make a read or an edit leave the struct; model_validate() rewrites them in place.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "model.h"

/* bit positions inside a packed step */
#define SN_BITS        20   /* synth note: pitch 7, vel 7, len-1 6 */
#define SN_PITCH       0
#define SN_VEL         7
#define SN_LEN         14
#define SS_CHANCE      80
#define DH_BITS        13   /* drum hit: vel 7, offset 6 */
#define DH_VEL         0
#define DH_OFF         7
#define DS_CHANCE      312

void model_bytes_copy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
}

void model_bytes_clear(void *dst, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = 0;
}

static int bytes_differ(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    while (n--) if (*a++ != *b++) return 1;
    return 0;
}

/* a field of n <= 13 bits at bit pos; it spans at most 3 bytes and never reads past its own last byte */
static uint32_t bits_get(const uint8_t *b, uint32_t pos, uint32_t n)
{
    uint32_t i = pos >> 3, sh = pos & 7, nb = (sh + n + 7) >> 3, v = 0, k;
    for (k = 0; k < nb; k++) v |= (uint32_t)b[i + k] << (8 * k);
    return (v >> sh) & ((1u << n) - 1u);
}

static void bits_set(uint8_t *b, uint32_t pos, uint32_t n, uint32_t val)
{
    uint32_t i = pos >> 3, sh = pos & 7, nb = (sh + n + 7) >> 3, v = 0, k;
    uint32_t mask = ((1u << n) - 1u) << sh;
    for (k = 0; k < nb; k++) v |= (uint32_t)b[i + k] << (8 * k);
    v = (v & ~mask) | ((val << sh) & mask);
    for (k = 0; k < nb; k++) b[i + k] = (uint8_t)(v >> (8 * k));
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static int bad_pat(int pat) { return pat < 0 || pat >= MODEL_PATTERNS; }
static int bad_step(int step) { return step < 0 || step >= MODEL_MAX_STEPS; }
static int bad_part(int part) { return part != MODEL_PART_SYNTH && part != MODEL_PART_DRUM; }
/* stored 100-chance; a damaged value above 99 reads as chance 1 */
static int chance_decode(uint32_t stored) { return stored > 99 ? 1 : MODEL_DEFAULT_CHANCE - (int)stored; }
static uint32_t chance_encode(int chance) { return (uint32_t)(MODEL_DEFAULT_CHANCE - clampi(chance, 1, 100)); }
static int sext6(uint32_t v) { return (v & 32u) ? (int)v - 64 : (int)v; }

static const uint8_t res_ticks[MODEL_RES_COUNT] = { 24, 12, 48, 16 };   /* 1/16, 1/32, 1/8, 1/16T */
static const uint8_t midi_default[MODEL_PARTS] = { MODEL_MIDI_SYNTH_DEFAULT, MODEL_MIDI_DRUM_DEFAULT };

void model_init(model_project_t *m) { model_bytes_clear(m, sizeof(*m)); }

int model_pattern_id(int bank, int number)
{
    if (bank < 0 || bank >= MODEL_BANKS || number < 0 || number >= MODEL_PATTERNS_PER_BANK) return MODEL_ERR;
    return bank * MODEL_PATTERNS_PER_BANK + number;
}

/* ---- parts (every header byte value is valid) ---- */
int model_res_ticks(int res) { return (res >= 0 && res < MODEL_RES_COUNT) ? res_ticks[res] : MODEL_ERR; }

int model_part_len(const model_project_t *m, int pat, int part)
{
    if (bad_pat(pat) || bad_part(part)) return MODEL_ERR;
    return ((m->pat[pat].hdr[part] & 63) ^ 15) + 1;
}

int model_part_res(const model_project_t *m, int pat, int part)
{
    if (bad_pat(pat) || bad_part(part)) return MODEL_ERR;
    return m->pat[pat].hdr[part] >> 6;
}

int model_part_tps(const model_project_t *m, int pat, int part)
{
    if (bad_pat(pat) || bad_part(part)) return MODEL_ERR;
    return res_ticks[m->pat[pat].hdr[part] >> 6];
}

int model_set_part_len(model_project_t *m, int pat, int part, int len)
{
    if (bad_pat(pat) || bad_part(part) || len < 1 || len > MODEL_MAX_STEPS) return MODEL_ERR;
    m->pat[pat].hdr[part] = (uint8_t)((m->pat[pat].hdr[part] & 0xC0) | (((len - 1) ^ 15) & 63));
    return MODEL_OK;
}

int model_set_part_res(model_project_t *m, int pat, int part, int res)
{
    if (bad_pat(pat) || bad_part(part) || res < 0 || res >= MODEL_RES_COUNT) return MODEL_ERR;
    m->pat[pat].hdr[part] = (uint8_t)((m->pat[pat].hdr[part] & 63) | (res << 6));
    return MODEL_OK;
}

uint32_t model_pattern_ticks(const model_project_t *m, int pat)
{
    uint32_t a, b;
    if (bad_pat(pat)) return 0;
    a = (uint32_t)model_part_len(m, pat, MODEL_PART_SYNTH) * (uint32_t)model_part_tps(m, pat, MODEL_PART_SYNTH);
    b = (uint32_t)model_part_len(m, pat, MODEL_PART_DRUM) * (uint32_t)model_part_tps(m, pat, MODEL_PART_DRUM);
    return a > b ? a : b;
}

/* ---- synth steps ---- */
/* Decodes every non-empty slot in order, dropping a repeated pitch, so that even damaged bytes give a valid step. */
static void synth_decode(const uint8_t *b, model_synth_step_t *out)
{
    int i, j, dup;
    out->count = 0;
    for (i = 0; i < MODEL_NOTES; i++) {
        uint32_t base = (uint32_t)i * SN_BITS;
        uint8_t vel = (uint8_t)bits_get(b, base + SN_VEL, 7), pitch = (uint8_t)bits_get(b, base + SN_PITCH, 7);
        if (!vel) continue;
        for (dup = 0, j = 0; j < out->count; j++) dup |= out->note[j].pitch == pitch;
        if (dup) continue;
        out->note[out->count].pitch = pitch;
        out->note[out->count].vel = vel;
        out->note[out->count].len = (uint8_t)(bits_get(b, base + SN_LEN, 6) + 1);
        out->count++;
    }
    for (i = out->count; i < MODEL_NOTES; i++) { out->note[i].pitch = 0; out->note[i].vel = 0; out->note[i].len = 0; }
    out->chance = (uint8_t)chance_decode(bits_get(b, SS_CHANCE, 7));
}

/* Writes the canonical bytes: notes with a velocity packed from slot 0, all other bits 0. */
static void synth_encode(uint8_t *b, const model_synth_step_t *in)
{
    int i, n = 0, cnt = in->count > MODEL_NOTES ? MODEL_NOTES : in->count;
    model_bytes_clear(b, MODEL_SYNTH_STEP_BYTES);
    for (i = 0; i < cnt; i++) {
        uint32_t base;
        if (!in->note[i].vel) continue;
        base = (uint32_t)n * SN_BITS;
        bits_set(b, base + SN_PITCH, 7, in->note[i].pitch & 127u);
        bits_set(b, base + SN_VEL, 7, (uint32_t)clampi(in->note[i].vel, 1, 127));
        bits_set(b, base + SN_LEN, 6, (uint32_t)(clampi(in->note[i].len, 1, MODEL_MAX_NOTE_LEN) - 1));
        n++;
    }
    bits_set(b, SS_CHANCE, 7, chance_encode(in->chance));
}

int model_synth_get(const model_project_t *m, int pat, int step, model_synth_step_t *out)
{
    if (bad_pat(pat) || bad_step(step)) return MODEL_ERR;
    synth_decode(m->pat[pat].synth[step], out);
    return MODEL_OK;
}

int model_synth_put(model_project_t *m, int pat, int step, const model_synth_step_t *in)
{
    if (bad_pat(pat) || bad_step(step)) return MODEL_ERR;
    synth_encode(m->pat[pat].synth[step], in);
    return MODEL_OK;
}

int model_synth_add_note(model_project_t *m, int pat, int step, int pitch, int vel, int len)
{
    model_synth_step_t s;
    int i, rc = 0;
    if (pitch < 0 || pitch > 127 || vel < 1 || vel > 127 || len < 1 || len > MODEL_MAX_NOTE_LEN) return MODEL_ERR;
    if (model_synth_get(m, pat, step, &s) != MODEL_OK) return MODEL_ERR;
    for (i = 0; i < s.count; i++) {
        if (s.note[i].pitch == pitch) {
            s.note[i].vel = (uint8_t)vel;
            s.note[i].len = (uint8_t)len;
            model_synth_put(m, pat, step, &s);
            return 2;
        }
    }
    if (s.count == MODEL_NOTES) {   /* drop the oldest (slot 0) */
        for (i = 1; i < MODEL_NOTES; i++) s.note[i - 1] = s.note[i];
        s.count--;
        rc = 1;
    }
    s.note[s.count].pitch = (uint8_t)pitch;
    s.note[s.count].vel = (uint8_t)vel;
    s.note[s.count].len = (uint8_t)len;
    s.count++;
    model_synth_put(m, pat, step, &s);
    return rc;
}

int model_synth_set_note_len(model_project_t *m, int pat, int step, int pitch, int len)
{
    model_synth_step_t s;
    int i;
    if (len < 1 || len > MODEL_MAX_NOTE_LEN) return MODEL_ERR;
    if (model_synth_get(m, pat, step, &s) != MODEL_OK) return MODEL_ERR;
    for (i = 0; i < s.count; i++) {
        if (s.note[i].pitch == pitch) {
            s.note[i].len = (uint8_t)len;
            return model_synth_put(m, pat, step, &s);
        }
    }
    return MODEL_ERR;
}

int model_synth_remove_note(model_project_t *m, int pat, int step, int pitch)
{
    model_synth_step_t s;
    int i;
    if (model_synth_get(m, pat, step, &s) != MODEL_OK) return MODEL_ERR;
    for (i = 0; i < s.count; i++) {
        if (s.note[i].pitch == pitch) {
            s.note[i].vel = 0;   /* encode drops it and packs the rest */
            return model_synth_put(m, pat, step, &s);
        }
    }
    return MODEL_ERR;
}

/* ---- drum steps ---- */
static void drum_decode(const uint8_t *b, model_drum_step_t *out)
{
    int i;
    for (i = 0; i < MODEL_PADS; i++) {
        uint32_t base = (uint32_t)i * DH_BITS;
        out->vel[i] = (uint8_t)bits_get(b, base + DH_VEL, 7);
        out->offset[i] = (int8_t)(out->vel[i] ? clampi(sext6(bits_get(b, base + DH_OFF, 6)), MODEL_OFFSET_MIN,
                                                         MODEL_OFFSET_MAX) : 0);
    }
    out->chance = (uint8_t)chance_decode(bits_get(b, DS_CHANCE, 7));
}

static int put_hit(uint8_t *b, int pad, int vel, int offset)
{
    uint32_t base = (uint32_t)pad * DH_BITS;
    int off = clampi(offset, MODEL_OFFSET_MIN, MODEL_OFFSET_MAX);
    bits_set(b, base + DH_VEL, 7, (uint32_t)clampi(vel, 0, 127));
    bits_set(b, base + DH_OFF, 6, (uint32_t)(vel ? off : 0) & 63u);
    return (vel && off != offset) ? MODEL_CLAMPED : MODEL_OK;
}

static int drum_encode(uint8_t *b, const model_drum_step_t *in)
{
    int i, rc = MODEL_OK;
    model_bytes_clear(b, MODEL_DRUM_STEP_BYTES);
    for (i = 0; i < MODEL_PADS; i++)
        if (put_hit(b, i, in->vel[i], in->offset[i]) == MODEL_CLAMPED) rc = MODEL_CLAMPED;
    bits_set(b, DS_CHANCE, 7, chance_encode(in->chance));
    return rc;
}

int model_drum_get(const model_project_t *m, int pat, int step, model_drum_step_t *out)
{
    if (bad_pat(pat) || bad_step(step)) return MODEL_ERR;
    drum_decode(m->pat[pat].drum[step], out);
    return MODEL_OK;
}

int model_drum_put(model_project_t *m, int pat, int step, const model_drum_step_t *in)
{
    if (bad_pat(pat) || bad_step(step)) return MODEL_ERR;
    return drum_encode(m->pat[pat].drum[step], in);
}

int model_drum_set_hit(model_project_t *m, int pat, int step, int pad, int vel, int offset)
{
    if (bad_pat(pat) || bad_step(step) || pad < 0 || pad >= MODEL_PADS || vel < 1 || vel > 127) return MODEL_ERR;
    return put_hit(m->pat[pat].drum[step], pad, vel, offset);
}

int model_drum_clear_hit(model_project_t *m, int pat, int step, int pad)
{
    if (bad_pat(pat) || bad_step(step) || pad < 0 || pad >= MODEL_PADS) return MODEL_ERR;
    put_hit(m->pat[pat].drum[step], pad, 0, 0);
    return MODEL_OK;
}

/* ---- any step ---- */
static uint32_t step_chance_bit(int part) { return part == MODEL_PART_SYNTH ? SS_CHANCE : DS_CHANCE; }
static uint32_t step_size(int part) { return part == MODEL_PART_SYNTH ? MODEL_SYNTH_STEP_BYTES : MODEL_DRUM_STEP_BYTES; }

static const uint8_t *step_cbytes(const model_project_t *m, int pat, int part, int step)
{
    return part == MODEL_PART_SYNTH ? m->pat[pat].synth[step] : m->pat[pat].drum[step];
}

static uint8_t *step_bytes(model_project_t *m, int pat, int part, int step)
{
    return part == MODEL_PART_SYNTH ? m->pat[pat].synth[step] : m->pat[pat].drum[step];
}

int model_step_chance(const model_project_t *m, int pat, int part, int step)
{
    if (bad_pat(pat) || bad_part(part) || bad_step(step)) return MODEL_ERR;
    return chance_decode(bits_get(step_cbytes(m, pat, part, step), step_chance_bit(part), 7));
}

int model_set_step_chance(model_project_t *m, int pat, int part, int step, int chance)
{
    if (bad_pat(pat) || bad_part(part) || bad_step(step)) return MODEL_ERR;
    bits_set(step_bytes(m, pat, part, step), step_chance_bit(part), 7, chance_encode(chance));
    return MODEL_OK;
}

int model_step_clear(model_project_t *m, int pat, int part, int step)
{
    if (bad_pat(pat) || bad_part(part) || bad_step(step)) return MODEL_ERR;
    model_bytes_clear(step_bytes(m, pat, part, step), step_size(part));
    return MODEL_OK;
}

int model_step_empty(const model_project_t *m, int pat, int part, int step)
{
    const uint8_t *b;
    int i, n;
    uint32_t bits, at;
    if (bad_pat(pat) || bad_part(part) || bad_step(step)) return MODEL_ERR;
    b = step_cbytes(m, pat, part, step);
    n = part == MODEL_PART_SYNTH ? MODEL_NOTES : MODEL_PADS;
    bits = part == MODEL_PART_SYNTH ? SN_BITS : DH_BITS;
    at = part == MODEL_PART_SYNTH ? SN_VEL : DH_VEL;
    for (i = 0; i < n; i++, at += bits) if (bits_get(b, at, 7)) return 0;
    return 1;
}

/* ---- patterns ---- */
int model_pattern_copy(const model_project_t *m, int src, model_pattern_t *clip)
{
    if (bad_pat(src) || !clip) return MODEL_ERR;
    model_bytes_copy(clip, &m->pat[src], sizeof(*clip));
    return MODEL_OK;
}

int model_pattern_paste(model_project_t *m, const model_pattern_t *clip, int dst)
{
    if (bad_pat(dst) || !clip) return MODEL_ERR;
    model_bytes_copy(&m->pat[dst], clip, sizeof(*clip));
    return MODEL_OK;
}

int model_pattern_clear(model_project_t *m, int pat)
{
    if (bad_pat(pat)) return MODEL_ERR;
    model_bytes_clear(&m->pat[pat], sizeof(m->pat[pat]));
    return MODEL_OK;
}

int model_pattern_empty(const model_project_t *m, int pat)
{
    const uint8_t *b;
    uint32_t i;
    if (bad_pat(pat)) return MODEL_ERR;
    b = (const uint8_t *)&m->pat[pat];
    for (i = 0; i < sizeof(m->pat[pat]); i++) if (b[i]) return 0;
    return 1;
}

/* ---- song: every access goes through the bounded count ---- */
static int song_n(const model_project_t *m) { return m->song.count > MODEL_MAX_ROWS ? MODEL_MAX_ROWS : m->song.count; }

int model_song_count(const model_project_t *m) { return song_n(m); }

int model_song_pattern(const model_project_t *m, int row)
{
    if (row < 0 || row >= song_n(m) || m->song.row[row][0] >= MODEL_PATTERNS) return MODEL_ERR;
    return m->song.row[row][0];
}

int model_song_repeats(const model_project_t *m, int row)
{
    if (row < 0 || row >= song_n(m)) return MODEL_ERR;
    return (m->song.row[row][1] >= MODEL_MAX_REPEATS ? MODEL_MAX_REPEATS - 1 : m->song.row[row][1]) + 1;
}

static int bad_row_args(int pat, int repeats) { return bad_pat(pat) || repeats < 1 || repeats > MODEL_MAX_REPEATS; }

static void row_copy(model_song_t *s, int dst, int src) { s->row[dst][0] = s->row[src][0]; s->row[dst][1] = s->row[src][1]; }

int model_song_insert(model_project_t *m, int pos, int pat, int repeats)
{
    model_song_t *s = &m->song;
    int i, n = song_n(m);
    if (bad_row_args(pat, repeats) || n >= MODEL_MAX_ROWS || pos < 0 || pos > n) return MODEL_ERR;
    for (i = n; i > pos; i--) row_copy(s, i, i - 1);
    s->row[pos][0] = (uint8_t)pat;
    s->row[pos][1] = (uint8_t)(repeats - 1);
    s->count = (uint8_t)(n + 1);
    return MODEL_OK;
}

int model_song_add(model_project_t *m, int pat, int repeats) { return model_song_insert(m, song_n(m), pat, repeats); }

int model_song_delete(model_project_t *m, int pos)
{
    model_song_t *s = &m->song;
    int i, n = song_n(m);
    if (pos < 0 || pos >= n) return MODEL_ERR;
    for (i = pos + 1; i < n; i++) row_copy(s, i - 1, i);
    n--;
    s->count = (uint8_t)n;
    s->row[n][0] = 0;
    s->row[n][1] = 0;
    return MODEL_OK;
}

int model_song_duplicate(model_project_t *m, int pos)
{
    if (pos < 0 || pos >= song_n(m)) return MODEL_ERR;
    return model_song_insert(m, pos + 1, model_song_pattern(m, pos), model_song_repeats(m, pos));
}

int model_song_move(model_project_t *m, int from, int to)
{
    model_song_t *s = &m->song;
    uint8_t p, r;
    int i, n = song_n(m);
    if (from < 0 || from >= n || to < 0 || to >= n) return MODEL_ERR;
    p = s->row[from][0];
    r = s->row[from][1];
    if (from < to) for (i = from; i < to; i++) row_copy(s, i, i + 1);
    else for (i = from; i > to; i--) row_copy(s, i, i - 1);
    s->row[to][0] = p;
    s->row[to][1] = r;
    return MODEL_OK;
}

int model_song_set_row(model_project_t *m, int row, int pat, int repeats)
{
    if (row < 0 || row >= song_n(m) || bad_row_args(pat, repeats)) return MODEL_ERR;
    m->song.row[row][0] = (uint8_t)pat;
    m->song.row[row][1] = (uint8_t)(repeats - 1);
    return MODEL_OK;
}

int model_song_loop(const model_project_t *m) { return m->song.loop ? 1 : 0; }
void model_song_set_loop(model_project_t *m, int on) { m->song.loop = on ? 1 : 0; }

/* ---- MIDI channels ---- */
int model_midi_channel(const model_project_t *m, int part)
{
    int ch;
    if (bad_part(part)) return MODEL_ERR;
    ch = m->midi[part] ^ midi_default[part];
    return ch <= 16 ? ch : MODEL_MIDI_OFF;   /* a damaged byte reads as off */
}

int model_set_midi_channel(model_project_t *m, int part, int channel)
{
    if (bad_part(part) || channel < MODEL_MIDI_OFF || channel > 16) return MODEL_ERR;
    m->midi[part] = (uint8_t)(channel ^ midi_default[part]);
    return MODEL_OK;
}

/* ---- validation of loaded bytes ---- */
int model_validate(model_project_t *m)
{
    uint8_t tmp[MODEL_DRUM_STEP_BYTES];
    model_synth_step_t ss;
    model_drum_step_t ds;
    model_song_t *s = &m->song;
    int changed = 0, p, st, i, n;
    /* steps (the part header bytes need no check: every byte value is a valid length and resolution) */
    for (p = 0; p < MODEL_PATTERNS; p++) {
        for (st = 0; st < MODEL_MAX_STEPS; st++) {
            uint8_t *b = m->pat[p].synth[st];
            synth_decode(b, &ss);
            synth_encode(tmp, &ss);
            if (bytes_differ(tmp, b, MODEL_SYNTH_STEP_BYTES)) { model_bytes_copy(b, tmp, MODEL_SYNTH_STEP_BYTES); changed = 1; }
            b = m->pat[p].drum[st];
            drum_decode(b, &ds);
            drum_encode(tmp, &ds);
            if (bytes_differ(tmp, b, MODEL_DRUM_STEP_BYTES)) { model_bytes_copy(b, tmp, MODEL_DRUM_STEP_BYTES); changed = 1; }
        }
    }
    if (s->count > MODEL_MAX_ROWS) { s->count = MODEL_MAX_ROWS; changed = 1; }
    n = s->count;
    for (i = 0; i < n;) {
        if (s->row[i][0] >= MODEL_PATTERNS) {   /* a row naming no pattern is dropped */
            int k;
            for (k = i + 1; k < n; k++) row_copy(s, k - 1, k);
            n--;
            s->row[n][0] = 0;
            s->row[n][1] = 0;
            changed = 1;
            continue;
        }
        if (s->row[i][1] >= MODEL_MAX_REPEATS) { s->row[i][1] = MODEL_MAX_REPEATS - 1; changed = 1; }
        i++;
    }
    s->count = (uint8_t)n;
    for (i = n; i < MODEL_MAX_ROWS; i++) {
        if (s->row[i][0] || s->row[i][1]) { s->row[i][0] = 0; s->row[i][1] = 0; changed = 1; }
    }
    if (s->loop > 1) { s->loop = 1; changed = 1; }
    for (i = 0; i < MODEL_PARTS; i++) {
        if ((m->midi[i] ^ midi_default[i]) > 16) { m->midi[i] = (uint8_t)(MODEL_MIDI_OFF ^ midi_default[i]); changed = 1; }
    }
    return changed;
}
