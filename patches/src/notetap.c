/* Track-8 note source tap, chord expansion, ARM voice table, ring admission for every ARM writer. Included after
 * devkit_abi3.c, trackmodes.c and plockfix.c; uses their region(), tm(), SUSPEND_ALL/RESUME_ALL, SEM_TAKE/SEM_GIVE,
 * DELAY and the clock block. Wire format only in a1_cmd.c (voice_emit_* below are the one interface to it).
 *
 * Hooks (sites and original targets asserted by tools/build_lightshow.py):
 *   hook_ron / hook_roff       note on / off: the tap
 *   hook_nm_on / hook_nm_off   slice bypass for track 8
 *   hook_eng_on / hook_eng_off track 8's sample voice is not triggered
 *   hook_fo_eng / hook_fo_choke / hook_fo_edit  track 8 forced off = synth ALL OFF (Stop/mute, choke, sample edit;
 *                              AD build: Stop/mute is a release, release_all)
 *   hook_midi_alloff           MIDI CC 123 (AD build: a release)
 *   hook_mp_init / hook_mp_obs / hook_nm_obs / hook_save_post / hook_kb_new / hook_nv_col0 / hook_nv_col1 /
 *   hook_sv_press / hook_step_note / hook_oct_c / hook_xv_c   AD build: track 8 ignores slice mode (below)
 *   hook_ring_slot/_retrig/_on/_force/_rel  the five writes to the DSP note ring: admission
 *   hook_a1_tick               Main loop, after the timer service: defer drain, project/boot publication
 *   hook_a1_boot               first call of the Main task: activates the fixed block
 * With no block every hook passes through: track 8 stays a sample track.
 */
#include "synth_settings.h"
#include "a1_cmd.c"
#if ENGINE_ABI3
#include "cre3producer.h"
#endif
#if AD_LIVE && defined(FM_207) && FM_207
#include "ad_life207.h"                 /* 0.2 profiles (VERSION 000207): the A10 attack, 10 ms to 8 s */
#elif AD_LIVE
#include "ad_life.h"                    /* every other AD profile: the original attack, 2 ms to 2 s */
#endif

#ifndef SEQ_POLY                        /* the sequencer's single-note steps follow POLY (CRE3 builds only: the ARM text of
                                           every other profile stays what it was) */
#define SEQ_POLY ENGINE_ABI3
#endif
#if SEQ_POLY && !PAD_POLY
#error "SEQ_POLY needs PAD_POLY: the sequencer polyphony predicate sits in the PAD_POLY branch of the poly rule (no polyphony and no error otherwise)"
#endif

#define A1_MAGIC        0x31544E41u     /* "ANT1" */
#ifdef A1_AT
/* Arrhythmia 0.1 (SYNTH=1): devkit_abi3.c (NOTETAP) reserves the fixed block A1_AT..A1_AT + A1_SIZE below struct pg;
 * hook_boot zeroes it with the other blocks and lowers the heap limit to A1_AT. The clock block's spare
 * (CLOCK_AT + 0x14..0x1F) belongs to o1wait.c. */
_Static_assert(A1_SIZE == 0x300u && A1_AT + A1_SIZE == PG_AT, "A1 block directly below struct pg");
#else
#if defined(O1WAIT) && (!defined(SYNTH) || SYNTH)
#error "A1's clock-block pointer (CLOCK_AT + 0x18..0x1F) overlaps O1's state (CLOCK_AT + 0x14..0x1F): define NOTETAP"
#endif
#define A1_PTR          (CLOCK_AT + 0x18u)  /* spare words of the 32-byte clock block (struct clk is 20 bytes) */
#define A1_PTR_CHK      (CLOCK_AT + 0x1Cu)
#define A1_SIZE         0x300u
#endif
#define A1_T            7u              /* track 8 */
#define A1_G            0x17u           /* its engine group */
#define A1_PATCH_START  0x0806A570u     /* router callers at or above this address are our own code (module drain) */
#define A1_PATCH_END    0x08080000u
#define NQ              32u             /* normal FIFO */
#define NQ_ONSET_RESERVE 8u             /* a chord is admitted only if its entries fit below NQ - 8 */
#define NINST           16u
#ifndef A1_PATCH
#define A1_PATCH        0               /* v0.1 has one fixed patch and no patch ops to the DSP. 1 builds the
                                           transaction code (emulation only); 0 links none of it */
#endif
/* The fixed AD lasts AD_BLOCKS executed DSP blocks (no patch ops can change it). The ARM has no
 * block clock, so a published voice is only ever an AGED CANDIDATE (preferred steal, never FREE) once at least
 * AD_BLOCKS * 2/3 ms + the ring backlog (15 blocks) have passed since its ring write: the DSP may have stalled or
 * overrun, so silence is never assumed and every steal emits KILL(v, gen) before the ONSET on the same voice.
 * Voices whose onset is still queued have no age (pub_at 0). */
#ifndef AD_BLOCKS              /* -DAD_BLOCKS=1216u only in the SCALES=0 check build (build_lightshow.py) */
#define AD_BLOCKS       3924u   /* T60 2 s */
#endif
#define AGE_TICKS       ((AD_BLOCKS + 15u) * 2u / 3u + 2u)   /* 2,628 ms: 3,939 blocks of 2/3 ms, plus tick rounding */
/* AD_LIVE=1: attack/decay are live (PATCH_AD). Source: track 8's stock per-track parameters 7 (macro 2, Start) =
 * attack and 8 (macro 3, Length) = decay, coarse 0..127, read from the channel (saved with the project, CC 22/23,
 * p-locks, Clear + macro, host_param for free). Changed values always precede the next ONSET; without a note, issues
 * are at least AD_PACE_MS apart (ad_service); each voice's ranking deadline is its publication tick + the lifetime in
 * force, raised (never lowered) for sounding voices when a new PATCH_AD is published. A deadline only ranks steal
 * candidates; FREE stays unused/killed and every steal still KILLs first. */
/* our parameter entries (epoch-tagged, purged with the patch flag, gated while CLOSED) */
#if AD_LIVE
#define K_PARAM(k)      ((k) == VK_PATCH || (k) == VK_AD)
#else
#define K_PARAM(k)      ((k) == VK_PATCH)
#endif
#define AD_PACE_MS      5u
#define AD_DEFAULT      (0u | 64u << 7)           /* attack 0, decay 64: the DSP's values after a mode-0 load */
#define AD_TICKS(b)     (((b) + 15u) * 2u / 3u + 2u)  /* blocks + ring backlog, 2/3 ms each, plus tick rounding */
#define PATCH_FIELDS    (A1_PATCH ? 5u : 0u)
/* Non-droppable entries N can hold once every sample note-on has been evicted, every queued onset purged and the
 * sample offs collapsed: one off per channel (8) and one patch transaction (PATCH_FIELDS + 1). */
/* ... plus at most one queued ONSET entry per voice (4): a steal's KILL boundary purges the stolen voice's earlier
 * entry. KILL entries (up to 4, one per voice) and the ALL OFF live in P, not in N. */
/* ... plus (AD_LIVE) at most one queued PATCH_AD per queued ONSET entry, plus one (ad_service). */
_Static_assert(8 + (PATCH_FIELDS ? PATCH_FIELDS + 1 : 0) + 4 + (AD_LIVE ? 4 + 1 : 0) < NQ,
               "N always has room for a non-droppable entry after make_room()");

#define RING            0x30410u
#define RING_PROD       0x307B5u
#define RING_CONS       0x307B6u
#define PROD_CELL       0x20006F38u     /* note ring producer index */
#define ENG_CELL        0x20000310u     /* engine lock object */

typedef uint32_t (*fn4_t)(uint32_t, uint32_t, uint32_t, uint32_t);
typedef uint32_t (*fn5_t)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
typedef uint32_t (*fn1_t)(uint32_t);
typedef void (*ring_fn)(uint32_t *);
typedef uint32_t (*shw_fn)(uint32_t core, uint32_t v, uint32_t addr);
typedef uint32_t (*shr_fn)(uint32_t core, uint32_t addr);
typedef uint32_t (*tick_fn)(void);
#define ROUTER_ON       ((fn5_t)0x0803B7EDu)
#define ROUTER_OFF      ((fn4_t)0x0803B8F1u)
#define NM_ON           ((fn4_t)0x0803ABD9u)
#define NM_OFF          ((fn4_t)0x0803ACBBu)
#define ENG_ON          ((fn4_t)0x08031A19u)
#define ENG_OFF         ((fn4_t)0x08031A23u)
#define FORCE_OFF       ((fn1_t)0x080467D3u)
#define MIDI_ALLOFF     ((fn4_t)0x0803F799u)
#define ORIG_TX         ((fn4_t)0x080297DFu)
#define ORIG_MAIN0      ((fn4_t)0x08026F39u)
#define ORIG_RING       ((ring_fn)0x080406A9u)
#define SH_WRITE        ((shw_fn)0x08031229u)   /* shared DSP write */
#define SH_READ         ((shr_fn)0x080314D7u)   /* shared DSP read */
#define TICK            ((tick_fn)0x08024069u)  /* RTOS tick (ms) */
/* Activation handshake: the synth ENABLE word lives in core-1 X memory and is written exactly once per DSP mode-0
 * load, after the DSP initialisation and before any track-8 onset is admitted. The write uses the DSP word writer
 * with the address cache invalidated before and after, because the cache is not keyed by core. Never a raw SHI
 * poke, never a DSP read. */
#define ORIG_TEMPO      ((fn4_t)0x08031701u)    /* DSP ready hook target */
#define ORIG_DSPLOAD    ((fn4_t)0x08031111u)    /* DSP load hook target */
#define CACHE_NONE      0xFFFFFFFFu             /* not 0xFFFF: that is the valid host address of Y:7FFF */
#define XY_WRITE_BODY   ((fn4_t)0x080311DBu)    /* DSP word write (no lock) */
#define BUS_CACHE       0x20003684u             /* cached next DSP write address */
#define BUS_SEM         0x20003688u             /* DSP bus semaphore */
#if !CORE0_ONLY                                 /* CORE0_ONLY (0.2): the core-1 voice is retired; no symbol for it */
#define SYNTH_CORE      1u                      /* core 1 runs the voice decoder */
#define X_ENABLE        0x2E70u                 /* synth ENABLE word */
#endif

#ifndef SYNTH
#define SYNTH           1               /* profile switch: 0 = track 8 unchanged (no tap, no commands, no RAM
                                           block, no admission); every hook below becomes a tail call */
#endif
#if SYNTH

enum { SRC_PAD, SRC_SEQ, SRC_MIDI, SRC_MODULE, SRC_OTHER, NSRC };
#if ARP
#define SRC_ARP         NSRC            /* the arp's own notes (arp.c): an instance tag only, counted as other */
/* the arp's own router call is running: a source "other" is the arp (ARP: only the arp calls port 0x18 + 7 from
 * outside the patch area with the emit flag set) */
#define ARP_TAG(src)    ((src) == SRC_OTHER && ARP_P->emit ? SRC_ARP : (src))
/* the stock MIDI-out leg (router port 0x20 + 7, dispatched inside a tapped press or off) of a press or off the arp
   took: skipped, so MIDI out carries the arp's notes only (arp.c, design 3.6). took is written by every take and off
   decision and cleared each tick, so the arp's own MIDI-out calls (made from the tick after its engine call declined
   the take) are never skipped */
#define ARP_OUT_SKIP(port, m) ((port) == 0x20u + A1_T && (ARP_P->took & (m)))
#define TOOK_OFF        1u              /* an off the arp took (far_arp_off) */
#define TOOK_ON         2u              /* a press the arp took (far_arp_in) */
#define TOOK_RETRIG     4u              /* a press whose stock retrigger off is an arp-held press's (issue #45) */
/* a press on this router port has a stock MIDI-out leg (the pad and sequencer ports; a module's rec = 1 note uses
   the pad port). MIDI in (0x10 + 7) and the engine-only port 0x18 + 7 (a module's rec = 0 note, stock "other")
   have none */
#define ARP_LEG(port)   ((port) == A1_T || (port) == 0x08u + A1_T)
#endif
enum { V_FREE, V_HELD, V_REL };
enum { WHY_STOP, WHY_CHOKE, WHY_EDIT, WHY_CC123, WHY_PROJECT, WHY_BOOT, WHY_STOCK7, NWHY };
enum { O_SLOT, O_RETRIG, O_ON, O_FORCE, O_REL };        /* the five note ring write sites */
enum { PH_CLOSED, PH_ARMED, PH_ENABLED, PH_OPEN };      /* activation: load entry / ALL OFF issued / ENABLE written / Main opened */

struct a1voice {
    uint32_t inst;                            /* serial of the owning instance */
    uint32_t on_ser, rel_ser;                 /* onset / release serial (age) */
    uint32_t pub_at;                          /* tick of the onset's publication (ring write), 0 = not yet */
    uint8_t state, cut, src, note;
};

struct a1inst {
    uint32_t ser;                             /* 0 = slot unused */
    uint8_t src, root, mask, port;            /* port: the press's router port (ARP: ARP_LEG, issue #45; else 0) */
};

struct a1q {
    uint32_t w0, w1;
#if !ENGINE_ABI3
    uint16_t seq;                             /* issue order */
    uint8_t kind;                             /* VK_* */
    uint8_t epoch;                            /* project epoch of our entries (others: 0) */
#endif
};

struct a1 {
    uint32_t magic;
    uint32_t serial;                          /* instance and age serial (wraps; serial-number compare) */
    uint32_t lane;                            /* serial of the chord-mono lane instance, 0 none */
    uint32_t tm_gen;                          /* tm()->gen seen */
    uint8_t booted, depth, epoch, pepoch;     /* -, router nesting, patch transaction epoch, project epoch */
    struct a1voice v[4];
    struct a1inst in[NINST];
    /* admission: engine lock */
    uint8_t cons, cons_ok, pq_alloff, pq_kill;
    uint8_t gen[4];                           /* 4-bit mirror of the DSP's onset counts (stream tags only) */
    uint8_t nq_head, nq_n;
    uint16_t seq;                             /* issue counter */
    uint16_t alloff_seq, kill_seq;            /* boundary of the pending ALL OFF / KILL */
#if CARD_DSP && CARD_DSP_BENCH
    uint8_t cd_once;                          /* carddsp.c: the boot's core-0 send happened (the padding word; the
                                                 block is zeroed by hook_boot at every reset) */
    uint8_t cd_wd;                            /* carddsp.c, CARD_DSP_BENCH: the watchdog test armed (0x80 | tick) */
#elif CARD_DSP
    uint8_t cd_once;                          /* carddsp.c: the boot's core-0 send happened (zeroed by hook_boot) */
    uint8_t eng;                              /* ENGINE_OPT: the published track-8 engine kind (`pub`, 0 none) */
#else
    uint8_t eng, pad1;                        /* ENGINE_OPT: the published track-8 engine kind (`pub`, 0 none) */
#endif
#if ENGINE_ABI3
    union { struct a1q nq[NQ]; struct c3p producer; };
    _Static_assert(sizeof(struct c3p)==388, "generic producer replaces the old 384-byte N, plus four issued bytes of the knobs 5 to 8");
#else
    struct a1q nq[NQ];
#endif
    uint32_t reset_seq, reset_seen;           /* admission-side ALL OFF: the Main task resets its table */
    uint8_t phase;                            /* PH_*: admission state across DSP loads (activation) */
    uint8_t fresh;                            /* FM_BANKVIEW: the stock store reset ran since the last refresh */
    uint8_t sk, sr;                           /* STEP_CHORDS: stashed key, audition root (router note; 0 none) */
    /* counters (tests, diagnostics) */
    uint16_t c_tap[NSRC], c_drop_on;
    uint16_t c_why[NWHY];
    uint16_t c_deferred, c_recover, c_overflow, c_ch7_slot, c_unexpected, c_cons_read, c_cons_bad, c_stale_off;
    uint16_t c_lost_inst, c_eng_cut, c_nm_bypass, c_onset, c_kill, c_alloff, c_patch, c_direct;
    uint16_t c_evict_on, c_collapse, c_stale_epoch, c_purged, c_enable, c_pre_enable, c_load, c_late, c_gated;
#if AD_LIVE
    /* PATCH_AD state (offset 720, after the counters: the earlier layout is unchanged) */
    uint32_t dl[4];                           /* per-voice ranking deadline (tick); meaningful while pub_at != 0 */
    uint32_t ad_at;                           /* tick of the last PATCH_AD issue (pacing), valid while ad_ok */
    uint16_t ad_want;                         /* attack | decay << 7 read from track 8's params 7 / 8 */
    uint16_t ad_iss;                          /* last issued (queued or published) */
    uint16_t ad_pub;                          /* last published = in force at the DSP once consumed */
#if ENGINE_ABI3                               /* CRE3 builds: PATCH_AD is not issued, its last two counters (c_ad_barrier, c_ad_note) are the
                                                 step tool state (T3, the same pitch tie) */
    uint16_t c_ad, c_ad_coal, c_ad_wait, c_ad_paced, c_ad_purged;
    uint16_t tie;                             /* T3: bits 0..7 the router note of the sequencer step now in its player call, bit 8
                                                 armed (the step is a candidate), bit 9 its retrigger off was swallowed,
                                                 bit 10 alone: that off had no on, tie_flush releases the note */
    uint8_t tp;                               /* T3: pattern << 5 | step of the last sequencer step played */
#if BOOT_PULSE
    uint8_t bp_k;                             /* boot pulse: bit 7 on, bits 0..5 pads loaded (the spare byte) */
#else
    uint8_t tx;                               /* spare */
#endif
#else
    uint16_t c_ad, c_ad_coal, c_ad_wait, c_ad_paced, c_ad_purged, c_ad_barrier;
    uint16_t c_ad_note;                       /* PATCH_AD issued ahead of a note inside the pacing window */
#endif
    uint8_t ad_ok;                            /* ad_at valid (an issue since the last DSP load) */
    uint8_t cg;                               /* STEP_CHORDS: the record accumulator's project (tm gen, low byte) */
#if BOOT_PULSE
#if ENGINE_ABI3
    uint16_t bp_t;                            /* boot pulse: start tick, low 16 bits (bp_k above holds the rest) */
#else
    uint32_t bp;                              /* boot pulse: bit 31 on, bits 16..23 pads loaded, bits 0..15 start tick */
#endif
#endif
#endif
};
_Static_assert(sizeof(struct a1) <= A1_SIZE, "A1 block");
#if CORE0_SYNTH
#include "core0feed.h"
_Static_assert(Q0_AT + Q0_SIZE == A1_AT, "Q0 block directly below struct a1");
/* N bound: stock offs 8 + ONSET 4 + RELEASE 4 + envelope groups (4 + 1, one N entry each) + tone
 * (4 + 1; emitted only under CORE0_TONE, at most one per ONSET gap) = 26 < 32 (the expanded count, two N entries per group: 31). */
_Static_assert(8 + 4 + 4 + (4 + 1) + (4 + 1) < NQ, "core-0 N bound");
#if FM_PATCH && !ENGINE_ABI3
/* FM_PATCH: the PATCH_FM and MOD_AD latches ride in the same group entry, so N is unchanged (26 entries, admission
 * k + 2). Raw queue entries behind them: 8 stock + 4 ONSET + 4 RELEASE + 5 groups x 4 (ENV pair, PATCH_FM, MOD_AD)
 * + 5 tones = 41 (the expanded count: 31 + 2 x 5), and a dirty full press is 4 KILL + 4 + 4 ONSET + 1 TONE = 13 <= Q0_CAP. */
_Static_assert(8 + 4 + 4 + 5 * FM_GROUP_MAX + 5 == 41 && 4 + FM_GROUP_MAX + 4 + 1 == TONE_RESERVE
               && TONE_RESERVE <= Q0_CAP && FM_GROUP_MAX <= Q0_BATCH, "FM_PATCH queue bound");
#endif
#define K_OURS(k)       ((k) == VK_ONSET || K_PARAM(k) || (k) == VK_REL || (k) == VK_TONE)
#define NQ_PURGE(a, voices, rel, patch, before) nq_purge(a, voices, rel, patch, before)
#else
#define K_OURS(k)       ((k) == VK_ONSET || K_PARAM(k))
#define NQ_PURGE(a, voices, rel, patch, before) nq_purge(a, voices, patch, before)
#define Q0_FLUSH(a)     ((void)0)
#define ENV_MASK        VC_AD_MASK
#define ENV_ISS(a)      (a)->ad_iss
#define ENV_WANT(a)     (a)->ad_want
#define ENV_SET_ISS(a, v)  ((a)->ad_iss = (uint16_t)(v))
#define ENV_SET_WANT(a, v) ((a)->ad_want = (uint16_t)(v))
#endif

#if ENGINE_OPT
#define A_ENG(a)        ((a)->eng)      /* the published engine kind (`pub`) */
__attribute__((noinline))               /* keep the shared state lookup out of line */
#else
#define A_ENG(a)        1u              /* no gate: the engine is always taken as resident (every existing profile) */
#endif
static struct a1 *a1(void)
{
#ifdef A1_AT
    uint32_t p = A1_AT;
    if (!region() || ((struct a1 *)p)->magic != A1_MAGIC)
        return 0;
    return (struct a1 *)p;
#else
    uint32_t p = *(volatile uint32_t *)A1_PTR;
    if (!region() || !p || *(volatile uint32_t *)A1_PTR_CHK != ~p || ((struct a1 *)p)->magic != A1_MAGIC)
        return 0;
    return (struct a1 *)p;
#endif
}

#ifndef ENGINE_FLASH
#define ENGINE_FLASH 1u                 /* the engine kind the flash core-0 stream carries (0: none) */
#endif
#if ENGINE_OPT
/* struct a1 with a synth engine resident on core 0, else 0: every track-8 takeover gates on this */
__attribute__((noinline)) static struct a1 *a8(void)
{
    struct a1 *a = a1();
    return a && a->eng ? a : 0;
}
__attribute__((noinline)) static uint32_t t8_eng(void)
{
    return a8() != 0;
}
#else
#define a8() a1()
#endif

static int32_t ser_cmp(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b);
}

/* ---- engine lock ------------------------------------------------------------------------------------------------ */

static uint32_t eng_lock(void)
{
    uint32_t sem = *(volatile uint32_t *)ENG_CELL + 0xCu;
    SEM_TAKE(sem);
#if CORE0_SYNTH
    Q0->busy |= B_ENG;                        /* our transaction: every entry hook checks this BEFORE locking */
#endif
    return sem;
}

static void eng_unlock(uint32_t sem)
{
    uint32_t cell = sem;
#if CORE0_SYNTH
    Q0->busy &= (uint8_t)~B_ENG;
#endif
    SEM_GIVE(&cell);
}

/* ---- ring admission (engine lock held) ------------------------------------------------------------------------
 * Invariant: an entry is written only into a free slot (free = (cons - prod - 1) & 15 > 0). There is no other
 * write path. P (pq_alloff, pq_kill) is published before N; its boundary is its issue sequence: issuing it purges
 * from N exactly the onsets issued before it (all of N at that moment); onsets issued after stay behind it. */

#if AD_LIVE
static uint32_t ad_ticks(uint32_t ad)
{
    return AD_TICKS(ad_life_blocks(ad & 127u, (ad >> 7) & 127u));
}
#endif

/* The ring write exactly as the original (same frames, same order), plus the generation tags of what was published. */
static void ring_put(struct a1 *a, uint32_t w0, uint32_t w1)
{
    volatile uint32_t *pc = (volatile uint32_t *)PROD_CELL;
#if (CORE0_ONLY && TRIM_RING) || ENGINE_ABI3  /* trim C1: only stock words reach the stock ring (ours go to the core-0
                                                 queue), so none of the class-A bookkeeping below can run */
    {
        uint32_t p = *pc, at = RING + 2 * p;
        SH_WRITE(0, w0 << 8, at);
        SH_WRITE(0, w1 << 8, at + 1);
        p = (p + 1) & 15u;
        *pc = p;
        SH_WRITE(0, p << 8, RING_PROD);
        (void)a;
        return;
    }
#endif
    uint32_t p = *pc, at = RING + 2 * p, k = vc_kind(w0), m = 0;
    if (k == VK_ONSET) {                      /* the DSP expects gen = stored + 1: taken from the mirror now */
        m = vc_onset_mask(w0);
        for (uint32_t v = 0; v < 4; v++)
            if (m >> v & 1)
                vc_onset_publish(&w1, a->gen[v]);
    }
    SH_WRITE(0, w0 << 8, at);
    SH_WRITE(0, w1 << 8, at + 1);
    p = (p + 1) & 15u;
    *pc = p;
    SH_WRITE(0, p << 8, RING_PROD);
    if (k == VK_ONSET) {
        uint32_t t = TICK() | 1u;
        for (uint32_t v = 0; v < 4; v++)
            if (m >> v & 1) {
                a->gen[v] = (uint8_t)((a->gen[v] + 1) & 15u);
                a->v[v].pub_at = t;
#if AD_LIVE
                a->dl[v] = t + ad_ticks(a->ad_pub);
#endif
            }
        a->c_onset++;
    } else if (k == VK_ALLOFF) {
        for (uint32_t v = 0; v < 4; v++)
            a->gen[v] = 0;
        a->c_alloff++;
    } else if (k == VK_KILL) {
        a->c_kill++;
    } else if (k == VK_PATCH) {
        a->c_patch++;
#if AD_LIVE
    } else if (k == VK_AD) {                  /* in force from the DSP's next block, for sounding voices too: raise
                                                 their deadlines to the new full lifetime from now (conservative) */
        uint32_t t = TICK() | 1u, d = t + ad_ticks(w1);
        a->ad_pub = (uint16_t)(w1 & VC_AD_MASK);
        for (uint32_t v = 0; v < 4; v++)
            if (a->v[v].state != V_FREE && a->v[v].pub_at && (int32_t)(d - a->dl[v]) > 0)
                a->dl[v] = d;
        a->c_ad++;
#endif
    }
}

/* Free ring entries; the consumer index is read over SHI only when the cached one says full. A value that is not
 * a ring index gives 0 (nothing is published until a later read succeeds). */
static uint32_t ring_free(struct a1 *a)
{
    uint32_t p = *(volatile uint32_t *)PROD_CELL & 15u, f = (a->cons - p - 1) & 15u;
    if (f && a->cons_ok)
        return f;
    uint32_t c = SH_READ(0, RING_CONS) >> 8;
    a->c_cons_read++;
    if (c > 15) {
        a->c_cons_bad++;
        a->cons_ok = 0;
        return 0;
    }
#if ENGINE_PACK && ENGINE_ABI3
    /* A pack switch reloads the DSP, and every core-0 program start clears shared RAM (P:0x1C60..0x1C67,
     * X:0x30000..0x37FFF, aliased with the ring and both indices), but nothing resets the ARM's producer cell. A
     * cell of 15 against the cleared indices reads full forever: nothing is written, the DSP never advances, and
     * the stock words fill N until no opening barrier fits. Only the ARM writes the DSP's producer word, right after
     * the cell and under the engine lock held here, so a differing word means the DSP restarted: adopt it. */
    uint32_t d = SH_READ(0, RING_PROD) >> 8;
    if (d <= 15 && d != p) {
        *(volatile uint32_t *)PROD_CELL = d;
        p = d;
    }
#endif
    a->cons = (uint8_t)c;
    a->cons_ok = 1;
    return (c - p - 1) & 15u;
}

#if ENGINE_ABI3
static struct a1q *nq_at(struct a1 *a,uint32_t i)
{ return (struct a1q *)&a->producer.n[i]; }
#else
static struct a1q *nq_at(struct a1 *a, uint32_t i)
{
    return &a->nq[(a->nq_head + i) % NQ];
}
#endif


#if ENGINE_ABI3
static void nq_push(struct a1 *a,uint32_t w0,uint32_t w1,uint32_t kind,uint32_t epoch)
{
    (void)epoch;
    if (kind<=VK_STOCK_OTHER) c3p_stock_push(&a->producer,w0,w1);
    else if (a->producer.count<NQ) a->producer.n[a->producer.count++]=(struct c3p_entry){w0,w1};
    a->nq_n=a->producer.count; a->seq++;
}
#else
static void nq_push(struct a1 *a, uint32_t w0, uint32_t w1, uint32_t kind, uint32_t epoch)
{
    struct a1q *e = nq_at(a, a->nq_n++);
    e->w0 = w0;
    e->w1 = w1;
    e->seq = ++a->seq;
    e->kind = (uint8_t)kind;
    e->epoch = (uint8_t)epoch;
}
#endif


#if ENGINE_ABI3
static void nq_del(struct a1 *a,uint32_t i)
{
    for (uint32_t j=i+1;j<a->producer.count;j++) a->producer.n[j-1]=a->producer.n[j];
    a->producer.count--; a->nq_n=a->producer.count;
}
#else
static void nq_del(struct a1 *a, uint32_t i)
{
    for (; i + 1 < a->nq_n; i++)
        *nq_at(a, i) = *nq_at(a, i + 1);
    a->nq_n--;
}
#endif


