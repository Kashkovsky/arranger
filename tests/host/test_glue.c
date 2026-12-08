/* Host tests for the OP-1 glue (arranger/arranger.c with screen.c, compiled into this test through glue_host.h, which
 * also models the core's key path): key pairing (F10) under a random key fuzz, the transport (selected-since-boot gate,
 * REC + PLAY and the tape start, S41, MIDI START / STOP, empty song), the note-stage tokens, control-map spot checks,
 * and SEQ off (debounce, start gate, dim screen and the core's OFF text).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "glue_host.h"

static long lines, bad_lines, bright_lines;   /* bright: a channel above the SEQ-off grey (c_off) */
static long band_lines;                       /* lines that enter OFF_BOX (below) */
/* The oracle for the core's OFF text, independent of screen.c and r246.h: the core draws "Q off" centred at x 160,
 * y 62, 20 px (screen 0x33's update, disassembly cited in r246.h); its icon and letters cover roughly x 100..250,
 * y 46..92. Hard-coded here on purpose: the band test must not use the constants it checks. */
#define OFF_BOX_X0 100
#define OFF_BOX_X1 250
#define OFF_BOX_Y0 46
#define OFF_BOX_Y1 92
static void glue_host_line(const op1_pt *a, const op1_pt *b, int32_t w, const uint8_t *c)
{
    int32_t x0 = a->x < b->x ? a->x : b->x, x1 = a->x < b->x ? b->x : a->x;
    int32_t y0 = a->y < b->y ? a->y : b->y, y1 = a->y < b->y ? b->y : a->y;
    (void)w;
    lines++;
    if (c[0] > c_off[0] || c[1] > c_off[1] || c[2] > c_off[2] || c[3] != 255) bright_lines++;
    if (x1 >= OP1_Q10(OFF_BOX_X0) && x0 <= OP1_Q10(OFF_BOX_X1) && y1 >= OP1_Q10(OFF_BOX_Y0) && y0 <= OP1_Q10(OFF_BOX_Y1))
        band_lines++;
    if (a->x < 0 || b->x < 0 || a->x > OP1_Q10(320) || b->x > OP1_Q10(320) || a->y < OP1_Q10(14) || b->y < OP1_Q10(14) ||
        a->y > OP1_Q10(138) || b->y > OP1_Q10(138) || abs(a->x - b->x) > OP1_Q10(16) || abs(a->y - b->y) > OP1_Q10(16))
        bad_lines++;
}

/* ---- the simulated core (glue_host.h), test side ---- */
#define KEY_REC   0x21                     /* REC: the core shows the tape view while it is held (revision 3) */
static uint8_t rec_byte;
static uint32_t rng = 0x9E3779B9u;
static uint32_t rnd(uint32_t n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng % n; }

static void block(void) { sim_block(); }
static void blocks_n(int n) { while (n--) block(); }
static void key_tap(int code) { core_key(code, 1); block(); core_key(code, 0); }
static void kbd(int k, int down) { core_key(keycode(k), down); block(); }
static void shift(int on) { core_key(KEY_SHIFT, on); }
static void push(int knob, int sh) { if (sh) shift(1); key_tap(KEY_PUSH0 + knob); if (sh) shift(0); block(); }
static void turn(int knob, int det, int sh) { seq_turn(mode(), knob, det * DETENT, sh); block(); }
static void select_key(int k) { shift(1); kbd(k, 1); kbd(k, 0); shift(0); }

static arr_mem_t *boot(int selected)    /* a fresh glue (glue_host.h sim_boot), set up, our screen shown */
{
    arr_mem_t *x = sim_boot();
    rec_byte = 0;
    block();
    CHECK_EQ(phase, PH_RUN);
    if (selected) {                                           /* the sequencer of both modes, SEQ on */
        get_player();
        fcore_set_seq(R246_PM_SYNTH, (uintptr_t)&player, 1); fcore_set_seq(R246_PM_DRUM, (uintptr_t)&player, 1);
    }
    frame();
    CHECK(on_our_screen() || !in_screen);
    return x;
}

/* ================= (a) key pairing (F10) ================= */
static void test_key_pairing_fuzz(void)
{
    static int down[0x40], took[0x40];
    int codes[31], ncodes = 0, i, k, bad = 0, consumed_any = 0, passed_any = 0;
    boot(1);
    for (k = 0; k < 24; k++) codes[ncodes++] = keycode(k);
    codes[ncodes++] = KEY_LIFT; codes[ncodes++] = KEY_DROP; codes[ncodes++] = KEY_SCISSORS;
    for (k = 0; k < 4; k++) codes[ncodes++] = KEY_PUSH0 + k;
    for (i = 0; i < 30000; i++) {
        uint32_t op = rnd(100);
        if (op < 60) {                                        /* a key goes down or up */
            int c = codes[rnd((uint32_t)ncodes)], r;
            r = core_key(c, !down[c]);
            if (!down[c]) { took[c] = r; down[c] = 1; consumed_any += r; passed_any += !r; }
            else { if (r != took[c]) bad++; down[c] = 0; }
        } else if (op < 72) {
            core_key(KEY_SHIFT, !shift_byte);
        } else if (op < 78) {
            rec_byte = (uint8_t)!rec_byte;
            core_key(KEY_REC, rec_byte);
        } else if (op < 82) {                                 /* leave the screen, or come back */
            screen_id = screen_id == SCREEN_SEQ ? 0x10 : SCREEN_SEQ;
            if (screen_id != SCREEN_SEQ) blocks_n(SHOWN_BLOCKS + 5);
        } else {
            block();
            frame();
        }
    }
    for (k = 0; k < 0x40; k++) if (down[k]) { int r = core_key(k, 0); if (r != took[k]) bad++; }
    CHECK_EQ(bad, 0);                                          /* a consumed press <-> a consumed release, always */
    CHECK_EQ(taken[0] | taken[1], 0);
    CHECK(consumed_any > 1000 && passed_any > 1000);
    CHECK_EQ(rk.lost, 0);
    /* the C6-F1 sequence: Shift + key consumed on our screen, released elsewhere; later a plain key on our screen */
    boot(1);
    shift(1); CHECK_EQ(core_key(keycode(3), 1), 1); shift(0);
    screen_id = 0x10;
    CHECK_EQ(core_key(keycode(3), 0), 1);                     /* paired in input(), on the other screen */
    screen_id = SCREEN_SEQ; frame();
    CHECK_EQ(core_key(keycode(3), 1), 0);
    CHECK_EQ(core_key(keycode(3), 0), 0);                     /* the plain release reaches the stock code */
    /* a consumed press whose release input() never saw (an open text entry took it): the next press clears it */
    shift(1); CHECK_EQ(core_key(keycode(5), 1), 1); shift(0);
    CHECK_EQ(core_key(keycode(5), 1), 0);
    CHECK_EQ(core_key(keycode(5), 0), 0);
}

/* ================= (b) transport ================= */
static void tape(int moving) { beat.step = moving ? CLK_REALTIME : 0; }

/* REC + PLAY: the stock tape record; the arranger only sees the tape start (REC is observed, never consumed) */
static void rec_play(int follows)
{
    CHECK_EQ(core_key(KEY_REC, 1), 0);
    beat.follows_tape = (uint8_t)follows;
    transport = OP1_TAPE_RECORDING;
    tape(1);
}
static void rec_stop(void) { transport = OP1_TAPE_STOPPED; tape(0); CHECK_EQ(core_key(KEY_REC, 0), 0); block(); }

