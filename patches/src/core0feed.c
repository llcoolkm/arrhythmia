/* Core-0 synth queue feed (CORE0_SYNTH=1 only): the ARM side of the Arrhythmia 0.2 core-0 synth. Included by
 * notetap.c after nq_purge(); state in core0feed.h (struct q0, its own fixed block below struct a1).
 *
 * Transport (the core-0 queue contract for the DSP side, PROVISIONAL):
 *   writes: the DSP word write XY_WRITE_BODY(0, w << 8, a16) under the DSP bus semaphore 0x20003688, the
 *           address cache 0x20003684 set to FFFFFFFF before and after every hold (a1_enable_write's pattern), so the
 *           first write of every hold sends an explicit address frame; one hold publishes a batch of k entries
 *           (k <= the free count from a validated CONS, k <= Q0_BATCH): per entry epoch, word0, word1, commitseq,
 *           then the final PROD once, last.
 *   reads:  the DSP word read Q0_READ(0, a16) >> 8 under the same semaphore, in its own hold. Policy: invalidate
 *           the ARM address cache after every DSP read and force explicit addressing before the next write; a
 *           read is never inside a write hold.
 * Admission: CLOSED at every DSP load entry; at the mode-0 ready tail ENABLE1 (core 1) as in 0.1.1, then HEADER;
 * each Main pass reads READY (4E92) and, when it matches, MAGIC / VERSION (000202 only); then REQ = ACK + 1 alone,
 * held stable with PROD; each Main pass reads ACK / PROD / CONS / FAULT; on ACK == REQ, FAULT 0, PROD == CONS ==
 * the mirror: the opening envelope group is admitted and published, then note sources see OPEN. 100 ms without a
 * header or an ACK: slow polling (every 100 ms), counted, never a wait loop.
 * Backpressure: free = 16 - (PROD - CONS); CONS is read (with FAULT) only when the cache leaves fewer than 2 free,
 * and refreshed every 50 ms while entries are outstanding. FAULT or a FRESH distance above 16 starts recovery (close, purge, table
 * reset, a new REQ). Entries that do not fit stay in N; nothing waits.
 * Bulk SHI paths (slot upload, SysEx sample transfer, bulk read; o1wait.c wrappers): no queue access at all while
 * one runs; afterwards ACK / FAULT / PROD / CONS and the header are reconciled before the next write. A matching
 * identity resumes (the pause preserves the published voices and generations); anything else is a full epoch
 * recovery (the DSP reset clears its generations as the ARM resets its table).
 * Forced cuts (the core-0 filter is post-sum and shared, a KILL leaves its history
 * ringing): project / clear / pack, choke, sample edit and an unexpected stock channel-7 off are the global ALL OFF;
 * boot, DSP reload and recovery are the epoch reset. KILL is used only for a steal or a lane replacement.
 * Re-entry: struct q0 busy marks our engine-lock transaction (B_ENG) and a bus hold (B_BUS); every entry hook
 * checks it BEFORE the non-recursive engine lock: a press is dropped (counted), key offs are staged, Stop / CC 123 /
 * choke / edit and a DSP load's purge are deferred to the next Main pass. */

#define Q0_READ         ((shr_fn)0x08031269u)   /* DSP word read (core, a16): the word in bits 8..31 */

#if ENGINE_ABI3 && FAR_PART
static uint32_t abi3_engine_eligible(void);
#endif
static void ad_barrier(struct a1 *a);
static void a1_close(struct a1 *a);
#if CARD_DSP
struct q0;
static void card_dsp_live(struct q0 *q);     /* carddsp.c */
#endif
static void release_all(struct a1 *a, uint32_t why);
static void all_off(struct a1 *a, uint32_t why, uint32_t project);
static void a1_release(struct a1 *a, uint32_t src, int32_t note);
static void a1_release_at(struct a1 *a, uint32_t src, int32_t note, uint32_t snap);
static uint32_t make_room(struct a1 *a);
static void ad_drain(struct a1 *a);
static uint32_t o1_faulted(void);
static void put_n(struct a1 *a, uint32_t w0, uint32_t w1, uint32_t epoch);

/* ---- bus transactions --------------------------------------------------------------------------------------------- */

#if CORE0_RECOVER
/* Cross-task guard. The queue's only exclusion during a transfer is q->bulk; every bus transaction of ours runs whole
 * under BUS_SEM. A transfer entered from a task other than Main cannot quiesce (the state machine is Main's), so it
 * claims the SHI under BUS_SEM (no transaction of ours is in flight while it holds the semaphore), marks the path
 * excluded and touches nothing else; every later transaction of ours re-checks the claim under the semaphore and makes
 * no frame. bulk changes only by LDREXB/STREXB (two tasks may nest; one core, and a context switch has its own
 * barriers, so relaxed order suffices). The stock transfer itself takes the same semaphore per frame from that task,
 * so this adds no new lock. Before the scheduler starts (flag 0x20006F55, set by the scheduler initializer before
 * vTaskStartScheduler) only one thread runs: it counts as Main. The transfer call sites run in Main; this guard covers the
 * edges that trace leaves n/e. */
#define SCHED_ON        (*(volatile uint8_t *)0x20006F55u)
#define CUR_TCB         (*(volatile uint32_t *)0x20006550u)   /* pxCurrentTCB (PendSV handler literal 0x08025CB8) */
#define TASK_TAB        0x20006C90u     /* task creation's task objects: [0] Main, object +0 = its TCB */
__attribute__((noinline)) static uint32_t q0_foreign(void)
{
#if ENGINE_ABI3
    uint32_t ipsr; __asm__ volatile("mrs %0, ipsr":"=r"(ipsr));
    if (ipsr) return 1;
#endif
    uint32_t t = *(volatile uint32_t *)TASK_TAB;
    return SCHED_ON && t && *(volatile uint32_t *)t != CUR_TCB;
}

#if ENGINE_ABI3
static uint32_t abi3_main_context(void)
{
    uint32_t ipsr; __asm__ volatile("mrs %0, ipsr":"=r"(ipsr));
    return !ipsr && !q0_foreign();
}
#endif

#define Q0_NONE         0x01000000u     /* a read that made no frame: no 24-bit value, so every check fails closed */

/* The end of every hold of ours: the address cache invalidated (the next write re-addresses), BUS_SEM given. */
__attribute__((noinline)) static void q0_give(void)
{
    *(volatile uint32_t *)BUS_CACHE = CACHE_NONE;
    uint32_t cell = BUS_SEM;
    SEM_GIVE(&cell);
}

/* Take the bus for one transaction of ours: 0 = a transfer holds the SHI (claimed under BUS_SEM), no frame. */
static uint32_t q0_take(struct q0 *q)
{
    q->busy |= B_BUS;
    SEM_TAKE(BUS_SEM);
    if (!q->bulk)
        return 1;
    q0_give();
    q->busy &= (uint8_t)~B_BUS;
    q->excl = 1;
    q->rf |= RF_SKIP;
    return 0;
}
#endif
#if CORE0_RECOVER_TIMING
/* OPTIONAL timing counters: *m = max(*m, t), t saturated at T_SAT. Out of line: four sites (flash budget of the
 * gated timing image, -32 B). */
__attribute__((noinline)) static void q0_tmax(uint16_t *m, uint32_t t)
{
    if (t > T_SAT)
        t = T_SAT;
    if (t > *m)
        *m = (uint16_t)t;
}
#endif

#if CORE0_BENCH
__attribute__((noinline))                     /* flash budget (one copy for every read site) */
#endif
static void q0_rd(uint32_t addr, uint32_t n, uint32_t *out)
{
    struct q0 *q = Q0;
#if CORE0_RECOVER
    if (!q0_take(q)) {
        for (uint32_t i = 0; i < n; i++)
            out[i] = Q0_NONE;
        return;
    }
#else
    q->busy |= B_BUS;
    SEM_TAKE(BUS_SEM);
#endif
    for (uint32_t i = 0; i < n; i++)
        out[i] = (Q0_READ(Q0_CORE, addr + i) >> 8) & M24;
#if CORE0_RECOVER
    q0_give();                                /* the next write re-addresses (shared SHI cursor) */
#else
    *(volatile uint32_t *)BUS_CACHE = CACHE_NONE;   /* the next write re-addresses (shared SHI cursor) */
    uint32_t cell = BUS_SEM;
    SEM_GIVE(&cell);
#endif
    q->busy &= (uint8_t)~B_BUS;
    q->c_rd++;
}

static void q0_wr1(uint32_t addr, uint32_t v)
{
    struct q0 *q = Q0;
#if CORE0_RECOVER
    if (!q0_take(q))
        return;
#else
    q->busy |= B_BUS;
    SEM_TAKE(BUS_SEM);
#endif
    *(volatile uint32_t *)BUS_CACHE = CACHE_NONE;
    XY_WRITE_BODY(Q0_CORE, v << 8, addr, 0);
#if CORE0_RECOVER
    q0_give();
#else
    *(volatile uint32_t *)BUS_CACHE = CACHE_NONE;
    uint32_t cell = BUS_SEM;
    SEM_GIVE(&cell);
#endif
    q->busy &= (uint8_t)~B_BUS;
}

/* One hold: k entries in sequence order, then PROD once, the slot wrap 15 -> 0 included. Nothing here can fail or re-enter (no callback; the semaphore take yields to other tasks only). */
#if ABI3_QUEUE_TRACE
#if !FAR_PART
static void q0_trace(uint32_t reason,uint32_t meta);
#else
/* Owned former event ring: header16 words +2 records of8 words. No allocation. */
static void q0_trace_store(uint32_t reason,uint32_t meta)
{
    struct state *s=region(); if(!s)return;
    struct q0 *q=Q0; uint32_t pm; __asm__ volatile("mrs %0,primask\ncpsid i":"=r"(pm)::"memory");
    uint32_t seq=s->ev_seq, *r=s->ev+16+8*(seq%2);
    r[0]=TICK(); r[1]=(reason&255u)|((uint32_t)q->ph<<8)|(meta<<16);
    r[2]=q->req; r[3]=s->ev[0]; r[4]=s->ev[1]; r[5]=q->prod; r[6]=q->cons; r[7]=q->epoch;
    struct eo *e=eo(); if(e){s->ev[6]=e->att|((uint32_t)e->rgen<<16);s->ev[7]=e->c_pack|((uint32_t)e->r_kind<<8)|((uint32_t)e->r_pair<<16)|((uint32_t)e->phase<<24);}
    s->ev[2]=0x51545243u; s->ev[3]=7; s->ev[4]=q->bulk|((uint32_t)q->busy<<8)|((uint32_t)q->excl<<16); s->ev_seq=seq+1;
    __asm__ volatile("msr primask,%0"::"r"(pm):"memory");
}
#define q0_trace q0_trace_store
#endif
#else
#define q0_trace(reason,meta) ((void)0)
#endif

static void q0_write(struct q0 *q, uint32_t (*w)[2], uint32_t k)
{
#if CORE0_RECOVER
    if (!q0_take(q))
        return;
#else
    q->busy |= B_BUS;
    SEM_TAKE(BUS_SEM);
#endif
#if ENGINE_ABI3
    q->held=1;
    if (!abi3_engine_eligible() || !a1() || a1()->producer.resync) {
        q0_give(); q->busy&=(uint8_t)~B_BUS; return;
    }
#endif
    *(volatile uint32_t *)BUS_CACHE = CACHE_NONE;
    uint32_t s = q->prod;
    for (uint32_t i = 0; i < k; i++) {
        uint32_t at = Q0_ENTRIES + 4u * (s & 15u), n = (s + 1u) & M24;
        XY_WRITE_BODY(Q0_CORE, q->epoch << 8, at, 0);
        XY_WRITE_BODY(Q0_CORE, w[i][0] << 8, at + 1u, 0);
        XY_WRITE_BODY(Q0_CORE, w[i][1] << 8, at + 2u, 0);
        XY_WRITE_BODY(Q0_CORE, n << 8, at + 3u, 0);
        s = n;
    }
#if ENGINE_ABI3
    /* A capture can latch resync while this bounded hold is in progress.
     * Without PROD, partially written slots stay unpublished until the epoch. */
    if (a1()->producer.resync) { q0_give(); q->busy&=(uint8_t)~B_BUS; return; }
#endif
    XY_WRITE_BODY(Q0_CORE, s << 8, Q0_PROD, 0);
#if CORE0_RECOVER
    q0_give();
#else
    *(volatile uint32_t *)BUS_CACHE = CACHE_NONE;
    uint32_t cell = BUS_SEM;
    SEM_GIVE(&cell);
#endif
    q->busy &= (uint8_t)~B_BUS;
    q->prod = s;
#if CORE0_BENCH
    q->held = 1;                              /* the one queue write hold of this Main pass */
#endif
    q->c_batch++;
    q->c_ent += (uint16_t)k;
#if ENGINE_ABI3
    q->f3b.back=(uint8_t)f3_back(q->f3b.back,&w[0][0],k);          /* FM 3 (fm3.c f3_drained): where the last record word is in the ring */
#endif
}

