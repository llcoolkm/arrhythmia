/* SPDX-License-Identifier: MIT
 * FM 3, firmware side (format minor 2, kind 7 on surface 0, kinds 8 to 11 on surface 2): the sound page, the sound store of the
 * project, the transport to the engine and QUERY q 4. The logic is fm3core.h (pure, host tested); this file binds it to the project
 * block (trackmodes.c), the producer (cre3producer.h, core0feed.c) and the page (synthpage.c).
 *
 * Store: up to seven shaped sounds, each in a patch slot of track 1 to 7 of the project block (fm3core.h). A shaped sound is
 * sent to the engine as engine parameters 32 + 20 e + w, the record unbound first, the slot last. The Main pass (f3_main,
 * from hook_a1_tick) does all of it: the feeder (one record when the producer is idle, a block apart), the query job (the
 * factory sound, four answers of five words), the pending edit of the page. Input handlers only note what was pressed.
 * The factory sound of the shown sound is kept in a free store slot (version 2) while the page shows it: there is no RAM for a
 * copy (struct a1, q0, pg, state and tm are full, the heap margin is 56 bytes). Every write of the block is a tm_edit (the CRC
 * and the block under the scheduler suspension); what the engine must hear follows from the new record (a delta of the changed
 * words, or the full send when the engine does not hold the record yet). */
#if ENGINE_ABI3 && !FAR_PART
#include "fm3core.h"
#define F3A (&Q0->f3a)
#define F3B (&Q0->f3b)
#define F3_VIEW 3u                      /* PG->view of the sound page */
#define F3_PACE_MS 20u                  /* knob deltas are one edit at most every 20 ms (the FM page pattern) */
#define F3_WAIT_MS 100u                 /* a request that gets no reply, a copy that does not complete: given up */
#define F3_CODEC 3u                     /* byte 0 of a store slot */

struct f3x { const struct cre3_facts *f; struct tm *t; volatile uint8_t *slots; uint32_t key, now; struct f3d d; };      /* now: the tick of the pass */

/* The facts, the descriptor, the key and the store of the project block; 0 if the engine is not FM 3 or the block is not ours to read. */
static uint32_t f3_fm3(const struct cre3_facts *f,struct f3d *d)
{
    return f && f->h[24]==1 && f->h[20]==2 && (f->h[32]&4) && f3_desc(f,d);      /* class 1, ABI 0x302 with QUERY, a descriptor */
}
/* 0: the engine is not FM 3 (the facts, the descriptor, the key). 1: it is, and the project block is not ours to read: every slot is
 * unused (x->slots is 0; the feeder unbinds what the engine holds). 2: the store of the project block is x->slots. */
static uint32_t f3_open(struct f3x *x)
{
    x->f=abi3_resident_facts();
    x->t=tm();
    x->slots=0;
    if(!f3_fm3(x->f,&x->d))return 0;
    x->key=c3ec_key(x->f);
    if(!x->key || !x->t)return 0;
    if(!x->t->store || x->t->why>TM_EMPTY)return 1;
    x->slots=(volatile uint8_t *)(x->t->store+TM_EXT+F3_AT);
    return 2;
}
static uint32_t f3_view_on(void)
{
    struct f3d d;
    return f3_fm3(engctl_visible_facts(),&d);
}
static uint32_t f3_page_on(void){return PG->open && PG->view==F3_VIEW;}
static uint32_t f3_sound(void)
{
    uint32_t ch=pl_channel(rw(PL_R_CELL),A1_T);
    return ch?PL_GET(ch,0):0xFFFFFFFFu;
}
/* The cleaned record the page shows for the sound: the shaped sound, else the whole copy of the factory sound; 0 if there is none.
 * e and ver (1 shaped, 2 copy) say which. */
static uint32_t f3_shown(const struct f3x *x,uint32_t sound,uint8_t *out,uint32_t *e,uint32_t *ver)
{
    uint32_t i=f3_find(x->slots,x->key,&x->d,sound,0),v=1;
    if(i>=F3_SLOTS) {
        i=f3_find(x->slots,x->key,&x->d,sound,1);v=2;
        if(i<F3_SLOTS && x->slots[64u*i+62]!=15)i=F3_SLOTS;
    }
    if(i>=F3_SLOTS)return 0;
    f3_clean(x->f,&x->d,(const uint8_t *)(x->slots+64u*i+6),out);
    *e=i;*ver=v;
    return 1;
}

