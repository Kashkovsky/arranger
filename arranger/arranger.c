/* arranger: the OP-1 glue of the pattern and song sequencer (plan P6). A kennel feature with a sequencer type for the
 * stock hundekraft 3.2 core: the part of the current mode sounds on the OP-1 and the other part goes out as MIDI
 * (route.c), playback runs from the feature tick (clock.c, engine.c), recording (record.c), saving (store.c). The
 * screen and the controls of docs/controls.md are in screen.c, which this file #includes (one translation unit, so
 * that it shares the glue's state without a header; plugin.json lists arranger.c only for both).
 *
 * THREADS. Every model, engine, recorder and route call runs on the audio thread, in the feature tick (engine.h,
 * route.h glue contract). Every other thread only posts:
 *  - KeyHandler (input, the sequencer type's key / turn, the player's key_down for keyboard keys, the note stage for
 *    keyboard notes): events into ring `rk`;
 *  - USB MIDI in (the player's key_down for MIDI notes, the note stage for MIDI notes): ring `rm`;
 *  - main loop (OP1_EV_SLOT, OP1_EV_DISK), midi_start, midi_raw: request counters (req_t), one producer each;
 *  - the player's stop / reset, OP1_EV_DISK(1), OP1_EV_NOTES_RESET: route_request_release / _notes_reset (route.h).
 * Each ring has one producer context (single-producer single-consumer, no lock). The Gfx thread (screen update,
 * overlay) reads the state without locks; a torn value only draws one odd frame, and every index is clamped there.
 *
 * ONE BLOCK (feature tick, every 64 samples, playing or stopped):
 *  1. route_tick; on ROUTE_RELEASE engine_release_all (route.h glue contract: before any engine tick);
 *  2. mode word change (screen, dialog, step recorder follow), drum kit change (release the drum part, R13), the screen
 *     left (dialog closes), synth slot change (release the synth part, R13), SEQ off (debounced, see SEQ OFF);
 *  3. the posted events: MIDI ring, then key ring;
 *  4. transport: disk stop, MIDI STOP, tape stop, tape start (PLAY, or REC + PLAY), MIDI START. Tape start and
 *     stop come from op1_beat_t (clk_observe), or from op1_tape_transport() while the beat clock does not follow the
 *     tape. MIDI START and STOP are request counters: within one block STOP is applied before START (a STOP then START
 *     pair restarts; a START then STOP pair inside 1.45 ms also restarts, a documented limit).
 *  5. clk_advance, then engine_tick that many times.
 *
 * KEYS (F10, docs/controls.md). A press we consume must have its release consumed too, also when the release comes on
 * another screen. input() sees every key on every screen before kn_seq_key, so the pairing lives there: a press clears
 * a stale taken bit, key() sets the bit of a press it consumes, and input() consumes the release whose bit is set.
 * Encoder pushes come to key() too (the type has no press callback, kennel/kn_seq.c:227-231): every push is consumed
 * on its press and paired like the other keys. Recording to tape is REC + PLAY (the stock tape record); the arranger
 * follows the tape start (docs/controls.md revision 3: holding REC shows the tape view, so a REC + push combination
 * never reaches this screen).
 *
 * SEQ OFF (spec R25, revision 5d). R246 keeps a SEQ on / off byte and a player object per mode (r246.h PlayerManager);
 * a mode switch changes neither, and the player's stop / reset calls alone cannot tell SEQ off from a mode switch
 * (both run them). seq_off() reads true while SEQ is off in the current mode and the arranger is that mode's
 * sequencer, or, when the current mode has another sequencer, while SEQ is off in the other mode whose sequencer it is
 * (per mode: with the arranger in both modes and SEQ off in one, switching into that mode is SEQ off there, D-B).
 * Selecting a sequencer also writes the byte 0 for a while (r246.h, the selection window), so the tick acts on SEQ off
 * only after SEQ_OFF_BLOCKS blocks in a row (was_off, debounced); until then playback runs muted (no note-on goes out;
 * the core's stop already released the sounding notes). While off: playback stops (every note released through the
 * engine and route), no start (glue_start), no recording or edit, key() consumes nothing (R246 does not call the
 * player's key_down either: keys play the instrument), turns do nothing; those key-side checks and the dim screen
 * (drawn in one grey under the core's OFF text, which the core draws from the same live byte) read seq_off() live.
 * SEQ on again: the normal screen; still stopped.
 *
 * MEMORY. One declared buffer (OP1_BIGBUF, min = max = the size the data needs, 429,792 bytes of the 1 MiB pool): the
 * project (model_project_t, 418180 bytes, the on-flash payload), the engine, route, recorder, store (with its 4 KiB
 * chunk buffer), clock and clipboard. The pool is cleared at boot, so the all-zero project is the empty project. The
 * pointer is read on the main loop (first OP1_EV_SERVICE), never at load.
 *
 * START-UP (`phase`): the main loop sets the buffer up and loads the project (PH_LOAD -> PH_READY), the audio thread
 * then sets up route, engine and recorder once (PH_READY -> PH_RUN); nothing is posted before PH_RUN. store_load reads
 * both generations (about 840 KB) in that one service call: a one-time boot cost on the main loop, before the audio
 * thread touches the project (store.h).
 *
 * FILES: on the main loop, from OP1_EV_SERVICE (store_service), with one deliberate exception: OP1_EV_DISK(1) calls
 * store_set_disk_mode(1), which closes a save in progress inside the event, before the host gets the disk (store.h).
 *
 * No raw firmware access except the reads in r246.h; no file I/O, allocation or waiting on the audio thread; drawing
 * goes through the feature overlay's raster (no raw call for it). Imports: kennel/kn_exports.c only.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_feature_seq.h"
#include "op1_feature_midi.h"
#include "op1_feature_tape.h"
#include "seq/seq_text.h"
#include "model.h"
#include "engine.h"
#include "record.h"
#include "route.h"
#include "store.h"
#include "clock.h"
#include "r246.h"

#define BARRIER() __asm__ volatile("" ::: "memory")

/* ---- declared buffer ---- */
typedef struct {
    model_project_t m;
    engine_t eng;
    route_t rt;
    record_t rec;
    store_t st;
    clk_t clk;
    model_pattern_t clip;
} arr_mem_t;
#define ARR_BUF_BYTES ((uint32_t)((sizeof(arr_mem_t) + 31u) & ~31u))
_Static_assert(sizeof(arr_mem_t) <= 512u * 1024u, "the declared buffer is at most 512 KiB");
/* file buffers must be 4-byte aligned: R246's YAFFS asserts on an odd data pointer (te_yflash2.c:600, hardware
 * 2026-12-08). The buffer is 32-byte aligned (op1_plugin.h); the project is read in place at its start, the store's
 * chunk buffer inside store_t (store.h ALIGNMENT). */
