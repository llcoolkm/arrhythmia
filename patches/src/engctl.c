/* SPDX-License-Identifier: MIT
 * One EC owner; callbacks stage only, never access DSP/card. The bounded T1
 * write/CRC/current/staging transaction is scheduler- and IRQ-serialized.
 * Timing of the masked CRC is not qualified. */
#if ENGINE_ABI3 && !FAR_PART
#include "cre3controls.h"
/* EK, the record of knobs 5..8, is patch slot 7 bytes +8..+63 (block offset 0x250). The view is those 56 bytes when the
 * slot is codec 2 version 3; all zero (every knob at its default) for an unset slot, a codec 1 slot or a 0.2.0 slot,
 * which the first knob 5..8 edit converts exactly as the first FM page edit does; and a nonzero junk byte for any other
 * slot, which c3ek_shape reads as unknown. Returns 0 when the slot is unknown: knobs 5..8 are then read-only. */
static uint32_t engctl_ek_view(const volatile uint8_t *patch,uint8_t *ek)
{
    for(uint32_t i=0;i<56;i++)ek[i]=0;
    if(!patch)return 1;
    uint32_t st=syn_fm_status(patch);
#if defined(FB_MACRO1) && FB_MACRO1
    if(st==SYN_UNKNOWN && syn_fm_old(patch))st=SYN_FM_SUB;
#endif
    if(st==SYN_V1)for(uint32_t i=0;i<56;i++)ek[i]=patch[8+i];
    else if(st==SYN_UNKNOWN){ek[0]=0xFF;return 0;}
    return 1;
}
static uint32_t abi3_control_source(uint32_t id)
{
    const uint8_t *v=abi3_current_values();
    if(!v || !abi3_resident_facts())return 0;
    if(id==16)return c3ec_u24(v);
    if(id==21)return c3ec_u24(v+3);
    if(id>=22 && id<=25)return abi3_current_knobs()[id-22];
    return id>=17 && id<=20?v[6+id-17]:0;
}
static void abi3_controls_commit(void)
{
    SUSPEND_ALL();
    const struct cre3_facts *f=abi3_resident_facts();
    uint8_t *current=abi3_current_values();
    if(!f || !current)goto done;
    /* The values are decoded from the project block with interrupts live (the scheduler is suspended, nothing else
     * writes the block); only the comparison, the install and the producer capture are masked. */
    struct tm *t=tm();
    uint8_t empty[100],values[14],ek[56];
    for(uint32_t i=0;i<100;i++)empty[i]=0;
    const uint8_t *p=t && t->why==TM_OK && t->store
        ? (const uint8_t *)(t->store+TM_EXT+0x308u):empty;
    if(f->h[6]>1)engctl_ek_view(t && t->why==TM_OK && t->store?(const volatile uint8_t *)(t->store+TM_EXT+SYN_PATCH_AT):0,ek);
    else for(uint32_t i=0;i<56;i++)ek[i]=0;
    c3ec_values(f,p,ek,values);
    uint8_t *knobs=abi3_current_knobs();
    uint32_t mask;
    __asm__ volatile("mrs %0, primask\n\tcpsid i" : "=r"(mask) :: "memory");
    uint32_t changed=0;
    for(uint32_t i=0;i<10;i++){changed|=current[i]!=values[i];current[i]=values[i];}
    for(uint32_t i=0;i<4;i++){changed|=knobs[i]!=values[10+i];knobs[i]=values[10+i];}
    if(changed)abi3_project_controls_apply();
    __asm__ volatile("msr primask, %0" :: "r"(mask) : "memory");
done:
    f3_project();                              /* FM 3: the project, the pack or the engine changed: the store goes to the engine again */
    RESUME_ALL();
}
/* Prepared and published in two steps (tm_edit_staged). Prepare, with interrupts live, does all the work: the
 * proposal, the project bytes, the fourteen current values and the producer plan, which it leaves in the plan area behind
 * the staging block: words 0..3 the c3p_plan, words 4..7 the fourteen current values (ten, then knobs 5..8), word 8 the
 * address of the live current values. Publish is bounded and has no loop: it commits the plan and installs the values. */
