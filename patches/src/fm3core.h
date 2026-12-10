/* SPDX-License-Identifier: MIT
 * FM 3, the pure core: the sound descriptor (kind 7 on surface 0), the set records (kinds 8 to 11 on surface 2), the
 * sound record and the store slot of the project (minor2/DESIGN.md 4.3, 4.4, 5.4; fm3 design 4.2, 6.2, 7.1).
 * No project, producer, DSP or UI state is touched here; the callers pass the admitted facts and plain bytes.
 *
 * The sound record has R bytes (56 for FM 3): byte 0 the sound slot (0xFF unbound), then for each of S sets 8 knob
 * bytes (byte 1 + 8 s + k), then for each set a bank word of 3 bytes, little endian, from byte 1 + 8 S + 3 s. The
 * engine takes it as nw = ceil(R / 3) words of three bytes, big endian, the first byte in bits 23 to 16 (engine
 * parameter id 32 + 20 e + w for store record e). Store slot of the project: 64 bytes in a patch slot of track 1 to 7
 * (block offset 0x88 + 64 e): codec 3, version 1 (a shaped sound) or 2 (a copy of the factory sound that the page
 * keeps while it shows an unshaped sound, byte 62 the parts that arrived), the settings key, the record, zero. */
#ifndef FM3CORE_H
#define FM3CORE_H
#include "cre3settings.h"
#include "cre3producer.h"
#include "fm3state.h"
#define F3_SLOTS    7u
#define F3_AT       0x88u               /* block offset of the patch slot of track 1; store record e is at + 64 e */
#define F3_ID       32u                 /* engine parameter id of word 0 of store record 0: 32 + 20 e + w */
#define F3_BYTES    57u                 /* 19 words of three bytes: the most a record takes */
#define F3_UNBOUND  0xFFu
#define F3_PLAY     7u                  /* the pad of the first row that sounds the note */
#define F3_KNOB(s,k) (1u+8u*(s)+(k))
#define F3_BANK(S,s) (1u+8u*(S)+3u*(s))
struct f3d { uint8_t S, cap, R, nw; };  /* sets, shaped sounds wanted (1..7), record bytes, words */
/* The descriptor of the admitted facts, 0 if the file has none. */
static uint32_t f3_desc(const struct cre3_facts *f,struct f3d *d)
{
    for(uint32_t i=0;i<f->h[26];i++) {
        const uint8_t *r=f->controls+8*i;
        if(r[0]==7) {d->S=r[1];d->cap=r[5];d->R=r[4];d->nw=(uint8_t)((r[4]+2u)/3u);return 1;}
    }
    return 0;
}
/* Knob k (0..7) of set s: 0 if no kind 9 record claims it, else 0x100 | range code | hue << 2 (range code c: 0 to 127 >> c). */
static uint32_t f3_knob(const struct cre3_facts *f,uint32_t s,uint32_t k)
{
    for(uint32_t i=0;i<f->h[26];i++) {
        const uint8_t *r=f->controls+8*i;
        if(r[0]==0x29 && (r[1]>>s&1) && (r[2]>>k&1))
            return 0x100u|((r[3+(k>>2)]>>(2*(k&3u)))&3u)|(uint32_t)(r[5]&7u)<<2;
    }
    return 0;
}
/* The n-th field record (kind 10 or 11) of set s, in record order, 0 past the last. pad: its first pad on the page (the
 * page has 4 rows of 8 pads; the first row holds the sets and PLAY, the fields start on the second), as check 25 places it. */
static const uint8_t *f3_field(const struct cre3_facts *f,uint32_t s,uint32_t n,uint32_t *pad)
{
    uint32_t row=0,col=0;
    for(uint32_t i=0;i<f->h[26];i++) {
        const uint8_t *r=f->controls+8*i;
        if((r[0]!=0x2A && r[0]!=0x2B) || !(r[1]>>s&1))continue;
        uint32_t w=r[0]==0x2A?r[4]:1u;
        if(((r[7]&64) && col) || col+w>8){row++;col=0;}
        if(!n--){*pad=8u*(1u+row)+col;return r;}
        col+=w;
    }
    return 0;
}
/* The record as the engine accepts it: the slot byte, every claimed knob inside its range, every field inside its count,
 * every other bit and byte zero. in: R bytes; out: F3_BYTES bytes. */
