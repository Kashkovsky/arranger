/* The arranger's screens and controls, exactly as docs/controls.md (approved 2026-12-07): PATTERN, SONG, SETTINGS and
 * the paste / clear confirm dialog. #included by arranger.c (one translation unit): it uses the glue's state (mem,
 * glue_start / glue_stop, edited, toast, shown, shift_held, the KEY_* codes). Not compiled on its own.
 *
 * Threads. ui_* handlers run on the audio thread (arranger.c applies the posted key, push and turn events at the start
 * of a block), so the UI state, the project, the engine and the recorder have one writer. ui_draw runs on the Gfx
 * thread (the feature overlay) and only reads; it clamps every value it uses as an index.
 *
 * Drawing. The stroke font of seq/seq_text.h (core exports sq_text / sq_line) has uppercase letters, digits and
 * # / + - % . : only, so '>', '*' and '?' are drawn as lines. Lines stay short (at most 16 px each) because R246's line
 * rasterizer keeps a buffer as wide as the widest line drawn (plugins/hold/hold.c). Everything is inside the OLED-safe
 * band y 14..138. Toasts are lowercase: the toast font draws uppercase letters as instrument icons.
 * Brightness is an RGB grey at alpha 255, as the stock screens draw their dim and bright lines (plugins/composer,
 * plugins/trail: {48,56,54} .. {232,232,232}). With SEQ off (arranger.c SEQ OFF) every element is drawn in c_off, one
 * grey below c_dim, and nothing is drawn in the band y R246_OFF_BAND_Y0..Y1 (r246.h), where the core draws its OFF
 * text: our overlay runs after the core's drawing, so any line there would cross its letters (hardware, 2026-12-08).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */

enum { SCR_PATTERN = 0, SCR_SONG = 1, SCR_SETTINGS = 2 };
enum { DLG_NONE = 0, DLG_PASTE = 1, DLG_CLEAR = 2 };
enum { REC_OFF = 0, REC_STEP = 1, REC_LIVE = 2 };
enum { K_BLUE = 0, K_GREEN = 1, K_WHITE = 2, K_RED = 3 };
#define FOCUS_ALL  0xFF            /* synth: every note of the step; else the note slot 0..3 */
#define FOCUS_NONE 0xFF            /* drums: no pad; else the pad 0..23 */
#define DETENT     1024            /* encoder delta of one detent (op1_feature.h) */
#define PAGE       16              /* steps on a page */
#define BANK       MODEL_PATTERNS_PER_BANK

typedef struct {
    uint8_t screen, dialog, dlg_pat, rec;
    uint8_t cursor[MODEL_PARTS];   /* selected step of each part, 0..63 */
    uint8_t focus[MODEL_PARTS];
    uint8_t row;                   /* SONG: selected row, 0..count (count = "+ ADD") */
    uint8_t has_clip, clip_pat;
    int32_t acc[4];                /* encoder turns below one detent */
} ui_t;
static ui_t ui;

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void ui_init(void)          /* S1: PATTERN, A01 (engine_init), step 1, page 1 */
{
    model_bytes_clear(&ui, sizeof ui);
    ui.focus[MODEL_PART_SYNTH] = FOCUS_ALL;
    ui.focus[MODEL_PART_DRUM] = FOCUS_NONE;
}

static char *pat_name(char *p, int id, int lower)      /* "A01" (toasts: "a01") */
{
    id = clampi(id, 0, MODEL_PATTERNS - 1);
    *p++ = (char)((lower ? 'a' : 'A') + id / BANK);
    return sq_num(p, (uint32_t)(id % BANK + 1), 2);
}

/* whole detents of a turn; a turn below one detent does nothing (docs/controls.md) */
static int detents(int knob, int delta)
{
    int d;
    ui.acc[knob & 3] += delta;
    d = ui.acc[knob & 3] / DETENT;
    ui.acc[knob & 3] -= d * DETENT;
    return d;
}

static int edit_pat(const arr_mem_t *x) { return clampi(engine_edit_pattern(&x->eng), 0, MODEL_PATTERNS - 1); }
static int part_len(const arr_mem_t *x, int part)
{
    int n = model_part_len(&x->m, edit_pat(x), part);
    return n < 1 || n > MODEL_MAX_STEPS ? MODEL_DEFAULT_STEPS : n;
}

/* both cursors inside their parts (after a pattern change, paste, clear or length change); the step recorder follows
 * the selected step of the current mode's part */
static void sync_step_rec(arr_mem_t *x)
{
    int part = mode_part(r246_mode_word()), p;
    for (p = 0; p < MODEL_PARTS; p++) ui.cursor[p] = (uint8_t)clampi(ui.cursor[p], 0, part_len(x, p) - 1);
    if (ui.rec == REC_STEP) record_step_select(&x->rec, edit_pat(x), part, ui.cursor[part]);
}

static void set_cursor(arr_mem_t *x, int part, int step)
{
    ui.cursor[part] = (uint8_t)clampi(step, 0, part_len(x, part) - 1);
    sync_step_rec(x);
}

static void select_pattern(arr_mem_t *x, int pat)      /* R7, R20: engine_select_pattern queues or switches */
{
    if (engine_select_pattern(&x->eng, clampi(pat, 0, MODEL_PATTERNS - 1)) == ENGINE_OK) sync_step_rec(x);
}

static void ui_mode_changed(arr_mem_t *x)              /* R18: the screen follows; a mode switch closes the dialog */
{
    ui.dialog = DLG_NONE;
    sync_step_rec(x);
}

static void ui_left(arr_mem_t *x) { (void)x; ui.dialog = DLG_NONE; }   /* leaving the screen closes the dialog (no) */

/* red push: start / stop on every screen; an empty song does not start and opens SONG (S30) */
static void start_stop(arr_mem_t *x)
{
    if (engine_playing(&x->eng)) glue_stop(x);
    else if (glue_start(x, 0) < 0) { ui.screen = SCR_SONG; ui.row = 0; }
}

static void play_mode(arr_mem_t *x, int d)             /* right = SONG, left = PATTERN; used by the next start (Q9) */
{
    if (d) engine_set_mode(&x->eng, d > 0 ? ENGINE_MODE_SONG : ENGINE_MODE_PATTERN);
}