#define ENGCTL_VALUES(b) ((uint8_t *)(TM_PLAN(b)+4))
#define ENGCTL_CURRENT(b) (TM_PLAN(b)[8])            /* an address, stored and read as a word */
static uint32_t engctl_edit_cb(volatile uint8_t *block,uint32_t arg)
{
    const struct cre3_facts *f=abi3_resident_facts();
    uint8_t *current=abi3_current_values();
    if(!f || !current)return TS_REFUSED;
    struct c3ec_proposal proposal;
    uint8_t *ek=proposal.ek;                   /* the EK view is the proposal's own buffer: c3ec_prepare reads it before it writes the result */
    uint32_t record=arg&255, value=(arg&~TM_PREPARE)>>8;
    const uint8_t *old=(const uint8_t *)(block+0x308u);
    uint32_t writable=engctl_ek_view(block+SYN_PATCH_AT,ek);
    if(c3ec_shape(old)==2)return TS_READONLY;
    if(record<f->h[26] && (f->controls[8*record]&15)==4 && f->controls[8*record+1]>21 && (!writable || c3ek_shape(ek)==2))
        return TS_READONLY;                    /* knobs 5..8: the slot or its EK record is unknown */
    if(!c3ec_prepare(f,old,ek,record,value,1,&proposal))return TS_REFUSED;
    const uint8_t *r=f->controls+8*record;
    uint32_t source=r[1],word=source==16?c3ec_u24(proposal.current):source==21?
        c3ec_u24(proposal.current+3):proposal.current[c3ec_slot(source)];
    if(!(arg&TM_PREPARE) && !abi3_stage_control(source,word))return TS_BUSY;
    /* Staging is reserved (non-prepare) or planned below (prepare). No fallible operation remains in this callback
     * but the plan, which writes nothing. */
    for(uint32_t i=0;i<100;i++)block[0x308u+i]=proposal.project[i];
    if(source>21) {                            /* knobs 5..8: EK, in codec 2 version 3 (created as the first FM page edit does) */
        if(syn_fm_status(block+SYN_PATCH_AT)!=SYN_V1)syn_fm_create(block+SYN_PATCH_AT);
        for(uint32_t i=0;i<56;i++)block[SYN_PATCH_AT+8u+i]=proposal.ek[i];
    }
    if(!(arg&TM_PREPARE)) {
        for(uint32_t i=0;i<10;i++)current[i]=proposal.current[i];
        for(uint32_t i=0;i<4;i++)abi3_current_knobs()[i]=proposal.current[10+i];
    } else {
        uint8_t *values=ENGCTL_VALUES(block);
        c3ec_values(f,(const uint8_t *)block+0x308u,proposal.ek,values);
        source=f->controls[8*record+1];
        word=source==16?c3ec_u24(values):source==21?c3ec_u24(values+3):values[c3ec_slot(source)];
        if(!abi3_plan_control(source,word,TM_PLAN(block)))return TS_BUSY;
        ENGCTL_CURRENT(block)=(uint32_t)current;
    }
    return TS_OK;
}
static uint32_t engctl_publish(volatile uint8_t *copy,uint32_t arg)
{
    (void)arg;
    uint8_t *current=(uint8_t *)ENGCTL_CURRENT(copy);
    if(!current)return TS_REFUSED;
    if(!abi3_commit_control(TM_PLAN(copy)))return TS_BUSY;
    const uint8_t *values=ENGCTL_VALUES(copy);
    volatile uint8_t *d=current;    /* fourteen stores, unrolled: no loop in the masked span, no unaligned access */
    d[0]=values[0];d[1]=values[1];d[2]=values[2];d[3]=values[3];d[4]=values[4];
    d[5]=values[5];d[6]=values[6];d[7]=values[7];d[8]=values[8];d[9]=values[9];
    volatile uint8_t *k=abi3_current_knobs();
    k[0]=values[10];k[1]=values[11];k[2]=values[12];k[3]=values[13];
    return TS_OK;
}
static uint32_t engctl_edit(struct state *s,uint32_t record,uint32_t value)
{
    uint32_t isr;
    __asm__ volatile("mrs %0, ipsr" : "=r"(isr));
    if(isr || record>=16 || value>127 || q0_foreign() || !t8_eng() || !abi3_engine_eligible())return TS_REFUSED;
    return tm_edit_staged(s,engctl_edit_cb,engctl_publish,record|(value<<8));
}
#endif