_Static_assert(offsetof(arr_mem_t, m) % 4 == 0, "the project is read and written in place: 4-byte aligned");
_Static_assert(offsetof(arr_mem_t, st) % 4 == 0 && (offsetof(arr_mem_t, st) + offsetof(store_t, buf)) % 4 == 0,
               "the store's chunk buffer is 4-byte aligned");
OP1_BIGBUF(arranger_buf, ARR_BUF_BYTES, ARR_BUF_BYTES);

/* start-up phases: the main loop moves BOOT -> NO_MEMORY / LOAD -> READY, the audio thread READY -> RUN */
enum { PH_BOOT = 0, PH_NO_MEMORY, PH_NO_MEMORY_TOLD, PH_LOAD, PH_READY, PH_RUN };
static volatile uint8_t phase;
static arr_mem_t *volatile mem;            /* set by the main loop, before phase PH_LOAD */
static int running(void) { return phase == PH_RUN; }

#define SCREEN_SEQ 0x2D                    /* the sequencer screen slot (kennel/kn_seq.c:26 SEQ_SCREEN_ID) */
#define SHOWN_BLOCKS 200                   /* ~0.3 s without a frame of our screen: it is not shown */
#define SAME_START_BLOCKS 64               /* MIDI START this soon after a start is the same start (tape on START) */
#define TOKEN_BLOCKS 16                    /* a key_down token is good for this many blocks */

static volatile uint8_t disk;              /* disk mode on (main loop) */
static volatile uint8_t selected_since_boot;   /* player() was called: tape PLAY and MIDI START may start playback */
static volatile uint32_t blocks;           /* audio blocks since boot (audio thread) */
static volatile uint32_t edits;            /* project edits (audio thread), saved by the main loop */
static volatile uint32_t shown_at;         /* `blocks` when the Gfx thread last drew our screen */
static volatile uint8_t draw_pending;      /* our screen's update ran this frame: the overlay draws it */
static volatile uint8_t shift_held;        /* KeyHandler (input) */
static volatile int32_t in_screen;         /* KeyHandler (input): the current screen id */
/* held keyboard keys (KeyHandler, input(): every screen, never consumed): the hold-a-note filter and the held-note edit
 * (docs/controls.md revision 2). A synth key's pitch is the post-Scale pitch the note stage saw for it. */
#define NO_PITCH 0xFF
#define HELD_SNAP 8                        /* held notes passed with a turn, most recent first */
static volatile uint8_t held_order[24];    /* keyboard keys 0..23 held (not Shift + key: that selects a pattern), the
                                              most recently pressed first */
static volatile uint8_t held_n;
static volatile uint8_t held_pitch[24];    /* synth: the key's post-Scale pitch, or NO_PITCH */
static volatile uint8_t kb_key;            /* the keyboard key of the last key_down (for the note stage) */

/* the held keys as notes of the mode's part, the most recently pressed first, NO_PITCH after the last: drums the pad
 * (= the key), synth the key's post-Scale pitch (a key whose pitch the note stage has not seen is left out). The turn
 * takes this snapshot on the KeyHandler thread; the screen takes it per frame; screen.c held_pick resolves it. */
static void held_snapshot(int mode, uint8_t out[HELD_SNAP])
{
    int i, n = 0, cnt = held_n;
    for (i = 0; i < cnt && i < 24 && n < HELD_SNAP; i++) {
        int k = held_order[i], note = k >= 24 ? NO_PITCH : mode == R246_PM_DRUM ? k : held_pitch[k];
        if (note != NO_PITCH) out[n++] = (uint8_t)note;
    }
    while (n < HELD_SNAP) out[n++] = NO_PITCH;
}