/* ---- PATTERN edits ---- */
static void step_vel_len(arr_mem_t *x, int part, int d, int what)   /* what: 0 velocity, 1 synth length / drum offset */
{
    int pat = edit_pat(x), st = ui.cursor[part], i;
    if (part == MODEL_PART_SYNTH) {
        model_synth_step_t s;
        if (model_synth_get(&x->m, pat, st, &s) != MODEL_OK || !s.count) return;
        for (i = 0; i < s.count; i++) {
            if (ui.focus[part] != FOCUS_ALL && ui.focus[part] != i) continue;
            if (what) s.note[i].len = (uint8_t)clampi(s.note[i].len + d, 1, MODEL_MAX_NOTE_LEN);
            else s.note[i].vel = (uint8_t)clampi(s.note[i].vel + d, 1, 127);
        }
        if (model_synth_put(&x->m, pat, st, &s) == MODEL_OK) edited();
    } else {
        model_drum_step_t s;
        int pad = ui.focus[part];
        if (pad >= MODEL_PADS || model_drum_get(&x->m, pat, st, &s) != MODEL_OK || !s.vel[pad]) return;
        if (what) model_drum_set_hit(&x->m, pat, st, pad, s.vel[pad], clampi(s.offset[pad] + d, MODEL_OFFSET_MIN, MODEL_OFFSET_MAX));
        else model_drum_set_hit(&x->m, pat, st, pad, clampi(s.vel[pad] + d, 1, 127), s.offset[pad]);
        edited();
    }
}

static void step_chance(arr_mem_t *x, int part, int d)    /* 100, 95 .. 5, then 1 (5 % a detent) */
{
    int pat = edit_pat(x), c = model_step_chance(&x->m, pat, part, ui.cursor[part]), i;
    if (c < 0) return;
    i = c < 5 ? 0 : c / 5;
    i = clampi(i + d, 0, 20);
    if (model_set_step_chance(&x->m, pat, part, ui.cursor[part], i ? i * 5 : 1) == MODEL_OK) edited();
}

static int next_hit(const arr_mem_t *x, int from)         /* the next pad with a hit after `from`, or FOCUS_NONE */
{
    model_drum_step_t s;
    int i;
    if (model_drum_get(&x->m, edit_pat(x), ui.cursor[MODEL_PART_DRUM], &s) != MODEL_OK) return FOCUS_NONE;
    for (i = 1; i <= MODEL_PADS; i++) {
        int p = (from >= MODEL_PADS ? i - 1 : from + i) % MODEL_PADS;
        if (s.vel[p]) return p;
    }
    return FOCUS_NONE;
}

static void focus_next(arr_mem_t *x, int part)
{
    if (part == MODEL_PART_SYNTH) {
        model_synth_step_t s;
        int f = ui.focus[part];
        if (model_synth_get(&x->m, edit_pat(x), ui.cursor[part], &s) != MODEL_OK) return;
        f = f == FOCUS_ALL ? 0 : f + 1;
        ui.focus[part] = (uint8_t)(f >= s.count ? FOCUS_ALL : f);
    } else {
        ui.focus[part] = (uint8_t)next_hit(x, ui.focus[part]);
    }
}

static void remove_focused(arr_mem_t *x, int part)
{
    int pat = edit_pat(x), st = ui.cursor[part];
    if (part == MODEL_PART_SYNTH) {
        model_synth_step_t s;
        if (ui.focus[part] == FOCUS_ALL || model_synth_get(&x->m, pat, st, &s) != MODEL_OK || ui.focus[part] >= s.count)
            return;
        if (model_synth_remove_note(&x->m, pat, st, s.note[ui.focus[part]].pitch) == MODEL_OK) edited();
        ui.focus[part] = FOCUS_ALL;
    } else {
        int pad = ui.focus[part];
        if (pad >= MODEL_PADS) return;
        if (model_drum_clear_hit(&x->m, pat, st, pad) == MODEL_OK) edited();
        ui.focus[part] = (uint8_t)next_hit(x, pad);
    }
}

static void pattern_press(arr_mem_t *x, int knob, int shift, int part)
{
    if (shift) {
        if (knob == K_BLUE) remove_focused(x, part);
        else if (knob == K_WHITE) ui.screen = SCR_SETTINGS;
        else if (knob == K_RED) { ui.screen = SCR_SONG; ui.row = 0; }
        return;                                             /* Shift + green push: reserved */
    }
    if (knob == K_BLUE) {
        if (model_step_clear(&x->m, edit_pat(x), part, ui.cursor[part]) == MODEL_OK) edited();
        ui.focus[part] = part == MODEL_PART_SYNTH ? FOCUS_ALL : FOCUS_NONE;
    } else if (knob == K_GREEN) {
        ui.rec = (uint8_t)(ui.rec == REC_LIVE ? REC_OFF : ui.rec + 1);    /* OFF > STEP > LIVE > OFF */
        sync_step_rec(x);
    } else if (knob == K_WHITE) {
        focus_next(x, part);
    } else {
        start_stop(x);
    }
}

/* ---- held keys (docs/controls.md revision 2). ONE rule for the held-note edit, the info line and the filter: of the
 * held notes (arranger.c held_snapshot: most recently pressed first), the first one that is in the step. ---- */
#define HELD_NONE   (-2)           /* no key held */
#define HELD_ABSENT (-1)           /* keys held, but none of their notes is in the step */
static int held_edit_on(const ui_t *u) { return u->rec != REC_LIVE; }     /* hold + turn edits one note: OFF, STEP */
static int held_filter_on(const ui_t *u) { return u->rec == REC_OFF; }    /* the hold-a-note filter: OFF only */
static int held_any(const uint8_t held[HELD_SNAP]) { return held[0] != NO_PITCH; }

/* the velocity of `note` (synth pitch or drum pad) in the step, 0 when it is not there */
static int step_note_vel(const arr_mem_t *x, int part, int step, int note)
{
    int i;
    if (part == MODEL_PART_SYNTH) {
        model_synth_step_t s;
        if (model_synth_get(&x->m, edit_pat(x), step, &s) != MODEL_OK) return 0;
        for (i = 0; i < s.count && i < MODEL_NOTES; i++) if (s.note[i].pitch == note) return s.note[i].vel;
        return 0;
    } else {
        model_drum_step_t s;
        if (note < 0 || note >= MODEL_PADS || model_drum_get(&x->m, edit_pat(x), step, &s) != MODEL_OK) return 0;
        return s.vel[note];
    }
}