/* Purge from N, among the entries issued before boundary `before`: the voices in `voices` from onsets (an onset
 * left with none is deleted) and, if `patch`, every patch entry. Entries issued at or after the boundary stay. */
#if CORE0_SYNTH
/* CORE0: also the RELEASE entries of `voices` (rel), and the envelope groups (patch); then orphan groups go (q0_tidy). */
static void q0_tidy(struct a1 *a);
#if ENGINE_ABI3
static void nq_purge(struct a1 *a,uint32_t voices,uint32_t rel,uint32_t patch,uint16_t before)
{
    (void)patch; (void)before;
    /* Call sites are immediate boundaries under the engine lock. Cancel only
     * ONSETs/RELEASEs; their immutable source snapshots must remain in FIFO. */
    for (uint32_t lane=0;lane<4;lane++) if (voices&(1u<<lane)) c3p_cancel(&a->producer,lane);
    if (rel) for (uint32_t i=0;i<a->producer.count;) {
        uint32_t w=a->producer.n[i].w0;
        if (!(w&C3P_STOCK) && (w&~0xE00u)==0xA02000u && (voices&(1u<<((w>>9)&3)))) nq_del(a,i);
        else i++;
    }
    a->nq_n=a->producer.count;
}
#else
static void nq_purge(struct a1 *a, uint32_t voices, uint32_t rel, uint32_t patch, uint16_t before)
{
    for (uint32_t i = 0; i < a->nq_n;) {
        struct a1q *e = nq_at(a, i);
        if ((int16_t)(e->seq - before) < 0 &&
            ((e->kind == VK_ONSET && !vc_onset_strip(voices, &e->w0, &e->w1)) ||
             (rel && e->kind == VK_REL && (voices >> vc_rel_voice(e->w0) & 1u)) ||
             (patch && (K_PARAM(e->kind) || e->kind == VK_TONE)))) {
            a->c_purged++;
            nq_del(a, i);
        } else {
            i++;
        }
    }
    q0_tidy(a);
}
#endif

#include "core0feed.c"
#else
static void nq_purge(struct a1 *a, uint32_t voices, uint32_t patch, uint16_t before)
{
    for (uint32_t i = 0; i < a->nq_n;) {
        struct a1q *e = nq_at(a, i);
        if ((int16_t)(e->seq - before) < 0 &&
            ((e->kind == VK_ONSET && !vc_onset_strip(voices, &e->w0, &e->w1)) ||
             (patch && K_PARAM(e->kind)))) {
            a->c_purged++;
            nq_del(a, i);
        } else {
            i++;
        }
    }
}
#endif

#if CORE0_SYNTH
/* Two targets, one FIFO: the stock ring takes the stock words in order, the core-0 queue takes ours (P first, then
 * ours in N in order; q0_drain). While the queue is not OPEN no entry of ours leaves the ARM (dropped, counted). */
#if ENGINE_ABI3
static void ad_drain(struct a1 *a)
{
    if (!abi3_main_context()) return;
    struct c3p_entry stock;
    while (c3p_stock_peek(&a->producer,&stock) && ring_free(a)) {
        ring_put(a,stock.w0,stock.w1); c3p_stock_pop(&a->producer);
    }
    q0_abi3_sync(a); q0_drain(a);
}
#else
static void ad_drain(struct a1 *a)
{
    if (Q0->ph != Q_OPEN) {
        if (a->pq_alloff || a->pq_kill)
            a->c_gated++;
        a->pq_alloff = a->pq_kill = 0;
        for (uint32_t i = 0; i < a->nq_n;) {
            if (K_OURS(nq_at(a, i)->kind)) {
                a->c_gated++;
                nq_del(a, i);
            } else {
                i++;
            }
        }
    }
    for (uint32_t i = 0; i < a->nq_n;) {
        struct a1q *e = nq_at(a, i);
        if (K_OURS(e->kind)) {
            i++;
            continue;
        }
        if (!ring_free(a))
            break;
        uint32_t w0 = e->w0, w1 = e->w1;
        nq_del(a, i);
        ring_put(a, w0, w1);
    }
    q0_drain(a);
}
#endif

#else
static void ad_drain(struct a1 *a)
{
    if (a->phase == PH_CLOSED) {              /* activation gate at the one publication point: while CLOSED no class-A
                                                 entry leaves the ARM (P flags dropped, our N entries removed) */
        if (a->pq_alloff || a->pq_kill)
            a->c_gated++;
        a->pq_alloff = a->pq_kill = 0;
        for (uint32_t i = 0; i < a->nq_n;) {
            uint32_t k = nq_at(a, i)->kind;
            if (k == VK_ONSET || K_PARAM(k)) {
                a->c_gated++;
                nq_del(a, i);
            } else {
                i++;
            }
        }
    }
    while (a->pq_alloff || a->pq_kill || a->nq_n) {
        if (!ring_free(a))
            return;
        uint32_t w0, w1;
        if (a->pq_alloff) {
            vc_alloff(&w0, &w1);
            a->pq_alloff = 0;
        } else if (a->pq_kill) {              /* one entry per pass; the serializer says which voices it covers */
            uint32_t g = 0;
            for (uint32_t v = 0; v < 4; v++)
                if (a->pq_kill >> v & 1)
                    g |= (uint32_t)a->gen[v] << (4 * v);
            a->pq_kill &= (uint8_t)~vc_kill_entry(a->pq_kill, g, &w0, &w1);
        } else {
            struct a1q *e = nq_at(a, 0);
            w0 = e->w0;
            w1 = e->w1;
            uint32_t ours = e->kind == VK_ONSET || K_PARAM(e->kind), stale = ours && e->epoch != a->pepoch;
            a->nq_head = (uint8_t)((a->nq_head + 1) % NQ);
            a->nq_n--;
            if (stale) {                      /* an older project's onset or patch entry: never published */
                a->c_stale_epoch++;
                continue;
            }
        }
        ring_put(a, w0, w1);
    }
}
#endif

/* Class-A ALL OFF at this point of the issue order (Stop, choke, mute, edit, CC 123, project, recovery, an
 * unexpected forced off of channel 7): purges every queued onset issued before it, cancels a pending KILL
 * (the ALL OFF covers it) and asks the Main task to reset its table. */
#if ENGINE_ABI3
static void issue_alloff(struct a1 *a)
{
    for (uint32_t lane=0;lane<4;lane++) c3p_cancel(&a->producer,lane);
    c3p_all_off(&a->producer); a->producer.kills=0;
    a->reset_seq++; a->seq++; q0_abi3_sync(a);
}
#else
static void issue_alloff(struct a1 *a)
{
    uint16_t b = (uint16_t)(a->seq + 1);
    NQ_PURGE(a, 15, 1, CORE0_SYNTH, b);
    a->pq_alloff = 1;
    a->pq_kill = 0;
    a->alloff_seq = b;
    a->seq = b;
    a->reset_seq++;
}
#endif


/* Collapse sample note-offs: a queued off of channel c with an earlier queued off of c and no note-on of c in
 * between changes nothing at the DSP; it is merged into the earlier one. */
#if ENGINE_ABI3
static uint32_t collapse_offs(struct a1 *a)
{
    uint32_t collapsed=0;
    for (uint32_t i=1;i<a->producer.count;) {
        struct c3p_entry *entry=a->producer.n+i; int32_t prior=-1;
        if ((entry->w0&C3P_STOCK) && vc_kind(entry->w0&C3P_MASK)==VK_STOCK_OFF)
            for (int32_t j=(int32_t)i-1;j>=0;j--) {
                struct c3p_entry *old=a->producer.n+j;
                if (!(old->w0&C3P_STOCK) || vc_stock_ch(old->w0)!=vc_stock_ch(entry->w0)) continue;
                uint32_t kind=vc_kind(old->w0&C3P_MASK);
                if (kind==VK_STOCK_ON) break;
                if (kind==VK_STOCK_OFF) { prior=j; break; }
            }
        if (prior>=0) {
            if (entry->w1==3) a->producer.n[prior].w1=3;
            nq_del(a,i); collapsed++;
        } else i++;
    }
    a->c_collapse+=collapsed; return collapsed;
}
#else
static uint32_t collapse_offs(struct a1 *a)
{
    uint32_t n = 0;
    for (uint32_t i = 1; i < a->nq_n;) {
        struct a1q *e = nq_at(a, i);
        int32_t j = -1;
        if (e->kind == VK_STOCK_OFF)
            for (int32_t k = (int32_t)i - 1; k >= 0; k--) {
                struct a1q *x = nq_at(a, (uint32_t)k);
                if (x->kind == VK_STOCK_ON && vc_stock_ch(x->w0) == vc_stock_ch(e->w0))
                    break;
                if (x->kind == VK_STOCK_OFF && vc_stock_ch(x->w0) == vc_stock_ch(e->w0)) {
                    j = k;
                    break;
                }
            }
        if (j >= 0) {
            if (e->w1 == 3)
                nq_at(a, (uint32_t)j)->w1 = 3;
            nq_del(a, i);
            n++;
        } else {
            i++;
        }
    }
    a->c_collapse += (uint16_t)n;
    return n;
}
#endif


/* Room in N for one non-droppable entry, lossless first: collapse sample offs; else evict the newest queued sample
 * note-on; else ALL OFF recovery (purges our onsets; N holds at most one onset per voice, so this is a last resort
 * the static bound makes unreachable). Returns 0 only if nothing frees a slot, which the bound excludes; the caller
 * then counts the entry as lost (never written over unread data). */
#if ENGINE_ABI3
static uint32_t make_room(struct a1 *a)
{
    if (a->producer.count<NQ) return 1;
    if (collapse_offs(a)) return 1;
    for (uint32_t i=a->producer.count;i;i--) if ((a->producer.n[i-1].w0&C3P_STOCK) &&
        vc_kind(a->producer.n[i-1].w0&C3P_MASK)==VK_STOCK_ON) {
        nq_del(a,i-1); a->c_evict_on++; return 1;
    }
    /* Preserve non-droppable stock offs: ordinary epoch reconciliation may
     * cancel queued engine work, never reinterpret or overwrite stock words. */
    c3p_latch(&a->producer); q0_abi3_flush(a); a->c_recover++;
    return a->producer.count<NQ;
}
#else
static uint32_t make_room(struct a1 *a)
{
    while (a->nq_n >= NQ) {
        if (collapse_offs(a))
            continue;
        int32_t last = -1;
        uint32_t ours = 0;
        for (uint32_t i = 0; i < a->nq_n; i++) {
            if (nq_at(a, i)->kind == VK_STOCK_ON)
                last = (int32_t)i;
            ours |= nq_at(a, i)->kind == VK_ONSET;
        }
        if (last >= 0) {
            nq_del(a, (uint32_t)last);
            a->c_evict_on++;
        } else if (ours) {
            a->c_recover++;
            issue_alloff(a);
        } else {
            return 0;
        }
    }
    return 1;
}
#endif


/* A non-droppable entry (sample word, patch entry): straight into the ring when nothing waits and a slot is free,
 * else at the tail of N. */
#if ENGINE_ABI3
static void put_n(struct a1 *a,uint32_t w0,uint32_t w1,uint32_t epoch)
{
    (void)epoch; ad_drain(a);
    if (!q0_stock_waiting(a) && ring_free(a)) { ring_put(a,w0,w1); a->c_direct++; return; }
    if (!make_room(a)) { a->c_overflow++; return; }
    c3p_stock_push(&a->producer,w0,w1); q0_abi3_sync(a); a->c_deferred++;
    ad_drain(a);
}
#else
static void put_n(struct a1 *a, uint32_t w0, uint32_t w1, uint32_t epoch)
{
    ad_drain(a);
#if CORE0_SYNTH                               /* a stock word goes straight to the ring if no stock word waits */
    if (!K_OURS(vc_kind(w0)) && !q0_stock_waiting(a) && ring_free(a)) {
#else
    if (!a->pq_alloff && !a->pq_kill && !a->nq_n && ring_free(a)) {
#endif
        a->c_direct++;
        ring_put(a, w0, w1);
        return;
    }
    if (!make_room(a)) {
        a->c_overflow++;                      /* excluded by the bound; counted, never written over unread data */
        return;
    }
    a->c_deferred++;
    nq_push(a, w0, w1, vc_kind(w0), epoch);
    ad_drain(a);
}
#endif


/* ---- voice_emit: the semantic interface (engine lock held) ------------------------------------------------------ */

/* All-or-nothing chord admission, decided before allocation: either every entry of the onset can be published
 * now (nothing waits and the ring has room for all of them) or all of them fit in N below the onset reserve. */
#if ENGINE_ABI3
static uint32_t voice_onset_room(struct a1 *a,uint32_t voices)
{
    ad_drain(a);
    if (!a->producer.open || a->producer.resync || voices>a->producer.lanes) return 0;
    uint32_t values[26], changed=0;
    q0_abi3_sources(a,values);
    for (uint32_t id=0;id<26;id++) if ((a->producer.wanted&(1u<<id)) &&
        (!(a->producer.valid&(1u<<id)) || c3p_issued(&a->producer,id)!=values[id] || (id==15 && a->producer.transport_pending))) changed|=1u<<id;
    struct c3p_entry entries[16]; uint32_t n=c3p_parameters(entries,changed,values);
    return c3p_values_ok(&a->producer,values) && n+voices<=24 && a->producer.count+n+voices<=NQ;
}
#else
static uint32_t voice_onset_room(struct a1 *a, uint32_t nvoices)
{
    uint32_t k = vc_onset_entries((1u << nvoices) - 1u);
    ad_drain(a);
#if CORE0_SYNTH                               /* the whole press reserved before either envelope half: k ONSET + the
                                                 envelope group + a tone entry */
    return a->nq_n + k + 2u <= NQ - NQ_ONSET_RESERVE;
#else
    if (!a->pq_alloff && !a->pq_kill && !a->nq_n && ring_free(a) >= k)
        return 1;
    return a->nq_n + k <= NQ - NQ_ONSET_RESERVE;
#endif
}
#endif


/* Publishes or queues every entry of the onset in order; a chord may straddle blocks (entries are consumed one per
 * block), but none of its entries is ever dropped alone: only an ALL OFF (which also damps the published ones) or
 * a KILL of its voices removes queued entries. */
#if CORE0_SYNTH
#if ENGINE_ABI3
static void voice_emit_onset_t(struct a1 *a,uint32_t mask,const uint8_t *notes,uint32_t velocity,uint32_t tune)
{
    uint32_t values[26], count=0; struct c3p_note onset[4];
    q0_abi3_sources(a,values);
    for (uint32_t lane=0;lane<a->producer.lanes;lane++) if (mask&(1u<<lane)) {
        uint32_t pitch=vc_tune_pitch(notes[lane],tune);
        onset[count++]=(struct c3p_note){pitch&0x7FFFFFu,lane,pitch>>24,velocity?velocity:1};
    }
    if (!c3p_press(&a->producer,values,onset,count)) { a->c_drop_on++; c3p_latch(&a->producer); }
    q0_abi3_sync(a); ad_drain(a);
}
#else
static void voice_emit_onset_t(struct a1 *a, uint32_t mask, const uint8_t *note, uint32_t vel, uint32_t tune)
{
    for (uint32_t v = 0; v < 4; v++)
        if (mask >> v & 1u) {
            uint32_t w0, w1;
            vc_onset_tuned(v, note[v], tune, vel, &w0, &w1);
            a->c_deferred++;
            nq_push(a, w0, w1, VK_ONSET, a->pepoch);     /* room reserved by voice_onset_room() */
        }
    ad_drain(a);
}
#endif

#endif

static void voice_emit_onset(struct a1 *a, uint32_t mask, const uint8_t *note, uint32_t vel)
{
    uint32_t w[4][2], n = vc_onset_words(mask, note, vel, w);
    for (uint32_t i = 0; i < n; i++) {
        if (!a->pq_alloff && !a->pq_kill && !a->nq_n && ring_free(a)) {
            a->c_direct++;
            ring_put(a, w[i][0], w[i][1]);
        } else {
            a->c_deferred++;
            nq_push(a, w[i][0], w[i][1], VK_ONSET, a->pepoch);   /* room checked by voice_onset_room() */
        }
    }
    ad_drain(a);
}

#if ENGINE_ABI3
static void voice_emit_kill(struct a1 *a,uint32_t mask)
{
    for (uint32_t lane=0;lane<a->producer.lanes;lane++) if (mask&(1u<<lane)) {
        c3p_cancel(&a->producer,lane); c3p_kill(&a->producer,lane,a->producer.generation[lane]);
    }
    q0_abi3_sync(a);
}
#else
static void voice_emit_kill(struct a1 *a, uint32_t mask)
{
    uint16_t b = (uint16_t)(a->seq + 1);
    NQ_PURGE(a, mask, 1, 0, b);
    a->pq_kill |= (uint8_t)mask;
    a->kill_seq = b;
    a->seq = b;
    ad_drain(a);
}
#endif


static void voice_emit_alloff(struct a1 *a)
{
    issue_alloff(a);
    ad_drain(a);
}

/* The fixed v0.1 patch (voice-command-abi 5.1 boot bank values, T60 2 s decay_k and env_floor; the stored patch 7 is A3's to map). A new
 * transaction replaces any queued older one (DATA and COMMIT), so N holds at most one. */
static uint32_t patch_value(uint32_t i)
{
    return i == 0 ? 0 : i == 1 ? 0x100000u : i == 2 ? 0x2AAAABu : i == 3 ? 0x7FB4B6u : 0x400u;
}

static void voice_emit_patch(struct a1 *a)
{
    if (!A1_PATCH)
        return;
    NQ_PURGE(a, 0, 0, 1, (uint16_t)(a->seq + 1));
    a->epoch = (uint8_t)(a->epoch % 63u + 1u);
    uint32_t w0, w1;
    for (uint32_t i = 0; i < PATCH_FIELDS; i++) {
        vc_pdata(i, a->epoch, patch_value(i), &w0, &w1);
        put_n(a, w0, w1, a->pepoch);
    }
    vc_pcommit(PATCH_FIELDS, a->epoch, &w0, &w1);
    put_n(a, w0, w1, a->pepoch);
}

#if AD_LIVE
/* ---- PATCH_AD (engine lock held unless noted) ---------------------------------------------------------------------
 * Source: track 8's stock parameters 7 (Start) and 8 (Length), coarse part. Mapping: attack = Start, decay = Length,
 * both identity over 0..127. The stock default Start 0 = attack 0; projects start at Length 64 = decay 64 (T60 2 s,
 * the fixed envelope of the builds without AD_LIVE): ad_preapply. */
static uint32_t ad_attack_of(uint32_t start)
{
    return start & 127u;
}

static uint32_t ad_decay_of(uint32_t length)
{
    return length & 127u;
}

/* The values in force on track 8's channel (pure reads, any task); the last known ones if the channel does not
 * check out. */
static uint32_t ad_read(struct a1 *a)
{
    uint32_t ch = pl_channel(rw(PL_R_CELL), A1_T);
    if (!ch)
        return ENV_WANT(a);
#if CORE0_SYNTH                               /* snapshot A, D, S, R: macros 2..5 = params 7..10 */
    return ad_attack_of(PL_GET(ch, 7) & 0x7Fu) | ad_decay_of(PL_GET(ch, 8) & 0x7Fu) << 7 |
           (PL_GET(ch, 9) & 0x7Fu) << 14 | (PL_GET(ch, 10) & 0x7Fu) << 21;
#else
    return ad_attack_of(PL_GET(ch, 7) & 0x7Fu) | ad_decay_of(PL_GET(ch, 8) & 0x7Fu) << 7;
#endif
}

/* Issue (or coalesce) the latest values; mode AD_KNOB (Main pass: knob, CC, lock with no note), AD_NOTE (a track-8
 * press, before its onset is admitted) or AD_BAR (barrier).
 * Order: a PATCH_AD issued before an ONSET always reaches the DSP before it (FIFO). Changed values are ALWAYS issued
 * ahead of the next ONSET (AD_NOTE: pacing exception), because a late packet cannot restore a slow attack the note has
 * already passed. The newest queued PATCH_AD takes the latest values in place while no ONSET is queued behind it;
 * one with an ONSET behind it is never rewritten. A queued PATCH_AD followed by a later one with no ONSET in between
 * is superseded and deleted, so N holds at most one PATCH_AD per queued ONSET entry plus one.
 * AD_KNOB issues only with no PATCH_AD queued and at least AD_PACE_MS after the previous issue (minimum spacing). */
enum { AD_KNOB, AD_NOTE, AD_BAR };
#if FM_PATCH
/* FM_PATCH: the group also carries the FM latches (fm_patch.h), so "the values" are the envelope, PATCH_FM and MOD_AD
 * together: the same issue, coalescing and supersede rules apply to all three as one snapshot. */
#define FM_SAME(w0, w1, env) (((w1) & ENV_MASK) == (env) && fmn_fm(w0, w1) == Q0->fm_want && fmn_md(w0) == Q0->md_want)
#endif
#if ENGINE_ABI3
static void ad_service(struct a1 *a,uint32_t want,uint32_t mode)
{ (void)a; (void)want; (void)mode; }
#else
static void ad_service(struct a1 *a, uint32_t want, uint32_t mode)
{
    uint32_t now = TICK();
    ENV_SET_WANT(a, want);
#if FM_PATCH
    q0_fm_read();
#endif
    int32_t q = -1;
    uint32_t behind = 0;
    for (uint32_t i = 0; i < a->nq_n; i++) {
        uint32_t k = nq_at(a, i)->kind;
        if (k == VK_AD) {
            if (q >= 0 && !behind) {          /* superseded: nothing between it and this one uses the values */
#if FM_PATCH
                nq_at(a, i)->w1 |= nq_at(a, (uint32_t)q)->w1 & FMN_BAR;   /* the later one inherits a barrier */
#endif
                nq_del(a, (uint32_t)q);
                a->c_ad_coal++;
                i--;
            }
            q = (int32_t)i, behind = 0;
        } else if (q >= 0 && k == VK_ONSET) {
            behind = 1;
        }
    }
    if (q >= 0 && !behind) {
        struct a1q *e = nq_at(a, (uint32_t)q);
#if FM_PATCH
        if (!FM_SAME(e->w0, e->w1, want)) {   /* coalesced in place, the barrier mark kept */
            e->w0 = fmn_w0(Q0->fm_want, Q0->md_want);
            e->w1 = fmn_w1(want, Q0->fm_want, e->w1 & FMN_BAR);
            ENV_SET_ISS(a, want);
            Q0->fm_iss = Q0->fm_want;
            Q0->md_iss = Q0->md_want;
            a->c_ad_coal++;
        }
#else
        if ((e->w1 & ENV_MASK) != want) {
            uint32_t w0;
            vc_ad(want, &w0, &e->w1);         /* coalesced: the queued snapshot takes the latest values */
            ENV_SET_ISS(a, want);
            a->c_ad_coal++;
        }
#endif
        return;
    }
#if FM_PATCH
    if (mode != AD_BAR && want == ENV_ISS(a) && Q0->fm_want == Q0->fm_iss && Q0->md_want == Q0->md_iss)
        return;
#else
    if (mode != AD_BAR && want == ENV_ISS(a))
        return;
#endif
    uint32_t early = a->ad_ok && (int32_t)(now - a->ad_at) < (int32_t)AD_PACE_MS;
    if (mode == AD_KNOB) {
        if (q >= 0) {                         /* one queued already (an ONSET behind it): wait for its publication */
            a->c_ad_wait++;
            return;
        }
        if (early) {
            a->c_ad_paced++;
            return;
        }
    } else if (mode == AD_NOTE && early) {
        a->c_ad_note++;                       /* pacing exception: the values go ahead of the note */
    }
#if FM_PATCH                                  /* our group: straight into N (put_n would classify it by word0) */
    a->ad_at = now;                           /* the actual tick; validity in ad_ok */
    a->ad_ok = 1;
    ENV_SET_ISS(a, want);
    Q0->fm_iss = Q0->fm_want;
    Q0->md_iss = Q0->md_want;
    ad_drain(a);
    if (!make_room(a)) {
        a->c_overflow++;
        return;
    }
    a->c_deferred++;
    nq_push(a, fmn_w0(Q0->fm_want, Q0->md_want), fmn_w1(want, Q0->fm_want, mode == AD_BAR), VK_AD, a->pepoch);
    ad_drain(a);
#else
    uint32_t w0, w1;
    vc_ad(want, &w0, &w1);
    a->ad_at = now;                           /* the actual tick; validity in ad_ok */
    a->ad_ok = 1;
    ENV_SET_ISS(a, want);
    put_n(a, w0, w1, a->pepoch);
#endif
}
#endif


/* Barrier (ALL OFF from Stop, choke, edit, CC 123, project change; boot ALL OFF of a DSP load): every queued
 * PATCH_AD (any epoch) is purged and the current values are published behind the ALL OFF, before any later note. */
#if ENGINE_ABI3
static void ad_barrier(struct a1 *a)
{
    if (!a->producer.open || a->producer.resync) return;
    uint32_t values[26]; q0_abi3_sources(a,values);
    if (!c3p_press(&a->producer,values,0,0)) c3p_latch(&a->producer);
    q0_abi3_sync(a);
}
#else
static void ad_barrier(struct a1 *a)
{
    for (uint32_t i = 0; i < a->nq_n;) {
        if (nq_at(a, i)->kind == VK_AD) {
            a->c_ad_purged++;
            nq_del(a, i);
        } else {
            i++;
        }
    }
    a->c_ad_barrier++;
    ad_service(a, ad_read(a), AD_BAR);
#if CORE0_TONE                                /* and the current tone, always (an epoch drops the DSP's tone caches) */
    q0_tone(a, q0_tone_read(), TONE_BAR);
#endif
}
#endif

#define AD_BARRIER(a)   ad_barrier(a)

/* ---- New-project default Length 64 ------------------------------------------------------------------------------
 * A project whose track 8 never had the synth, i.e. T1 patch slot 7 unset (synth_settings.h; also an all-zero T1
 * block), and whose track-8 Length is exactly the stock default 127/127 (coarse/fine)
 * gets Length 64/0. Patch slot 7 is created at the same time (codec defaults; its fields stay unused and hidden), so
 * the project is converted once: a later save keeps whatever the user sets, 127 included. A slot that is set (or
 * unknown) and a read-only T1 block are never touched. The slot is created whatever the Length was, so a later 127 is
 * kept as well. */
#define AD_LEN_NEW      64u
#define MIDI_ROOT       0x20006EECu     /* MIDI dispatcher object; + 0x60: its src-4 parameter thunk (MIDI CC in) */

#if !ENGINE_ABI3 /* FM207 patch/default migrations never run for a generic engine. */
/* Track 8's Length, coarse << 7 | fine, of a channel-layout buffer (the store's saved channel values), read with
 * the stock getter through a stand-in channel: descriptors of the real channel, buffer pointer = buf. */
static uint32_t ad_len14(uint32_t ch, uint32_t buf)
{
    uint32_t f[4] = {0, rw(ch + 4), 0, (uint32_t)&buf};
    return (PL_GET((uint32_t)f, 8) & 0x7Fu) << 7 | (PL_GET((uint32_t)f, 15) & 0x7Fu);
}

static uint32_t ad_slot_unset(volatile uint8_t *b, uint32_t why)
{
    return why == TM_EMPTY || (why == TM_OK && syn_patch_status(b + SYN_PATCH_AT) == SYN_UNSET);
}

#if FB_MACRO1
/* Codec 2 version 3 at its defaults (Tune 64), one out-of-line copy. */
__attribute__((noinline)) static void ad_fm_new(volatile uint8_t *p)
{
    syn_fm_create(p);
}
#endif

/* Create patch slot 7 in block b (status why: EMPTY or OK with the slot unset), the block header too if it was
 * empty (as tm_edit does), then the CRC. Under the suspension, by the caller. */
__attribute__((noinline)) static void ad_make_slot(volatile uint8_t *b, uint32_t why)
{
    if (why == TM_EMPTY) {
        wr32(b, TM_BLK_MAGIC);
        b[4] = TM_VERSION;
        b[5] = 0;
        b[6] = (uint8_t)TM_EXT_LEN;
        b[7] = (uint8_t)(TM_EXT_LEN >> 8);
    }
#if FB_MACRO1                                 /* codec 2 version 3 at once: never mistaken for a 0.2.0 slot */
    ad_fm_new(b + SYN_PATCH_AT);
#else
    syn_patch_create(b + SYN_PATCH_AT);
#endif
    wr32(b + TM_CRC_AT, tm_crc(b, TM_CRC_AT));
}

#if FB_MACRO1
/* A block whose slot is of 0.2.0 or older (syn_fm_old): converted once by ad_fb_convert. */
__attribute__((noinline)) static uint32_t ad_fb_old(volatile uint8_t *b, uint32_t why)
{
    return why == TM_OK && syn_fm_old(b + SYN_PATCH_AT);
}
/* A slot of 0.2.0 or older (syn_fm_old) -> codec 2 version 3, once, so the project sounds as before: its Tune
 * (channel parameter 6, `tune`) moves to +4, and its feedback (+4 of codec 2; the default of codec 1) is returned as
 * the new parameter-6 value, which the caller writes. Other bytes are kept. Under the suspension, by the caller. */
__attribute__((noinline)) static uint32_t ad_fb_convert(volatile uint8_t *b, uint32_t tune)
{
    volatile uint8_t *p = b + SYN_PATCH_AT;
    uint32_t fb = FM_DEF_FB;
    if (p[SP_CODEC] == SYN_PATCH_FM) {
        fb = p[SF_FB] <= 127u ? p[SF_FB] : FM_DEF_FB;
        p[SP_VERSION] = SYN_PATCH_FM_VERSION;
    } else {
        ad_fm_new(p);
    }
    p[SF_TUNE] = (uint8_t)(tune & 0x7Fu);
    wr32(b + TM_CRC_AT, tm_crc(b, TM_CRC_AT));
    return syn_p6_of_fb(fb);
}

/* Track 8's parameter 6 in a channel-layout buffer (as ad_len14). */
static uint32_t ad_p6(uint32_t ch, uint32_t buf)
{
    uint32_t f[4] = {0, rw(ch + 4), 0, (uint32_t)&buf};
    return PL_GET((uint32_t)f, 6) & 0x7Fu;
}
#endif

#endif

#if FM_BANKVIEW
#define SV_BASE_AT      0x28CECu        /* store: each track's selected sample slot (the base; the refresh copies it into
                                           the base observable and channel parameter 0) */
