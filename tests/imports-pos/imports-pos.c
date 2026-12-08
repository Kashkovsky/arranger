/* Positive test for scripts/check-imports.py: a minimal synth (the template's shape) that calls one real core export
 * (op1_toast), so the packed .knl has exactly one import and `make check-imports-pos` expects "1 imports, 0 unknown". */
#include "op1_plugin.h"
#include "op1_feature.h"

static void pos_note_on(void *self, const int16_t *params) { (void)self; (void)params; op1_toast("x"); }

static void pos_render(void *self, int16_t *out, const int16_t *params)
{
    (void)self; (void)params;
    for (int n = 0; n < OP1_BLOCK; n++) out[n] = 0;
}

const op1_engine_t ENGINE_imports_pos = { pos_note_on, pos_render, 0, { OP1_PRESS_NONE, OP1_PRESS_NONE, OP1_PRESS_NONE, OP1_PRESS_NONE } };
