/* Project storage: two save generations in versioned, CRC-protected files, written a few KiB per main-loop call.
 * Pure C (freestanding, no libc, no allocation). Files are reached only through the small store_files_t layer below,
 * which mirrors op1_file_* (P6 binds it to them; the host tests bind it to an in-memory fake with injectable faults).
 * Threading: every store_* call runs on the main loop (OP1_EV_SERVICE and start-up), never on the audio thread.
 * store_load() must run at start-up, before the audio thread reads the model (it overwrites the whole project).
 * The audio thread may edit the project while a save streams it; the caller calls store_mark_dirty() after an edit.
 *
 * FILES: /yaffs2/user/arranger/gen0.bin and gen1.bin. The OP-1 has no rename, so each generation is written in place:
 *   offset 0, 24 bytes, little endian:  header
 *     0  u32 magic 'O','P','1','A'   (bytes 4F 50 31 41)
 *     4  u16 format version          (STORE_VERSION = 2)
 *     6  u16 flags                   (must be 0)
 *     8  u32 sequence                (generation counter)
 *    12  u32 payload length          (fixed per version, table below)
 *    16  u32 payload CRC32           (IEEE 802.3, reflected, init/final xor 0xFFFFFFFF, of exactly the bytes written)
 *    20  u32 header CRC32            (of bytes 0..19)
 *   offset 24: the payload (the model_project_t bytes).
 * VERSION -> PAYLOAD LENGTH (a file is accepted only when its length equals the entry for its version; unknown
 * versions and nonzero flags are rejected; a future v3 reader adds a row and must keep reading these):
 *     v1  STORE_LEN_V1 = 418178   model_project_t without the 2 MIDI bytes; loads with them zero (channels 1, 10)
 *     v2  STORE_LEN_V2 = 418180   the whole model_project_t
 * COMPLETION MARKER = THE HEADER, WRITTEN LAST. A save opens the file with create+truncate, writes 24 zero bytes
 * (not a valid magic), then the payload in chunks, then seeks to 0, writes the real header, and closes. Until that
 * last write the file cannot be mistaken for a generation, whatever happens. A torn header write fails its own CRC.
 * GENERATIONS: the sequence is a u32 compared as a signed difference ((int32)(a - b) > 0 means a is newer), so
 * wraparound is fine. Load picks the newest valid file; two valid files with EQUAL sequence: slot 0 wins.
 * A save never writes a sequence <= any header sequence it has seen: it re-reads both headers at the start of every
 * save (reads only) and uses max(seen at load, at save start, last saved) + 1 (1 when nothing was ever seen). The
 * target is the slot that does NOT hold the generation loaded or last saved (cur_slot). With none (cur_slot < 0, i.e.
 * nothing valid loaded) load recorded per slot whether it was absent/unopenable or damaged (opened but empty, short,
 * unreadable or invalid), and the target is chosen in this order: (1) a slot known damaged (if both, the one with an
 * invalid header, else the lower sequence, slot 0 on a tie); (2) otherwise an absent/unopenable slot (both: same
 * tie-break), so a valid file that merely failed to open is never the one truncated. A failed save leaves cur_slot
 * unchanged, so the next save reuses the same target.
 * On the OP-1 a failed open cannot be told from an absent file, so an open failure at load means "absent"; the
 * header re-read at save time is what keeps a later save from getting a lower sequence than a file that was hidden.
 *
 * TIME: milliseconds from ONE monotonic free-running u32 clock that P6 passes to both store_mark_dirty() and
 * store_service() (wraps after 49 days; elapsed time is (uint32)(now - then), and an elapsed value above 2^31 means
 * "now" is slightly behind the stamp and counts as 0, so the debounce is never skipped).
 * DEBOUNCE: a save starts STORE_DEBOUNCE_MS (2000) after the LAST store_mark_dirty (each change restarts the timer).
 * BOUNDED STEPS: store_service() does ONE step per call and never writes more than STORE_CHUNK (4096) bytes per call:
 * start (re-read both headers, mkdir if needed, open, 24-byte placeholder), then one payload chunk per call (copied
 * to a buffer in store_t first, so the CRC covers exactly the bytes written even if the audio thread edits the
 * project), then finish (seek, header, close). 105 calls for a whole project.
 * EDITS DURING A SAVE: the save finishes with a header whose CRC matches the bytes actually written (the file may mix
 * old and new state, but it is valid). The edit sets dirty again, so the project is saved once more after the
 * debounce, counted from that edit.
 * DISK MODE: while on, NO file call is made (service does nothing, store_load returns STORE_LOAD_DISK_MODE). When it
 * starts mid-save, store_set_disk_mode(1) itself closes the save handle (before the host gets the disk; no unlink,
 * no write). The partial file keeps its zero placeholder header, so it stays invalid. The project is marked dirty and
 * the save restarts from scratch (create+truncate the same target) on the first service call after disk mode ends at
 * which 2 s have passed since the last change (at once if they already have).
 * Ending disk mode forgets that the directory exists, so the next save calls mkdir again.
 * ALIGNMENT: every buffer handed to the file layer is 4-byte aligned. R246's YAFFS NAND path asserts on an odd data
 * pointer (te_yflash2.c:600 `!((unsigned int)data & 1)`, seen on hardware 2026-12-08 when buf sat at an odd offset), so
 * buf is aligned, the header arrays are aligned (store.c hdr_buf_t; a _Static_assert fails the build without it), and a
 * read into a misaligned place (a caller's buffer, or the rest of a short read) goes through a small aligned bounce
 * buffer. After a short read that ended on an odd count, the rest of that request (at most one STORE_CHUNK) goes
 * through 64-byte bounce reads: slower, but payload reads happen only in store_load, a boot-time cost (a save reads
 * only the two 24-byte headers).
 * FAILURE: a failed open, short write (flash full), failed seek or failed close ends the save: the handle (if one was
 * opened) is closed and the partial file unlinked (best effort), the project stays in memory, store_service() returns
 * STORE_EV_FAILED once and store_failed()/store_error() keep reporting it until a save succeeds. No retry until the
 * next store_mark_dirty().
 * LOAD: only open (read), read and close; never write, unlink or create. A save in progress is closed and forgotten
 * first. Candidates are verified by a streaming CRC pass and then read into the project (CRC checked again), so a bad
 * newest generation never reaches the project: the older valid one loads exactly, else model_init(). A file that
 * exists but is empty, short, unreadable or invalid is damaged (reported); only a file that cannot be opened is absent.
 * After a successful load model_validate() runs on the project; the files are not touched even if it repaired
 * something (store_load_repaired()). */
