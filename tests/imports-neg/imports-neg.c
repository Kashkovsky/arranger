/* Negative test for scripts/check-imports.py: a minimal synth (the template's shape) that calls a function the core
 * does not export, so the packed .knl imports an unknown symbol. `make check-imports-neg` expects the check to fail. */
#include "op1_plugin.h"

extern int op1_does_not_exist(int x);        /* not in kn_exports.c */

static void neg_note_on(void *self, const int16_t *params) { (void)self; (void)params; }

static void neg_render(void *self, int16_t *out, const int16_t *params)
{
    (void)self; (void)params;
    for (int n = 0; n < OP1_BLOCK; n++)
        out[n] = op1_sat16(op1_does_not_exist(n));
}

const op1_engine_t ENGINE_imports_neg = { neg_note_on, neg_render, 0, { OP1_PRESS_NONE, OP1_PRESS_NONE, OP1_PRESS_NONE, OP1_PRESS_NONE } };