#define OBS_SETP        ((uint32_t (*)(uint32_t, uint32_t))0x0803FD27u)   /* (cell, i): element i, writable */
#define AD_M6_NEW       96u             /* new projects: macro 6 (FM depth, channel parameter 11) = 96 */
#define ST_RESET        ((void (*)(uint32_t))0x08032DB3u)   /* the stock store reset (new project) */

/* ---- Fresh creation ----------------------------------------------------------------------------
 * The new-project defaults (slot 0, M6 96) are written only when the stock firmware created a new project. Our four
 * hooks wrap its store reset where a project operation creates one: hook_rst_absent (an empty slot selected),
 * hook_rst_tail (a loaded file that is not a valid project), hook_rst_clear (clear) and hook_rst_pack (a pack switch
 * with no file for the slot). Each runs the reset, then sets a1's flag, which the next refresh consumes
 * (ad_preapply). A valid project loaded sets nothing, so an old or imported project keeps its slot byte and M6 as
 * stored (its Length too, except the 0.1.1 conversion of exactly 127/127 to 64/0 in ad_preapply / ad_boot_default);
 * the boot project is never given the defaults. */
void hook_store_reset(uint32_t store)
{
    ST_RESET(store);
#if ENGINE_ABI3 && !FAR_PART
    engctl_new_project(store);
#elif !ENGINE_ABI3
    struct a1 *a = a1();
    if (a)
        a->fresh = 1;
#endif
}
void hook_rst_absent(uint32_t store) __attribute__((alias("hook_store_reset")));
void hook_rst_tail(uint32_t store) __attribute__((alias("hook_store_reset")));
void hook_rst_clear(uint32_t store) __attribute__((alias("hook_store_reset")));
void hook_rst_pack(uint32_t store) __attribute__((alias("hook_store_reset")));

/* Codec 2 version 1 -> 2, once (the older 7302 / 7303 file format): algorithm +2 (0..1) and bank +3
 * (0..15) are validated independently, an invalid field reading 0, and only then composed into track 8's selected
 * slot bank + 16 x algorithm `sel` (the store byte the refresh applies, or 0 for the caller to send); then the
 * version byte 2 and the CRC. Bytes +2 and +3 stay as they were (reserved, preserved), every other byte too. Under
 * the suspension, by the caller. Returns the slot. */
#if !ENGINE_ABI3
__attribute__((noinline)) static uint32_t ad_fm_convert(volatile uint8_t *b, uint32_t sel)
{
    volatile uint8_t *p = b + SYN_PATCH_AT;
    uint32_t a = p[SF_ALGO], f = p[SF_BANK];
    f = (f < FM_BANKS ? f : 0u) + (a < FM_ALGOS ? 16u * a : 0u);
    if (sel)
        *(volatile uint8_t *)sel = (uint8_t)f;
#if FB_MACRO1
    p[SP_VERSION] = 2u;                       /* version 2; ad_fb_convert then takes it to 3 */
#else
    p[SP_VERSION] = SYN_PATCH_FM_VERSION;
#endif
    wr32(b + TM_CRC_AT, tm_crc(b, TM_CRC_AT));
    return f;
}
#endif
#endif

/* Before every stock project refresh (load / absent slot, clear, pack switch; trackmodes.c TM_HOOK): the store is
 * the project about to be applied, and the refresh loads the channels, their value cells and displays from it, so
 * the new Length is consistent everywhere from the first moment and the project's first PATCH_AD carries it. Inside
 * the project operation (no save can run), under the suspension like tm_apply. */
__attribute__((noinline)) static void ad_preapply(uint32_t P)
{
#if ENGINE_ABI3
    (void)P; return;
#else

    uint32_t s = store_of(P), ch = s ? pl_channel(rw(P + 0x54), A1_T) : 0;
#if FM_BANKVIEW
    struct a1 *a = a1();
    if (!a)
        return;
    uint32_t fresh = a->fresh;                /* a stock new project (hook_store_reset), consumed by this refresh */
    a->fresh = 0;
    if (!ch || !A_ENG(a))
        return;
#else
    if (!ch || !a1())
        return;
#endif
    volatile uint8_t *b = (volatile uint8_t *)(s + TM_EXT);
    uint32_t buf = s + PL_SER_AT + PL_SER_LEN * A1_T;
    SUSPEND_ALL();
    uint32_t why = tm_check(b);
    if (ad_slot_unset(b, why)) {
        if (ad_len14(ch, buf) == 0x3FFFu) {   /* the one preservation exception (0.1.1, kept deliberately): a stored Length
                                                 (decay, parameters 8 / 15) of
                                                 exactly 127/127 becomes 64/0, once; attack, M6, the slot and every
                                                 other Length stay as stored */
            pl_put(ch, 8, buf, AD_LEN_NEW);
            pl_put(ch, 15, buf, 0);
        }
        ad_make_slot(b, why);                 /* the metadata; every other channel value and slot byte as stored */
#if FM_BANKVIEW
        if (fresh) {                          /* a stock new project only: slot 0, Unity under serial4 (the selected
                                                 slot, which the refresh copies into the base and channel parameter 0),
                                                 and FM depth 96 */
            *(volatile uint8_t *)(s + SV_BASE_AT + A1_T) = (uint8_t)FM_DEF_BANK;
            pl_put(ch, 11, buf, AD_M6_NEW);
#if FB_MACRO1
            pl_put(ch, 6, buf, FB_P6_LO);     /* feedback 0 (stock: Tune 64) */
#endif
        }
    } else if (why == TM_OK && syn_fm_v1(b + SYN_PATCH_AT)) {
        ad_fm_convert(b, s + SV_BASE_AT + A1_T);
#endif
    }
#if FB_MACRO1                                 /* a 0.2.0 or older slot (a v1 slot converted just above included) */
    if (ad_fb_old(b, why))
        pl_put(ch, 6, buf, ad_fb_convert(b, ad_p6(ch, buf)));
#endif
    RESUME_ALL();
#endif
}

/* A project in force that no refresh has applied (the boot project, tm site 0): the same conversion on the live
 * project, Main task (the DSP ready tail, before the boot barrier, and every Main pass until it is done). The slot
 * is written with tm_edit's gates (BUSY: again on the next pass; an EMPTY apply whose block is no longer all zero:
 * never), then Length 64 / fine 0 goes through the MIDI-in source of the parameter dispatcher (src 4: channel, value
 * cell and display as CC 87 / 23 would write them, no MIDI out; the p-lock fix sees a base write). */
/* The parameter dispatcher's MIDI-in source thunk (src 4), checked down to the engine; 0 if anything is unexpected. */
static uint32_t ad_cc_thunk(void)
{
    uint32_t m = rw(MIDI_ROOT), th = in_sram(m, 0x64) ? rw(m + 0x60) : 0;
    return in_sram(th, 12) && rw(th) == PL_THUNK_VT && *(volatile uint8_t *)(th + 8) == 4 && pl_engine(rw(th + 4))
        ? th : 0;
}

