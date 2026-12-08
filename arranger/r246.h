/* R246 3.2 words that the plugin reads (from the disassembly of R246's OP1_vdk.ldr; listed in docs/release.md), and
 * the evidence for the glue's firmware-derived constants (the sequencer selection window, the core's OFF text). This
 * header is the ONLY place in the plugin with R246 addresses. Every accessor is a volatile READ: there are no raw
 * writes and no calls through raw addresses. The drum octave table is not listed here because the routing layer does
 * not need it (op1_key_down adds the current drum octave itself, kennel/kn_seq.c:261-270).
 * Under OP1_HOST the words map to test variables (defined in tests/host/fake_core.c) that the host tests set.
 * Copyright (C) 2026 op1-patterns contributors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef ARRANGER_R246_H
#define ARRANGER_R246_H
#include <stdint.h>

#define R246_PM_SYNTH     0      /* mode word / play mode values (2 = game) */
#define R246_PM_DRUM      1
#define R246_DRUM_VOICES  12     /* drum voice objects */
#define R246_HELD_CAP     128    /* capacity of the VoiceCtl held-note list (FixedVector) */

#ifdef OP1_HOST
extern volatile int32_t r246_host_mode_word, r246_host_play_mode, r246_host_drum_slot, r246_host_engine_kit;
extern volatile int32_t r246_host_held_len;
extern volatile uint8_t r246_host_busy, r246_host_lock;
extern volatile uintptr_t r246_host_drum_voice[R246_DRUM_VOICES];
extern volatile uintptr_t r246_host_player[2];
extern volatile uint8_t r246_host_seq_on[2];
#define R246_MODE_WORD   (&r246_host_mode_word)
#define R246_PLAY_MODE   (&r246_host_play_mode)
#define R246_BUSY        (&r246_host_busy)
#define R246_LOCK        (&r246_host_lock)
#define R246_DRUM_SLOT   (&r246_host_drum_slot)
#define R246_ENGINE_KIT  (&r246_host_engine_kit)
#define R246_DRUM_VOICE  (r246_host_drum_voice)
#define R246_HELD_LEN    (&r246_host_held_len)
#define R246_PLAYER      (r246_host_player)
#define R246_SEQ_ON      (r246_host_seq_on)
#else
#define R246_MODE_WORD   ((const volatile int32_t *)0x01DE4C40)    /* shared::next_playmode (UI; key_down routes on it) */
#define R246_PLAY_MODE   ((const volatile int32_t *)0xFF801038)    /* core_playMode (DSP core; the note sinks assert on it) */
#define R246_BUSY        ((const volatile uint8_t *)0x01AB314C)    /* VoiceCtl busy: slot select / set_playmode running */
#define R246_LOCK        ((const volatile uint8_t *)0x01DFE730)    /* VoiceCtl lock: synth note-off asserts while set */
#define R246_DRUM_SLOT   ((const volatile int32_t *)0xFF8016D8)    /* current drum kit slot (UI) */
#define R246_ENGINE_KIT  ((const volatile int32_t *)0x01AAAC10)    /* kit slot loaded in the DSP engine */
#define R246_DRUM_VOICE  ((const volatile uintptr_t *)0x01AAAD30)  /* drum voice objects [12] (0 = missing) */
#define R246_HELD_LEN    ((const volatile int32_t *)0x01DFF134)    /* held-note list length (capacity 128) */
/* PlayerManager, per mode [0] drum, [1] synth (index: mode word == 1 ? 0 : 1, as R246 picks them):
 *  - the player objects 0x01AB3138 / 0x01AB313C: create_player (0x01A0D050) stops the old one and stores the new one
 *    (0x01A0D154..0x01A0D15C; case 3 is kennel's seq_player_get, so a kennel type's player() result); the getter
 *    0x01A0D030 reads them; set_playmode does not call create_player, so both survive a mode switch.
 *  - SEQ on 0x01AB3140 / 0x01AB3141 (bytes): PlayerManager::set_enabled(on) 0x01A0CF2C..0x01A0CF92 writes the current
 *    mode's byte and calls that mode's player stop (+0x3c) when on == 0; is_enabled 0x01A0CF0C reads it. The SEQ key
 *    (code 0x15) in SeqManager's key handler toggles the mode's flag and calls set_enabled(flag) (0x01A4284C..0x01A42890);
 *    selecting a sequencer sets it 0, creates the player, then 1 (0x01A42A86, 0x01A42B00, 0x01A42B3C). A mode switch
 *    writes neither. With SEQ off VoiceCtl key_down does not call the player's key_down (0x01A85A38 -> 0x01A423F8).
 * Same bytes in the hundekraft 3.3.2 image (same LDR blocks, every range cited here identical; compared the same way:
 * the plain LDR blocks copied into a flat image at 0x01000000, disassembled with bfin-elf-objdump). */
