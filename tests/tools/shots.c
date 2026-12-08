/* Host screenshot tool (make screenshots): drives the real arranger screen code (arranger/arranger.c with screen.c,
 * compiled into this program as in test_glue.c) through representative states and writes one image per state to the
 * output directory (argv[1], default build/shots): NAME.svg (320 x 160) and NAME.png (the same at 2x).
 * Everything the screen draws, text included, ends in sq_line -> host_raster_line: the lines are recorded per frame and
 * written as SVG lines (round caps) and rasterized here (anti-aliased, over black) into a PNG with a minimal encoder.
 * The static arranger.svg contributes two faint rules (y 24 and 120); screen.c reads no node from it. The core draws the
 * toasts; they are not part of the plugin's screen and not in the images.
 * The glue, the mocks and the simulated core come from tests/host/glue_host.h (as in test_glue.c). Not a test:
 * host-test does not run it; `make check` builds it.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "host/glue_host.h"
#include <math.h>

/* ================= the recorded frame ================= */
typedef struct { float x0, y0, x1, y1, w; uint8_t c[4]; } rline_t;   /* px; w in px */
static rline_t *rl;
static int nrl, caprl, capturing;

static void glue_host_line(const op1_pt *a, const op1_pt *b, int32_t w, const uint8_t *c)   /* glue_host.h hook */
{
    rline_t *l;
    if (!capturing) return;
    if (nrl == caprl) { caprl = caprl ? caprl * 2 : 4096; rl = realloc(rl, (size_t)caprl * sizeof *rl); if (!rl) abort(); }
    l = &rl[nrl++];
    l->x0 = (float)a->x / 1024.f; l->y0 = (float)a->y / 1024.f; l->x1 = (float)b->x / 1024.f; l->y1 = (float)b->y / 1024.f;
    l->w = (float)w / 1024.f;
    memcpy(l->c, c, 4);
}

/* the static arranger.svg: two rules, stroke #2a312d, width 1 (drawn under everything) */
static const rline_t bg_rules[2] = { { 12, 24, 308, 24, 1, { 0x2a, 0x31, 0x2d, 255 } }, { 12, 120, 308, 120, 1, { 0x2a, 0x31, 0x2d, 255 } } };

/* ================= output: SVG ================= */
#define W 320
#define H 160
#define SCALE 2

static void write_svg(const char *path)
{
    FILE *f = fopen(path, "w");
    int i;
    if (!f) { perror(path); exit(1); }
    fprintf(f, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%d\" height=\"%d\" viewBox=\"0 0 %d %d\">\n", W, H, W, H);
    fprintf(f, "<rect width=\"%d\" height=\"%d\" fill=\"#000\"/>\n<g fill=\"none\" stroke-linecap=\"round\">\n", W, H);
    for (i = -2; i < nrl; i++) {
        const rline_t *l = i < 0 ? &bg_rules[i + 2] : &rl[i];
        fprintf(f, "<line x1=\"%.3f\" y1=\"%.3f\" x2=\"%.3f\" y2=\"%.3f\" stroke=\"#%02x%02x%02x\"", l->x0, l->y0, l->x1, l->y1,
                l->c[0], l->c[1], l->c[2]);
        if (l->c[3] != 255) fprintf(f, " stroke-opacity=\"%.3f\"", l->c[3] / 255.0);
        fprintf(f, " stroke-width=\"%.3f\"/>\n", l->w);
    }
    fputs("</g>\n</svg>\n", f);
    fclose(f);
}