#ifndef ARRANGER_STORE_H
#define ARRANGER_STORE_H
#include <stdint.h>
#include "model.h"

#define STORE_DIR            "/yaffs2/user/arranger"
#define STORE_PATH0          "/yaffs2/user/arranger/gen0.bin"
#define STORE_PATH1          "/yaffs2/user/arranger/gen1.bin"
#define STORE_VERSION        2
#define STORE_VERSION_V1     1
#define STORE_LEN_V1         418178u   /* offsetof(model_project_t, midi) */
#define STORE_LEN_V2         418180u   /* sizeof(model_project_t) */
#define STORE_HEADER_BYTES   24
#define STORE_MAGIC          0x4131504Fu   /* "OP1A" little endian */
#define STORE_CHUNK          4096          /* most bytes written (or read) per call */
#define STORE_DEBOUNCE_MS    2000u

/* File layer, op1_file_* semantics: open returns a handle >= 0 or -1; read/write return the byte count (a short write
 * means the flash is full) or -1; seek returns the new position or -1; close/unlink/mkdir return 0 or -1 (mkdir also
 * -1 when the directory exists). `ctx` is passed to every call. */
enum { STORE_OPEN_READ = 0, STORE_OPEN_WRITE_NEW = 1 /* write-only, create, truncate */ };
typedef struct {
    void *ctx;
    int (*open)(void *ctx, const char *path, int mode);
    int (*read)(void *ctx, int fd, void *dst, int len);
    int (*write)(void *ctx, int fd, const void *src, int len);
    int32_t (*seek)(void *ctx, int fd, int32_t off, int whence);   /* the store only uses whence 0 */
    int (*close)(void *ctx, int fd);
    int (*unlink)(void *ctx, const char *path);
    int (*mkdir)(void *ctx, const char *path);
} store_files_t;