/* The shown sound of the page for the painter and the pad handler: 0 if the engine is not FM 3, else 1 + whether rec holds its record. */
static uint32_t f3_current(struct f3x *x,uint8_t *rec)
{
    uint32_t e,ver,sound=f3_sound();
    if(f3_open(x)<2)return 0;
    return 1u+(sound<x->f->h[46] && f3_shown(x,sound,rec,&e,&ver));
}

/* ---- the project block ---- */
/* flags: bit 0 zero the slot first, bit 1 only the bytes the query job takes (f3_q_takes). n bytes from record byte lo, taken from
 * src[lo..]. ver 0 writes no header; ver 2 sets the parts mask (ORed unless the slot was zeroed). */
struct f3w { uint8_t e, from, ver, sound, mask, lo, n, flags; const uint8_t *src; };
/* tm_edit callback: slot e is in the state `from` (and holds `sound` unless it is 0xFF), the same check that the caller made. */
static uint32_t f3_write_cb(volatile uint8_t *b,uint32_t arg)
{
    const struct f3w *w=(const struct f3w *)arg;
    const struct cre3_facts *f=abi3_resident_facts();
    struct f3d d;
    if(!f || !f3_desc(f,&d) || w->e>=F3_SLOTS)return TS_REFUSED;
    uint32_t key=c3ec_key(f);
    volatile uint8_t *p=b+F3_AT+64u*w->e;
    if(f3_state(p,key,d.R)!=w->from || (w->from!=F3_FREE && w->sound!=0xFFu && p[6]!=w->sound))return TS_REFUSED;
    uint32_t keep=p[62];
    if(w->flags&1)for(uint32_t i=0;i<64;i++)p[i]=0;
    if(w->ver) {p[0]=F3_CODEC;p[1]=w->ver;for(uint32_t i=0;i<4;i++)p[2+i]=(uint8_t)(key>>(8*i));}
    uint32_t last=(uint32_t)w->lo+w->n<d.R?(uint32_t)w->lo+w->n:d.R;
    for(uint32_t i=w->lo;i<last;i++)
        if(!(w->flags&2) || f3_q_takes(F3A,&d,i))p[6+i]=w->src[i];
    if(w->ver)p[62]=(uint8_t)(w->ver==2?((w->flags&1?0u:keep)|w->mask):0u);
    return TS_OK;
}
__attribute__((noinline)) static uint32_t f3_t1(struct state *s,struct f3w *w)
{return tm_edit(s,f3_write_cb,(uint32_t)w);}
#define host_f3w(w) ((uint32_t)(w))
/* tm_edit without its gate, for the save (hook_save_post, the scheduler is suspended and the job is the operation in progress): the callback, the
 * CRC and the runtime copy as tm_edit leaves them. The block is created before (a slot exists), never EMPTY. */
static uint32_t f3_write_direct(const struct f3x *x,struct f3w *w)
{
    volatile uint8_t *b=(volatile uint8_t *)(x->t->store+TM_EXT);
    uint32_t r=f3_write_cb(b,host_f3w(w));
    if(r==TS_OK){wr32(b+TM_CRC_AT,tm_crc(b,TM_CRC_AT));x->t->why=TM_OK;x->t->writes++;}
    return r;
}
static uint32_t f3_zero_slot(struct state *s,uint32_t e,uint32_t from,uint32_t sound)
{
    struct f3w w={(uint8_t)e,(uint8_t)from,0,(uint8_t)sound,0,0,0,1,0};
    return f3_t1(s,&w);
}

/* ---- the producer ---- */
/* The store of the project and the engine disagree somewhere: send every record (after an epoch, a project load or a pack change,
 * and when a delta could not be staged). */