static void held_press(int k)              /* KeyHandler: k to the front of the order */
{
    int i, j = 0, n = held_n;
    for (i = 0; i < n; i++) if (held_order[i] != k) held_order[j++] = held_order[i];
    for (i = j; i > 0; i--) held_order[i] = held_order[i - 1];
    held_order[0] = (uint8_t)k;
    held_pitch[k] = NO_PITCH;
    held_n = (uint8_t)(j + 1);
}

static void held_release(int k)
{
    int i, j = 0, n = held_n;
    for (i = 0; i < n; i++) if (held_order[i] != k) held_order[j++] = held_order[i];
    held_n = (uint8_t)j;
}

static int held_has(int k)                 /* KeyHandler: key k is held */
{
    int i, n = held_n;
    for (i = 0; i < n && i < 24; i++) if (held_order[i] == k) return 1;
    return 0;
}

static int shown(void) { return (uint32_t)(blocks - shown_at) < SHOWN_BLOCKS; }
static int on_our_screen(void) { return in_screen == SCREEN_SEQ && shown(); }
static int mode_part(int mode) { return mode == R246_PM_DRUM ? MODEL_PART_DRUM : MODEL_PART_SYNTH; }
static void edited(void) { edits = edits + 1; }
static void toast(const char *s) { op1_toast(s); }

/* ---- requests: one producer each, the audio thread takes them ---- */
typedef struct { volatile uint32_t posted; uint32_t seen; } req_t;
static req_t req_midi_start, req_midi_stop, req_disk_stop, req_slot;
static void req_post(req_t *q) { q->posted = q->posted + 1; }
static int req_take(req_t *q) { uint32_t p = q->posted; if (p == q->seen) return 0; q->seen = p; return 1; }

/* ---- event rings (one producer context each; the audio thread consumes) ---- */
enum {
    EV_PRESS = 1,        /* a: knob, s: shift, m: mode */
    EV_TURN,             /* a: knob, d: delta, s, m, held: the held notes at the turn (held_snapshot) */
    EV_SELECT,           /* a: keyboard key 0..23 (Shift + key) */
    EV_TOOL,             /* a: key code lift 0x0A / drop 0x0B / scissors 0x0C */
    EV_STOP,             /* STOP key */
    EV_SYN_ON,           /* a: pitch (after Scale), b: velocity, s: 1 keyboard / 0 MIDI */
    EV_SYN_OFF,          /* a: pitch, s */
    EV_DRUM_ON,          /* a: pad, s */
    EV_KB_UP             /* a: keyboard key 0..23 released */
};
typedef struct { uint8_t type, a, b, s, m; int16_t d; uint8_t held[HELD_SNAP]; } ev_t;
#define RING 64
typedef struct { volatile uint8_t head, tail; uint8_t lost; ev_t e[RING]; } ring_t;
static ring_t rk, rm;

static void post(ring_t *q, int type, int a, int b, int d, int s, int m, const uint8_t *held)
{
    uint8_t h = q->head, n = (uint8_t)((h + 1) & (RING - 1));
    ev_t *e;
    int i;
    if (!running()) return;
    if (n == q->tail) { q->lost++; return; }
    e = &q->e[h];
    e->type = (uint8_t)type; e->a = (uint8_t)a; e->b = (uint8_t)b; e->s = (uint8_t)s; e->m = (uint8_t)m;
    e->d = (int16_t)(d > 32767 ? 32767 : d < -32768 ? -32768 : d);
    for (i = 0; i < HELD_SNAP; i++) e->held[i] = held ? held[i] : NO_PITCH;
    BARRIER();
    q->head = n;
}
static void post_key(int type, int a) { post(&rk, type, a, 0, 0, 0, 0, 0); }
static void post_ui(int type, int a, int d, int shift, int mode, const uint8_t *held)
{
    post(&rk, type, a, 0, d, shift != 0, mode, held);
}
static void post_note(int kb, int type, int a, int b) { post(kb ? &rk : &rm, type, a, b, 0, kb, 0, 0); }

static int take(ring_t *q, ev_t *out)
{
    uint8_t t = q->tail;
    if (t == q->head) return 0;
    BARRIER();
    *out = q->e[t];
    BARRIER();
    q->tail = (uint8_t)((t + 1) & (RING - 1));
    return 1;
}

/* ---- audio-thread glue state ---- */
static int32_t last_mode, last_kit;
static int last_transport;
static uint32_t started_at;                /* `blocks` at the last start */
static uint8_t was_shown;

/* playback start (start control, tape PLAY, MIDI START); a running playback restarts only for MIDI START */
static int glue_start(arr_mem_t *x, int restart);
static void glue_stop(arr_mem_t *x);
static int seq_off(void);                  /* SEQ OFF: any thread (R246 reads only), live */
/* SEQ OFF debounce: the selection window (r246.h) is the KeyHandler thread's SQLite write plus the new type's
 * player() (a kennel type's first call loads its SQLite table). The audio thread preempts that thread, so the window
 * lasts as many blocks as those flash operations take; no hardware timing exists, so the bound is a generous estimate:
 * a synced SQLite write on NAND flash is some 10 to 100 ms, more when the file system collects garbage. 0.5 s (344
 * blocks of 1.45 ms) covers that several times. The cost is small because playback is muted from the first block that
 * reads off (glue_emit), and the SEQ press or mode switch calls the player's stop, which releases the sounding notes:
 * a real SEQ off silences the arranger at once; only the stop itself (playhead to step 1, STOP on the screen) comes
 * 0.5 s later, and SEQ off then on again within 0.5 s keeps it playing. */