static uint32_t f3_fieldvalue(const struct f3d *d,const uint8_t *rec,uint32_t s,const uint8_t *r);
static void f3_clean(const struct cre3_facts *f,const struct f3d *d,const uint8_t *in,uint8_t *out)
{
    for(uint32_t i=0;i<F3_BYTES;i++)out[i]=0;
    out[0]=in[0]<f->h[46]?in[0]:(uint8_t)F3_UNBOUND;
    for(uint32_t s=0;s<d->S;s++) {
        for(uint32_t k=0;k<8;k++) {
            uint32_t c=f3_knob(f,s,k),v=in[F3_KNOB(s,k)],max=127u>>(c&3u);
            if(c)out[F3_KNOB(s,k)]=(uint8_t)(v>max?max:v);
        }
        uint32_t at=F3_BANK(d->S,s),clean=0,pad;
        for(uint32_t n=0;;n++) {
            const uint8_t *r=f3_field(f,s,n,&pad);
            if(!r)break;
            uint32_t v=f3_fieldvalue(d,in,s,r);
            if(r[0]==0x2A && v>=r[4])v=r[5];
            clean|=v<<r[2];
        }
        out[at]=(uint8_t)clean;out[at+1]=(uint8_t)(clean>>8);out[at+2]=(uint8_t)(clean>>16);
    }
}
/* Word w of a cleaned record: bytes 3 w to 3 w + 2, the first in bits 23 to 16. */
static uint32_t f3_word(const uint8_t *rec,uint32_t w)
{return (uint32_t)rec[3*w]<<16|(uint32_t)rec[3*w+1]<<8|rec[3*w+2];}
/* The value of field record r in the cleaned record of set s, and the same value as the bank bits. */
static uint32_t f3_fieldvalue(const struct f3d *d,const uint8_t *rec,uint32_t s,const uint8_t *r)
{
    uint32_t at=F3_BANK(d->S,s),bank=rec[at]|(uint32_t)rec[at+1]<<8|(uint32_t)rec[at+2]<<16;
    return (bank>>r[2])&((1u<<(r[0]==0x2A?r[3]:1u))-1u);
}
/* ---- the store slot (64 bytes of the project block) ---- */
enum { F3_FREE, F3_USED, F3_PRE, F3_OTHER };
static uint32_t f3_key(const volatile uint8_t *p)
{return p[2]|(uint32_t)p[3]<<8|(uint32_t)p[4]<<16|(uint32_t)p[5]<<24;}
/* FREE: 64 zero bytes. USED: a shaped sound of this engine (codec 3, version 1, key, record, zero tail). PRE: the copy of
 * the factory sound (version 2; byte 62 the parts of it that arrived, 15 when it is whole). OTHER: anything else (another engine's sound, a newer layout): kept as it is, never used. */
static uint32_t f3_state(const volatile uint8_t *p,uint32_t key,uint32_t R)
{
    uint32_t any=0,tail=0;
    for(uint32_t i=0;i<64;i++) {any|=p[i];if(i>=6+R && i<62)tail|=p[i];}
    if(!any)return F3_FREE;
    if(p[0]!=3 || f3_key(p)!=key || !key || tail || p[63] || (uint32_t)p[1]-1u>1u || p[62]>(p[1]-1u)*15u)return F3_OTHER;
    return p[1]==1?F3_USED:F3_PRE;
}
#define F3_QUERY    0xA0D004u           /* the QUERY q 4 word0; word1 = slot | part << 8 */
#define F3_PARAM(e,w) (0xA10000u|((F3_ID+20u*(e)+(w))<<8))
/* One piece of the feeder: of the lowest pending record of the slots (7 x 64 bytes of the project block; slots 0 when the block is
 * not ours to read: every slot is then unused), at most 4 entries, appended behind what N holds when that is no more than 4 entries
 * (in N a press or an onset waits behind one piece at most, and the reserve of C3P_RESERVE entries stays free; the ring itself may hold up to 12 record words more when Main passes outpace the engine blocks, so the wait of a press is bounded for N, not for the ring), with the
 * producer open, no resync and no epoch wait. The first piece of a record also needs the engine to have taken the last record word
 * that was published and no record word waiting in N (drained: entries of presses and onsets behind that word do not count) and 2 ticks since the last record; the later pieces of
 * the record go behind the ring at once. A valid shaped sound is sent in full, cleaned: word 0 unbound first, then words 1 to
 * nw - 1, then word 0 with the slot last (minor2/DESIGN.md 5.4); st->cur counts the entries of it that are sent (an edit of
 * the record in progress starts it again: f3_mark). Any other slot is unbound if the engine holds it (word 0 = 0xFF), else
 * nothing is sent. The last piece updates held, pend and stamp. Returns the entries appended. */
