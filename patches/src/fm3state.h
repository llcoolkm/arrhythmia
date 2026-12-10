/* SPDX-License-Identifier: MIT
 * FM 3 state of the firmware (fm3core.h, fm3.c): 23 + 12 bytes of the Q0 block, in the CRE3 builds the room of the FM latch mirrors
 * and of the tone counters (dead there: a compile with those fields renamed names no use of them in either blob, FM 3 work). No dependency: core0feed.h
 * includes this before anything else. */
#ifndef FM3STATE_H
#define FM3STATE_H
#include <stdint.h>
/* Transport: pend (store records to send in full, bit e), held (records the engine holds bound), pre (store slots that hold a
 * factory copy, version 2), stamp (low byte of the tick of the last record sent), cur (entries of the record in the feeder that are already sent). Query job (q): qs, qkind, qpart, qsound, qe,
 * qlo, qt (low byte of the tick of the request), qid (the request
 * id the reply must carry). Page: set, op (a pending pad or Clear operation) with oa and ov, kmask (knobs with a delta in
 * f3b.acc), tick (low byte of the tick of the last knob flush), play (the PLAY pad is down), shown (the sound the page made
 * ready + 1, 0 none). */
struct f3a {
    uint8_t pend, held, pre, stamp;
    uint8_t qs, qkind, qpart, qsound;
    uint8_t qe, qlo, cur, qt;
    uint8_t qid[3];
    uint8_t set, op, oa, ov;
    uint8_t kmask, tick, play, shown;
};
/* back: how many entries the ring was given after the last record word (q0_write, at the publication: where the word really is, a KILL or an
 * ALL OFF ahead of it included), at most 16 (the ring holds 16: then it is consumed). F3_REC: the word of an engine parameter of a store record
 * (0xA10000 + (32 + 20 e + w) * 256, e < 7, w < 20). */
struct f3b { int8_t acc[8]; uint8_t back, spare[3]; };
#define F3_REC(w) ((((w)>>8)-0xA120u)<140u)
/* The ring was given the k entries w (w0, w1 each; q0_write, once PROD is written): back after them. The entries given since the last record word,
 * at most 16 (the ring holds 16: consumed); a record word among them: the entries behind it, where it really is in the ring, whatever came ahead of it. */
static inline uint32_t f3_back(uint32_t back,const uint32_t *w,uint32_t k)
{
    uint32_t b=back+k;
    if(b>16u)b=16u;
    for(uint32_t i=0;i<k;i++)if(F3_REC(w[2*i]))b=k+~i;
    return b;
}
_Static_assert(sizeof(struct f3a)==23 && sizeof(struct f3b)==12,"FM 3 state: 23 + 12 bytes");
enum { F3_Q_IDLE, F3_Q_SEND, F3_Q_QUEUED, F3_Q_SENT };      /* qs */
enum { F3_Q_PRELOAD, F3_Q_CLRKNOB, F3_Q_CLRSET };           /* qkind */
enum { F3_OP_NONE, F3_OP_FIELD, F3_OP_CLRKNOB, F3_OP_CLRSET, F3_OP_REVERT };
#endif