#define SEQ_OFF_BLOCKS 344
static uint16_t off_run;                   /* audio thread: blocks in a row with seq_off() (saturates) */
static uint8_t was_off;                    /* audio thread: the per-block debounced snapshot, off_run reached it */

/* KeyHandler codes (kennel/kn_ccmap.c, plugins/undo/undo.c) */
#define KEY_LIFT     0x0A
#define KEY_DROP     0x0B
#define KEY_SCISSORS 0x0C
#define KEY_STOP     0x23
#define KEY_SHIFT    0x26
#define KEY_PUSH0    0x3B                  /* encoder pushes 0x3B..0x3E: blue, green, white, red */
#define KEY_PUSH3    0x3E

/* ---- the screen and the control map (docs/controls.md) ---- */
#include "screen.c"

static int glue_start(arr_mem_t *x, int restart)
{
    if (was_off) return 0;                 /* SEQ OFF: no start (red push, tape PLAY or REC + PLAY, MIDI START) */
    if (engine_playing(&x->eng) && !restart) return 0;
    engine_set_seed(&x->eng, blocks | 1u);
    if (engine_start(&x->eng) == ENGINE_ERR_EMPTY_SONG) {
        toast("song empty - drop adds a row");
        return -1;
    }
    clk_restart(&x->clk);                  /* step 1 in this block */
    started_at = blocks;
    return 1;
}

static void glue_stop(arr_mem_t *x)
{
    if (engine_playing(&x->eng)) engine_stop(&x->eng);   /* releases every note */
}

/* ---- recording (R5, R6; the plugin's own notes never get here: FEATURE source, no key_down token) ---- */
static record_pos_t pos_of(const arr_mem_t *x, int part)
{
    record_pos_t p;
    uint32_t ph = engine_part_phase(&x->eng, part);
    p.pat = (uint8_t)engine_play_pattern(&x->eng);
    p.step = (uint8_t)engine_part_step(&x->eng, part);
    p.phase = (uint16_t)(ph > 65535u ? 65535u : ph);
    p.now = engine_now(&x->eng);
    return p;
}

/* STEP recording: keyboard keys only, on the PATTERN screen while it is shown (docs/controls.md, Q7) */
static int step_recording(void) { return ui.rec == REC_STEP && ui.screen == SCR_PATTERN && shown(); }

static void rec_synth_on(arr_mem_t *x, int pitch, int vel, int kb)
{
    record_result_t res;
    if (r246_mode_word() != R246_PM_SYNTH) return;
    if (step_recording()) {
        if (kb && record_step_note_on(&x->rec, pitch, RECORD_SRC_INPUT, &res) == 1) edited();
    } else if (ui.rec == REC_LIVE && engine_playing(&x->eng)) {
        record_pos_t p = pos_of(x, MODEL_PART_SYNTH);
        if (record_live_note_on(&x->rec, &p, pitch, vel, RECORD_SRC_INPUT, &res) == 1) {
            edited();
            if (res.ahead) engine_skip_once(&x->eng, MODEL_PART_SYNTH, res.step, pitch);
        }
    }
}

static void rec_synth_off(arr_mem_t *x, int pitch, int kb)
{
    if (kb && ui.rec == REC_STEP && record_step_key_off(&x->rec, pitch, RECORD_SRC_INPUT) == 1 &&
        x->rec.part == MODEL_PART_SYNTH)
        ui.cursor[MODEL_PART_SYNTH] = (uint8_t)record_step_selected(&x->rec);
    if (record_live_note_off(&x->rec, pitch, RECORD_SRC_INPUT, engine_now(&x->eng)) == 1) edited();
}

static void rec_drum_on(arr_mem_t *x, int pad, int kb)
{
    record_result_t res;
    if (r246_mode_word() != R246_PM_DRUM) return;
    ui.focus[MODEL_PART_DRUM] = (uint8_t)pad;         /* a pad key focuses its pad */
    if (step_recording()) {
        if (kb && record_step_drum_on(&x->rec, pad, RECORD_SRC_INPUT, &res) == 1) edited();
    } else if (ui.rec == REC_LIVE && engine_playing(&x->eng)) {
        record_pos_t p = pos_of(x, MODEL_PART_DRUM);
        if (record_live_drum_hit(&x->rec, &p, pad, RECORD_STEP_VEL, RECORD_SRC_INPUT, &res) == 1) {
            edited();
            if (res.ahead) engine_skip_once(&x->eng, MODEL_PART_DRUM, res.step, pad);
        }
    }
}

static void rec_kb_up(arr_mem_t *x, int key)
{
    if (ui.rec == REC_STEP && x->rec.part == MODEL_PART_DRUM && r246_mode_word() == R246_PM_DRUM &&
        record_step_key_off(&x->rec, key, RECORD_SRC_INPUT) == 1)
        ui.cursor[MODEL_PART_DRUM] = (uint8_t)record_step_selected(&x->rec);
}