static void test_transport(void)
{
    arr_mem_t *x = boot(0);
    uint32_t n0, j0;
    /* tape PLAY and MIDI START start only after the arranger was selected once since boot */
    tape(1); block(); CHECK(!engine_playing(&x->eng));
    seq_midi_start(); block(); CHECK(!engine_playing(&x->eng));
    tape(0); block();
    get_player();
    tape(1); block(); CHECK(engine_playing(&x->eng));
    tape(0); block(); CHECK(!engine_playing(&x->eng));        /* tape STOP */

    /* S23: REC + PLAY records the tape; the arranger starts at step 1 in the block of the tape start, with the beat
     * clock following the tape ... */
    rec_play(1); block();
    CHECK(engine_playing(&x->eng)); CHECK_EQ(started_at, blocks); CHECK_EQ(engine_now(&x->eng), 1);
    blocks_n(50);
    rec_stop(); CHECK(!engine_playing(&x->eng)); CHECK_EQ(fcore_held_count(), 0);
    /* ... and with a free-running beat clock (the transport state shows the tape start) */
    rec_play(0); block();
    CHECK(engine_playing(&x->eng)); CHECK_EQ(started_at, blocks); CHECK_EQ(engine_now(&x->eng), 1);
    rec_stop(); CHECK(!engine_playing(&x->eng));
    beat.follows_tape = 1;
    /* S41: playing (red push), then REC + PLAY: no restart, the position goes on */
    push(K_RED, 0); CHECK(engine_playing(&x->eng));
    blocks_n(200);
    n0 = engine_now(&x->eng);
    rec_play(1); beat.next = beat.len; block();                 /* the beat clock restarts on a beat */
    CHECK(engine_playing(&x->eng));
    CHECK(engine_now(&x->eng) >= n0 && engine_now(&x->eng) <= n0 + 1);
    blocks_n(36);
    CHECK(engine_now(&x->eng) - n0 >= 9 && engine_now(&x->eng) - n0 <= 11);   /* no jump, no repeat (36 / 3.59) */
    rec_stop(); CHECK(!engine_playing(&x->eng));
    /* S41 with a running beat clock that does not follow the tape (the transport state shows the tape start): the
     * beat clock jumps by 25 blocks of movement at the tape start, more than CLK_ANCHOR_TOL and less than CLK_JUMP.
     * Only the anchor window that the tape start opens (clk_anchor) absorbs it: no jump, no repeat. */
    beat.follows_tape = 0; tape(1); block();
    push(K_RED, 0); CHECK(engine_playing(&x->eng));
    blocks_n(CLK_ANCHOR_BLOCKS + 50);                           /* the start's own anchor window has closed */
    n0 = engine_now(&x->eng); j0 = x->clk.jumps;
    rec_play(0);
    beat.next -= 25 * beat.step; while (beat.next < 0) beat.next += beat.len;
    block();
    CHECK(engine_playing(&x->eng)); CHECK_EQ(x->clk.jumps, j0 + 1);
    CHECK(engine_now(&x->eng) >= n0 && engine_now(&x->eng) <= n0 + 1);
    blocks_n(36);
    CHECK(engine_now(&x->eng) - n0 >= 9 && engine_now(&x->eng) - n0 <= 11);
    rec_stop(); CHECK(!engine_playing(&x->eng));
    beat.follows_tape = 1;
    /* the red push with REC held (on the OP-1 the tape view takes it) would be a plain start / stop, consumed */
    CHECK_EQ(core_key(KEY_REC, 1), 0);
    CHECK_EQ(core_key(KEY_PUSH3, 1), 1); block(); CHECK(engine_playing(&x->eng));
    CHECK_EQ(core_key(KEY_PUSH3, 0), 1);
    CHECK_EQ(core_key(KEY_PUSH3, 1), 1); block(); CHECK(!engine_playing(&x->eng));
    CHECK_EQ(core_key(KEY_PUSH3, 0), 1);
    CHECK_EQ(core_key(KEY_REC, 0), 0);
    key_tap(KEY_STOP); block();

    /* MIDI STOP and START in one block: STOP first, then START (documented order) */
    seq_midi_start(); { uint8_t fc = 0xFC; midi_raw(&fc, 1); }
    block(); CHECK(engine_playing(&x->eng)); CHECK_EQ(engine_now(&x->eng), 1);
    blocks_n(100);
    seq_midi_start(); { uint8_t fc = 0xFC; midi_raw(&fc, 1); }
    block(); CHECK(engine_playing(&x->eng)); CHECK_EQ(engine_now(&x->eng), 1);   /* a restart */
    { uint8_t fc = 0xFC; midi_raw(&fc, 1); } block(); CHECK(!engine_playing(&x->eng));
    /* the tape starts on START (OP-1 MIDI sync): one start, the later START within SAME_START_BLOCKS keeps it */
    tape(1); block(); CHECK(engine_playing(&x->eng));
    blocks_n(10); seq_midi_start(); block();
    CHECK(engine_now(&x->eng) >= 3);                           /* not restarted */
    blocks_n(SAME_START_BLOCKS); seq_midi_start(); block();
    CHECK_EQ(engine_now(&x->eng), 1);                          /* a later START restarts */
    tape(0); block();

    /* empty song: no start, the toast, and (red push) the SONG screen */
    turn(K_RED, 1, 1); CHECK_EQ(x->eng.mode, ENGINE_MODE_SONG);
    push(K_RED, 0);
    CHECK(!engine_playing(&x->eng)); CHECK(strstr(last_toast, "song empty") != 0); CHECK_EQ(ui.screen, SCR_SONG);
    last_toast[0] = 0;
    tape(1); block();
    CHECK(!engine_playing(&x->eng)); CHECK(strstr(last_toast, "song empty") != 0);
    tape(0); block();
    /* REC + PLAY with an empty song: no start, the toast */
    last_toast[0] = 0;
    rec_play(1); block();
    CHECK(!engine_playing(&x->eng)); CHECK(strstr(last_toast, "song empty") != 0);
    rec_stop();
    /* disk mode: stop and release (R21) */
    turn(K_RED, -1, 1); push(K_RED, 0); CHECK(engine_playing(&x->eng));
    event(OP1_EV_DISK, 1); block(); CHECK(!engine_playing(&x->eng));
    event(OP1_EV_DISK, 0);
    CHECK_EQ(fcore_held_count(), 0); CHECK_EQ(fcore_violations, 0);
}

/* ================= (c) note-stage tokens ================= */
static int synth_notes(const arr_mem_t *x, int pat, int step)
{
    model_synth_step_t s;
    model_synth_get(&x->m, pat, step, &s);
    return s.count;
}
static void stage_note(int src, int pitch, int on)
{
    op1_note n = { pitch, on ? 127 : 0, 1, { 0 }, 0 };
    note_src = src;
    if (on) stage_on(&n, 1); else stage_off(&n, 1);
    note_src = 0;
}

static void test_tokens(void)
{
    arr_mem_t *x = boot(1);
    push(K_GREEN, 0); CHECK_EQ(ui.rec, REC_STEP);
    /* the plugin's own notes (FEATURE source) are never recorded, even with a token pending */
    p_key_down(0, 7);
    stage_note(OP1_SRC_FEATURE, 60, 1); block();
    CHECK_EQ(synth_notes(x, 0, 0), 0);
    stage_note(OP1_SRC_KEYS, 60, 1); block();                  /* the token is still there for the key's note */
    CHECK_EQ(synth_notes(x, 0, 0), 1);
    stage_note(OP1_SRC_KEYS, 60, 0); block();
    CHECK_EQ(ui.cursor[0], 1);
    /* a token is good for TOKEN_BLOCKS blocks */
    p_key_down(0, 8); blocks_n(TOKEN_BLOCKS);
    stage_note(OP1_SRC_KEYS, 61, 1); block();
    CHECK_EQ(synth_notes(x, 0, 1), 0);
    p_key_down(0, 8); blocks_n(TOKEN_BLOCKS - 1);
    stage_note(OP1_SRC_KEYS, 61, 1); block();
    CHECK_EQ(synth_notes(x, 0, 1), 1);
    stage_note(OP1_SRC_KEYS, 61, 0); block();
    /* keyboard and MIDI tokens are separate (on the host OP1_SEQ_CALLER() is the keyboard: the MIDI token is set as
     * the MIDI key_down sets it); STEP records keyboard keys only (Q7) */
    p_key_down(0, 9);
    stage_note(OP1_SRC_MIDI, 62, 1); block();
    CHECK_EQ(synth_notes(x, 0, 2), 0);
    tok_n[0] = 1; tok_at[0] = blocks;
    stage_note(OP1_SRC_MIDI, 62, 1); block();
    CHECK_EQ(synth_notes(x, 0, 2), 0);
    /* LIVE: a MIDI note with a MIDI token is recorded; one with the keyboard's token is not */
    push(K_GREEN, 0); CHECK_EQ(ui.rec, REC_LIVE);
    push(K_RED, 0); blocks_n(20);
    tok_n[0] = 1; tok_at[0] = blocks; tok_n[1] = 0;
    stage_note(OP1_SRC_MIDI, 70, 1); block();
    stage_note(OP1_SRC_KEYS, 71, 1); block();
    {
        int s, n70 = 0, n71 = 0;
        for (s = 0; s < 16; s++) { model_synth_step_t st; int i; model_synth_get(&x->m, 0, s, &st);
            for (i = 0; i < st.count; i++) { n70 += st.note[i].pitch == 70; n71 += st.note[i].pitch == 71; } }
        CHECK_EQ(n70, 1); CHECK_EQ(n71, 0);
    }
    push(K_RED, 0);
    /* STEP only on the PATTERN screen: on SETTINGS and SONG a key writes nothing and the cursor stays */
    push(K_GREEN, 0); push(K_GREEN, 0); CHECK_EQ(ui.rec, REC_STEP);
    {
        int c0 = ui.cursor[0];
        CHECK_EQ(synth_notes(x, 0, c0), 0);
        push(K_WHITE, 1); CHECK_EQ(ui.screen, SCR_SETTINGS);
        kbd(12, 1); kbd(12, 0);
        CHECK_EQ(ui.cursor[0], c0); CHECK_EQ(synth_notes(x, 0, c0), 0);
        push(K_RED, 1); CHECK_EQ(ui.screen, SCR_SONG);
        kbd(12, 1); kbd(12, 0);
        CHECK_EQ(ui.cursor[0], c0); CHECK_EQ(synth_notes(x, 0, c0), 0);
        push(K_RED, 1); CHECK_EQ(ui.screen, SCR_PATTERN);
        kbd(12, 1); kbd(12, 0);
        CHECK_EQ(synth_notes(x, 0, c0), 1); CHECK_EQ(ui.cursor[0], c0 + 1);
        /* ... and only while the screen is shown: left (no frame for SHOWN_BLOCKS), a key writes nothing */
        screen_id = 0x10; blocks_n(SHOWN_BLOCKS + 5);
        CHECK(!shown());
        kbd(13, 1); kbd(13, 0);
        CHECK_EQ(synth_notes(x, 0, c0 + 1), 0); CHECK_EQ(ui.cursor[0], c0 + 1);
        screen_id = SCREEN_SEQ; frame();
    }
    /* drums: the pad, offset 0, focus */
    fcore_set_mode(R246_PM_DRUM); block();
    kbd(4, 1); kbd(4, 0);
    { model_drum_step_t d; model_drum_get(&x->m, 0, 0, &d); CHECK_EQ(d.vel[4], RECORD_STEP_VEL); CHECK_EQ(d.offset[4], 0); }
    CHECK_EQ(ui.cursor[1], 1); CHECK_EQ(ui.focus[1], 4);
}