/* the held note that counts for this step: a note, HELD_ABSENT or HELD_NONE */
static int held_pick(const arr_mem_t *x, int part, int step, const uint8_t held[HELD_SNAP])
{
    int i;
    if (!held_any(held)) return HELD_NONE;
    for (i = 0; i < HELD_SNAP && held[i] != NO_PITCH; i++) if (step_note_vel(x, part, step, held[i])) return held[i];
    return HELD_ABSENT;
}

/* the focus value of a note in the step: synth its note slot, drums the pad */
static int focus_of(const arr_mem_t *x, int part, int step, int note)
{
    model_synth_step_t s;
    int i;
    if (part == MODEL_PART_DRUM) return note;
    if (model_synth_get(&x->m, edit_pat(x), step, &s) == MODEL_OK)
        for (i = 0; i < s.count && i < MODEL_NOTES; i++) if (s.note[i].pitch == note) return i;
    return FOCUS_ALL;
}

/* hold a keyboard key + green / white / red turn: edit only that note (synth: the stored pitch) or that pad's hit in the
 * step at the cursor. Chance is per step in the model, so red edits the step's chance. */
static void pattern_turn(arr_mem_t *x, int knob, int d, int shift, int part, const uint8_t held[HELD_SNAP])
{
    int ep = edit_pat(x);
    if (!shift && knob != K_BLUE && held_edit_on(&ui)) {
        int n = held_pick(x, part, ui.cursor[part], held);
        if (n == HELD_ABSENT) { toast("note not in step"); return; }
        if (n >= 0) {
            ui.focus[part] = (uint8_t)focus_of(x, part, ui.cursor[part], n);   /* the info line shows it */
            if (knob == K_RED) step_chance(x, part, d);
            else step_vel_len(x, part, d, knob == K_WHITE);
            return;
        }
    }
    if (shift) {
        if (knob == K_BLUE) set_cursor(x, part, ui.cursor[part] + PAGE * d);                    /* page */
        else if (knob == K_GREEN) select_pattern(x, clampi(ep / BANK + d, 0, MODEL_BANKS - 1) * BANK + ep % BANK);
        else if (knob == K_WHITE) select_pattern(x, ep / BANK * BANK + clampi(ep % BANK + d, 0, BANK - 1));
        else play_mode(x, d);
        return;
    }
    if (knob == K_BLUE) {
        set_cursor(x, part, ui.cursor[part] + d);
        ui.focus[part] = part == MODEL_PART_SYNTH ? FOCUS_ALL : (uint8_t)next_hit(x, FOCUS_NONE);
    } else if (knob == K_GREEN) {
        step_vel_len(x, part, d, 0);
    } else if (knob == K_WHITE) {
        step_vel_len(x, part, d, 1);
    } else {
        step_chance(x, part, d);
    }
}

/* ---- SONG ---- */
static void song_press(arr_mem_t *x, int knob, int shift)
{
    int n = model_song_count(&x->m), row = clampi(ui.row, 0, n);
    if (shift) {
        if (knob == K_WHITE) ui.screen = SCR_SETTINGS;
        else if (knob == K_RED) ui.screen = SCR_PATTERN;
        return;
    }
    if (knob == K_BLUE) {
        if (row < n) engine_set_start_row(&x->eng, row);                     /* R10 */
    } else if (knob == K_GREEN) {
        if (row < n) { select_pattern(x, model_song_pattern(&x->m, row)); ui.screen = SCR_PATTERN; }
    } else if (knob == K_WHITE) {
        model_song_set_loop(&x->m, !model_song_loop(&x->m));
        edited();
    } else {
        start_stop(x);
    }
}

static void song_turn(arr_mem_t *x, int knob, int d, int shift)
{
    int n = model_song_count(&x->m), row = clampi(ui.row, 0, n);
    if (knob == K_BLUE) {
        if (!shift) { ui.row = (uint8_t)clampi(row + d, 0, n); return; }
        if (row < n) {                                                       /* move the row; it stays selected */
            int to = clampi(row + d, 0, n - 1);
            if (to != row && engine_song_move(&x->eng, row, to) == ENGINE_OK) { ui.row = (uint8_t)to; edited(); }
        }
    } else if (knob == K_GREEN) {
        if (row < n) {
            int p = clampi(model_song_pattern(&x->m, row) + (shift ? BANK * d : d), 0, MODEL_PATTERNS - 1);
            if (model_song_set_row(&x->m, row, p, model_song_repeats(&x->m, row)) == MODEL_OK) edited();
        }
    } else if (knob == K_WHITE) {
        if (row < n && !shift) {
            int r = clampi(model_song_repeats(&x->m, row) + d, 1, MODEL_MAX_REPEATS);
            if (model_song_set_row(&x->m, row, model_song_pattern(&x->m, row), r) == MODEL_OK) edited();
        }
    } else if (shift) {
        play_mode(x, d);
    }
}

static void song_tool(arr_mem_t *x, int code)
{
    int n = model_song_count(&x->m), row = clampi(ui.row, 0, n);
    if (code == KEY_LIFT) {                                                  /* duplicate: the copy goes below */
        if (row >= n) return;
        if (n >= MODEL_MAX_ROWS) { toast("song full"); return; }
        if (engine_song_duplicate(&x->eng, row) == ENGINE_OK) edited();
    } else if (code == KEY_DROP) {                                           /* insert the edited pattern x1 above */
        if (n >= MODEL_MAX_ROWS) { toast("song full"); return; }
        if (row >= n) { if (engine_song_add(&x->eng, edit_pat(x), 1) == ENGINE_OK) { ui.row = (uint8_t)(n + 1); edited(); } }
        else if (engine_song_insert(&x->eng, row, edit_pat(x), 1) == ENGINE_OK) edited();
    } else if (row < n && engine_song_delete(&x->eng, row) == ENGINE_OK) {  /* scissors: delete, no dialog (Q3) */
        ui.row = (uint8_t)clampi(row, 0, n - 1);           /* same index: the next row, or "+ ADD" (new count n - 1) */
        edited();
    }
}

/* ---- SETTINGS (the SEQ settings page) ---- */
static const uint8_t res_order[MODEL_RES_COUNT] = { MODEL_RES_8, MODEL_RES_16, MODEL_RES_16T, MODEL_RES_32 };