/* ---- recovery, free count ------------------------------------------------------------------------------------------ */

/* Close for recovery: nothing of ours is published from now on (ad_drain's gate); the next Main pass purges, resets
 * the table and requests a new epoch (q0_service), outside any lock. */
static void q0_fail(struct a1 *a)
{
    Q0->ph = Q_RECOVER;
    a->phase = PH_CLOSED;
    Q0->c_fault++;
}

/* A fresh CONS and FAULT; 0 = a verdict (FAULT, or an unsigned distance above 16): recovery started. */
static uint32_t q0_refresh(struct a1 *a)
{
    struct q0 *q = Q0;
    uint32_t r[2];
    q0_rd(Q0_CONS, 2, r);
    q->t_read = TICK();
    if (r[1] || ((q->prod - r[0]) & M24) > Q0_CAP) {
#if CARD_DSP
        card_dsp_live(0);                     /* carddsp.c: a card engine's liveness failed */
#endif
        q0_fail(a);
        return 0;
    }
    q->cons = r[0];
    return 1;
}

static uint32_t q0_free(struct a1 *a)
{
    struct q0 *q = Q0;
    uint32_t d = (q->prod - q->cons) & M24;
    if (d + Q0_GROUP_MAX <= Q0_CAP && (int32_t)(TICK() - q->t_read) < (int32_t)Q0_REFRESH_MS)
        return Q0_CAP - d;                    /* room for an envelope group by a cached CONS / FAULT read < 50 ms ago */
    if (!q0_refresh(a))                       /* fewer than 2 free by the cache: read once (never a verdict on a
                                                 stale value); health older than 50 ms: read before publishing */
        return 0;
    d = (q->prod - q->cons) & M24;
    return d < Q0_CAP ? Q0_CAP - d : 0;
}

/* ---- N helpers ----------------------------------------------------------------------------------------------------- */