/* ================= (d) control map ================= */
static void test_control_map(void)
{
    arr_mem_t *x = boot(1);
    int i;
    CHECK_EQ(engine_edit_pattern(&x->eng), 0); CHECK_EQ(ui.screen, SCR_PATTERN); CHECK_EQ(ui.cursor[0], 0);   /* S1 */
    /* ui_select_key: keys 0-15 pattern of the shown bank, 16-23 bank with the same number */
    select_key(18); CHECK_EQ(engine_edit_pattern(&x->eng), 32);       /* C01 */
    select_key(4);  CHECK_EQ(engine_edit_pattern(&x->eng), 36);       /* C05 */
    select_key(23); CHECK_EQ(engine_edit_pattern(&x->eng), 116);      /* H05 */
    select_key(15); CHECK_EQ(engine_edit_pattern(&x->eng), 127);      /* H16 */
    select_key(16); select_key(0); CHECK_EQ(engine_edit_pattern(&x->eng), 0);
    turn(K_GREEN, 2, 1); CHECK_EQ(engine_edit_pattern(&x->eng), 32);  /* Shift + green: bank */
    turn(K_WHITE, 20, 1); CHECK_EQ(engine_edit_pattern(&x->eng), 47); /* Shift + white: pattern, clamped */
    select_key(16); select_key(0);
    /* S7: A01 plays, A02 selected: queued, the edited pattern at once; A02 starts at the end of A01 */
    model_synth_add_note(&x->m, 0, 0, 60, 100, 1);
    push(K_RED, 0);
    select_key(1);
    CHECK_EQ(engine_queued(&x->eng), 1); CHECK_EQ(engine_edit_pattern(&x->eng), 1); CHECK_EQ(engine_play_pattern(&x->eng), 0);
    for (i = 0; i < 2000 && engine_play_pattern(&x->eng) != 1; i++) block();
    CHECK_EQ(engine_play_pattern(&x->eng), 1); CHECK_EQ(engine_queued(&x->eng), -1);
    select_key(0); CHECK_EQ(engine_queued(&x->eng), 0);
    select_key(1); CHECK_EQ(engine_queued(&x->eng), -1);              /* the playing pattern again cancels */
    push(K_RED, 0);
    /* copy, paste with the dialog: no, mode switch (closes), yes */
    select_key(0);
    key_tap(KEY_DROP); block(); CHECK(strstr(last_toast, "nothing copied") != 0); CHECK_EQ(ui.dialog, DLG_NONE);
    key_tap(KEY_LIFT); block(); CHECK(strstr(last_toast, "copied a01") != 0);
    select_key(17); CHECK_EQ(engine_edit_pattern(&x->eng), 16);
    key_tap(KEY_DROP); block(); CHECK_EQ(ui.dialog, DLG_PASTE);
    for (i = 0; i < 3; i++) frame();
    turn(K_GREEN, 3, 0); push(K_GREEN, 0); CHECK_EQ(ui.dialog, DLG_PASTE); CHECK_EQ(ui.rec, REC_OFF);
    push(K_BLUE, 0); CHECK_EQ(ui.dialog, DLG_NONE); CHECK(model_pattern_empty(&x->m, 16));
    key_tap(KEY_DROP); block(); CHECK_EQ(ui.dialog, DLG_PASTE);
    fcore_set_mode(R246_PM_DRUM); block(); CHECK_EQ(ui.dialog, DLG_NONE);
    fcore_set_mode(R246_PM_SYNTH); block();
    key_tap(KEY_DROP); block(); push(K_RED, 0);
    CHECK_EQ(synth_notes(x, 16, 0), 1);
    key_tap(KEY_SCISSORS); block(); CHECK_EQ(ui.dialog, DLG_CLEAR);
    key_tap(KEY_LIFT); block(); CHECK_EQ(ui.dialog, DLG_NONE); CHECK(!model_pattern_empty(&x->m, 16));
    key_tap(KEY_SCISSORS); block(); push(K_RED, 0);
    CHECK(model_pattern_empty(&x->m, 16));
    /* C6-F3: both cursors are clamped after a paste that shortens the parts */
    model_set_part_len(&x->m, 16, MODEL_PART_SYNTH, 64); model_set_part_len(&x->m, 16, MODEL_PART_DRUM, 64);
    turn(K_BLUE, 25, 0); turn(K_BLUE, 25, 0); CHECK_EQ(ui.cursor[0], 50);   /* (one event carries <= 31 detents) */
    fcore_set_mode(R246_PM_DRUM); block(); turn(K_BLUE, 20, 0); turn(K_BLUE, 20, 0); CHECK_EQ(ui.cursor[1], 40);
    fcore_set_mode(R246_PM_SYNTH); block();
    key_tap(KEY_DROP); block(); push(K_RED, 0);
    CHECK_EQ(ui.cursor[0], 15); CHECK_EQ(ui.cursor[1], 15);
    /* leaving the screen closes the dialog (no) */
    key_tap(KEY_SCISSORS); block(); CHECK_EQ(ui.dialog, DLG_CLEAR);
    screen_id = 0x10; blocks_n(SHOWN_BLOCKS + 5);
    CHECK_EQ(ui.dialog, DLG_NONE);
    screen_id = SCREEN_SEQ; frame(); block();
    CHECK(!model_pattern_empty(&x->m, 16));
    /* a pattern change to a shorter pattern clamps both cursors (sync_step_rec) */
    model_set_part_len(&x->m, 16, MODEL_PART_SYNTH, 64); model_set_part_len(&x->m, 16, MODEL_PART_DRUM, 64);
    turn(K_BLUE, 31, 0); turn(K_BLUE, 31, 0); CHECK_EQ(ui.cursor[0], 63);
    fcore_set_mode(R246_PM_DRUM); block(); turn(K_BLUE, 31, 0); turn(K_BLUE, 31, 0); CHECK_EQ(ui.cursor[1], 63);
    fcore_set_mode(R246_PM_SYNTH); block();
    select_key(2); CHECK_EQ(engine_edit_pattern(&x->eng), 18);         /* B03: 16 steps */
    CHECK_EQ(ui.cursor[0], 15); CHECK_EQ(ui.cursor[1], 15);
    select_key(1);
    /* the timing constants the hardware doc relies on */
    CHECK_EQ(TOKEN_BLOCKS, 16);
    CHECK(SHOWN_BLOCKS * 64 >= 44100 / 4 && SHOWN_BLOCKS * 64 <= 44100 / 2);                     /* 0.25..0.5 s */
    /* Shift + lift / drop / scissors stay with the stock code */
    shift(1); CHECK_EQ(core_key(KEY_LIFT, 1), 0); CHECK_EQ(core_key(KEY_LIFT, 0), 0); shift(0);
    /* reserved keys are never consumed on our screen */
    {
        static const int reserved[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x09, 0x10, 0x14, 0x15, 0x21, 0x22, 0x23,
                                        0x24, 0x25, 0x26, 0x2B, 0x2C, 0x2D, 0x2F };
        for (i = 0; i < (int)(sizeof reserved / sizeof reserved[0]); i++) {
            CHECK_EQ(core_key(reserved[i], 1), 0); CHECK_EQ(core_key(reserved[i], 0), 0);
        }
        block();
    }
    /* SONG: add, edit, start row; SETTINGS: MIDI channel to route */
    push(K_RED, 1); CHECK_EQ(ui.screen, SCR_SONG);
    key_tap(KEY_DROP); block(); key_tap(KEY_DROP); block();
    CHECK_EQ(model_song_count(&x->m), 2);
    for (i = 0; i < 3; i++) frame();
    push(K_WHITE, 1); CHECK_EQ(ui.screen, SCR_SETTINGS);
    turn(K_WHITE, 4, 0); CHECK_EQ(model_midi_channel(&x->m, 0), 5); CHECK_EQ(x->rt.chan[0], 5);
    for (i = 0; i < 3; i++) frame();
    push(K_WHITE, 1); CHECK_EQ(ui.screen, SCR_PATTERN);
    for (i = 0; i < 3; i++) frame();
    CHECK(lines > 1000);
    CHECK_EQ(bad_lines, 0);
    CHECK_EQ(rk.lost + rm.lost, 0);
}