static void settings_turn(arr_mem_t *x, int knob, int d, int shift, int part)
{
    int ep = edit_pat(x), i;
    if (shift) return;
    if (knob == K_BLUE) {                                                    /* R2, R19 */
        if (model_set_part_len(&x->m, ep, part, clampi(part_len(x, part) + d, 1, MODEL_MAX_STEPS)) == MODEL_OK) {
            edited();
            sync_step_rec(x);
        }
    } else if (knob == K_GREEN) {
        int r = model_part_res(&x->m, ep, part);
        for (i = 0; i < MODEL_RES_COUNT && res_order[i] != r; i++) {}
        i = clampi((i < MODEL_RES_COUNT ? i : 1) + d, 0, MODEL_RES_COUNT - 1);
        if (model_set_part_res(&x->m, ep, part, res_order[i]) == MODEL_OK) edited();
    } else {                                                                 /* R26: white synth, red drums */
        int p = knob == K_WHITE ? MODEL_PART_SYNTH : MODEL_PART_DRUM;
        int ch = clampi(model_midi_channel(&x->m, p) + d, MODEL_MIDI_OFF, 16);
        if (model_set_midi_channel(&x->m, p, ch) == MODEL_OK) {
            route_set_midi_channel(&x->rt, p, ch);
            edited();
        }
    }
}

static void settings_press(arr_mem_t *x, int knob, int shift)
{
    if (shift) {
        if (knob == K_WHITE) ui.screen = SCR_PATTERN;
        else if (knob == K_RED) { ui.screen = SCR_SONG; ui.row = 0; }
        return;
    }
    if (knob == K_RED) start_stop(x);
}

/* ---- dispatch (audio thread) ---- */
static void ui_press(arr_mem_t *x, int knob, int shift, int mode)
{
    if (ui.dialog) {                                       /* red: yes; blue: no; the rest is ignored */
        if (knob == K_RED && !shift) {
            if (ui.dialog == DLG_PASTE) { if (engine_paste(&x->eng, &x->clip, ui.dlg_pat) == ENGINE_OK) edited(); }
            else if (engine_clear_pattern(&x->eng, ui.dlg_pat) == ENGINE_OK) edited();   /* S31: notes stop at once */
            ui.dialog = DLG_NONE;
            sync_step_rec(x);                              /* the lengths may have changed: both cursors */
        } else if (knob == K_BLUE) {
            ui.dialog = DLG_NONE;
        }
        return;
    }
    if (ui.screen == SCR_SONG) song_press(x, knob, shift);
    else if (ui.screen == SCR_SETTINGS) settings_press(x, knob, shift);
    else pattern_press(x, knob, shift, mode_part(mode));
}

/* held: the held notes when the turn happened (arranger.c held_snapshot) */
static void ui_turn(arr_mem_t *x, int knob, int delta, int shift, int mode, const uint8_t held[HELD_SNAP])
{
    int d = detents(knob, delta);
    if (!d || ui.dialog) return;
    if (ui.screen == SCR_SONG) song_turn(x, knob, d, shift);
    else if (ui.screen == SCR_SETTINGS) settings_turn(x, knob, d, shift, mode_part(mode));
    else pattern_turn(x, knob, d, shift, mode_part(mode), held);
}

/* Shift + keyboard key on every screen: keys 0-15 pattern 1-16 of the shown bank, keys 16-23 bank A-H (R7) */
static void ui_select_key(arr_mem_t *x, int key)
{
    int ep = edit_pat(x);
    if (ui.dialog) return;
    if (key < BANK) select_pattern(x, ep / BANK * BANK + key);
    else select_pattern(x, (key - BANK) * BANK + ep % BANK);
}

static void ui_tool(arr_mem_t *x, int code)
{
    char t[24];
    if (ui.dialog) { ui.dialog = DLG_NONE; return; }      /* lift, drop, scissors: no */
    if (ui.screen == SCR_SONG) { song_tool(x, code); return; }
    if (ui.screen != SCR_PATTERN) return;
    if (code == KEY_LIFT) {                                /* R8: copy both parts */
        if (model_pattern_copy(&x->m, edit_pat(x), &x->clip) != MODEL_OK) return;
        ui.has_clip = 1;
        ui.clip_pat = (uint8_t)edit_pat(x);
        pat_name(sq_cat(t, "copied "), edit_pat(x), 1);
        toast(t);
    } else if (code == KEY_DROP) {
        if (!ui.has_clip) { toast("nothing copied"); return; }
        ui.dialog = DLG_PASTE;
        ui.dlg_pat = (uint8_t)edit_pat(x);
    } else {
        ui.dialog = DLG_CLEAR;
        ui.dlg_pat = (uint8_t)edit_pat(x);
    }
}

/* ======================= drawing (Gfx thread) ======================= */
static const uint8_t c_white[4] = { 232, 232, 232, 255 }, c_blue[4] = { 105, 142, 255, 255 },
                     c_green[4] = { 0, 223, 160, 255 }, c_red[4] = { 255, 91, 55, 255 }, c_dim[4] = { 88, 100, 94, 255 },
                     c_grey[4] = { 160, 166, 162, 255 }, c_faint[4] = { 48, 56, 52, 255 },
                     c_off[4] = { 64, 68, 66, 255 };          /* SEQ off: everything */
static uint8_t draw_off;                                       /* Gfx thread: this frame is drawn with SEQ off */
/* With SEQ off the core draws its OFF text in the middle of the screen (r246.h R246_OFF_BAND_Y0..Y1, evidence there):
 * nothing whose y range, plus the 1 px of the stroke, meets that band is drawn, on every screen; the header, the page
 * line and the bottom labels stay. ya, yb: the y extent in either order (tx and ln share this one rule). */
static int off_hidden(int ya, int yb)
{
    int y0 = ya < yb ? ya : yb, y1 = ya < yb ? yb : ya;
    return draw_off && y1 + 1 >= R246_OFF_BAND_Y0 && y0 - 1 <= R246_OFF_BAND_Y1;
}
static const uint8_t *const c_knob[4] = { c_blue, c_green, c_white, c_red };
static const uint8_t c_lvl[4][4] = { { 72, 80, 76, 255 }, { 128, 136, 132, 255 }, { 184, 190, 186, 255 },
                                     { 245, 245, 245, 255 } };   /* velocity brightness, dim to bright */