static void apply(arr_mem_t *x, const ev_t *e)
{
    /* SEQ OFF (was_off: this block's debounced snapshot): no edit or recording; key-offs still close what the recorder
     * started before (a live note's length, a step chord). EV_STOP needs no exception: playback is already stopped. */
    if (was_off && e->type != EV_SYN_OFF && e->type != EV_KB_UP) return;
    switch (e->type) {
    case EV_PRESS:     ui_press(x, e->a, e->s, e->m); break;
    case EV_TURN:      ui_turn(x, e->a, e->d, e->s, e->m, e->held); break;
    case EV_SELECT:    ui_select_key(x, e->a); break;
    case EV_TOOL:      ui_tool(x, e->a); break;
    case EV_STOP:      glue_stop(x); break;
    case EV_SYN_ON:    rec_synth_on(x, e->a, e->b, e->s); break;
    case EV_SYN_OFF:   rec_synth_off(x, e->a, e->s); break;
    case EV_DRUM_ON:   rec_drum_on(x, e->a, e->s); break;
    case EV_KB_UP:     rec_kb_up(x, e->a); break;
    default: break;
    }
}

/* ---- the feature tick (audio thread) ---- */
/* the engine's emit: route_emit, but no note-on while seq_off() has read true (SEQ OFF: muted until the debounce
 * decides); note-offs always pass */
static int32_t glue_emit(void *ctx, const engine_event_t *ev)
{
    if (off_run && ev->type == ENGINE_EV_NOTE_ON) return ENGINE_HANDLE_NONE;
    return route_emit(ctx, ev);
}

static void glue_init(arr_mem_t *x)
{
    route_init(&x->rt);
    route_set_midi_channel(&x->rt, MODEL_PART_SYNTH, model_midi_channel(&x->m, MODEL_PART_SYNTH));
    route_set_midi_channel(&x->rt, MODEL_PART_DRUM, model_midi_channel(&x->m, MODEL_PART_DRUM));
    engine_init(&x->eng, &x->m, glue_emit, &x->rt);
    record_init(&x->rec, &x->m);
    clk_init(&x->clk);
    ui_init();
    last_mode = r246_mode_word();
    last_kit = r246_drum_slot() & 7;
    last_transport = op1_tape_transport();
    req_take(&req_midi_start); req_take(&req_midi_stop); req_take(&req_disk_stop); req_take(&req_slot);
    rk.tail = rk.head; rm.tail = rm.head;
    BARRIER();
    phase = PH_RUN;
}

static void tick(const op1_beat_t *b)
{
    arr_mem_t *x = mem;
    ev_t e;
    int tape, n, sh;
    blocks = blocks + 1;
    if (phase < PH_READY || !x) return;
    if (phase == PH_READY) glue_init(x);
    /* 1 */
    if (route_tick(&x->rt) & ROUTE_RELEASE) engine_release_all(&x->eng);
    /* 2 */
    n = r246_mode_word();
    if (n != last_mode) { last_mode = n; ui_mode_changed(x); }
    n = r246_drum_slot() & 7;
    if (n != last_kit) { last_kit = n; engine_release_part(&x->eng, MODEL_PART_DRUM); }
    if (req_take(&req_slot)) engine_release_part(&x->eng, MODEL_PART_SYNTH);   /* S16 */
    off_run = seq_off() ? (uint16_t)(off_run < SEQ_OFF_BLOCKS ? off_run + 1 : off_run) : 0;
    n = off_run >= SEQ_OFF_BLOCKS;         /* SEQ OFF, debounced: stop (every note released), the dialog closes */
    if (n && !was_off) ui_left(x);
    if (n) glue_stop(x);
    was_off = (uint8_t)n;
    sh = shown();
    if (was_shown && !sh) ui_left(x);
    was_shown = (uint8_t)sh;
    /* 3 */
    while (take(&rm, &e)) apply(x, &e);
    while (take(&rk, &e)) apply(x, &e);
    /* 4 */
    tape = clk_observe(&x->clk, b);
    n = op1_tape_transport();
    if (!b->follows_tape) {                /* the beat clock does not show the tape: its transport state does */
        if (last_transport == OP1_TAPE_STOPPED && n != OP1_TAPE_STOPPED) tape |= CLK_TAPE_START;
        if (last_transport != OP1_TAPE_STOPPED && n == OP1_TAPE_STOPPED) tape |= CLK_TAPE_STOP;
    }
    last_transport = n;
    if (req_take(&req_disk_stop)) glue_stop(x);                 /* R21 */
    if (req_take(&req_midi_stop)) glue_stop(x);
    if (tape & CLK_TAPE_STOP) glue_stop(x);
    if (tape & CLK_TAPE_START) {
        if (engine_playing(&x->eng)) clk_anchor(&x->clk);       /* S41: no restart, no jump */
        else if (selected_since_boot) glue_start(x, 0);   /* S24, and S23: REC + PLAY records from step 1 */
    }
    if (req_take(&req_midi_start) && selected_since_boot) {   /* S13: MIDI START restarts at step 1 */
        if (engine_playing(&x->eng) && (uint32_t)(blocks - started_at) < SAME_START_BLOCKS) clk_anchor(&x->clk);
        else glue_start(x, 1);
    }
    /* 5 */
    n = clk_advance(&x->clk, b);
    while (n-- > 0) engine_tick(&x->eng);
}

/* ---- key_down tokens: our player's key_down saw a synth key; the note stage records the next note of that source
 * only with a fresh token. [1] keyboard (KeyHandler), [0] USB MIDI. ---- */
static volatile uint8_t tok_n[2];
static volatile uint32_t tok_at[2];
static int token_fresh(int kb) { return tok_n[kb] && (uint32_t)(blocks - tok_at[kb]) < TOKEN_BLOCKS; }