static uint32_t f3_feed(struct c3p *p,struct f3a *st,const struct cre3_facts *f,const struct f3d *d,uint32_t key,
                        const volatile uint8_t *slots,uint32_t now,uint32_t drained)
{
    if(!st->pend || !p->open || p->resync || p->waiting || p->count>4 || (!st->cur && (!drained || (uint8_t)(now-st->stamp)<2)))return 0;
    if(!(st->pend&0x7Fu)){st->pend=0;return 0;}
    uint32_t e=(uint32_t)__builtin_ctz(st->pend);
    uint8_t rec[F3_BYTES];
    uint32_t n=0,bound=0,c=st->cur;
    if(slots && f3_state(slots+64u*e,key,d->R)==F3_USED) {
        f3_clean(f,d,(const uint8_t *)(slots+64u*e+6),rec);
        bound=rec[0]!=F3_UNBOUND;
        n=bound?d->nw+1u:0u;
    }
    if(!n && (st->held>>e&1))n=1;
    uint32_t k=c>=n?0u:n-c>4u?4u:n-c,at=p->count;   /* at most 4 + 4 entries in N: the press reserve stays free */
    for(uint32_t i=c;i<c+k;i++) {
        uint32_t w=i<d->nw?i:0u,v=bound?f3_word(rec,w):(uint32_t)F3_UNBOUND<<16;
        if(!i && bound)v=(uint32_t)F3_UNBOUND<<16|(v&0xFFFFu);
        p->n[at+i-c]=(struct c3p_entry){F3_PARAM(e,w),v};
    }
    p->count=(uint8_t)(at+k);
    st->cur=(uint8_t)(c+k);
    if(c+k<n)return k;                         /* the next piece follows, a block later */
    st->cur=0;
    if(bound)st->held|=(uint8_t)(1u<<e);
    else st->held&=(uint8_t)~(1u<<e);
    st->pend&=(uint8_t)~(1u<<e);
    st->stamp=(uint8_t)now;
    return k;
}
/* The words of record e that differ between two cleaned records, as PARAM entries behind everything staged (a delta). 0 when
 * the engine does not hold the record, a full send is pending for it, or N has no room beyond the reserve; the caller then asks for the full
 * send. 1 when the delta is staged (also when nothing differs). */
static uint32_t f3_delta(struct c3p *p,const struct f3a *st,const struct f3d *d,uint32_t e,const uint8_t *before,const uint8_t *after)
{
    if(!(st->held>>e&1) || (st->pend>>e&1) || !p->open || p->resync || p->waiting)return 0;
    uint32_t n=p->count;
    for(uint32_t w=0;w<d->nw;w++) {
        uint32_t v=f3_word(after,w);
        if(f3_word(before,w)==v)continue;
        if(n>=C3P_N-C3P_RESERVE)return 0;      /* the press reserve stays free; nothing is kept: the count is written at the end */
        p->n[n++]=(struct c3p_entry){F3_PARAM(e,w),v};
    }
    p->count=(uint8_t)n;
    return 1;
}
/* ---- the factory sound by QUERY q 4 ---- */
/* The reply of part p (0..3) answers the record words 5 p .. 5 p + 4 (part 3: 15 to 18, then word 0 again, which is ignored):
 * the bytes of those words, three to a word, at their place in rec. */
static void f3_unpack_part(uint32_t part,const uint32_t a[5],uint8_t *rec)
{
    for(uint32_t w=5*part;w<5*part+5 && w<19;w++) {
        uint32_t i=w-5*part;
        rec[3*w]=(uint8_t)(a[i]>>16);rec[3*w+1]=(uint8_t)(a[i]>>8);rec[3*w+2]=(uint8_t)a[i];
    }
}
/* Is the request of the job consumed? qid is the id the reply carries (the commit word of the request entry, request sequence
 * + 1); the request is consumed when CONS has passed its sequence and it was published (PROD beyond it). */