#define VEL_BAND 32                 /* velocities per brightness level: 1-32, 33-64, 65-96, 97-127 */
static int vel_level(int vel) { int l = vel <= 0 ? 0 : (vel - 1) / VEL_BAND; return l > 3 ? 3 : l; }

/* a step that starts a beat (a quarter note: its tick offset from step 1 of the part is a multiple of 96): every 4th
 * step at 1/16, 2nd at 1/8, 8th at 1/32, 6th at 1/16T */
static int beat_start(const arr_mem_t *x, int part, int step)
{
    int tps = model_part_tps(&x->m, edit_pat(x), part);
    return tps > 0 && (step * tps) % MODEL_TICKS_PER_BEAT == 0;
}

/* how a step cell is filled: CELL_EMPTY, CELL_DIM (a step with notes that the hold-a-note filter hides: drawn as one
 * faint dash, darker than level 0 and a different shape), or the brightness level 0..3 of the note it shows */
#define CELL_EMPTY (-2)
#define CELL_DIM   (-1)
static int cell_plain(const arr_mem_t *x, const ui_t *u, int part, int step)   /* focused note, else the loudest */
{
    int i, best = 0;
    if (part == MODEL_PART_SYNTH) {
        model_synth_step_t s;
        if (model_synth_get(&x->m, edit_pat(x), step, &s) != MODEL_OK) return CELL_EMPTY;
        if (step == u->cursor[part] && u->focus[part] < s.count && u->focus[part] < MODEL_NOTES)
            return vel_level(s.note[u->focus[part]].vel);
        for (i = 0; i < s.count && i < MODEL_NOTES; i++) if (s.note[i].vel > best) best = s.note[i].vel;
    } else {
        model_drum_step_t s;
        if (model_drum_get(&x->m, edit_pat(x), step, &s) != MODEL_OK) return CELL_EMPTY;
        if (u->focus[part] < MODEL_PADS && s.vel[u->focus[part]]) return vel_level(s.vel[u->focus[part]]);
        for (i = 0; i < MODEL_PADS; i++) if (s.vel[i] > best) best = s.vel[i];
    }
    return vel_level(best);
}
static int cell_level(const arr_mem_t *x, const ui_t *u, int part, int step, const uint8_t held[HELD_SNAP])
{
    int n;
    if (model_step_empty(&x->m, edit_pat(x), part, step)) return CELL_EMPTY;
    if (!held_filter_on(u) || !held_any(held)) return cell_plain(x, u, part, step);
    n = held_pick(x, part, step, held);                    /* the held note of this step (the same rule as the edit) */
    return n < 0 ? CELL_DIM : vel_level(step_note_vel(x, part, step, n));
}

/* geometry (px; 320 x 160, OLED-safe y 14..138) */
#define TS         1024            /* text: 1 px a grid unit, 6 px a character */
#define TS_HINT    870             /* push hints */
#define TEXT_H(scale) (6 * (scale) / 1024)   /* text height in px (a 6-unit glyph grid) */
#define X_LEFT     12
#define X_RIGHT    308
#define Y_TOP      16              /* top line */
#define Y_PAGES    32
#define CELL_X0    13              /* step cells: x = CELL_X0 + i * CELL_DX, CELL_W wide, CELL_Y0..CELL_Y1 */
#define CELL_DX    18
#define CELL_W     14
#define CELL_Y0    50
#define CELL_Y1    72
#define BEAT_TICK_Y0 (CELL_Y0 - 6)  /* the tick above a beat's first step */
#define BEAT_TICK_Y1 (CELL_Y0 - 3)
#define Y_PLAYHEAD 77
#define Y_INFO     88
#define Y_INFO2    100
#define Y_HINT     112
#define Y_LABEL    126
#define COL_W      79              /* encoder columns */
#define ROW_Y0     30              /* SONG rows */
#define ROW_DY     14
#define ROWS_SHOWN 6

static void tx(void *r, int x, int y, int scale, const char *s, const uint8_t *c)
{
    if (off_hidden(y, y + TEXT_H(scale))) return;
    sq_text(r, OP1_Q10(x), OP1_Q10(y), scale, s, scale * 3 / 4, draw_off ? c_off : c);
}
static int tw(const char *s, int scale)                    /* width in px */
{
    int u = 0;
    for (; *s; s++) u += *s == '1' || *s == '.' ? 4 : 6;
    return u ? (u - 2) * scale / 1024 : 0;
}
static void ln(void *r, int x0, int y0, int x1, int y1, const uint8_t *c)
{
    if (off_hidden(y0, y1)) return;
    sq_line(r, OP1_Q10(x0), OP1_Q10(y0), OP1_Q10(x1), OP1_Q10(y1), 1024, draw_off ? c_off : c);
}
static void seg(void *r, int x0, int y0, int x1, int y1, const uint8_t *c)   /* axis line in pieces of <= 16 px */
{
    while (x0 < x1 || y0 < y1) {
        int ex = x1 - x0 > 16 ? x0 + 16 : x1, ey = y1 - y0 > 16 ? y0 + 16 : y1;
        ln(r, x0, y0, ex, ey, c);
        x0 = ex; y0 = ey;
    }
}
static void box(void *r, int x0, int y0, int x1, int y1, const uint8_t *c)
{
    seg(r, x0, y0, x1, y0, c); seg(r, x0, y1, x1, y1, c); seg(r, x0, y0, x0, y1, c); seg(r, x1, y0, x1, y1, c);
}
static void g_gt(void *r, int x, int y, const uint8_t *c) { ln(r, x, y, x + 4, y + 3, c); ln(r, x + 4, y + 3, x, y + 6, c); }
static void g_qmark(void *r, int x, int y, const uint8_t *c)
{
    ln(r, x, y + 1, x + 1, y, c); ln(r, x + 1, y, x + 3, y, c); ln(r, x + 3, y, x + 4, y + 1, c);
    ln(r, x + 4, y + 1, x + 4, y + 2, c); ln(r, x + 4, y + 2, x + 2, y + 3, c); ln(r, x + 2, y + 3, x + 2, y + 4, c);
    ln(r, x + 2, y + 6, x + 2, y + 5, c);
}
static void g_star(void *r, int x, int y, const uint8_t *c)
{
    ln(r, x + 2, y, x + 2, y + 6, c); ln(r, x, y + 1, x + 4, y + 5, c); ln(r, x + 4, y + 1, x, y + 5, c);
}

