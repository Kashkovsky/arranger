/* Host (OP1_HOST) stand-in for the firmware addresses behind op1_plugin.h, op1_feature*.h and op1_synth.h.
 * op1_plugin.h includes it as "harness/op1_host.h" (build with -Itests); the SDK bundle does not ship it.
 * This header declares the mock state and defines the macros that map firmware addresses and calls to it. Each host
 * test binary defines the state once (tests/host/test_util.h does it, unless the test defines TEST_NO_MOCKS first).
 * The names follow the SDK's own host tests (juni_test.c, moai/test/mm_ui.c). Not a model of the firmware: a test
 * fills the arrays and reads them back.
 * Beat clock: op1_plugin.h defines host_beat() as a static inline with a function-local static, so every translation
 * unit has its OWN clock. Code under test that lives in another .c file must take an op1_beat_t (or the values) as a
 * parameter instead of calling op1_beat_clock() itself.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef OP1_HOST_H
#define OP1_HOST_H
#include <stddef.h>
#include <stdint.h>

/* voice data: the render reads these where the firmware has fixed addresses */
extern int16_t host_sine[8192];               /* OP1_SINE_TABLE */
extern int32_t host_pitch_inc[128];           /* OP1_PITCH_INC (per sample of the block) */
extern int16_t host_voice_env[128];           /* OP1_VOICE_ENV (stock envelope of the voice being rendered) */
extern uint8_t host_voice_mem[6 * 0x24];      /* six voice objects, OP1_VOICE(i) */
extern int16_t host_voice_vel[6];             /* note velocity << 8 per voice */

/* knobs, slots, samples, FX */
extern int16_t host_knobs[8][8];              /* op1_synth_knobs(slot) */
extern int host_slot;                         /* op1_current_slot(), OP1_SCREEN_SLOT */
extern const uint8_t *host_sample_buffer[8];  /* op1_sample_buffer(slot) */
extern int16_t host_fx_knobs[3][8];           /* op1_fx_knobs(pos) */
extern int16_t host_fx_meter[3];              /* op1_fx_meter(pos) */
extern void *host_fx_scratch[3];              /* op1_fx_scratch(pos) */

/* screen calls (GUI thread); the mocks do nothing */
void *host_raster(void);
void host_raster_line(void *r, const void *p0, const void *p1, int32_t w_q10, const uint8_t *rgba);
void host_screen_draw(void *scr, int dt);
void *host_find_node(void *scr, const char *id);
void host_node_set_transform(void *node, const int32_t *m9);
void host_node_set_visible(void *node, int on);
uint8_t *host_node_rgba(void *scr, const char *id);

/* the beat clock (op1_beat_t, host_beat) is defined by op1_plugin.h itself: one clock per translation unit */

#define OP1_VOICE_BASE   ((uintptr_t)host_voice_mem)
#define OP1_VOICE_VEL    ((const volatile int16_t *)host_voice_vel)
#define OP1_VOICE_ENV    ((const int16_t *)host_voice_env)
#define OP1_PITCH_INC    ((const int32_t *)host_pitch_inc)
#define OP1_SINE_TABLE   ((const int16_t *)host_sine)

#define op1_find_node(scr, id)               host_find_node((scr), (id))
#define op1_node_set_transform(node, m9)     host_node_set_transform((node), (m9))
#define op1_node_set_visible(node, on)       host_node_set_visible((node), (on))
#define op1_node_line_rgba(scr, id)          host_node_rgba((scr), (id))
#define op1_node_fill_rgba(scr, id)          host_node_rgba((scr), (id))
#define op1_screen_draw(scr, dt)             host_screen_draw((scr), (dt))
#define op1_raster()                         host_raster()
#define op1_raster_line(r, p0, p1, w, rgba)  host_raster_line((r), (p0), (p1), (w), (rgba))
#define OP1_SCREEN_SLOT                      host_slot

#define op1_synth_knobs(slot)                ((const int16_t *)host_knobs[(slot) & 7])
#define op1_current_slot()                   host_slot
#define op1_sample_buffer(slot)              host_sample_buffer[(slot) & 7]
#define op1_sample_data(sb)                  ((const int16_t *)(sb))
#define op1_sample_peaks(sb)                 ((const int16_t *)(sb))
#define op1_fx_knobs(pos)                    ((const int16_t *)host_fx_knobs[(pos) % 3])
#define op1_fx_meter(pos)                    (&host_fx_meter[(pos) % 3])
#define op1_fx_scratch(pos)                  host_fx_scratch[(pos) % 3]
#endif
