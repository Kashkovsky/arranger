/* Routing layer (see route.h for the targets, the Guard, the order rule and the glue contract).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "route.h"
#include "op1_feature.h"
#include "r246.h"

#define HELD_MAX     (R246_HELD_CAP - 8)   /* 120: note-ons are dropped from this held-list length on */
#define DRUM_NOTE0   0x35                  /* OP-1 drum note of pad 0 (kennel/kn_seq.c:262) */
#define MIDI_DRUM0   53                    /* MIDI note of pad 0 at drum octave 0 (R26) */
#define MIDI_OFF_VEL 64

_Static_assert(MODEL_PART_SYNTH == R246_PM_SYNTH && MODEL_PART_DRUM == R246_PM_DRUM, "a part is its R246 play mode");

/* ---- Guard: the R246 preconditions of the note sinks (route.h, r246.h) ---- */
static int drum_ready(void)
{
    int v;
    if (((uint32_t)r246_drum_slot() & 7u) != (uint32_t)r246_engine_kit()) return 0;   /* kit still loading */
    for (v = 0; v < R246_DRUM_VOICES; v++) if (!r246_drum_voice(v)) return 0;        /* Core.cpp:1327 / 1334 */
    return 1;
}

static int guard(int part)
{
    if (r246_mode_word() != part || r246_play_mode() != part) return 0;   /* VoiceCtl.cpp:243/387/447/534 */
    if (r246_busy()) return 0;                                            /* slot select / set_playmode walking */
    if (part == MODEL_PART_SYNTH) return !r246_lock();                    /* VoiceCtl.cpp:443; note-on as the spike */
    return drum_ready();
}

static int held_ok(void)
{
    int32_t n = r246_held_len();
    return n >= 0 && n < HELD_MAX;
}

/* ---- OP-1 and MIDI calls ---- */
static void op1_off(route_t *r, int part, int note)
{
    op1_note n = { note, 0, 0, { 0, 0, 0 }, part == MODEL_PART_SYNTH ? OP1_NOTE_SCALE_FINAL : 0 };
    op1_key_up(&n);
    r->st.op1_off++;
}

static int midi3(int status, int d1, int d2)
{
    uint8_t m[3];
    m[0] = (uint8_t)status;
    m[1] = (uint8_t)d1;
    m[2] = (uint8_t)d2;
    return op1_midi_send(m, 3);
}

/* ---- slots ---- */
static int slot_alloc(route_t *r)
{
    int i;
    if (!r->nfree) return -1;
    i = r->free_idx[--r->nfree];
    r->slot[i].gen = (uint16_t)(r->slot[i].gen + 1);
    if (!r->slot[i].gen) r->slot[i].gen = 1;
    return i;
}

static void slot_free(route_t *r, int i)
{
    r->slot[i].state = ROUTE_FREE;
    r->free_idx[r->nfree++] = (uint8_t)i;
}

static int32_t handle_of(const route_t *r, int i) { return (int32_t)(((uint32_t)r->slot[i].gen << 8) | (uint32_t)i); }

static int slot_of(const route_t *r, int32_t h)   /* -1: not a live handle (none, stale or forgotten) */
{
    uint32_t i;
    if (h < 0) return -1;
    i = (uint32_t)h & 0xFFu;
    if (i >= ROUTE_SLOTS || r->slot[i].state == ROUTE_FREE || r->slot[i].gen != (uint16_t)((uint32_t)h >> 8)) return -1;
    return (int)i;
}

/* ---- waiting note-offs ---- */
static void flush_waits(route_t *r)   /* sends every waiting note-off whose Guard holds now, oldest first */
{
    uint16_t i, j = 0;
    for (i = 0; i < r->nwait; i++) {
        route_wait_t w = r->wait[i];
        if (guard(w.part)) op1_off(r, w.part, w.note);
        else r->wait[j++] = w;
    }
    r->nwait = j;
}

static int waiting_for(const route_t *r, int part, int note)
{
    uint16_t i;
    for (i = 0; i < r->nwait; i++) if (r->wait[i].part == part && r->wait[i].note == note) return 1;
    return 0;
}

/* notes reset or mode change: the core has ended every OP-1 note; never send a note-off for them */
static void forget_op1(route_t *r)
{
    int i;
    r->st.op1_wait_dropped += r->nwait;
    r->nwait = 0;
    for (i = 0; i < ROUTE_SLOTS; i++) {
        if (r->slot[i].state != ROUTE_OP1) continue;
        slot_free(r, i);
        r->st.op1_forgot++;
    }
}

/* ---- events ---- */
static int bad_drum(const engine_event_t *ev)
{
    return ev->key >= MODEL_PADS || ev->offset < MODEL_OFFSET_MIN || ev->offset > MODEL_OFFSET_MAX;
}

static int32_t note_on_op1(route_t *r, const engine_event_t *ev)
{
    int part = ev->part, note, i;
    op1_note n;
    if (ev->vel < 1 || ev->vel > 127) goto drop;
    if (part == MODEL_PART_SYNTH) {
        if (ev->key > 127) goto drop;
        note = ev->key;
    } else {
        if (bad_drum(ev)) goto drop;
        note = DRUM_NOTE0 + ev->key;
    }
    /* its waiting note-off must go first; if it cannot, the same Guard fails below and the note-on is dropped */
    if (r->nwait && waiting_for(r, part, note)) flush_waits(r);
    if (!guard(part) || !held_ok()) goto drop;
    i = slot_alloc(r);
    if (i < 0) { r->st.full++; return ENGINE_HANDLE_NONE; }
    r->slot[i].state = ROUTE_OP1;
    r->slot[i].part = (uint8_t)part;
    r->slot[i].note = (uint8_t)note;
    r->slot[i].chan = 0;
    n.note = note;
    n.velocity = ev->vel;
    n.send_midi = 0;
    n.pad[0] = n.pad[1] = n.pad[2] = 0;
    n.extra = part == MODEL_PART_SYNTH ? OP1_NOTE_SCALE_FINAL : 0;
    op1_key_down(&n, part == MODEL_PART_SYNTH ? 0 : ev->offset);
    r->st.op1_on++;
    return handle_of(r, i);
drop:
    r->st.op1_on_dropped++;
    return ENGINE_HANDLE_NONE;
}