#if ENGINE_ABI3
#if FAR_PART
/* The far UI/support build cannot publish or read Main resident metadata. */
static uint32_t abi3_engine_eligible(void) { return 0; }
static const uint8_t *abi3_engine_header(void) { return 0; }
static uint32_t abi3_platform_offer(void) { return 0; }
static uint32_t abi3_control_source(uint32_t id) { (void)id; return 0; }
static uint32_t engctl_macro_declared(uint32_t source) { (void)source; return 0; }
static void f3_main(struct a1 *a) { (void)a; }
static void f3_epoch(struct a1 *a) { (void)a; }
static void f3_query_sent(uint32_t id,uint32_t arg) { (void)id; (void)arg; }
#else
static uint32_t abi3_control_source(uint32_t id);
#endif
static uint32_t q0_abi3_u32(const uint8_t *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static uint32_t abi3_producer_ready(void) { return 1; }
static void q0_abi3_sync(struct a1 *a)
{ a->nq_n=a->producer.count; a->pq_alloff=a->producer.all_off; a->pq_kill=a->producer.kills; }
static void q0_abi3_flush(struct a1 *a)
{
    struct c3p *p=&a->producer; uint32_t keep=0;
    for (uint32_t i=0;i<p->count;i++) if (p->n[i].w0&C3P_STOCK) p->n[keep++]=p->n[i];
    p->count=keep; p->open=0; p->waiting=0; p->hello_left=0; p->valid=0;
    p->kills=p->all_off=p->priority_count=0;
    for (uint32_t i=0;i<4;i++) p->generation[i]=0;
    q0_abi3_sync(a);
}
static uint32_t q0_stock_waiting(struct a1 *a)
{ struct c3p_entry entry; return c3p_stock_peek(&a->producer,&entry); }
/* Tune remains part of pitch, while the twelve macros are raw sources. The stored value applies only to an engine that
 * declares a Tune knob (FM class 1, engctl_macro_declared(8)); every other engine plays at the neutral default 64, so a
 * project saved with an FM Tune offset does not detune it (issue #132). */
static uint32_t q0_tune(void)
{
    struct tm *t=tm();
    const volatile uint8_t *p=engctl_macro_declared(8) && t && t->why==TM_OK && t->store ?
        (const volatile uint8_t *)(t->store+TM_EXT+SYN_PATCH_AT):0;
    return (uint32_t)syn_fm_get(p,SF_TUNE);
}
static uint32_t q0_abi3_sound(uint32_t slots,uint32_t value)
{
    return value<(slots?slots:128u)?value:0;
}
static void q0_abi3_sources(struct a1 *a, uint32_t values[26])
{
    uint32_t ch=pl_channel(rw(PL_R_CELL),A1_T);
    struct tm *t=tm();
    const volatile uint8_t *patch=t && t->why==TM_OK && t->store ?
        (const volatile uint8_t *)(t->store+TM_EXT+SYN_PATCH_AT):0;
    for (uint32_t i=0;i<26;i++) values[i]=0;
    for (uint32_t i=0;i<8;i++) values[i]=ch?(PL_GET(ch,6+i)&127u):0;
    values[0]=syn_fb_of_p6(values[0]); /* stored 4..124 -> normalized 0..127 */
    uint32_t slot=ch?PL_GET(ch,0):0;
    values[8]=q0_abi3_sound(a->producer.slots,slot);
    values[9]=(uint32_t)syn_fm_get(patch,SF_MA);
    values[10]=(uint32_t)syn_fm_get(patch,SF_MD);
    values[11]=(uint32_t)syn_fm_get(patch,SF_MF);
    uint32_t seq=link(0x20006A1Cu,0); /* ARP_SEQ_CELL: qualified sequencer cell */
    if (seq) {
        uint32_t word=link(seq,0x84), external=link(seq,0x88)&255u;
        uint32_t bpm16=external==1?(uint32_t)(((uint64_t)word*40000u)>>32):(word&255u)*16u;
        values[14]=bpm16>=320u && bpm16<=4080u?bpm16:0;
    }
    values[15]=a->producer.transport_latest;
    for (uint32_t i=16;i<26;i++) values[i]=abi3_control_source(i);
}
static uint32_t q0_abi3_emit(void *context, const struct c3p_entry *entries, uint32_t n, uint32_t prod, uint32_t epoch)
{
    struct a1 *a=context; struct q0 *q=Q0;
    if (!abi3_engine_eligible() || q->prod!=prod || q->epoch!=epoch || q->bulk || q->excl || o1_faulted()) return 0;
    uint32_t words[4][2];
    for (uint32_t i=0;i<n;i++) { words[i][0]=entries[i].w0; words[i][1]=entries[i].w1; }
    q0_write(q,words,n);
    if (q->prod!=((prod+n)&M24)) return 0; /* no frame after a concurrent bulk claim */
    uint32_t stamp=TICK()|1u;
    const uint8_t *h=abi3_engine_header();
    uint32_t release=h?q0_abi3_u32(h+48):0;
    if (!release) release=15669u;
    if (release>0x3FFFFFFFu) release=0x3FFFFFFFu;
    for (uint32_t i=0;i<n;i++) {
        uint32_t w=entries[i].w0, v;
        if (c3p_onset(w)) {
            v=(w>>16)&3; a->gen[v]=entries[i].w1&15;
            a->v[v].pub_at=stamp; a->dl[v]=0; q->sus|=1u<<v; a->c_onset++;
        } else if ((w&~0xE00u)==0xA02000u) {
            v=(w>>9)&3; q->sus&=~(1u<<v); a->dl[v]=stamp+release*2u/3u+12u; q->c_rel++;
        } else if (w==0xA03000u) {
            for (uint32_t j=0;j<4;j++) a->gen[j]=0;
            q->sus=0; a->c_alloff++;
        } else if ((w&~0xE00u)==0xA01000u) a->c_kill++;
        else if (w==0xA0D004u) f3_query_sent((prod+i+1u)&M24,entries[i].w1);      /* FM 3: the QUERY request (its reply carries this id) */
    }
    return 1;
}
static void q0_drain(struct a1 *a)
{
    struct q0 *q=Q0;
    if (!abi3_main_context() || q->ph!=Q_OPEN || q->bulk || q->reval || q->excl ||
        (q->busy&(B_BUS|B_HOLD)) || q->held || !abi3_engine_eligible() || o1_faulted()) return;
    if (!q0_free(a)) return;
    if (c3p_drain(&a->producer,q->prod,q->cons,q0_abi3_emit,a)<0) q0_fail(a);
    q0_abi3_sync(a);
}
/* Existing bounded deferred-boundary flags, captured without touching N. */
static void q0_abi3_defer(uint32_t flags,uint32_t reconcile)
{
    uint32_t mask; __asm__ volatile("mrs %0, primask\ncpsid i":"=r"(mask)::"memory");
    Q0->defer|=(uint8_t)flags;
    if (reconcile && a1()) c3p_latch(&a1()->producer);
    __asm__ volatile("msr primask, %0"::"r"(mask):"memory");
}
static uint32_t q0_abi3_take_defer(void)
{
    uint32_t mask; __asm__ volatile("mrs %0, primask\ncpsid i":"=r"(mask)::"memory");
    uint32_t flags=Q0->defer; Q0->defer=0;
    __asm__ volatile("msr primask, %0"::"r"(mask):"memory");
    return flags;
}
static uint32_t q0_abi3_user_ready(struct a1 *a)
{
    struct q0 *q=Q0;
    return a && A_ENG(a) && abi3_main_context() && abi3_engine_eligible() &&
        q->ph==Q_OPEN && a->phase==PH_OPEN && a->producer.open && !a->producer.resync &&
        !q->bulk && !q->reval && !q->excl && !o1_faulted() && !(q->busy&(B_BUS|B_HOLD));
}
/* Pure bounded Main-owned edit path: caller already owns short project/edit
 * atomicity. No lock acquisition, card operation or DSP access is performed. */
static uint32_t abi3_stage_control(uint32_t id, uint32_t value)
{
    struct a1 *a=a1();
    if (!q0_abi3_user_ready(a) || !((id>=8 && id<=11) || (id>=16 && id<=25))) return 0;
    uint32_t accepted=c3p_control(&a->producer,id,value);
    q0_abi3_sync(a); return accepted;
}
/* The same capture in two steps for tm_edit_staged (trackmodes.c), where only the second may run with interrupts
 * masked. Plan: every readiness test and every scan, no write (Main task, interrupts live); it keeps the a1 pointer in
 * the plan. Commit (under the mask) re-checks exactly these: the producer is open, resync is not latched, count is the
 * planned count, the target entry still has the planned w0 (all in c3p_control_commit), and the O1 fault is not set
 * (here). It does NOT re-check anything else q0_abi3_user_ready tested (q0 phase, bulk, reval, excl, busy, eligibility,
 * wanted, slots, presence bits), and it cannot see a change of the queue contents that keeps count and the target w0
 * (one entry deleted and one appended). All of that rests on one fact: only Main code writes N and those terms, and
 * Main is the caller with the scheduler suspended (SUSPEND_ALL from before the plan to after the commit). A context
 * that is not Main can only latch the producer (c3p_latch: resync, valid bit 15) or set Q0->defer; resync and open are
 * re-read by the commit, and the valid read-modify-write stays under the mask. A new writer of N outside Main would
 * break this and must come with a stronger commit check (a test pins the undetected case).
 * (An entry accepted for a queue that cannot drain right now is harmless: the drain waits for readiness.)
 * Refused counter: a plan that finds the queue full counts refused here, unmasked, before the later re-validation
 * under the mask; 0.3.2 counted it only when the publish ran, so after a refusal by the re-validation the counter
 * can be one higher than 0.3.2 would show. Diagnostic only.
 * plan is a c3p_plan, 4 words. */
static uint32_t abi3_plan_control(uint32_t id, uint32_t value, uint32_t *plan)
{
    struct a1 *a=a1();
    if (!q0_abi3_user_ready(a) || !((id>=8 && id<=11) || (id>=16 && id<=25))) return 0;
    uint32_t r=c3p_control_plan(&a->producer,id,value,(struct c3p_plan *)plan);
    if (r==2) a->producer.refused++;
    if (r!=1) { q0_abi3_sync(a); return 0; }    /* as abi3_stage_control: every refusal re-syncs the mirror */
    ((struct c3p_plan *)plan)->spare=(uint32_t)a;
    return 1;
}
static uint32_t abi3_commit_control(const uint32_t *plan)
{
    struct a1 *a=(struct a1 *)((const struct c3p_plan *)plan)->spare;
    if (!a) return 0;
    uint32_t accepted=!o1_faulted() && c3p_control_commit(&a->producer,(const struct c3p_plan *)plan);
    q0_abi3_sync(a); return accepted;       /* as abi3_stage_control: the mirror is re-synced whatever the result */
}
static void abi3_project_controls_apply(void)
{
    struct a1 *a=a1();
    if (!a || !a->producer.open) return;
    if (!q0_abi3_user_ready(a)) { c3p_latch(&a->producer); return; }
    for (uint32_t id=16;id<26;id++) if ((a->producer.wanted&(1u<<id)) &&
        !c3p_control(&a->producer,id,abi3_control_source(id))) c3p_latch(&a->producer);
    q0_abi3_sync(a);
}
/* Atomic capture contains no wait. A failed handoff only touches coherent
 * latest/sequence/resync fields; never N. Actual event wrappers are below. */
static void abi3_transport_capture(uint32_t running, uint32_t pulse, uint32_t play,
                                   uint32_t main_owned, uint32_t handoff_ok)
{
    struct a1 *a=a1(); if (!a) return;
    uint32_t mask; __asm__ volatile("mrs %0, primask\ncpsid i":"=r"(mask)::"memory");
    if (!q0_abi3_user_ready(a)) {
        c3p_transport_observe(&a->producer,running,pulse,play);
        if (A_ENG(a)) c3p_latch(&a->producer);
    } else c3p_transport(&a->producer,running,pulse,play,main_owned,
                       handoff_ok && !(Q0->busy&(B_BUS|B_HOLD)));
    q0_abi3_sync(a);
    __asm__ volatile("msr primask, %0"::"r"(mask):"memory");
}
#else
static uint32_t q0_stock_waiting(struct a1 *a)
{
    for (uint32_t i = 0; i < a->nq_n; i++)
        if (!K_OURS(nq_at(a, i)->kind))
            return 1;
    return 0;
}

#if CORE0_RECOVER
__attribute__((noinline))                     /* flash budget (the gated timing image): one copy, -160 B; same result */
#endif
static int32_t q0_next_ours(struct a1 *a, uint32_t from)
{
    for (uint32_t i = from; i < a->nq_n; i++)
        if (K_OURS(nq_at(a, i)->kind))
            return (int32_t)i;
    return -1;
}
#define q0_first_ours(a) q0_next_ours(a, 0)

#if CORE0_TONE
/* A knob-only tone: not a barrier and no ONSET queued behind it (a tone with a note behind it is that note's flush). */
static uint32_t q0_tone_knob_only(struct a1 *a, uint32_t i)
{
    if (nq_at(a, i)->w0 & TONE_BAR_MARK)
        return 0;
    for (uint32_t j = i + 1; j < a->nq_n; j++)
        if (nq_at(a, j)->kind == VK_ONSET)
            return 0;
    return 1;
}
#endif

/* Orphan envelope groups go: a group with no ONSET behind it before the next group or the end
 * of N is deleted (under snapshot it changes nothing a queued note reads; a later press re-issues changed values).
 * The issued values then follow what is left: the last queued group, else the published one. */
static void q0_tidy(struct a1 *a)
{
    int32_t pend = -1;
    for (uint32_t i = 0; i <= a->nq_n; i++) {
        uint32_t k = i < a->nq_n ? nq_at(a, i)->kind : VK_AD;   /* the end acts as a next group */
        if (k == VK_AD) {
            if (pend >= 0) {
#if FM_PATCH                                  /* a deleted barrier's "send all" passes to the next group */
                if (i < a->nq_n)
                    nq_at(a, i)->w1 |= nq_at(a, (uint32_t)pend)->w1 & FMN_BAR;
#endif
                nq_del(a, (uint32_t)pend);
                a->c_ad_purged++;
                i--;
            }
            pend = (int32_t)i;
        } else if (k == VK_ONSET) {
            pend = -1;
        }
    }
    uint32_t env = (uint32_t)a->ad_pub | (uint32_t)Q0->sr_pub << 14;
#if FM_PATCH
    uint32_t fm = Q0->fm_pub, md = Q0->md_pub;
#endif
    for (uint32_t i = 0; i < a->nq_n; i++)
        if (nq_at(a, i)->kind == VK_AD) {
            env = nq_at(a, i)->w1 & ENV_MASK;
#if FM_PATCH
            fm = fmn_fm(nq_at(a, i)->w0, nq_at(a, i)->w1);
            md = fmn_md(nq_at(a, i)->w0);
#endif
        }
    ENV_SET_ISS(a, env);
#if FM_PATCH
    Q0->fm_iss = (uint16_t)fm;
    Q0->md_iss = md;
#endif
#if CORE0_TONE
    /* Tone is live, so a trailing tone stays; but two tones with no ONSET between them (left by a purge) are one:
     * the earlier goes, the later already has the newer values. At most one tone per ONSET gap: N holds <= 4 + 1. */
    int32_t t = -1;
    uint32_t tone = Q0->tone_pub;
    for (uint32_t i = 0; i < a->nq_n; i++) {
        uint32_t k = nq_at(a, i)->kind;
        if (k == VK_TONE) {
            if (t >= 0) {
                nq_at(a, i)->w0 |= nq_at(a, (uint32_t)t)->w0 & TONE_BAR_MARK;   /* the later one inherits a barrier */
                nq_del(a, (uint32_t)t);
                Q0->c_tone_purged++;
                i--;
            }
            t = (int32_t)i;
            tone = VC_TONE_KEY(nq_at(a, i)->w0, nq_at(a, i)->w1);
        } else if (k == VK_ONSET) {
            t = -1;
        }
    }
    Q0->tone_iss = tone;
#endif
}

/* ---- publication ----------------------------------------------------------------------------------------------------- */

/* Bookkeeping of one entry at its publication (t = tick | 1). */
static void q0_book(struct a1 *a, uint32_t w0, uint32_t *w1, uint32_t t)
{
    struct q0 *q = Q0;
    uint32_t k = vc_kind(w0);
    if (k == VK_ONSET) {                      /* the DSP expects gen = stored + 1: from the mirror now */
        uint32_t v = (w0 >> 16) & 3u;
        vc_onset_publish(w1, a->gen[v]);
        a->gen[v] = (uint8_t)((a->gen[v] + 1u) & 15u);
        a->v[v].pub_at = t;
        if (q->sr_pub & 127u) {               /* captures a sustain > 0: no deadline while held */
            q->sus |= (uint8_t)(1u << v);
            a->dl[v] = 0;
        } else {                              /* sustain 0: silent after attack + decay */
            q->sus &= (uint8_t)~(1u << v);
            a->dl[v] = t + ad_ticks(a->ad_pub);
        }
        a->c_onset++;
    } else if (k == VK_REL) {
        uint32_t v = vc_rel_voice(w0);
        q->sus &= (uint8_t)~(1u << v);
        a->dl[v] = t + AD_TICKS(Q0_REL_BLOCKS);
        q->c_rel++;
    } else if (k == VK_ALLOFF) {
        for (uint32_t v = 0; v < 4; v++)
            a->gen[v] = 0;
        q->sus = 0;
        a->c_alloff++;
    } else if (k == VK_KILL) {
        a->c_kill++;
#if CORE0_TONE
    } else if (k == VK_TONE) {
        q->tone_pub = VC_TONE_KEY(w0, *w1);
        q->c_tone++;
#endif
    }
}

/* Per-target P before N: while the queue is full no N entry of ours moves, so an ONSET never overtakes its KILL or
 * ALL OFF. An envelope group needs two free entries and is never split across two PROD publications. */
static void q0_drain(struct a1 *a)
{
    struct q0 *q = Q0;
#if CORE0_RECOVER
    if (q->ph != Q_OPEN || q->bulk || q->reval || q->excl || (q->busy & (B_BUS | B_HOLD)) || o1_faulted())
        return;                               /* excl while OPEN: another task's claim (the next pass recovers) */
#else
    if (q->ph != Q_OPEN || q->bulk || q->reval || (q->busy & (B_BUS | B_HOLD)) || o1_faulted())
        return;
#endif
    if (!a->pq_alloff && !a->pq_kill && q0_first_ours(a) < 0)
        return;
#if CORE0_BENCH
    if (q->held) {                            /* queue pacing: one write hold per Main pass; the rest waits in N / P
                                                 for the next pass (the tick clears held, then drains) */
        q->c_hold_wait++;
        return;
    }
#endif
    uint32_t w[Q0_BATCH][2], k = 0, room = q0_free(a), t = TICK() | 1u, from = 0;
    if (!room) {
        q->c_full++;
        return;
    }
#if CORE0_TONE
    uint32_t free_all = room;                 /* the whole free count, for the knob-only tone reserve */
#endif
    if (room > Q0_BATCH)
        room = Q0_BATCH;
    while (k < room) {
        if (a->pq_alloff) {
            vc_alloff(&w[k][0], &w[k][1]);
            a->pq_alloff = 0;
        } else if (a->pq_kill) {
            uint32_t g = 0;
            for (uint32_t v = 0; v < 4; v++)
                if (a->pq_kill >> v & 1)
                    g |= (uint32_t)a->gen[v] << (4 * v);
            a->pq_kill &= (uint8_t)~vc_kill_entry(a->pq_kill, g, &w[k][0], &w[k][1]);
        } else {
            int32_t i = q0_next_ours(a, from);
            if (i < 0)
                break;
            struct a1q *e = nq_at(a, (uint32_t)i);
#if CORE0_TONE
            if (e->kind == VK_TONE && e->epoch == a->pepoch) {
                /* Reserve (feed contract): a knob-only tone is published only if at least
                 * TONE_RESERVE free entries remain after it; otherwise it waits coalesced in N while later entries
                 * (RELEASE, stock) go past it: a live tone edit carries no note ordering. Barrier tones and note
                 * flushes (an ONSET behind it) are exempt: they must precede their note or follow their epoch. */
                if (q0_tone_knob_only(a, (uint32_t)i) && free_all < k + 1u + TONE_RESERVE && !k
                        && (int32_t)(TICK() - q->t_read) >= (int32_t)TONE_PACE_MS) {   /* the real tick: t is
                                                 stamped (| 1) for voice bookkeeping only */
                    if (!q0_refresh(a))       /* the cached CONS is pessimistic: read it once (at most per 5 ms) */
                        return;
                    uint32_t d = (q->prod - q->cons) & M24;
                    free_all = d < Q0_CAP ? Q0_CAP - d : 0;
                    if (room > free_all)
                        room = free_all;
                }
                if (q0_tone_knob_only(a, (uint32_t)i) && free_all < k + 1u + TONE_RESERVE) {
                    q->c_tone_wait++;
                    from = (uint32_t)i + 1u;
                    continue;
                }
                e->w0 &= ~TONE_BAR_MARK;
            }
#endif
            if (e->epoch != a->pepoch) {      /* an older project's entry: never published */
                a->c_stale_epoch++;
                nq_del(a, (uint32_t)i);
                continue;
            }
            if (e->kind == VK_AD) {
#if FM_PATCH                                  /* diff-only expansion against the published values; a barrier sends
                                                 all; the group is never split (FM_GROUP_MAX <= Q0_BATCH) */
                uint32_t env = e->w1 & ENV_MASK, fm = fmn_fm(e->w0, e->w1), md = fmn_md(e->w0);
                uint32_t bar = e->w1 & FMN_BAR;
                uint32_t de = bar || env != ((uint32_t)a->ad_pub | (uint32_t)q->sr_pub << 14);
                uint32_t df = bar || fm != q->fm_pub, dm = bar || md != q->md_pub;
                if (k + 2u * de + df + dm > room)
                    break;
                nq_del(a, (uint32_t)i);
                if (de) {
                    vc_env_pair(env, w + k);
                    a->ad_pub = (uint16_t)(env & 0x3FFFu);
                    q->sr_pub = (uint16_t)(env >> 14);
                    a->c_ad++;
                    k += 2;
                }
                if (df) {
                    w[k][0] = FM_PATCH_W0;
                    w[k++][1] = fm;
                    q->fm_pub = (uint16_t)fm;
                    q->c_fm++;
                }
                if (dm) {
                    w[k][0] = FM_MOD_W0;
                    w[k++][1] = md;
                    q->md_pub = md;
                    q->c_md++;
                }
                if (!(de | df | dm))
                    q->c_grp_eq++;
#else
                if (k + 2u > room)
                    break;
                uint32_t env = e->w1 & ENV_MASK;
                vc_env_pair(env, w + k);
                nq_del(a, (uint32_t)i);
                a->ad_pub = (uint16_t)(env & 0x3FFFu);
                q->sr_pub = (uint16_t)(env >> 14);
                a->c_ad++;
                k += 2;
#endif
                continue;
            }
            w[k][0] = e->w0;
            w[k][1] = e->w1;
            nq_del(a, (uint32_t)i);
        }
        q0_book(a, w[k][0], &w[k][1], t);
        k++;
    }
    if (k)
        q0_write(q, w, k);
#if CORE0_BENCH
    if (k && (a->pq_alloff || a->pq_kill || q0_next_ours(a, from) >= 0))
        q->c_split++;                         /* entries of ours left for a later pass (cap, pair or reserve) */
#endif
}

/* ---- producers ------------------------------------------------------------------------------------------------------- */

#if FM_PATCH
/* The FM settings in force: patch slot 7 codec 2 of the live T1 block (synth_settings.h), else the defaults. Pure
 * reads; into fm_want / md_want. FM_BANKVIEW: the ratio family from track 8's sample slot instead of byte +3. */
static void q0_fm_read(void)
{
    struct q0 *q = Q0;
    struct tm *t = tm();
    const volatile uint8_t *p = t && t->why == TM_OK && t->store ? (const volatile uint8_t *)(t->store + TM_EXT +
                                                                                            SYN_PATCH_AT) : 0;
#if FM_BANKVIEW                               /* family and algorithm are track 8's sample slot (channel parameter 0,
                                                 the track's selected sample): the full field is validated first
                                                 (0..31; never
                                                 masked or narrowed before, so 149 is not 21), a missing channel or any
                                                 other value is slot 0; only then family = slot & 15, algorithm =
                                                 slot >> 4 (page 0 serial4, page 1 dual_stack) */
    uint32_t ch = pl_channel(rw(PL_R_CELL), A1_T), slot = ch ? PL_GET(ch, 0) : 0;
    if (slot >= FM_SLOTS)
        slot = 0;
#if FB_MACRO1                                 /* feedback = main macro 1 (channel parameter 6) at the press */
    (void)p;
    q->fm_want = (uint16_t)fm_patch_w1(slot >> 4, slot & 15u, ch ? syn_fb_of_p6(PL_GET(ch, 6) & 0x7Fu) : FM_DEF_FB);
#else
    q->fm_want = (uint16_t)fm_patch_w1(slot >> 4, slot & 15u, (uint32_t)syn_fm_get(p, SF_FB));
#endif
#else
    q->fm_want = (uint16_t)fm_patch_w1((uint32_t)syn_fm_get(p, SF_ALGO), (uint32_t)syn_fm_get(p, SF_BANK),
                                       (uint32_t)syn_fm_get(p, SF_FB));
#endif
    q->md_want = fm_mod_w1((uint32_t)syn_fm_get(p, SF_MA), (uint32_t)syn_fm_get(p, SF_MD),
                           (uint32_t)syn_fm_get(p, SF_MF));
}
#endif

#if FB_MACRO1
static uint32_t q0_tune(void)                   /* the synth page's macro 1 (patch slot +4), else 64 */
{
    struct tm *t = tm();
    const volatile uint8_t *p = t && t->why == TM_OK && t->store ? (const volatile uint8_t *)(t->store + TM_EXT +
                                                                                            SYN_PATCH_AT) : 0;
    return (uint32_t)syn_fm_get(p, SF_TUNE);
}
#else
static uint32_t q0_tune(void)
{
    uint32_t ch = pl_channel(rw(PL_R_CELL), A1_T);
    return ch ? PL_GET(ch, 6) & 0x7Fu : 64u;
}
#endif

#if CORE0_TONE
/* ---- live tone (the proposed A08000 packet; engine lock held) --------------------------------------------------
 * Source: track 8's params 11 (M6 FM depth), 12 (M7 cutoff), 13 (M8 resonance), coarse 0..127, read on every Main
 * pass and at each press. One coalesced entry: the newest queued tone takes the latest values in place while no ONSET
 * is queued behind it (never across a note); otherwise a new entry follows that ONSET. Knob-driven issues are at least
 * TONE_PACE_MS apart; a press flushes changed values ahead of its ONSETs (pacing exception); a barrier (opening, every
 * epoch, ALL OFF, project) issues the current values even when unchanged, because an epoch drops the DSP's caches. */
enum { TONE_KNOB, TONE_NOTE, TONE_BAR };

#if ENGINE_PACK
/* The live FM tone variant (A0B000 | feedback) goes out only while the resident engine is the pinned FM that implements
 * it. Published kind FM (1), resident engine healthy, and its body CRC (struct eo r_crc, the resident body, not the
 * candidate's c_crc) equal to FM_LIVE_BODY_CRC; everything else (historical FM, reserved kinds, stock) gets A08000 exactly as
 * before. */
#define FM_LIVE_BODY_CRC 0x5A7949BDu    /* resident FM body CRC required for the live-feedback packet */
__attribute__((noinline)) static uint32_t engine_live_tone_ok(struct a1 *a)
{
    struct eo *e = (struct eo *)EO_AT;       /* a published engine implies the block is initialised (hook_boot) */
    return a && a->eng == 1u && e->r_pair == R_ENGINE && !e->r_fault && e->r_crc == FM_LIVE_BODY_CRC;
}
#endif

static uint32_t q0_tone_read(void)
{
    uint32_t ch = pl_channel(rw(PL_R_CELL), A1_T);
    if (!ch)
        return Q0->tone_iss != TONE_NONE ? Q0->tone_iss : 0u | 127u << 7;
#if ENGINE_PACK
    uint32_t key = (PL_GET(ch, 11) & 0x7Fu) | (PL_GET(ch, 12) & 0x7Fu) << 7 | (PL_GET(ch, 13) & 0x7Fu) << 14;
    if (engine_live_tone_ok(a1()))            /* the effective macro 1 (plocks and base restores included) */
        key |= TONE_LIVE | syn_fb_of_p6(PL_GET(ch, 6) & 0x7Fu) << 21;
    return key;
#else
    return (PL_GET(ch, 11) & 0x7Fu) | (PL_GET(ch, 12) & 0x7Fu) << 7 | (PL_GET(ch, 13) & 0x7Fu) << 14;
#endif
}

static void q0_tone(struct a1 *a, uint32_t want, uint32_t mode)
{
    struct q0 *q = Q0;
    uint32_t now = TICK();
    int32_t t = -1;
    uint32_t behind = 0;
#if ENGINE_PACK
    uint32_t w0 = want & TONE_LIVE ? VC_TONE_LIVE_W0 | (want >> 21 & 0x7Fu) : VC_TONE_W0;   /* the key says which */
#endif
    for (uint32_t i = 0; i < a->nq_n; i++) {
        uint32_t k = nq_at(a, i)->kind;
        if (k == VK_TONE)
            t = (int32_t)i, behind = 0;
        else if (t >= 0 && k == VK_ONSET)
            behind = 1;
    }
    if (t >= 0 && !behind) {                  /* coalesced in place: no note between it and these values */
        struct a1q *e = nq_at(a, (uint32_t)t);
        if (mode == TONE_BAR)
            e->w0 |= TONE_BAR_MARK;
#if ENGINE_PACK
        if (VC_TONE_KEY(e->w0, e->w1) != want) {
            e->w1 = want & VC_TONE_MASK;
            q->c_tone_coal++;
        }
        e->w0 = w0 | (e->w0 & TONE_BAR_MARK); /* the variant in force now (the gate can have changed) */
#else
        if (e->w1 != want) {
            e->w1 = want;
            q->c_tone_coal++;
        }
#endif
        q->tone_iss = want;
        return;
    }
    if (mode != TONE_BAR && want == q->tone_iss)
        return;
    if (mode == TONE_KNOB && q->tone_ok && (int32_t)(now - q->t_tone) < (int32_t)TONE_PACE_MS) {
        q->c_tone_paced++;
        return;
    }
    if (mode == TONE_NOTE && q->tone_ok && (int32_t)(now - q->t_tone) < (int32_t)TONE_PACE_MS)
        q->c_tone_note++;
    q->t_tone = now;
    q->tone_ok = 1;
    q->tone_iss = want;
    if (mode == TONE_BAR) {                   /* marked as a barrier (exempt from the reserve), then drained */
        if (!make_room(a)) {
            a->c_overflow++;
            return;
        }
#if ENGINE_PACK
        nq_push(a, w0 | TONE_BAR_MARK, want & VC_TONE_MASK, VK_TONE, a->pepoch);
#else
        nq_push(a, VC_TONE_W0 | TONE_BAR_MARK, want & VC_TONE_MASK, VK_TONE, a->pepoch);
#endif
        ad_drain(a);
        return;
    }
#if ENGINE_PACK
    put_n(a, w0, want & VC_TONE_MASK, a->pepoch);
#else
    put_n(a, VC_TONE_W0, want & VC_TONE_MASK, a->pepoch);
#endif
}
#endif

/* Key / step off (inst = the instance) or the Stop fan-out (inst 0): engine lock held. A voice whose ONSET is
 * PROD-published releases with a generation-matched RELEASE (the gen its ONSET carried = the mirror now); a voice whose
 * ONSET is still in N is cancelled (purged, FREE; a pending KILL of its older owner stays in P). */
#endif /* ENGINE_ABI3 producer */

static void q0_release_voices(struct a1 *a, uint32_t mask, uint32_t inst)
{
    for (uint32_t v = 0; v < 4; v++) {
        struct a1voice *x = &a->v[v];
        if (!(mask >> v & 1u) || x->state != V_HELD || (inst && x->inst != inst))
            continue;
        if (!x->pub_at) {
            NQ_PURGE(a, 1u << v, 0, 0, (uint16_t)(a->seq + 1));
            x->state = V_FREE, x->cut = 0, x->inst = 0, a->dl[v] = 0;
            Q0->c_cancel++;
            continue;
        }
        x->state = V_REL;
        x->rel_ser = ++a->serial;
        if (a->phase != PH_OPEN)
            continue;
        if (!make_room(a)) {
            a->c_overflow++;
            continue;
        }
        uint32_t w0, w1;
        vc_release(v, a->gen[v], &w0, &w1);
        nq_push(a, w0, w1, VK_REL, a->pepoch);
    }
}

/* ---- press ownership at receipt ------------------------------------------------------------------------
 * Policy: an off belongs to the newest press of its source and pitch that arrived BEFORE it, whether that press was
 * accepted or rejected. The decision is taken when the off arrives, never later:
 * * a rejected press (re-entered while busy, dropped inside a bulk interval, no room, or refused in quarantine)
 *   increments its key's record; an off arriving while the record is nonzero decrements it and is swallowed;
 * * an accepted press clears every record of its key (all older rejected presses are older than it);
 * * any other off is bound at once to the newest accepted instance existing at its arrival: immediately, or, when it
 *   is staged inside our transaction, by the snapshot of a->serial taken at arrival (instances created later have
 *   larger serials and are never chosen). So a staged off can never consume a later rejection, nor a later
 *   rejection steal a staged off, and arrival order is kept.
 * Records: four keys with a 6-bit count each. Overflow (a fifth key, or a count reaching 63) has one safe action:
 * QUARANTINE. Every further press is refused and every further off is swallowed, so no off is ever attributed to an
 * older held instance; held notes keep sounding until the next global boundary (Stop, CC 123, ALL OFF, project,
 * close), which releases or cuts every voice and lifts it. Counted in c_rej_over. */
static void q0_rej_add(uint32_t src, int32_t note)
{
    struct q0 *q = Q0;
    uint16_t key = REJ_KEY(src, note);
    int32_t e = -1;
    if (q->rej_quar) {
        q->c_rej_over++;
        return;
    }
    for (uint32_t i = 0; i < 4; i++) {
        if (q->rej[i] >> 10 && (q->rej[i] & 0x3FFu) == key) {
            if ((q->rej[i] >> 10) + 1u >= REJ_SAT) {
                q->rej_quar = 1;
                q->c_rej_over++;
                return;
            }
            q->rej[i] = (uint16_t)(q->rej[i] + REJ_ONE);
            return;
        }
        if (!(q->rej[i] >> 10) && e < 0)
            e = (int32_t)i;
    }
    if (e < 0) {
        q->rej_quar = 1;
        q->c_rej_over++;
        return;
    }
    q->rej[e] = (uint16_t)(key | REJ_ONE);
#if CORE0_RECOVER
    q->rstk &= (uint8_t)~(1u << e);
#endif
}

#if CORE0_RECOVER
/* Late-off gate: a press dropped while admission is CLOSED. Its record is STICKY: an accepted press of the
 * same key does not supersede it and a close (recovery, reinit, DSP load) does not clear it, so the dropped press's
 * own late off is swallowed instead of releasing a new same-pitch instance accepted after the reopen. Only an off
 * (or a global boundary while OPEN) consumes it. Overflow: quarantine that also survives the close (RF_QCL). */
static void q0_rej_drop(uint32_t src, int32_t note)
{
    struct q0 *q = Q0;
    q0_rej_add(src, note);
    if (q->rej_quar) {
        q->rf |= RF_QCL;
        return;
    }
    uint16_t key = REJ_KEY(src, note);
    for (uint32_t i = 0; i < 4; i++)
        if (q->rej[i] >> 10 && (q->rej[i] & 0x3FFu) == key)
            q->rstk |= (uint8_t)(1u << i);
}
#endif

/* An off at its arrival: 1 = swallowed (it belongs to a rejected press, or quarantine). */
static uint32_t q0_rej_off(uint32_t src, int32_t note)
{
    struct q0 *q = Q0;
    uint16_t key = REJ_KEY(src, note);
    if (q->rej_quar)
        return 1;
    for (uint32_t i = 0; i < 4; i++)
        if (q->rej[i] >> 10 && (q->rej[i] & 0x3FFu) == key) {
#if CORE0_RECOVER
            if ((q->rej[i] >> 10) == 1u) {
                q->rej[i] = 0;
                q->rstk &= (uint8_t)~(1u << i);
            } else {
                q->rej[i] = (uint16_t)(q->rej[i] - REJ_ONE);
            }
#else
            q->rej[i] = (q->rej[i] >> 10) == 1u ? 0 : (uint16_t)(q->rej[i] - REJ_ONE);
#endif
            return 1;
        }
    return 0;
}

static void q0_rej_accept(uint32_t src, int32_t note)
{
    struct q0 *q = Q0;
    uint16_t key = REJ_KEY(src, note);
    for (uint32_t i = 0; i < 4; i++)
#if CORE0_RECOVER
        if ((q->rej[i] & 0x3FFu) == key && !(q->rstk >> i & 1u))   /* a CLOSED drop is not superseded */
#else
        if ((q->rej[i] & 0x3FFu) == key)
#endif
            q->rej[i] = 0;
}

#if CORE0_RECOVER
/* keep: a boundary while admission is not OPEN (close, recovery, a cut while closed) keeps the sticky CLOSED-drop
 * records and a quarantine they caused; a global boundary while OPEN clears everything, as before. */
#define REJ_CLEAR(keep) q0_rej_clear(keep)
static void q0_rej_clear(uint32_t keep)
{
    struct q0 *q = Q0;
    uint32_t k = keep ? q->rstk : 0u;
    for (uint32_t i = 0; i < 4; i++)
        if (!(k >> i & 1u))
            q->rej[i] = 0;
    q->rstk = (uint8_t)k;
    if (keep && (q->rf & RF_QCL)) {
        q->rej_quar = 1;
    } else {
        q->rej_quar = 0;
        q->rf &= (uint8_t)~RF_QCL;
    }
}
#else
#define REJ_CLEAR(keep) q0_rej_clear()        /* without CORE0_RECOVER every boundary clears (keep not evaluated) */
static void q0_rej_clear(void)
{
    struct q0 *q = Q0;
    for (uint32_t i = 0; i < 4; i++)
        q->rej[i] = 0;
    q->rej_quar = 0;
}
#endif

/* A note event reached while our transaction is in flight: never lock, never touch N. Ownership is decided here. */
static void q0_reent_note(struct a1 *a, uint32_t src, int32_t note, uint32_t vel)
{
    struct q0 *q = Q0;
    q->c_reent++;
    if (vel) {                                /* a press: rejected, recorded for its off */
        q0_rej_add(src, note);
        return;
    }
    if (q0_rej_off(src, note)) {              /* the off of a rejected press: swallowed now */
        a->c_stale_off++;
        return;
    }
    if (q->noff < 4u) {
        q->offsnap[q->noff] = a->serial;      /* bound to the newest instance existing now */
        q->off[q->noff++] = (uint16_t)(src << 8 | ((uint32_t)note & 0x7Fu));
    } else {
        q->defer |= DEF_STOP;                 /* no room to stage it: release everything rather than hang a note */
    }
    q->defer |= DEF_OFFS;
}

static void q0_close(void)
{
    struct q0 *q = Q0;
    q->ph = Q_CLOSED; q0_trace(1u,0);
    q->reval = 0;
    q->slow = 0;
}

/* ---- Main pass ------------------------------------------------------------------------------------------------------- */

#if ENGINE_ABI3
/* The queue ABI of the resident file (0x300, or 0x302 for an engine with QUERY): the VERSION of its ready header. */
static uint32_t q0_ver(void)
{
    const uint8_t *header=abi3_engine_header();
    return header?q0_abi3_u32(header+20):Q0_VERSION;
}
#else
#define q0_ver() Q0_VERSION
#endif
static uint32_t q0_header_ok(struct q0 *q)
{
#if ENGINE_ABI3
    const uint8_t *header=abi3_engine_header();
    if (!header || !abi3_engine_eligible()) return 0;
    uint32_t ready[8]; q0_rd(Q0_MAGIC_AT,8,ready);
    return ready[0]==Q0_MAGIC && ready[1]==q0_abi3_u32(header+20) && ready[2]==Q0_READY &&
        ready[4]==q0_abi3_u32(header+32) && ready[5]==((uint32_t)header[44]|(uint32_t)header[45]<<8);
#else

    uint32_t h[2];
    q->c_hdr++;
    q0_rd(Q0_READY_AT, 1, h);                 /* READY first: it is written last */
    if (h[0] != Q0_READY)
        return 0;
    q0_rd(Q0_MAGIC_AT, 2, h);
    if (h[0] != Q0_MAGIC)
        return 0;
    if (h[1] != Q0_VERSION) {
        q->c_badver++;
        return 0;
    }
    return 1;
#endif
}

static void q0_request(struct q0 *q, uint32_t now)
{
    uint32_t r[4];
    #if ABI3_QUEUE_TRACE
    uint32_t qr[5]; q0_rd(Q0_REQ,5,qr);
    for(uint32_t qi=0;qi<4;qi++)r[qi]=qr[qi+1];
    if(region()){region()->ev[0]=qr[0];region()->ev[1]=qr[1];region()->ev[5]=1;}
#else
    q0_rd(Q0_ACK, 4, r);
#endif                      /* ACK, PROD, CONS, FAULT */
    q->prod = r[1];                           /* adopted; the ARM does not write PROD until the ACK */
    q->cons = r[2];
#if ENGINE_ABI3
    struct a1 *a=a1(); const uint8_t *header=abi3_engine_header();
    if (!a || !header || !abi3_engine_eligible()) { q->ph=Q_CLOSED; q0_trace(2u,0); return; }
    a->producer.wanted=q0_abi3_u32(header+40); a->producer.lanes=header[44]; a->producer.slots=header[46];
    a->producer.epoch=r[0];
    c3p_epoch_begin(&a->producer,(r[0]+1u)&M24); q0_abi3_sync(a);
#endif
    q->req = (r[0] + 1u) & M24;               /* every 24-bit value is valid, 0 included */
#if CORE0_RECOVER_TIMING
    q->t_ack0 = TICK();                       /* immediately before the REQ frame */
#endif
    q0_wr1(Q0_REQ, q->req);
    q->ph = Q_REQ_PH; q0_trace(3u,0);
    q->t_ph = q->t_poll = now;
    q->slow = 0;
    q->c_req++;
}

/* ACK seen: the opening barrier (the current envelope group; the reset restored the DSP's defaults) is admitted and
 * published before note sources see OPEN. No ALL OFF: the epoch reset hard-cleared the voices. */
static void q0_open(struct a1 *a, uint32_t now)
{
    struct q0 *q = Q0;
#if CORE0_BULK_EXCLUDE
    if (q->excl) {                            /* the reset has hard-cleared the voices: stay closed until a DSP load */
        q->ph = Q_CLOSED; q0_trace(4u,0);
        q->c_excl++;
        return;
    }
#endif
    uint32_t sem = eng_lock();
    q->epoch = q->req;
    q->cons = q->prod;
    q->t_read = now;
    q->reval = 0;
    q->ph = Q_OPEN; q0_trace(5u,0);
#if CORE0_BENCH
    q->bst |= BST_OPENED;
#endif
#if ENGINE_ABI3
    uint32_t values[26], hello[4];
    q0_abi3_sources(a,values);
    const uint8_t *file=abi3_engine_header();
    if (!file) { q->ph=Q_HEADER; eng_unlock(sem); return; }     /* the header is gone since the request: ask again from the header */
    ((volatile uint32_t *)hello)[0]=0x030004u|(q0_abi3_u32(file+20)&255u)<<8;       /* the ABI minor of the file (0 or 2) */
    ((volatile uint32_t *)hello)[3]=*(volatile uint16_t *)0x080101CAu;
    hello[1]=abi3_platform_offer()|(q0_abi3_u32(file+32)&4u);                        /* QUERY, to an engine that answers it */
    hello[2]=0x010020u|((uint32_t)a->producer.lanes<<12);
    uint32_t saved; __asm__ volatile("mrs %0, primask\ncpsid i":"=r"(saved)::"memory");
    uint32_t staged=c3p_epoch_ack(&a->producer,q->req,hello,values);
    __asm__ volatile("msr primask, %0"::"r"(saved):"memory");
    /* A refused barrier waits for room in N at the same epoch; a producer no longer waiting for this epoch (a flush
     * since the request) can never accept its ACK, so the next pass requests a new epoch from the header. */
    if (!staged) { q->ph=a->producer.waiting?Q_REQ_PH:Q_HEADER; q0_trace(6u,c3p_epoch_ack_diagnostic(&a->producer,q->req,hello,values)); eng_unlock(sem); return; }
    f3_epoch(a);                            /* FM 3: the engine holds no record after the epoch reset: every one is sent */
    q0_abi3_sync(a);
#else
    a->ad_pub = AD_DEFAULT;
    q->sr_pub = SR_DEFAULT;
#if FM_PATCH                                  /* the reset restored the DSP's FM defaults too (fm_patch.h) */
    q->fm_pub = (uint16_t)FM_DEF_PATCH;
    q->md_pub = FM_DEF_MOD;
#endif
    ad_barrier(a);
#endif
    a->phase = PH_OPEN;
    a->booted = 1;
    struct tm *t = tm();
    a->tm_gen = t ? t->gen : 0;
    eng_unlock(sem);
    q->c_open++;
}

/* After a bulk interval: header, ACK, FAULT, PROD, CONS fresh. Same identity: resume (mirrors rebuilt, published
 * voices and generations kept). Otherwise: full epoch recovery. */
static void q0_reconcile(struct a1 *a, uint32_t now)
{
    struct q0 *q = Q0;
#if CORE0_BULK_EXCLUDE
    if (q->excl) {                            /* no pause / ownership claim: the epoch recovery, then closed */
        q->reval = 0;
        q0_fail(a);
        return;
    }
#endif
    uint32_t h[3], r[4];
    q0_rd(Q0_MAGIC_AT, 3, h);
    #if ABI3_QUEUE_TRACE
    uint32_t qr[5]; q0_rd(Q0_REQ,5,qr);
    for(uint32_t qi=0;qi<4;qi++)r[qi]=qr[qi+1];
    if(region()){region()->ev[0]=qr[0];region()->ev[1]=qr[1];region()->ev[5]=1;}
#else
    q0_rd(Q0_ACK, 4, r);
#endif
    q->reval = 0;
    if (h[0] == Q0_MAGIC && h[1] == q0_ver() && h[2] == Q0_READY && r[0] == q->epoch && !r[3] && r[1] == q->prod
            && ((r[1] - r[2]) & M24) <= Q0_CAP) {
        q->cons = r[2];
        q->t_read = now;
        q->c_reval++;
        return;
    }
    q0_fail(a);
}

static void q0_deferred(struct a1 *a)
{
    struct q0 *q = Q0;
#if ENGINE_ABI3
    uint32_t d=q0_abi3_take_defer();
#else
    uint32_t d = q->defer;
    q->defer = 0;
#endif
    if (d & DEF_CLOSE)
        a1_close(a);
    if (d & DEF_OFFS) {
        for (uint32_t i = 0; i < q->noff; i++)
            a1_release_at(a, q->off[i] >> 8, q->off[i] & 0x7Fu, q->offsnap[i]);
        q->noff = 0;
#if ARP
        ARP_P->took = 0;                      /* a replayed off's MIDI-out leg went at its arrival: its decision is not
                                                 the decision of the event that flushed it */
#endif
    }
    if (d & DEF_STOP)
        release_all(a, WHY_STOP);
    if (d & DEF_CC123)
        release_all(a, WHY_CC123);
    if (d & DEF_CHOKE)
        all_off(a, WHY_CHOKE, 0);
    if (d & DEF_EDIT)
        all_off(a, WHY_EDIT, 0);
}

/* Deferred boundaries (events staged while our transaction was in flight) are applied before any later note event or
 * cut is admitted: a staged off still resolves to the instance that was held when it
 * arrived, and a staged Stop / choke / edit / close never reaches a note pressed after it. Every note entry and cut
 * entry runs this first (busy is clear there), and so does the Main pass. */
#define Q0_FLUSH(a)     do { if (Q0->defer && !Q0->busy) q0_deferred(a); } while (0)

static void q0_service(struct a1 *a)
{
    struct q0 *q = Q0;
    if (q->defer)
        q0_deferred(a);
#if CARD_DSP
    card_dsp_live(q);                         /* carddsp.c: a card engine's liveness (bookkeeping only) */
#endif
#if ENGINE_ABI3
    if (q->ph==Q_OPEN && a->producer.resync && !q->bulk && !q->excl) {
        q->ph=Q_RECOVER; q0_trace(7u,0); a->phase=PH_CLOSED;
    }
#endif
    if (q->ph == Q_CLOSED || q->ph == Q_QUAR)
        return;
    if (o1_faulted()) {                       /* O1 quarantine: closed, no further queue access, no healing */
        q->ph = Q_QUAR; q0_trace(8u,0);
        a1_close(a);
        return;
    }
    if (q->bulk)
        return;
    uint32_t now = TICK();
    if (q->ph == Q_RECOVER) {                 /* the in-flight producer has finished: purge, reset, then a new epoch */
        a1_close(a);
#if CORE0_RECOVER
        q->ph = (q->rf & RF_RINIT) ? Q_INIT : Q_HEADER; q0_trace(9u,0);
        q->rf &= (uint8_t)~(RF_RINIT | RF_POST);   /* a recovery ends a pending post-init check (a reinit, if any,
                                                      zeroes REJECTED again) */
#else
        q->ph = Q_HEADER; q0_trace(10u,0);
#endif
        q->t_ph = q->t_poll = now;
        q->slow = 0;
    }
#if CORE0_RECOVER
    /* The own reinit (Main only: bulk 0, not busy, no O1, checked above). Q_INIT: MAGIC, VERSION and a valid READY
     * (no overlapping initializer), FAULT and REJECTED 0 (no reinit over a faulted queue), INIT_COUNT recorded as c0,
     * RF_TX committed, t_ph stamped, then READY = 0 once. Q_INITW, once per pass, deciding on the tick read AFTER the
     * blocking header read: READY valid with INIT_COUNT c0 + 1 on two consecutive reads -> Q_HEADER (the existing
     * epoch and barrier follow; RF_POST: at that epoch's ACK REJECTED must still be 0, else CLOSED with excl). The
     * deadline Q0_WAIT_MS is NOT absolute: it bounds the wait while READY is invalid.
     * A completed init (both sightings consistent; the producer was closed throughout, so nothing could publish) is
     * accepted whatever the elapsed time, but not silently: confirmed Q0_WAIT_MS or more after READY=0 sets the
     * sticky RF_LATE (both sightings are post-read samples and the second is the later, so a late first sighting
     * makes the confirmation late too). Every other outcome (READY still invalid at the deadline, a count jump or
     * reset, MAGIC / VERSION changed, READY with the old count, a change between the sightings, an exclusion from
     * elsewhere) is CLOSED with excl, no retry. */
    if (q->ph >= Q_INIT) {                    /* the own reinit through READY (the DSP's existing init entry) */
        uint32_t h[4];
        if (q->excl)
            goto shut;
        q0_rd(Q0_MAGIC_AT, 4, h);
        if (h[0] != Q0_MAGIC || h[1] != q0_ver())
            goto shut;
        if (q->ph == Q_INIT) {
            if (h[2] != Q0_READY || (q->rf & RF_TX))   /* No overlapping initializer; one READY=0 per attempt */
                goto shut;
            uint32_t f[3];
            q0_rd(Q0_FAULT, 3, f);            /* FAULT, CONSUMED, REJECTED: never reinit over a faulted queue */
            if (f[0] || f[2])
                goto shut;
            q->init_c0 = h[3];
            q->rf = (uint8_t)((q->rf & ~RF_SEEN) | RF_TX);   /* committed BEFORE the frame: a transfer that begins
                                                                 from here on excludes (back-to-back rule) */
            __asm__ volatile("" ::: "memory");
#if CORE0_RECOVER_TIMING
            q->t_init_last = T_INCOMPLETE;    /* this attempt's outcome is unknown until the confirmation */
#endif
            q->t_ph = TICK();                 /* the deadline's origin: immediately before the single READY=0 frame */
            q0_wr1(Q0_READY_AT, 0);
            q->ph = Q_INITW; q0_trace(11u,0);
            return;
        }
        uint32_t want = (q->init_c0 + 1u) & M24;
        now = TICK();                         /* after the blocking header read: no decision on a stale tick */
        uint32_t late = (int32_t)(now - q->t_ph) >= (int32_t)Q0_WAIT_MS;
        if (h[2] == Q0_READY) {
            if (h[3] != want)
                goto shut;
            if (q->rf & RF_SEEN) {
#if CORE0_RECOVER_TIMING
                q->t_init_last = 0;           /* READY=0 frame -> this post-read tick, saturated */
                q0_tmax(&q->t_init_last, now - q->t_ph);
                q0_tmax(&q->t_init_max, now - q->t_ph);
                if (late && q->c_init_late != 0xFFu)
                    q->c_init_late++;
#endif
                q->ph = Q_HEADER; q0_trace(12u,0);
                q->t_ph = q->t_poll = now;
                q->rf = (uint8_t)((q->rf & ~(RF_SEEN | RF_TX)) | RF_POST);   /* confirmed: the attempt is over;
                                                                 its epoch ACK still owes the REJECTED check */
                if (late)
                    q->rf |= RF_LATE;         /* accepted after the deadline: reported (warning), sticky */
                q->c_init++;
                return;
            }
            q->rf |= RF_SEEN;                 /* READY and the new count: stable on the next pass */
            return;
        }
        if ((q->rf & RF_SEEN) || (h[3] != want && h[3] != q->init_c0) || late)
            goto shut;
        return;
shut:                                         /* uncertain: closed until a DSP load, no retry */
        q->rf &= (uint8_t)~RF_POST;           /* also the post-init epoch's refusals (pre-REQ, post-ACK) */
        q->excl = 1;
        q->ph = Q_CLOSED; q0_trace(13u,0);
        q->c_excl++;
        return;
    }
#endif
    if (q->ph == Q_OPEN) {
#if CORE0_RECOVER
        if (q->reval || q->excl)              /* excl while OPEN: another task's claim: reconcile, then closed */
#else
        if (q->reval)
#endif
            q0_reconcile(a, now);
        else if ((int32_t)(now - q->t_read) >= (int32_t)Q0_REFRESH_MS)
            q0_refresh(a);                    /* health (FAULT, distance) every 50 ms while OPEN, drained or not:
                                                 a policy under the Main / bus progress assumption, not a stall
                                                 detector */
        return;
    }
    if (q->slow && (int32_t)(now - q->t_poll) < (int32_t)Q0_SLOW_MS)
        return;
    q->t_poll = now;
    if (q->ph == Q_HEADER) {
        if (q0_header_ok(q)) {
#if CORE0_RECOVER
            /* The epoch after an own reinit (RF_POST): fail before the request. The reinit zeroed FAULT and REJECTED
             * (the DSP initializer), so a non-zero FAULT or REJECTED here is a queue fault since the reinit: no REQ,
             * CLOSED with excl, no retry (the reinit's own exclusion). A fault after this read is caught by the
             * REJECTED read after the ACK (Q_REQ_PH). Other epochs (boot; a runtime recovery, which requests BECAUSE of
             * a fault) are unchanged. */
            if (q->rf & RF_POST) {
                uint32_t f[3];
                q0_rd(Q0_FAULT, 3, f);        /* FAULT, CONSUMED, REJECTED */
                if (f[0] || f[2])
                    goto shut;
            }
#endif
            q0_request(q, now);
        }
        else if (!q->slow && (int32_t)(now - q->t_ph) >= (int32_t)Q0_WAIT_MS) {
            q->slow = 1;
            q->c_nohdr++;
        }
    } else if (q->ph == Q_REQ_PH) {
        uint32_t r[4];
        #if ABI3_QUEUE_TRACE
    uint32_t qr[5]; q0_rd(Q0_REQ,5,qr);
    for(uint32_t qi=0;qi<4;qi++)r[qi]=qr[qi+1];
    if(region()){region()->ev[0]=qr[0];region()->ev[1]=qr[1];region()->ev[5]=1;}
#else
    q0_rd(Q0_ACK, 4, r);
#endif
        if (r[0] == q->req && !r[3] && r[1] == q->prod && r[2] == q->prod) {
#if CORE0_RECOVER_TIMING
            q0_tmax(&q->t_ack_max, TICK() - q->t_ack0);  /* after the ACK read and its checks */
#endif
#if CORE0_RECOVER
            /* The epoch after an own reinit (RF_POST): fail closed on REJECTED before anything opens. The DSP's
             * queue_new_epoch clears FAULT before it ACKs, so a queue_fault between the reinit and this ACK leaves
             * FAULT 0 here; REJECTED survives the epoch (only the DSP initializer zeroes it, and the reinit did) and
             * queue_fault, the only writer that sets FAULT, increments it in the same routine. Non-zero (or no frame:
             * Q0_NONE): no open, no barrier, CLOSED with excl, no retry (the reinit's own exclusion). */
            if (q->rf & RF_POST) {
                q->rf &= (uint8_t)~RF_POST;
                q0_rd(Q0_REJECTED, 1, r);
                if (r[0])
                    goto shut;                /* into the reinit block's exclusion tail (no VLA in scope) */
            }
#endif
            q0_open(a, now);
        } else if (!q->slow && (int32_t)(now - q->t_ph) >= (int32_t)Q0_WAIT_MS) {
            q->slow = 1;
            q->c_noack++; q0_trace(40,0);
        }
    }
}

/* ---- bulk SHI intervals (o1wait.c wrappers, Main task) ------------------------------------------------------------- */

#if CORE0_BENCH
/* Request silence before a bulk interval that begins after this queue has opened since the latest DSP load.
 * The request uses a new epoch and waits up to Q0_SILENCE_MS with a poll backstop. An accepted ACK increments c_silence;
 * a timeout or fault increments c_loud. The transfer proceeds either way, so this request cannot guarantee silence.
 * Recovery builds may reinitialize after an ACK with FAULT 0; other cases remain excluded until a DSP load.
 * Main task, outside locks and holds; q0_rd / q0_wr1 invalidate the address cache. */
static void q0_silence(struct a1 *a)
{
    struct q0 *q = Q0;
    uint32_t r[4];
    #if ABI3_QUEUE_TRACE
    uint32_t qr[5]; q0_rd(Q0_REQ,5,qr);
    for(uint32_t qi=0;qi<4;qi++)r[qi]=qr[qi+1];
    if(region()){region()->ev[0]=qr[0];region()->ev[1]=qr[1];region()->ev[5]=1;}
#else
    q0_rd(Q0_ACK, 4, r);
#endif
    uint32_t req = (r[0] + 1u) & M24, t0 = TICK();
    q0_wr1(Q0_REQ, req);
    q->req = req;
    for (uint32_t n = 0; n < Q0_SILENCE_POLLS && (int32_t)(TICK() - t0) <= (int32_t)Q0_SILENCE_MS; n++) {
#if CORE0_RECOVER
        #if ABI3_QUEUE_TRACE
    uint32_t qr[5]; q0_rd(Q0_REQ,5,qr);
    for(uint32_t qi=0;qi<4;qi++)r[qi]=qr[qi+1];
    if(region()){region()->ev[0]=qr[0];region()->ev[1]=qr[1];region()->ev[5]=1;}
#else
    q0_rd(Q0_ACK, 4, r);
#endif                  /* ACK..FAULT: quiet = ACK with FAULT 0 */
        if (r[0] == req && !r[3]) {
#else
        q0_rd(Q0_ACK, 1, r);
        if (r[0] == req) {
#endif
            q->c_silence++;
#if CORE0_RECOVER_TIMING
            q0_tmax(&q->t_ack_max, TICK() - t0);
#endif
            break;
        }
    }
#if CORE0_RECOVER
    uint32_t loud = r[0] != req || r[3];
#else
    uint32_t loud = r[0] != req;
#endif
    if (loud)
        q->c_loud++;
    if (q->ph != Q_RECOVER)
        q0_fail(a);                           /* one recovery count per fault: a pending recovery is not counted twice */
#if CORE0_RECOVER
    if (loud)                                 /* only a loud entry excludes; an ACKed one reinits after the transfer */
#endif
        q->excl = 1;
}
#endif

static void q0_bulk_enter(void)
{
    struct a1 *a = a1();
    if (!a)
        return;
    struct q0 *q = Q0;
#if CORE0_RECOVER
    if (q0_foreign()) {                       /* another task: claim under BUS_SEM, excluded, nothing else */
        SEM_TAKE(BUS_SEM);
        __atomic_add_fetch(&q->bulk, 1, __ATOMIC_RELAXED);
        q->excl = 1;
        q->c_xtask += q->c_xtask != 0xFFu;   /* entries (a pack counts 1 + its slots), saturating: diagnostic */
        q0_give();
        return;
    }
#endif
    if (q->busy & B_BUS)
        q->c_mid++;                           /* unexpected bulk entry inside a queue hold */
#if CORE0_BENCH
    if (!q->bulk) {
        q->bst &= (uint8_t)~BST_LIVE;
        if ((q->bst & BST_OPENED) && q->ph != Q_QUAR) {
            q->bst |= BST_LIVE;               /* after an OPEN: the runtime rule, never the startup exemption */
#if CORE0_RECOVER
            if ((q->rf & RF_TX) || q->ph >= Q_INIT) {   /* back-to-back: READY=0 may have been sent: exclude until
                                                             a DSP load, no retry */
                q->excl = 1;
                q->c_loud++;
            } else if (q->ph != Q_CLOSED) {   /* CLOSED here = already excluded at an ACK: the reset hard-cleared.
                                                 A reinit still pending (RF_RINIT, READY=0 not sent) re-quiesces
                                                 here like any other runtime entry */
                if (!q->busy && !o1_faulted()) {
                    q0_silence(a);
                } else {
                    q->c_loud++;
                    q->excl = 1;              /* the request was impossible: never a reinit after it */
                }
            }
#else
            if (q->ph != Q_CLOSED) {          /* CLOSED here = already excluded at an ACK: the reset hard-cleared */
                if (!q->busy && !o1_faulted())
                    q0_silence(a);
                else
                    q->c_loud++;
            }
#endif
        }
    }
#endif
#if CORE0_RECOVER
    __atomic_add_fetch(&q->bulk, 1, __ATOMIC_RELAXED);   /* another task may claim concurrently */
#else
    q->bulk++;
#endif
    q->c_bulk++;
}

static void q0_bulk_leave(void)
{
    if (!a1())
        return;
    struct q0 *q = Q0;
#if CORE0_RECOVER
    if (q0_foreign()) {                       /* another task: its claim ends; Main finalizes nothing for it */
        __atomic_sub_fetch(&q->bulk, 1, __ATOMIC_RELAXED);
        return;
    }
    if (q->bulk && !__atomic_sub_fetch(&q->bulk, 1, __ATOMIC_RELAXED)) {
#else
    if (q->bulk && !--q->bulk) {
#endif
#if CORE0_BULK_EXCLUDE
        /* Bulk exclusion policy: close admission after a transfer. An open queue requests epoch recovery;
         * a queue not yet open closes directly. The pacing and recovery options below refine this policy. */
#if CORE0_BENCH
        /* Startup content: the composition restore's transfers follow the DSP ready tail. A
         * bulk interval that began before the queue was EVER OPEN since the latest DSP load published nothing and found
         * nothing of ours sounding, and admission restarts after it, so the epoch reset that opens the queue comes
         * after the transfer: it does not exclude.
         * After any OPEN (also during a recovery or a new admission): the runtime rule, excluded. */
        if (!(q->bst & BST_LIVE)) {           /* never OPEN since the latest DSP load: genuine startup */
            if (q->ph == Q_HEADER || q->ph == Q_REQ_PH) {
                q->ph = Q_HEADER; q0_trace(14u,0);
                q->t_ph = q->t_poll = TICK();
                q->slow = 0;
                q->c_boot_bulk++;
            }
            return;
        }
#if CORE0_RECOVER
        /* The pre-transfer epoch was ACKed with FAULT 0 (excl clear): the pending recovery (Q_RECOVER) purges, the own
         * reinit runs (Q_INIT, Q_INITW), then a NEW epoch and the barrier, as at startup. Loud or impossible:
         * excluded as before. */
        if (q->ph == Q_OPEN) {                /* the epoch request was impossible (busy / O1): as without it */
            q->excl = 1;
            q->reval = 1;
        } else if (!q->excl && q->ph == Q_RECOVER) {
            q->rf |= RF_RINIT;                /* silent: the own reinit at the next pass */
        }
#else
        q->excl = 1;
        if (q->ph == Q_OPEN)                  /* the epoch request was impossible (busy / O1): as without it */
            q->reval = 1;
#endif
        return;
#endif
        q->excl = 1;
        if (q->ph == Q_OPEN)
            q->reval = 1;                     /* the next Main pass: q0_fail -> epoch -> closed at the ACK */
        else if (q->ph != Q_QUAR)
            q->ph = Q_CLOSED; q0_trace(15u,0);
#else
        if (q->ph == Q_OPEN)
            q->reval = 1;
#endif
    }
}

#if CORE0_RECOVER
/* Allocator validation. Inside a transfer interval, a stock allocator answer outside the real pool
 * (POOL_LO + 0x1000 i up to POOL_HI, 4 KiB aligned; the receiver itself accepts any
 * destination) is refused: hook_fs_alloc returns 0, the stock slot body's 'exhausted' path ends that upload before
 * any PCM goes to the address, and the synth path is excluded until a DSP load (no reinit, no reopen). */
static uint32_t q0_alloc_bad(uint32_t r)
{
    struct q0 *q = Q0;
    if (!q->bulk || (!(r & 0xFFFu) && r - POOL_LO <= POOL_HI - POOL_LO))   /* bulk > 0: an enter passed a1() */
        return 0;
    q->excl = 1;
    q->c_alloc_bad++;
    return 1;
}
#endif

#if CORE0_BENCH
/* ---- SysEx 0F: read-only core-0 telemetry ---------------------------------------------------------
 * Request F0 00 20 29 00 60 0F <n1> <n0> F7 (exactly 10 bytes: a 14-bit request nonce chosen by the host, echoed so
 * a stale reply cannot pass for a fresh one; anything else is ignored). hook_sysex runs in the Main task.
 * Reply, TELEM_LEN = 157 bytes (173 with CORE0_RECOVER), every value big-endian 7-bit digits:
 *   F0 00 20 29 00 60 0F <status> <ph> <flags> <n1> <n0>
 *   <11 DSP words x 4 digits: MAGIC VERSION READY, REQ ACK PROD CONS FAULT CONSUMED REJECTED TICK (X:4D07, calls to
 *    queue_poll: two reads apart show foreground progress; a diagnostic, never a reason to recover)> (0 unless
 *    status 0)
 *   <4 ARM words x 4 digits: prod mirror, cons mirror, epoch, req>
 *   <28 counters x 3 digits: hdr badver nohdr noack req open full rd fault bulk batch ent rel reent cancel reval mid
 *    bulk_drop rej_over (struct q0 order), excl, hold_wait split silence loud boot_bulk telem telem_busy, overflow>
 *   CORE0_RECOVER only (TELEM_LEN 173): <INIT_COUNT x 4 digits (0 unless status 0)> <c_init rf c_xtask c_alloc_bad
 *    x 3 digits>; ph also INIT (6) and INITW (7); the first bounded read covers 4 words (+ INIT_COUNT)
 *   OPTIONAL CORE0_RECOVER_TIMING (TELEM_LEN 185): then <t_ack_max t_init_max t_init_last c_init_late x 3 digits>
 *    (ticks; 0xFFFE saturated, 0xFFFF incomplete)
 *   F7
 * status 0: DSP words read now; 1: not idle, no DSP access (a bulk interval, our transaction, an envelope or note
 * entry pending, or a voice held or inside its release deadline); 2: no DSP access allowed (closed before the ready
 * tail or during a DSP load, or O1 quarantine). flags: b0 bulk, b1 busy, b2 not quiet, b3 O1 fault, b4 excluded,
 * b5 rejection quarantine, b6 reconcile pending. Bounded: two reads (3 + 8 words), each its own hold under the bus
 * semaphore with the address cache invalidated (the next write re-addresses); never inside a write hold; no write.
 * Operator rule on top (tool side, as cmd 08): the sequencer stopped, no pack, sample or project loading. */
#if ABI3_QUEUE_TRACE
#if FAR_PART
#include "cre3state.h"
/* Query-only ARM snapshots. No DSP I/O, caller-controlled address or state. */
static uint32_t q0_pg_diagnostic(uint32_t cached,uint32_t res,uint32_t fb,
                                 uint32_t edits,uint32_t refused)
{return (cached&1u)|((res&3u)<<1)|((fb&31u)<<3)|((edits&255u)<<8)|((refused&255u)<<16);}
static uint32_t q0_arm_bank(const struct cre3l_state *l,uint32_t kind,uint32_t crc,uint32_t ready)
{
    if(!l || !ready || !kind || kind>127 || !l->candidate_valid || !l->resident_valid ||
       !cre3l_equal(&l->candidate,&l->resident) || l->resident.engine_class!=kind ||
       l->resident.body_crc!=crc)return 0;
    /* current[10] immediately follows the immutable loader/key reservation. */
    const uint8_t *v=(const uint8_t *)(l+1);
    return 0x1000000u|v[0]|((uint32_t)v[1]<<8)|((uint32_t)v[2]<<16);
}
static void q0_telem(const uint8_t *m,uint32_t len)
{
    struct state *s=region(); if(len!=10 || !s)return;
    uint32_t words[38],bank,pm; __asm__ volatile("mrs %0,primask\ncpsid i":"=r"(pm)::"memory");
    for(uint32_t i=0;i<32;i++)words[i]=s->ev[i]; words[32]=s->ev_seq;
    words[5]=q0_pg_diagnostic(words[5],PG->res,PG->fb,PG->edits,PG->refused);
    words[33]=s->ui; words[34]=(PG->open&1u)|((uint32_t)(s->mode&127u)<<1)|((uint32_t)PG->view<<8)|((uint32_t)PG->sv_in<<16)|((uint32_t)PG->sv_gen<<24);
    struct tm *t=tm(); words[35]=t?t->gen:0; uint32_t h=2166136261u; if(t)for(uint32_t j=0;j<16;j++)h=(h^t->rec[7][j])*16777619u; words[36]=t?h:0; uint32_t ch=pl_channel(rw(PL_R_CELL),A1_T),value=ch?PL_GET(ch,0):0xFFFFFFFFu;
    struct a1 *a=a1();struct eo *e=eo();
    uint32_t bound=*(volatile uint8_t *)(CRE3L_STATE_AT+CRE3L_SAMPLE_SOUND_OFFSET)&128u;
    words[37]=a && e && A_ENG(a) && e->r_pair==1 && e->r_kind==A_ENG(a) && !e->r_fault &&
        a->producer.open && a->producer.slots && bound && value<a->producer.slots?value:0xFFFFFFFFu;
    bank=q0_arm_bank((const struct cre3l_state *)CRE3L_STATE_AT,a?A_ENG(a):0,e?e->r_crc:0,
        a && e && e->r_pair==1 && e->r_kind==A_ENG(a) && !e->r_fault &&
        a->producer.open && Q0->ph==Q_OPEN && !Q0->busy && !Q0->bulk && !Q0->excl);
    __asm__ volatile("msr primask,%0"::"r"(pm):"memory");
    volatile uint8_t r[205]; header(r,0x0F); r[7]=7;r[8]=m[7]&127;r[9]=m[8]&127;
    volatile uint8_t *p=r+10;
    for(uint32_t i=0;i<38;i++){put7(p,words[i],5);p+=5;}
    put7(p,bank,4);p+=4;
    *p++=0xF7; uint32_t out[2]={(uint32_t)r,(uint32_t)(p-r)};TX_SYSEX(*(volatile uint32_t *)TX_PORT_PTR,1,out);
}
#endif
#elif !ABI3_FM_ACCEPTANCE && !ABI3_GENERAL_BENCH
#if CORE0_RECOVER_TIMING
#define TELEM_LEN       (12u + 4u * 16u + 3u * 36u + 1u)   /* + t_ack_max t_init_max t_init_last c_init_late */
#elif CORE0_RECOVER
#define TELEM_LEN       (12u + 4u * 16u + 3u * 32u + 1u)   /* + INIT_COUNT (4 digits); c_init rf c_xtask c_alloc_bad (3) */
#else
#define TELEM_LEN       (12u + 4u * 15u + 3u * 28u + 1u)
#endif
_Static_assert(__builtin_offsetof(struct q0, c_rej_over) - __builtin_offsetof(struct q0, c_hdr) == 2 * 18
               && __builtin_offsetof(struct q0, c_telem_busy) - __builtin_offsetof(struct q0, c_hold_wait) == 2 * 6
               && __builtin_offsetof(struct q0, req) == 12, "telemetry blocks are contiguous (19 + 7 u16, 4 u32)");

static uint32_t q0_quiet(struct a1 *a)
{
    uint32_t now = TICK();
    if (a->nq_n || a->pq_alloff || a->pq_kill)
        return 0;
    for (uint32_t v = 0; v < 4; v++) {
        struct a1voice *x = &a->v[v];
        if (x->state == V_HELD || (x->state == V_REL && (int32_t)(now - a->dl[v]) < 0))
            return 0;
    }
    return 1;
}

#if !ABI3_FAR_TELEM || FAR_PART
static void q0_telem(const uint8_t *m, uint32_t len)
{
    struct a1 *a = a1();
    if (len != 10 || !a)
        return;
    struct q0 *q = Q0;
    volatile uint8_t r[TELEM_LEN];            /* every byte is written below */
    header(r, 0x0F);
    uint32_t quiet = q0_quiet(a), flt = o1_faulted();
#if ENGINE_OPT
#if ENGINE_PACK
    uint32_t loaded = (q->ph != Q_CLOSED || q->excl) && eo_res_engine();   /* the stock pair: "not loaded" */
#else
    uint32_t loaded = (q->ph != Q_CLOSED || q->excl) && A_ENG(a);   /* no engine: "not loaded" */
#endif
#else
    uint32_t loaded = q->ph != Q_CLOSED || q->excl;
#endif
    uint32_t st = (flt || q->ph == Q_QUAR || !loaded) ? 2u : (q->bulk || q->busy || !quiet) ? 1u : 0u;
#if CORE0_RECOVER
    uint32_t w[12];
    if (!st) {
        q0_rd(Q0_MAGIC_AT, 4, w);             /* MAGIC VERSION READY INIT_COUNT */
        w[11] = w[3];
        q0_rd(Q0_REQ, 8, w + 3);
#else
    uint32_t w[11];
    if (!st) {
        q0_rd(Q0_MAGIC_AT, 3, w);
        q0_rd(Q0_REQ, 8, w + 3);
#endif
        q->c_telem++;
    } else if (st == 1) {
        q->c_telem_busy++;
    }
    r[7] = (uint8_t)st;
    r[8] = q->ph;
    r[9] = (uint8_t)((q->bulk ? 1 : 0) | (q->busy ? 2 : 0) | (quiet ? 0 : 4) | (flt ? 8 : 0) | (q->excl ? 16 : 0)
                     | (q->rej_quar ? 32 : 0) | (q->reval ? 64 : 0));
    r[10] = m[7] & 0x7Fu;                     /* the request nonce, echoed */
    r[11] = m[8] & 0x7Fu;
#if CORE0_RECOVER_TIMING
    uint32_t v[52], n = 0;                    /* the CORE0_RECOVER layout, then t_ack_max t_init_max t_init_last
                                                 c_init_late */
#elif CORE0_RECOVER
    uint32_t v[48], n = 0;                    /* 11 DSP + 4 ARM words (4 digits), then 28 counters (3 digits); tail:
                                                 INIT_COUNT (4 digits), c_init, rf, c_xtask, c_alloc_bad (3) */
#else
    uint32_t v[43], n = 0;                    /* 11 DSP + 4 ARM words (4 digits), then 28 counters (3 digits) */
#endif
    for (uint32_t i = 0; i < 11; i++)
        v[n++] = st ? 0u : w[i];
    for (uint32_t i = 0; i < 4; i++)
        v[n++] = (&q->prod)[i];               /* prod, cons, epoch, req */
    for (uint32_t i = 0; i < 19; i++)
        v[n++] = (&q->c_hdr)[i];              /* c_hdr .. c_rej_over, in struct order */
    v[n++] = q->c_excl;
    for (uint32_t i = 0; i < 7; i++)
        v[n++] = (&q->c_hold_wait)[i];        /* hold_wait, split, silence, loud, boot_bulk, telem, telem_busy */
    v[n++] = a->c_overflow;
#if CORE0_RECOVER
    v[n++] = st ? 0u : w[11];
    v[n++] = q->c_init;
    v[n++] = q->rf;
    v[n++] = q->c_xtask;
    v[n++] = q->c_alloc_bad;
#endif
#if CORE0_RECOVER_TIMING
    v[n++] = q->t_ack_max;
    v[n++] = q->t_init_max;
    v[n++] = q->t_init_last;
    v[n++] = q->c_init_late;
#endif
    volatile uint8_t *p = r + 12;
    for (uint32_t i = 0; i < n; i++) {
#if CORE0_RECOVER
        uint32_t d = i < 15 || i == 43 ? 4u : 3u;
#else
        uint32_t d = i < 15 ? 4u : 3u;
#endif
        put7(p, v[i], (int)d);
        p += d;
    }
    *p = 0xF7;                                /* p = r + TELEM_LEN - 1 */
    uint32_t out[2] = {(uint32_t)r, sizeof r};
    TX_SYSEX(*(volatile uint32_t *)TX_PORT_PTR, 1, out);
}

#endif /* full telemetry body: default paths or Far */
#else /* fixed active-engine trial snapshot replaces diagnostic telemetry */
#if FAR_PART
#include "cre3_trial_snapshot.h"
static void q0_telem(const uint8_t *m, uint32_t len) { c3t_snapshot(m,len); }
#endif
#endif /* ABI3_FM_ACCEPTANCE */


#if BENCH_METER_READ
/* SysEx 08, the restricted core-0 meter readout (requires BENCH_METER_READ=1; not in the 0.2 firmware):
 *   request F0 00 20 29 00 60 08 <n1> <n0> <a1> <a0> <c> F7        nonce n (14 bit), word offset a from X:$5C00, count c
 *   reply   F0 00 20 29 00 60 08 <st> <n1> <n0> <a1> <a0> <c> <c x 4 digits> F7     (no words when st is 3)
 * st 0: words read; 1: not idle; 2: no DSP access allowed (the 0F status rule, q0_telem); 3: refused (length, a
 * byte above 0x7F, c not 1..16, a + c above $260: the window [0x5C00, 0x5E60)); 4: the reply deadline passed. The
 * idle rule and the deadline are checked before EVERY word; a refusal or a stop makes no further DSP access, and
 * every word of a reply that is not st 0 is zero. Each word is one q0_rd (bus semaphore, address cache invalidated
 * after it, never inside a write hold since the hold is part of the rule); core 0, X only; no write path. */
#define MR_LO           0x5C00u
#define MR_WORDS        0x260u          /* [0x5C00, 0x5E60): 608 words (schema window_end_exclusive) */
#define MR_MAX          16u
#define MR_DEADLINE_MS  50u

/* The 0F status rule (q0_telem's expression, the same fields in the same order), 2 without struct a1. */
__attribute__((noinline)) static uint32_t q0_meter_st(void)
{
    struct a1 *a = a1();
    if (!a)
        return 2u;
    struct q0 *q = Q0;
    uint32_t quiet = q0_quiet(a), flt = o1_faulted();
#if ENGINE_OPT
#if ENGINE_PACK
    uint32_t loaded = (q->ph != Q_CLOSED || q->excl) && eo_res_engine();   /* the stock pair: "not loaded" */
#else
    uint32_t loaded = (q->ph != Q_CLOSED || q->excl) && A_ENG(a);   /* no engine: "not loaded" */
#endif
#else
    uint32_t loaded = q->ph != Q_CLOSED || q->excl;
#endif
    return (flt || q->ph == Q_QUAR || !loaded) ? 2u : (q->bulk || q->busy || !quiet) ? 1u : 0u;
}

__attribute__((noinline)) static void q0_meter(const uint8_t *m, uint32_t len)
{
    uint8_t r[14 + 4 * MR_MAX];               /* escapes to TX_SYSEX through out[]: every byte sent is written */
    uint32_t w[MR_MAX], st = 3, c = 0, bad = len != 13, addr = 0;
    header((volatile uint8_t *)r, 0x08);
    for (uint32_t i = 0; i < 5; i++) {        /* message bytes beyond len are never read */
        uint32_t b = len == 13 ? m[7 + i] : 0u;
        bad |= b & 0x80;
        r[8 + i] = (uint8_t)(b & 0x7F);
    }
    if (!bad) {
        c = m[11];
        addr = (uint32_t)m[9] << 7 | m[10];   /* < 2^14, c <= 127: no wrap in the sum */
        if (c - 1u < MR_MAX && addr + c <= MR_WORDS)
            st = 0;
        addr += MR_LO;
    }
    if (st)
        c = 0;
    uint32_t t0 = TICK();
    for (uint32_t i = 0; !st && i < c; i++) {
        st = q0_meter_st();
        if (!st && TICK() - t0 > MR_DEADLINE_MS)
            st = 4;
        if (!st)
            q0_rd(addr + i, 1, &w[i]);
    }
    r[7] = (uint8_t)st;
    for (uint32_t i = 0; i < c; i++)
        put7((volatile uint8_t *)r + 13 + 4 * i, st ? 0u : w[i], 4);
    r[13 + 4 * c] = 0xF7;
    uint32_t out[2] = {(uint32_t)r, 14 + 4 * c};
    TX_SYSEX(*(volatile uint32_t *)TX_PORT_PTR, 1, out);
}
#endif
#endif