#if !ENGINE_ABI3
static void ad_boot_default(void)
{
#if ENGINE_OPT
    if (!a8())
        return;
#endif
    struct state *st = region();
    struct tm *t = st ? tm_attach(st) : 0;
    if (!t || !t->store || t->site != 0 || store_of(t->P) != t->store)
        return;
    volatile uint8_t *b = (volatile uint8_t *)(t->store + TM_EXT);
#if FB_MACRO1                                 /* also any 0.2.0 or older slot (ad_fb_convert), v1 included */
    if (!ad_slot_unset(b, t->why) && !ad_fb_old(b, t->why))
        return;
#elif FM_BANKVIEW                             /* also a codec-2 version-1 slot: converted once (ad_fm_convert) */
    if (!ad_slot_unset(b, t->why) && !(t->why == TM_OK && syn_fm_v1(b + SYN_PATCH_AT)))
        return;
#else
    if (!ad_slot_unset(b, t->why))
        return;
#endif
    uint32_t ch = pl_channel(rw(PL_R_CELL), A1_T), th = ad_cc_thunk();
    if (!ch || !th)
        return;
    uint32_t def = (PL_GET(ch, 8) & 0x7Fu) == 127u && (PL_GET(ch, 15) & 0x7Fu) == 127u, done = 0;
#if FM_BANKVIEW
    uint32_t fam = 0;
#endif
#if FB_MACRO1
    uint32_t tune = PL_GET(ch, 6) & 0x7Fu, p6 = 0, fbd = 0;
#endif
    SUSPEND_ALL();
    if (!(st->tok & TOK_CONTENT) && phase(t->P) == 0 && ad_slot_unset(b, t->why) &&
        (t->why != TM_EMPTY || all_zero(b, TM_EXT_LEN))) {
        ad_make_slot(b, t->why);              /* the records and the scales sub-record are unchanged: no copy */
        t->why = TM_OK;
        t->writes++;
        done = 1;
#if FM_BANKVIEW
    } else if (!(st->tok & TOK_CONTENT) && phase(t->P) == 0 && t->why == TM_OK && syn_fm_v1(b + SYN_PATCH_AT)) {
        fam = ad_fm_convert(b, 0);            /* the block now; the slot through the CC-8 path below */
        t->writes++;
        done = 2;
#endif
    }
#if FB_MACRO1                                 /* the block now; parameter 6 through the CC-21 path below */
    if (!(st->tok & TOK_CONTENT) && phase(t->P) == 0 && ad_fb_old(b, t->why)) {
        p6 = ad_fb_convert(b, tune);
        t->writes++;
        fbd = 1;
    }
#endif
    RESUME_ALL();
#if FB_MACRO1
    if (fbd)
        ((pl_sink_fn)rw(rw(th)))(th, 16u * A1_T, p6);
#endif
#if FM_BANKVIEW
    if (done == 1 && def) {                   /* LSB first, then the MSB, as the macro page sends a 14-bit pair */
#else
    if (done && def) {                        /* LSB first, then the MSB, as the macro page sends a 14-bit pair */
#endif
        ((pl_sink_fn)rw(rw(th)))(th, 16u * A1_T + 15u, 0);
        ((pl_sink_fn)rw(rw(th)))(th, 16u * A1_T + 2u, AD_LEN_NEW);
    }
#if FM_BANKVIEW                               /* the v1 conversion only (done 2): the converted slot is sent as
                                                 channel parameter 0 (the CC-8 source) and set and notified in the
                                                 project's base cell, as a CC 8 does, so the store byte follows. The boot
                                                 project (done 1: slot unset) keeps
                                                 its slot and M6 as stored: no defaults at boot (hook_store_reset) */
    if (done == 2) {
        ((pl_sink_fn)rw(rw(th)))(th, 16u * A1_T + 8u, fam);
        uint32_t bc = rw(t->P + 0x9Cu + 4u * A1_T);
        if (in_sram(bc, 0x14)) {
            *(volatile uint8_t *)OBS_SETP(bc, 0) = (uint8_t)fam;
            NOTIFY(bc);
        }
    }
#endif
}

#endif

/* ---- Track 8 ignores slice mode --------------------------------------------------------------------------------
 * With track t's setting C (channel parameter 4) = 1, the track is in slice mode. What that changes, as observed:
 *  1. macro page: macros 2 / 3 edit the selected slice's start / end instead of Start / Length (the page's flag
 *     + 0x4F); no Start / Length change, no lock record, no MIDI out;
 *  2. lock playback: Start / Length locks do not play (lane bits 1 / 2 of the track's lane mask are cleared);
 *  3. save: Start / Length (params 7 / 14, 8 / 15) are saved as their defaults 0 / 0, 127 / 127;
 *  4. notes: a note writes the slice's start / end into params 7 / 14, 8 / 15 (bypassed for track 8 by hook_nm_on);
 *  5. Note view keyboard: the slice layout instead of the chromatic one;
 *  6. Note view pad colours: the slice-marker pads are lit instead of the root pads;
 *  7. Sample view audition and steps set from a held Sample-view pad use router note 12 (slice 0);
 *  8. the Up / Down arrows and the expanded Note view (below).
 * MIDI CC 22 / 23 (dispatcher src 4) and host_param are not gated by setting C. For track 8 each of 1..3 and 5..8 is
 * undone right after (or around) the stock code; setting C itself, the slice table and the project bytes are left
 * alone. */
#define NM_VT           0x08067B24u                 /* slice converter check (its vtable word 0, hook_nm_on's site) */
#define NM_OBS          ((fn4_t)0x0803AD3Du)        /* its observer entry, this = converter + 4 */
#define NM_LANES_ON     ((fn4_t)0x0803B13Bu)        /* (conv, t): lane bits 1 / 2 of track t set again */
#define MP_OBS          ((fn4_t)0x080584DBu)        /* macro page observer entry, this = page + 8 */
#define MP_LED          ((fn4_t)0x080586E7u)        /* (page, k): knob k's light */
typedef uint32_t (*fn6_t)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
#define SAVE_POST       ((fn6_t)0x080472E3u)        /* the save's job post, after the slice-mode reset */
#define MP_INIT         ((fn4_t)0x0805862Du)        /* macro page: every knob's light (constructor) */
typedef uint64_t (*fn4l_t)(uint32_t, uint32_t, uint32_t, uint32_t);
#define KB_NEW          ((fn4l_t)0x08055DEDu)       /* keyboard constructor */
#define KB_CLEAR        ((fn4_t)0x08055E59u)        /* (kb): table, reverse map, partners, markers cleared */
#define KB_CHROM        ((fn4_t)0x08055E8Du)        /* (kb): the chromatic layout */
#define NV_COL          ((fn4_t)0x0805DABFu)        /* Note view pad colour */
#define SV_PRESS        ((fn4_t)0x0805C1ADu)        /* Sample view pad press */
#define STEP_NEW        ((fn4_t)0x0805E5A1u)        /* a step set from a held Sample-view pad */
#define STEP_SET        ((fn4_t)0x08054A5Du)        /* (array, step, byte): a step's note */

/* Track 8's value cell (QB: the macro values and, at element 0xC, setting C; the cell track 8's keyboard observes,
 * + 0x198), through the MIDI-in source and the engine; 0 if unexpected. Independent of the page on screen. */
static uint32_t ad_qb8(void)
{
    uint32_t th = ad_cc_thunk();
    return th ? pl_qb(pl_engine(rw(th + 4)), 4 * A1_T) : 0;
}

/* 1: track 8's macro page edits Start / Length whatever setting C says. Returns 1 if it had to clear the flag. */
static uint32_t ad_page_flag(uint32_t page)
{
    if (!a8() || !in_sram(page, 0x68) || rw(page) != PL_MACRO_VT || *(volatile uint16_t *)(page + 0x44) != 16u * A1_T
        || !*(volatile uint8_t *)(page + 0x4F))
        return 0;
    *(volatile uint8_t *)(page + 0x4F) = 0;
    return 1;
}

static void ad_noslice_page(uint32_t page)
{
    if (ad_page_flag(page)) {
        MP_LED(page, 1, 0, 0);                /* the two knobs' lights as on a track that is not slicing */
        MP_LED(page, 2, 0, 0);
    }
}

/* The macro page constructor's light init, after + 0x4F is taken from setting C: a page built while track 8 already
 * slices starts with the Start / Length lights. */
uint32_t hook_mp_init(uint32_t page, uint32_t b, uint32_t c, uint32_t d)
{
    ad_page_flag(page);
    return MP_INIT(page, b, c, d);
}

/* 5: track 8's Note-view keyboard keeps the chromatic layout. After the keyboard constructor or its observer
 * (scales.c hook_kb_obs) has built the slice layout, the chromatic one is built again (clear, chromatic layout,
 * notify), as with setting C = 0.
 * The keyboard must be track 8's: its cell pointer (+ 0x198) equals track 8's value cell. Only the constructor call
 * (ctor = 1, a site that builds track 8's keyboard only) may proceed while that cell cannot be resolved yet; the
 * observer path, shared by all eight keyboards, requires a positive match. */
/* The chromatic layout, as the stock rebuild makes it with C = 0: clear, chromatic table, notify. Also scales.c's
 * restore of track 8's unscaled layout (T8SCALE). */
#if T8SCALE
__attribute__((noinline))                   /* two callers: one copy (-32 B, measured) */
#endif
static void ad_chrom_kb(uint32_t kb)
{
    KB_CLEAR(kb, 0, 0, 0);
    KB_CHROM(kb, 0, 0, 0);
    NOTIFY(rw(kb + 4));
}

static void ad_noslice_kb(uint32_t kb, uint32_t ctor)
{
    if (!a8() || !in_sram(kb, 0x1A0) || rw(kb) != KB_VT || *(volatile uint8_t *)(kb + KB_ROWS) != 0)
        return;
    uint32_t q8 = ad_qb8();
    if (q8 ? rw(kb + 0x198) != q8 : !ctor)
        return;
    ad_chrom_kb(kb);
}

/* The constructor of track 8's keyboard (asserted by the tests: the object is the one track 8's Note view reads). It
 * returns the object in r0 and its fourth argument in r1, both passed on. */
uint64_t hook_kb_new(uint32_t kb, uint32_t b, uint32_t c, uint32_t d)
{
    uint64_t r = KB_NEW(kb, b, c, d);
    ad_noslice_kb(kb, 1);
    return r;
}

#define Q0_UI_MAGIC    0x51554946u                 /* 'QUIF': far_q0_telem stores an observed UI frame (twin only) */
#define SV_SOUND_MAGIC 0x38385653u                 /* 'SV88': far_q0_telem runs a sound-per-step operation (sv_sound_far) */
#define SV_SOUND_DOWN  0u                          /* sv_sound_far ops: a sound pad's preview starts, */
#define SV_SOUND_UP    1u                          /* it ends, */
#define SV_SOUND_STEP  2u                          /* a step pad is pressed during it */
#if STEP_CHORDS
/* The far blob (tools/farblob.py): table function i, only if the header is the one this build was made with. */
#ifndef FAR_AT
#define FAR_AT          0x0801B000u
#endif
#define FAR_MAGIC       0x31465243u                 /* 'CRF1' */
enum { FAR_CHORD, FAR_COL,
#if BOOT_PULSE
       FAR_PULSE,
#endif
#if CARD_WRITE
       FAR_CW_SYSEX, FAR_CW_MAIN,
#endif
#if PG_NAV && !PG_LEDS_MAIN
       FAR_PGLEDS,
#endif
#if ARP
       FAR_ARP_IN, FAR_ARP_OFF, FAR_ARP_TICK, FAR_ARP_RESET, FAR_ARP_PAD, FAR_ARP_SYSEX,
#endif
#if CARD_DSP && !CARD_DSP_MAIN
       FAR_CD_LIVE,
#endif
#if ABI3_FAR_TELEM
       FAR_Q0_TELEM,
#endif
#if ABI3_FAR_COLD
       FAR_CRE3_CONTROLS,
#endif
#if ABI3_FAR_MORE
       FAR_EP_STATUS,
#if !(ABI3_QUERY_CUT & 4) && !ABI3_HEAP_MAIN
       FAR_HEAP_REPLY,
#endif
#if !(ABI3_QUERY_CUT & 32)
       FAR_O1_SYSEX,
#endif
       FAR_EP_PARSE, FAR_COMPOSITION,
#if ABI3_FAR_CHECK
       FAR_CRE3_CHECK,
#endif
#if ABI3_FAR_STREAM
       FAR_CRE3_STREAM,
#endif
#if ABI3_FAR_SCAN
       FAR_CRE3_SCAN,
#endif
#if ABI3_C1_PROBE
       FAR_CRE3_TIMING,
#endif
#if ABI3_FAR_DUMP
       FAR_DUMP,
#endif
#endif
       FAR_N };
__attribute__((noinline)) static uint32_t far_call(uint32_t i, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    volatile uint32_t *h = (volatile uint32_t *)FAR_AT;
    return h[0] == FAR_MAGIC && h[1] == FAR_KEY && h[2] == FAR_N ? ((fn4_t)h[4 + i])(a, b, c, d) : 0;
}
#if ABI3_FAR_MORE
#if FAR_PART
#include "cre3loader.h"
#if ABI3_FAR_DUMP
uint32_t far_dump(uint32_t message,uint32_t len,uint32_t zero,uint32_t zero2)
{
    if(zero || zero2)return 0;
    return 1u+(uint32_t)dump((const uint8_t *)message,len);
}
#endif
#if !(ABI3_QUERY_CUT & 4) && !ABI3_HEAP_MAIN
uint32_t far_heap_reply(uint32_t zero,uint32_t zero2,uint32_t zero3,uint32_t zero4)
{
    if(zero || zero2 || zero3 || zero4)return 0;
    heap_reply();return 1;
}
#endif
#if !(ABI3_QUERY_CUT & 32)
uint32_t far_o1_sysex(uint32_t message,uint32_t len,uint32_t zero,uint32_t zero2)
{
    if(zero || zero2)return 0;
    o1_sysex((const uint8_t *)message,len);return 1;
}
#endif
uint32_t far_composition(uint32_t io,uint32_t zero,uint32_t zero2,uint32_t zero3)
{
    if(zero || zero2 || zero3)return 0;
    return cre3l_composition((const struct cre3l_io *)io)+1;
}
#if ABI3_FAR_CHECK
uint32_t far_cre3_check(uint32_t io,uint32_t platform,uint32_t state,uint32_t zero)
{
    if (zero) return 0;
    return cre3l_check((const struct cre3l_io *)io,(const struct cre3_platform *)platform,
                       (struct cre3l_state *)state)+1;
}
#endif
#if ABI3_FAR_STREAM
uint32_t far_cre3_stream(uint32_t io,uint32_t platform,uint32_t state,uint32_t zero)
{
    if (zero) return 0;
    return cre3l_stream((const struct cre3l_io *)io,(const struct cre3_platform *)platform,
                        (struct cre3l_state *)state)+1;
}
#endif
#else
#if ABI3_FAR_DUMP
static int dump(const uint8_t *message,uint32_t len)
{
    uint32_t r=far_call(FAR_DUMP,(uint32_t)message,len,0,0);
    return r?(int)(r-1u):1; /* An unavailable Far handler never reaches stock dump. */
}
#endif
#if !(ABI3_QUERY_CUT & 4) && !ABI3_HEAP_MAIN
static void heap_reply(void)
{
    (void)far_call(FAR_HEAP_REPLY,0,0,0,0);
}
#endif
#if !(ABI3_QUERY_CUT & 32)
static void o1_sysex(const uint8_t *message,uint32_t len)
{
    (void)far_call(FAR_O1_SYSEX,(uint32_t)message,len,0,0);
}
#endif
struct cre3l_io;
static uint32_t cre3l_composition(const struct cre3l_io *io)
{
    return far_call(FAR_COMPOSITION,(uint32_t)io,0,0,0)==2;
}
#if ABI3_FAR_CHECK
#include "cre3loader.h"
static uint32_t cre3l_check(const struct cre3l_io *io,const struct cre3_platform *platform,
                           struct cre3l_state *state)
{
    uint32_t r=far_call(FAR_CRE3_CHECK,(uint32_t)io,(uint32_t)platform,(uint32_t)state,0);
    if (!r) {
        state->candidate_valid=state->transmitted=0;
        return cre3l_result(state,CRE3L_COMPOSITION);
    }
    return r-1;
}
#if ABI3_FAR_STREAM
static uint32_t cre3l_stream(const struct cre3l_io *io,const struct cre3_platform *platform,
                            struct cre3l_state *state)
{
    uint32_t r=far_call(FAR_CRE3_STREAM,(uint32_t)io,(uint32_t)platform,(uint32_t)state,0);
    if (!r) {
        state->candidate_valid=state->resident_valid=state->transmitted=0;
        return cre3l_result(state,CRE3L_COMPOSITION);
    }
    return r-1;
}
#endif
#endif
#endif
#endif

#if ABI3_FAR_SCAN
#include "cre3scan_far.h"
#endif

#if ABI3_FAR_COLD
#include "cre3.h"
#if FAR_PART
/* Zero means bridge refusal; successful validation uses a nonzero envelope. */
uint32_t far_cre3_controls(uint32_t facts,uint32_t zero,uint32_t zero2,uint32_t zero3)
{
    if (zero || zero2 || zero3) return 0;
    return cre3_controls((const struct cre3_facts *)facts)+1;
}
#else
static uint32_t cre3_controls(const struct cre3_facts *f)
{
    uint32_t r=far_call(FAR_CRE3_CONTROLS,(uint32_t)f,0,0,0);   /* the far function answers its check number plus one */
    return r?r-1:17;                                            /* zero is a bridge refusal */
}
#endif
#endif

#if ABI3_FAR_TELEM
#if ABI3_GENERAL_BENCH
#define Q0_TELEM_REQUEST_LEN 14u
#else
#define Q0_TELEM_REQUEST_LEN 10u
#endif
#if FAR_PART
#if ABI3_QUEUE_TRACE
/* Bounded observed-frame fingerprints, not a claim that native code wrote every pad. Header stays in the former 132-byte event
 * allocation; counters wrap 16 bit. Called through far_q0_telem (Q0_UI_MAGIC) from q0_ui_frame in arrhythmia.c. */
static void q0_ui_frame_store(uint32_t writer,uint32_t buffer,uint32_t meta)
{
    struct state *s=region(); if(!s || writer<1 || writer>4 || buffer<SRAM_START || buffer>SRAM_END-LEDS)return;
    uint32_t h=2166136261u; const uint8_t *map=pad_leds(); volatile uint8_t *b=(volatile uint8_t *)buffer;
    for(uint32_t i=0;i<96;i++)h=(h^b[map[i]])*16777619u;
    uint32_t pm; __asm__ volatile("mrs %0,primask\ncpsid i":"=r"(pm)::"memory");
    uint32_t old=s->ev[7+writer]; s->ev[7+writer]=((old+1)&65535u)|((writer==4 ? ((old>>16)+(meta==2)) : h)<<16);
    s->ev[12]=writer|((meta&255u)<<8)|((uint32_t)PG->open<<16)|((uint32_t)PG->view<<24);
    s->ev[14]=h;s->ev[15]=TICK(); /* ev[13]: the 0F v7 pass counters (hook_frame, hook_main) */
    __asm__ volatile("msr primask,%0"::"r"(pm):"memory");
}
#endif
#if ENGINE_ABI3
/* Sound per step (issue 188). The cursor cell of track 8's steps view (+ 0x64, the Sample view's + 0x3C) holds in element 0 the
 * slot of the sample pad held (0xFF none) and in element 1 the step pad held (0xFF none). Its stock observer is the step entry
 * with a sample (W3 and W3a): a step pad pressed while element 0 holds a slot, or element 0 set while
 * a step pad is held, puts the slot into the step's byte 5 (an empty step gets a note first; a step that holds the slot already
 * is removed) and keeps the step pad's release from toggling the step. The stock press of a sample pad sets element 0 and its
 * release clears it; an engine sound pad's preview does the same with its sound: op SV_SOUND_DOWN sets it, SV_SOUND_UP clears it.
 * The stock entry leaves the track's selected sound (the base) as it was (a sample pad's slot becomes the base on a tap only),
 * but the press of an engine sound pad made its sound the base at once (hook_sv_press). With a step pad held at that press
 * (SV_SOUND_DOWN), or a step pad pressed during the preview (SV_SOUND_STEP, from hook_pad), the base bound before the press goes
 * back: it is still in the selection cache `cache`, since abi3_sample_sync waits while a preview is held. The cleared cache has
 * the first Main pass after the release bind the live parameter to it again. SV_SOUND_DOWN and SV_SOUND_STEP act only while a
 * preview runs (PG->sv_in bit 6 alone), so a refused audition holds no sound. Main and UI task (the callers' contexts). */
#define SV_STEPS_AT(grid) rw((grid)+0x74u+4u*A1_T)   /* track 8's steps view in the grid (vtable 0x080682CC) */
__attribute__((noinline)) static uint32_t sv_sound_far(uint32_t op,uint32_t sound,uint8_t *cache)
{
    if(op!=SV_SOUND_UP && (PG->sv_in&0x60u)!=0x40u)return 1;     /* no preview (a refused audition, a tool or no pad) */
    uint32_t root=rw(BTN_CELL+4),holder=in_sram(root,4)?rw(root):0;
    uint32_t grid=in_sram(holder,0x40)?rw(holder+0x3C):0,v=in_sram(grid,0x1BC)?SV_STEPS_AT(grid):0;
    if(!in_sram(v,0x70) || rw(v)!=0x080682CCu)return 1;
    uint32_t c=rw(v+0x64),base=rw(v+0x58);         /* the cursor; the base cell (the Sample view's + 0x28) */
    if(!in_sram(c,0x14) || !in_sram(base,0x14))return 1;
    if(op!=SV_SOUND_STEP && *(volatile uint8_t *)obs_el(c,0)!=sound) {
        *(volatile uint8_t *)OBS_SETP(c,0)=(uint8_t)sound;
        NOTIFY(c);
    }
    if(op==SV_SOUND_UP || *(volatile uint8_t *)obs_el(c,0)==0xFFu || !(*cache&128u) ||
       (op==SV_SOUND_DOWN && *(volatile uint8_t *)obs_el(c,1)==0xFFu))return 1;
    if(*(volatile uint8_t *)obs_el(base,0)!=(*cache&127u)) {
        *(volatile uint8_t *)OBS_SETP(base,0)=(uint8_t)(*cache&127u);
        NOTIFY(base);
    }
    *cache=0;
    return 1;
}
#endif
/* Same Main-task query behavior; the Far table owns a precise fn4_t ABI. */
uint32_t far_q0_telem(uint32_t message,uint32_t len,uint32_t zero,uint32_t zero2)
{
#if ABI3_QUEUE_TRACE
    if (zero==Q0_UI_MAGIC) {
        q0_ui_frame_store(message,len,zero2);
        return 1;
    }
    if (zero==0x51545243u && !zero2) {
        q0_trace_store(message,len);
        return 1;
    }
#endif
#if ENGINE_ABI3
    if (zero==SV_SOUND_MAGIC)
        return sv_sound_far(message,len,(uint8_t *)zero2);
#endif
    if (len!=Q0_TELEM_REQUEST_LEN || zero || zero2) return 0;
    q0_telem((const uint8_t *)message,len);
    return 1;
}
#else
static void q0_telem(const uint8_t *message,uint32_t len)
{
    if (len!=Q0_TELEM_REQUEST_LEN) return;
    (void)far_call(FAR_Q0_TELEM,(uint32_t)message,len,0,0);
}
#endif
#endif

#endif

#if PG_NAV
/* hook_frame (UI task, under the suspension), the synth page open: its lights from the far blob (synthpage.c
 * far_pgleds); without the far blob (an ARM-only image) a dark frame. */
static void pg_frame(struct state *s, uint32_t *src, uint32_t flag)
{
#if PG_LEDS_MAIN                               /* the lights in the main blob (synthpage.c): always there */
#if !FAR_PART
    far_pgleds((uint32_t)s, (uint32_t)src, flag, 0);
#endif
#else
    if (!far_call(FAR_PGLEDS, (uint32_t)s, (uint32_t)src, flag, 0))
        for (uint32_t i = 0; i < LEDS; i++)
            s->leds[i] = 0;
#endif
}
#endif

#if BOOT_PULSE
/* ---- Startup pulse line (BOOT_PULSE, 0.2.1, issue #5; drawing in the far blob) ---------------------------------------
 * During the boot pack load (called from the boot composition root: the progress object 0x20000A8C
 * draws a 32-pad bar, +5 = 0 only at boot), the pads show the ECG pulse line of the logo over the load progress:
 * loaded pads dim green (the stock bar's rule: pad k when i >= (k + 1) n / 32), the line in red. A head moves one
 * column every BP_COL_MS and wraps; the 6 columns behind it fade by about 16 % per step, the 7th is off. The line is
 * the beat shape (rows 2 2 1 2 0 3 2 2, row 0 at the top) with flat gaps of 3, 7, 2 and 6 columns (row 2) between
 * beats; the pads between two consecutive rows of a column are lit. It starts at the first bar draw and ends at the
 * bar's end (+0x10), where the stock removes the bar. The hooks only record progress (O(1), boot is not delayed);
 * the UI task draws (hook_frame) into the module LED buffer, which is otherwise unused in mode 0. The power symbol
 * (storage wait), SysEx transfers (+5 = 1) and the firmware update displays are never drawn over. */
#define BP_ON           (1u << 31)
#if ENGINE_ABI3
/* CRE3 builds keep the state in three bytes (bp_k, bp_t; the A1 block has no room for a word): BP_GET and BP_SET
 * pack them into the word far_pulse takes */
#define BP_GET(a)       (((uint32_t)(a)->bp_k & 0x80u) << 24 | ((uint32_t)(a)->bp_k & 0x3Fu) << 16 | (a)->bp_t)
#define BP_SET(a, v)    ((a)->bp_k = (uint8_t)((v) >> 24 & 0x80u | (v) >> 16 & 0x3Fu), (a)->bp_t = (uint16_t)(v))
#define BP_LIVE(a)      ((a)->bp_k & 0x80u)
#define BP_CLEAR(a)     ((a)->bp_k = 0)               /* one store: no frame sees a live head at a stale column */
#else
#define BP_GET(a)       ((a)->bp)
#define BP_SET(a, v)    ((a)->bp = (v))
#define BP_LIVE(a)      ((a)->bp & BP_ON)
#define BP_CLEAR(a)     ((a)->bp = 0)
#endif
#define BP_COL_MS       110u
#define BP_DIM          24u
static uint32_t bp_on(void)
{
    struct a1 *a = a1();
    return a && BP_LIVE(a);
}

/* hook_frame (UI task, under the suspension): s->leds = the pulse frame; 0 if the far blob is absent */
static uint32_t bp_leds(struct state *s)
{
    struct a1 *a = a1();
    return a ? far_call(FAR_PULSE, (uint32_t)s, BP_GET(a), TICK(), 0) : 0;
}

#if FAR_PART
#define PB_DRAW         ((fn4_t)0x08054147u)        /* progress object vt (0x08068E70) +8: bar (obj, i, n) */
#define PB_END          ((fn4_t)0x080541ABu)        /* +0x10: end */

uint32_t hook_pb_draw(uint32_t o, uint32_t i, uint32_t n, uint32_t d)
{
    struct a1 *a = a1();
    if (a && !*(volatile uint8_t *)(o + 5u) && (n >> 5)) {
        uint32_t k = i / (n >> 5);
        uint32_t v = BP_GET(a);
        v = (v & BP_ON ? v & 0xFFFFu : TICK() & 0xFFFFu) | (k < 32u ? k : 32u) << 16 | BP_ON;
        BP_SET(a, v);
    }
    return PB_DRAW(o, i, n, d);
}

uint32_t hook_pb_end(uint32_t o, uint32_t b, uint32_t c, uint32_t d)
{
    struct a1 *a = a1();
    if (a)
        BP_CLEAR(a);
    return PB_END(o, b, c, d);
}

/* The line's row at stream column c (cycle 50: 4 beats of 8 and the gaps 3, 7, 2, 6). */
static uint32_t bp_row(uint32_t c)
{
    c %= 50u;
    for (uint32_t g = 0x6273u;; g >>= 4) {
        if (c < 8u)
            return 0xAC9Au >> 2u * c & 3u;
        c -= 8u;
        if (c < (g & 15u))
            return 2u;
        c -= g & 15u;
    }
}

/* far table FAR_PULSE: the frame for state bp at tick now into s->leds (all other lights dark) */
uint32_t far_pulse(uint32_t sp, uint32_t bp, uint32_t now, uint32_t d)
{
    struct state *s = (struct state *)sp;
    const uint8_t *t = pad_leds();
    uint32_t c = ((now - bp) & 0xFFFFu) / BP_COL_MS, x = c & 7u, done = bp >> 16 & 0xFFu;
    (void)d;
    for (uint32_t i = 0; i < LEDS; i++)
        s->leds[i] = 0;
    for (uint32_t k = 0; k < done && k < 32u; k++)
        pad_rgb(s, t, k, 0, BP_DIM, 0);
    for (uint32_t a = 0; a < 7u && a <= c; a++) {
        uint32_t lv = (a < 4u ? 0x96B3D5FEu : 0x596A7Eu) >> 8u * (a & 3u) & 0xFFu;      /* the same seven levels without a 64-bit shift */
        uint32_t r1 = bp_row(c - a), r0 = c > a ? bp_row(c - a - 1u) : r1, col = (x - a) & 7u;
        for (uint32_t r = r0 < r1 ? r0 : r1; r <= (r0 < r1 ? r1 : r0); r++)
            pad_rgb(s, t, r * 8u + col, (uint8_t)lv, 0, 0);
    }
    return 1;
}
#endif
#endif

#if STEP_CHORDS && FAR_PART
/* ---- Step chords (STEP_CHORDS, 0.2.1, issue #3; in the far blob) ---------------------------------------------------
 * A track-8 step holds up to 4 notes: byte 0 = the lowest (stock), byte 6 bits 1..5 = key k (0 none) into the
 * project's shape table at T1 block + CH_AT ('C' 'H' version count, then 31 x 3 ascending offsets above byte 0,
 * 1..96, 0 = none). Bit 0 and bits 6..7 of byte 6 are never changed. Every stock step operation copies, swaps or
 * zeroes byte 6 with the step; stock firmware plays byte 0 only.
 *   playback  hook_seqstep (track 8's player, vtable word): the step's key is stashed for the press it causes; the
 *             press plays the stored notes verbatim (track octave applies; NPP not applied), one shared gate.
 *   entry     hook_se (Note view, step held, a key that is not the step's root): adds the key's note (up to 4) or
 *             removes it if it is in the chord; the lowest note becomes byte 0; the press auditions the whole chord.
 *   lights    ad_nv_col: with a step held, the chord's other notes take the held-root colour + 2.
 * A table that is invalid or read-only plays the root only. When the table is full, unused shapes (no key in any
 * step of the 8 tracks x 8 patterns) are reused; if none is free the note is not added. */
#define CH_AT           0x298u          /* block offset of the shape table (T1 reserved area, after scales) */
#define CH_N            31u
#define CH_VER          1u
#define CH_EL8          (0x2E4u + 7u * 0x5140u)     /* store offset of track 8's pattern elements */
#define CH_GET          ((fn4_t)0x0803FC59u)        /* cell getter (cell, i) */
#define CH_SETP         ((fn4_t)0x0803FD27u)        /* cell element i, writable */
#define CH_NOTIFY       ((void (*)(uint32_t))0x0803FBEDu)
#define CH_ON           ((fn4_t)0x08054AE1u)        /* (array, step): the step's on byte */
#define CH_AUD          ((fn4_t)0x0805DA85u)        /* (view): the press auditions */
#define SE_ORIG         ((fn4_t)0x0805DF1Bu)        /* (view, note): the held step's note (creates the step) */
#define SEQ_ORIG        ((fn4l_t)0x0804AFBDu)       /* player: one microstep */

/* struct tm with A1 up and a store, else 0. */
__attribute__((noinline)) static struct tm *ch_tm(void)
{
    struct tm *t = tm();
    return a8() && t && t->store ? t : 0;
}
#define CH_A1           ((struct a1 *)A1_AT)        /* after ch_tm() */

/* The step tools of the resident engine file (format minor 2, kind 7): bit 0 accent, bit 1 slide; bit 2 when the engine has no
 * chords (engctl_chords: a class other than FM class 1, or +27 without bit 0), set only with a tool. 0 for every engine without
 * a tool record, so the same pitch tie, the recorded legato and the cut of the step chord entry below leave the behaviour of every
 * minor 0 and 1 file and of every file without tool records unchanged (not the code: for such a file hook_rec_on still clears
 * bit 30 of the new entry, hook_seqstep still runs ch_tools and writes a->tp, and two hook frames are larger). The facts are the resident ones (abi3_resident_facts in the main
 * pass: the candidate equals the resident), read here without the main pass. */
#if ENGINE_ABI3 && ABI3_FAR_MORE
__attribute__((noinline)) static uint32_t ch_tools(struct a1 *a)
{
    const struct cre3l_state *s = (const struct cre3l_state *)CRE3L_STATE_AT;
    uint32_t m = 0;
    if (!a->eng || !s->candidate_valid || !s->resident_valid || !cre3l_equal(&s->candidate, &s->resident))
        return 0;
    for (uint32_t i = 0; i < s->facts.h[26]; i++)
        if (s->facts.controls[8 * i] == 0x17u)
            m |= 1u << (s->facts.controls[8 * i + 1] & 1u);
    return m && (s->facts.h[24] != 1 || (s->facts.h[27] && !(s->facts.h[27] & 1u))) ? m | 4u : m;
}
#else
#define ch_tools(a)     0u
#endif

/* The one validity rule of the shape table, for the reader (ch_notes) and the writer (ch_edit_cb): 'C' 'H' CH_VER,
 * count <= 31, and each of the count shapes is 1 to 3 strictly ascending offsets in 1..96, then zeros. */
__attribute__((noinline)) static uint32_t ch_valid(const volatile uint8_t *p)
{
    if (p[0] != 'C' || p[1] != 'H' || p[2] != CH_VER || p[3] > CH_N)
        return 0;
    for (const volatile uint8_t *e = p + 4, *z = e + 3u * p[3]; e < z; e += 3) {
        if (!e[0] || e[0] > 96u || (e[1] && (e[1] <= e[0] || e[1] > 96u)) || (e[2] && (!e[1] || e[2] <= e[1]
                                                                                       || e[2] > 96u)))
            return 0;
    }
    return 1;
}

/* The notes of a chord step: x[0] = byte 0 r, then r + the offsets of key k in the live table (none if k = 0 or the
 * table is invalid (ch_valid) or read-only). Returns the count. */
__attribute__((noinline)) static uint32_t ch_notes(uint32_t r, uint32_t k, uint8_t *x)
{
    struct tm *t = ch_tm();
    const volatile uint8_t *p = t && t->why == TM_OK ? (volatile uint8_t *)(t->store + TM_EXT + CH_AT) : 0;
    uint32_t n = 0;
    x[n++] = (uint8_t)r;
    if (p && ch_valid(p) && k - 1u < p[3])
        for (p += 1u + 3u * k; n < 4u && *p; p++)
            x[n++] = (uint8_t)(r + *p);           /* ascending, 0 = none: the entry ends at its first 0 */
    return n;
}

/* tm_edit callback: the key of shape arg (o0 | o1 << 8 | o2 << 16) into a1->sk, appended or reusing an unused one. */
static uint32_t ch_edit_cb(volatile uint8_t *b, uint32_t arg)
{
    volatile uint8_t *p = b + CH_AT;
    struct a1 *a = CH_A1;
    if (!ch_valid(p)) {
        if (!all_zero(p, 4u + 3u * CH_N))
            return TS_READONLY;               /* invalid content (the reader plays the root only): never overwritten */
        p[0] = 'C';
        p[1] = 'H';
        p[2] = CH_VER;
    }
    uint32_t n = p[3], k = 0, used = 0;
    for (uint32_t i = 0; i < n; i++)
        if ((p[4 + 3 * i] | p[5 + 3 * i] << 8 | p[6 + 3 * i] << 16) == arg) {
            a->sk = (uint8_t)(i + 1u);
            return TS_REFUSED;                /* present: nothing written */
        }
    if (n < CH_N) {
        k = ++n;
        p[3] = (uint8_t)n;
    } else {                                  /* full: the first shape no step uses */
        const volatile uint8_t *e = b - TM_EXT + 0x2E4u + 6u;
        for (uint32_t i = 0; i < 64u; i++, e += i & 7u ? 0xA28u : 0x5140u - 7u * 0xA28u)
            for (uint32_t s = 0; s < 256u; s += 8u)
                used |= 1u << (e[s] >> 1 & 31u);
        for (k = 1; k <= CH_N && (used >> k & 1u); k++)
            ;
        if (k > CH_N)
            return TS_REFUSED;
    }
    p += 1u + 3u * k;
    p[0] = (uint8_t)arg;
    p[1] = (uint8_t)(arg >> 8);
    p[2] = (uint8_t)(arg >> 16);
    a->sk = (uint8_t)k;
    return TS_OK;
}

/* The held step of track 8's Note view h: its on state, byte 0 (*r) and byte 6 cell element (*w6); 32 = none. */
__attribute__((noinline)) static uint32_t ch_held(uint32_t h, uint32_t *r, volatile uint8_t **w6)
{
    uint32_t g = rw(0x20006E94u), s;          /* the controller: grid page + 0x54 + 4t = track t's Note view */
    g = in_sram(g, 4) ? rw(g) : 0;
    g = in_sram(g, 0x40) ? rw(g + 0x3C) : 0;
    if (!ch_tm() || !in_sram(g, 0x74) || h != rw(g + 0x54u + 4u * A1_T)
        || (s = *(volatile uint8_t *)CH_GET(rw(h + 0x2C), 1, 0, 0)) > 31u || !CH_ON(rw(h + 0x24), s, 0, 0))
        return 32;
    uint32_t B = rw(h + 0x28);
    *r = *((volatile uint8_t *)CH_GET(B, s >> 2, 0, 0) + (s & 3u));
    *w6 = (volatile uint8_t *)CH_GET(B, 0x10u + (s >> 2), 0, 0) + (s & 3u);
    return s;
}


/* Element 0 of the cell at a = 1, notified (the two edit marks of the stock step setter at 0x0805DF1A, + 0x7C
 * before and + 0x80 after). */
static void ch_flag(uint32_t a)
{
    *(volatile uint8_t *)CH_SETP(rw(a), 0, 0, 0) = 1;
    CH_NOTIFY(rw(a));
}

uint32_t hook_se(uint32_t h, uint32_t note, uint32_t c, uint32_t d)
{
    uint32_t r, s;
    volatile uint8_t *w6;
    struct a1 *a = CH_A1;
    if ((s = ch_held(h, &r, &w6)) > 31u || (ch_tools(a) & 4u))
        return SE_ORIG(h, note, c, d);        /* an empty step: stock creates it with this root; an engine with step tools and
                                                 without chords: the key is the step's note, as on stock (T6) */
    uint8_t x[4];
    uint32_t n = ch_notes(r, *w6 >> 1 & 31u, x), i = 1, arg = 0, key = 0;
    while (i < n && x[i] != note)
        i++;
    if (i < n)
        x[i] = x[--n];                        /* in the chord: removed */
    else if (n < 4u)
        x[n++] = (uint8_t)note;               /* added */
    for (i = 1; i < n; i++)
        for (uint32_t j = i; j && x[j - 1] > x[j]; j--) {
            uint8_t t = x[j];
            x[j] = x[j - 1];
            x[j - 1] = t;
        }
    for (i = n; i-- > 1;) {
        if (x[i] - x[0] > 96)
            goto keep;                        /* beyond the stored range: no change */
        arg = arg << 8 | (uint32_t)(x[i] - x[0]);
    }
    if (n > 1) {
        a->sk = 0;
        tm_edit(region(), ch_edit_cb, arg);
        if (!(key = a->sk))
            goto keep;                        /* busy, read-only or full: no change */
    }
    if (x[0] != r)
        SE_ORIG(h, x[0], c, d);               /* the new lowest note into byte 0 */
    ch_flag(h + 0x7Cu);                       /* the hold edited the step, as the stock setter marks it (else */
    uint32_t B = rw(h + 0x28);                /* the step pad's release toggles the step off) */
    volatile uint8_t *p = (volatile uint8_t *)CH_SETP(B, 0x10u + (s >> 2), 0, 0) + (s & 3u);
    *p = (uint8_t)((*p & 0xC1u) | key << 1);
    ch_flag(h + 0x80u);
    CH_NOTIFY(B);
    a->sk = (uint8_t)key;
    a->sr = CH_AUD(h, 0, 0, 0) ? x[0] : 0;    /* the press that follows auditions the chord */
    if (!a->sr)
        a->sk = 0;
    return 0;
keep:                                         /* no change; the hold still counts as an edit (else the stock */
    ch_flag(h + 0x7Cu);                       /* toggles the step off at the step pad's release) */
    ch_flag(h + 0x80u);
    return 0;
}

/* The Note view's pad press (vtable word): when it removes a chord step (the root's key: the stock clears the step
 * without its edit marks), the marks are set, so the step pad's release does not re-create a plain step. A step
 * without a chord (key 0) keeps the stock behaviour. */
#define NP_ORIG         ((fn4_t)0x0805D7A1u)        /* (view, pad, velocity) */
uint32_t hook_np(uint32_t h, uint32_t pad, uint32_t vel, uint32_t d)
{
    uint32_t r;
    volatile uint8_t *w6;
    uint32_t k = ch_held(h, &r, &w6) < 32u ? *w6 >> 1 & 31u : 0;
    uint32_t x = NP_ORIG(h, pad, vel, d);
    if (k && ch_held(h, &r, &w6) > 31u) {
        ch_flag(h + 0x7Cu);
        ch_flag(h + 0x80u);
    }
    return x;
}

/* The Note view's observer (both vtable words; this = the view, or the view + 8 for the observer interface). The
 * stock observer repaints only the pads of the notes it changes, so the chord notes' colour (far_col) went stale:
 * it stayed after the selected step or its note changed until each pad was repainted (#3, unit session 021), and
 * a step held showed only its root. After the stock observer, if track 8's Note view has a chord step selected (the
 * held step, ch_held) or still shows a chord-note colour, all 128 pads are repainted (the stock full repaint, which takes far_col through
 * ad_nv_col). Every other view and event is unchanged. */
#define NV_OBS_ORIG     ((fn4_t)0x0805E08Fu)        /* (view, cell, bits): the observer */
#define NV_OBS_ORIG8    ((fn4_t)0x0805E08Du)        /* the same through the interface at view + 8 */
#define NV_ALL          ((fn4_t)0x0805D9B5u)        /* (view): every pad's colour */
#define NV_PAL          0x0805DC84u                 /* literal: the colour id -> pad colour table */
static void nv_chord_repaint(uint32_t h)
{
    uint32_t r;
    volatile uint8_t *w6;
    if ((ENGINE_OPT && !ch_tm()) || !in_sram(h, 0x80) || !in_sram(rw(h + 4), 4) || !in_sram(rw(rw(h + 4)), 256))
        return;
    if (ch_held(h, &r, &w6) > 31u || !(*w6 >> 1 & 31u)) {   /* no chord step selected (or another view): repaint
                                                               only if a chord colour remains */
        uint32_t g = rw(0x20006E94u);
        g = in_sram(g, 4) ? rw(g) : 0;
        g = in_sram(g, 0x40) ? rw(g + 0x3C) : 0;
        if (!in_sram(g, 0x74) || h != rw(g + 0x54u + 4u * A1_T))
            return;
        uint16_t amber = *((volatile uint16_t *)rw(NV_PAL) + (uint32_t)(*(volatile int16_t *)(h + 0x74) + 2));
        volatile uint16_t *col = (volatile uint16_t *)rw(rw(h + 4));
        uint32_t i = 0;
        while (i < 128u && col[i] != amber)
            i++;
        if (i == 128u)
            return;
    }
    NV_ALL(h, 0, 0, 0);
}

uint32_t hook_nv_obs(uint32_t h, uint32_t c, uint32_t bits, uint32_t d)
{
    uint32_t x = NV_OBS_ORIG(h, c, bits, d);
    nv_chord_repaint(h);
    return x;
}

uint32_t hook_nv_obs8(uint32_t h, uint32_t c, uint32_t bits, uint32_t d)
{
    uint32_t x = NV_OBS_ORIG8(h, c, bits, d);
    nv_chord_repaint(h - 8u);
    return x;
}

#if ENGINE_ABI3
#if ARP
static uint32_t arp_is_on(void);              /* arp.c */
#else
#define arp_is_on()     0u
#endif

/* T3, the same pitch tie. The stock player sends a note's off before its repeated on exactly when the note is still sounding
 * (measured on the stock player: with gate 6 the off comes at the pulse, before this call; with gate 7 and 12 inside it).
 * So a step with the pitch of the one before it, in another step (a ratchet stays a retrigger), whose retrigger off arrives
 * inside SEQ_ORIG, is a tie: hook_roff and hook_ron (tie_take) swallow that one off and that one on for the tap, the stock
 * legs (MIDI out, LEDs) still go, the engine keeps holding one note and the off of this step releases it later. Only for an
 * engine with a slide tool (ch_tools), a plain one note step and no arpeggiator. */
uint64_t hook_seqstep(uint32_t pl, uint32_t pat, uint32_t st, uint32_t ms)
{
    struct tm *t = ch_tm();
    uint32_t e = t ? t->store + CH_EL8 : 0;
    struct a1 *a = CH_A1;
    if (e && rw(pl + 0x50) == e && st < 32u) {
        const volatile uint8_t *b = (const volatile uint8_t *)(e + (uint32_t)(int32_t)(int16_t)pat * 0xA28u + st * 8u);
        uint32_t pos = ((uint32_t)pat & 7u) << 5 | st, play = *(volatile uint8_t *)(pl + 0x14Cu) >> (ms & 7u) & 1u;
        a->sk = b[6] >> 1 & 31u;
        a->sr = 0;
        if (play && !a->sk && a->tp != pos && !(a->tie & 0x400u) && (ch_tools(a) & 2u) && !arp_is_on())
            a->tie = (uint16_t)(0x100u | (*b ? *b : 0x30u));
        uint64_t r = SEQ_ORIG(pl, pat, st, ms);
        a->sk = 0;
        if ((a->tie & 0x300u) == 0x300u)      /* the off was taken and its on never came: the note is released by tie_flush (main) */
            a->tie = (uint16_t)(0x400u | (a->tie & 0xFFu));
        else if (!(a->tie & 0x400u))
            a->tie = 0;
        if (play)
            a->tp = (uint8_t)pos;
        return r;
    }
    return SEQ_ORIG(pl, pat, st, ms);
}
#else
uint64_t hook_seqstep(uint32_t pl, uint32_t pat, uint32_t st, uint32_t ms)
{
    struct tm *t = ch_tm();
    uint32_t e = t ? t->store + CH_EL8 : 0;
    struct a1 *a = CH_A1;
    if (e && rw(pl + 0x50) == e && st < 32u) {
        a->sk = *(volatile uint8_t *)(e + (uint32_t)(int32_t)(int16_t)pat * 0xA28u + st * 8u + 6u) >> 1 & 31u;
        a->sr = 0;
        uint64_t r = SEQ_ORIG(pl, pat, st, ms);
        a->sk = 0;
        return r;
    }
    return SEQ_ORIG(pl, pat, st, ms);
}
#endif

static int32_t setting(uint32_t off);

typedef uint64_t (*rec_on_fn)(uint32_t, uint32_t, uint32_t, int32_t, uint32_t, uint32_t, uint32_t);
#define REC_ON          ((rec_on_fn)0x08048B79u)    /* recorder vt (0x08067870): note-on (rec, pat, step, off, t, note, vel) */
#define REC_OFF         ((fn4l_t)0x08048E71u)       /* recorder: note-off writes the step (rec, note, t) */

/* Live recording into track 8 (pads, MIDI): note-ons that land in the same step of one pass (start times less than a
 * step, 6 microsteps, apart), or that come within 1 microstep of the first (then at its position, so record quantise
 * does not split a chord), make one chord step: byte 0 = the lowest, the others into the table. The gate is the
 * longest: from the first note-on to the release of the LAST chord note released. The stock writes the step once, at
 * the release of the last note pressed (the stock's current note); while other chord notes are still held that
 * write waits (CH_PEND, the stock entry stays active) and is made at the last release (hook_rec_rel), at the next
 * note-on (its gate then ends at that note-on), or at the stock's flush of all notes (record off, stop). NPP 2..4
 * presses record as the stock (root, key 0). The table full, BUSY or read-only: the stock single note.
 * The accumulator is bound: a note joins only while a chord note is still held and the stock's current note is the
 * accumulator's last note (an abandoned, released or replaced note ends the chord), within the time window, with
 * NPP 1 (NPP 2..4 clears it), in the project it was started in
 * (cg = tm()->gen: after a load, clear or pack apply it is dropped, a waiting step write with it, never into the new
 * project). */
struct chacc {
    uint8_t pos;                              /* pattern << 5 | step */
    uint8_t n;                                /* bits 0..2 notes (0 = empty), bit 3 CH_PEND, bits 4..7 microstep offset */
    uint16_t t;                               /* bits 0..10 the first note-on's start time (recorder clock, microsteps),
                                                 bits 11..14 note[i] still held */
    uint8_t note[4];                          /* in press order; the last is the stock's current note */
};
_Static_assert(sizeof(struct chacc) == sizeof(((struct plx *)0)->pad), "the accumulator is struct plx's spare");
#define CH_ACC          ((volatile struct chacc *)(PLX_AT + __builtin_offsetof(struct plx, pad)))
#define CH_PEND         8u
#define REC_REL         ((fn4l_t)0x08048C59u)       /* recorder vt (0x08067874): note-off (rec, t, note, d) */
#if !AD_LIVE
#error "STEP_CHORDS keeps the accumulator's project in struct a1 cg (AD_LIVE layout)"
#endif

/* 1 if rec is track 8's recorder and A1 is up. */
static uint32_t ch_rec8(uint32_t rec)
{
    struct tm *t = ch_tm();
    return t && in_sram(rec, 0x68) && rw(rec + 0x50) == t->store + CH_EL8;
}

/* The accumulator's notes (0 = none) for track 8's recorder rec; a stale one (another project) is dropped, and a
 * waiting step write with it (its stock entry deactivated, nothing written). */
__attribute__((noinline)) static uint32_t ch_acc(uint32_t rec)
{
    volatile struct chacc *c = CH_ACC;
    uint32_t n = c->n & 7u;
    if (n && CH_A1->cg != (uint8_t)ch_tm()->gen) {
        if (c->n & CH_PEND)
            *(volatile uint32_t *)(rec + 0x64u + 4u * c->note[n - 1]) &= ~1u;
        c->n = 0;
        n = 0;
    }
    return n;
}

/* The waiting chord step written now (gate to t): its held notes count as released, the stock note-off of the
 * chord's last note writes it (hook_rec_off0). */
static uint64_t ch_flush(uint32_t rec, uint32_t t, uint32_t d)
{
    volatile struct chacc *c = CH_ACC;
    c->t &= 0x7FFu;
    return REC_REL(rec, t, c->note[(c->n & 7u) - 1u], d);
}

/* T4, the recorded legato. A note pressed while the one before it is still held overlaps it (the stock records the earlier
 * note at its own release, from its own press: a short overlap rounds to gate 6 and plays as a new note). Entry bit 30 (free
 * in the stock entry: its elapsed time takes bits 16..26 only, the microstep 27..29) marks the earlier note; at its release
 * ch_rec_off lengthens the held time to the least gate that overhangs the next step, t(P) = 6 + ceil(6 / P) microsteps. */
#define CH_LEGATO       (1u << 30)

/* A note-on of track 8's recorder (ch_rec8): T4 (an engine with a slide tool and no chords) marks the held note before it, and
 * the new note's own entry never keeps an old mark; 1 for T6, an engine with step tools and no chords: no chord is accumulated. */
#if ENGINE_ABI3 && ABI3_FAR_MORE
__attribute__((noinline)) static uint32_t ch_rec_tools(uint32_t rec, uint32_t note)
{
    uint32_t tools = ch_tools(CH_A1), cur = *(volatile uint8_t *)(rec + 0x60);
    if (note < 0x8Cu && (*(volatile uint32_t *)(rec + 0x64u + 4u * note) & CH_LEGATO))
        *(volatile uint32_t *)(rec + 0x64u + 4u * note) &= ~CH_LEGATO;
    if (cur && cur < 0x8Cu && cur != note && (tools & 6u) == 6u && (*(volatile uint32_t *)(rec + 0x64u + 4u * cur) & 1u))
        *(volatile uint32_t *)(rec + 0x64u + 4u * cur) |= CH_LEGATO;
    return (tools & 4u);
}
#else
#define ch_rec_tools(rec, note) 0u
#endif

uint64_t hook_rec_on(uint32_t rec, uint32_t pat, uint32_t step, int32_t off, uint32_t t, uint32_t note, uint32_t vel)
{
    volatile struct chacc *c = CH_ACC;
    if (ch_rec8(rec) && !ch_rec_tools(rec, note)) {
        uint32_t n = ch_acc(rec), i = 0, dt = (t - c->t) & 0x7FFu;
        if (n && (c->n & CH_PEND)) {          /* a new note-on ends the waiting chord */
            ch_flush(rec, t, 0);
            n = 0;
        }
        while (i < n && c->note[i] != note)
            i++;
        if (note >= 0x8Cu || setting(SR_NPP) >= 2) {
            c->n = 0;                         /* NPP 2..4 (or no note): no chord, nothing accumulated */
        } else if (n && n < 4u && i == n && (c->t >> 11 & 15u) && *(volatile uint8_t *)(rec + 0x60) == c->note[n - 1]
                   && (dt <= 1u || (c->pos == (pat << 5 | step) && dt < 6u))) {
            pat = c->pos >> 5;                /* joins the chord at its first note's position */
            step = c->pos & 31u;
            off = (int32_t)(int8_t)c->n >> 4;
            c->note[n] = (uint8_t)note;
            c->n = (uint8_t)((c->n & 0xF0u) | (n + 1u));
            c->t |= (uint16_t)(1u << (11u + n));
        } else {
            c->pos = (uint8_t)(pat << 5 | step);
            c->n = (uint8_t)((uint32_t)off << 4 | 1u);
            c->t = (uint16_t)((t & 0x7FFu) | 1u << 11);
            c->note[0] = (uint8_t)note;
            CH_A1->cg = (uint8_t)ch_tm()->gen;
        }
    }
    return REC_ON(rec, pat, step, off, t, note, vel);
}

/* recorder note-off (vtable word): a chord note's release; the last one makes the waiting step write */
uint64_t hook_rec_rel(uint32_t rec, uint32_t t, uint32_t note, uint32_t d)
{
    volatile struct chacc *c = CH_ACC;
    uint32_t n = ch_rec8(rec) ? ch_acc(rec) : 0;
    for (uint32_t i = 0; i < n; i++)
        if (c->note[i] == note)
            c->t &= (uint16_t)~(1u << (11u + i));
    uint64_t r = REC_REL(rec, t, note, d);
    if (n && (c->n & 7u) == n && (c->n & CH_PEND) && !(c->t >> 11 & 15u))
        return ch_flush(rec, t, d);
    return r;
}

static uint64_t ch_rec_off(uint32_t rec, uint32_t note, uint32_t now, uint32_t d, uint32_t all)
{
    volatile struct chacc *c = CH_ACC;
    volatile uint32_t *w = (volatile uint32_t *)(rec + 0x64u + 4u * note);
    if (!ch_rec8(rec) || note >= 0x8Cu || !(*w & 1u))
        return REC_OFF(rec, note, now, d);    /* not track 8, or no step write */
#if ENGINE_ABI3 && ABI3_FAR_MORE
    uint32_t tools = ch_tools(CH_A1);
    if (*w & CH_LEGATO) {                     /* T4: p = the pulses of a step (stock table 0x08068D9C), least = ceil(t(p) p / 6) pulses */
        uint32_t p = rw(0x08068D9Cu + 4u * (*(volatile uint8_t *)(rw(rec + 0x50) + ((*w >> 6 & 7u) * 0xA28u) + 0x102u) & 7u));
        uint32_t least = ((6u + (5u + p) / p) * p + 5u) / 6u, held = (now - (*w >> 16)) & 0x7FFu;
        *w &= ~CH_LEGATO;
        if (held < least && (tools & 6u) == 6u)
            now += least - held;              /* the elapsed time the stock turns into the gate: at least t(P) */
    }
    if (tools & 4u) {                         /* T6: no chord for this engine: the stock single note */
        c->n = 0;
        return REC_OFF(rec, note, now, d);
    }
#endif
    uint32_t pos = (*w >> 6 & 7u) << 5 | (*w & 0x3Fu) >> 1, n = ch_acc(rec), key = 0, lo = note, arg = 0;
    uint8_t x[4];
    if (n >= 2u && c->pos == pos && c->note[n - 1] == note && setting(SR_NPP) < 2) {
        if (!all && (c->t >> 11 & 15u)) {
            c->n |= CH_PEND;                  /* other chord notes still held: the write waits, the entry stays */
            return (uint64_t)d << 32;         /* as the stock note-off with nothing written */
        }
        *w = (*w & ~(0x7FFu << 16)) | (uint32_t)(c->t & 0x7FFu) << 16;   /* the gate from the first note-on */
        for (uint32_t i = 0; i < n; i++) {
            x[i] = c->note[i];
            for (uint32_t j = i; j && x[j - 1] > x[j]; j--) {
                uint8_t q = x[j];
                x[j] = x[j - 1];
                x[j - 1] = q;
            }
        }
        for (uint32_t i = n; i-- > 1 && x[i] - x[0] <= 96;)
            arg = arg << 8 | (uint32_t)(x[i] - x[0]);
        if (x[n - 1] - x[0] <= 96) {
            CH_A1->sk = 0;
            tm_edit(region(), ch_edit_cb, arg);
            if ((key = CH_A1->sk))
                lo = x[0];
            CH_A1->sk = 0;
        }
    }
    c->n = 0;
    uint64_t r = REC_OFF(rec, note, now, d);
    uint32_t pat = pos >> 5, s = pos & 31u;
    if (*(volatile uint8_t *)CH_GET(rw(rec + 0x14), 0, 0, 0) == pat) {   /* the edit pattern: its mirror (stock) */
        uint32_t B = rw(rec + 0x58);
        *((volatile uint8_t *)CH_SETP(B, s >> 2, 0, 0) + (s & 3u)) = (uint8_t)lo;
        volatile uint8_t *p = (volatile uint8_t *)CH_SETP(B, 0x10u + (s >> 2), 0, 0) + (s & 3u);
        *p = (uint8_t)((*p & 0xC1u) | key << 1);
    } else {                                  /* another pattern: the store (stock clears bit 0 only) */
        volatile uint8_t *e = (volatile uint8_t *)(rw(rec + 0x50) + pat * 0xA28u + s * 8u);
        e[0] = (uint8_t)lo;
        e[6] = (uint8_t)((e[6] & 0xC1u) | key << 1);
    }
    return r;
}

/* the three stock BL sites of the note-off step write; site 1 is the stock's flush of all notes (record off, stop):
 * a waiting chord is written there */
uint64_t hook_rec_off0(uint32_t rec, uint32_t note, uint32_t now, uint32_t d)
{
    return ch_rec_off(rec, note, now, d, 0);
}
uint64_t hook_rec_off1(uint32_t rec, uint32_t note, uint32_t now, uint32_t d)
{
    return ch_rec_off(rec, note, now, d, 1);
}
uint64_t hook_rec_off2(uint32_t rec, uint32_t note, uint32_t now, uint32_t d)
{
    return ch_rec_off(rec, note, now, d, 0);
}

/* far table FAR_CHORD, from chord(): the stashed chord of this press (playback, audition) into *note (the lowest)
 * and t (offsets above it); the stash is consumed. 0 = none stashed (the live rule applies). */
uint32_t far_chord(struct a1 *a, uint32_t src, int32_t *note, int32_t *t)
{
#if ARP
    if (src == SRC_ARP) {                     /* the arp's own note: one note, the octave already applied */
        t[0] = -12 * setting(SR_OCTAVE);
        return 1;
    }
#endif
    if (!a->sr && !(a->sk && src == SRC_SEQ))
        return 0;
    uint8_t x[4];
    uint32_t n = ch_notes(a->sr ? a->sr : (uint32_t)(*note + 12), a->sk, x);
    *note = (int32_t)x[0] - 12;
    for (uint32_t v = 1; v < n; v++)
        t[v] = x[v] - x[0];
    a->sk = a->sr = 0;
    return n;
}

/* far table FAR_COL, from ad_nv_col: the colour of key note kn in track 8's Note view nv if it is a chord note of
 * the held step (the held-root colour + 2), else 0. Only while the stock shows the held step's root (element 0 of
 * the cell at view + 0x7C set: the stock Note view colour function (NV_COL) tests it at 0x0805DB14; it is set by the hold
 * timer about 300 ms after the step press, or at once by a key press, and cleared on release), so the chord notes
 * come and go with the red root (unit session 022: they came before it and stayed after the release). */
uint32_t far_col(uint32_t nv, uint32_t kn)
{
    uint32_t r;
    volatile uint8_t *w6;
    uint8_t x[4];
    if (kn && ch_held(nv, &r, &w6) < 32u && *(volatile uint8_t *)CH_GET(rw(nv + 0x7Cu), 0, 0, 0))
        for (uint32_t i = 1, n = ch_notes(r, *w6 >> 1 & 31u, x); i < n; i++)
            if (x[i] == kn)
                return (uint32_t)*(volatile int16_t *)(nv + 0x74) + 2u;
    return 0;
}
#endif

/* 6: the Note view's pad colour (view, index, note) marks, with setting C = 1, only the pads at the slice
 * markers (+ 0x194 / + 0x195), with C = 0 the pads whose index has a partner (+ 0x114: the root pads). For track 8's
 * keyboard the markers are set for this one call to what C = 0 would mark (the index itself if it has a partner,
 * else none), then restored; with C = 0 the stock code does not read them, so the result is the C = 0 colour
 * either way. */
static uint32_t ad_nv_col(uint32_t nv, uint32_t idx, uint32_t note, uint32_t d)
{
    uint32_t kb = in_sram(nv, 0x50) ? rw(nv + 0x4C) : 0, q8;
    if (!a8() || idx > 127 || !in_sram(kb, 0x1A0) || *(volatile uint8_t *)(kb + KB_ROWS) == 0 || !(q8 = ad_qb8())
        || rw(kb + 0x198) != q8)
        return NV_COL(nv, idx, note, d);
#if STEP_CHORDS
    uint32_t c = far_call(FAR_COL, nv, *(volatile uint8_t *)(kb + 8 + idx), 0, 0);
    if (c)
        return c;                             /* a chord note of the held step */
#endif
    volatile uint8_t *m = (volatile uint8_t *)(kb + 0x194);
    uint8_t m0 = m[0], m1 = m[1];
    m[0] = m[1] = *(volatile uint8_t *)(kb + KB_PAIR + idx) != 0xFF ? (uint8_t)idx : 0xFF;
    uint32_t r = NV_COL(nv, idx, note, d);
    m[0] = m0;
    m[1] = m1;
    return r;
}

uint32_t hook_nv_col0(uint32_t nv, uint32_t idx, uint32_t note, uint32_t d) { return ad_nv_col(nv, idx, note, d); }
uint32_t hook_nv_col1(uint32_t nv, uint32_t idx, uint32_t note, uint32_t d) { return ad_nv_col(nv, idx, note, d); }

/* 7: the track's own note instead of the slice note. With setting C = 1 two stock paths use router note 12 (slice 0)
 * where a track that is not slicing uses its note cell (element 0 of a per-track cell: the last played note, router
 * scale, 72 = C at boot):
 *   hook_sv_press: the Sample view's pad press, the audition note;
 *   hook_step_note: a step set while a Sample-view pad is held, the step's note.
 * Both read C from track t's value cell (element 0xC); the object's cell pointer identifies the track. */
__attribute__((noinline)) static volatile uint8_t *ad_c8(uint32_t qb)
{
    uint32_t q = ad_qb8();
    return a8() && q && qb == q ? (volatile uint8_t *)obs_el(q, 0xC) : 0;
}

#if FM_BANKVIEW
/* ---- Track 8's Sample view selects the FM ratio family and algorithm ---------------------------------------------
 * Slots 0..31 are valid (page 0: families under serial4, page 1: under dual_stack, both in block 0); pages 2..7
 * (slots 32..127, blocks 1..3) are dark and inert (PAGE030 profiles: Up and Down do not reach them). Our hooks: the
 * view's press and release (select a family and algorithm, or swallow an inert press), its observer (the invalid positions dark again after every redraw) and the
 * Main pass (sv_entry: open the page of the selected base). The offsets in the code are the fields it reads and
 * writes. */
#define SV_VT           0x08068294u                 /* Sample view vtable (word 0: press, 1: release) */
#define SV_REL          ((fn4_t)0x0805C2BFu)        /* its release (vtable word 0x08068298) */
#define SV_OBS          ((fn4_t)0x0805C405u)        /* its observer entry (vtable word 0x080682C0, this = view + 8) */
#define SV_COLTAB       0x08062AB0u                 /* the view's colour table (u16 palette values) */
#define SV_OFF          0u                          /* palette value 0: dark (the stock Note view's unlit pads) */

#if ENGINE_ABI3 && !FAR_PART
/* Share the bounded metadata walk across the Sample gesture/render hooks. */
__attribute__((noinline)) static uint32_t sv_engine_pages(void)
{
    return engctl_sample_pages();
}
#endif

/* The view's block (element 0 of its block cell, the whole byte) and colour buffer, 0 if they do not check out. */
static volatile uint16_t *sv_col(uint32_t view)
{
    uint32_t o = rw(view + 4), b = in_sram(o, 4) ? rw(o) : 0;
    return in_sram(b, 64) ? (volatile uint16_t *)b : 0;
}

/* Every buffer position whose slot (32 x block + position) is not valid is dark: the whole buffer for any block but
 * 0 (block 0 is pages 0 and 1, all 32 slots valid). Main task (input, observers). */
__attribute__((noinline)) static void sv_dark(uint32_t view)
{
#if ENGINE_ABI3 && !FAR_PART
    (void)view;return; /* One final descriptor painter owns every engine pad. */
#endif
    volatile uint16_t *col = sv_col(view);
    uint32_t blk = *(volatile uint8_t *)obs_el(rw(view + 0x1C), 0);
    for (uint32_t i = 0; col && blk && i < 32; i++)
        col[i] = SV_OFF;
}

/* Track 8's Sample view, 0 otherwise (the object checks out and its track cell is track 8's). */
static uint32_t sv_t8(uint32_t view)
{
    return in_sram(view, 0x58) && rw(view) == SV_VT && ad_c8(rw(view + 0x14)) ? view : 0;
}

#if ENGINE_ABI3 && !FAR_PART
/* The engine owns this controller's logical page. Selection notifications must
 * not reinterpret engine sound indices as stock 16-slot Sample pages. */
static uint32_t abi3_sample_controller(void)
{
    uint32_t root=rw(BTN_CELL+4);
    if(!in_sram(root,4))return 0;
    uint32_t holder=rw(root);
    if(!in_sram(holder,0x40))return 0;
    uint32_t grid=rw(holder+0x3C);
    return in_sram(grid,0x1BC)?rw(grid+0x19C+4*A1_T):0;
}
static uint32_t abi3_sample_page(uint32_t *page)
{
    uint32_t controller=abi3_sample_controller();
    uint32_t cell=in_sram(controller,0x14)?rw(controller+0x10):0;
    if(!in_sram(cell,0x14))return 0;
    *page=*(volatile uint8_t *)obs_el(cell,0);
    return *page<sv_engine_pages();
}
uint32_t hook_sv_selected_page(uint32_t controller,uint32_t b,uint32_t c,uint32_t d)
{
    if(controller && controller==abi3_sample_controller() && sv_engine_pages())return 0;
    return ((fn4_t)0x08057AA5u)(controller,b,c,d);
}
/* Sound per step (issue 188): a step entry with an engine sound pad, as the stock one with a sample pad. The body is in the far
 * blob (sv_sound_far, through the FAR_Q0_TELEM entry), so the test twin keeps its main region for the gate. A profile without
 * the far telemetry entry enters no step with a sound pad (the production image and its test twin have the entry). */
#if ABI3_FAR_TELEM
__attribute__((noinline)) static void sv_sound(uint32_t op,uint32_t sound)
{ (void)far_call(FAR_Q0_TELEM,op,sound,SV_SOUND_MAGIC,(uint32_t)abi3_sample_sound_cache()); }
#else
static void sv_sound(uint32_t op,uint32_t sound){(void)op;(void)sound;}
#endif
/* One explicit preview, using spare sv_in bits: bit6 active, bits1..4
 * physical pad. Bits7/0 remain binding/front flags. A held step tool pad (format minor 2, kind 7) uses bit5 with the same
 * pad bits and takes bit6 as its tool (0 accent, 1 slide): bit6 alone is a preview, bit5 and bit6 a held slide tool. No native pending slot or
 * hold timer participates; the SDK note queue preserves an off even when full. */
static void abi3_sample_stop(void)
{
    SUSPEND_ALL();
    uint32_t was=(PG->sv_in&0x60u)==0x40u;
    if(was)(void)host_note(A1_T,60,0);
    PG->sv_in&=0x81u;
    RESUME_ALL();
    if(was)sv_sound(SV_SOUND_UP,0xFFu);       /* the preview's sound pad is no longer held for a step entry */
}
static void abi3_sample_audition(uint32_t pad,uint32_t velocity,uint32_t sound)
{
    SUSPEND_ALL();
    uint32_t was=(PG->sv_in&0x60u)==0x40u;
    if(was)(void)host_note(A1_T,60,0);
    PG->sv_in&=0x81u;
    velocity&=127u;
    /* The queued parameter preserves this press's sound even when another
     * selection happens before Main drains the queued preview ONSET. */
    if(host_param(A1_T,0,sound) && host_note(A1_T,60,velocity?velocity:96u))
        PG->sv_in|=(uint8_t)(0x40u|((pad&15u)<<1));
    else engctl_feedback(TS_BUSY);
    RESUME_ALL();
    if(was)sv_sound(SV_SOUND_UP,0xFFu);
}
static void abi3_sample_selected(uint32_t view,uint32_t sound)
{
    uint32_t selected=view?rw(view+0x28):0;
    if(in_sram(selected,0x14) && *(volatile uint8_t *)obs_el(selected,0)!=sound) {
        *(volatile uint8_t *)OBS_SETP(selected,0)=(uint8_t)sound;
        NOTIFY(selected);
    }
}
/* Main owns selection reconciliation for publish/project bind and MIDI.
 * The existing CD3 reserved byte caches one valid7-bit sound. No per-frame
 * notification or controller-page write is made here.
 * Once bound, the base (the store byte, which follows the selected cell) is followed, never the live parameter: every stock
 * writer of a selection writes the base (a pad, CC 8, a project load), while a played step's flip (step byte 5) writes the live
 * parameter only. A flip must not become the base: steps without a flip play the base, and a save stores it (issue 188). While
 * a preview is held nothing is reconciled: its press may still turn out to be a step entry (sv_sound_far). */
static void abi3_sample_sync(void)
{
    if(!abi3_main_context())return;
    SUSPEND_ALL();
    struct a1 *a=a1();const struct cre3_facts *f=abi3_resident_facts();
    struct state *s=region();struct tm *t=tm();uint8_t *cache=abi3_sample_sound_cache();
    if(!a || !A_ENG(a) || !f || !f->h[46] || !s || !t ||
       !t->P || !t->store || store_of(t->P)!=t->store || phase(t->P)!=0 ||
       (s->tok&TOK_CONTENT) || !q0_abi3_user_ready(a) || (PG->sv_in&0x60u)==0x40u)goto done;
    uint32_t ch=pl_channel(rw(PL_R_CELL),A1_T),g=group(A1_T);
    if(!ch || !g)goto done;
    uint32_t live=PL_GET(ch,0),saved=*(volatile uint8_t *)(t->store+SV_BASE_AT+A1_T);
    /* FF is the stock unset-base sentinel: after the completed project
     * refresh, the checked live group then supplies the project value. */
    uint32_t want=saved<f->h[46]?saved:(saved==255u && live<f->h[46]?live:0);
    if((*cache&128u) && (saved==255u || (*cache&127u)==want))goto done;
    *cache=(uint8_t)(128u|want); /* before synchronous native notifications */
    if(live!=want)PARAM_SET(g,0,want);
    if(PL_GET(ch,0)!=want){*cache=0;goto done;}
    uint32_t root=rw(BTN_CELL+4),holder=in_sram(root,4)?rw(root):0;
    uint32_t grid=in_sram(holder,0x40)?rw(holder+0x3C):0;
    uint32_t view=in_sram(grid,0x1BC)?sv_t8(rw(grid+0x14+4*A1_T)):0;
    abi3_sample_selected(view,want);
    uint32_t controller=abi3_sample_controller();
    uint32_t cell=in_sram(controller,0x14)?rw(controller+0x10):0;
    if(in_sram(cell,0x14))NOTIFY(cell); /* dirty same page; preserve manual page */
done:
    RESUME_ALL();
}
/* Publication/project bind is deferred to qualified Main if necessary. */
static void abi3_sample_bind(void)
{
    abi3_sample_stop();PG->sv_in=0;*abi3_sample_sound_cache()=0;
    abi3_sample_sync();
}
#endif

/* The view's observer: the stock observer first, then the invalid positions dark again. On a change to block 0 the
 * plain colour of all 32 positions is restored first (an earlier block left them dark). */
uint32_t hook_sv_obs(uint32_t th, uint32_t obs, uint32_t c, uint32_t d)
{
#if ENGINE_ABI3 && !FAR_PART
    return SV_OBS(th,obs,c,d); /* selection/dirty lifecycle only; no second palette painter */
#endif
    uint32_t view = sv_t8(th - 8);
    volatile uint16_t *col = view ? sv_col(view) : 0;
    if (col && obs == rw(view + 0x1C) && *(volatile uint8_t *)obs_el(obs, 0) == 0) {
        uint16_t plain = *(const volatile uint16_t *)(SV_COLTAB + 2u * (*(volatile uint16_t *)(view + 0x24) + 2u));
        for (uint32_t i = 0; i < 32; i++)
            col[i] = plain;
    }
    uint32_t r = SV_OBS(th, obs, c, d);
    if (col)
        sv_dark(view);
    return r;
}

#if PAGE030                                         /* the 0.3.0 profiles only: the pinned builds keep their bytes */
#define SV_ARROW_OFF    (SV_COLTAB + 2u * 337u)     /* colour source for disabling the Down arrow on the last sound page */
#define SV_PAGES        (FM_SLOTS / 16u)            /* pages that hold sounds: 0 and 1 */
#endif

/* Main pass: track 8's Sample view in front (host_ui snapshot: track 8, view 0, front) that was not at the previous
 * pass, or a project applied since: the page of the selected base is set in the page cell and notified, as an Up
 * press does, then the invalid positions go dark. The selected base is track 8's store byte (SV_BASE_AT), live channel parameter 0 only when no base is set (0xFF);
 * 0..15 opens page 0, 16..31 page 1, anything else page 0. Read-only for the selection: the base, parameter 0 and the
 * FM template are never written. Leaving and coming back applies the rule again; Up and Down browse pages 0 and 1
 * while the view stays in front (they select nothing). PAGE030 profiles: a page beyond 1 is set back at the next pass and
 * the Down arrow is dark on page 1, so Up and Down stop at the last page that holds sounds (stock: eight pages). */
__attribute__((noinline)) static void sv_entry(void)
{
    volatile struct pg *g = PG;               /* the caller holds a1(), so the region and struct tm are live */
    struct tm *t = TM;
    uint8_t gen = (uint8_t)t->gen;
    if (((volatile struct state *)REGION)->ui != (0x80010000u | A1_T)
#if ENGINE_ABI3 && !FAR_PART
        || g->open /* the synth overlay owns display/input despite stock ui */
#endif
    ) {
#if ENGINE_ABI3 && !FAR_PART
        abi3_sample_stop();
        g->sv_in &= 0x80u; /* retain binding, only leave the view */
#else
        g->sv_in = 0;
#endif
        return;
    }
#if PAGE030
    /* the snapshot was taken this pass through checked links (ui_snap: lambda, controller and grid page checks) */
    uint32_t grid = rw(rw(rw(BTN_CELL + 4)) + 0x3C), pg8 = rw(grid + 0x19C + 4 * A1_T);
#if ENGINE_PACK
    uint32_t view = rw(grid + 0x14 + 4 * A1_T), cell = in_sram(pg8, 0x14) ? rw(pg8 + 0x10) : 0;
    /* Withdrawal must restore through the stock observer even though sv_t8 now rejects the absent engine. */
    uint32_t qb = ad_qb8();
    if (!in_sram(view, 0x58) || rw(view) != SV_VT || !qb || rw(view + 0x14) != qb || !in_sram(cell, 0x14))
        return;
    if (!A_ENG(a1())) {
        *(volatile uint8_t *)OBS_SETP(cell, 0) = *(volatile uint8_t *)obs_el(cell, 0);
        NOTIFY(cell);                         /* mark changed and redraw stock page / arrows without moving it */
        g->sv_in = 0;
        return;
    }
#else
    uint32_t view = sv_t8(rw(grid + 0x14 + 4 * A1_T)), cell = in_sram(pg8, 0x14) ? rw(pg8 + 0x10) : 0;
    if (!view || !in_sram(cell, 0x14))
        return;                               /* not resolvable yet: again at the next pass */
#endif
#if ENGINE_ABI3 && !FAR_PART
    uint32_t pages=sv_engine_pages();
    if (!pages) {
        if (g->sv_in) {
            /* A custom layout may have darkened the last-page arrow. Restore
             * stock rendering without moving the existing stock page. */
            *(volatile uint8_t *)OBS_SETP(cell,0)=*(volatile uint8_t *)obs_el(cell,0);
            NOTIFY(cell);
        }
        g->sv_in=0; return;
    }
#else
    uint32_t pages=SV_PAGES;
#endif
    uint32_t cur = *(volatile uint8_t *)obs_el(cell, 0), page = cur, o = rw(pg8 + 4), b = in_sram(o, 4) ? rw(o) : 0;
#if ENGINE_ABI3 && !FAR_PART
    uint32_t entry = !(g->sv_in&1u) || g->sv_gen!=gen;
    /* A binding/project change initializes once. Ordinary view reentry keeps
     * controller+10 authoritative, including a manually selected choice page. */
    if(g->sv_gen!=gen)abi3_sample_stop();
    if (!(g->sv_in&0x80u) || g->sv_gen!=gen) page=0;
    if (page>=pages) page=pages-1u;
#else
    uint32_t entry = !g->sv_in || g->sv_gen != gen;
    if (entry) {
        uint32_t base = t->store ? *(volatile uint8_t *)(t->store + SV_BASE_AT + A1_T) : 0xFFu, ch;
        if (base == 0xFFu)                    /* no base set: live parameter 0 */
            base = (ch = pl_channel(rw(PL_R_CELL), A1_T)) ? PL_GET(ch, 0) : 0;
#if ENGINE_ABI3 && !FAR_PART
        page=engctl_sample_selected_page(base);
#else
        page = base < FM_SLOTS ? base >> 4 : 0;
#endif
    } else if (page >= pages) {
        page = pages - 1u;                 /* Up / Down stop at the last page that holds sounds (stock: eight) */
    }
#endif
#if ENGINE_ABI3 && !FAR_PART
    if(entry) {
        uint32_t ch=pl_channel(rw(PL_R_CELL),A1_T);
        const struct cre3_facts *f=abi3_resident_facts();
        uint32_t sound=ch?PL_GET(ch,0):0xFFFFFFFFu;
        if(f && sound<f->h[46])abi3_sample_selected(view,sound);
    }
#endif
    if (cur != page
#if ENGINE_ABI3 && !FAR_PART
        || entry /* same page still needs a fresh engine overlay on entry */
#endif
    ) {
        *(volatile uint8_t *)OBS_SETP(cell, 0) = (uint8_t)page;
        NOTIFY(cell);
    }
    if (page == pages - 1u && in_sram(b, 4))
        *(volatile uint16_t *)b = *(const volatile uint16_t *)SV_ARROW_OFF;   /* no page below: the Down arrow dark */
    if (entry) {
        sv_dark(view);
#if ENGINE_ABI3 && !FAR_PART
        g->sv_in = (uint8_t)((g->sv_in&0x7Eu)|0x81u);   /* a preview or a held step tool pad pressed before this pass is kept */
#else
        g->sv_in = 1;
#endif
        g->sv_gen = gen;
    }
#else
    if (g->sv_in && g->sv_gen == gen)
        return;
    /* the snapshot was taken this pass through checked links (ui_snap: lambda, controller and grid page checks) */
    uint32_t grid = rw(rw(rw(BTN_CELL + 4)) + 0x3C), pg8 = rw(grid + 0x19C + 4 * A1_T);
    uint32_t view = sv_t8(rw(grid + 0x14 + 4 * A1_T)), cell = in_sram(pg8, 0x14) ? rw(pg8 + 0x10) : 0;
    if (!view || !in_sram(cell, 0x14))
        return;                               /* not resolvable yet: again at the next pass */
    uint32_t base = t->store ? *(volatile uint8_t *)(t->store + SV_BASE_AT + A1_T) : 0xFFu, ch;
    if (base == 0xFFu)                        /* no base set: live parameter 0 */
        base = (ch = pl_channel(rw(PL_R_CELL), A1_T)) ? PL_GET(ch, 0) : 0;
    uint8_t page = (uint8_t)(base < FM_SLOTS ? base >> 4 : 0);
    if (*(volatile uint8_t *)obs_el(cell, 0) != page) {
        *(volatile uint8_t *)OBS_SETP(cell, 0) = page;
        NOTIFY(cell);
    }
    sv_dark(view);
    g->sv_in = 1;
    g->sv_gen = gen;
#endif
}

#if ENGINE_ABI3 && !FAR_PART
/* ---- Step tools (format minor 2, kind 7): hold a tool pad, tap steps -------------------------------------------------
 * The 16 step pads of the Sample view are a stock view of their own (vtable SV_STEPS_VT, one per track in the grid at + 0x74 + 4 t).
 * Its cells are the track editor's: + 0xC the packed step mirror A (words 0..7 velocity, 16..23 microstep mask, 4 steps a word),
 * + 0x10 the mirror B (words 8..15 gate), + 0x14 the pattern settings (element 1: the sync rate index), + 0x60 the 1-16 / 17-32
 * half. A write to a mirror and its notify make the stock observer write all 32 steps of the edit pattern back, so an edit shows
 * in the Velocity and Gate views and saves and copies as any step edit.
 * Accent: a step has it when its velocity is at least 100; a tap makes the velocity 127 below that, else 96 (the stock entry
 * velocity). Slide: a step slides when its note outlasts the next step, floor(P gate / 6) > P, P the pulses of a step; a tap
 * makes the gate max(gate + 6, t(P)), t(P) = 6 + ceil(6 / P) the least gate that slides, or a plain 6 when it slides now (the
 * lossy toggle: the gate it had is not kept). A step without a note is not changed (the tap is consumed). */
#define SV_STEPS_VT     0x080682CCu
#define SV_RATES        0x08068D9Cu         /* pulses of a step by sync rate index (stock table, 8 words) */
static uint32_t sv_steps(void)
{
    uint32_t root=rw(BTN_CELL+4),holder=in_sram(root,4)?rw(root):0;
    uint32_t grid=in_sram(holder,0x40)?rw(holder+0x3C):0,v=in_sram(grid,0x1BC)?rw(grid+0x74u+4u*A1_T):0;
    return in_sram(v,0x70) && rw(v)==SV_STEPS_VT?v:0;
}
/* Byte (step & 3) of word w of the mirror cell m. */
static volatile uint8_t *sv_sb(uint32_t m,uint32_t w,uint32_t step)
{return (volatile uint8_t *)obs_el(m,w)+(step&3u);}
static uint32_t sv_pulses(uint32_t v)
{return rw(SV_RATES+4u*(*(volatile uint8_t *)obs_el(rw(v+0x14),1)&7u));}
/* 0: no note on the step, 1: a note, 2: a note with the property of the tool (0 accent, 1 slide). */
static uint32_t sv_tool_state(uint32_t v,uint32_t tool,uint32_t step)
{
    if(!*sv_sb(rw(v+0xC),16u+(step>>2),step))return 0;
    if(!tool)return 1u+(*sv_sb(rw(v+0xC),step>>2,step)>=100u);
    uint32_t p=sv_pulses(v);
    return 1u+(p**sv_sb(rw(v+0x10),8u+(step>>2),step)/6u>p);
}
static uint32_t sv_half(uint32_t v){return *(volatile uint8_t *)obs_el(rw(v+0x60),0)?16u:0u;}
/* The record (8 bytes) of the step tool `tool` (kind 0x17) in the facts; 0 when the engine declares none (hue 0 is a valid hue). */
static const uint8_t *sv_tool_rec(const struct cre3_facts *f,uint32_t tool)
{
    for(uint32_t i=0;f && i<f->h[26];i++)
        if(f->controls[8*i]==0x17 && f->controls[8*i+1]==tool)return f->controls+8*i;
    return 0;
}
/* The hues (bright | dim << 4) of the step tool record `tool`. */
static uint32_t sv_tool_hues(const struct cre3_facts *f,uint32_t tool)
{
    const uint8_t *r=sv_tool_rec(f,tool);
    return r?r[6]:0;
}

/* One sound painter for FM and every declared engine: count, hue and page
 * origin are data. Choice/toggle fields share its page descriptor, but edit a
 * bank rather than select or audition a sound. */
static void sv_sound_paint(struct engctl_lights *ctx,uint32_t page,uint32_t first,
                           uint32_t count,uint32_t hues,uint32_t selected,const uint8_t *shaped,uint32_t nshaped)
{
    uint32_t base=page*16u;
    for(uint32_t pad=0;pad<16;pad++) {
        uint32_t at=base+pad;
        if(at<first || at-first>=count)continue;
        uint32_t on=at-first==selected,hue=on?hues&15u:hues>>4;
        for(uint32_t i=0;i<nshaped;i++)if(shaped[i]==at-first)hue=0;      /* FM 3: the sound has a record of its own in this project: white */
        engctl_pad_light(ctx,pad,hue,on?2u:1u);
    }
}
static void sv_sample_paint(struct state *s,uint32_t page,uint32_t sound,uint8_t *leds)
{
    (void)s;
    const struct cre3_facts *f=engctl_visible_facts();
    const uint8_t *values=abi3_current_values();
    if(!f || !values || page>=c3ui_pages(f,1))return;
    struct engctl_lights ctx={leds,16};
    uint8_t shaped[7];
    uint32_t nshaped=f3_shaped_list(shaped);
    for(uint32_t pad=0;pad<16;pad++)engctl_pad_light(&ctx,pad,0,0);
    for(uint32_t i=0;i<f->h[26];i++) {
        struct c3ui_position p;
        if(!c3ui_position(f,i,&p) || p.surface!=1 || !c3ec_enabled(f,i,values))continue;
        const uint8_t *r=f->controls+8*i;
        uint32_t kind=r[0]&15u;
        if(kind==1)sv_sound_paint(&ctx,page,p.pad,p.count,f3_page_hues(f,page,r[6]),sound,shaped,nshaped);
        else if(kind==2 || kind==3 || kind==7) {
            uint32_t value=kind==7?(PG->sv_in&0x20u) && p.pad==page*16u+((PG->sv_in>>1)&15u):c3ui_value(r,values,sound);
            uint32_t base=page*16u;
            for(uint32_t j=0;j<p.count;j++) {
                uint32_t at=p.pad+j;
                if(at<base || at>=base+16)continue;
                uint32_t on=kind==2?j==value:value!=0;
                engctl_pad_light(&ctx,at-base,on?r[6]&15u:r[6]>>4,on?2u:1u);
            }
        }
    }
    uint32_t v=PG->sv_in&0x20u?sv_steps():0;
    if(v) {                                   /* a tool pad is down: the 16 step pads show what it sets */
        struct engctl_lights steps={leds,0};
        uint32_t tool=PG->sv_in>>6&1u,hues=sv_tool_hues(f,tool),half=sv_half(v);
        for(uint32_t i=0;i<16;i++) {
            uint32_t st=sv_tool_state(v,tool,i+half);
            engctl_pad_light(&steps,i,st==2?hues&15u:hues>>4,st==2?2u:st);
        }
    }
    if(PG->fb){PG->fb--;leds[212]=(PG->fb&4)?BRIGHT:0;leds[213]=leds[214]=0;}
#if ABI3_QUEUE_TRACE
    q0_ui_frame(1u,(uint32_t)leds,0);
#endif
}
static uint32_t abi3_sample_owned(struct state *s)
{
    uint32_t page;
    /* abi3_sample_page is page < sv_engine_pages(): one metadata walk per call, no engine pages included */
    return s && !PG->open && s->ui==(0x80010000u|A1_T) && abi3_sample_page(&page);
}
/* hook_pad (devkit_abi3.c), a press of step pad 0..15 with a tool pad down: the tool acts on the step and the tap is consumed
 * (its pressure and release too: pad_eat). 0: not ours, the stock gets it. */
static uint32_t sv_tool_tap(uint32_t pad)
{
    uint32_t in=PG->sv_in;
    sv_sound(SV_SOUND_STEP,0);                /* with a sound pad held, the stock press that follows is a step entry (W3) */
    if(!(in&0x20u))return 0;                  /* no tool pad is down: every pad press as before */
    struct state *s=region();
    uint32_t v=s && !s->mode && abi3_sample_owned(s)?sv_steps():0;     /* mode 0: the stock UI (no picker, no module) */
    if(!v || !sv_tool_rec(engctl_visible_facts(),in>>6&1u))return 0;   /* an engine swapped under the held pad: the tool is gone */
    uint32_t tool=in>>6&1u,step=pad+sv_half(v),st=sv_tool_state(v,tool,step);
    if(st) {
        uint32_t m=rw(v+(tool?0x10u:0xCu)),w=(tool?8u:0u)+(step>>2),x=96u;
        if(!tool) {
            if(st==1)x=127u;
        } else {
            uint32_t p=sv_pulses(v),g=*sv_sb(m,w,step),t=6u+(5u+p)/p;
            x=st==2?6u:g+6u<t?t:g+6u;
            if(x>255u)x=255u;
        }
        *((volatile uint8_t *)OBS_SETP(m,w)+(step&3u))=(uint8_t)x;
        NOTIFY(m);
    }
    SUSPEND_ALL();
    s->pad_eat|=1u<<pad;
    RESUME_ALL();
    return 1;
}
/* hook_frame, owned Sample view, a ready LED frame (UI task, under the suspension). Returns SV_OWNED when the owned
 * pads must be painted again (pg_sample_frame: stock frame plus the full engine paint), SV_STOCK when only the stock
 * frame changed (pg_sample_merge: stock frame, the owned pads kept from the last paint), 0 when neither changed.
 * The stock source is dirty on every ready frame on the unit (7405: stock_encode_entry 93.6/s on the stock track 1
 * view too), so the paint decision is keyed on the owned page's own inputs only: the page; the sound; the ten
 * current values; the refused-edit blink (sv_sample_paint counts it down per painted frame, so every blink frame
 * still paints); the press feedback (edit result, preview state); the resident header CRC. These are every input of
 * sv_sample_paint. The stock dirty word is consumed here as the native frame clears bit 0 after encoding (hook_frame's
 * was_on path marks it dirty again when the stock display returns). fake_src[1] keeps the painted inputs, fake_src[2]
 * the owner tag (hook_frame clears it for every other display, so s->leds' owned pads are the last paint whenever
 * the tag is set); the native frame and encoder read words 0 and 4 of a flag-0 source only (tempo-starve-01/02). */
#ifndef SV_OWNED
#define SV_PAINT_TAG 0x53565054u
#define SV_STOCK 2u
#define SV_OWNED 1u
#endif
static uint32_t abi3_sample_changed(struct state *s,uint32_t *src)
{
    uint32_t stock=__atomic_fetch_and(src,~1u,__ATOMIC_SEQ_CST);
    const struct cre3_facts *f=abi3_resident_facts();
    const uint8_t *v=abi3_current_values();
    uint32_t page=0,channel=pl_channel(rw(PL_R_CELL),A1_T);
    (void)abi3_sample_page(&page);
    uint32_t h=2166136261u;
    h=(h^(page|(uint32_t)PG->fb<<8|(uint32_t)PG->res<<16|(uint32_t)PG->sv_in<<24))*16777619u;
    h=(h^(channel?PL_GET(channel,0):0xFFFFFFFFu))*16777619u;
    h=(h^(f?cre3_u32(f->h+60):0u))*16777619u;
    h=(h^f3_shaped_hash())*16777619u;                  /* FM 3: which sounds have a record of their own */
    for(uint32_t i=0;v && i<10;i++)h=(h^v[i])*16777619u;
    uint32_t sv=PG->sv_in&0x20u?sv_steps():0;
    for(uint32_t i=0;sv && i<16;i++)h=(h^sv_tool_state(sv,PG->sv_in>>6&1u,i+sv_half(sv)))*16777619u;   /* the step pads of a held tool */
    if(s->fake_src[2]==SV_PAINT_TAG && s->fake_src[1]==h)return stock?SV_STOCK:0u;
    s->fake_src[1]=h;s->fake_src[2]=SV_PAINT_TAG;
    return SV_OWNED;
}
static void abi3_sample_frame(struct state *s,uint8_t *leds)
{
    if (!s) return;
    /* The composite frame owner holds scheduler serialization through stock
     * rendering, this final overlay and presentation. */
    SUSPEND_ALL();
    if (!abi3_sample_owned(s)) goto done;
    uint32_t page;
    if(!abi3_sample_page(&page))goto done;
    uint32_t channel=pl_channel(rw(PL_R_CELL),A1_T);
    uint32_t sound=channel?PL_GET(channel,0):0;
    sv_sample_paint(s,page,sound,leds);
 done:
    RESUME_ALL();
}
#endif

/* The press decides its physical pad (bit (arg & 15): arg = pad - 16 + 16 x (page & 1)). On track 8's view the full
 * slot is computed in 32 bits from arg and the whole block byte; it selects (family slot & 15, algorithm slot >> 4)
 * only for arg <= 31 and slot < FM_SLOTS (32), which also requires block 0 (the note's block <= 3 is implied). Any
 * other press is inert: nothing reaches the stock press (no slot write, no audition, no held pad), and the pad's bit
 * is set so its release is swallowed as well. Every other press clears its pad's bit. */
uint32_t hook_sv_press(uint32_t obj, uint32_t pad, uint32_t vel, uint32_t d)
{
    volatile uint8_t *c = in_sram(obj, 0x58) ? ad_c8(rw(obj + 0x14)) : 0;
    uint16_t bit = (uint16_t)(1u << (pad & 15u));
    if (c) {
#if ENGINE_ABI3 && !FAR_PART
        if (sv_engine_pages()) {
            uint32_t page=0,sound=0;
            uint32_t result=pad<=31 && abi3_sample_page(&page)?
                engctl_sample_pad(region(),page,pad&15,PG->clear,&sound):1;
            /* Engine overlay gestures never enter stock pending-slot,
             * audition or long-press state. Both edges belong to this path. */
            PG->sv_mask|=bit;
            if (pad<=31 && result==2) {
                uint32_t selected=rw(obj+0x28);
                uint32_t channel=group(A1_T);
                if(in_sram(selected,0x14) && channel && abi3_stage_control(8,sound)) {
                    /* Same qualified setter as SDK channel writes. Reserve
                     * source8 first, then make PL_GET's live byte and the
                     * native saved-selection observer agree before ONSET. */
                    PARAM_SET(channel,0,sound);
                    *(volatile uint8_t *)OBS_SETP(selected,0)=(uint8_t)sound;
                    NOTIFY(selected);
                    abi3_sample_audition(pad&15u,vel,sound);
                    sv_sound(SV_SOUND_DOWN,sound);  /* with a step pad held, the stock entry (W3a) puts it on that step */
                } else engctl_feedback(TS_BUSY);
            } else if(result==4) {
                /* A step tool pad (kind 7): held until its release. No sound, no preview, no edit; a tap on a step
                 * pad while it is down is the tool's (hook_pad, sv_tool_tap). The tool is in `sound`. */
                abi3_sample_stop();
                PG->sv_in|=(uint8_t)(0x20u|(sound&1u)<<6|(pad&15u)<<1);
            } else if(result==3) {
                /* The bank PARAM was reserved by the successful atomic edit.
                 * Preview its current sound without selecting a new sound or
                 * staging that bank a second time. Pressure never enters here. */
                uint32_t channel=group(A1_T);
                const struct cre3_facts *facts=abi3_resident_facts();
                uint32_t selected=channel?PL_GET(channel,0):0xFFFFFFFFu;
                if(facts && (!facts->h[46] || selected<facts->h[46]))
                    abi3_sample_audition(pad&15u,vel,facts->h[46]?selected:0u);
                else engctl_feedback(TS_REFUSED);
            }
            return d;
        }
#else
        uint32_t blk = *(volatile uint8_t *)obs_el(rw(obj + 0x1C), 0), slot = pad + 32u * blk;
        if (pad > 31u || slot >= FM_SLOTS) {
            PG->sv_mask |= bit;
            return d;
        }
#endif
    }
    PG->sv_mask &= (uint16_t)~bit;
#else
/* The audition's note is sent from inside the stock function: setting C reads 0 for that one call (the value cell's
 * byte, no notify, restored right after; Main task, which is where the cell is read). */
uint32_t hook_sv_press(uint32_t obj, uint32_t pad, uint32_t vel, uint32_t d)
{
    volatile uint8_t *c = in_sram(obj, 0x58) ? ad_c8(rw(obj + 0x14)) : 0;
#endif
    uint8_t was = c ? *c : 0;
    if (was)
        *c = 0;
    uint32_t r = SV_PRESS(obj, pad, vel, d);
    if (was)
        *c = was;
    return r;
}

#if FM_BANKVIEW
/* The release of an inert press is swallowed (any view of the Sample-view vtable, any page: the bit belongs to the
 * physical pad), so it can never end an earlier valid audition held on another pad. */
uint32_t hook_sv_rel(uint32_t obj, uint32_t pad, uint32_t c, uint32_t d)
{
#if ENGINE_ABI3 && !FAR_PART
    if((PG->sv_in&0x60u) && ((PG->sv_in>>1)&15u)==(pad&15u))abi3_sample_stop();   /* a preview or a held tool */
#endif
    uint16_t bit = (uint16_t)(1u << (pad & 15u));
    if (PG->sv_mask & bit) {
        PG->sv_mask &= (uint16_t)~bit;
        return d;
    }
#if ENGINE_ABI3 && !FAR_PART
    if (in_sram(obj,0x58) && ad_c8(rw(obj+0x14)) && sv_engine_pages()) {
        return d;
    }
#endif
    return SV_REL(obj, pad, c, d);
}
#endif

/* The step's note is written into the step's array; with C = 1 it is rewritten with the note cell, as C = 0 writes it
 * (the step's other fields do not depend on C). */
uint32_t hook_step_note(uint32_t obj, uint32_t pad, uint32_t c3, uint32_t d)
{
    uint32_t r = STEP_NEW(obj, pad, c3, d);
    volatile uint8_t *c = in_sram(obj, 0x28) ? ad_c8(rw(obj + 0x24)) : 0;
    uint32_t n = c && *c ? rw(obj + 0x10) : 0;
    if (in_sram(n, 0x14))
        STEP_SET(rw(obj + 0xC), pad, *(volatile uint8_t *)obs_el(n, 0), 0);
    return r;
}

/* 8: two more reads of setting C, each through the stock cell getter at a call site of its own; for track 8's cell
 * the getter returns a zero byte instead (nothing is written):
 *   hook_oct_c: "the selected track's view has octaves" (from track 8's value cell, element 0xC). With C = 1 the
 *     Up / Down arrows are dark and inert.
 *   hook_xv_c: entering (and leaving) the expanded Note view with the selected track's settings cell (the slice
 *     converter's, + 0x2C [track]) at C = 1 starts the slice select state: no pressed-pad light, the slice overlay. */
#define OBS_GET         ((fn4_t)0x0803FC59u)        /* cell getter (cell, i): element i of the current values */
#define RT_VT           0x080694B0u                 /* note router */

__attribute__((noinline)) static uint32_t ad_zero(void)
{
    uint32_t p;
    __asm__("adr %0, 1f\n\tb 2f\n\t.p2align 2\n1:\n\t.word 0\n2:" : "=r"(p));
    return p;
}

/* Track 8's settings cell in the slice converter (MIDI-in source -> router -> converter + 0x2C [7]); 0 if unknown. */
static uint32_t ad_st8(void)
{
    uint32_t p = rw(MIDI_ROOT);
    for (uint32_t i = 0, hop = 0; i < 4; i++, hop = i == 1 ? 0x24 : 4) {
        if (!in_sram(p, 0x28))
            return 0;
        p = rw(p + hop);
    }
    if (!in_sram(p, 0xA0) || rw(p) != RT_VT || !in_sram(rw(p + 0x9C), 8))
        return 0;
    uint32_t nm = rw(rw(p + 0x9C) + 4);
    if (!in_sram(nm, 0x30) || rw(nm) != NM_VT)
        return 0;
    uint32_t arr = rw(nm + 0x2C), stride = rw(nm + 0x24);
    return stride <= 0x100 && in_sram(arr + stride * A1_T, 4) ? rw(arr + stride * A1_T) : 0;
}

static uint32_t ad_c_get(uint32_t cell, uint32_t i, uint32_t q8)
{
    return a8() && i == 0xC && q8 && cell == q8 ? ad_zero() : OBS_GET(cell, i, 0, 0);
}

uint32_t hook_oct_c(uint32_t cell, uint32_t i, uint32_t c, uint32_t d) { return ad_c_get(cell, i, ad_qb8()); }
uint32_t hook_xv_c(uint32_t cell, uint32_t i, uint32_t c, uint32_t d) { return ad_c_get(cell, i, ad_st8()); }

uint32_t hook_mp_obs(uint32_t th, uint32_t obs, uint32_t bits, uint32_t d)
{
    uint32_t r = MP_OBS(th, obs, bits, d);
    ad_noslice_page(th - 8);
    return r;
}

/* 2: track 8's Start / Length lock lanes stay enabled. */
uint32_t hook_nm_obs(uint32_t th, uint32_t obs, uint32_t bits, uint32_t d)
{
    uint32_t r = NM_OBS(th, obs, bits, d), nm = th - 4;
    if (a8() && in_sram(nm, 0x60) && rw(nm) == NM_VT && *(volatile uint8_t *)(nm + 0x54 + A1_T) == 1) {
        uint32_t arr = rw(nm + 0x2C), stride = rw(nm + 0x24);
        if (stride <= 0x100 && in_sram(arr + stride * A1_T, 4) && obs == rw(arr + stride * A1_T))
            NM_LANES_ON(nm, A1_T, 0, 0);
    }
    return r;
}

/* 3: track 8's saved Start / Length are the live values (a held p-lock lane: its base and base LSB, as
 * hook_save_ser writes them), also when track 8 is slicing. For a track that is not slicing this rewrites the same
 * bytes. */
uint32_t hook_save_post(uint32_t a, uint32_t b, uint32_t c, uint32_t store, uint32_t e, uint32_t f)
{
    uint32_t P = f - 0x10u, ch = a8() && store_of(P) == store ? pl_channel(rw(P + 0x54), A1_T) : 0;
    struct plk *p = ch ? plk() : 0;
    if (p) {
        uint32_t buf = store + PL_SER_AT + PL_SER_LEN * A1_T;
        for (uint32_t k = 1; k <= 2; k++) {   /* lane 1 = params 7 / 14, lane 2 = params 8 / 15 */
            uint8_t v = p->slot[A1_T][k];
            pl_put(ch, 6 + k, buf, v & PL_LOCK ? v & 0x7Fu : PL_GET(ch, 6 + k) & 0x7Fu);
            pl_put(ch, 13 + k, buf, v & PL_LOCK ? PLX->lsb[A1_T][k - 1] : PL_GET(ch, 13 + k) & 0x7Fu);
        }
    }
#if FM_PATCH
    pg_fm_save(store);                        /* the FM view's pending macro deltas are in the saved slot */
#endif
#if ENGINE_ABI3 && !FAR_PART
    f3_save(store);                           /* FM 3: the sound page's pending knob deltas are in the saved sound */
#endif
    return SAVE_POST(a, b, c, store, e, f);
}
#else
#define AD_BARRIER(a)   ((void)0)
#endif

/* ---- the five note ring write sites ----------------------------------------------------------------------------- */

static void a1_ring(uint32_t *pair, uint32_t origin)
{
    struct a1 *a = a1();
    if (!a) {
        ORIG_RING(pair);
        return;
    }
#if ENGINE_ABI3
    if (!abi3_main_context()) {
        /* Existing stock caller owns the original ring/engine transaction.
         * No foreign context writes shared N or bypasses pending stock FIFO.
         * Unsupported backpressure is counted, never reclassified as CRE3. */
        if (Q0->busy || q0_stock_waiting(a)) { a->c_overflow++; return; }
        a->cons_ok=0;
        if (ring_free(a)) { ring_put(a,pair[0],pair[1]); a->c_direct++; }
        else a->c_overflow++;
        return;
    }
#endif
#if CORE0_SYNTH
    if (Q0->busy) {                           /* re-entered inside our own transaction (unreachable by inference: no
                                                 stock ring writer runs inside it); never lock or touch N here */
        Q0->c_reent++;
        return;
    }
#endif
    if (A_ENG(a) && vc_stock_ch7(pair[0])) {
        if (origin == O_SLOT) {               /* a sample-slot change on track 8 (exempt) */
            a->c_ch7_slot++;
            return;
        }
        a->c_unexpected++;                    /* an unhooked producer reached voice 7: published as is, and an off
                                                 also stops the synth as every forced off does */
        if (vc_kind(pair[0]) == VK_STOCK_OFF) {
            a->c_why[WHY_STOCK7]++;
            if (a->phase == PH_OPEN)
                issue_alloff(a);
            else
                a->c_gated++;
        }
    }
    put_n(a, pair[0], pair[1], 0);
}

void hook_ring_slot(uint32_t *pair) { a1_ring(pair, O_SLOT); }      /* sample-slot change */
void hook_ring_retrig(uint32_t *pair) { a1_ring(pair, O_RETRIG); }  /* retrigger forced off */
void hook_ring_on(uint32_t *pair) { a1_ring(pair, O_ON); }          /* note on */
void hook_ring_force(uint32_t *pair) { a1_ring(pair, O_FORCE); }    /* forced off */
void hook_ring_rel(uint32_t *pair) { a1_ring(pair, O_REL); }        /* release */

/* ---- voice table (Main task) ---------------------------------------------------------------------------------- */

static void table_reset(struct a1 *a)
{
    for (uint32_t v = 0; v < 4; v++)
        a->v[v].state = V_FREE, a->v[v].cut = 0, a->v[v].inst = 0, a->v[v].pub_at = 0;
#if AD_LIVE
    for (uint32_t v = 0; v < 4; v++)
        a->dl[v] = 0;
#endif
    for (uint32_t i = 0; i < NINST; i++)
        a->in[i].ser = 0;
    a->lane = 0;
#if CORE0_SYNTH
    Q0->sus = 0;
#endif
}

/* Every forced-off path: class-A ALL OFF (purges queued onsets issued before it; the DSP damps the voices and
 * cancels pending onsets). A project change also starts a new project epoch (queued onsets and patch entries of
 * the old one are purged here and filtered at publication) and publishes the patch after the ALL OFF. */
static void all_off(struct a1 *a, uint32_t why, uint32_t project)
{
#if ENGINE_ABI3
    if (!abi3_main_context()) {
        q0_abi3_defer(why==WHY_CHOKE?DEF_CHOKE:DEF_EDIT,project); return;
    }
#endif
#if ARP
    far_call(FAR_ARP_RESET, why | 0x100u, 0, 0, 0);   /* the arp's note; the set by reason (arp.c) */
#endif
#if CORE0_SYNTH
    REJ_CLEAR(a->phase != PH_OPEN);           /* a global boundary: no outstanding rejected press survives it
                                                 (CORE0_RECOVER: CLOSED drops survive a boundary while closed) */
#endif
    if (a->phase != PH_OPEN) {                /* closed / not yet open: the table is reset, nothing is published */
        a->c_gated++;
        a->c_why[why]++;
        table_reset(a);
        return;
    }
    uint32_t sem = eng_lock();
    if (project) {
#if ENGINE_ABI3
        c3p_latch(&a->producer);
#endif
        a->pepoch++;
        NQ_PURGE(a, 15, 1, 1, (uint16_t)(a->seq + 1));
    }
    voice_emit_alloff(a);
    if (project)
        voice_emit_patch(a);
    AD_BARRIER(a);                            /* the current attack/decay behind the ALL OFF, before later notes */
    a->reset_seen = a->reset_seq;
    eng_unlock(sem);
    table_reset(a);
    a->c_why[why]++;
}

/* Boot publication, project change (T1 generation at sites 1..3), admission recovery: before any table use. */
static void a1_sync(struct a1 *a)
{
    struct tm *t = tm();
    if (a->phase != PH_OPEN)                  /* closed: nothing of ours is published; the activation hooks open */
        return;
    if (t && t->gen != a->tm_gen) {
        a->tm_gen = t->gen;
        if (t->site != 0)
            all_off(a, WHY_PROJECT, 1);
    }
    if (a->reset_seen != a->reset_seq) {      /* written under the engine lock by recover() */
        uint32_t sem = eng_lock();
        a->reset_seen = a->reset_seq;
        eng_unlock(sem);
        table_reset(a);
    }
}

static int32_t setting(uint32_t off)
{
#if ENGINE_ABI3 && !FAR_PART
    /* Engines without an ARM poly switch retain their declared lane capacity;
     * a stale FM project toggle must not force them into the mono chord lane. */
    if(off==SR_POLY && !engctl_poly_mask())return 1;
#endif
    struct tm *t = tm();
    int32_t value=syn_rec_get(t ? t->rec[A1_T] : 0, off);
#if ENGINE_ABI3 && !FAR_PART
    if(off==SR_NPP) {
        uint32_t mask=engctl_poly_mask();
        if(!mask)return 1;
        if((!t || syn_rec_status(t->rec[A1_T])!=SYN_V1) ||
           !(mask&(1u<<((uint32_t)value-1))))return (int32_t)engctl_poly_default();
    }
#endif
    return value;
}

static uint32_t fold(int32_t p)
{
    while (p > 119)
        p -= 12;
    while (p < 0)
        p += 12;
    return (uint32_t)p;
}

#if SCALES
/* SCALES builds: the scale and key root are project-wide (scales.c: the sub-record at T1 block + 0x288,
 * falling back to this record's +6/+7 while it is unset); the scale table is synth_settings.h's, shared with the
 * sample tracks. Degree d of an n-note scale; the in-key chord stacks every other degree as before. */
#define CHORD_SCALE()   syn_scale_mask(sc_scale())
#define CHORD_ROOT()    ((int32_t)sc_root())
#define CHORD_DEGREES(m) syn_scale_size(m)
static uint32_t scale_semi(uint32_t mask, uint32_t i)
{
    return syn_scale_semi(mask, i);
}
#else
#define CHORD_SCALE()   ((uint32_t)setting(SR_SCALE))
#define CHORD_ROOT()    setting(SR_ROOT)
#define CHORD_DEGREES(m) 7u
static uint32_t scale_semi(uint32_t minor, uint32_t i)
{
    uint32_t d = i % 7, s;
    if (minor)
        s = d == 0 ? 0 : d == 1 ? 2 : d == 2 ? 3 : d == 3 ? 5 : d == 4 ? 7 : d == 5 ? 8 : 10;
    else
        s = d == 0 ? 0 : d == 1 ? 2 : d == 2 ? 4 : d == 3 ? 5 : d == 4 ? 7 : d == 5 ? 9 : 11;
    return 12 * (i / 7) + s;
}
#endif

/* Chord of the played note (modules/chord.c rules); returns the note count. */
#if STEP_CHORDS
static uint32_t chord(int32_t note, uint8_t *out, struct a1 *a, uint32_t src)
#else
static uint32_t chord(int32_t note, uint8_t *out)
#endif
{
#if ENGINE_ABI3 && !FAR_PART
    if(!engctl_chords()){out[0]=(uint8_t)fold(note);return 1;}
#endif
    uint32_t n = (uint32_t)setting(SR_NPP), minor = CHORD_SCALE();
    int32_t oct = 12 * setting(SR_OCTAVE);
    int32_t t[4] = {0, 0, 0, 0};
#if STEP_CHORDS                               /* a stashed step chord (playback, audition): its notes verbatim */
    uint32_t k = far_call(FAR_CHORD, (uint32_t)a, src, (uint32_t)&note, (uint32_t)t);
    if (k)
        n = k;
    else
#endif
    if (n >= 2) {
        if (setting(SR_INKEY)) {
            uint32_t rel = (uint32_t)(((note - CHORD_ROOT()) % 12 + 12) % 12), d = 0;
            for (uint32_t k = 0; k < CHORD_DEGREES(minor); k++)
                if (scale_semi(minor, k) <= rel)
                    d = k;                    /* the degree of the note, or the degree below it */
            for (uint32_t v = 0; v < n; v++)
                t[v] = (int32_t)(scale_semi(minor, d + 2 * v) - scale_semi(minor, d));
        } else {
            uint32_t ty = (uint32_t)setting(SR_TYPE);
            int32_t third = ty == 0 || ty == 4 ? 4 : ty == 1 || ty == 5 ? 3 : ty == 2 ? 2 : 5;
            t[1] = third;
            if (ty >= 4) {
                t[2] = n == 4 ? 7 : 10;
                t[3] = 10;
            } else {
                t[2] = 7;
                t[3] = 12;
            }
        }
        uint32_t vo = (uint32_t)setting(SR_VOICING);
        if (vo == 3)
            t[1] += 12;
        else
            for (uint32_t i = 0; i < vo; i++)
                t[i] += 12;
        for (uint32_t i = 1; i < n; i++)
            for (uint32_t j = i; j > 0 && t[j - 1] > t[j]; j--) {
                int32_t x = t[j];
                t[j] = t[j - 1];
                t[j - 1] = x;
            }
    } else {
        n = 1;
    }
    for (uint32_t v = 0; v < n; v++)
        out[v] = (uint8_t)fold(note + t[v] + oct);
    return n;
}

/* FREE = never used since the last ALL OFF, or killed (no DSP evidence is needed: a KILL or ALL OFF went first).
 * AGED = published at least AGE_TICKS ago (pub_at is TICK() | 1, so it can be one tick ahead of a press in the
 * same tick: signed compare). Aged voices are the first steal candidates; a steal always emits KILL first. */
static uint32_t is_free(const struct a1voice *x)
{
    return x->state == V_FREE;
}

static uint32_t is_aged(struct a1 *a, uint32_t v, uint32_t now)
{
    const struct a1voice *x = &a->v[v];
#if CORE0_SYNTH                               /* snapshot: a voice held at a sustain > 0 has no deadline */
    return x->state != V_FREE && x->pub_at && !(Q0->sus >> v & 1u) && (int32_t)(now - a->dl[v]) >= 0;
#elif AD_LIVE                                 /* the per-voice deadline from the attack + decay in force */
    return x->state != V_FREE && x->pub_at && (int32_t)(now - a->dl[v]) >= 0;
#else
    (void)a;
    return x->state != V_FREE && x->pub_at && (int32_t)(now - x->pub_at) >= (int32_t)AGE_TICKS;
#endif
}

/* free (lowest index) -> oldest released (cut first, then release serial) -> oldest held (onset serial); a sequencer
 * press takes its own oldest held voice before any pad or MIDI note. */
static uint32_t pick(struct a1 *a, uint32_t excl, uint32_t now, uint32_t src)
{
    int32_t best = -1;
#if ENGINE_ABI3
    uint32_t lanes=a->producer.lanes;
#else
    uint32_t lanes=4;
#endif
    for (uint32_t v = 0; v < lanes; v++)
        if (!(excl >> v & 1) && is_free(&a->v[v]))
            return v;
    for (uint32_t v = 0; v < lanes; v++)          /* aged candidates: the oldest onset first */
        if (!(excl >> v & 1) && is_aged(a, v, now) &&
            (best < 0 || ser_cmp(a->v[v].on_ser, a->v[best].on_ser) < 0))
            best = (int32_t)v;
    if (best >= 0)
        return (uint32_t)best;
    for (uint32_t v = 0; v < lanes; v++) {
        struct a1voice *x = &a->v[v];
        if ((excl >> v & 1) || x->state != V_REL)
            continue;
        if (best < 0)
            best = (int32_t)v;
        else {
            struct a1voice *b = &a->v[best];
            if (x->cut > b->cut || (x->cut == b->cut && ser_cmp(x->rel_ser, b->rel_ser) < 0))
                best = (int32_t)v;
        }
    }
    if (best >= 0)
        return (uint32_t)best;
#if SEQ_POLY
    for (uint32_t pass = src == SRC_SEQ ? 0 : 1; best < 0 && pass < 2; pass++)
        for (uint32_t v = 0; v < lanes; v++) {
            if (excl >> v & 1 || (!pass && a->v[v].src != SRC_SEQ))
                continue;
            if (best < 0 || ser_cmp(a->v[v].on_ser, a->v[best].on_ser) < 0)
                best = (int32_t)v;
        }
#else
    (void)src;
    for (uint32_t v = 0; v < lanes; v++) {
        if (excl >> v & 1)
            continue;
        if (best < 0 || ser_cmp(a->v[v].on_ser, a->v[best].on_ser) < 0)
            best = (int32_t)v;
    }
#endif
    return (uint32_t)best;
}

static struct a1inst *inst_of(struct a1 *a, uint32_t ser)
{
    for (uint32_t i = 0; i < NINST; i++)
        if (ser && a->in[i].ser == ser)
            return &a->in[i];
    return 0;
}

static struct a1inst *inst_new(struct a1 *a)
{
    struct a1inst *best = 0;
    for (uint32_t i = 0; i < NINST; i++)
        if (!a->in[i].ser)
            return &a->in[i];
    for (uint32_t i = 0; i < NINST; i++)    /* full: drop the oldest record that owns no voice */
        if (!a->in[i].mask && (!best || ser_cmp(a->in[i].ser, best->ser) < 0))
            best = &a->in[i];
    a->c_lost_inst++;
    return best ? best : &a->in[0];
}

static void a1_press(struct a1 *a, uint32_t src, int32_t note, uint32_t vel)
{
#if ENGINE_ABI3
    if (!abi3_main_context()) { q0_rej_drop(src,note); return; }
#endif
#if ARP
    src = ARP_TAG(src);
    uint8_t port = ARP_P->port;               /* this press's router port (hook_ron); restored below */
#endif
    Q0_FLUSH(a);                              /* deferred boundaries first: never applied to a later note */
    a1_sync(a);
    if (a->phase != PH_OPEN) {                /* activation: admission closed (dropped, counted) */
        a->c_pre_enable++;
#if CORE0_RECOVER
        q0_rej_drop(src, note);               /* recorded, so its late off is swallowed after the reopen */
#endif
        return;
    }
    uint8_t out[4], notes[4] = {0, 0, 0, 0};
#if STEP_CHORDS
    uint32_t n = chord(note, out, a, src), now = TICK();
#if ARP                                       /* arp on: the press's notes join the held set (arp.c), or the press is
                                                 refused there (bulk / quarantine, recorded); nothing sounds now */
    ARP_P->port = port;                       /* again after the deferred work above: a nested press there (a busy
                                                 callback) overwrote it */
    if (far_call(FAR_ARP_IN, src | n << 8 | vel << 16, (uint32_t)note, (uint32_t)out, 0))
        return;
#endif
#else
    uint32_t n = chord(note, out), now = TICK();
#endif
#if PAD_POLY                                  /* pads join MIDI: true pad chords with POLY on (master 2026-10-21); the
                                                 sequencer's single-note steps too (a step's gate ends it, the next
                                                 step does not cut it); chord steps keep the lane */
#if ARP                                       /* the arp's notes follow POLY too: tails ring (on) or cut (off) */
    uint32_t poly = (src == SRC_MIDI || src == SRC_PAD || src == SRC_ARP || (SEQ_POLY && src == SRC_SEQ)) && n == 1 &&
                    setting(SR_POLY);
#else
    uint32_t poly = (src == SRC_MIDI || src == SRC_PAD || (SEQ_POLY && src == SRC_SEQ)) && n == 1 && setting(SR_POLY);
#endif
#else
    uint32_t poly = src == SRC_MIDI && n == 1 && setting(SR_POLY);
#endif
    uint32_t sem = eng_lock();
#if CORE0_SYNTH
    if (Q0->bulk || Q0->rej_quar) {           /* inside a bulk SHI interval, or in rejection quarantine: refused */
        if (Q0->bulk)
            Q0->c_bulk_drop++;
        q0_rej_add(src, note);                /* its off must not release an older instance */
        eng_unlock(sem);
        return;
    }
#elif AD_LIVE
    ad_service(a, ad_read(a), AD_NOTE);       /* changed values always go ahead of this note */
#endif
    if (!voice_onset_room(a, n)) {               /* dropped before allocation: the table is untouched */
        a->c_drop_on++;
#if CORE0_SYNTH
        q0_rej_add(src, note);
#endif
        eng_unlock(sem);
        return;
    }
#if CORE0_SYNTH
    q0_rej_accept(src, note);                 /* accepted: every older rejection of this pitch is superseded */
#endif
    struct a1inst *in = inst_new(a);
    uint32_t ser = ++a->serial;
    if (!ser)
        ser = ++a->serial;                    /* 0 means "none" */
    uint32_t cutm = 0, killm = 0, mask = 0;
    if (!poly) {                              /* chord-mono lane: the previous lane instance is replaced */
        for (uint32_t v = 0; v < 4; v++) {
            struct a1voice *x = &a->v[v];
            if (a->lane && x->inst == a->lane && !is_free(x)) {
                if (x->state == V_HELD)
                    x->rel_ser = ++a->serial;
                x->state = V_REL;
                x->cut = 1;
                cutm |= 1u << v;
            }
        }
        struct a1inst *old = inst_of(a, a->lane);
        if (old)
            old->mask = 0;
        a->lane = ser;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint32_t v = pick(a, mask, now, src);
        struct a1voice *x = &a->v[v];
        struct a1inst *own = x->state == V_HELD ? inst_of(a, x->inst) : 0;
        if (own && own != in)
            own->mask &= (uint8_t)~(1u << v);   /* stolen */
        if (!is_free(x))
            killm |= 1u << v;                 /* every steal (aged, released or held): KILL(v, gen) before the ONSET */
        x->state = V_HELD;
        x->cut = 0;
        x->inst = ser;
        x->src = (uint8_t)src;
        x->note = out[i];
        x->on_ser = ++a->serial;
        x->pub_at = 0;
        notes[v] = out[i];
        mask |= 1u << v;
    }
    in->ser = ser;
    in->src = (uint8_t)src;
    in->root = (uint8_t)(note & 0x7F);
    in->mask = (uint8_t)mask;
#if ARP
    in->port = (uint8_t)port;                 /* whether its on went to MIDI out (issue #45) */
#endif
    cutm &= ~mask;
    if (cutm | killm) {                       /* one merged KILL: stolen voices and cut voices the chord did not take;
                                                 published before the ONSET (P before N) with the mirror gens */
        voice_emit_kill(a, cutm | killm);
        for (uint32_t v = 0; v < 4; v++)
            if (cutm >> v & 1)
                a->v[v].state = V_FREE, a->v[v].cut = 0;
    }
#if CORE0_SYNTH                               /* after the KILL boundary (its purge tidies orphan groups): the press's
                                                 envelope group (if changed), then its ONSETs with the Tune snapshot */
#if !ENGINE_ABI3
    Q0->busy |= B_HOLD;                       /* the group and the ONSETs go out together (one hold if they fit) */
    ad_service(a, ad_read(a), AD_NOTE);
#if CORE0_TONE
    q0_tone(a, q0_tone_read(), TONE_NOTE);    /* changed tone values go ahead of the note (pacing exception) */
#endif
    Q0->busy &= (uint8_t)~B_HOLD;
#endif
    voice_emit_onset_t(a, mask, notes, vel, q0_tune());
#else
    voice_emit_onset(a, mask, notes, vel);
#endif
    eng_unlock(sem);
}

/* The newest unreleased instance with this source and root releases (no command under the AD). */
#if CORE0_SYNTH
/* An off bound at its arrival (core0feed.c, press ownership): the newest instance of src / note whose serial is not
 * newer than snap, the value of a->serial when the off arrived. */
static void a1_release_at(struct a1 *a, uint32_t src, int32_t note, uint32_t snap)
{
#if ARP                                       /* an off of a press the arp holds (direct or staged and replayed) */
    if (far_call(FAR_ARP_OFF, src, (uint32_t)note, snap, 0))
        return;
#endif
    a1_sync(a);
    struct a1inst *best = 0;
    for (uint32_t i = 0; i < NINST; i++) {
        struct a1inst *in = &a->in[i];
        if (in->ser && in->src == src && in->root == (uint8_t)(note & 0x7F) && ser_cmp(in->ser, snap) <= 0
                && (!best || ser_cmp(in->ser, best->ser) > 0))
            best = in;
    }
    if (!best) {
        a->c_stale_off++;
        return;
    }
    uint32_t sem = eng_lock();
    q0_release_voices(a, best->mask, best->ser);
    best->ser = 0;
    ad_drain(a);
    eng_unlock(sem);
}

static void a1_release(struct a1 *a, uint32_t src, int32_t note)
{
#if ENGINE_ABI3
    if (!abi3_main_context()) { q0_abi3_defer(DEF_STOP,1); return; }
#endif
#if ARP
    src = ARP_TAG(src);
#endif
    Q0_FLUSH(a);                              /* older staged offs (each already bound at its arrival) go first */
    if (q0_rej_off(src, note)) {              /* decided now: the off of a rejected press is swallowed */
        a->c_stale_off++;
        return;
    }
    a1_release_at(a, src, note, a->serial);
}
#else
static void a1_release(struct a1 *a, uint32_t src, int32_t note)
{
#if ENGINE_ABI3
    if (!abi3_main_context()) { c3p_latch(&a->producer); return; }
#endif
    Q0_FLUSH(a);                              /* an older staged off resolves before this one */
    a1_sync(a);
    struct a1inst *best = 0;
    for (uint32_t i = 0; i < NINST; i++) {
        struct a1inst *in = &a->in[i];
        if (in->ser && in->src == src && in->root == (uint8_t)(note & 0x7F) && (!best || ser_cmp(in->ser, best->ser) > 0))
            best = in;
    }
    if (!best) {
        a->c_stale_off++;
        return;
    }
    for (uint32_t v = 0; v < 4; v++) {
        struct a1voice *x = &a->v[v];
        if ((best->mask >> v & 1) && x->inst == best->ser && x->state == V_HELD) {
            x->state = V_REL;
            x->rel_ser = ++a->serial;
        }
    }
    best->ser = 0;
}
#endif

/* ---- hooks: the tap -------------------------------------------------------------------------------------------- */

static int32_t tap_source(struct a1 *a, uint32_t port, uint32_t lr)
{
    uint32_t ours = lr >= A1_PATCH_START && lr < A1_PATCH_END;
    if (!a)
        return -1;
    if (port == A1_T)
        return ours ? SRC_MODULE : SRC_PAD;
    if (port == 0x08u + A1_T)
        return SRC_SEQ;
    if (port == 0x10u + A1_T)
        return SRC_MIDI;
    if (port == 0x18u + A1_T && !a->depth)
        return ours ? SRC_MODULE : SRC_OTHER;
    return -1;
}

#if ARP
/* The router's pass-through for calls the tap does not take; skips the stock MIDI-out leg of a press or off the arp
   took (ARP_OUT_SKIP). Out of line: the hooks' pass-through stays a tail call (inline it costs about 150 bytes). */
static __attribute__((noinline)) uint32_t arp_pass_ron(uint32_t r, uint32_t n12, uint32_t vel, uint32_t port,
                                                       uint32_t a5)
{
    return ARP_OUT_SKIP(port, TOOK_ON) ? 0 : ROUTER_ON(r, n12, vel, port, a5);
}

static __attribute__((noinline)) uint32_t arp_pass_roff(uint32_t r, uint32_t n12, uint32_t port, uint32_t a4)
{
    return ARP_OUT_SKIP(port, TOOK_OFF | TOOK_RETRIG) ? 0 : ROUTER_OFF(r, n12, port, a4);
}
#endif

#if ARP
/* A note event inside our transaction (busy): staged or swallowed as before. An off that is not swallowed gets its
 * MIDI-out decision now, because the stock MIDI-out leg runs at once: staged (bound to the press held now by the
 * serial snapshot), from the owner the replay will find; past a full stage list (a Stop deferred), applied to the
 * arp now and the arp's set reset by that Stop (far_arp_off, ARP_OFF_BUSY with the stage count before). A swallowed off (a rejected press: its echoed on
 * was sent) and a press keep took = 0. */
__attribute__((noinline)) static void arp_reent(struct a1 *a, uint32_t src, int32_t note, uint32_t vel)
{
    uint32_t k = a->c_stale_off, n = Q0->noff;
    q0_reent_note(a, src, note, vel);
    if (vel || a->c_stale_off == k)           /* a press while busy (vel in bits 16..22): not taken, its stock on is
                                                 sent; the arp's holders of the pitch learn it and its retrigger off
                                                 is decided */
        far_call(FAR_ARP_OFF, src | vel << 16, (uint32_t)note, n, ARP_OFF_BUSY);
}
#endif

#if ENGINE_ABI3
/* T3: 1 when the newest sequencer press of this router note still owns a held voice: the note the stock player is about to
 * retrigger is really sounding (a step of another pitch, a pad or a steal since then took its lane: it is not). */
static uint32_t tie_held(struct a1 *a, uint32_t n12)
{
    struct a1inst *best = 0;
    for (uint32_t i = 0; i < NINST; i++) {
        struct a1inst *in = &a->in[i];
        if (in->ser && in->src == SRC_SEQ && in->root == (uint8_t)((n12 - 12u) & 0x7Fu) && (!best || ser_cmp(in->ser, best->ser) > 0))
            best = in;
    }
    for (uint32_t v = 0; best && v < 4; v++)
        if ((best->mask >> v & 1u) && a->v[v].inst == best->ser && a->v[v].state == V_HELD)
            return 1;
    return 0;
}

/* T3 (hook_seqstep arms a->tie): 1 for the sequencer off and then the sequencer on of the armed pitch, once each, which the
 * tap does not take. The off is taken only while that pitch holds a voice (tie_held); else the armed state ends and both events
 * go as before. Main task. */
static uint32_t tie_take(struct a1 *a, uint32_t src, uint32_t n12, uint32_t on)
{
    if (src != SRC_SEQ || (a->tie & 0x3FFu) != ((on ? 0x300u : 0x100u) | (n12 & 0xFFu)))
        return 0;
    if (!on && !tie_held(a, n12)) {
        a->tie = 0;
        return 0;
    }
    a->tie = on ? 0u : (uint16_t)(a->tie | 0x200u);
    return 1;
}

/* T3, a release left over by hook_seqstep (bit 10 set, bits 0..7 the router note): the retrigger off was taken (tie_take) and the
 * stock never sent its on, so the engine note would stay held with nothing left to release it. This releases that pitch the way
 * hook_roff does. It runs first in hook_ron and hook_roff, so no later router event sees the old note, and in hook_a1_tick when
 * none comes. hook_seqstep (far) cannot call the allocator, so it only leaves the mark. Main task. */
__attribute__((noinline)) static void tie_flush(struct a1 *a)
{
    if (!(a->tie & 0x400u))
        return;
    uint32_t n12 = a->tie & 0xFFu;
    a->tie = 0;
#if CORE0_SYNTH
    if (Q0->busy)
#if ARP
        arp_reent(a, SRC_SEQ, (int32_t)n12 - 12, 0);
#else
        q0_reent_note(a, SRC_SEQ, (int32_t)n12 - 12, 0);
#endif
    else
#endif
        a1_release(a, SRC_SEQ, (int32_t)n12 - 12);
}
#else
#define tie_take(a, src, n12, on) 0u
#define tie_flush(a) ((void)0)
#endif

uint32_t hook_ron(uint32_t r, uint32_t n12, uint32_t vel, uint32_t port, uint32_t a5)
{
    struct a1 *a = a8();
    if (a)
        tie_flush(a);
    int32_t src = tap_source(a, port, (uint32_t)__builtin_return_address(0));
    if (src < 0)
#if ARP
        return arp_pass_ron(r, n12, vel, port, a5);
#else
        return ROUTER_ON(r, n12, vel, port, a5);
#endif
    a->c_tap[src]++;
#if ARP                                       /* this event's MIDI-out leg is sent unless the arp takes it now: no
                                                 earlier event's decision applies (a refused, dropped, swallowed or
                                                 staged event writes no decision) */
    ARP_P->took = 0;
    ARP_P->port = (uint8_t)port;
#endif
#if CORE0_SYNTH
    if (tie_take(a, (uint32_t)src, n12, vel & 0x7F))
        ;                                     /* T3: the tied on is not a new press for the engine */
    else if (Q0->busy)                        /* inside our transaction: no lock, no N (press dropped, off staged) */
#if ARP
        arp_reent(a, (uint32_t)src, (int32_t)n12 - 12, vel & 0x7F);
#else
        q0_reent_note(a, (uint32_t)src, (int32_t)n12 - 12, vel & 0x7F);
#endif
    else
#else
    if (tie_take(a, (uint32_t)src, n12, vel & 0x7F))
        ;
    else
#endif
    if (vel & 0x7F)
        a1_press(a, (uint32_t)src, (int32_t)n12 - 12, vel & 0x7F);
    else
        a1_release(a, (uint32_t)src, (int32_t)n12 - 12);
    a->depth++;
    uint32_t ret = ROUTER_ON(r, n12, vel, port, a5);   /* original: recorder, MIDI out, LEDs, choke trigger */
    a->depth--;
    return ret;
}

