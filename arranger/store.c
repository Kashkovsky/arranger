/* Project storage with two save generations; see store.h for the format and the rules.
 * Pure C, freestanding: no libc, no allocation, no division.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "store.h"

static const char *const slot_path[2] = { STORE_PATH0, STORE_PATH1 };

uint32_t store_crc32(uint32_t crc, const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    crc = ~crc;
    while (len--) {
        int k;
        crc ^= *p++;
        for (k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t get32(const uint8_t *p) { return get16(p) | (get16(p + 2) << 16); }

void store_header_encode(uint8_t out[STORE_HEADER_BYTES], uint32_t version, uint32_t seq, uint32_t len,
                         uint32_t payload_crc)
{
    put32(out, STORE_MAGIC);
    put16(out + 4, version);
    put16(out + 6, 0);
    put32(out + 8, seq);
    put32(out + 12, len);
    put32(out + 16, payload_crc);
    put32(out + 20, store_crc32(0, out, 20));
}

void store_init(store_t *s, const store_files_t *fs, model_project_t *m)
{
    model_bytes_clear(s, (uint32_t)sizeof(*s));
    s->fs = fs;
    s->m = m;
    s->fd = -1;
    s->cur_slot = -1;
    s->target = -1;
}

/* ---- load ---- */

/* exists: the file opened. seq_ok: magic and header CRC are right (seq means something). hdr_ok: also a supported
 * version/flags/length. */
typedef struct { uint8_t exists, seq_ok, hdr_ok; uint32_t seq, len, crc; } cand_t;

enum { SLOT_ABSENT = 0, SLOT_DAMAGED = 1 };   /* what load found in a slot when no generation loaded */

static int newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }

#define BOUNCE 64                  /* bytes read through an aligned buffer when the destination is misaligned */

/* a header buffer handed to the file layer (store.h ALIGNMENT): the alignment is part of the type, so dropping it
 * fails the assert below instead of a YAFFS assert on hardware */
typedef struct { _Alignas(4) uint8_t b[STORE_HEADER_BYTES]; } hdr_buf_t;
_Static_assert(_Alignof(hdr_buf_t) >= 4 && sizeof(hdr_buf_t) == STORE_HEADER_BYTES, "header buffers: 4-byte aligned");

/* reads n bytes; the file layer only ever gets 4-byte aligned pointers (store.h ALIGNMENT): a misaligned destination
 * (or the rest of a short read that ended on an odd count) is read through an aligned bounce buffer */
static int read_full(const store_t *s, int fd, void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t got = 0;
    while (got < n) {
        int r;
        if (((uintptr_t)(p + got) & 3u) == 0) {
            r = s->fs->read(s->fs->ctx, fd, p + got, (int)(n - got));
        } else {
            uint32_t bounce[BOUNCE / 4], want = n - got > BOUNCE ? BOUNCE : n - got;
            r = s->fs->read(s->fs->ctx, fd, bounce, (int)want);
            if (r > 0) model_bytes_copy(p + got, bounce, (uint32_t)r);
        }
        if (r <= 0) break;
        got += (uint32_t)r;
    }
    return (int)got;
}

static void scan_header(store_t *s, int slot, cand_t *c)
{
    hdr_buf_t hb;
    uint8_t *h = hb.b;
    int fd, got;
    uint32_t ver;
    model_bytes_clear(c, (uint32_t)sizeof(*c));
    fd = s->fs->open(s->fs->ctx, slot_path[slot], STORE_OPEN_READ);
    if (fd < 0) return;
    c->exists = 1;
    got = read_full(s, fd, h, STORE_HEADER_BYTES);
    s->fs->close(s->fs->ctx, fd);
    if (got != STORE_HEADER_BYTES) return;
    if (get32(h) != STORE_MAGIC || get32(h + 20) != store_crc32(0, h, 20)) return;
    c->seq_ok = 1;
    c->seq = get32(h + 8);
    c->len = get32(h + 12);
    c->crc = get32(h + 16);
    ver = get16(h + 4);
    if (get16(h + 6) != 0) return;
    if (!((ver == STORE_VERSION_V1 && c->len == STORE_LEN_V1) || (ver == STORE_VERSION && c->len == STORE_LEN_V2))) return;
    c->hdr_ok = 1;
}

/* Streams the payload of a slot. into == 0: only checks the CRC; else reads it into the project. 1 = whole payload
 * read and the CRC matches. */
