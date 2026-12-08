/* The OP-1 glue on the host, shared by tests/host/test_glue.c and tests/tools/shots.c: the harness mocks, the core
 * service fakes, arranger/arranger.c itself (with screen.c) and the simulated core around it. OP-1 note calls and R246
 * words come from fake_core.c, files from fake_files.c. #include it once, from the program's one .c file.
 * The includer defines glue_host_line(): every line the screen draws (sq_line -> host_raster_line) goes there.
 * The core's key path is modelled as kennel/kn_core.c + dispatcher.c + kennel/kn_seq.c route it: every feature's
 * input() first, then on the sequencer screen the type's key() (no press callback: pushes come there too), then the
 * stock code (the player's key_down and the note pipeline for keyboard keys).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef GLUE_HOST_H
#define GLUE_HOST_H
#define TEST_NO_MOCKS
#include "test_util.h"
#include "fake_core.h"
#include "fake_files.h"
#pragma GCC diagnostic ignored "-Wunknown-pragmas"   /* seq/seq_text.h: GCC optimize pragmas */

/* ---- harness mocks (as test_util.h, except the raster: its lines go to glue_host_line) ---- */
int16_t host_sine[8192]; int32_t host_pitch_inc[128]; int16_t host_voice_env[128];
uint8_t host_voice_mem[6 * 0x24] __attribute__((aligned(4))); int16_t host_voice_vel[6];
int16_t host_knobs[8][8]; int host_slot; const uint8_t *host_sample_buffer[8];
int16_t host_fx_knobs[3][8]; int16_t host_fx_meter[3]; void *host_fx_scratch[3];
volatile uint8_t op1_fx_page[3][4]; volatile uint8_t op1_eng_page[4];
void *host_raster(void) { return (void *)1; }
void host_raster_line(void *r, const void *p0, const void *p1, int32_t w, const uint8_t *c);
void host_screen_draw(void *s, int dt) { (void)s; (void)dt; }
void *host_find_node(void *s, const char *id) { (void)s; (void)id; return 0; }
void host_node_set_transform(void *n, const int32_t *m) { (void)n; (void)m; }
void host_node_set_visible(void *n, int on) { (void)n; (void)on; }
uint8_t *host_node_rgba(void *s, const char *id) { static uint8_t rgba[4]; (void)s; (void)id; return rgba; }

/* ---- core service fakes ---- */
static char last_toast[64];
static int ntoasts, transport, note_src;
void op1_toast(const char *t) { snprintf(last_toast, sizeof last_toast, "%s", t); ntoasts++; }
int op1_file_open(const char *p, int flags) { const store_files_t *l = fake_layer(); return l->open(l->ctx, p, (flags & 3) ? STORE_OPEN_WRITE_NEW : STORE_OPEN_READ); }
int op1_file_read(int fd, void *d, int n) { const store_files_t *l = fake_layer(); return l->read(l->ctx, fd, d, n); }
int op1_file_write(int fd, const void *s, int n) { const store_files_t *l = fake_layer(); return l->write(l->ctx, fd, s, n); }
int32_t op1_file_seek(int fd, int32_t o, int w) { const store_files_t *l = fake_layer(); return l->seek(l->ctx, fd, o, w); }
int op1_file_close(int fd) { const store_files_t *l = fake_layer(); return l->close(l->ctx, fd); }
int op1_file_unlink(const char *p) { const store_files_t *l = fake_layer(); return l->unlink(l->ctx, p); }
int op1_file_mkdir(const char *p) { const store_files_t *l = fake_layer(); return l->mkdir(l->ctx, p); }
int op1_tape_transport(void) { return transport; }
int op1_note_source(void) { return note_src; }
void op1_note_on(int next, const op1_note *n) { (void)next; (void)n; }
void op1_note_off(int next, const op1_note *n) { (void)next; (void)n; }

#include "arranger.c"

/* the hook: the includer's line sink (points in Q10 px) */
static void glue_host_line(const op1_pt *a, const op1_pt *b, int32_t w, const uint8_t *c);
void host_raster_line(void *r, const void *p0, const void *p1, int32_t w, const uint8_t *c)
{
    (void)r;
    glue_host_line(p0, p1, w, c);
}

/* ---- the simulated core ---- */
#define KEY_LEFT  0x24                     /* octave down / up: the core takes them on the SEQ screen (kn_seq.c:226) */
#define KEY_RIGHT 0x25
static op1_beat_t beat;
static int32_t screen_id = SCREEN_SEQ;    /* the core's current screen */
static uint8_t shift_byte;

static void frame(void) { if (screen_id == SCREEN_SEQ) { scr_update(0, 16); overlay((void *)1, SCREEN_SEQ); } }
static void sim_block(void)               /* one audio block: the feature tick, then the beat clock moves on */
{
    tick(&beat);
    fcore_time++;
    beat.next -= beat.step;
    while (beat.next < 0) beat.next += beat.len;
}
static int mode(void) { return r246_host_mode_word; }
static int keycode(int k) { int c; for (c = 0; c < 0x36; c++) if (key_index(c) == k) return c; return -1; }

/* one key event through the core: 1 when the arranger consumed it (input() or key()) */
static int core_key(int code, int pressed)
{
    op1_input in;
    int k = key_index(code);
    if (code == KEY_SHIFT) shift_byte = (uint8_t)pressed;
    memset(&in, 0, sizeof in);
    in.type = OP1_IN_KEY; in.code = (uint8_t)code; in.pressed = (uint8_t)pressed; in.shift = shift_byte;
    in.mode = (int16_t)mode(); in.screen = screen_id;
    if (input(&in)) return 1;
    if (screen_id == SCREEN_SEQ && code != KEY_LEFT && code != KEY_RIGHT && seq_key(mode(), code, pressed, shift_byte))
        return 1;
    if (k >= 0 && pressed) {                                  /* the stock code: the player, then the note pipeline */
        if (r246_seq_on(mode())) p_key_down(0, k);          /* R246 calls the player only with SEQ on (r246.h) */
        if (mode() == R246_PM_SYNTH) { op1_note n = { 53 + k, 127, 1, { 0 }, 0 }; note_src = OP1_SRC_KEYS; stage_on(&n, 1); note_src = 0; }
    } else if (k >= 0 && mode() == R246_PM_SYNTH) {
        op1_note n = { 53 + k, 0, 1, { 0 }, 0 }; note_src = OP1_SRC_KEYS; stage_off(&n, 1); note_src = 0;
    }
    return 0;
}

/* a fresh glue: a new declared buffer, empty flash, a settled core in synth mode, the tape stopped, our screen; the
 * main loop has loaded the (empty) project. The caller runs the first block (the audio thread's set-up). */
static arr_mem_t *sim_boot(void)
{
    static void *buf;
    free(buf);
    buf = calloc(1, ARR_BUF_BYTES);
    arranger_buf.ptr = buf; arranger_buf.size = ARR_BUF_BYTES;
    glue_reset();
    shift_byte = 0;
    fake_reset(); fcore_reset(R246_PM_SYNTH);
    transport = OP1_TAPE_STOPPED; ntoasts = 0; last_toast[0] = 0;
    memset(&beat, 0, sizeof beat);
    beat.len = 22050 << 14; beat.next = 7777; beat.step = 0; beat.follows_tape = 1;   /* tape stopped */
    screen_id = SCREEN_SEQ;
    event(OP1_EV_SERVICE, 0);
    return (arr_mem_t *)buf;
}
#endif