uint32_t hook_roff(uint32_t r, uint32_t n12, uint32_t port, uint32_t a4)
{
    struct a1 *a = a8();
    if (a)
        tie_flush(a);
    int32_t src = tap_source(a, port, (uint32_t)__builtin_return_address(0));
    if (src < 0)
#if ARP
        return arp_pass_roff(r, n12, port, a4);
#else
        return ROUTER_OFF(r, n12, port, a4);
#endif
    a->c_tap[src]++;
#if ARP                                       /* this event's MIDI-out leg is sent unless the arp takes it now: no
                                                 earlier event's decision applies (a refused, dropped, swallowed or
                                                 staged event writes no decision) */
    ARP_P->took = 0;
#endif
#if CORE0_SYNTH
    if (tie_take(a, (uint32_t)src, n12, 0))
        ;                                     /* T3: the retrigger off of a tied step is not an off for the engine */
    else if (Q0->busy)
#if ARP
        arp_reent(a, (uint32_t)src, (int32_t)n12 - 12, 0);
#else
        q0_reent_note(a, (uint32_t)src, (int32_t)n12 - 12, 0);
#endif
    else
#else
    if (tie_take(a, (uint32_t)src, n12, 0))
        ;
    else
#endif
    a1_release(a, (uint32_t)src, (int32_t)n12 - 12);
    a->depth++;
    uint32_t ret = ROUTER_OFF(r, n12, port, a4);
    a->depth--;
    return ret;
}

