/* Prototypes of the in-memory fake file layer (tests/host/fake_files.c) for the store tests.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef FAKE_FILES_H
#define FAKE_FILES_H
#include <stdint.h>
#include "store.h"

enum { C_OPEN, C_READ, C_WRITE, C_SEEK, C_CLOSE, C_UNLINK, C_MKDIR, C_COUNT };

const store_files_t *fake_layer(void);
void fake_reset(void);
/* faults */
void fake_set_capacity(long total_bytes);     /* -1 unlimited: the files may hold this much */
void fake_set_write_budget(long bytes);       /* -1 unlimited: bytes writable from now on */
void fake_set_fail_open(int on);              /* every open fails */
void fake_set_fail_open_path(const char *p);  /* opening that path fails (0 clears) */
void fake_set_fail_read_path(const char *p);  /* reads of that path return -1 (0 clears) */
void fake_set_fail_seek(int on);
void fake_set_fail_close(int on);
void fake_set_dir_exists(int on);             /* opening for write fails while the directory is missing; mkdir creates it */
/* counters */
void fake_reset_counters(void);
long fake_call_count(int which);              /* C_* */
long fake_call_total(void);
long fake_bytes_written_total(void);
int fake_open_handles(void);
long fake_bad_closes(void);                   /* close calls on a handle that is not open */
/* direct access (no counters, no faults) */
int fake_file_exists(const char *path);
long fake_file_size(const char *path);
const uint8_t *fake_file_data(const char *path);
void fake_file_put(const char *path, const void *data, long len);
void fake_file_truncate(const char *path, long len);
void fake_file_xor(const char *path, long off, int mask);
void fake_file_poke(const char *path, long off, int byte);
/* byte-for-byte comparison of the files at two paths with an earlier state */
void *fake_snapshot(const char *p0, const char *p1);
int fake_snapshot_same(void *snap, const char *p0, const char *p1);
void fake_snapshot_free(void *snap);
#endif