/* The knob deltas that wait are dropped, and a turn among them is refused (7458 refused it when the sound could not be shown). */
__attribute__((noinline)) static void f3_drop_knobs(void)
{
    uint32_t m=F3A->kmask;
    F3A->kmask=0;
    __builtin_memset(F3B->acc,0,8);
    if(m)engctl_feedback(TS_REFUSED);
}
/* Record e is to be sent in full (again): the piece of the feeder that is on its way starts again. */
static void f3_mark(uint32_t e)
{
    if(e<=(uint32_t)__builtin_ctz(F3A->pend|0x80u))F3A->cur=0;       /* only the record in progress (the lowest) starts again */
    F3A->pend|=(uint8_t)(1u<<e);
}
/* The record e changed from before to after (cleaned): the engine hears the changed words if it holds the record (a delta: no unbind,
 * a held note keeps its sound), else the record is sent in full. */
static void f3_heard(struct a1 *a,const struct f3x *x,uint32_t e,const uint8_t *before,const uint8_t *after)
{
    if(!f3_delta(&a->producer,F3A,&x->d,e,before,after))f3_mark(e);
}
static void f3_project(void)
{
    struct f3a *st=F3A;
    uint32_t mask;
    if(!a1())return;                           /* the Q0 block is ours only when the boot hook reserved it */
    __asm__ volatile("mrs %0, primask\ncpsid i":"=r"(mask)::"memory");
    st->pend=0x7F;st->cur=0;st->pre=0x7F;st->shown=0;st->qs=F3_Q_IDLE;st->op=F3_OP_NONE;f3_drop_knobs();
    __asm__ volatile("msr primask, %0"::"r"(mask):"memory");
}
/* A new epoch: the engine is reset (it holds no record), the state of this file starts again. The ring is empty then (CONS = PROD), so F3B->back, whatever
 * it was, reads consumed (f3_drained), and it counts every entry from there on. */
static void f3_epoch(struct a1 *a)
{
    (void)a;
    if(F3A->play)(void)host_note(A1_T,60,0);
    uint8_t *p=(uint8_t *)F3A;
    for(uint32_t i=0;i<sizeof(struct f3a);i++)p[i]=0;
    f3_project();
}
/* The QUERY request is published (q0_abi3_emit, entry i of the batch): the reply carries its commit word, its sequence + 1. */
static void f3_query_sent(uint32_t id,uint32_t arg)
{
    struct f3a *st=F3A;
    if(st->qs!=F3_Q_QUEUED || arg!=((uint32_t)st->qsound|(uint32_t)st->qpart<<8))return;      /* a request of a job that was dropped is not ours */
    st->qid[0]=(uint8_t)id;st->qid[1]=(uint8_t)(id>>8);st->qid[2]=(uint8_t)(id>>16);
    st->qs=F3_Q_SENT;st->qt=(uint8_t)TICK();
}
/* ---- the factory sound ---- */
static void f3_job(uint32_t now,uint32_t kind,uint32_t e,uint32_t sound,uint32_t lo)
{
    struct f3a *st=F3A;
    st->qkind=(uint8_t)kind;st->qe=(uint8_t)e;st->qsound=(uint8_t)sound;st->qlo=(uint8_t)lo;st->qpart=0;st->qs=F3_Q_SEND;
    st->qt=(uint8_t)now;
}
/* One part of the answer into the project: the bytes the job takes, at their place in the record. */
static uint32_t f3_store_part(struct state *s,const struct f3x *x,const uint32_t a[5])
{
    struct f3a *st=F3A;
    uint8_t rec[F3_BYTES];
    f3_unpack_part(st->qpart,a,rec);
    uint32_t pre=st->qkind==F3_Q_PRELOAD;
    struct f3w w={st->qe,(uint8_t)(pre?F3_PRE:F3_USED),(uint8_t)(pre?2:1),st->qsound,(uint8_t)(pre?1u<<st->qpart:0u),
                  (uint8_t)(15u*st->qpart),15,2,rec};
    (void)x;
    return f3_t1(s,&w);
}
/* One step of the job. SEND: the request into N. QUEUED: wait for its publication (f3_query_sent). SENT: wait for CONS to pass it,
 * read the reply block, write the part, next part or done. A failure or 100 ms without progress ends the job. */
