/* afill1: a hardware-test helper for the P6 checks D8 and D10 (results in docs/release.md), never shipped.
 *
 * 1. Pool filler for R24 / S36 (D10), as afill2: it declares a buffer of min 32 bytes and max 512 KiB (OP1_BIGBUF), so it
 *    always loads and takes up to 512 KiB of the 1 MiB declared-buffer pool. The core grants declared buffers first come
 *    first served in load order and loads plugins/ files in name order (kennel/kn_boot.c list_files, reserve); "afill1"
 *    and "afill2" sort before "arranger", so with both installed the arranger's minimum no longer fits and the core
 *    refuses it. With afill1 alone the arranger still fits (512 KiB + 429,792 bytes < 1 MiB). At the first main-loop pass
 *    it toasts what it got ("afill1 512k").
 * 2. Save-file tool for S21 (D8): the arranger's saves are /yaffs2/user/arranger/gen0.bin and gen1.bin (arranger/store.h),
 *    which the disk-mode volume does not show. Hold STOP and push green: after a few seconds the toast
 *    "afill1 g0 xxxxxxxx g1 xxxxxxxx" shows a CRC-32 of each whole file ("-" when it cannot be opened). Hold STOP and
 *    push blue: the first 4 bytes (the magic of the header) of both files are inverted, which makes both generations
 *    invalid ("afill1 damaged 2"). The pushes are taken only while STOP is held (press and release); STOP keeps its
 *    stock function. The file work runs on the main loop (OP1_EV_SERVICE), 2 KiB per pass; never while disk mode is on.
 * Toasts are lowercase: the toast font draws uppercase letters as icons.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_feature.h"

OP1_BIGBUF(afill1_buf, 32u, 512u * 1024u);

#define KEY_STOP   0x23
#define KEY_BLUE   0x3B
#define KEY_GREEN  0x3C
#define CHUNK      2048

static const char *const paths[2] = { "/yaffs2/user/arranger/gen0.bin", "/yaffs2/user/arranger/gen1.bin" };
static volatile uint8_t stop_held, damage_req, sum_req, taken, disk;
static uint8_t buf[CHUNK] __attribute__((aligned(4)));   /* YAFFS asserts on an odd data pointer (te_yflash2.c:600) */
static int sum_file = -1, sum_fd = -1, sum_ok[2];
static uint32_t crc, sums[2];

static char *dec(char *p, uint32_t v)
{
    char t[10];
    int n = 0;
    do t[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) *p++ = t[--n];
    *p = 0;
    return p;
}

static char *hex(char *p, uint32_t v)
{
    int i;
    for (i = 28; i >= 0; i -= 4) { int d = (int)(v >> i) & 15; *p++ = (char)(d < 10 ? '0' + d : 'a' + d - 10); }
    *p = 0;
    return p;
}

static char *cat(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }

static uint32_t crc32(uint32_t c, const uint8_t *d, int n)
{
    int k;
    c = ~c;
    while (n-- > 0) { c ^= *d++; for (k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
    return ~c;
}

/* KeyHandler: STOP held + blue / green push; the push is taken with its release */
static int input(const op1_input *in)
{
    if (in->type != OP1_IN_KEY) return 0;
    if (in->code == KEY_STOP) { stop_held = in->pressed; return 0; }
    if (in->code != KEY_BLUE && in->code != KEY_GREEN) return 0;
    if (!in->pressed) { if (taken & (1u << (in->code - KEY_BLUE))) { taken &= (uint8_t)~(1u << (in->code - KEY_BLUE)); return 1; } return 0; }
    taken &= (uint8_t)~(1u << (in->code - KEY_BLUE));
    if (!stop_held) return 0;
    taken |= (uint8_t)(1u << (in->code - KEY_BLUE));
    if (in->code == KEY_BLUE) damage_req = 1; else sum_req = 1;
    return 1;
}

static void damage(void)
{
    int i, n = 0;
    for (i = 0; i < 2; i++) {
        uint8_t m[4] __attribute__((aligned(4)));
        int fd = op1_file_open(paths[i], OP1_FILE_RDWR), j;
        if (fd < 0) continue;
        if (op1_file_read(fd, m, 4) == 4 && op1_file_seek(fd, 0, 0) == 0) {
            for (j = 0; j < 4; j++) m[j] = (uint8_t)~m[j];
            if (op1_file_write(fd, m, 4) == 4) n++;
        }
        op1_file_close(fd);
    }
    { char t[24]; dec(cat(t, "afill1 damaged "), (uint32_t)n); op1_toast(t); }
}

static void sum_step(void)                 /* one chunk of the checksum per main-loop pass */
{
    int r;
    if (sum_fd < 0) {
        sum_fd = op1_file_open(paths[sum_file], OP1_FILE_READ);
        crc = 0;
        sum_ok[sum_file] = sum_fd >= 0;
        if (sum_fd < 0) { sum_file++; return; }
    }
    r = op1_file_read(sum_fd, buf, CHUNK);
    if (r > 0) { crc = crc32(crc, buf, r); return; }
    op1_file_close(sum_fd);
    sum_fd = -1;
    sums[sum_file] = crc;
    sum_ok[sum_file] &= r == 0;
    sum_file++;
}

static void event(int id, int32_t arg)
{
    if (id == OP1_EV_BOOT_DONE) {
        char t[16], *p = dec(cat(t, "afill1 "), *(volatile uint32_t *)&afill1_buf.size >> 10);   /* "afill1 512k" */
        p[0] = 'k'; p[1] = 0;
        op1_toast(t);
    }
    if (id == OP1_EV_DISK) {
        disk = arg != 0;
        if (disk && sum_fd >= 0) { op1_file_close(sum_fd); sum_fd = -1; sum_file = -1; }   /* before the host */
    }
    if (id != OP1_EV_SERVICE || disk) return;
    if (damage_req) { damage_req = 0; damage(); return; }
    if (sum_req && sum_file < 0) { sum_req = 0; sum_file = 0; }
    if (sum_file >= 0 && sum_file < 2) { sum_step(); return; }
    if (sum_file == 2) {
        char t[48], *p = cat(t, "afill1 g0 ");
        p = sum_ok[0] ? hex(p, sums[0]) : cat(p, "-");
        p = cat(p, " g1 ");
        if (sum_ok[1]) hex(p, sums[1]); else cat(p, "-");
        op1_toast(t);
        sum_file = -1;
    }
}

const op1_feature_t FEATURE_afill1 = { .api = OP1_FEATURE_API, .priority = 1000, .name = "afill1", .event = event,
                                       .input = input };