/* ================= revision 2 of the control map (docs/controls.md) ================= */
static int cell(const arr_mem_t *x, int part, int step)    /* cell_level as the screen draws it now */
{
    uint8_t held[HELD_SNAP];
    held_snapshot(part == MODEL_PART_DRUM ? R246_PM_DRUM : R246_PM_SYNTH, held);
    return cell_level(x, &ui, part, step, held);
}
static int live_pick(const arr_mem_t *x, int part)          /* what the info line shows as the edited note now */
{
    uint8_t held[HELD_SNAP];
    held_snapshot(part == MODEL_PART_DRUM ? R246_PM_DRUM : R246_PM_SYNTH, held);
    return held_pick(x, part, ui.cursor[part], held);
}
static void hold(int key, int down) { CHECK_EQ(core_key(keycode(key), down), 0); block(); }   /* never consumed */
static int vel_of(const arr_mem_t *x, int step, int pitch)
{
    model_synth_step_t ss;
    int i;
    model_synth_get(&x->m, 0, step, &ss);
    for (i = 0; i < ss.count; i++) if (ss.note[i].pitch == pitch) return ss.note[i].vel;
    return -1;
}

static void test_revision2(void)
{
    arr_mem_t *x = boot(1);
    static const struct { int res, every; } beats[] = { { MODEL_RES_16, 4 }, { MODEL_RES_8, 2 }, { MODEL_RES_32, 8 },
                                                        { MODEL_RES_16T, 6 } };
    int i, k, part;
    model_synth_step_t ss;
    model_drum_step_t ds;
    /* beat emphasis: the first step of each beat, counted from step 1 of the part, across pages, for both parts */
    for (part = 0; part < MODEL_PARTS; part++)
        for (i = 0; i < 4; i++) {
            model_set_part_len(&x->m, 0, part, 64);
            model_set_part_res(&x->m, 0, part, beats[i].res);
            for (k = 0; k < 64; k++) CHECK_EQ(beat_start(x, part, k), k % beats[i].every == 0);
        }
    model_set_part_res(&x->m, 0, 0, MODEL_RES_16); model_set_part_res(&x->m, 0, 1, MODEL_RES_16);
    model_set_part_len(&x->m, 0, 0, 16); model_set_part_len(&x->m, 0, 1, 16);
    /* velocity -> brightness, 4 bands of VEL_BAND */
    CHECK_EQ(VEL_BAND, 32);
    CHECK_EQ(vel_level(1), 0); CHECK_EQ(vel_level(32), 0); CHECK_EQ(vel_level(33), 1); CHECK_EQ(vel_level(64), 1);
    CHECK_EQ(vel_level(65), 2); CHECK_EQ(vel_level(96), 2); CHECK_EQ(vel_level(97), 3); CHECK_EQ(vel_level(127), 3);

    /* synth: step 1 E4 40 then C4 100 (stored in that order), step 2 E4 120, step 3 G4 80 */
    model_synth_add_note(&x->m, 0, 0, 64, 40, 1); model_synth_add_note(&x->m, 0, 0, 60, 100, 1);
    model_synth_add_note(&x->m, 0, 1, 64, 120, 1); model_synth_add_note(&x->m, 0, 2, 67, 80, 1);
    CHECK_EQ(ui.rec, REC_OFF);
    turn(K_BLUE, 5, 0);                                         /* the cursor away from step 1 */
    CHECK_EQ(cell(x, 0, 0), 3); CHECK_EQ(cell(x, 0, 1), 3); CHECK_EQ(cell(x, 0, 2), 2); CHECK_EQ(cell(x, 0, 3), CELL_EMPTY);
    turn(K_BLUE, -5, 0); push(K_WHITE, 0);                     /* cursor on step 1, focus on E4 (slot 0, vel 40) */
    CHECK_EQ(ui.focus[0], 0);
    CHECK_EQ(cell(x, 0, 0), 1);                                 /* the focused note's brightness */
    push(K_WHITE, 0); CHECK_EQ(ui.focus[0], 1);                 /* focus C4 (100): a note that will not be held */

    /* the filter (record OFF): hold E4 (key 11 = 53 + 11); the cell shows the held note, not the focused C4 */
    hold(11, 1);
    CHECK_EQ(held_n, 1); CHECK(held_has(11)); CHECK_EQ(held_pitch[11], 64);
    CHECK_EQ(cell(x, 0, 0), 1);                                 /* E4 40, although C4 100 is focused */
    CHECK_EQ(cell(x, 0, 1), 3);                                 /* E4 120 */
    CHECK_EQ(cell(x, 0, 2), CELL_DIM);                          /* G4 only: hidden (a faint dash) */
    CHECK_EQ(cell(x, 0, 3), CELL_EMPTY);                        /* empty stays empty */
    CHECK_EQ(live_pick(x, 0), 64);
    /* hold + green / white / red: only E4; the focus moves to it; red is the step's chance */
    turn(K_GREEN, 5, 0); turn(K_WHITE, 2, 0);
    CHECK_EQ(vel_of(x, 0, 64), 45); CHECK_EQ(vel_of(x, 0, 60), 100);
    model_synth_get(&x->m, 0, 0, &ss);
    CHECK_EQ(ss.note[0].len, 3); CHECK_EQ(ss.note[1].len, 1);
    push(K_WHITE, 0);                                           /* (move the focus off E4 again) */
    turn(K_RED, -1, 0);
    CHECK_EQ(model_step_chance(&x->m, 0, 0, 0), 95); CHECK_EQ(ui.focus[0], 0);   /* focus = E4's slot */
    turn(K_RED, 1, 0);
    /* hold + blue: the cursor moves, no toast, no edit */
    last_toast[0] = 0;
    turn(K_BLUE, 1, 0); CHECK_EQ(ui.cursor[0], 1); CHECK_EQ(last_toast[0], 0);
    CHECK_EQ(vel_of(x, 1, 64), 120);
    turn(K_BLUE, -1, 0);
    hold(11, 0);
    CHECK_EQ(held_n, 0); CHECK(!held_has(11));
    CHECK_EQ(cell(x, 0, 2), 2);                                 /* the full view again */

    /* release, then turn: the normal focus edit (all notes with focus ALL), not the released note */
    CHECK_EQ(ui.focus[0], FOCUS_ALL);                         /* (the blue turns above reset the focus) */
    turn(K_GREEN, 1, 0);
    CHECK_EQ(vel_of(x, 0, 64), 46); CHECK_EQ(vel_of(x, 0, 60), 101);
    /* the held notes are taken at the turn: a release before the block still edits the held note */
    core_key(keycode(11), 1); block();
    seq_turn(mode(), K_GREEN, 2 * DETENT, 0);
    core_key(keycode(11), 0);
    block();
    CHECK_EQ(vel_of(x, 0, 64), 48); CHECK_EQ(vel_of(x, 0, 60), 101);

    /* chords: hold C4 then E4: E4 (the last pressed) is edited, and the info line names E4 */
    hold(7, 1); hold(11, 1);
    CHECK_EQ(live_pick(x, 0), 64);
    turn(K_GREEN, 1, 0);
    CHECK_EQ(vel_of(x, 0, 64), 49); CHECK_EQ(vel_of(x, 0, 60), 101); CHECK_EQ(ui.focus[0], 0);
    /* release the last pressed (E4), C4 stays held: C4 is edited and named */
    hold(11, 0);
    CHECK_EQ(live_pick(x, 0), 60);
    turn(K_GREEN, 1, 0);
    CHECK_EQ(vel_of(x, 0, 64), 49); CHECK_EQ(vel_of(x, 0, 60), 102); CHECK_EQ(ui.focus[0], 1);
    /* the last pressed (G4) is not in the step but C4 is: C4 */
    hold(14, 1);
    CHECK_EQ(live_pick(x, 0), 60);
    last_toast[0] = 0;
    turn(K_GREEN, 1, 0);
    CHECK_EQ(vel_of(x, 0, 60), 103); CHECK_EQ(last_toast[0], 0);
    CHECK_EQ(cell(x, 0, 2), 2);                                 /* the filter: G4's step is lit now (held) */
    hold(7, 0);
    /* only G4 held, not in step 1: nothing changes, the toast; green, white and red */
    CHECK_EQ(live_pick(x, 0), HELD_ABSENT);
    turn(K_GREEN, 5, 0); CHECK(strstr(last_toast, "note not in step") != 0);
    last_toast[0] = 0; turn(K_WHITE, 3, 0); CHECK(strstr(last_toast, "note not in step") != 0);
    last_toast[0] = 0; turn(K_RED, -2, 0); CHECK(strstr(last_toast, "note not in step") != 0);
    CHECK_EQ(vel_of(x, 0, 64), 49); CHECK_EQ(vel_of(x, 0, 60), 103); CHECK_EQ(model_step_chance(&x->m, 0, 0, 0), 100);
    model_synth_get(&x->m, 0, 0, &ss); CHECK_EQ(ss.note[0].len, 3); CHECK_EQ(ss.note[1].len, 1);
    /* two held keys, neither in step 1 (G4, then A4): the same, the toast and no change */
    hold(16, 1);
    CHECK_EQ(live_pick(x, 0), HELD_ABSENT);
    last_toast[0] = 0; turn(K_GREEN, 5, 0); CHECK(strstr(last_toast, "note not in step") != 0);
    last_toast[0] = 0; turn(K_WHITE, 2, 0); CHECK(strstr(last_toast, "note not in step") != 0);
    CHECK_EQ(vel_of(x, 0, 64), 49); CHECK_EQ(vel_of(x, 0, 60), 103);
    model_synth_get(&x->m, 0, 0, &ss); CHECK_EQ(ss.count, 2); CHECK_EQ(ss.note[0].len, 3); CHECK_EQ(ss.note[1].len, 1);
    hold(16, 0);
    hold(14, 0);
    CHECK_EQ(live_pick(x, 0), HELD_NONE);
    /* Shift + key selects and is not a held note */
    shift(1); CHECK_EQ(core_key(keycode(2), 1), 1); CHECK_EQ(held_n, 0); CHECK_EQ(core_key(keycode(2), 0), 1); shift(0);
    select_key(0); CHECK_EQ(engine_edit_pattern(&x->eng), 0);

    /* STEP: a held key writes its note (velocity 100); the turn edits it right away; no filter */
    push(K_GREEN, 0); CHECK_EQ(ui.rec, REC_STEP);
    turn(K_BLUE, 5, 0); CHECK_EQ(ui.cursor[0], 5);
    hold(16, 1);                                                /* A4 (69) written on step 6 */
    CHECK_EQ(vel_of(x, 5, 69), 100);
    CHECK_EQ(cell(x, 0, 2), 2);                                 /* no filter while recording */
    turn(K_GREEN, -20, 0);
    CHECK_EQ(vel_of(x, 5, 69), 80);
    hold(16, 0);
    CHECK_EQ(ui.cursor[0], 6);
    /* STEP with two notes in the step: hold C4, then E4 (both written at 100); a turn edits only the last pressed (E4);
     * E4 released, C4 still held: only C4. The held-note edit works in OFF and STEP (held_edit_on), the filter in OFF
     * only (docs/controls.md revision 2). */
    hold(7, 1); hold(11, 1);
    CHECK_EQ(vel_of(x, 6, 60), 100); CHECK_EQ(vel_of(x, 6, 64), 100); CHECK_EQ(ui.cursor[0], 6);
    CHECK_EQ(cell(x, 0, 2), 2);                                 /* no filter in STEP */
    turn(K_GREEN, -2, 0);
    CHECK_EQ(vel_of(x, 6, 64), 98); CHECK_EQ(vel_of(x, 6, 60), 100);
    hold(11, 0); CHECK_EQ(ui.cursor[0], 6);                     /* C4 still held: no advance */
    turn(K_GREEN, -1, 0);
    CHECK_EQ(vel_of(x, 6, 60), 99); CHECK_EQ(vel_of(x, 6, 64), 98);
    hold(7, 0); CHECK_EQ(ui.cursor[0], 7);
    /* STEP, a second held key whose note is not in the step: C4 held on step 7 (written again at 100), blue to step 8,
     * G4 held there (written), blue back to step 7: G4, the last pressed, is not in step 7, C4 is: the turn edits C4
     * only, no toast */
    turn(K_BLUE, -1, 0); CHECK_EQ(ui.cursor[0], 6);
    hold(7, 1); CHECK_EQ(vel_of(x, 6, 60), 100);
    turn(K_BLUE, 1, 0); CHECK_EQ(ui.cursor[0], 7);
    hold(14, 1); CHECK_EQ(vel_of(x, 7, 67), 100);
    turn(K_BLUE, -1, 0); CHECK_EQ(ui.cursor[0], 6);
    CHECK_EQ(live_pick(x, 0), 60);
    last_toast[0] = 0;
    turn(K_GREEN, -3, 0);
    CHECK_EQ(vel_of(x, 6, 60), 97); CHECK_EQ(vel_of(x, 6, 64), 98); CHECK_EQ(vel_of(x, 7, 67), 100);
    CHECK_EQ(last_toast[0], 0);
    hold(14, 0); hold(7, 0);
    CHECK_EQ(ui.cursor[0], 6);
    /* LIVE: hold + turn is the normal focus edit, no filter, the info line does not name the key */
    push(K_GREEN, 0); CHECK_EQ(ui.rec, REC_LIVE);
    turn(K_BLUE, -6, 0);                                        /* step 1, focus ALL */
    hold(11, 1);
    CHECK_EQ(cell(x, 0, 2), 2);
    turn(K_GREEN, 1, 0);
    CHECK_EQ(vel_of(x, 0, 64), 50); CHECK_EQ(vel_of(x, 0, 60), 104);   /* both (ALL) */
    hold(11, 0);
    push(K_GREEN, 0); CHECK_EQ(ui.rec, REC_OFF);

    /* drums: step 1 pad 1 100 + pad 4 20, step 2 pad 4 70 */
    fcore_set_mode(R246_PM_DRUM); block();
    model_drum_set_hit(&x->m, 0, 0, 0, 100, 0); model_drum_set_hit(&x->m, 0, 0, 3, 20, 0);
    model_drum_set_hit(&x->m, 0, 1, 3, 70, 0);
    ui.focus[1] = FOCUS_NONE;
    CHECK_EQ(cell(x, 1, 0), 3); CHECK_EQ(cell(x, 1, 1), 2); CHECK_EQ(cell(x, 1, 2), CELL_EMPTY);
    ui.focus[1] = 3;
    CHECK_EQ(cell(x, 1, 0), 0);                                 /* the focused pad's hit */
    ui.focus[1] = 0;                                            /* focus pad 1; hold pad 4: the cell shows pad 4 */
    hold(3, 1);
    CHECK_EQ(cell(x, 1, 0), 0); CHECK_EQ(cell(x, 1, 1), 2); CHECK_EQ(cell(x, 1, 2), CELL_EMPTY);
    turn(K_WHITE, 2, 0); turn(K_GREEN, 10, 0);
    model_drum_get(&x->m, 0, 0, &ds);
    CHECK_EQ(ds.offset[3], 2); CHECK_EQ(ds.vel[3], 30); CHECK_EQ(ds.offset[0], 0); CHECK_EQ(ds.vel[0], 100);
    CHECK_EQ(ui.focus[1], 3);
    hold(3, 0);
    hold(9, 1);                                                 /* pad 10: not in step 1 */
    last_toast[0] = 0;
    turn(K_GREEN, 5, 0);
    CHECK(strstr(last_toast, "note not in step") != 0);
    model_drum_get(&x->m, 0, 0, &ds); CHECK_EQ(ds.vel[9], 0); CHECK_EQ(ds.vel[3], 30);
    CHECK_EQ(cell(x, 1, 0), CELL_DIM); CHECK_EQ(cell(x, 1, 1), CELL_DIM);   /* neither step has pad 10 */
    hold(9, 0);
    CHECK_EQ(held_n, 0);
    CHECK_EQ(taken[0] | taken[1], 0);
    for (i = 0; i < 3; i++) frame();
    CHECK_EQ(bad_lines, 0);
    fcore_set_mode(R246_PM_SYNTH); block();
}