/* ---- the note stage, priority 150 (after Scale, before Chord): every note passes on unchanged (extra included);
 * a keyboard or USB MIDI synth note that our player's key_down saw just before is recorded (R5, R6, R23). Our own
 * notes come with the FEATURE source and never with a key_down token. ---- */
static void stage_on(const op1_note *n, int next)
{
    int src = OP1_SRC_KIND(op1_note_source()), kb = src == OP1_SRC_KEYS;
    if (running() && (kb || src == OP1_SRC_MIDI) && token_fresh(kb)) {
        tok_n[kb] = (uint8_t)(tok_n[kb] - 1);
        if (kb && kb_key < 24 && held_has(kb_key) && n->note >= 0 && n->note < 128)
            held_pitch[kb_key] = (uint8_t)n->note;       /* the pitch this held key plays, after Scale */
        if (n->note >= 0 && n->note < 128)
            post_note(kb, EV_SYN_ON, n->note, n->velocity < 1 || n->velocity > 127 ? 127 : n->velocity);
    }
    op1_note_on(next, n);
}

static void stage_off(const op1_note *n, int next)
{
    int src = OP1_SRC_KIND(op1_note_source()), kb = src == OP1_SRC_KEYS;
    if (running() && (kb || src == OP1_SRC_MIDI) && n->note >= 0 && n->note < 128) post_note(kb, EV_SYN_OFF, n->note, 0);
    op1_note_off(next, n);
}

/* ---- the player (one object for both modes). key_down never consumes: the key sounds as usual. ---- */
static int p_key_down(void *self, int key)
{
    uint32_t caller = OP1_SEQ_CALLER();   /* taken here, in key_down itself (op1_feature_seq.h) */
    int kb = !OP1_SEQ_MIDI_CALLER(caller), mode;
    (void)self;
    if (!running() || seq_off()) return 0;                          /* (R246 does not call it with SEQ off) */
    mode = r246_mode_word();
    if (mode == R246_PM_DRUM) {
        if ((unsigned)key < 24) post_note(kb, EV_DRUM_ON, key, 0);   /* the pad, offset 0 (R6, S39) */
    } else if (mode == R246_PM_SYNTH) {                             /* any key: USB MIDI notes may lie outside 0..23 */
        if (kb) kb_key = (uint8_t)((unsigned)key < 24 ? key : NO_PITCH);
        if (!token_fresh(kb)) tok_n[kb] = 0;                        /* a stale token (Scale dropped its note) */
        tok_at[kb] = blocks;
        tok_n[kb] = (uint8_t)(tok_n[kb] + 1);
    }
    return 0;
}
static int p_key_up(void *self, int key) { (void)self; (void)key; return 0; }   /* never called: no key is taken */
/* the core's stop and reset (SEQ off, sequencer change, mode switch): release the notes; playback goes on (R25) unless
 * SEQ is off for the arranger, which the tick reads from R246 and debounces (SEQ OFF) */
static void p_release(void *self) { arr_mem_t *x = mem; (void)self; if (x && running()) route_request_release(&x->rt); }
static void p_tick(void *self, int counter) { (void)self; (void)counter; }   /* playback runs from the feature tick */
static int p_nop(void *self) { (void)self; return 0; }
/* {adj, fn} pairs as R246's ok_player: +0x14 key_down, +0x1c key_up, +0x24 reset, +0x2c tick, +0x3c stop */
static const uintptr_t player_vt[16] = { 0, 0, 0, (uintptr_t)p_nop, 0, (uintptr_t)p_key_down, 0, (uintptr_t)p_key_up,
                                         0, (uintptr_t)p_release, 0, (uintptr_t)p_tick, 0, (uintptr_t)p_nop, 0,
                                         (uintptr_t)p_release };
static struct { const uintptr_t *vt; uint32_t pad[7]; } player = { player_vt, { 0 } };
static void *get_player(void) { selected_since_boot = 1; return &player; }

/* SEQ OFF (see the top): the current mode's SEQ state if the arranger is its sequencer, else the other mode's if it is
 * that one's, else not off (not the sequencer of either mode: as before). Live, unfiltered: the tick debounces it.
 * It finds the arranger by its player object: kennel hands player()'s result to R246 unchanged (kennel/kn_seq.c:142-145
 * seq_player_get). A core that wrapped player objects would make it read 0 every time: SEQ off would then not stop the
 * arranger (the behaviour before revision 5d), a safe fallback. */
static int seq_off(void)
{
    int32_t m = r246_mode_word(), o = m == R246_PM_DRUM ? R246_PM_SYNTH : R246_PM_DRUM;
    uintptr_t me = (uintptr_t)&player;
    if (r246_player(m) == me) return !r246_seq_on(m);
    if (r246_player(o) == me) return !r246_seq_on(o);
    return 0;
}

/* ---- keys ---- */
/* KeyHandler key code -> keyboard key 0..23 (as plugins/latch/latch.c), -1 for other keys */
static int key_index(int code)
{
    static const int8_t idx[0x36] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,  1,  3,  5,
        -1, -1, -1, -1, -1, -1, 10, 13, 15, 17, 20, 22,  7,  9, 11, 12,
         8, -1, -1, -1, -1, -1, -1,  0,  2,  4,  6, -1, -1, -1, -1, -1,
        14, 16, 18, 19, 21, 23 };
    return code >= 0 && code < 0x36 ? idx[code] : -1;
}

