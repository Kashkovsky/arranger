/* In-memory fake of the OP-1 file layer for the store tests (store_files_t semantics of arranger/store.h), with
 * injectable faults and call counters. One global fake file system; fake_reset() clears it. All symbols are fake_*,
 * so the file can be linked into every test binary. The tests declare the functions they use (no header).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include <stdlib.h>
#include <string.h>
#include "fake_files.h"

#define FAKE_FILES   8
#define FAKE_HANDLES 8
#define FAKE_PATHMAX 128

typedef struct { char path[FAKE_PATHMAX]; uint8_t *data; long size, cap; int used; long writes; } ffile_t;
typedef struct { int file, pos, mode; } fhandle_t;

static ffile_t files[FAKE_FILES];
static fhandle_t handles[FAKE_HANDLES];
static int dir_exists, fail_open, fail_seek, fail_close;
static const char *fail_open_path, *fail_read_path;
static long capacity = -1, budget = -1;
static long fake_calls[C_COUNT];
static long fake_bytes_written, fake_bytes_read, bad_closes;
static long align_faults;                 /* reads / writes with an odd buffer pointer (R246's YAFFS asserts on them) */
static int short_reads;                   /* > 0: every read returns at most this many bytes */

static ffile_t *find(const char *path)
{
    int i;
    for (i = 0; i < FAKE_FILES; i++) if (files[i].used && !strcmp(files[i].path, path)) return &files[i];
    return 0;
}

static long total_size(void)
{
    long t = 0;
    int i;
    for (i = 0; i < FAKE_FILES; i++) if (files[i].used) t += files[i].size;
    return t;
}

static void grow(ffile_t *f, long n)
{
    if (n > f->cap) { f->data = (uint8_t *)realloc(f->data, (size_t)n); f->cap = n; }
}

static void drop(ffile_t *f) { free(f->data); memset(f, 0, sizeof(*f)); }

void fake_reset(void)
{
    int i;
    for (i = 0; i < FAKE_FILES; i++) drop(&files[i]);
    memset(handles, 0, sizeof(handles));
    memset(fake_calls, 0, sizeof(fake_calls));
    fake_bytes_written = fake_bytes_read = bad_closes = 0;
    align_faults = 0; short_reads = 0;
    dir_exists = 0; fail_open_path = fail_read_path = 0;
    fail_open = fail_seek = fail_close = 0;
    capacity = budget = -1;
}

void fake_set_capacity(long total_bytes) { capacity = total_bytes; }      /* -1 unlimited: the files may hold this much */
void fake_set_write_budget(long bytes) { budget = bytes; }                /* -1 unlimited: bytes writable from now on */
void fake_set_fail_open(int on) { fail_open = on; }                       /* every open fails */
void fake_set_fail_seek(int on) { fail_seek = on; }
void fake_set_fail_close(int on) { fail_close = on; }
void fake_set_dir_exists(int on) { dir_exists = on; }
void fake_set_fail_open_path(const char *p) { fail_open_path = p; }
void fake_set_fail_read_path(const char *p) { fail_read_path = p; }

void fake_reset_counters(void) { memset(fake_calls, 0, sizeof(fake_calls)); fake_bytes_written = fake_bytes_read = 0; }
long fake_call_count(int which) { return fake_calls[which]; }
long fake_call_total(void) { int i; long t = 0; for (i = 0; i < C_COUNT; i++) t += fake_calls[i]; return t; }
long fake_bytes_written_total(void) { return fake_bytes_written; }
int fake_open_handles(void) { int i, n = 0; for (i = 0; i < FAKE_HANDLES; i++) if (handles[i].mode) n++; return n; }
long fake_bad_closes(void) { return bad_closes; }
/* (declared by the tests that use them, as the file header says) */
long fake_align_faults(void);
void fake_set_short_reads(int n);
long fake_align_faults(void) { return align_faults; }   /* odd data pointers seen (te_yflash2.c:600 would assert) */
void fake_set_short_reads(int n) { short_reads = n; }   /* every read returns at most n bytes (0: off) */

int fake_file_exists(const char *path) { return find(path) != 0; }
long fake_file_size(const char *path) { ffile_t *f = find(path); return f ? f->size : -1; }
const uint8_t *fake_file_data(const char *path) { ffile_t *f = find(path); return f ? f->data : 0; }
void fake_file_put(const char *path, const void *data, long len)
{
    ffile_t *f = find(path);
    int i;
    if (!f) {
        for (i = 0; i < FAKE_FILES && files[i].used; i++) ;
        if (i == FAKE_FILES) abort();
        f = &files[i];
        memset(f, 0, sizeof(*f));
        f->used = 1;
        strncpy(f->path, path, FAKE_PATHMAX - 1);
    }
    grow(f, len > 0 ? len : 1);
    if (len) memcpy(f->data, data, (size_t)len);
    f->size = len;
    dir_exists = 1;
}
void fake_file_truncate(const char *path, long len) { ffile_t *f = find(path); if (f && len < f->size) f->size = len; }
void fake_file_xor(const char *path, long off, int mask) { ffile_t *f = find(path); if (f && off < f->size) f->data[off] ^= (uint8_t)mask; }
void fake_file_poke(const char *path, long off, int byte) { ffile_t *f = find(path); if (f && off < f->size) f->data[off] = (uint8_t)byte; }
typedef struct { long size[2]; uint8_t *data[2]; } fake_snap_t;
void *fake_snapshot(const char *p0, const char *p1)
{
    const char *p[2];
    int i;
    fake_snap_t *s = (fake_snap_t *)calloc(1, sizeof(*s));
    p[0] = p0; p[1] = p1;
    for (i = 0; i < 2; i++) {
        ffile_t *f = find(p[i]);
        s->size[i] = f ? f->size : -1;
        if (f && f->size) { s->data[i] = (uint8_t *)malloc((size_t)f->size); memcpy(s->data[i], f->data, (size_t)f->size); }
    }
    return s;
}
int fake_snapshot_same(void *snap, const char *p0, const char *p1)
{
    fake_snap_t *s = (fake_snap_t *)snap;
    const char *p[2];
    int i, same = 1;
    p[0] = p0; p[1] = p1;
    for (i = 0; i < 2; i++) {
        ffile_t *f = find(p[i]);
        long sz = f ? f->size : -1;
        if (sz != s->size[i]) same = 0;
        else if (sz > 0 && memcmp(f->data, s->data[i], (size_t)sz)) same = 0;
    }
    return same;
}
void fake_snapshot_free(void *snap)
{
    fake_snap_t *s = (fake_snap_t *)snap;
    free(s->data[0]); free(s->data[1]); free(s);
}