/* ================= output: PNG ================= */
/* the line is a capsule: coverage of a pixel = how far its centre is inside the stroke, 1 px soft edge, over black */
static void raster(float *img, const rline_t *l)
{
    float hw = l->w * SCALE / 2, x0 = l->x0 * SCALE, y0 = l->y0 * SCALE, x1 = l->x1 * SCALE, y1 = l->y1 * SCALE;
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy, al = l->c[3] / 255.f;
    int px0 = (int)floorf(fminf(x0, x1) - hw - 1), px1 = (int)ceilf(fmaxf(x0, x1) + hw + 1);
    int py0 = (int)floorf(fminf(y0, y1) - hw - 1), py1 = (int)ceilf(fmaxf(y0, y1) + hw + 1), x, y, k;
    for (y = py0 < 0 ? 0 : py0; y <= py1 && y < H * SCALE; y++)
        for (x = px0 < 0 ? 0 : px0; x <= px1 && x < W * SCALE; x++) {
            float cx = x + .5f - x0, cy = y + .5f - y0, t = len2 > 0 ? (cx * dx + cy * dy) / len2 : 0, d, a;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            d = sqrtf((cx - t * dx) * (cx - t * dx) + (cy - t * dy) * (cy - t * dy));
            a = hw + .5f - d;
            a = (a < 0 ? 0 : a > 1 ? 1 : a) * al;
            for (k = 0; k < 3; k++) { float *p = &img[((size_t)y * W * SCALE + x) * 3 + k]; *p += (l->c[k] - *p) * a; }
        }
}

static uint32_t crc_table[256];
static uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n)    /* crc: the running value, ~0 at start */
{
    size_t i;
    if (!crc_table[1])
        for (i = 0; i < 256; i++) { uint32_t c = (uint32_t)i; int k; for (k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; crc_table[i] = c; }
    for (i = 0; i < n; i++) crc = crc_table[(crc ^ p[i]) & 255] ^ (crc >> 8);
    return crc;
}
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n)
{
    uint8_t b[4];
    uint32_t crc;
    put32(b, n); fwrite(b, 1, 4, f);
    fwrite(type, 1, 4, f);
    crc = crc32_update(~0u, (const uint8_t *)type, 4);
    if (n) { fwrite(d, 1, n, f); crc = crc32_update(crc, d, n); }
    put32(b, ~crc); fwrite(b, 1, 4, f);
}

/* 8-bit RGB, filter 0, zlib with stored (uncompressed) deflate blocks */
static void write_png(const char *path, const uint8_t *rgb, int w, int h)
{
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    size_t rowb = (size_t)w * 3 + 1, rawn = rowb * (size_t)h, nblk = (rawn + 65534) / 65535, z = 2 + rawn + nblk * 5 + 4, o = 0, i;
    uint8_t *raw = malloc(rawn), *zb = malloc(z), ihdr[13];
    uint32_t s1 = 1, s2 = 0;
    FILE *f = fopen(path, "wb");
    int y;
    if (!f || !raw || !zb) { perror(path); exit(1); }
    for (y = 0; y < h; y++) { raw[rowb * (size_t)y] = 0; memcpy(&raw[rowb * (size_t)y + 1], &rgb[(size_t)y * (size_t)w * 3], (size_t)w * 3); }
    zb[o++] = 0x78; zb[o++] = 0x01;
    for (i = 0; i < rawn; i += 65535) {
        size_t n = rawn - i < 65535 ? rawn - i : 65535;
        zb[o++] = i + n == rawn;                                       /* BFINAL, BTYPE 00 */
        zb[o++] = (uint8_t)n; zb[o++] = (uint8_t)(n >> 8); zb[o++] = (uint8_t)~n; zb[o++] = (uint8_t)(~n >> 8);
        memcpy(&zb[o], &raw[i], n); o += n;
    }
    for (i = 0; i < rawn; i++) { s1 = (s1 + raw[i]) % 65521; s2 = (s2 + s1) % 65521; }
    put32(&zb[o], s2 << 16 | s1); o += 4;
    put32(ihdr, (uint32_t)w); put32(ihdr + 4, (uint32_t)h); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    fwrite(sig, 1, 8, f);
    chunk(f, "IHDR", ihdr, 13); chunk(f, "IDAT", zb, (uint32_t)o); chunk(f, "IEND", 0, 0);
    fclose(f); free(raw); free(zb);
}