/* codes whose press we consumed (KeyHandler only): their release is consumed in input(), on any screen (F10) */
static uint32_t taken[2];
/* the codes key() may consume, one definition for key() and input() */
static int is_push(int code) { return code >= KEY_PUSH0 && code <= KEY_PUSH3; }
static int is_tool(int code) { return code >= KEY_LIFT && code <= KEY_SCISSORS; }
static int pairable(int code) { return key_index(code) >= 0 || is_tool(code) || is_push(code); }
static void take_set(int code) { taken[code >> 5] |= 1u << (code & 31); }
static int take_clear(int code)            /* 1 when the bit was set */
{
    uint32_t bit = 1u << (code & 31);
    int was = (taken[code >> 5] & bit) != 0;
    taken[code >> 5] &= ~bit;
    return was;
}

/* the sequencer type's key(): our screen only; releases are never ours here (input() pairs them) */
static int seq_key(int mode, int code, int pressed, int shift)
{
    int k = key_index(code);
    if (!pressed || seq_off()) return 0;                 /* SEQ off: nothing is ours, as with a stock sequencer off */
    if (is_push(code)) {                                 /* encoder pushes: always ours (press; the release paired) */
        post_ui(EV_PRESS, code - KEY_PUSH0, 0, shift, mode, 0);
        take_set(code);
        return 1;
    }
    if (k >= 0) {                                        /* keyboard: only Shift + key is ours (pattern / bank) */
        if (!shift || !running()) return 0;
        post_key(EV_SELECT, k);
        take_set(code);
        return 1;
    }
    if (is_tool(code)) {                                 /* Shift + lift / drop / scissors stay free (reserved) */
        if (shift || !running()) return 0;
        post_key(EV_TOOL, code);
        take_set(code);
        return 1;
    }
    return 0;                              /* mode keys, T1-T4, sound keys, SEQ, help, metronome, REC, PLAY, STOP,
                                              Shift, mic, COM: never consumed */
}

/* the held notes go with the turn, taken now, so a release right after the turn does not change what it edits */
static void seq_turn(int mode, int knob, int delta, int shift)
{
    uint8_t held[HELD_SNAP];
    if (seq_off()) return;
    held_snapshot(mode, held);
    post_ui(EV_TURN, knob, delta, shift, mode, held);
}
static int seq_shift_wants(int key) { return running() && !seq_off() && on_our_screen() && (unsigned)key < 24; }
static void seq_midi_start(void) { req_post(&req_midi_start); }

/* ---- feature hooks ---- */
static int input(const op1_input *in)
{
    int k;
    in_screen = in->screen;
    if (in->type == OP1_IN_KNOB) { shift_held = in->shift; return 0; }
    if (in->type != OP1_IN_KEY) return 0;
    shift_held = in->code == KEY_SHIFT ? in->pressed : in->shift;
    k = key_index(in->code);
    if (k >= 0) {                                        /* held keys: observed only */
        if (in->pressed && !in->shift) held_press(k);
        else if (!in->pressed) held_release(k);
    }
    if (pairable(in->code)) {
        int was = take_clear(in->code);                  /* a press: a stale bit goes; a release: ours if it was set */
        if (!in->pressed && was) return 1;
    }
    if (!running()) return 0;
    if (in->code == KEY_STOP && in->pressed) post_key(EV_STOP, 0);   /* observed, not consumed */
    k = key_index(in->code);
    if (k >= 0 && !in->pressed) post_key(EV_KB_UP, k);
    return 0;
}

static void midi_raw(const uint8_t *msg, int len) { if (len >= 1 && msg[0] == 0xFC) req_post(&req_midi_stop); }

/* ---- main loop: load, save, toasts ---- */
static int f_open(void *c, const char *p, int mode)
{
    (void)c;
    return op1_file_open(p, mode == STORE_OPEN_READ ? OP1_FILE_READ : OP1_FILE_WRITE | OP1_FILE_CREATE | OP1_FILE_TRUNC);
}
static int f_read(void *c, int fd, void *d, int n) { (void)c; return op1_file_read(fd, d, n); }
static int f_write(void *c, int fd, const void *s, int n) { (void)c; return op1_file_write(fd, s, n); }
static int32_t f_seek(void *c, int fd, int32_t off, int whence) { (void)c; return op1_file_seek(fd, off, whence); }
static int f_close(void *c, int fd) { (void)c; return op1_file_close(fd); }
static int f_unlink(void *c, const char *p) { (void)c; return op1_file_unlink(p); }
static int f_mkdir(void *c, const char *p) { (void)c; return op1_file_mkdir(p); }
static const store_files_t files = { 0, f_open, f_read, f_write, f_seek, f_close, f_unlink, f_mkdir };

static uint32_t edits_seen, ms, ms_blocks, ms_rem;

/* every glue static back to its boot value (the declared buffer is not touched). The plugin never needs it: kennel loads
 * a file once per boot. tests/host/test_glue.c boots a fresh glue with it. */