/* Slice bypass: group 0x17 goes from the note-mode stage straight to its next stage, exactly as the non-slice path
 * does; the note is not replaced, no parameter is written. */
uint32_t hook_nm_on(uint32_t nm, uint32_t g, uint32_t note, uint32_t vel)
{
    struct a1 *a = a8();
    if (!a || g != A1_G)
        return NM_ON(nm, g, note, vel);
    a->c_nm_bypass++;
    uint32_t next = *(volatile uint32_t *)(nm + 0xC);
    return ((fn4_t)(*(volatile uint32_t *)*(volatile uint32_t *)next))(next, g, note, vel);
}

uint32_t hook_nm_off(uint32_t nm, uint32_t g, uint32_t note, uint32_t d)
{
    struct a1 *a = a8();
    if (!a || g != A1_G)
        return NM_OFF(nm, g, note, d);
    uint32_t next = *(volatile uint32_t *)(nm + 0xC);
    return ((fn4_t)(*(volatile uint32_t *)(*(volatile uint32_t *)next + 4)))(next, g, note, d);
}

/* Track 8's sample voice is never triggered: the tap owns its notes. */
uint32_t hook_eng_on(uint32_t e, uint32_t g, uint32_t note, uint32_t vel)
{
    struct a1 *a = a8();
    if (!a || g != A1_G)
        return ENG_ON(e, g, note, vel);
    a->c_eng_cut++;
    return 0;
}