static void write_shot_png(const char *path)
{
    size_t n = (size_t)W * H * SCALE * SCALE * 3, i;
    float *img = calloc(n, sizeof *img);
    uint8_t *rgb = malloc(n);
    int k;
    if (!img || !rgb) abort();
    for (k = -2; k < nrl; k++) raster(img, k < 0 ? &bg_rules[k + 2] : &rl[k]);
    for (i = 0; i < n; i++) rgb[i] = (uint8_t)(img[i] + .5f);
    write_png(path, rgb, W * SCALE, H * SCALE);
    free(img); free(rgb);
}

/* ================= the simulated core (glue_host.h), shots side: every block draws a frame ================= */
static const char *outdir = "build/shots";
static int nshots;

static void block(void) { sim_block(); frame(); }          /* one audio block, and the frame that goes with it */
static void blocks_n(int n) { while (n--) block(); }
static void key_tap(int code) { core_key(code, 1); block(); core_key(code, 0); block(); }
static void kbd(int k, int down) { core_key(keycode(k), down); block(); }
static void shift(int on) { core_key(KEY_SHIFT, on); block(); }
static void push(int knob, int sh) { if (sh) shift(1); key_tap(KEY_PUSH0 + knob); if (sh) shift(0); }
static void turn(int knob, int det, int sh) { seq_turn(mode(), knob, det * DETENT, sh); block(); }
static void select_key(int k) { shift(1); kbd(k, 1); kbd(k, 0); shift(0); }
static void goto_step(int part, int step) { turn(K_BLUE, step - ui.cursor[part], 0); }
static void set_mode(int m) { fcore_set_mode(m); block(); }

static arr_mem_t *boot(void)    /* a fresh glue (glue_host.h sim_boot), set up, the arranger selected in both modes */
{
    arr_mem_t *x = sim_boot();
    block();
    if (phase != PH_RUN) { fprintf(stderr, "shots: the glue did not start\n"); exit(1); }
    get_player();
    fcore_set_seq(R246_PM_SYNTH, (uintptr_t)&player, 1); fcore_set_seq(R246_PM_DRUM, (uintptr_t)&player, 1);
    block();
    return x;
}

/* write NAME.svg and NAME.png of the frame the screen draws now */
static void shot(const char *name)
{
    char p[256];
    capturing = 1; nrl = 0;
    frame();
    capturing = 0;
    if (!nrl) { fprintf(stderr, "shots: %s: nothing drawn\n", name); exit(1); }
    snprintf(p, sizeof p, "%s/%s.svg", outdir, name); write_svg(p);
    snprintf(p, sizeof p, "%s/%s.png", outdir, name); write_shot_png(p);
    printf("shots: %-26s %4d lines\n", name, nrl);
    nshots++;
}