static char *note_name(char *p, int pitch)                 /* MIDI 60 = C4 */
{
    static const char *const n[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    int o = pitch / 12 - 1;
    p = sq_cat(p, n[pitch % 12]);
    if (o < 0) { *p++ = '-'; o = -o; }
    return sq_num(p, (uint32_t)o, 1);
}

static const char *res_name(int res)
{
    static const char *const n[MODEL_RES_COUNT] = { "1/16", "1/32", "1/8", "1/16T" };
    return n[clampi(res, 0, MODEL_RES_COUNT - 1)];
}

static void labels(void *r, const char *const l[4], const char *const push[4])
{
    int i;
    for (i = 0; i < 4; i++) {
        int x = X_LEFT + i * COL_W;
        if (push[i][0]) tx(r, x, Y_HINT, TS_HINT, push[i], c_dim);
        tx(r, x, Y_LABEL, TS, l[i], c_knob[i]);
    }
}

static void head_state(void *r, const arr_mem_t *x, int xmode)   /* play mode and state, at x = xmode */
{
    int playing = engine_playing(&x->eng);
    tx(r, xmode, Y_TOP, TS, x->eng.mode == ENGINE_MODE_SONG ? "SONG" : "PAT", c_green);
    tx(r, xmode + 34, Y_TOP, TS, playing ? "PLAY" : "STOP", playing ? c_red : c_dim);
}

static void draw_dialog(void *r, const ui_t *u)
{
    char t[40], *p;
    int w;
    p = sq_cat(t, u->dialog == DLG_PASTE ? "PASTE " : "CLEAR ");
    if (u->dialog == DLG_PASTE) { p = pat_name(p, u->clip_pat, 0); p = sq_cat(p, " OVER "); }
    pat_name(p, u->dlg_pat, 0);
    w = tw(t, TS) + 7;
    box(r, 40, 46, 280, 98, c_white);
    tx(r, 160 - w / 2, 58, TS, t, c_white);
    g_qmark(r, 160 - w / 2 + w - 4, 58, c_white);
    tx(r, 160 - tw("RED YES   BLUE NO", TS) / 2, 80, TS, "RED YES   BLUE NO", c_dim);
    tx(r, X_LEFT, Y_LABEL, TS, "NO", c_blue);
    tx(r, X_LEFT + 3 * COL_W, Y_LABEL, TS, "YES", c_red);
}

/* PATTERN, top line: pattern (playing > queued), part, play mode, state, record mode */
static void pattern_head(void *r, const arr_mem_t *x, const ui_t *u, int part)
{
    char t[16];
    int q = engine_queued(&x->eng);
    if (engine_playing(&x->eng) && q >= 0) {
        pat_name(t, engine_play_pattern(&x->eng), 0); tx(r, X_LEFT, Y_TOP, TS, t, c_white);
        g_gt(r, 35, Y_TOP, c_white);
        pat_name(t, q, 0); tx(r, 45, Y_TOP, TS, t, c_blue);
    } else {
        pat_name(t, edit_pat(x), 0); tx(r, X_LEFT, Y_TOP, TS, t, c_white);
    }
    tx(r, 92, Y_TOP, TS, part == MODEL_PART_DRUM ? "DRUM" : "SYNTH", c_white);
    head_state(r, x, 140);
    if (u->rec) {
        const char *s = u->rec == REC_STEP ? "STEP REC" : "LIVE REC";
        tx(r, X_RIGHT - tw(s, TS), Y_TOP, TS, s, u->rec == REC_STEP ? c_green : c_red);
    }
}

/* page tabs (only pages within the length): the shown page boxed, the playing page underlined; step / length, res */
static void pattern_pages(void *r, const arr_mem_t *x, int part, int len, int cur, int ps)
{
    char t[40], *p;
    int i;
    tx(r, X_LEFT, Y_PAGES, TS, "PAGE", c_dim);
    for (i = 0; i < (len + PAGE - 1) / PAGE; i++) {
        int px = 48 + i * 14;
        sq_num(t, (uint32_t)(i + 1), 1);
        tx(r, px, Y_PAGES, TS, t, i == cur / PAGE ? c_white : c_grey);
        if (i == cur / PAGE) box(r, px - 3, Y_PAGES - 3, px + 7, Y_PAGES + 8, c_blue);
        if (ps >= 0 && ps / PAGE == i) seg(r, px - 2, Y_PAGES + 10, px + 6, Y_PAGES + 10, c_red);
    }
    p = sq_num(t, (uint32_t)(cur + 1), 2); p = sq_cat(p, "/"); p = sq_num(p, (uint32_t)len, 2);
    p = sq_cat(p, " STEPS  "); sq_cat(p, res_name(model_part_res(&x->m, edit_pat(x), part)));
    tx(r, X_RIGHT - tw(t, TS), Y_PAGES, TS, t, c_grey);
}

/* the 16 step cells of the shown page: the first step of each beat has a bright frame and a tick above it; a filled
 * cell's brightness is its velocity (cell_level); a step the hold-a-note filter hides is one faint dash; a chance below
 * 100 % draws every other fill line; then the cursor box and the playhead bar */
static void pattern_cells(void *r, const arr_mem_t *x, const ui_t *u, int part, int len, int cur, int ps)
{
    int ep = edit_pat(x), i, k;
    uint8_t held[HELD_SNAP];
    held_snapshot(part == MODEL_PART_DRUM ? R246_PM_DRUM : R246_PM_SYNTH, held);
    for (i = 0; i < PAGE; i++) {
        int s = cur / PAGE * PAGE + i, cx = CELL_X0 + i * CELL_DX, lv, beat;
        if (s >= len) { seg(r, cx, CELL_Y1, cx + CELL_W, CELL_Y1, c_faint); continue; }
        beat = beat_start(x, part, s);
        box(r, cx, CELL_Y0, cx + CELL_W, CELL_Y1, beat ? c_grey : c_dim);
        if (beat) seg(r, cx + CELL_W / 2, BEAT_TICK_Y0, cx + CELL_W / 2, BEAT_TICK_Y1, c_grey);
        lv = cell_level(x, u, part, s, held);
        if (lv == CELL_DIM) {
            seg(r, cx + 5, (CELL_Y0 + CELL_Y1) / 2, cx + 9, (CELL_Y0 + CELL_Y1) / 2, c_faint);
        } else if (lv != CELL_EMPTY) {
            int every = model_step_chance(&x->m, ep, part, s) < 100 ? 2 : 1;
            for (k = 0; k < 5; k += every) seg(r, cx + 3, CELL_Y0 + 4 + k * 4, cx + 11, CELL_Y0 + 4 + k * 4, c_lvl[lv]);
        }
        if (s == cur) box(r, cx - 2, CELL_Y0 - 2, cx + CELL_W + 2, CELL_Y1 + 2, c_blue);
        if (s == ps) {
            seg(r, cx, Y_PLAYHEAD, cx + CELL_W, Y_PLAYHEAD, c_red);
            seg(r, cx, Y_PLAYHEAD + 1, cx + CELL_W, Y_PLAYHEAD + 1, c_red);
        }
    }
}

/* the selected step: synth notes with the focus and its values; drum hits as 24 marks and the focused pad */
static void pattern_step(void *r, const arr_mem_t *x, const ui_t *u, int part, int cur)
{
    char t[24], *p;
    int ep = edit_pat(x), i, chance = model_step_chance(&x->m, ep, part, cur), f = u->focus[part], hn = HELD_NONE;
    uint8_t held[HELD_SNAP];
    held_snapshot(part == MODEL_PART_DRUM ? R246_PM_DRUM : R246_PM_SYNTH, held);
    if (held_edit_on(u)) hn = held_pick(x, part, cur, held);   /* what a turn now edits (the same rule) */
    if (hn >= 0) f = focus_of(x, part, cur, hn);
    p = sq_cat(t, "STEP "); sq_num(p, (uint32_t)(cur + 1), 2);
    tx(r, X_LEFT, Y_INFO, TS, t, c_white);
    if (part == MODEL_PART_SYNTH) {
        model_synth_step_t s;
        int nx = 60, vi;
        if (model_synth_get(&x->m, ep, cur, &s) != MODEL_OK) s.count = 0;
        if (s.count > MODEL_NOTES) s.count = MODEL_NOTES;
        if (f != FOCUS_ALL && f >= s.count) f = FOCUS_ALL;
        for (i = 0; i < s.count; i++, nx += 26) {
            note_name(t, s.note[i].pitch & 127);
            tx(r, nx, Y_INFO, TS, t, f == i ? c_blue : c_white);
        }
        if (!s.count) tx(r, nx, Y_INFO, TS, "EMPTY", c_dim);
        else {
            vi = f == FOCUS_ALL ? 0 : f;
            tx(r, 166, Y_INFO, TS, hn != HELD_NONE ? "KEY" : "ALL",
               hn >= 0 || (hn == HELD_NONE && f == FOCUS_ALL) ? c_blue : c_dim);   /* KEY dim: not in this step */
            p = sq_cat(t, "VEL "); sq_num(p, s.note[vi].vel, 1); tx(r, 192, Y_INFO, TS, t, c_green);
            p = sq_cat(t, "LEN "); sq_num(p, s.note[vi].len, 1); tx(r, 238, Y_INFO, TS, t, c_white);
        }
    } else {
        model_drum_step_t s;
        int n = 0;
        if (model_drum_get(&x->m, ep, cur, &s) != MODEL_OK) for (i = 0; i < MODEL_PADS; i++) s.vel[i] = 0;
        for (i = 0; i < MODEL_PADS; i++) {                 /* the 24 pads: a hit is a bar, the focus blue */
            int px = 14 + i * 12;
            n += s.vel[i] != 0;
            if (s.vel[i]) seg(r, px, Y_INFO2 - 2, px, Y_INFO2 + 6, i == f ? c_blue : c_white);
            else seg(r, px - 1, Y_INFO2 + 4, px + 1, Y_INFO2 + 4, i == f ? c_blue : c_faint);
        }
        p = sq_cat(t, "HITS "); sq_num(p, (uint32_t)n, 1); tx(r, 60, Y_INFO, TS, t, c_grey);
        if (f < MODEL_PADS && s.vel[f]) {
            int o = s.offset[f];
            p = sq_cat(t, hn >= 0 ? "KEY " : "PAD "); sq_num(p, (uint32_t)(f + 1), 1); tx(r, 108, Y_INFO, TS, t, c_blue);
            p = sq_cat(t, "VEL "); sq_num(p, s.vel[f], 1); tx(r, 160, Y_INFO, TS, t, c_green);
            p = sq_cat(t, o < 0 ? "PITCH -" : "PITCH +"); sq_num(p, (uint32_t)(o < 0 ? -o : o), 1);
            tx(r, 208, Y_INFO, TS, t, c_white);
        } else {
            tx(r, 108, Y_INFO, TS, hn == HELD_ABSENT ? "KEY -" : "PAD -", c_dim);
        }
    }
    if (chance >= 1) { p = sq_num(t, (uint32_t)chance, 1); sq_cat(p, "%"); tx(r, X_RIGHT - tw(t, TS), Y_INFO, TS, t, c_red); }
}

/* PATTERN, Shift page push hints per part: Shift + blue push removes the focused note / hit (not the page shown under
 * it); file scope so that tests/host/test_glue.c can check the text and its fit in the column */
static const char *const pat_push_sh[MODEL_PARTS][4] = { { "PUSH DEL NOTE", "", "PUSH SETTINGS", "PUSH SONG" },
                                                          { "PUSH DEL HIT", "", "PUSH SETTINGS", "PUSH SONG" } };

static void draw_pattern(void *r, const arr_mem_t *x, const ui_t *u, int sh)
{
    static const char *const l_syn[4] = { "STEP", "VEL", "LEN", "CHANCE" }, *const l_drm[4] = { "STEP", "VEL", "PITCH", "CHANCE" };
    static const char *const l_sh[4] = { "PAGE", "BANK", "PATTERN", "MODE" };
    static const char *const p_n[4] = { "PUSH CLEAR", "PUSH REC", "PUSH FOCUS", "PUSH START" };
    int part = mode_part(r246_mode_word()), len = part_len(x, part), cur = clampi(u->cursor[part], 0, len - 1), ps = -1;
    if (engine_playing(&x->eng) && engine_play_pattern(&x->eng) == edit_pat(x))
        ps = clampi(engine_part_step(&x->eng, part), 0, MODEL_MAX_STEPS - 1);
    pattern_head(r, x, u, part);
    pattern_pages(r, x, part, len, cur, ps);
    if (u->dialog) { draw_dialog(r, u); return; }
    pattern_cells(r, x, u, part, len, cur, ps);
    pattern_step(r, x, u, part, cur);
    if (part == MODEL_PART_SYNTH && engine_playing(&x->eng) && x->eng.play_mode == ENGINE_MODE_SONG) {
        char t[32], *p;
        p = sq_cat(t, "ROW "); p = sq_num(p, (uint32_t)(engine_row(&x->eng) + 1), 2);
        p = sq_cat(p, "  REPEAT "); sq_num(p, (uint32_t)(engine_repeat(&x->eng) + 1), 1);
        tx(r, X_LEFT, Y_INFO2, TS, t, c_dim);
    }
    labels(r, sh ? l_sh : part == MODEL_PART_DRUM ? l_drm : l_syn, sh ? pat_push_sh[part] : p_n);
}

static void draw_song(void *r, const arr_mem_t *x, const ui_t *u, int sh)
{
    static const char *const l_n[4] = { "ROW", "PATTERN", "REPEAT", "-" }, *const l_sh[4] = { "MOVE", "BANK", "-", "MODE" };
    static const char *const p_n[4] = { "PUSH START ROW", "PUSH EDIT", "PUSH LOOP", "PUSH START" };
    static const char *const p_sh[4] = { "", "", "PUSH SETTINGS", "PUSH PATTERN" };
    char t[32], *p;
    int n = clampi(model_song_count(&x->m), 0, MODEL_MAX_ROWS), sel = clampi(u->row, 0, n), top, i;
    int playing = engine_playing(&x->eng) && x->eng.play_mode == ENGINE_MODE_SONG, prow = engine_row(&x->eng);
    tx(r, X_LEFT, Y_TOP, TS, "SONG", c_white);
    p = sq_num(t, (uint32_t)n, 1); p = sq_cat(p, "/"); sq_num(p, MODEL_MAX_ROWS, 1);
    tx(r, 46, Y_TOP, TS, t, c_grey);
    tx(r, 92, Y_TOP, TS, model_song_loop(&x->m) ? "LOOP ON" : "LOOP OFF", c_white);
    head_state(r, x, 160);
    top = sel > ROWS_SHOWN - 1 ? sel - (ROWS_SHOWN - 1) : 0;
    for (i = 0; i < ROWS_SHOWN && top + i <= n; i++) {
        int row = top + i, y = ROW_Y0 + i * ROW_DY;
        if (row == n) tx(r, 40, y, TS, "+ ADD", c_grey);
        else {
            sq_num(t, (uint32_t)(row + 1), 2);
            tx(r, 40, y, TS, t, c_dim);
            pat_name(t, model_song_pattern(&x->m, row), 0);
            tx(r, 64, y, TS, t, c_white);
            p = sq_cat(t, "X"); sq_num(p, (uint32_t)clampi(model_song_repeats(&x->m, row), 1, MODEL_MAX_REPEATS), 1);
            tx(r, 92, y, TS, t, c_white);
            if (playing && row == prow) g_gt(r, 16, y, c_red);
            if (row == clampi(x->eng.start_row, 0, MODEL_MAX_ROWS - 1)) g_star(r, 27, y, c_green);
        }
        if (row == sel) box(r, 36, y - 3, 120, y + 9, c_blue);
    }
    p = sq_cat(t, "EDIT "); pat_name(p, edit_pat(x), 0);
    tx(r, 200, ROW_Y0, TS, t, c_grey);
    if (playing) {
        p = sq_cat(t, "ROW "); p = sq_num(p, (uint32_t)(prow + 1), 2);
        p = sq_cat(p, " REP "); sq_num(p, (uint32_t)(engine_repeat(&x->eng) + 1), 1);
        tx(r, 200, ROW_Y0 + ROW_DY, TS, t, c_red);
    }
    labels(r, sh ? l_sh : l_n, sh ? p_sh : p_n);
}

static void draw_settings(void *r, const arr_mem_t *x, int sh)
{
    static const char *const l_n[4] = { "LENGTH", "RES", "SYNTH CH", "DRUM CH" }, *const l_sh[4] = { "-", "-", "-", "-" };
    static const char *const p_n[4] = { "", "", "", "PUSH START" }, *const p_sh[4] = { "", "", "PUSH PATTERN", "PUSH SONG" };
    char t[32], *p;
    int part = mode_part(r246_mode_word()), ep = edit_pat(x), i;
    p = sq_cat(t, "SETTINGS  "); pat_name(p, ep, 0);
    tx(r, X_LEFT, Y_TOP, TS, t, c_white);
    for (i = 0; i < MODEL_PARTS; i++) {
        const uint8_t *c = i == part ? c_white : c_dim;
        int y = 40 + i * 16;
        if (i == part) g_gt(r, 14, y, c_blue);
        tx(r, 24, y, TS, i == MODEL_PART_SYNTH ? "SYNTH PART" : "DRUM PART", c);
        p = sq_cat(t, "LENGTH "); sq_num(p, (uint32_t)part_len(x, i), 1); tx(r, 110, y, TS, t, c);
        p = sq_cat(t, "RES "); sq_cat(p, res_name(model_part_res(&x->m, ep, i))); tx(r, 200, y, TS, t, c);
    }
    tx(r, 24, 80, TS, "MIDI", c_grey);
    for (i = 0; i < MODEL_PARTS; i++) {
        int ch = model_midi_channel(&x->m, i);
        p = sq_cat(t, i == MODEL_PART_SYNTH ? "SYNTH CH " : "DRUM CH ");
        if (ch >= 1 && ch <= 16) sq_num(p, (uint32_t)ch, 1); else sq_cat(p, "OFF");
        tx(r, i == MODEL_PART_SYNTH ? 110 : 200, 80, TS, t, c_knob[i == MODEL_PART_SYNTH ? K_WHITE : K_RED]);
    }
    labels(r, sh ? l_sh : l_n, sh ? p_sh : p_n);
}

static void ui_draw(const arr_mem_t *x, void *r, int off)  /* off: SEQ off, all in c_off */
{
    const ui_t *u = &ui;                                   /* read while the audio thread may write: clamped */
    int sh = shift_held != 0;
    draw_off = (uint8_t)(off != 0);
    if (u->screen == SCR_SONG) draw_song(r, x, u, sh);
    else if (u->screen == SCR_SETTINGS) draw_settings(r, x, sh);
    else draw_pattern(r, x, u, sh);
}