static int read_payload(store_t *s, int slot, const cand_t *c, uint8_t *into)
{
    uint32_t done = 0, crc = 0;
    int fd = s->fs->open(s->fs->ctx, slot_path[slot], STORE_OPEN_READ);
    int ok = 0;
    if (fd < 0) return 0;
    if (read_full(s, fd, s->buf, STORE_HEADER_BYTES) == STORE_HEADER_BYTES) {
        ok = 1;
        while (done < c->len) {
            uint32_t n = c->len - done;
            uint8_t *dst = into ? into + done : s->buf;
            if (n > STORE_CHUNK) n = STORE_CHUNK;
            if ((uint32_t)read_full(s, fd, dst, n) != n) { ok = 0; break; }
            crc = store_crc32(crc, dst, n);
            done += n;
        }
        if (ok && crc != c->crc) ok = 0;
    }
    s->fs->close(s->fs->ctx, fd);
    return ok;
}

int store_load(store_t *s)
{
    cand_t c[2];
    int order[2], n = 0, i, loaded = -1, bad = 0, any = 0;
    if (s->disk_mode) return STORE_LOAD_DISK_MODE;
    if (s->fd >= 0) s->fs->close(s->fs->ctx, s->fd);   /* a save in progress is forgotten */
    s->fd = -1;
    s->state = STORE_IDLE;
    s->dirty = 0;
    s->repaired = 0;
    s->have_seq = 0;
    scan_header(s, 0, &c[0]);
    scan_header(s, 1, &c[1]);
    for (i = 0; i < 2; i++) {
        if (c[i].exists) any = 1;
        if (c[i].exists && !c[i].hdr_ok) bad = 1;
        if (c[i].hdr_ok) order[n++] = i;
        if (c[i].seq_ok && (!s->have_seq || newer(c[i].seq, s->max_seq))) { s->max_seq = c[i].seq; s->have_seq = 1; }
    }
    if (n == 2 && newer(c[order[1]].seq, c[order[0]].seq)) { int t = order[0]; order[0] = order[1]; order[1] = t; }
    for (i = 0; i < n && loaded < 0; i++) {
        int slot = order[i];
        if (!read_payload(s, slot, &c[slot], 0)) { bad = 1; continue; }     /* verify first: the project is untouched */
        model_bytes_clear(s->m, (uint32_t)sizeof(*s->m));                    /* a v1 payload leaves the MIDI bytes 0 */
        if (read_payload(s, slot, &c[slot], (uint8_t *)s->m)) loaded = slot;
        else bad = 1;                                                        /* changed between the two reads */
    }
    if (loaded < 0) {
        s->found[0] = c[0].exists ? SLOT_DAMAGED : SLOT_ABSENT;   /* every file that opened was examined and failed */
        s->found[1] = c[1].exists ? SLOT_DAMAGED : SLOT_ABSENT;
        model_init(s->m);
        s->cur_slot = -1;
        s->cur_seq = 0;
        return any ? STORE_LOAD_DAMAGED : STORE_LOAD_NONE;
    }
    s->cur_slot = (int8_t)loaded;
    s->cur_seq = c[loaded].seq;
    s->repaired = (uint8_t)(model_validate(s->m) ? 1 : 0);
    return bad ? STORE_LOAD_OLDER : STORE_LOAD_OK;
}

/* ---- save ---- */

void store_mark_dirty(store_t *s, uint32_t now_ms)
{
    s->dirty = 1;
    s->last_change = now_ms;
}

void store_set_disk_mode(store_t *s, int on)
{
    on = on ? 1 : 0;
    if (on == s->disk_mode) return;
    if (on && s->fd >= 0) {
        s->fs->close(s->fs->ctx, s->fd);      /* the only call: the host gets the disk next. The partial file stays invalid */
        s->fd = -1;
        s->state = STORE_IDLE;
        s->dirty = 1;                         /* restart from scratch after disk mode */
    }
    if (!on) s->dir_done = 0;
    s->disk_mode = (uint8_t)on;
}

static int fail(store_t *s, int err, int opened)
{
    if (s->fd >= 0) s->fs->close(s->fs->ctx, s->fd);
    s->fd = -1;
    if (opened) s->fs->unlink(s->fs->ctx, slot_path[s->target]);   /* best effort; frees space */
    s->state = STORE_IDLE;
    s->err = (uint8_t)err;
    return STORE_EV_FAILED;
}

/* of the slots in mask, the one with an invalid header, else the lower sequence (slot 0 on a tie) */
static int pick_slot(const cand_t *c, int mask)
{
    if (mask == 1 || mask == 2) return mask - 1;
    if (!c[0].seq_ok) return 0;
    if (!c[1].seq_ok) return 1;
    return newer(c[0].seq, c[1].seq) ? 1 : 0;
}