/* store_load() results */
enum {
    STORE_LOAD_OK = 0,        /* the newest generation loaded (an unexamined older one is not looked at) */
    STORE_LOAD_OLDER = 1,     /* a generation was invalid; the other, valid one loaded. Show a short message (R15) */
    STORE_LOAD_NONE = 2,      /* no save yet (no files): empty project, no message */
    STORE_LOAD_DAMAGED = 3,   /* files exist but none is valid: empty project. Show a short message (R15) */
    STORE_LOAD_DISK_MODE = 4  /* refused: disk mode is on; nothing was touched */
};
/* store_service() events (returned by the call in which they happen) and store_error() codes */
enum { STORE_EV_NONE = 0, STORE_EV_SAVED = 1, STORE_EV_FAILED = 2 };
enum { STORE_ERR_NONE = 0, STORE_ERR_OPEN = 1, STORE_ERR_WRITE = 2 /* short write: flash full */, STORE_ERR_SEEK = 3,
       STORE_ERR_CLOSE = 4 };

enum { STORE_IDLE = 0, STORE_SAVING = 1, STORE_FINISHING = 2 };

_Static_assert(sizeof(model_project_t) == STORE_LEN_V2, "payload length of format version 2");
_Static_assert(offsetof(model_project_t, midi) == STORE_LEN_V1, "payload length of format version 1");

/* Caller-owned state; no globals. Fields are private: use the functions. */
typedef struct {
    const store_files_t *fs;
    model_project_t *m;
    int fd;                       /* open save handle, or -1 */
    uint32_t crc, off;            /* running payload CRC state, payload bytes written */
    uint32_t cur_seq, new_seq;    /* generation loaded or last saved (test accessor), the one being written */
    uint32_t max_seq;             /* newest header sequence seen (load, save start, finished save); valid when have_seq */
    uint32_t last_change;
    uint32_t saves;
    int8_t cur_slot, target;      /* slot of the newest valid generation (-1 none); slot being written */
    uint8_t state, dirty, disk_mode, err, dir_done, repaired, have_seq;
    uint8_t found[2];             /* per slot at load when nothing loaded: 0 absent/unopenable, 1 damaged */
    uint8_t buf[STORE_CHUNK] __attribute__((aligned(4)));   /* see ALIGNMENT */
} store_t;
_Static_assert(offsetof(store_t, buf) % 4 == 0, "store_t.buf must be 4-byte aligned (YAFFS asserts on odd pointers)");

void store_init(store_t *s, const store_files_t *fs, model_project_t *m);   /* nothing is read or written */
int store_load(store_t *s);                       /* start-up, main loop; see LOAD above; returns STORE_LOAD_* */
void store_mark_dirty(store_t *s, uint32_t now_ms);   /* the project changed */
int store_service(store_t *s, uint32_t now_ms);   /* one bounded step; returns STORE_EV_* */
void store_set_disk_mode(store_t *s, int on);

int store_busy(const store_t *s);                 /* 1 while a save is in progress (any state but idle) */
int store_dirty(const store_t *s);                /* 1 from a change until a save that starts afterwards begins */
int store_failed(const store_t *s);               /* 1 after a failed save until a save succeeds */
int store_error(const store_t *s);                /* STORE_ERR_* of the last failure (0 when not failed) */
int store_load_repaired(const store_t *s);        /* 1 when model_validate changed the loaded project */
uint32_t store_saves(const store_t *s);           /* completed saves since init */
uint32_t store_generation(const store_t *s);      /* test only: sequence loaded or last saved (0 none) */
int store_slot(const store_t *s);                 /* test only: slot (0/1) loaded or last saved, or -1 */

/* Test and tool helpers (not needed by the plugin) */
uint32_t store_crc32(uint32_t crc, const void *data, uint32_t len);   /* crc starts at 0; chain calls for chunks */
void store_header_encode(uint8_t out[STORE_HEADER_BYTES], uint32_t version, uint32_t seq, uint32_t len,
                         uint32_t payload_crc);
#endif