static void f3_query(struct state *s,struct a1 *a,const struct f3x *x)
{
    struct f3a *st=F3A;
    struct q0 *q=Q0;
    if(st->qs==F3_Q_IDLE)return;
    if(!q0_abi3_user_ready(a) || (uint8_t)(x->now-st->qt)>F3_WAIT_MS){st->qs=F3_Q_IDLE;return;}
    if(st->qs==F3_Q_SEND) {
        if(c3p_append(&a->producer,F3_QUERY,(uint32_t)st->qsound|(uint32_t)st->qpart<<8)) {
            st->qs=F3_Q_QUEUED;
        }
        return;
    }
    if(st->qs!=F3_Q_SENT)return;
    if(!q0_refresh(a)){st->qs=F3_Q_IDLE;return;}
    if(!f3_q_consumed(st,q->cons,q->prod))return;
    uint32_t r[8],ans[5];
    q0_rd(0x4D08u,8,r);
    if(!f3_q_reply(st,r,ans)){st->qs=F3_Q_IDLE;return;}
    uint8_t before[F3_BYTES],after[F3_BYTES];
    const uint8_t *rec=(const uint8_t *)(x->slots+64u*st->qe+6);
    f3_clean(x->f,&x->d,rec,before);
    uint32_t res=f3_store_part(s,x,ans);
    if(res==TS_BUSY)return;                     /* a project operation is going on: the reply stays readable, again next pass */
    if(res!=TS_OK){st->qs=F3_Q_IDLE;return;}
    st->qt=(uint8_t)x->now;
    if(st->qkind!=F3_Q_PRELOAD) {               /* a Clear: the engine hears what changed, whatever becomes of the job */
        f3_clean(x->f,&x->d,rec,after);
        f3_heard(a,x,st->qe,before,after);
    }
    if(++st->qpart<4){st->qs=F3_Q_SEND;return;}
    st->qs=F3_Q_IDLE;
}

/* ---- the page ---- */
/* The copy of the factory sound for the page: a free store slot (or one that holds an older copy), reserved at once, then the job.
 * TS_OK started, TS_BUSY try again, else there is no room. */
static uint32_t f3_start_copy(struct state *s,const struct f3x *x,uint32_t sound)
{
    uint32_t e=F3_SLOTS,from=F3_FREE;
    for(uint32_t i=0;i<F3_SLOTS && i<x->d.cap;i++) {
        uint32_t st=f3_state(x->slots+64u*i,x->key,x->d.R);
        if(st==F3_PRE){e=i;from=F3_PRE;break;}
        if(st==F3_FREE && e>=F3_SLOTS)e=i;
    }
    if(e>=F3_SLOTS)return TS_REFUSED;
    uint8_t one[1]={(uint8_t)sound};
    struct f3w w={(uint8_t)e,(uint8_t)from,2,0xFFu,0,0,1,1,one};
    uint32_t r=f3_t1(s,&w);
    if(r!=TS_OK)return r;
    F3A->pre|=(uint8_t)(1u<<e);
    f3_job(x->now,F3_Q_PRELOAD,e,sound,0);
    return TS_OK;
}
static void f3_note_off(void)
{
    SUSPEND_ALL();
    (void)host_note(A1_T,60,0);
    F3A->play=0;
    RESUME_ALL();
}
/* One edit of the shown sound: the record changes (apply), the project block takes it, the engine hears the changed words. */
static uint32_t f3_edit(struct state *s,struct a1 *a,const struct f3x *x,uint32_t sound,uint32_t op,uint32_t k,int32_t arg,uint32_t direct)
{
    struct f3a *st=F3A;
    uint8_t before[F3_BYTES],after[F3_BYTES];
    uint32_t e,ver;
    if(!f3_shown(x,sound,before,&e,&ver))return st->qs?TS_BUSY:TS_REFUSED;     /* the copy is still on its way, or there is no room */
    for(uint32_t i=0;i<F3_BYTES;i++)after[i]=before[i];
    uint32_t changed=op==F3_OP_FIELD?f3_apply_field(x->f,&x->d,after,st->set,k,(uint32_t)arg)
                                    :f3_apply_knob(x->f,&x->d,after,st->set,k,arg);
    if(!changed)return TS_OK;
    struct f3w w={(uint8_t)e,(uint8_t)(ver==1?F3_USED:F3_PRE),1,(uint8_t)sound,0,0,x->d.R,0,after};
    uint32_t r=direct?f3_write_direct(x,&w):f3_t1(s,&w);
    if(r!=TS_OK)return r;
    if(ver==2){f3_mark(e);st->pre&=(uint8_t)~(1u<<e);}
    else f3_heard(a,x,e,before,after);
    return TS_OK;
}
/* Clear: the whole sound back to as made (the record is dropped and unbound), or a knob or a set back to the factory sound (a job
 * reads it, the answers go into the record). A sound that is not shaped is as made already. */