/* ================= the demo bank ================= */
/* A01: synth 32 steps (C minor, key k sounds pitch 53 + k: C4 = key 7), drums 16 steps; B01 (16): a second pattern. */
static void synth(arr_mem_t *x, int pat, int step, int vel, int a, int b, int c)
{
    model_synth_add_note(&x->m, pat, step, a, vel, 1);
    if (b) model_synth_add_note(&x->m, pat, step, b, vel, 1);
    if (c) model_synth_add_note(&x->m, pat, step, c, vel, 1);
}
static void demo(arr_mem_t *x)
{
    static const struct { uint8_t step, vel, a, b, c, chance; } s[] = {
        { 0, 120, 60, 63, 67, 100 }, { 2, 70, 63, 0, 0, 100 },  { 4, 100, 58, 0, 0, 100 }, { 6, 55, 60, 0, 0, 100 },
        { 8, 110, 60, 63, 67, 100 }, { 10, 80, 65, 0, 0, 70 },  { 12, 100, 67, 0, 0, 100 }, { 13, 30, 63, 0, 0, 50 },
        { 14, 90, 58, 0, 0, 100 },   { 16, 115, 56, 60, 63, 100 }, { 18, 60, 63, 0, 0, 100 }, { 20, 100, 65, 0, 0, 100 },
        { 22, 45, 67, 0, 0, 80 },    { 24, 105, 58, 62, 65, 100 }, { 26, 75, 62, 0, 0, 100 }, { 28, 120, 55, 58, 62, 100 },
        { 30, 85, 60, 0, 0, 60 } };
    static const struct { uint8_t step, pad, vel, chance; } d[] = {
        { 0, 1, 120, 100 }, { 0, 8, 90, 100 }, { 2, 8, 50, 100 }, { 4, 3, 110, 100 }, { 4, 8, 90, 100 }, { 6, 8, 50, 100 },
        { 7, 1, 80, 70 },   { 8, 1, 120, 100 }, { 8, 8, 90, 100 }, { 10, 8, 50, 100 }, { 11, 1, 70, 100 }, { 12, 3, 115, 100 },
        { 12, 8, 90, 100 }, { 13, 5, 40, 50 },  { 14, 8, 50, 100 }, { 15, 3, 60, 100 } };
    size_t i;
    model_set_part_len(&x->m, 0, MODEL_PART_SYNTH, 32);
    model_set_part_len(&x->m, 0, MODEL_PART_DRUM, 16);
    for (i = 0; i < sizeof s / sizeof *s; i++) {
        synth(x, 0, s[i].step, s[i].vel, s[i].a, s[i].b, s[i].c);
        if (s[i].chance < 100) model_set_step_chance(&x->m, 0, MODEL_PART_SYNTH, s[i].step, s[i].chance);
    }
    for (i = 0; i < sizeof d / sizeof *d; i++) {
        model_drum_set_hit(&x->m, 0, d[i].step, d[i].pad, d[i].vel, 0);
        if (d[i].chance < 100) model_set_step_chance(&x->m, 0, MODEL_PART_DRUM, d[i].step, d[i].chance);
    }
    synth(x, 16, 0, 100, 53, 60, 65); synth(x, 16, 4, 90, 55, 62, 0); synth(x, 16, 8, 100, 57, 60, 64); synth(x, 16, 12, 80, 55, 59, 62);
    synth(x, 17, 0, 100, 60, 0, 0); synth(x, 1, 0, 100, 58, 0, 0);
    model_drum_set_hit(&x->m, 16, 0, 1, 110, 0); model_drum_set_hit(&x->m, 16, 8, 3, 110, 0);
}
static void song(arr_mem_t *x)
{
    static const uint8_t rows[][2] = { { 0, 4 }, { 16, 2 }, { 1, 1 }, { 0, 8 }, { 17, 2 }, { 16, 1 } };
    size_t i;
    for (i = 0; i < sizeof rows / sizeof *rows; i++) model_song_add(&x->m, rows[i][0], rows[i][1]);
}
static void play_until(arr_mem_t *x, int part, int step)  /* run until the playhead of the part is on `step` */
{
    int i;
    for (i = 0; i < 20000 && engine_part_step(&x->eng, part) != step; i++) block();
}