#define R246_PLAYER      ((const volatile uintptr_t *)0x01AB3138)  /* [0] drum, [1] synth player object */
#define R246_SEQ_ON      ((const volatile uint8_t *)0x01AB3140)    /* [0] drum, [1] synth: SEQ on (1) / off (0) */
#endif

/* Selecting a sequencer is not atomic (SeqManager, KeyHandler thread). set_enabled(0) at 0x01A42A86 (the mode's byte
 * goes 0, the current player's stop runs); four calls (0x01A42A8A..0x01A42A9A); a synchronous SQLite write of the
 * choice, "UPDATE sequencer SET value='%s' WHERE key='synth_sequencer'" / 'drum_sequencer' (strings 0x018FA724 /
 * 0x018FA760, formatted at 0x01A42AC4 / 0x01A42AEA; DB handle 0x0196DD44 and exec 0x0196F950 at 0x01A42AEE /
 * 0x01A42AFA, the calls seq/seq_text.h names SQ_DB_HANDLE / SQ_DB_EXEC); create_player at 0x01A42B00 (the old player's
 * stop, then the new type's player(): case 3 is kennel's seq_player_get at 0x01A0D150, and a kennel type may load its
 * SQLite table on that first call, op1_feature_seq.h:15-16; then the store at 0x01A0D15C); set_enabled(1) at
 * 0x01A42B3C. So the byte reads 0 while the arranger's player is in the slot: from 0x01A42A86 to the store when another
 * type replaces it, from the store to set_enabled(1) when it is selected. The first span holds the SQLite write and
 * the new type's player(). arranger.c SEQ_OFF_BLOCKS debounces it. Same bytes in 3.3.2 (0x01A42A86..0x01A42B40, the
 * strings, the DB calls; create_player except kennel's patched case-3 call at 0x01A0D150). */

/* The core's SEQ-off text: screen 0x33 (ctor 0x01A43032, vtable 0x0191158C) has the update 0x01A430B4, which draws
 * "Q off" ("Q": the three-dot sequencer icon of that font) through 0x019DE300: text object 0x01A61904 with x 160.0
 * (Q10 0x28000), y 62, size 20 px, centred, so roughly x 100..250, y 46..92 (on hardware: from the cell row into the
 * top of the info line, the icon left of it). Same bytes in hundekraft 3.3.2. With SEQ off the arranger draws nothing
 * whose y range meets R246_OFF_BAND_Y0..Y1: that box plus a 4 px margin, widened to the full middle band of its
 * screens (the step cells, the info line and the ROW / REPEAT line). Screen pixels, not firmware reads. */
#define R246_OFF_BAND_Y0 42
#define R246_OFF_BAND_Y1 108

static inline int32_t r246_mode_word(void)   { return *R246_MODE_WORD; }
static inline int32_t r246_play_mode(void)   { return *R246_PLAY_MODE; }
static inline int r246_busy(void)            { return *R246_BUSY != 0; }
static inline int r246_lock(void)            { return *R246_LOCK != 0; }
static inline int32_t r246_drum_slot(void)   { return *R246_DRUM_SLOT; }
static inline int32_t r246_engine_kit(void)  { return *R246_ENGINE_KIT; }
static inline int r246_drum_voice(int v)     { return R246_DRUM_VOICE[v] != 0; }   /* v 0..11 */
static inline int32_t r246_held_len(void)    { return *R246_HELD_LEN; }
static inline uintptr_t r246_player(int32_t mode) { return R246_PLAYER[mode == R246_PM_DRUM ? 0 : 1]; }
static inline int r246_seq_on(int32_t mode)  { return R246_SEQ_ON[mode == R246_PM_DRUM ? 0 : 1] != 0; }
#endif
