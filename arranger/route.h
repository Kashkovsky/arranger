/* Routing layer (spec 5c "Artifact routing"): sends the engine's note events to the OP-1 or to USB MIDI.
 * Pure C (freestanding, integer only, no division, no allocation, no locks).
 *
 * Targets. The part of the current mode (the mode word latched by route_tick: 0 synth, 1 drum) goes to the OP-1, the
 * other part to MIDI on its channel. With any other mode word (game mode, 2) no part is on the OP-1 and both parts go
 * to MIDI. The target is chosen at the note-on and kept in a slot table; the note-on returns a handle that names the
 * slot (index | generation << 8), and the note-off goes to exactly that target (MIDI channel and note number
 * included), whatever changed meanwhile. A MIDI note-on always gets its own MIDI note-off, also after a mode switch.
 *  - OP-1 synth: op1_key_down(&{pitch, vel, send_midi 0, extra OP1_NOTE_SCALE_FINAL}, 0), op1_key_up(&{pitch, 0, 0,
 *    OP1_NOTE_SCALE_FINAL}) (the note-off also skips Scale, as kennel/kn_seq.c does).
 *  - OP-1 drums: op1_key_down(&{pad + 0x35, vel, 0, 0}, offset), op1_key_up(&{pad + 0x35, 0, 0, 0}); the core adds the
 *    current drum octave.
 *  - MIDI: 0x90 | (ch - 1), note, vel and 0x80 | (ch - 1), note, 64; synth note = pitch, drum note = 53 + pad + offset;
 *    nothing when the part's channel is off.
 *  - A note-on is dropped (no call) for a part other than synth or drum, a synth pitch above 127, a pad of 24 or more,
 *    a drum offset outside -24..+24 or a velocity outside 1..127 (so every MIDI note is 0..127: 29..100 for drums).
 * MIDI channels. route holds the channel of each part (defaults: synth 1, drums 10); the glue sets them with
 * route_set_midi_channel() at load and whenever the setting changes. route does not read the model.
 * Known limit: two MIDI note-ons on the same channel and note (drum pads whose offsets land on one note, or both parts
 * on one channel) reach the receiver as on, on, off, off, so the first note-off ends both sounds. The spec allows it
 * (R13 is per pitch or pad).
 *
 * Guard (every OP-1 call): mode word and play mode equal the part's mode and the busy byte is clear; synth calls also
 * need the lock byte clear (the spec asks it for the note-off only; a synth note-on while it is set is dropped too, as
 * the hardware-tested P2 spike did); drum calls need engine kit == drum slot (& 7) and all 12 drum voice objects.
 * A note-on is dropped (handle ENGINE_HANDLE_NONE) when the Guard fails or the held-note list has 120 or more entries.
 * A note-off that fails the Guard is appended to a FIFO, which route_tick retries every block; waiting note-offs are
 * dropped on a notes reset or a mode change (the core has ended those notes).
 * Order: a note-on of a key (synth pitch or drum pad) whose note-off is still waiting first retries the waiting
 * note-offs; if that key's note-off still cannot be sent, the note-on is dropped. So an OP-1 note-off is never sent
 * after a later note-on of the same key, and at most one note-off per key waits.
 * Notes reset and mode change: every OP-1 note of the route is forgotten (no note-off is ever sent for it: its handle
 * goes stale) and every waiting note-off is dropped; MIDI notes keep their slots and get their note-offs as usual.
 * The engine keeps its ledger entries for forgotten notes; their later note-offs carry stale handles and are ignored.
 *
 * Glue contract for P6.
 *  - route_init, route_emit, route_tick and every engine call that emits events run on ONE thread: the audio thread,
 *    in the feature tick. Engine ticks come from the feature tick, not from the sequencer player callback.
 *  - No route or engine call from the sequencer player callbacks: the player tick runs inside the audio callback too,
 *    but only for the current mode's player (it stops in the other mode; SEQ off calls its stop and keeps the object,
 *    r246.h set_enabled; selecting another sequencer replaces it), so playback driven from it would stop with a mode
 *    switch. The key handler, the core's stop and reset callbacks and events run on
 *    other threads. All of them only post requests (route_request_*) or commands that the feature tick applies.
 *  - route_tick runs EVERY block, playing or stopped, before any engine tick of the block. When it returns
 *    ROUTE_RELEASE, the glue calls engine_release_all() before it ticks the engine.
 *  - OP1_EV_NOTES_RESET: route_request_notes_reset() only (no engine_ledger_forget_part, see engine.h).
 *  - OP1_EV_DISK (arg 1) and a stop or reset from the core: route_request_release() (plus the glue's own stop command).
 *  - Requests come from several threads (the core's stop / reset callbacks, OP1_EV_DISK, OP1_EV_NOTES_RESET). If two
 *    posts of one request race, one may be lost, but the route_tick that handles the other covers it.
 *  - route_set_midi_channel() may be called from any thread: it stores one byte, which takes effect at the next MIDI
 *    note-on (sounding notes keep their channel).
 *  - route_init runs ONCE, at load time, on the audio thread before the first route_tick; the glue never calls it
 *    mid-run. It zeroes the whole route_t (no live slot, no waiting note-off, no pending request, stats 0).
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef ARRANGER_ROUTE_H
#define ARRANGER_ROUTE_H
#include <stdint.h>
#include "engine.h"
#include "model.h"

#define ROUTE_SLOTS   ENGINE_LEDGER   /* live notes: the engine holds at most one note per key (128 pitches + 24 pads) */
#define ROUTE_WAITS   ROUTE_SLOTS     /* waiting OP-1 note-offs: at most one per key */
#define ROUTE_RELEASE 1               /* route_tick: a release was requested; release all notes now */

