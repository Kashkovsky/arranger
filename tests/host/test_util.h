/* Tiny host-test helpers: CHECK / CHECK_EQ count failures, TEST_DONE() returns the exit code.
 * Also defines the OP1_HOST mock state declared in tests/harness/op1_host.h (once per test binary; define
 * TEST_NO_MOCKS before including this to supply your own). */
#ifndef TEST_UTIL_H
#define TEST_UTIL_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int test_failures, test_checks;

#define CHECK(cond) do { \
    test_checks++; \
    if (!(cond)) { test_failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)
#define CHECK_EQ(a, b) do { \
    long long test_a = (long long)(a), test_b = (long long)(b); \
    test_checks++; \
    if (test_a != test_b) { test_failures++; \
        fprintf(stderr, "FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, test_a, test_b); } \
} while (0)
/* A test that forgets `return TEST_DONE();` still fails: the exit handler forces status 1 when a check failed. */
static void test_exit_check(void) { if (test_failures) { fflush(NULL); _exit(1); } }
__attribute__((constructor)) static void test_register_exit(void) { atexit(test_exit_check); }
#define TEST_DONE() (printf("%s: %d checks, %d failed\n", __FILE__, test_checks, test_failures), test_failures ? 1 : 0)

#if defined(OP1_HOST) && !defined(TEST_NO_MOCKS)
int16_t host_sine[8192]; int32_t host_pitch_inc[128]; int16_t host_voice_env[128];
uint8_t host_voice_mem[6 * 0x24] __attribute__((aligned(4))); int16_t host_voice_vel[6];
int16_t host_knobs[8][8]; int host_slot; const uint8_t *host_sample_buffer[8];
int16_t host_fx_knobs[3][8]; int16_t host_fx_meter[3]; void *host_fx_scratch[3];
volatile uint8_t op1_fx_page[3][4]; volatile uint8_t op1_eng_page[4];
void *host_raster(void) { return 0; }
void host_raster_line(void *r, const void *p0, const void *p1, int32_t w, const uint8_t *c)
{ (void)r; (void)p0; (void)p1; (void)w; (void)c; }
void host_screen_draw(void *s, int dt) { (void)s; (void)dt; }
void *host_find_node(void *s, const char *id) { (void)s; (void)id; return 0; }
void host_node_set_transform(void *n, const int32_t *m) { (void)n; (void)m; }
void host_node_set_visible(void *n, int on) { (void)n; (void)on; }
uint8_t *host_node_rgba(void *s, const char *id) { static uint8_t rgba[4]; (void)s; (void)id; return rgba; }
#endif
#endif