static int32_t note_on_midi(route_t *r, const engine_event_t *ev)
{
    int ch = r->chan[ev->part], note, i;
    if (ch < 1 || ch > 16) return ENGINE_HANDLE_NONE;              /* channel off */
    if (ev->part == MODEL_PART_SYNTH) {
        if (ev->key > 127) return ENGINE_HANDLE_NONE;
        note = ev->key;
    } else {
        if (bad_drum(ev)) return ENGINE_HANDLE_NONE;
        note = MIDI_DRUM0 + ev->key + ev->offset;
    }
    if (ev->vel < 1 || ev->vel > 127) return ENGINE_HANDLE_NONE;   /* the note is 0..127 (drums 29..100) */
    i = slot_alloc(r);
    if (i < 0) { r->st.full++; return ENGINE_HANDLE_NONE; }
    if (midi3(0x90 | (ch - 1), note, ev->vel) != 0) { slot_free(r, i); return ENGINE_HANDLE_NONE; }
    r->slot[i].state = ROUTE_MIDI;
    r->slot[i].part = ev->part;
    r->slot[i].note = (uint8_t)note;
    r->slot[i].chan = (uint8_t)(ch - 1);
    r->st.midi_on++;
    return handle_of(r, i);
}

static void note_off(route_t *r, const engine_event_t *ev)
{
    int i = slot_of(r, ev->handle);
    route_slot_t s;
    if (i < 0) return;                                             /* never sounded, or forgotten */
    s = r->slot[i];
    slot_free(r, i);
    if (s.state == ROUTE_MIDI) {
        midi3(0x80 | s.chan, s.note, MIDI_OFF_VEL);
        r->st.midi_off++;
        return;
    }
    if (guard(s.part)) { op1_off(r, s.part, s.note); return; }
    if (r->nwait >= ROUTE_WAITS) { r->st.full++; return; }         /* cannot happen: one waiting note-off per key */
    r->wait[r->nwait].part = s.part;
    r->wait[r->nwait].note = s.note;
    r->nwait++;
    r->st.op1_off_waited++;
}

int32_t route_emit(void *ctx, const engine_event_t *ev)
{
    route_t *r = (route_t *)ctx;
    if (ev->part != MODEL_PART_SYNTH && ev->part != MODEL_PART_DRUM) return ENGINE_HANDLE_NONE;
    if (ev->type == ENGINE_EV_NOTE_OFF) { note_off(r, ev); return 0; }
    if (ev->type != ENGINE_EV_NOTE_ON) return ENGINE_HANDLE_NONE;
    return ev->part == r->mode ? note_on_op1(r, ev) : note_on_midi(r, ev);
}

/* ---- tick and requests ---- */
int route_tick(route_t *r)
{
    int out = 0;
    uint32_t q = r->reset_req;
    int32_t mode;
    if (q != r->reset_seen) {
        r->reset_seen = q;
        forget_op1(r);
        r->st.resets++;
    }
    mode = r246_mode_word();
    if (mode != r->mode) {
        r->mode = mode;
        forget_op1(r);
        r->st.mode_changes++;
    }
    q = r->release_req;
    if (q != r->release_seen) {
        r->release_seen = q;
        out |= ROUTE_RELEASE;
    }
    if (r->nwait) flush_waits(r);
    return out;
}

void route_request_notes_reset(route_t *r) { r->reset_req = r->reset_req + 1; }
void route_request_release(route_t *r) { r->release_req = r->release_req + 1; }

void route_init(route_t *r)
{
    int i;
    model_bytes_clear((void *)r, sizeof(*r));
    r->chan[MODEL_PART_SYNTH] = MODEL_MIDI_SYNTH_DEFAULT;
    r->chan[MODEL_PART_DRUM] = MODEL_MIDI_DRUM_DEFAULT;
    r->mode = r246_mode_word();
    for (i = ROUTE_SLOTS - 1; i >= 0; i--) r->free_idx[r->nfree++] = (uint8_t)i;   /* stack: slot 0 is handed out first */
}

void route_set_midi_channel(route_t *r, int part, int channel)
{
    if ((part == MODEL_PART_SYNTH || part == MODEL_PART_DRUM) && channel >= MODEL_MIDI_OFF && channel <= 16)
        r->chan[part] = (uint8_t)channel;
}

/* ---- state ---- */
int route_live(const route_t *r)
{
    int i, n = 0;
    for (i = 0; i < ROUTE_SLOTS; i++) n += r->slot[i].state != ROUTE_FREE;
    return n;
}

int route_live_midi(const route_t *r)
{
    int i, n = 0;
    for (i = 0; i < ROUTE_SLOTS; i++) n += r->slot[i].state == ROUTE_MIDI;
    return n;
}

int route_waiting(const route_t *r) { return r->nwait; }
const route_stats_t *route_stats(const route_t *r) { return &r->st; }