/* the layer */
static int f_open(void *ctx, const char *path, int mode)
{
    int h;
    ffile_t *f;
    (void)ctx;
    fake_calls[C_OPEN]++;
    if (fail_open || (fail_open_path && !strcmp(fail_open_path, path))) return -1;
    for (h = 0; h < FAKE_HANDLES && handles[h].mode; h++) ;
    if (h == FAKE_HANDLES) return -1;
    f = find(path);
    if (mode == STORE_OPEN_READ) {
        if (!f) return -1;
    } else {
        int i;
        if (!dir_exists) return -1;
        if (!f) {
            for (i = 0; i < FAKE_FILES && files[i].used; i++) ;
            if (i == FAKE_FILES) return -1;
            f = &files[i];
            memset(f, 0, sizeof(*f));
            f->used = 1;
            strncpy(f->path, path, FAKE_PATHMAX - 1);
        }
        f->size = 0;   /* truncate */
    }
    handles[h].file = (int)(f - files);
    handles[h].pos = 0;
    handles[h].mode = mode == STORE_OPEN_READ ? 1 : 2;
    return h;
}

static fhandle_t *hnd(int fd) { return (fd >= 0 && fd < FAKE_HANDLES && handles[fd].mode) ? &handles[fd] : 0; }

static int f_read(void *ctx, int fd, void *dst, int len)
{
    fhandle_t *h = hnd(fd);
    ffile_t *f;
    long n;
    (void)ctx;
    fake_calls[C_READ]++;
    if ((uintptr_t)dst & 1u) { align_faults++; return -1; }   /* as R246's YAFFS: odd data pointer */
    if (!h || h->mode != 1 || len < 0) return -1;
    if (short_reads > 0 && len > short_reads) len = short_reads;
    f = &files[h->file];
    if (fail_read_path && !strcmp(fail_read_path, f->path)) return -1;
    n = f->size - h->pos;
    if (n < 0) n = 0;
    if (n > len) n = len;
    if (n) memcpy(dst, f->data + h->pos, (size_t)n);
    h->pos += (int)n;
    fake_bytes_read += n;
    return (int)n;
}

static int f_write(void *ctx, int fd, const void *src, int len)
{
    fhandle_t *h = hnd(fd);
    ffile_t *f;
    long n = len, room;
    (void)ctx;
    fake_calls[C_WRITE]++;
    if ((uintptr_t)src & 1u) { align_faults++; return -1; }   /* as R246's YAFFS: odd data pointer */
    if (!h || h->mode != 2 || len < 0) return -1;
    f = &files[h->file];
    if (budget >= 0 && n > budget) n = budget;
    if (capacity >= 0) {
        long end = h->pos + n, grow_by = end > f->size ? end - f->size : 0;
        room = capacity - total_size();
        if (room < 0) room = 0;
        if (grow_by > room) n -= grow_by - room;
        if (n < 0) n = 0;
    }
    if (n) {
        grow(f, h->pos + n);
        memcpy(f->data + h->pos, src, (size_t)n);
        h->pos += (int)n;
        if (h->pos > f->size) f->size = h->pos;
        if (budget >= 0) budget -= n;
    }
    f->writes++;
    fake_bytes_written += n;
    return (int)n;
}

static int32_t f_seek(void *ctx, int fd, int32_t off, int whence)
{
    fhandle_t *h = hnd(fd);
    (void)ctx;
    fake_calls[C_SEEK]++;
    if (!h || fail_seek || whence != 0 || off < 0 || off > files[h->file].size) return -1;
    h->pos = off;
    return off;
}

static int f_close(void *ctx, int fd)
{
    fhandle_t *h = hnd(fd);
    (void)ctx;
    fake_calls[C_CLOSE]++;
    if (!h) { bad_closes++; return -1; }
    memset(h, 0, sizeof(*h));
    return fail_close ? -1 : 0;
}

static int f_unlink(void *ctx, const char *path)
{
    ffile_t *f = find(path);
    (void)ctx;
    fake_calls[C_UNLINK]++;
    if (!f) return -1;
    drop(f);
    return 0;
}

static int f_mkdir(void *ctx, const char *path)
{
    (void)ctx; (void)path;
    fake_calls[C_MKDIR]++;
    if (dir_exists) return -1;   /* like op1_file_mkdir: -1 also when it exists */
    dir_exists = 1;
    return 0;
}

static const store_files_t layer = { 0, f_open, f_read, f_write, f_seek, f_close, f_unlink, f_mkdir };
const store_files_t *fake_layer(void) { return &layer; }