_Static_assert(ROUTE_SLOTS <= 256, "slot index must fit the handle's low byte");

enum { ROUTE_FREE = 0, ROUTE_OP1 = 1, ROUTE_MIDI = 2 };

typedef struct {
    uint16_t gen;     /* bumped at every allocation: older handles of this slot are stale */
    uint8_t state;    /* ROUTE_FREE / ROUTE_OP1 / ROUTE_MIDI */
    uint8_t part;     /* MODEL_PART_* (OP-1: also the mode the note was played in) */
    uint8_t note;     /* OP-1: note field (pitch, or pad + 0x35); MIDI: note number */
    uint8_t chan;     /* MIDI: channel - 1 (0..15) */
} route_slot_t;

typedef struct { uint8_t part, note; } route_wait_t;

typedef struct {
    uint32_t op1_on, op1_off;      /* op1_key_down / op1_key_up calls */
    uint32_t op1_on_dropped;       /* OP-1 note-ons dropped (Guard, held list, waiting note-off of the key, range) */
    uint32_t op1_off_waited;       /* OP-1 note-offs that had to wait */
    uint32_t op1_wait_dropped;     /* waiting note-offs dropped on a notes reset or mode change */
    uint32_t op1_forgot;           /* sounding OP-1 notes forgotten on a notes reset or mode change */
    uint32_t midi_on, midi_off;    /* MIDI note-on / note-off messages sent */
    uint32_t resets, mode_changes; /* notes resets performed, mode-word changes seen */
    uint32_t full;                 /* note-ons dropped because the slot table or the wait queue was full (never expected) */
} route_stats_t;

typedef struct {
    uint8_t chan[MODEL_PARTS];     /* MIDI channel per part: 1..16 or MODEL_MIDI_OFF */
    int32_t mode;                  /* latched mode word */
    volatile uint32_t reset_req, release_req;   /* bumped by other threads (one producer each) */
    uint32_t reset_seen, release_seen;
    uint16_t nfree, nwait;
    uint8_t free_idx[ROUTE_SLOTS]; /* stack of free slot indexes */
    route_slot_t slot[ROUTE_SLOTS];
    route_wait_t wait[ROUTE_WAITS];/* waiting OP-1 note-offs, oldest first */
    route_stats_t st;
} route_t;

/* Audio thread, once at load time (see the glue contract): zeroes everything (requests posted before it are lost),
 * channels synth 1 and drums 10, latches the mode word. */
void route_init(route_t *r);
void route_set_midi_channel(route_t *r, int part, int channel);   /* 1..16 or MODEL_MIDI_OFF; other values ignored */

/* The engine_emit_fn: ctx is the route_t. Note-on: returns the handle or ENGINE_HANDLE_NONE. */
int32_t route_emit(void *ctx, const engine_event_t *ev);

/* Audio thread, every block before the engine ticks: performs a requested notes reset, detects a mode change,
 * retries the waiting note-offs. Returns ROUTE_RELEASE when a release was requested. */
int route_tick(route_t *r);

/* Any thread: only post a request for the next route_tick. */
void route_request_notes_reset(route_t *r);
void route_request_release(route_t *r);

/* State */
int route_live(const route_t *r);           /* notes with a live slot (OP-1 and MIDI) */
int route_live_midi(const route_t *r);      /* MIDI notes on */
int route_waiting(const route_t *r);        /* waiting OP-1 note-offs */
const route_stats_t *route_stats(const route_t *r);
#endif