static int begin_save(store_t *s)
{
    static const hdr_buf_t zero;                         /* the placeholder header: all zero */
    cand_t c[2];
    int k;
    scan_header(s, 0, &c[0]);
    scan_header(s, 1, &c[1]);
    for (k = 0; k < 2; k++)
        if (c[k].seq_ok && (!s->have_seq || newer(c[k].seq, s->max_seq))) { s->max_seq = c[k].seq; s->have_seq = 1; }
    if (s->cur_slot >= 0) s->target = (int8_t)(1 - s->cur_slot);
    else {
        int damaged = (s->found[0] == SLOT_DAMAGED ? 1 : 0) | (s->found[1] == SLOT_DAMAGED ? 2 : 0);
        s->target = (int8_t)pick_slot(c, damaged ? damaged : 3);   /* known damaged first, else absent/unopenable */
    }
    s->new_seq = s->have_seq ? s->max_seq + 1u : 1u;
    if (!s->dir_done) { s->fs->mkdir(s->fs->ctx, STORE_DIR); s->dir_done = 1; }
    s->dirty = 0;                                        /* an edit from now on sets it again */
    s->fd = s->fs->open(s->fs->ctx, slot_path[s->target], STORE_OPEN_WRITE_NEW);
    if (s->fd < 0) { s->dir_done = 0; return fail(s, STORE_ERR_OPEN, 0); }
    if (s->fs->write(s->fs->ctx, s->fd, zero.b, STORE_HEADER_BYTES) != STORE_HEADER_BYTES) return fail(s, STORE_ERR_WRITE, 1);
    s->off = 0;
    s->crc = 0;
    s->state = STORE_SAVING;
    return STORE_EV_NONE;
}

static int finish_save(store_t *s)
{
    hdr_buf_t hb;
    uint8_t *h = hb.b;
    int rc;
    store_header_encode(h, STORE_VERSION, s->new_seq, STORE_LEN_V2, s->crc);
    if (s->fs->seek(s->fs->ctx, s->fd, 0, 0) != 0) return fail(s, STORE_ERR_SEEK, 1);
    if (s->fs->write(s->fs->ctx, s->fd, h, STORE_HEADER_BYTES) != STORE_HEADER_BYTES) return fail(s, STORE_ERR_WRITE, 1);
    rc = s->fs->close(s->fs->ctx, s->fd);
    s->fd = -1;
    if (rc < 0) return fail(s, STORE_ERR_CLOSE, 1);
    s->cur_slot = s->target;
    s->cur_seq = s->max_seq = s->new_seq;
    s->have_seq = 1;
    s->state = STORE_IDLE;
    s->err = STORE_ERR_NONE;
    s->saves++;
    return STORE_EV_SAVED;
}

int store_service(store_t *s, uint32_t now_ms)
{
    uint32_t elapsed;
    if (s->disk_mode) return STORE_EV_NONE;
    if (s->state == STORE_SAVING) {
        uint32_t n = STORE_LEN_V2 - s->off;
        if (n > STORE_CHUNK) n = STORE_CHUNK;
        model_bytes_copy(s->buf, (const uint8_t *)s->m + s->off, n);   /* the CRC covers exactly what is written */
        s->crc = store_crc32(s->crc, s->buf, n);
        if (s->fs->write(s->fs->ctx, s->fd, s->buf, (int)n) != (int)n) return fail(s, STORE_ERR_WRITE, 1);
        s->off += n;
        if (s->off >= STORE_LEN_V2) s->state = STORE_FINISHING;
        return STORE_EV_NONE;
    }
    if (s->state == STORE_FINISHING) return finish_save(s);
    elapsed = (uint32_t)(now_ms - s->last_change);
    if (elapsed > 0x7FFFFFFFu) elapsed = 0;               /* now slightly behind the change stamp: not due */
    if (!s->dirty || elapsed < STORE_DEBOUNCE_MS) return STORE_EV_NONE;
    return begin_save(s);
}

int store_busy(const store_t *s) { return s->state != STORE_IDLE; }
int store_dirty(const store_t *s) { return s->dirty; }
int store_failed(const store_t *s) { return s->err != STORE_ERR_NONE; }
int store_error(const store_t *s) { return s->err; }
int store_load_repaired(const store_t *s) { return s->repaired; }
uint32_t store_saves(const store_t *s) { return s->saves; }
uint32_t store_generation(const store_t *s) { return s->cur_seq; }
int store_slot(const store_t *s) { return s->cur_slot; }