static uint32_t f3_clear(struct state *s,const struct f3x *x,uint32_t sound,uint32_t op,uint32_t k)
{
    struct f3a *st=F3A;
    uint32_t e=f3_find(x->slots,x->key,&x->d,sound,0);
    if(e>=F3_SLOTS)return TS_OK;
    if(op==F3_OP_REVERT) {
        uint32_t r=f3_zero_slot(s,e,F3_USED,sound);
        if(r==TS_OK){f3_mark(e);st->shown=0;}         /* the page then shows the sound as made: a new copy */
        return r;
    }
    if(st->qs)return TS_BUSY;
    f3_job(x->now,op==F3_OP_CLRKNOB?F3_Q_CLRKNOB:F3_Q_CLRSET,e,sound,op==F3_OP_CLRKNOB?F3_KNOB(st->set,k):k);
    return TS_OK;
}
/* The sound page is in front (Main pass): make the sound ready, run the job, do what was pressed. */
static void f3_page(struct state *s,struct a1 *a,const struct f3x *x)
{
    struct f3a *st=F3A;
    uint32_t sound=f3_sound();
    if(sound>=x->f->h[46])return;
    uint8_t rec[F3_BYTES];
    uint32_t e,ver,have=f3_shown(x,sound,rec,&e,&ver);
    if(st->shown!=sound+1)f3_drop_knobs();                /* the deltas of another sound are not for this one: a turn among them is refused */
    if(st->shown!=sound+1 || (!have && !st->qs && (uint8_t)(x->now-st->qt)>=200)) {
        /* another sound, or the copy of this one did not come (a job that failed, no room): its copy again, at most every 200 ms */
        if(!have && st->qs && st->qkind==F3_Q_PRELOAD && st->qsound!=sound)st->qs=F3_Q_IDLE;     /* the job of the sound before is dropped */
        if(have || !st->qs) {
            st->qt=(uint8_t)x->now;
            if(have || f3_start_copy(s,x,sound)!=TS_BUSY)st->shown=(uint8_t)(sound+1);
        }
    }
    f3_query(s,a,x);
    if(st->set>=x->d.S)st->set=0;
    uint32_t op=st->op;
    if(op) {                                     /* a pad or Clear press */
        uint32_t r=TS_OK;
        if(op==F3_OP_FIELD)r=f3_edit(s,a,x,sound,op,st->oa,st->ov,0);
        else r=f3_clear(s,x,sound,op,st->oa);
        if(r!=TS_BUSY){st->op=F3_OP_NONE;engctl_feedback(r);}
        return;
    }
    if(st->kmask && (uint8_t)(x->now-st->tick)>=F3_PACE_MS) {           /* knob deltas: one knob a pass */
        uint32_t k=(uint32_t)__builtin_ctz(st->kmask);
        uint32_t c=f3_knob(x->f,st->set,k)&3u;       /* the counts of a knob of a short range are 2^c to a step; the rest waits in acc */
        int32_t d=F3B->acc[k],n=f3_steps(d,c);
        F3B->acc[k]=(int8_t)(d-f3_span(n,c));st->kmask&=(uint8_t)~(1u<<k);
        if(!n && c)return;                           /* code 0: n is the whole delta, a delta of 0 goes through as it always did */
        uint32_t r=f3_edit(s,a,x,sound,0,k,n,0);
        if(r==TS_BUSY){F3B->acc[k]=(int8_t)d;st->kmask|=(uint8_t)(1u<<k);return;}
        st->tick=(uint8_t)x->now;
        engctl_feedback(r);
    }
}
/* The page is not in front: no press waits, no note sounds, and a copy of the factory sound that the page left in the project block is dropped. */
static void f3_idle(struct state *s,const struct f3x *x)
{
    struct f3a *st=F3A;
    st->shown=0;st->op=F3_OP_NONE;st->kmask=0;f3_drop_knobs();      /* away from the page or in a mode: no blink, the page would show it late */
    if(st->play)f3_note_off();
    if(st->qs && (st->qkind==F3_Q_PRELOAD || (uint8_t)(x->now-st->qt)>F3_WAIT_MS))st->qs=F3_Q_IDLE;
    if(!st->pre || st->qs)return;
    if(!(st->pre&0x7Fu)){st->pre=0;return;}
    uint32_t e=(uint32_t)__builtin_ctz(st->pre);
    uint32_t state=f3_state(x->slots+64u*e,x->key,x->d.R);
    if(state!=F3_PRE || f3_zero_slot(s,e,F3_PRE,0xFFu)==TS_OK)st->pre&=(uint8_t)~(1u<<e);
}
/* Not 0 when the engine has taken the last record word that the ring was given (F3B->back entries behind it: consumed when no more than that
 * are outstanding), and no record word waits in N: the first piece of a record never goes in before it. Neither a KILL or an ALL OFF ahead
 * of the word nor a dropped entry moves it, and no age does: back stops at 16, the entries the ring holds. Entries of presses and onsets do
 * not count (a press that arrived before the ring emptied kept the first piece of a record out for ever: lock-step at 2:1 and 3:2). The
 * engine's position is read on every pass a record waits: the unit refreshes the cache only when asked, and a cached position starved the
 * feeder (one entry staged on every pass). */