static uint32_t f3_q_consumed(const struct f3a *st,uint32_t cons,uint32_t prod)
{
    uint32_t id=st->qid[0]|(uint32_t)st->qid[1]<<8|(uint32_t)st->qid[2]<<16,seq=(id-1u)&0xFFFFFFu;
    uint32_t passed=(cons-seq)&0xFFFFFFu,issued=(prod-seq)&0xFFFFFFu;
    return passed>=1 && passed<=issued;
}
/* The 8 words X:4D08..4D0F (END, TAG, five answers, BEGIN) are the reply to the request of the job: END = BEGIN = its id, TAG 4. */
static uint32_t f3_q_reply(const struct f3a *st,const uint32_t r[8],uint32_t a[5])
{
    uint32_t id=st->qid[0]|(uint32_t)st->qid[1]<<8|(uint32_t)st->qid[2]<<16;
    if(r[0]!=id || r[7]!=id || r[1]!=4)return 0;
    for(uint32_t i=0;i<5;i++)a[i]=r[2+i];
    return 1;
}
/* The record bytes of set s: its 8 knobs and its 3 bank bytes. */
static uint32_t f3_in_set(const struct f3d *d,uint32_t s,uint32_t i)
{return i-F3_KNOB(s,0)<8u || i-F3_BANK(d->S,s)<3u;}
/* Does the job take byte i of the factory record? PRELOAD every byte but byte 0 (which stays the sound), CLRKNOB the byte qlo,
 * CLRSET the bytes of set qlo. */
static uint32_t f3_q_takes(const struct f3a *st,const struct f3d *d,uint32_t i)
{
    if(st->qkind==F3_Q_PRELOAD)return i>0 && i<d->R;
    if(st->qkind==F3_Q_CLRKNOB)return i==st->qlo;
    return f3_in_set(d,st->qlo,i);
}
/* ---- edits of a cleaned record ---- */
/* Knob k of set s moved by delta: 1 if the byte changed. */
static uint32_t f3_apply_knob(const struct cre3_facts *f,const struct f3d *d,uint8_t *rec,uint32_t s,uint32_t k,int32_t delta)
{
    uint32_t c=f3_knob(f,s,k);
    if(!c || s>=d->S)return 0;
    int32_t at=(int32_t)F3_KNOB(s,k),max=(int32_t)(127u>>(c&3u)),v=(int32_t)rec[at]+delta;
    v=v<0?0:v>max?max:v;
    if(v==rec[at])return 0;
    rec[at]=(uint8_t)v;
    return 1;
}
/* The counts of a knob with range code c (0 to 3) count 2^c to a value step, so that every knob has the travel of a knob of 0 to 127:
 * f3_steps is the whole steps in acc (towards zero, so a turn and its reverse give the same steps), f3_span the counts they took. The
 * rest, less than 2^c counts of the sign of acc, stays with the knob. */
static int32_t f3_steps(int32_t acc,uint32_t c){return acc<0?-((-acc)>>c):acc>>c;}
static int32_t f3_span(int32_t steps,uint32_t c){return steps*(int32_t)(1u<<c);}
/* Field n of set s set to value (a pad of a choice: its index; a toggle: 0 or 1): 1 if the bits changed. */
static uint32_t f3_apply_field(const struct cre3_facts *f,const struct f3d *d,uint8_t *rec,uint32_t s,uint32_t n,uint32_t value)
{
    uint32_t pad;
    const uint8_t *r=s<d->S?f3_field(f,s,n,&pad):0;
    if(!r || value>=(r[0]==0x2A?r[4]:2u))return 0;
    uint32_t at=F3_BANK(d->S,s),w=r[0]==0x2A?r[3]:1u,mask=((1u<<w)-1u)<<r[2];
    uint32_t bank=rec[at]|(uint32_t)rec[at+1]<<8|(uint32_t)rec[at+2]<<16,next=(bank&~mask)|(value<<r[2]);
    if(next==bank)return 0;
    rec[at]=(uint8_t)next;rec[at+1]=(uint8_t)(next>>8);rec[at+2]=(uint8_t)(next>>16);
    return 1;
}
/* ---- the page ---- */
enum { F3_A_NONE, F3_A_SET, F3_A_FIELD, F3_A_PLAY, F3_A_CLRSET, F3_A_REVERT };
struct f3act { uint8_t kind, a, v; };
/* A pad press: the row of sets and PLAY above, the fields of the shown set below. rec is the cleaned record shown, 0 if there is
 * none (a toggle needs it). */