/* ================= SEQ off (arranger.c SEQ OFF) ================= */
#define FINGER ((uintptr_t)0x5000)                            /* another sequencer's player object */
static void seq_key_press(int on)                             /* the SEQ key as R246 handles it: flag, set_enabled */
{
    CHECK_EQ(core_key(0x15, 1), 0); CHECK_EQ(core_key(0x15, 0), 0);   /* never ours */
    fcore_set_seq(mode(), r246_player(mode()), on);
    if (!on && r246_player(mode()) == (uintptr_t)&player) p_release(0);   /* set_enabled(0): that player's stop */
}
static void settle_off(void) { blocks_n(SEQ_OFF_BLOCKS); }   /* the debounce: SEQ off acts after this many blocks */
static void settle_shown(int n)                               /* n blocks with frames: our screen stays shown */
{
    int i;
    for (i = 0; i < n; i++) { if (i % 64 == 0) frame(); block(); }
    frame();
}
static long frame_bright(void) { long b0 = bright_lines, l0 = lines; frame(); CHECK(lines > l0); return bright_lines - b0; }
static long frame_band(void) { long b0 = band_lines, l0 = lines; frame(); CHECK(lines > l0); return band_lines - b0; }
static void demo_song(arr_mem_t *x)                           /* a long synth note and a drum hit on every step */
{
    int i;
    model_synth_add_note(&x->m, 0, 0, 60, 100, 16);
    for (i = 0; i < 16; i++) model_drum_set_hit(&x->m, 0, i, 2, 100, 0);
}
static void play_held(arr_mem_t *x)                           /* playing, with OP-1 and MIDI notes on */
{
    push(K_RED, 0); blocks_n(10);
    CHECK(engine_playing(&x->eng)); CHECK(fcore_held_count() > 0); CHECK(fcore_midi_held_count() > 0);
}
static void all_off(void)
{
    CHECK_EQ(fcore_held_count(), 0); CHECK_EQ(fcore_midi_held_count(), 0);
    CHECK_EQ(fcore_violations, 0); CHECK_EQ(fcore_stray_off, 0); CHECK_EQ(fcore_midi_stray_off, 0);
}
static uint32_t note_ons(const arr_mem_t *x) { const route_stats_t *st = route_stats(&x->rt); return st->op1_on + st->midi_on; }