uint32_t hook_eng_off(uint32_t e, uint32_t g, uint32_t note, uint32_t d)
{
    struct a1 *a = a8();
    if (!a || g != A1_G)
        return ENG_OFF(e, g, note, d);
    a->c_eng_cut++;
    return 0;
}

#if AD_LIVE
/* Stop / mute and MIDI CC 123 (AD build): sounding synth notes play out their attack and
 * decay, as the sample tracks do. Every word the DSP has (class-A ALL OFF, KILL, the stock channel-7 forced off)
 * damps, so nothing is published: onsets of ours still queued in N (issued before this point) are purged, every
 * held voice is released and every instance record ends (later offs are stale). Voices with a published onset keep
 * their state, generation mirror and deadline: they are never FREE while the DSP may still run them, so their
 * reuse is still an ordered KILL -> ONSET. A voice whose onset was purged never reached the DSP (a steal's KILL
 * stays pending in P): FREE. An onset already in the ring cannot be withdrawn and starts, then decays. Closed:
 * as all_off (table reset, nothing published). */
#if CORE0_SYNTH
static void release_all(struct a1 *a, uint32_t why)
{
#if ENGINE_ABI3
    if (!abi3_main_context()) { q0_abi3_defer(why==WHY_STOP?DEF_STOP:DEF_CC123,0); return; }
#endif
#if ARP
    far_call(FAR_ARP_RESET, why, 0, 0, 0);       /* Stop / mute: sequencer entries; CC 123: all */
#endif
    REJ_CLEAR(a->phase != PH_OPEN);
    if (a->phase != PH_OPEN) {
        all_off(a, why, 0);
        return;
    }
                                              /* Stop / mute / CC 123: the 0.1.1 cancellation of
                                                 unpublished onsets (and their orphan groups), then a generation-matched
                                                 RELEASE for every held voice whose ONSET is PROD-published */
    uint32_t sem = eng_lock();
    uint16_t b = (uint16_t)(a->seq + 1);
    NQ_PURGE(a, 15, 0, 0, b);
    a->seq = b;
    uint32_t held = 0;
    for (uint32_t v = 0; v < 4; v++) {
        struct a1voice *x = &a->v[v];
        if (x->state == V_FREE)
            continue;
        if (!x->pub_at)
            x->state = V_FREE, x->cut = 0, x->inst = 0, a->dl[v] = 0;
        else if (x->state == V_HELD)
            held |= 1u << v;
    }
    q0_release_voices(a, held, 0);
    for (uint32_t i = 0; i < NINST; i++)
        a->in[i].ser = 0;
    ad_drain(a);
    eng_unlock(sem);
    a->c_why[why]++;
}
#else
static void release_all(struct a1 *a, uint32_t why)
{
    if (a->phase != PH_OPEN) {
        all_off(a, why, 0);
        return;
    }
    uint32_t sem = eng_lock();
    uint16_t b = (uint16_t)(a->seq + 1);
    nq_purge(a, 15, 0, b);
    a->seq = b;
    for (uint32_t v = 0; v < 4; v++) {
        struct a1voice *x = &a->v[v];
        if (x->state == V_FREE)
            continue;
        if (!x->pub_at) {
            x->state = V_FREE, x->cut = 0, x->inst = 0, a->dl[v] = 0;
        } else if (x->state == V_HELD) {
            x->state = V_REL;
            x->rel_ser = ++a->serial;
        }
    }
    for (uint32_t i = 0; i < NINST; i++)
        a->in[i].ser = 0;
    eng_unlock(sem);
    a->c_why[why]++;
}
#endif
#define SOFT_OFF(a, why) release_all(a, why)
#else
#define SOFT_OFF(a, why) all_off(a, why, 0)
#endif