static void f3_pad_press(const struct cre3_facts *f,const struct f3d *d,uint32_t set,const uint8_t *rec,uint32_t pad,
                         uint32_t clear,struct f3act *out)
{
    out->kind=F3_A_NONE;out->a=out->v=0;
    if(pad<d->S){out->kind=clear?F3_A_CLRSET:F3_A_SET;out->a=(uint8_t)pad;return;}
    if(pad==F3_PLAY){out->kind=clear?F3_A_REVERT:F3_A_PLAY;return;}
    if(pad<8 || !rec)return;
    for(uint32_t n=0,at;;n++) {
        const uint8_t *r=f3_field(f,set,n,&at);
        if(!r)return;
        uint32_t w=r[0]==0x2A?r[4]:1u;
        if(pad-at>=w)continue;
        out->kind=F3_A_FIELD;out->a=(uint8_t)n;
        out->v=(uint8_t)(r[0]==0x2A?pad-at:!f3_fieldvalue(d,rec,set,r));
        return;
    }
}
typedef void (*f3_pad_fn)(void *,uint32_t,uint32_t,uint32_t);      /* pad 0..31, hue, level 0 off, 1 dim, 2 bright */
#define F3_NOLIGHT 8u                                                 /* the hue of a knob that has no function here: dark */
typedef void (*f3_knob_fn)(void *,uint32_t,uint32_t,uint32_t);     /* knob 0..7, hue, value 0..127 */
/* The page of the shown set: the sets and PLAY on the first row (kind 8 gives the hues), the fields of the set below, the knobs
 * of the set. rec is the cleaned record shown, 0 for none (the knob lights and the fields stay dark). */
static void f3_render(const struct cre3_facts *f,const struct f3d *d,uint32_t set,const uint8_t *rec,uint32_t play,
                      void *ctx,f3_pad_fn pad,f3_knob_fn knob)
{
    for(uint32_t i=0;i<32;i++)pad(ctx,i,0,0);
    for(uint32_t i=0;i<8;i++)knob(ctx,i,F3_NOLIGHT,0);
    uint32_t hues=0;
    for(uint32_t i=0;i<f->h[26];i++)if(f->controls[8*i]==0x28)hues=f->controls[8*i+6];
    for(uint32_t s=0;s<d->S;s++)pad(ctx,s,s==set?hues&15u:hues>>4,s==set?2u:1u);
    pad(ctx,F3_PLAY,0,play?2u:1u);
    if(!rec || set>=d->S)return;
    for(uint32_t k=0;k<8;k++) {
        uint32_t c=f3_knob(f,set,k);
        if(c)knob(ctx,k,(c>>2)&7u,(uint32_t)rec[F3_KNOB(set,k)]*127u/(127u>>(c&3u)));
    }
    for(uint32_t n=0,at;;n++) {
        const uint8_t *r=f3_field(f,set,n,&at);
        if(!r)break;
        uint32_t v=f3_fieldvalue(d,rec,set,r),w=r[0]==0x2A?r[4]:1u;
        for(uint32_t j=0;j<w && at+j<32;j++) {
            uint32_t on=r[0]==0x2A?j==v:v!=0;
            pad(ctx,at+j,on?r[6]&15u:r[6]>>4,on?2u:1u);
        }
    }
}
/* Does a shaped sound of this engine have its record at the sound? The store slot e of the sound (USED, byte 0 the sound),
 * F3_SLOTS if none. A PRE slot counts as a copy: pre != 0 asks for it. */
static uint32_t f3_find(const volatile uint8_t *slots,uint32_t key,const struct f3d *d,uint32_t sound,uint32_t pre)
{
    for(uint32_t e=0;e<F3_SLOTS && e<d->cap;e++) {
        uint32_t st=f3_state(slots+64u*e,key,d->R);
        if((st==(pre?F3_PRE:F3_USED)) && slots[64u*e+6]==sound)return e;
    }
    return F3_SLOTS;
}
#endif