/* ================= the states ================= */
int main(int argc, char **argv)
{
    arr_mem_t *x;
    if (argc > 1) outdir = argv[1];

    /* PATTERN, synth: the chord step selected (focus ALL), then one note focused */
    x = boot(); demo(x);
    shot("pattern-synth");
    goto_step(MODEL_PART_SYNTH, 10);
    shot("pattern-synth-chance");                          /* step 11: F4, velocity 80, chance 70 % */
    goto_step(MODEL_PART_SYNTH, 0); push(K_WHITE, 0); push(K_WHITE, 0);
    shot("pattern-synth-focus");                           /* the second note of the chord has the focus (blue) */
    push(K_WHITE, 0);
    turn(K_BLUE, 1, 1);
    shot("pattern-page2");                                 /* Shift + blue: the next page, step 17 of 32 */
    goto_step(MODEL_PART_SYNTH, 0);
    shift(1);
    shot("pattern-shift-page");                            /* the Shift page: PAGE BANK PATTERN MODE */
    shift(0);

    /* playing, a queued pattern, record modes */
    push(K_RED, 0); play_until(x, MODEL_PART_SYNTH, 6);
    shot("pattern-playing");                               /* the playhead bar under step 7 */
    shift(1); turn(K_GREEN, 1, 1); blocks_n(20);
    shot("pattern-select-queued");                         /* playing A01, B01 selected (shown as A01 > B01), Shift page */
    shift(0);
    push(K_RED, 0); select_key(16); select_key(0);
    goto_step(MODEL_PART_SYNTH, 0);
    push(K_GREEN, 0);
    shot("pattern-step-rec");                              /* record STEP */
    push(K_GREEN, 0); push(K_RED, 0); play_until(x, MODEL_PART_SYNTH, 12);
    shot("pattern-live-rec");                              /* record LIVE while playing */
    push(K_RED, 0); push(K_GREEN, 0);

    /* held keys, record OFF (docs/controls.md revision 2) */
    goto_step(MODEL_PART_SYNTH, 0);
    kbd(7, 1);                                             /* C4 held: only the steps with a C4 are lit */
    shot("pattern-held-filter");
    kbd(7, 0);
    kbd(10, 1); turn(K_GREEN, -25, 0);                     /* Eb4 held + green turn: only that note's velocity, 120 -> 95 */
    shot("pattern-held-velocity");
    kbd(10, 0);
    goto_step(MODEL_PART_SYNTH, 2); kbd(14, 1);            /* G4 held, step 3 has no G4: the dim KEY */
    shot("pattern-held-absent");
    kbd(14, 0);

    /* drums */
    set_mode(R246_PM_DRUM);
    shot("drums-pattern");
    goto_step(MODEL_PART_DRUM, 4); push(K_WHITE, 0);
    shot("drums-focus");                                   /* step 5 (kick, hat): the focused pad blue, velocity and pitch */
    kbd(8, 1);
    shot("drums-held-pad");                                /* pad 9 held: the steps that hit it */
    kbd(8, 0);
    push(K_RED, 0); play_until(x, MODEL_PART_DRUM, 9);
    shot("drums-playing");
    push(K_RED, 0);
    set_mode(R246_PM_SYNTH);

    /* SONG */
    x = boot(); demo(x);
    push(K_RED, 1);
    shot("song-empty");                                    /* no rows: the + ADD line */
    song(x);
    turn(K_BLUE, 3, 0); push(K_BLUE, 0);                   /* row 4 is the start row */
    turn(K_BLUE, -1, 0); push(K_WHITE, 0);                 /* row 3 selected, loop on */
    shot("song-rows");
    turn(K_RED, 1, 1);                                     /* Shift + red turn: play mode SONG */
    push(K_RED, 0); blocks_n(300);
    shot("song-playing");
    push(K_RED, 1);
    shot("pattern-song-playing");                          /* PATTERN while a song plays: the ROW / REPEAT line */
    push(K_RED, 0);

    /* SETTINGS */
    x = boot(); demo(x);
    push(K_WHITE, 1);
    turn(K_WHITE, 1, 0); turn(K_RED, 10, 0); turn(K_GREEN, 1, 0);
    shot("settings");                                      /* lengths and resolutions, MIDI channels */
    set_mode(R246_PM_DRUM);
    shot("settings-drums");                                /* the drum part highlighted */

    /* the paste / clear dialog */
    x = boot(); demo(x);
    key_tap(KEY_LIFT);
    select_key(17); key_tap(KEY_DROP);
    shot("dialog-paste");
    push(K_BLUE, 0); key_tap(KEY_SCISSORS);
    shot("dialog-clear");

    /* SEQ off (the core draws its OFF text over this; it is not in the image) */
    x = boot(); demo(x);
    push(K_RED, 0); play_until(x, MODEL_PART_SYNTH, 6);
    fcore_set_seq(R246_PM_SYNTH, (uintptr_t)&player, 0); p_release(0); blocks_n(SEQ_OFF_BLOCKS);   /* (debounce) */
    shot("seq-off");                                       /* everything in one dim grey, stopped */
    fcore_set_seq(R246_PM_SYNTH, (uintptr_t)&player, 1); block();

    printf("shots: %d images in %s\n", nshots, outdir);
    free(rl);
    return 0;
}