__attribute__((noinline)) static uint32_t f3_drained(struct a1 *a)
{
    (void)q0_refresh(a);
    struct c3p *p=&a->producer;
    for(uint32_t i=p->count;i--;)if(F3_REC(p->n[i].w0))return 0;
    return ((Q0->prod-Q0->cons)&0xFFFFFFu)<=F3B->back;
}
/* Main pass (hook_a1_tick, after the sources and before the drain). */
__attribute__((noinline)) static void f3_main(struct a1 *a)
{
    struct state *s=region();
    struct f3a *st=F3A;
    struct f3x x;
    if(!s || !a || !A_ENG(a) || !f3_open(&x))return;
    x.now=TICK();
    if(st->pend && q0_abi3_user_ready(a)) {
        uint32_t drained=f3_drained(a);
        SUSPEND_ALL();
        (void)f3_feed(&a->producer,st,x.f,&x.d,x.key,x.slots,x.now,drained);
        RESUME_ALL();
    }
    if(x.slots) {
        if(f3_page_on() && !s->mode)f3_page(s,a,&x);
        else f3_idle(s,&x);
    }
    q0_abi3_sync(a);                            /* what was appended in this pass (a piece, a request, a delta) is in N */
}

/* ---- input and lights (the page, synthpage.c) ---- */
/* A pad press on the page (route(): the event is logged, the scheduler is suspended): select a set, sound the note, or leave a
 * field or Clear press for the Main pass. */
