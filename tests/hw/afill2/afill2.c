/* afill2: a hardware-test helper for R24 / S36 (P6 check D10, results in docs/release.md), never shipped. A kennel feature that only
 * declares a buffer of min 32 bytes and max 512 KiB (OP1_BIGBUF), so it always loads and takes up to 512 KiB of the
 * 1 MiB declared-buffer pool (kn_mem.h KN_DECL_LO..KN_DECL_HI). The core grants declared buffers first come first served
 * in load order, and loads plugins/ files in name order (kennel/kn_boot.c list_files, reserve): "afill1" and "afill2"
 * sort before "arranger", so with both installed the pool is full when the arranger asks for its minimum, and the core
 * refuses it ("plugin buffer memory full"). At the first main-loop pass it toasts what it got ("afill2 512k"; lowercase:
 * the toast font draws uppercase letters as icons).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_feature.h"

OP1_BIGBUF(afill2_buf, 32u, 512u * 1024u);

static char *dec(char *p, uint32_t v)
{
    char t[10];
    int n = 0;
    do t[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) *p++ = t[--n];
    *p = 0;
    return p;
}

static void event(int id, int32_t arg)
{
    char t[16] = "afill2 ", *p;
    (void)arg;
    if (id != OP1_EV_BOOT_DONE) return;
    p = dec(t + 7, *(volatile uint32_t *)&afill2_buf.size >> 10);   /* "afill2 512k" */
    p[0] = 'k'; p[1] = 0;
    op1_toast(t);
}

const op1_feature_t FEATURE_afill2 = { .api = OP1_FEATURE_API, .priority = 1000, .name = "afill2", .event = event };