/* Forced off of group 0x17: Stop / mute = synth release (AD build) or ALL OFF; choke, sample edit = ALL OFF; other
 * groups unchanged. */
static uint32_t force(uint32_t g, uint32_t why)
{
    struct a1 *a = a8();
    if (!a || (g & 0xFF) != A1_G)
        return FORCE_OFF(g);
#if ENGINE_ABI3
    if (!abi3_main_context()) {
        q0_abi3_defer(why==WHY_STOP?DEF_STOP:why==WHY_CHOKE?DEF_CHOKE:DEF_EDIT,0); return 0;
    }
#endif
#if CORE0_SYNTH
    if (Q0->busy) {                           /* deferred to the next Main pass, never locked from here */
        Q0->defer |= (uint8_t)(why == WHY_STOP ? DEF_STOP : why == WHY_CHOKE ? DEF_CHOKE : DEF_EDIT);
        Q0->c_reent++;
        return 0;
    }
    Q0_FLUSH(a);
#endif
    a1_sync(a);
#if AD_LIVE
    if (why == WHY_STOP) {
        release_all(a, why);
        return 0;
    }
#endif
    all_off(a, why, 0);
    return 0;
}

uint32_t hook_fo_eng(uint32_t g) { return force(g, WHY_STOP); }      /* Stop / mute */
uint32_t hook_fo_choke(uint32_t g) { return force(g, WHY_CHOKE); }   /* choke */
uint32_t hook_fo_edit(uint32_t g) { return force(g, WHY_EDIT); }     /* sample edit */

/* MIDI CC 123 on track 8's channel: the original sends one off per held-pitch bit, which cannot release duplicates. */
uint32_t hook_midi_alloff(uint32_t midi_in, uint32_t g, uint32_t c, uint32_t d)
{
    struct a1 *a = a8();
#if ENGINE_ABI3
    if (a && (g&255u)==A1_G && !abi3_main_context()) {
        q0_abi3_defer(DEF_CC123,0); return MIDI_ALLOFF(midi_in,g,c,d);
    }
#endif
#if CORE0_SYNTH
    if (a && (g & 0xFF) == A1_G && Q0->busy) {
        Q0->defer |= DEF_CC123;
        Q0->c_reent++;
    } else
#endif
    if (a && (g & 0xFF) == A1_G) {
        Q0_FLUSH(a);
        a1_sync(a);
        SOFT_OFF(a, WHY_CC123);
    }
    return MIDI_ALLOFF(midi_in, g, c, d);
}

/* ---- activation handshake ---------------------------------------------------------------------------------------
 * Load entry (DSP load, mode 0 or 1): close admission, discard our queue, reconcile the mirror (the stream replays
 * zeros). Mode-0 ready tail: the
 * boot ALL OFF as the FIRST ordered synth ring entry, then the ENABLE write (a render gate, not a command gate), then
 * the Main loop opens admission on its next pass. Mode 1 never enables. */

static void a1_close(struct a1 *a)
{
#if ENGINE_ABI3
    if (!abi3_main_context()) { q0_abi3_defer(DEF_CLOSE,1); return; }
#endif
#if CORE0_SYNTH
    REJ_CLEAR(1);                             /* CORE0_RECOVER: CLOSED drops survive the close (late-off gate) */
#endif
    uint32_t sem = eng_lock();
#if ENGINE_ABI3
    q0_abi3_flush(a);
#else
    for (uint32_t i = 0; i < a->nq_n;) {      /* nothing of ours crosses a DSP load; other entries stay */
        uint32_t k = nq_at(a, i)->kind;
        if (K_OURS(k))
            nq_del(a, i);
        else
            i++;
    }
#endif
    a->pq_alloff = a->pq_kill = 0;
    for (uint32_t v = 0; v < 4; v++)
        a->gen[v] = 0;
    a->cons_ok = 0;
    a->phase = PH_CLOSED;
#if AD_LIVE
    a->ad_pub = a->ad_iss = a->ad_want = AD_DEFAULT;  /* a mode-0 load restores the DSP's defaults */
    a->ad_ok = 0;
#endif
#if CORE0_SYNTH                               /* and so does an epoch reset (S 64, R 0) */
    Q0->sr_pub = Q0->sr_iss = Q0->sr_want = SR_DEFAULT;
#if CORE0_TONE && !ENGINE_ABI3
    Q0->tone_pub = Q0->tone_iss = TONE_NONE;  /* the DSP's tone caches do not survive a load or an epoch */
    Q0->tone_ok = 0;
#endif
#endif
    eng_unlock(sem);
    table_reset(a);
}

#if !CORE0_ONLY
/* X:2E70 <- 1 on core 1 through the DSP word writer, under the bus semaphore, with the global (not per-core) address
 * cache invalidated before and after. Never the locking writer from here (deadlock), never SuspendAll around the
 * blocking transport, never a DSP read. */
static void a1_enable_write(void)
{
    SEM_TAKE(BUS_SEM);
    *(volatile uint32_t *)BUS_CACHE = CACHE_NONE;
    XY_WRITE_BODY(SYNTH_CORE, 1u << 8, X_ENABLE, 0);
    *(volatile uint32_t *)BUS_CACHE = CACHE_NONE;
    uint32_t cell = BUS_SEM;
    SEM_GIVE(&cell);
}

/* ARMED -> ENABLED once the boot ALL OFF is in the ring (immediately in the ready hook unless the ring was full of
 * other entries; then the Main loop finishes it, counted as late). */
static void a1_activate(struct a1 *a)
{
    uint32_t sem = eng_lock();
    ad_drain(a);
    uint32_t published = a->phase == PH_ARMED && !a->pq_alloff;
    if (published)
        a->phase = PH_ENABLED;
    eng_unlock(sem);
    if (published) {
        a1_enable_write();
        a->c_enable++;
    }
}
#endif

static uint32_t dsp_load(uint32_t mode, uint32_t r1, uint32_t r2, uint32_t r3)
{
    struct a1 *a = a1();
#if CORE0_SYNTH
    if (a) {
        q0_close();                           /* no queue access from here until the next ready header and ACK */
#if CORE0_BULK_EXCLUDE
        Q0->excl = 0;                         /* a DSP load re-copies the instrument's tables: the path may reopen */
#if CORE0_RECOVER
        Q0->rf &= (uint8_t)~(RF_RINIT | RF_SEEN | RF_TX | RF_LATE | RF_POST);   /* no reinit attempt (nor its
                                                                         post-init check) survives a DSP load; the
                                                                         late-acceptance warning ends with it */
#if CORE0_RECOVER_TIMING
        Q0->c_init_late = 0;
#endif
#endif
#if CORE0_BENCH
        Q0->bst = 0;                          /* not yet OPEN since this load: the startup rule applies again */
#endif
#endif
        if (Q0->busy)
            Q0->defer |= DEF_CLOSE;           /* inside our transaction: the purge waits for the next Main pass */
        else
            a1_close(a);
#if ENGINE_OPT
        a->eng = mode ? 0u : ENGINE_FLASH;    /* the flash stream's engine; a card send overrides it */
#endif
#if ENGINE_PACK
        struct eo *e = eo();
        if (e) {                              /* every DSP load starts a new resident lifecycle */
            e->rgen++;
            e->r_pair = mode || !ENGINE_FLASH ? R_STOCK : R_ENGINE;   /* the send hook makes it the candidate */
            e->r_kind = e->r_pair == R_ENGINE ? 1u : 0u;
            e->r_crc = 0;
            e->r_fault = 0;
            if (!(e->fl & EF_OWN))
                e->sel = SEL_STOCK;           /* a factory load: always the stock pair, never an armed candidate */
            a->eng = 0;                       /* pub follows the pack transaction's publish only */
#if ENGINE_FLASH
            a->eng = mode ? 0u : ENGINE_FLASH;
#endif
        }
#endif
        a->c_load++;
    }
#else
    if (a) {
        a1_close(a);
        a->c_load++;
    }
#endif
    return ORIG_DSPLOAD(mode, r1, r2, r3);
}

#if ENGINE_PACK
/* Refuse and count a DSP load outside the active pack transaction before it sends DSP traffic.
 * The load wrappers also unwind their caller when this guard refuses the load. */
static uint32_t ep_foreign_load(void)
{
    struct eo *e = eo();
    if (!e || e->phase == EP_IDLE || (e->fl & EF_OWN))
        return 0;
    e->busy++;
    return 1;
}

#if DSP_C0_LZ
static uint32_t c0lz_failed(void);       /* carddsp.c, included after notetap.c */
#endif

/* Mode-0 load wrapper: report an aborted ready-line wait or a refused load so the assembly hook
 * can unwind its caller instead of continuing initialization. */
static uint32_t __attribute__((used, noinline)) dsp_load0_c(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3)
{
#if DSP_C0_LZ
    if (!region())
        return 1;                            /* no owned decoder reservation: unwind before DSP traffic */
#endif
    if (ep_foreign_load())
        return 1;
    dsp_load(r0, r1, r2, r3);
    struct eo *e = eo();
#if DSP_C0_LZ
    if (c0lz_failed())
        return 1;
#endif
    return e && (e->fl & EF_ABORT);
}

/* Mode-1 load wrapper: a refused load requests an immediate return from the caller. */
static uint32_t __attribute__((used, noinline)) dsp_load1_c(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3)
{
#if DSP_C0_LZ
    if (!region())
        return 1;                            /* no owned decoder reservation: unwind before DSP traffic */
#endif
    if (ep_foreign_load())
        return 1;
    dsp_load(r0, r1, r2, r3);
#if DSP_C0_LZ
    if (c0lz_failed())
        return 1;
#endif
    return 0;
}

__attribute__((naked)) uint32_t hook_dsp_load1(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3)
{
    __asm__ volatile(
        "push {r4, lr}\n\t"
        "bl dsp_load1_c\n\t"
        "cbnz r0, 1f\n\t"
        "pop {r4, pc}\n"
        "1: pop {r4, lr}\n\t"
        "pop {r3, r4, r5, pc}");            /* the mode switch's frame: back to its caller */
}

__attribute__((naked)) uint32_t hook_dsp_load0(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3)
{
    __asm__ volatile(
        "push {r4, lr}\n\t"
        "bl dsp_load0_c\n\t"
        "cbnz r0, 1f\n\t"
        "pop {r4, pc}\n"
        "1: pop {r4, lr}\n\t"
        "pop {r4, pc}");                    /* unwind the caller's frame after an aborted or refused load */
}
#else
uint32_t hook_dsp_load0(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3) { return dsp_load(r0, r1, r2, r3); }
uint32_t hook_dsp_load1(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3) { return dsp_load(r0, r1, r2, r3); }
#endif

uint32_t hook_dsp_ready(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3)
{
    uint32_t ret = ORIG_TEMPO(r0, r1, r2, r3);          /* the original call completes first */
    struct a1 *a = a1();
#if CORE0_SYNTH                               /* ENABLE1 to core 1 as before; no class-A word on the old ring and no boot
                                                 ALL OFF; admission waits for the ready header and the epoch ACK */
    if (!a || Q0->busy)
        return ret;
    q0_close();
    a1_close(a);
#if ENGINE_PACK
    if (!eo_res_engine())                     /* the stock pair is resident: the queue stays CLOSED */
        return ret;
#else
    if (!A_ENG(a))                            /* ENGINE_OPT: no engine sent at this load: the queue stays CLOSED */
        return ret;
#endif
#if !ENGINE_ABI3
    ad_boot_default();
#endif
#if !CORE0_ONLY                               /* CORE0_ONLY: no ENABLE, no core-1 frame; c_enable stays 0 */
    a1_enable_write();
    a->c_enable++;
#endif
    Q0->ph = Q_HEADER;
    Q0->t_ph = Q0->t_poll = TICK();
    a->c_why[WHY_BOOT]++;
    return ret;
#endif
#if !CORE0_ONLY                               /* the 0.1.x core-1 activation (unreachable with CORE0_SYNTH; absent with
                                                 CORE0_ONLY, which retires a1_activate) */
    if (!a)
        return ret;
    a1_close(a);                              /* also covers a boot whose load entry was not seen */
#if AD_LIVE && !ENGINE_ABI3
    ad_boot_default();                        /* Main task, no lock held: the boot project's Length before its barrier */
#endif
    uint32_t sem = eng_lock();
    a->phase = PH_ARMED;                      /* before issuing: the CLOSED gate in ad_drain must not eat it */
    issue_alloff(a);                          /* the first ordered synth entry of this DSP load */
    voice_emit_patch(a);                      /* A1_PATCH=1 variant only: the fixed patch behind the ALL OFF */
    AD_BARRIER(a);                            /* AD_LIVE: the project's attack/decay behind the boot ALL OFF */
    a->tm_gen = tm() ? tm()->gen : 0;         /* the project in force is the one this ALL OFF covers */
    eng_unlock(sem);
    a->c_why[WHY_BOOT]++;
    a1_activate(a);
    if (a->phase != PH_ENABLED)
        a->c_late++;
    return ret;
#endif
}

#if ENGINE_ABI3
/* These three hooks replace transport vtable entries only in the ABI3
 * image. Original words: 683E4=080332ED,683E8=08033341,68408=08033365.
 * The pulse thunk receives transport+4, as the original this-adjust thunk does. */
static void q0_abi3_transport_event(uint32_t object,uint32_t play,uint32_t pulse_event)
{
    struct a1 *a=a1();
    if (!a || link(object,0)!=TRANSPORT_VT) return;
    uint32_t saved; __asm__ volatile("mrs %0, primask\ncpsid i":"=r"(saved)::"memory");
    uint32_t seq=link(object,8), raw=link(seq,0x20)&255u, running=(link(object,0x10)&255u)!=0;
    if (raw>=96) { c3p_latch(&a->producer); goto done; }
    uint32_t phase=Q0->tone_iss;
    if (play) { phase=0; Q0->tone_ok=1; }
    else if (pulse_event && running && Q0->tone_ok) phase=(phase+(raw+96u-Q0->t_tone)%96u)%768u;
    Q0->tone_iss=phase; Q0->t_tone=raw; Q0->tone_ok=1;
    CLK->transport=object;
    if (!pulse_event || (running && phase%24u==0))
        abi3_transport_capture(running,phase,play,abi3_main_context(),1);
 done:
    __asm__ volatile("msr primask, %0"::"r"(saved):"memory");
}
uint32_t hook_abi3_transport_start(uint32_t object,uint32_t mode,uint32_t c,uint32_t d)
{
    uint32_t before=link(object,0x10)&255u;
    uint32_t result=((fn4_t)0x080332EDu)(object,mode,c,d);
    if (mode<2 && !before && (link(object,0x10)&255u)) q0_abi3_transport_event(object,1,0);
    return result;
}
uint32_t hook_abi3_transport_stop(uint32_t object,uint32_t mode,uint32_t c,uint32_t d)
{
    uint32_t result=((fn4_t)0x08033341u)(object,mode,c,d);
    if (mode<2 && !(link(object,0x10)&255u)) q0_abi3_transport_event(object,0,0);
    return result;
}
uint32_t hook_abi3_transport_pulse(uint32_t adjust,uint32_t b,uint32_t c,uint32_t d)
{
    q0_abi3_transport_event(adjust-4,0,1); /* before notes observe this pulse */
    return ((fn4_t)0x08033365u)(adjust,b,c,d);
}
#endif

/* ---- Main loop and boot ---------------------------------------------------------------------------------------- */

#if CORE0_SYNTH
uint32_t hook_a1_tick(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3)
{
#if ENGINE_PACK && !FAR_PART && REMOTE_PACK_LOAD
    struct state *s = region();
    if (s)
        ep_remote_main(s);                  /* Main only, before queue/UI work; never from SysEx dispatch */
#endif
    struct a1 *a = a1();
#if FM_PATCH && !ENGINE_ABI3
    pg_fm_tick();                             /* the FM view's coalesced macro write (synthpage.c) */
#endif
    if (a && !Q0->busy) {
#if ENGINE_ABI3 && !FAR_PART
        abi3_sample_sync();
#endif
#if !ENGINE_ABI3
        ad_boot_default();
#endif
#if FM_BANKVIEW
        if (A_ENG(a)
#if ENGINE_PACK && PAGE030
            || PG->sv_in                     /* one final stock redraw after an engine is withdrawn */
#endif
        )
            sv_entry();                       /* track 8's Sample view opens on the selected base's page (no lock) */
#endif
#if CORE0_BENCH
        Q0->held = 0;                         /* a new Main pass: one queue write hold allowed (queue pacing) */
#endif
        q0_service(a);                        /* deferred work, header / ACK polls, recovery, bulk reconcile, refresh */
        a1_sync(a);
#if ENGINE_ABI3
        if (q0_abi3_user_ready(a)) {
            uint32_t values[26]; q0_abi3_sources(a,values);
            for (uint32_t id=0;id<26;id++) if (id!=15 && (a->producer.wanted&(1u<<id)))
                c3p_control(&a->producer,id,values[id]);
            if ((a->producer.wanted&(1u<<15)) && (a->producer.transport_pending ||
                !(a->producer.valid&(1u<<15)) || a->producer.issued[15]!=a->producer.transport_latest)) {
                uint32_t latest=a->producer.transport_latest;
                c3p_transport(&a->producer,latest>>23,latest&1023u,0,1,1);
            }
            q0_abi3_sync(a);
        }
        f3_main(a);                           /* FM 3: the store records to the engine, the query job, the sound page (fm3.c) */
#elif CORE0_TONE
        if (a->phase == PH_OPEN) {            /* M6..M8 knob, CC, p-lock, host_param: picked up on every Main pass */
            uint32_t want = q0_tone_read();
            if (want != Q0->tone_iss) {
                uint32_t sem = eng_lock();
                q0_tone(a, want, TONE_KNOB);
                eng_unlock(sem);
            }
        }
#endif
#if ENGINE_ABI3
        tie_flush(a);                         /* T3: a release hook_seqstep left behind, none of the router hooks came first */
#endif
        if (a->pq_alloff || a->pq_kill || a->nq_n) {
            uint32_t sem = eng_lock();
            a->cons_ok = 0;
            ad_drain(a);
            eng_unlock(sem);
        }
#if ARP && ENGINE_OPT
        far_call(FAR_ARP_TICK, (uint32_t)a, !A_ENG(a), 0, 0);   /* the write service always (tracks 1..4 need no
                                                                   engine); the arp only with one (b = no engine) */
#elif ARP
        far_call(FAR_ARP_TICK, (uint32_t)a, 0, 0, 0);  /* at most one arp off and one on (arp.c), no catch-up */
#endif
    }
    return ORIG_TX(r0, r1, r2, r3);
}
#else
uint32_t hook_a1_tick(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3)
{
    struct a1 *a = a1();
    if (a) {
        if (a->phase == PH_ARMED)             /* the ready hook found the ring full: finish ALL OFF -> ENABLE here */
            a1_activate(a);
        if (a->phase == PH_ENABLED) {         /* ENABLE written, bookkeeping done: admission opens */
            a->phase = PH_OPEN;
            a->booted = 1;
        }
#if AD_LIVE
        ad_boot_default();                    /* before a1_sync / ad_read: this pass already publishes it */
#endif
        a1_sync(a);
#if AD_LIVE
        if (a->phase == PH_OPEN) {            /* knob, CC, p-lock, host_param: picked up on every Main pass */
            uint32_t want = ad_read(a);
            if (want != a->ad_iss || want != a->ad_want) {
                uint32_t sem = eng_lock();
                ad_service(a, want, AD_KNOB);
                eng_unlock(sem);
            }
        }
#endif
        if (a->pq_alloff || a->pq_kill || a->nq_n) {     /* unlocked peek; re-checked inside drain */
            uint32_t sem = eng_lock();
            a->cons_ok = 0;                   /* time has passed: read the consumer again if needed */
            ad_drain(a);
            eng_unlock(sem);
        }
    }
    return ORIG_TX(r0, r1, r2, r3);
}
#endif

uint32_t hook_a1_boot(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3)
{
#ifdef A1_AT
    /* fixed block, zeroed by hook_boot: activated here (the Main task's first call), so every hook passes through
     * until then */
    SUSPEND_ALL();
    if (region()) {
        ((volatile struct a1 *)A1_AT)->magic = A1_MAGIC;
#if ENGINE_ABI3
        c3p_init(&((struct a1 *)A1_AT)->producer,0,4,0);
#endif
#if ENGINE_OPT
        ((volatile struct a1 *)A1_AT)->eng = ENGINE_FLASH;   /* the flash engine until the first DSP load */
#endif
    }
    RESUME_ALL();
#else
    volatile uint32_t *ctl = (volatile uint32_t *)HEAP_CTL;
    SUSPEND_ALL();
    uint32_t p = ctl[1];
    if (region() && !(p & 3) && p + A1_SIZE <= ctl[0]) {     /* heap bump allocation */
        ctl[1] = p + A1_SIZE;
        for (uint32_t i = 0; i < A1_SIZE; i += 4)
            *(volatile uint32_t *)(p + i) = 0;
        ((struct a1 *)p)->magic = A1_MAGIC;
        *(volatile uint32_t *)A1_PTR = p;
        *(volatile uint32_t *)A1_PTR_CHK = ~p;
    }
    RESUME_ALL();
#endif
    return ORIG_MAIN0(r0, r1, r2, r3);
}

#else /* SYNTH == 0: the profile without the synth keeps the hook symbols (if a build still lists the sites) as plain
         tail calls; the proper profile omits the tap sites and hooks altogether */

void hook_ring_slot(uint32_t *pair) { ORIG_RING(pair); }
void hook_ring_retrig(uint32_t *pair) { ORIG_RING(pair); }
void hook_ring_on(uint32_t *pair) { ORIG_RING(pair); }
void hook_ring_force(uint32_t *pair) { ORIG_RING(pair); }
void hook_ring_rel(uint32_t *pair) { ORIG_RING(pair); }
uint32_t hook_ron(uint32_t r, uint32_t n12, uint32_t vel, uint32_t port, uint32_t a5)
{
    return ROUTER_ON(r, n12, vel, port, a5);
}
uint32_t hook_roff(uint32_t r, uint32_t n12, uint32_t port, uint32_t a4) { return ROUTER_OFF(r, n12, port, a4); }
uint32_t hook_nm_on(uint32_t nm, uint32_t g, uint32_t note, uint32_t vel) { return NM_ON(nm, g, note, vel); }
uint32_t hook_nm_off(uint32_t nm, uint32_t g, uint32_t note, uint32_t d) { return NM_OFF(nm, g, note, d); }
uint32_t hook_eng_on(uint32_t e, uint32_t g, uint32_t note, uint32_t vel) { return ENG_ON(e, g, note, vel); }
uint32_t hook_eng_off(uint32_t e, uint32_t g, uint32_t note, uint32_t d) { return ENG_OFF(e, g, note, d); }
uint32_t hook_fo_eng(uint32_t g) { return FORCE_OFF(g); }
uint32_t hook_fo_choke(uint32_t g) { return FORCE_OFF(g); }
uint32_t hook_fo_edit(uint32_t g) { return FORCE_OFF(g); }
uint32_t hook_midi_alloff(uint32_t midi_in, uint32_t g, uint32_t c, uint32_t d) { return MIDI_ALLOFF(midi_in, g, c, d); }
uint32_t hook_a1_tick(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3) { return ORIG_TX(r0, r1, r2, r3); }
uint32_t hook_dsp_ready(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3) { return ORIG_TEMPO(r0, r1, r2, r3); }
uint32_t hook_dsp_load0(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3) { return ORIG_DSPLOAD(r0, r1, r2, r3); }
uint32_t hook_dsp_load1(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3) { return ORIG_DSPLOAD(r0, r1, r2, r3); }
uint32_t hook_a1_boot(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3) { return ORIG_MAIN0(r0, r1, r2, r3); }

#endif /* SYNTH */