__attribute__((noinline)) static void f3_pad(struct state *s,uint32_t pad,uint32_t vel)
{
    struct f3a *st=F3A;
    struct f3x x;
    uint8_t rec[F3_BYTES];
    uint32_t have=f3_current(&x,rec);
    if(!have)return;
    struct f3act act;
    f3_pad_press(x.f,&x.d,st->set,have>1?rec:0,pad,PG->clear,&act);
    if(act.kind==F3_A_SET){st->set=act.a;f3_drop_knobs();}
    else if(act.kind==F3_A_PLAY) {
        if(host_note(A1_T,60,vel?vel:96u))st->play=1;
        else engctl_feedback(TS_BUSY);
    } else if(act.kind!=F3_A_NONE) {
        st->op=act.kind==F3_A_FIELD?F3_OP_FIELD:act.kind==F3_A_CLRSET?F3_OP_CLRSET:F3_OP_REVERT;
        st->oa=act.a;st->ov=act.v;
    }
}
/* The release of a pad: PLAY ends the note (before route() swallows the release). */
__attribute__((noinline)) static void f3_play_release(uint32_t pad)
{
    if(a1() && F3A->play && pad==F3_PLAY){(void)host_note(A1_T,60,0);F3A->play=0;}
}
/* An encoder event on the page: the delta is added up (a knob of the shown set that a kind 9 record claims), Clear + knob is a job. */
__attribute__((noinline)) static void f3_encoder(struct state *s,uint32_t knob,uint32_t delta)
{
    (void)s;
    struct f3a *st=F3A;
    struct f3x x;
    if(knob>=8 || f3_open(&x)<2 || st->set>=x.d.S || !f3_knob(x.f,st->set,knob))return;
    if(PG->clear) {
        F3B->acc[knob]=0;st->kmask&=(uint8_t)~(1u<<knob);
        st->op=F3_OP_CLRKNOB;st->oa=(uint8_t)knob;
        return;
    }
    int32_t v=F3B->acc[knob]+(int16_t)delta;
    F3B->acc[knob]=(int8_t)(v<-127?-127:v>127?127:v);
    st->kmask|=(uint8_t)(1u<<knob);
}
/* The lights of the page (pg_nav_leds): the sets and PLAY, the fields and knobs of the shown set. */
__attribute__((noinline)) static void f3_render_page(struct state *s)
{
    struct f3x x;
    struct engctl_lights ctx={s->leds,0};
    uint8_t rec[F3_BYTES];
    uint32_t have=f3_current(&x,rec);
    if(!have)return;
    uint32_t set=F3A->set<x.d.S?F3A->set:0;
    f3_render(x.f,&x.d,set,have>1?rec:0,F3A->play,&ctx,engctl_pad_light,engctl_knob_light);
}
/* The stock save of `store` is about to post its write job (hook_save_post): the knob deltas that are not yet in the project block go
 * into it now, so that the saved sound holds every completed knob edit (pg_fm_save does it for the FM page). Inside the save tm_edit would
 * answer BUSY: f3_edit writes without its gate, and the engine hears the record again at the next Main pass. */
static void f3_save(uint32_t store)
{
    struct f3a *st=F3A;
    struct f3x x;
    if(!st->kmask || f3_open(&x)<2 || x.t->store!=store)return;
    uint32_t sound=f3_sound();
    SUSPEND_ALL();
    if(sound>=x.f->h[46] || st->set>=x.d.S || st->shown!=sound+1)f3_drop_knobs();   /* the deltas of another sound are not for this one */
    else for(uint32_t k=0;k<8;k++)
        if(st->kmask>>k&1) {
            uint32_t c=f3_knob(x.f,st->set,k)&3u;
            int32_t d=F3B->acc[k],n=f3_steps(d,c);
            if((n || !c) && f3_edit(region(),a1(),&x,sound,0,k,n,1)==TS_BUSY){engctl_feedback(TS_BUSY);break;}   /* the copy of the factory sound is not complete: the deltas wait for it */
            F3B->acc[k]=(int8_t)(d-f3_span(n,c));st->kmask&=(uint8_t)~(1u<<k);
        }
    RESUME_ALL();
}
/* ---- the Sample view ---- */
/* The sounds that have a shaped record in this project (their pads are white): up to seven in out, their number. */
static uint32_t f3_shaped_list(uint8_t *out)
{
    struct f3x x;
    uint32_t n=0;
    if(f3_open(&x)<2)return 0;
    for(uint32_t e=0;e<F3_SLOTS && e<x.d.cap;e++)
        if(f3_state(x.slots+64u*e,x.key,x.d.R)==F3_USED)out[n++]=x.slots[64u*e+6];
    return n;
}
/* A hash of what the Sample view shows of the store: the sounds that have a record, in slot order (a change repaints the view). */
static uint32_t f3_shaped_hash(void)
{
    uint8_t l[F3_SLOTS];
    uint32_t n=f3_shaped_list(l),h=0;
    for(uint32_t i=0;i<n;i++)h=h*31u+1u+l[i];
    return h;
}
/* The hues (bright | dim << 4) of the sounds of Sample view page `page` (0..7): the page hue record (kind 12) if it names the page, else
 * the hues of the sounds record. */
static uint32_t f3_page_hues(const struct cre3_facts *f,uint32_t page,uint32_t hues)
{
    for(uint32_t i=0;i<f->h[26];i++)
        if(f->controls[8*i]==0x1C) {
            uint32_t h=f->controls[8*i+1+(page>6?6:page)];
            return h?h:hues;
        }
    return hues;
}
#endif