static void __attribute__((unused)) glue_reset(void)
{
    phase = PH_BOOT; mem = 0; disk = 0; selected_since_boot = 0;
    blocks = 0; edits = 0; shown_at = 0; draw_pending = 0; shift_held = 0; in_screen = 0;
    req_midi_start.posted = req_midi_start.seen = 0; req_midi_stop.posted = req_midi_stop.seen = 0;
    req_disk_stop.posted = req_disk_stop.seen = 0; req_slot.posted = req_slot.seen = 0;
    rk.head = 0; rk.tail = 0; rk.lost = 0;
    rm.head = 0; rm.tail = 0; rm.lost = 0;
    last_mode = last_kit = 0; last_transport = 0; started_at = 0; was_shown = 0; was_off = 0; off_run = 0;
    tok_n[0] = tok_n[1] = 0; tok_at[0] = tok_at[1] = 0;
    taken[0] = taken[1] = 0;
    held_n = 0; kb_key = NO_PITCH;
    for (int i = 0; i < 24; i++) held_pitch[i] = NO_PITCH;
    edits_seen = ms = ms_blocks = ms_rem = 0;
}

static int setup(void)                     /* main loop: the buffer and the store, once; 1 when the buffer is there */
{
    if (phase == PH_BOOT) {
        arr_mem_t *p = (arr_mem_t *)*(void *volatile *)&arranger_buf.ptr;
        uint32_t size = *(volatile uint32_t *)&arranger_buf.size;
        if (!p || size < sizeof(arr_mem_t)) { phase = PH_NO_MEMORY; return 0; }
        store_init(&p->st, &files, &p->m);
        mem = p;
        ms_blocks = blocks;
        phase = PH_LOAD;
    }
    return phase >= PH_LOAD;
}

static uint32_t now_ms(void)               /* one monotonic ms clock (store.h TIME), from the audio block count */
{
    uint32_t b = blocks, d = b - ms_blocks;
    uint64_t t = (uint64_t)d * 64000u + ms_rem;
    ms_blocks = b;
    ms += (uint32_t)(t / 44100u);
    ms_rem = (uint32_t)(t % 44100u);
    return ms;
}

static void service(void)
{
    arr_mem_t *x;
    if (!setup()) {
        if (phase == PH_NO_MEMORY) { phase = PH_NO_MEMORY_TOLD; toast("arranger has no memory"); }
        return;
    }
    x = mem;
    if (phase == PH_LOAD) {                /* start-up: before the audio thread reads the project */
        int r;
        if (disk) return;
        r = store_load(&x->st);
        if (r == STORE_LOAD_DISK_MODE) return;
        if (r == STORE_LOAD_OLDER) toast("arranger loaded the older save");
        if (r == STORE_LOAD_DAMAGED) toast("arranger save damaged - empty start");
        edits_seen = edits;
        BARRIER();
        phase = PH_READY;
        return;
    }
    {
        uint32_t now = now_ms(), e = edits;
        if (e != edits_seen) { edits_seen = e; store_mark_dirty(&x->st, now); }
        if (store_service(&x->st, now) == STORE_EV_FAILED) toast("arranger save failed - kept in memory");
    }
}

static void event(int id, int32_t arg)
{
    arr_mem_t *x;
    if (id == OP1_EV_SERVICE) { service(); return; }
    if (id == OP1_EV_NOTES_RESET) {        /* the caller's thread: a request only (route.h) */
        x = mem;
        if (x && running()) route_request_notes_reset(&x->rt);
        return;
    }
    if (id == OP1_EV_DISK) {               /* main loop */
        if (!setup()) return;
        x = mem;
        disk = arg != 0;
        store_set_disk_mode(&x->st, arg != 0);   /* the one file action outside OP1_EV_SERVICE (see FILES) */
        if (arg && running()) { req_post(&req_disk_stop); route_request_release(&x->rt); }   /* R21 */
        return;
    }
    if (id == OP1_EV_SLOT && ((arg >> 8) & 0xFF) == 0) req_post(&req_slot);   /* synth slot (R13) */
}

/* ---- the screen: our update draws the SVG and marks the frame; the overlay (after every screen, with the frame's
 * raster) draws the rest, only on a frame in which our screen was drawn ---- */
static void scr_init(void *scr) { (void)scr; }
static void scr_update(void *scr, int dt)
{
    op1_screen_draw_cached(scr, dt, 0);
    shown_at = blocks;
    draw_pending = 1;
}
static void overlay(void *raster, int32_t screen)
{
    arr_mem_t *x = mem;
    if (!draw_pending) return;
    draw_pending = 0;
    /* dim from the live seq_off(), not the debounced was_off: the core draws its OFF text from the same byte, so the
     * middle band is clear exactly while OFF is there (a transient selection window dims a frame or two) */
    if (screen == SCREEN_SEQ && x && running()) ui_draw(x, raster, seq_off());
}

const op1_screen_t SCREEN_arranger = { scr_init, scr_update };
/* no press callback: encoder pushes reach key() with press and release (kennel/kn_seq.c:227-231) */
static const op1_seq_type_t seq_type = {
    .name = "arranger", .player = get_player, .svg = "arranger.svg", .screen = &SCREEN_arranger, .key = seq_key,
    .turn = seq_turn, .shift_wants = seq_shift_wants, .midi_start = seq_midi_start };
const op1_feature_t FEATURE_arranger = {
    .api = OP1_FEATURE_API, .priority = 150, .name = "arranger", .note_on = stage_on, .note_off = stage_off,
    .tick = tick, .seq = &seq_type, .event = event, .input = input, .midi_raw = midi_raw, .overlay = overlay };