static void test_seq_off_stops(void)                          /* SEQ off while playing: stop, every note off */
{
    arr_mem_t *x = boot(1);
    uint32_t n0;
    demo_song(x);
    play_held(x);
    CHECK(frame_bright() > 0);
    /* a real SEQ off: silent from the first block (the player's stop released the notes, no note-on goes out), stopped
     * after SEQ_OFF_BLOCKS blocks */
    seq_key_press(0);
    n0 = note_ons(x);
    blocks_n(SEQ_OFF_BLOCKS - 1);
    CHECK(seq_off()); CHECK(!was_off); CHECK(engine_playing(&x->eng));
    CHECK_EQ(note_ons(x), n0); all_off();
    block();
    CHECK(was_off); CHECK(!engine_playing(&x->eng));
    all_off();
    blocks_n(200);                                            /* stays stopped, nothing sounds */
    CHECK(!engine_playing(&x->eng)); all_off();
    /* no start while off: red push, tape PLAY, REC + PLAY, MIDI START */
    CHECK_EQ(core_key(KEY_PUSH3, 1), 0); block(); CHECK_EQ(core_key(KEY_PUSH3, 0), 0); block();
    tape(1); block(); CHECK(!engine_playing(&x->eng)); tape(0); block();
    rec_play(1); block(); CHECK(!engine_playing(&x->eng)); rec_stop();
    seq_midi_start(); block(); CHECK(!engine_playing(&x->eng));
    all_off();
    CHECK_EQ(rk.lost + rm.lost, 0);
}

/* a synth <-> drum switch as R246 makes it: the old player's reset, the notes reset, the mode word, both players' stop */
static void switch_mode(int m)
{
    p_release(0); fcore_notes_reset(); event(OP1_EV_NOTES_RESET, 0); fcore_set_mode(m); p_release(0); block();
}

/* selecting a sequencer as R246 does it (r246.h, the selection window): set_enabled(0) (the byte 0, the current
 * player's stop), `pre` blocks (the SQLite write, the new type's player()), create_player (the old player's stop, the
 * store of the new one), `post` blocks, set_enabled(1) */
static void select_seq(uintptr_t p, int pre, int post)
{
    uintptr_t old = r246_player(mode());
    fcore_set_seq(mode(), old, 0);
    if (old == (uintptr_t)&player) p_release(0);
    blocks_n(pre);
    if (old == (uintptr_t)&player) p_release(0);
    fcore_set_seq(mode(), p, 0);
    blocks_n(post);
    fcore_set_seq(mode(), p, 1);
    block();
}

static void test_seq_off_select(void)                         /* the selection window is not SEQ off (debounce) */
{
    arr_mem_t *x = boot(1);
    uint32_t t0;
    demo_song(x);
    /* the arranger in both modes, playing; in drum mode another type replaces it there: the byte reads 0 with the
     * arranger in the slot for SEQ_OFF_BLOCKS - 1 blocks (the longest window that does not count as SEQ off) */
    play_held(x);
    switch_mode(R246_PM_DRUM);
    t0 = engine_now(&x->eng);
    select_seq(FINGER, SEQ_OFF_BLOCKS - 1, 0);
    CHECK(!seq_off()); CHECK(!was_off); CHECK(engine_playing(&x->eng));   /* still the synth sequencer: plays on */
    CHECK(engine_now(&x->eng) > t0);                                      /* no restart: the position went on */
    blocks_n(100); CHECK(fcore_held_count() > 0);                         /* sounding again (drums on the kit) */
    /* the arranger selected as the drum sequencer while it plays (it is the synth one): the byte reads 0 after the
     * store, before set_enabled(1) */
    t0 = engine_now(&x->eng);
    select_seq((uintptr_t)&player, 3, SEQ_OFF_BLOCKS - 1);
    CHECK(!seq_off()); CHECK(engine_playing(&x->eng)); CHECK(engine_now(&x->eng) > t0);
    blocks_n(100); CHECK(fcore_held_count() > 0);
    /* the same window one block longer is SEQ off: it stops */
    select_seq(FINGER, SEQ_OFF_BLOCKS, 0);
    CHECK(!engine_playing(&x->eng));
    switch_mode(R246_PM_SYNTH);
    all_off();
}

static void test_seq_off_keys(void)                           /* SEQ off: keys pass through, no edit, no record */
{
    arr_mem_t *x = boot(1);
    int ep, c0, i;
    uint8_t h0, h1;
    push(K_GREEN, 0); CHECK_EQ(ui.rec, REC_STEP);             /* STEP armed before SEQ off */
    ep = engine_edit_pattern(&x->eng); c0 = ui.cursor[0];
    seq_key_press(0); settle_off();
    /* keyboard keys: never consumed, the player's key_down not called (tokens stay 0), nothing recorded */
    for (i = 0; i < 24; i++) { CHECK_EQ(core_key(keycode(i), 1), 0); block(); CHECK_EQ(core_key(keycode(i), 0), 0); block(); }
    CHECK_EQ(tok_n[1], 0);
    for (i = 0; i < 16; i++) CHECK_EQ(synth_notes(x, 0, i), 0);
    CHECK_EQ(ui.cursor[0], c0);
    /* Shift + key: not a pattern select, not a Scale shortcut */
    shift(1); CHECK_EQ(core_key(keycode(3), 1), 0); CHECK_EQ(core_key(keycode(3), 0), 0); shift(0); block();
    CHECK_EQ(seq_shift_wants(3), 0);
    CHECK_EQ(engine_edit_pattern(&x->eng), ep);
    /* pushes, lift / drop / scissors, turns: nothing */
    for (i = 0; i < 4; i++) { CHECK_EQ(core_key(KEY_PUSH0 + i, 1), 0); block(); CHECK_EQ(core_key(KEY_PUSH0 + i, 0), 0); block(); }
    CHECK_EQ(core_key(KEY_LIFT, 1), 0); CHECK_EQ(core_key(KEY_LIFT, 0), 0);
    CHECK_EQ(core_key(KEY_DROP, 1), 0); CHECK_EQ(core_key(KEY_DROP, 0), 0);
    CHECK_EQ(core_key(KEY_SCISSORS, 1), 0); CHECK_EQ(core_key(KEY_SCISSORS, 0), 0); block();
    turn(K_BLUE, 3, 0); turn(K_GREEN, 2, 1); turn(K_RED, 1, 1);
    CHECK_EQ(ui.cursor[0], c0); CHECK_EQ(ui.dialog, DLG_NONE); CHECK_EQ(ui.screen, SCR_PATTERN);
    CHECK_EQ(engine_edit_pattern(&x->eng), ep); CHECK_EQ(x->eng.mode, ENGINE_MODE_PATTERN);
    CHECK(!engine_playing(&x->eng));
    CHECK_EQ(taken[0] | taken[1], 0);
    /* a push consumed with SEQ on keeps its pair when SEQ goes off before the release */
    seq_key_press(1); block();
    CHECK_EQ(core_key(KEY_PUSH0, 1), 1); block(); seq_key_press(0); settle_off();
    CHECK_EQ(core_key(KEY_PUSH0, 0), 1);
    CHECK_EQ(taken[0] | taken[1], 0);
    /* in-flight pushes: key() saw SEQ on and posted, but the post becomes visible to the audio thread only after the
     * debounced SEQ off (the producer's head store lands late: modelled by holding the ring's head back). The tick
     * drops them: the green push does not toggle the record mode, the red push does not start. */
    seq_key_press(1); block();
    CHECK_EQ(ui.rec, REC_STEP);
    h0 = rk.head;
    CHECK_EQ(core_key(KEY_PUSH0 + K_GREEN, 1), 1); CHECK_EQ(core_key(KEY_PUSH0 + K_RED, 1), 1);
    h1 = rk.head; CHECK_EQ((uint8_t)(h1 - h0) & (RING - 1), 2);
    rk.head = h0;                                             /* posted, not yet visible */
    seq_key_press(0); settle_off(); CHECK(was_off);
    rk.head = h1; block();                                    /* visible now: drained and dropped */
    CHECK_EQ(rk.tail, h1);
    CHECK_EQ(ui.rec, REC_STEP); CHECK(!engine_playing(&x->eng));
    CHECK_EQ(core_key(KEY_PUSH0 + K_GREEN, 0), 1); CHECK_EQ(core_key(KEY_PUSH0 + K_RED, 0), 1);   /* still paired */
    CHECK_EQ(taken[0] | taken[1], 0);
    /* the same for a blue turn and a keyboard note (STEP armed): posted with SEQ on, visible only after the debounced
     * SEQ off, dropped: the cursor stays and nothing is written. Frames are drawn while it settles, so the screen
     * counts as shown and STEP would record the note. */
    seq_key_press(1); block(); frame();
    CHECK_EQ(ui.rec, REC_STEP);
    c0 = ui.cursor[0]; CHECK_EQ(synth_notes(x, 0, c0), 0);
    h0 = rk.head;
    seq_turn(mode(), K_BLUE, DETENT, 0);
    CHECK_EQ(core_key(keycode(7), 1), 0);                    /* C4: the player's token, the note stage posts the note */
    h1 = rk.head; CHECK_EQ((uint8_t)(h1 - h0) & (RING - 1), 2);
    rk.head = h0;
    seq_key_press(0); settle_shown(SEQ_OFF_BLOCKS); CHECK(was_off); CHECK(step_recording());
    rk.head = h1; block();
    CHECK_EQ(rk.tail, h1);
    CHECK_EQ(ui.cursor[0], c0); CHECK_EQ(synth_notes(x, 0, c0), 0);
    CHECK_EQ(x->rec.held[0] | x->rec.held[1] | x->rec.held[2] | x->rec.held[3], 0);
    CHECK_EQ(core_key(keycode(7), 0), 0); block();
    CHECK_EQ(ui.cursor[0], c0);
    /* key-ups close what the recorder started before SEQ off: a synth key (EV_SYN_OFF) and a drum pad (EV_KB_UP),
     * written in STEP with SEQ on and released after the debounced SEQ off, end the step chord: the cursor moves on */
    seq_key_press(1); block(); frame();
    CHECK_EQ(core_key(keycode(7), 1), 0); block();
    CHECK_EQ(synth_notes(x, 0, c0), 1);
    seq_key_press(0); settle_shown(SEQ_OFF_BLOCKS); CHECK(was_off);
    CHECK_EQ(core_key(keycode(7), 0), 0); block();
    CHECK_EQ(ui.cursor[0], c0 + 1);
    CHECK_EQ(x->rec.held[0] | x->rec.held[1] | x->rec.held[2] | x->rec.held[3], 0);
    seq_key_press(1); block();
    fcore_set_mode(R246_PM_DRUM); block(); frame();
    {
        int c1 = ui.cursor[1];
        model_drum_step_t d;
        CHECK_EQ(core_key(keycode(4), 1), 0); block();
        model_drum_get(&x->m, 0, c1, &d); CHECK_EQ(d.vel[4], RECORD_STEP_VEL);
        seq_key_press(0); settle_shown(SEQ_OFF_BLOCKS); CHECK(was_off);
        CHECK_EQ(core_key(keycode(4), 0), 0); block();
        CHECK_EQ(ui.cursor[1], c1 + 1);
        CHECK_EQ(x->rec.held[0] | x->rec.held[1] | x->rec.held[2] | x->rec.held[3], 0);
        /* in flight across SEQ off, dropped: a pad hit in STEP (EV_DRUM_ON), Shift + key (EV_SELECT) and scissors
         * (EV_TOOL): no hit, the same pattern, no dialog; the consumed presses keep their pairs */
        seq_key_press(1); block(); frame();
        c1 = ui.cursor[1];
        h0 = rk.head;
        CHECK_EQ(core_key(keycode(5), 1), 0);
        shift(1); CHECK_EQ(core_key(keycode(9), 1), 1); shift(0);
        CHECK_EQ(core_key(KEY_SCISSORS, 1), 1);
        h1 = rk.head; CHECK_EQ((uint8_t)(h1 - h0) & (RING - 1), 3);
        rk.head = h0;
        seq_key_press(0); settle_shown(SEQ_OFF_BLOCKS); CHECK(was_off); CHECK(step_recording());
        rk.head = h1; block();
        CHECK_EQ(rk.tail, h1);
        model_drum_get(&x->m, 0, c1, &d); CHECK_EQ(d.vel[5], 0);
        CHECK_EQ(x->rec.held[0] | x->rec.held[1] | x->rec.held[2] | x->rec.held[3], 0);
        CHECK_EQ(engine_edit_pattern(&x->eng), ep); CHECK_EQ(ui.dialog, DLG_NONE);
        CHECK_EQ(core_key(keycode(5), 0), 0);
        CHECK_EQ(core_key(keycode(9), 0), 1); CHECK_EQ(core_key(KEY_SCISSORS, 0), 1);
        block();
        CHECK_EQ(ui.cursor[1], c1); CHECK_EQ(taken[0] | taken[1], 0);
    }
    seq_key_press(1); block();
    fcore_set_mode(R246_PM_SYNTH); block(); frame();
    CHECK_EQ(ui.rec, REC_STEP);
    /* the same pushes drained with SEQ on are applied (the control for the case above) */
    seq_key_press(1); block();
    push(K_GREEN, 0); CHECK_EQ(ui.rec, REC_LIVE);
    push(K_GREEN, 0); CHECK_EQ(ui.rec, REC_OFF);
    all_off();
}

static void test_seq_off_screen(void)                         /* dim while off, normal again when on */
{
    arr_mem_t *x = boot(1);
    int i;
    demo_song(x);
    play_held(x);
    key_tap(KEY_SCISSORS); block(); CHECK_EQ(ui.dialog, DLG_CLEAR);
    CHECK(frame_bright() > 0); CHECK(frame_band() > 0);      /* (the oracle box sees the full screen's lines) */
    seq_key_press(0); block();
    CHECK_EQ(frame_bright(), 0); CHECK_EQ(frame_band(), 0);  /* dim at once: the live byte, as the core's OFF text */
    /* frames while it settles (the screen stays shown, so the screen-left path does not close the dialog): the dialog
     * stays open through the debounce and closes (no) on the debounced off edge (ui_left) */
    settle_shown(SEQ_OFF_BLOCKS - 2);
    CHECK(shown()); CHECK(!was_off); CHECK_EQ(ui.dialog, DLG_CLEAR);
    block();
    CHECK(was_off); CHECK_EQ(ui.dialog, DLG_NONE);
    CHECK(!model_pattern_empty(&x->m, 0));
    for (i = 0; i < 3; i++) CHECK_EQ(frame_bright(), 0);     /* every line at or below the SEQ-off grey */
    CHECK_EQ(frame_band(), 0);                                /* nothing in the core's OFF text */
    shift(1); CHECK_EQ(frame_bright(), 0); CHECK_EQ(frame_band(), 0); shift(0);   /* the Shift page too */
    push(K_RED, 1); CHECK_EQ(ui.screen, SCR_PATTERN);         /* (ignored: still PATTERN) */
    model_song_add(&x->m, 0, 1); model_song_add(&x->m, 0, 2); model_song_add(&x->m, 0, 3);
    ui.screen = SCR_SONG; CHECK_EQ(frame_bright(), 0); CHECK_EQ(frame_band(), 0);   /* SONG and SETTINGS too */
    ui.screen = SCR_SETTINGS; CHECK_EQ(frame_bright(), 0); CHECK_EQ(frame_band(), 0);
    ui.screen = SCR_PATTERN;
    fcore_set_seq(R246_PM_DRUM, (uintptr_t)&player, 0);        /* the drum part's screen, SEQ off in drum mode too */
    fcore_set_mode(R246_PM_DRUM); block(); CHECK_EQ(frame_bright(), 0); CHECK_EQ(frame_band(), 0);
    fcore_set_mode(R246_PM_SYNTH); block(); fcore_set_seq(R246_PM_DRUM, (uintptr_t)&player, 1);
    /* SEQ on: the normal screen; the arranger is stopped and starts the usual way */
    tape(1); block();                                         /* the tape runs from before SEQ on: no start */
    seq_key_press(1); block();
    CHECK(!seq_off()); CHECK(frame_bright() > 0); CHECK(frame_band() > 0);   /* the full screen again */
    blocks_n(20); CHECK(!engine_playing(&x->eng));
    tape(0); block(); tape(1); block(); CHECK(engine_playing(&x->eng));   /* PLAY */
    tape(0); block(); CHECK(!engine_playing(&x->eng));
    rec_play(1); block(); CHECK(engine_playing(&x->eng)); rec_stop();     /* REC + PLAY */
    seq_midi_start(); block(); CHECK(engine_playing(&x->eng));            /* MIDI START */
    push(K_RED, 0); CHECK(!engine_playing(&x->eng));
    push(K_RED, 0); CHECK(engine_playing(&x->eng));                      /* red push */
    push(K_RED, 0);
    all_off();
    CHECK_EQ(bad_lines, 0);
}

static void test_seq_off_modes(void)                          /* a mode switch is not SEQ off; the other mode's sequencer */
{
    arr_mem_t *x = boot(1);
    demo_song(x);
    /* the arranger in both modes: switches (R246: the old player's reset, both players' stop) do not stop it */
    play_held(x);
    switch_mode(R246_PM_DRUM);
    CHECK(!seq_off()); CHECK(engine_playing(&x->eng)); CHECK(frame_bright() > 0);
    switch_mode(R246_PM_SYNTH);
    CHECK(!seq_off()); CHECK(engine_playing(&x->eng));
    /* SEQ off in the drum mode stops it there (the arranger is the drum sequencer too); the synth mode's SEQ is on:
     * back in synth it is on again, stopped */
    switch_mode(R246_PM_DRUM);
    seq_key_press(0); settle_off(); CHECK(seq_off()); CHECK(!engine_playing(&x->eng));
    switch_mode(R246_PM_SYNTH);
    CHECK(!seq_off()); CHECK(!engine_playing(&x->eng)); CHECK(frame_bright() > 0);
    /* D-B: playing in synth with SEQ still off in drum: switching into drum is SEQ off there (muted at once, stopped
     * after the debounce), as pressing SEQ off there would */
    push(K_RED, 0); CHECK(engine_playing(&x->eng));
    switch_mode(R246_PM_DRUM);
    CHECK(seq_off()); all_off();
    blocks_n(SEQ_OFF_BLOCKS - 2); CHECK(engine_playing(&x->eng)); all_off();
    block(); CHECK(!engine_playing(&x->eng)); all_off();
    fcore_set_seq(R246_PM_DRUM, (uintptr_t)&player, 1); switch_mode(R246_PM_SYNTH);
    push(K_RED, 0); CHECK(engine_playing(&x->eng)); push(K_RED, 0);
    /* S40: the arranger is the synth sequencer only; the drum mode has finger. SEQ off there (finger's) does not stop
     * the arranger, and the drum SEQ state does not matter back in synth */
    fcore_set_seq(R246_PM_DRUM, FINGER, 1);
    play_held(x);
    switch_mode(R246_PM_DRUM);
    seq_key_press(0); settle_off();
    CHECK(!seq_off()); CHECK(engine_playing(&x->eng));
    switch_mode(R246_PM_SYNTH);
    CHECK(!seq_off()); CHECK(engine_playing(&x->eng)); CHECK(frame_bright() > 0);
    /* ... SEQ off in synth (its mode) stops it, and it stays off in the drum mode (finger, SEQ on there) */
    seq_key_press(0); settle_off(); CHECK(!engine_playing(&x->eng));
    fcore_set_seq(R246_PM_DRUM, FINGER, 1); switch_mode(R246_PM_DRUM);
    CHECK(seq_off());
    tape(1); block(); CHECK(!engine_playing(&x->eng)); tape(0); block();
    switch_mode(R246_PM_SYNTH);
    /* not the sequencer of either mode (another type selected in both): SEQ off concerns that type only */
    fcore_set_seq(R246_PM_SYNTH, FINGER, 0); fcore_set_seq(R246_PM_DRUM, FINGER, 0); block();
    CHECK(!seq_off());
    fcore_set_seq(R246_PM_SYNTH, (uintptr_t)&player, 1); block();
    CHECK_EQ(fcore_violations, 0); CHECK_EQ(fcore_stray_off, 0); CHECK_EQ(fcore_midi_stray_off, 0);
}

/* the PATTERN Shift page push hints: Shift + blue push deletes the focused note / hit (not "remove page"); every hint
 * fits its encoder column with a gap */
static void test_shift_labels(void)
{
    int part, i;
    CHECK_EQ(strcmp(pat_push_sh[MODEL_PART_SYNTH][0], "PUSH DEL NOTE"), 0);
    CHECK_EQ(strcmp(pat_push_sh[MODEL_PART_DRUM][0], "PUSH DEL HIT"), 0);
    for (part = 0; part < MODEL_PARTS; part++)
        for (i = 0; i < 4; i++) CHECK(tw(pat_push_sh[part][i], TS_HINT) <= COL_W - 6);
    boot(1);
    shift(1); frame(); fcore_set_mode(R246_PM_DRUM); block(); frame(); fcore_set_mode(R246_PM_SYNTH); block(); shift(0);
    CHECK_EQ(bad_lines, 0);
}

/* the start-up phases: no buffer -> one toast; the save loads before the audio thread starts */
static void test_startup(void)
{
    arranger_buf.ptr = 0; arranger_buf.size = 0;
    phase = PH_BOOT; mem = 0; ntoasts = 0;
    event(OP1_EV_SERVICE, 0); event(OP1_EV_SERVICE, 0); block();
    CHECK_EQ(phase, PH_NO_MEMORY_TOLD); CHECK_EQ(ntoasts, 1);
    seq_midi_start(); get_player(); block();
    CHECK_EQ(phase, PH_NO_MEMORY_TOLD);
}

int main(void)
{
    test_startup();
    test_key_pairing_fuzz();
    test_transport();
    test_tokens();
    test_control_map();
    test_revision2();
    test_seq_off_stops();
    test_seq_off_select();
    test_seq_off_keys();
    test_seq_off_screen();
    test_seq_off_modes();
    test_shift_labels();
    return TEST_DONE();
}
