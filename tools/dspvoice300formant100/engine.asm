; SPDX-License-Identifier: MIT
; Copyright (c) 2026 km
; Formant voice engine for track 8, engine ABI 3.0 (frozen revision 9, platform 1).
; Built after the rev 7 prototype engines/formant (design and measurements) and the shared
; LFO prototype engines/lfo/src/lfo.asm (routines copied below, marked). The queue, ready
; header and initialization follow the FM 2.0 port (tools/dspvoice300fm/engine.asm).
;
; Voice: a band-limited glottal pulse blended toward a buzz wave (one to three detuned
; sources), breath noise, an amplitude ramp, then four Chamberlin state-variable low-pass
; stages in cascade at the formant frequencies of the vowel. Vowel morph over a e i o u a,
; formant shift +-12 semitones, bandwidth, vibrato and drift on pitch, ADSR, morph envelope.
; The builder places the vector at P:2180, the zero pair, this code at the block target and
; the tables after the code (generated labels fmt_tbl_*). Names in capitals are equ symbols
; that the assembler replaces before assembly.

; ---- data map (window 1 only, X:5000..5BFF) ------------------------------------------------
SRC0 equ $5000          ; source level 0: 256 x (glottal, buzz - glottal), 512-aligned
SRC1 equ $5200          ; source level 1
FDATA equ $5400         ; 3 groups x 6 vowel records x 9 words
RATE equ $54b0          ; envelope rates, 128
SOUND equ $5530         ; 16 sounds x 26 words
NOISE equ $5700         ; 128 noise samples of this block, 32 per lane
SBUF equ $5780          ; 32-sample voice buffer
VOICES equ $5800        ; 4 voice records x 64 words
RAW equ $5900           ; raw source values, ids 0..20
G_VPTR equ $5920
G_VCNT equ $5921
G_VBIT equ $5922
G_VMAP equ $5923
G_NST equ $5924         ; noise LFSR state
LFO_SEED equ $5925      ; shared LFO random generator
G_T0 equ $5926
G_T1 equ $5927
G_GIN equ $5928         ; cascade input gain of the current voice
G_U equ $5929           ; smoothed bandwidth value of the current voice
G_W equ $592a           ; weight within the vowel segment
G_PA equ $592b          ; vowel record a
G_SH equ $592c          ; shift factor / 2
G_BW equ $592d          ; bandwidth factor / 2
G_INC equ $592e         ; this block's increment after vibrato and drift
G_TBL equ $592f         ; source level base
G_NORM equ $5930        ; loudness normalization of the vowel position
G_MOR equ $5931         ; smoothed morph value of the current voice
G_SHF equ $5932         ; smoothed shift value of the current voice
COEF equ $5940          ; f, q of the four stages for the current voice
EFF equ $5950           ; effective source values of the current voice, ids 0..20
G_OUT equ $5a00         ; output base of this block (kept through every clear)
G_SR equ $5a01          ; caller SR
G_QN equ $5a02          ; entries left in this block
; voice record offsets
V_STATE equ $0          ; 0 off, 1 attack, 2 decay, 3 release, 4 kill, 5 damp, 6 pending
V_GEN equ $1            ; stored generation of the lane
V_SGEN equ $2           ; generation of the sounding note
V_PEND equ $3           ; a pending ONSET waits
V_PGEN equ $4           ; its generation
V_LINC equ $5           ; ONSET latch: increment (top 24 bits), velocity, sound slot, bank A
V_LVEL equ $6
V_LSLOT equ $7
V_LBANK equ $8
V_INC equ $9
V_VEL equ $a
V_SND equ $b            ; sound record address
V_FDP equ $c            ; vowel data of the voice group
V_VOW equ $d            ; start vowel, Q23 turn
V_ENV equ $e
V_SMB equ $f            ; smoothed bandwidth value (e << 16), -1 at a note start
V_MENV equ $10
V_PH0 equ $11
V_PH1 equ $12
V_PH2 equ $13
V_ST equ $14            ; L1 B1 L2 B2 L3 B3 L4 B4
V_AMP equ $1c
V_NENS equ $1d
V_SMM equ $1e           ; smoothed morph value
V_SMS equ $1f           ; smoothed shift value
V_VIB equ $20           ; LFO record, vibrato (sine)
V_DRF equ $30           ; LFO record, drift (random slew)

; ---- block target --------------------------------------------------------------------------
fmt_block:
move r0,x:>$5a00
move sr,x:>G_SR
move x:>G_SR,a
; Arithmetic modes for the whole block: no scaling (S1:S0), no double precision (DM), no
; sixteen-bit arithmetic (SA), no saturation (SM), two's complement rounding (RM = 0).
; Interrupt mask, bit 13 and the loop flags stay as the caller had them; restored at the exit.
and #>$cdb3ff,a
move a1,sr
nop
move #>$ffffff,m0
move #>$ffffff,m1
move #>$ffffff,m2
move #>$ffffff,m3
move #>$ffffff,m4
move #>$ffffff,m5
move #>$ffffff,m6
move #>$ffffff,m7
; Ready check: MAGIC, VERSION 0x000300 and READY.
move x:>$4e90,a
cmp #>$c0a10d,a
jne @init_engine
move x:>$4e91,a
cmp #>$300,a
jne @init_engine
move x:>$4e92,a
cmp #>$524459,a
jne @init_engine
; Normal block: TICK first, then the epoch, the fault or min(K, d) entries; render.
jsr @queue_poll
jsr @render
move x:>G_VMAP,a
move a1,x:>$4e96
block_exit:
move x:>G_SR,sr
nop
jmp @shim_return

init_engine:
; 1. READY = 0. 2. INIT_COUNT + 1. 3. X:4D00..4D4F = 0.
clr a
move a1,x:>$4e92
move x:>$4e93,a
add #>$1,a
move a1,x:>$4e93
move #>$4d00,r1
clr a
do #>$50,>@init_queue_end
move a1,x:(r1)+
init_queue_end:
; Tables from P to X. WP4: two NOPs keep each P read at LA-3 (A.3.1: no MOVEM at LA-2/LA-1).
move #>@fmt_tbl_source,r0
move #>SRC0,r1
do #>$400,>@init_source_end
move p:(r0)+,x0
nop
nop
move x0,x:(r1)+
init_source_end:
move #>@fmt_tbl_formant,r0
move #>FDATA,r1
do #>$a2,>@init_formant_end
move p:(r0)+,x0
nop
nop
move x0,x:(r1)+
init_formant_end:
move #>@fmt_tbl_rate,r0
move #>RATE,r1
do #>$80,>@init_rate_end
move p:(r0)+,x0
nop
nop
move x0,x:(r1)+
init_rate_end:
move #>@fmt_tbl_sound,r0
move #>SOUND,r1
do #>$1a0,>@init_sound_end
move p:(r0)+,x0
nop
nop
move x0,x:(r1)+
init_sound_end:
; 4. Every voice and every value to the defaults.
jsr @engine_reset
; 5. Ready header words 4..15: CORE and VOICEMAP, lanes 4 and K 4, the rest 0.
move #>$9,a
move a1,x:>$4e94
move #>$404,a
move a1,x:>$4e95
move #>$4e96,r1
clr a
do #>$a,>@init_header_end
move a1,x:(r1)+
init_header_end:
; 6. MAGIC, then VERSION, then READY last.
move #>$c0a10d,a
move a1,x:>$4e90
move #>$300,a
move a1,x:>$4e91
move #>$524459,a
move a1,x:>$4e92
; No queue work in an initialization block; TICK only, then silence from the reset voices.
move x:>$4d07,a
add #>$1,a
move a1,x:>$4d07
jsr @render
jmp @block_exit

; ---- reset (initialization, epoch, fault) ---------------------------------------------------
; Clears the noise and voice buffers, the voices, the raw sources and the scratch, then writes
; the source defaults and the fixed LFO fields. The state after a reset does not depend on history.
engine_reset:
move #>NOISE,r1
clr a
rep #$300
move a1,x:(r1)+
; Source defaults (the kind 4 and kind 5 record defaults): every knob 64, where it plays the
; selected sound's own value; sound 0, bank A 0, the unwanted ids 12..15 0.
move #>RAW,r1
move #>$40,a
rep #$15
move a1,x:(r1)+
clr a
move a1,x:>RAW+8
move a1,x:>RAW+12
move a1,x:>RAW+13
move a1,x:>RAW+14
move a1,x:>RAW+15
move a1,x:>RAW+16
move #>$123457,a
move a1,x:>G_NST
move #>$2a5c3b,a
move a1,x:>LFO_SEED
; Fixed LFO fields per lane: vibrato shape sine (0, cleared); drift shape random slew (5) at
; 0.50 Hz + 0.07 Hz per lane, full fade so it has no fade-in.
move #>VOICES+V_DRF,r1
move #<$40,n1
move #>$15d3,b
do #<$4,>@reset_lfo_end
move #>$5,a
move a1,x:(r1+$2)
move b1,x:(r1+$1)
move #>$7fffff,a
move a1,x:(r1+$8)
move #>$30e,x0
add x0,b
move (r1)+n1
reset_lfo_end:
rts

; ---- queue -----------------------------------------------------------------------------------
queue_poll:
    ; TICK counts every block entry, before any queue work.
    move x:>$4d07,a
    add #>$1,a
    move a1,x:>$4d07
    move x:>$4d00,a
    move x:>$4d01,b
    cmp b,a
    jne @queue_new_epoch
    move x:>$4d04,a
    tst a
    jne @queue_done
    ; d = (PROD - CONS) mod 2^24, read once.
    move x:>$4d02,a
    move x:>$4d03,b
    sub b,a
    and #>$ffffff,a
    move a1,x1
    tst a
    jeq @queue_done
    move x1,a
    and #>$ffffe0,a
    tst a
    jne @queue_fault
    move x1,a
    and #>$1f,a
    cmp #>$10,a
    jgt @queue_fault
    ; Consume exactly min(K, d) entries, K = 4.
    cmp #>$4,a
    jle @queue_count_ready
    move #>$4,a
queue_count_ready:
    move a1,x:>G_QN
queue_next:
    move x:>G_QN,a
    tst a
    jeq @queue_done
    sub #>$1,a
    move a1,x:>G_QN
    move x:>$4d03,a
    and #>$f,a
    lsl #2,a
    add #>$4d10,a
    move a1,r0
    nop
    ; Commit and epoch of the entry before its command words.
    move x:>$4d03,b
    add #>$1,b
    and #>$ffffff,b
    move b1,b
    move x:(r0+$3),a
    cmp b,a
    jne @queue_fault
    move x:(r0),a
    move x:>$4d01,b
    cmp b,a
    jne @queue_fault
    move x:(r0+$1),y1
    move x:(r0+$2),y0
    jsr @queue_dispatch
    ; CONS and CONSUMED after each consumed entry.
    move x:>$4d03,a
    add #>$1,a
    move a1,x:>$4d03
    move x:>$4d05,a
    add #>$1,a
    move a1,x:>$4d05
    jmp @queue_next
queue_done:
    rts
queue_new_epoch:
    ; Reset, then CONS = PROD, FAULT = 0 and ACK = REQ last.
    jsr @engine_reset
    move x:>$4d02,a
    move a1,x:>$4d03
    clr a
    move a1,x:>$4d04
    move x:>$4d00,a
    move a1,x:>$4d01
    rts
queue_fault:
    ; Reset as at an epoch, FAULT = 1, REJECTED + 1; no entry until a new epoch.
    jsr @engine_reset
    move #>$1,a
    move a1,x:>$4d04
    move x:>$4d06,a
    add #>$1,a
    move a1,x:>$4d06
    rts

; ---- commands: y1 = word0, y0 = word1 ---------------------------------------------------------
; Every unknown, reserved or out-of-range command, NOP and HELLO: consumed with no effect.
queue_dispatch:
move y1,a
and #>$f80000,a
move a1,a
cmp #>$a80000,a
jeq @d_onset
move y1,a
and #>$ffff00,a
move a1,a
cmp #>$a20000,a
jeq @d_param3
move y1,a
and #>$ff00ff,a
move a1,a
cmp #>$a10000,a
jeq @d_param
move y1,a
and #>$fff1ff,a
move a1,a
cmp #>$a01000,a
jeq @d_kill
cmp #>$a02000,a
jeq @d_release
move y1,a
cmp #>$a03000,a
jeq @d_alloff
d_none:
rts

; lane in a1 (0..3) -> r4 = voice record
lane_record:
lsl #6,a
add #>VOICES,a
move a1,r4
nop
rts

; ONSET: word0 0xA80000 | lane << 16 | m bits 22..7; word1 m bits 6..0 << 17 | e << 12 |
; velocity << 5 | generation, bit 4 zero. e <= 23, velocity 1..127, lane < 4.
d_onset:
jset #4,y0,>@d_none
move y0,a
lsr #12,a
and #>$1f,a
move a1,a
cmp #>$18,a
jge @d_none
move y0,a
lsr #5,a
and #>$7f,a
move a1,a
tst a
jeq @d_none
move y1,a
lsr #16,a
and #>$7,a
move a1,a
cmp #>$4,a
jge @d_none
jsr @lane_record
; generation = stored + 1 (mod 16), else no effect
move y0,a
and #>$f,a
move a1,x1
move x:(r4+V_GEN),a
add #>$1,a
and #>$f,a
move a1,a
cmp x1,a
jne @d_none
move x1,x:(r4+V_GEN)
move x1,x:(r4+V_PGEN)
; M = 1 << 23 | m; increment top 24 bits = M >> (24 - e)
move y1,a
and #>$ffff,a
lsl #7,a
move a1,x0
move y0,a
lsr #17,a
and #>$7f,a
or x0,a
or #>$800000,a
move a1,x:>G_T0
move y0,a
lsr #12,a
and #>$1f,a
move a1,x0
move #>$18,a
sub x0,a
move a1,x0
move x:>G_T0,a
rep x0
lsr a
move a1,x:(r4+V_LINC)
; velocity / 128, Q23
move y0,a
lsr #5,a
and #>$7f,a
lsl #16,a
move a1,x:(r4+V_LVEL)
; Latched at this moment: the sound slot and bank A.
move x:>RAW+8,a
move a1,x:(r4+V_LSLOT)
move x:>RAW+16,a
move a1,x:(r4+V_LBANK)
move #>$1,a
move a1,x:(r4+V_PEND)
; off -> pending; sounding (1..4) -> damp; damp and pending stay.
move x:(r4+V_STATE),a
tst a
jne @d_onset_busy
move #>$6,a
move a1,x:(r4+V_STATE)
rts
d_onset_busy:
cmp #>$5,a
jge @d_none
move #>$5,a
move a1,x:(r4+V_STATE)
rts

; KILL and RELEASE: word0 0xA01000 / 0xA02000 | lane << 9, bits 8..0 zero (classifier);
; word1 generation in bits 3..0, bits 23..4 zero; lane < 4. Two independent tests.
d_kill:
move #>$4,b
jmp @d_off
d_release:
move #>$3,b
d_off:
move y0,a
and #>$fffff0,a
move a1,a
tst a
jne @d_none
move y1,a
lsr #9,a
and #>$7,a
move a1,a
cmp #>$4,a
jge @d_none
jsr @lane_record
move y0,a
and #>$f,a
move a1,x1
; 1. a pending ONSET of this generation is cancelled (a pending lane goes off)
move x:(r4+V_PEND),a
tst a
jeq @d_off_sounding
move x:(r4+V_PGEN),a
cmp x1,a
jne @d_off_sounding
clr a
move a1,x:(r4+V_PEND)
move x:(r4+V_STATE),a
cmp #>$6,a
jne @d_off_sounding
clr a
move a1,x:(r4+V_STATE)
; 2. a sounding note of this generation stops: KILL quickly, RELEASE into its release.
; A note already stopping (release for RELEASE, kill, damp) stays as it is.
d_off_sounding:
move x:(r4+V_STATE),a
tst a
jeq @d_none
cmp #>$6,a
jeq @d_none
move x:(r4+V_SGEN),x0
move a1,y1
move x0,a
cmp x1,a
jne @d_none
move y1,a
cmp b,a
jge @d_none
move b1,x:(r4+V_STATE)
rts

; ALL OFF: word0 0xA03000 exactly, word1 0. Every note stops quickly, every pending ONSET is
; cancelled, every generation is 0. Source values stay.
d_alloff:
move y0,a
tst a
jne @d_none
move #>VOICES,r4
move #<$40,n4
do #<$4,>@d_alloff_end
clr a
move a1,x:(r4+V_PEND)
move a1,x:(r4+V_GEN)
move a1,x:(r4+V_SGEN)
move a1,x:(r4+V_PGEN)
move x:(r4+V_STATE),a
tst a
jeq @d_alloff_next
cmp #>$6,a
jne @d_alloff_kill
clr a
move a1,x:(r4+V_STATE)
jmp @d_alloff_next
d_alloff_kill:
move #>$4,a
move a1,x:(r4+V_STATE)
d_alloff_next:
move (r4)+n4
nop
d_alloff_end:
rts


; ---- sources: PARAM and PARAM3 ---------------------------------------------------------------
; src_check: id in x1, value in x0; a = 0 when the value is valid for a wanted source, else 1.
; Wanted: 0..11 and 16..20. Source 8 is the sound slot 0..15. Source 16 is bank A: voice in
; bits 1..0 (0 sound, 1 male, 2 female, 3 child), vowel in bits 4..2 (0 sound, 1..5 a e i o u),
; every other bit 0. Every other source is 0..127.
src_check:
move x1,a
cmp #>$8,a
jeq @src_check_slot
cmp #>$10,a
jeq @src_check_bank
cmp #>$c,a
jlt @src_check_7bit
cmp #>$10,a
jlt @src_check_no
cmp #>$14,a
jgt @src_check_no
src_check_7bit:
move x0,a
and #>$ffff80,a
rts
src_check_slot:
move x0,a
and #>$fffff0,a
rts
src_check_bank:
move x0,a
and #>$ffffe0,a
tst a
jne @src_check_no
move x0,a
and #>$1c,a
cmp #>$18,a
jlt @src_check_yes
src_check_no:
move #>$1,a
rts
src_check_yes:
clr a
rts

; src_store: store value x0 of source x1 if src_check passes.
src_store:
jsr @src_check
tst a
jne @src_store_done
move x1,a
add #>RAW,a
move a1,r5
nop
move x0,x:(r5)
src_store_done:
rts

; PARAM: word0 0xA10000 | id << 8, bits 7..0 zero (classifier); word1 the value. An id that
; is not wanted, or a value out of range, has no effect.
d_param:
move y1,a
lsr #8,a
and #>$ff,a
move a1,x1
move y0,x0
jmp @src_store

; PARAM3: word0 0xA20000 | id, id 0..10 (bits 15..8 zero, classifier); word1 v0 | v1 << 7 |
; v2 << 14, presence bits 21..23; sources id, id + 1, id + 2. A present sound slot 16..127
; makes the whole entry have no effect. Then every present value is stored; a value for
; source 12 (not wanted at minor 0) has no effect.
d_param3:
move y1,a
and #>$ff,a
move a1,a
cmp #>$b,a
jge @d_none
move a1,x:>G_T0
move #>$8,b
sub a,b
jlt @d_param3_c0
cmp #>$2,b
jgt @d_param3_c0
tst b
jeq @d_param3_s0
cmp #>$1,b
jeq @d_param3_s1
jclr #23,y0,>@d_param3_c0
move y0,a
lsr #14,a
jmp @d_param3_slot
d_param3_s1:
jclr #22,y0,>@d_param3_c0
move y0,a
lsr #7,a
jmp @d_param3_slot
d_param3_s0:
jclr #21,y0,>@d_param3_c0
move y0,a
d_param3_slot:
and #>$70,a
move a1,a
tst a
jne @d_none
d_param3_c0:
jclr #21,y0,>@d_param3_c1
move y0,a
and #>$7f,a
move a1,x0
move x:>G_T0,x1
jsr @src_store
d_param3_c1:
jclr #22,y0,>@d_param3_c2
move y0,a
lsr #7,a
and #>$7f,a
move a1,x0
move x:>G_T0,a
add #>$1,a
move a1,x1
jsr @src_store
d_param3_c2:
jclr #23,y0,>@d_none
move y0,a
lsr #14,a
and #>$7f,a
move a1,x0
move x:>G_T0,a
add #>$2,a
move a1,x1
jmp @src_store

; ---- render ------------------------------------------------------------------------------------
render:
move x:>G_OUT,r6
clr a
rep #$20
move a,y:(r6)+
; Noise of this block: 24-bit Galois LFSR, taps 24 23 22 17 (period 2^24 - 1), scaled to a
; quarter of full scale; 128 samples in sequence, lane l reads samples 32 l .. 32 l + 31, so
; the voices' breath does not add coherently.
move x:>G_NST,a
move #>$e10000,x0
move #>NOISE,r2
move #>$200000,y0
do #<$80,>@noise_end
clr b
lsr a
tcs x0,b
move b1,y1
eor y1,a
move a1,x1
mpy x1,y0,b
move b,x:(r2)+
noise_end:
move a1,x:>G_NST
; Voices: every sounding lane adds into the output; VMAP collects the lanes still sounding.
clr a
move a1,x:>G_VMAP
move #>$1,a
move a1,x:>G_VBIT
move #>VOICES,a
move a1,x:>G_VPTR
move #>$4,a
move a1,x:>G_VCNT
render_next:
move x:>G_VPTR,r4
nop
move x:(r4+V_STATE),a
tst a
jeq @render_skip
cmp #>$6,a
jne @render_go
jsr @voice_install
render_go:
jsr @voice_render
move x:>G_VPTR,r4
nop
move x:(r4+V_STATE),a
tst a
jeq @render_skip
move x:>G_VMAP,a
move x:>G_VBIT,x0
or x0,a
move a1,x:>G_VMAP
render_skip:
move x:>G_VBIT,a
lsl #1,a
move a1,x:>G_VBIT
move x:>G_VPTR,a
add #>$40,a
move a1,x:>G_VPTR
move x:>G_VCNT,a
sub #>$1,a
move a1,x:>G_VCNT
tst a
jne @render_next
; 10. Output stage, once per block on the voice sum s (steps 5 and 9 unchanged): x = G s with
; G = 4 x $4e8e5d = 2.4549 (gain-headroom-01's 1.2274, +1.78 dB, doubled: +6.02 dB with FM, owner's
; ruling 2026-11-13; 2.4549 is not a Q23 word, so the product keeps $4e8e5d and shifts by 2);
; |x| <= T: y = x; above T: y = sign(x) (T + D w (2 - w)), w = min((|x| - T) / (2 D), 1), D = M - T,
; T = 0.5, M = $5628AC, twice the largest output word FM 2.0 reached in its 17-case offline matrix
; (0.673116, 3.44 dB below full scale). T, D and M doubled with x: the same samples take the knee,
; the same w, y twice the gain-headroom-01 word (to the truncation LSB). |y| <= M always.
move x:>G_OUT,r6
do #<$20,>@knee_end
move y:(r6),x0
move #>$4e8e5d,y0
mpy y0,x0,a
asl #2,a,a
tfr a,b
abs a
sub #>$400000,a
jgt @knee_over
tfr b,a
jmp @knee_store
knee_over:
; w = u x (1 / 2D) / 8, x 8, limited to 1
move a,x0
move #>$2e3634,y0
mpy y0,x0,a
asl #3,a,a
move a,x0
move #>$7fffff,a
sub x0,a
move a1,x0
mpy x0,x0,a
move a,x0
move #>$7fffff,a
sub x0,a
move a,x0
move #>$1628ac,y0
mpy y0,x0,a
add #>$400000,a
tst b
jge @knee_store
neg a
knee_store:
move a,y:(r6)+
knee_end:
rts

; ---- install a pending ONSET (r4 = voice) ---------------------------------------------------------
voice_install:
move x:(r4+V_LINC),x0
move x0,x:(r4+V_INC)
move x:(r4+V_LVEL),x0
move x0,x:(r4+V_VEL)
move x:(r4+V_PGEN),x0
move x0,x:(r4+V_SGEN)
clr a
move a1,x:(r4+V_PEND)
; sound record: SOUND + 26 x slot
move x:(r4+V_LSLOT),x0
move #>$1a,y0
mpy y0,x0,a
asr a
move a0,x0
move #>SOUND,a
add x0,a
move a1,x:(r4+V_SND)
move a1,r5
; group: bank A voice field, 0 = the sound's group
move x:(r4+V_LBANK),a
and #>$3,a
tst a
jne @install_group_bank
move x:(r5),a
jmp @install_group
install_group_bank:
sub #>$1,a
install_group:
move a1,x0
move #>$36,y0
mpy y0,x0,a
asr a
move a0,x0
move #>FDATA,a
add x0,a
move a1,x:(r4+V_FDP)
; vowel: bank A vowel field, 0 = the sound's vowel; start position vowel / 5 of a turn
move x:(r4+V_LBANK),a
lsr #2,a
and #>$7,a
tst a
jne @install_vowel_bank
move x:(r5+$1),a
jmp @install_vowel
install_vowel_bank:
sub #>$1,a
install_vowel:
move a1,x0
move #>$19999a,y0
mpy y0,x0,a
asr a
move a0,x:(r4+V_VOW)
move x:(r5+$2),x0
move x0,x:(r4+V_NENS)
; signal state of the new note
move #>$ffffff,a
move a1,x:(r4+V_SMB)
move a1,x:(r4+V_SMM)
move a1,x:(r4+V_SMS)
clr a
move a1,x:(r4+V_ENV)
move a1,x:(r4+V_PH0)
move a1,x:(r4+V_AMP)
move r4,b
add #>V_ST,b
move b1,r2
nop
rep #$8
move a1,x:(r2)+
move #>$555555,x0
move x0,x:(r4+V_PH1)
move #>$aaaaaa,x0
move x0,x:(r4+V_PH2)
move #>$7fffff,x0
move x0,x:(r4+V_MENV)
; vibrato: delay (e x 8 blocks) and fade-in from the effective delay value, then key sync
move x:>RAW+19,x0
move x:(r5+$18),x1
jsr @knob_map
move r4,b
add #>V_VIB,b
move b1,r1
move a1,x:>G_T1
lsr #13,a
move a1,x:(r1+$b)
move x:>G_T1,x0
jsr @fade_q
jsr @lfo_reset
; drift: a new random target, no delay, no fade-in
move r4,b
add #>V_DRF,b
move b1,r1
nop
jsr @lfo_reset
move #>$7fffff,x0
move x0,x:(r1+$8)
move #>$1,a
move a1,x:(r4+V_STATE)
rts

; knob_map: x0 = knob 0..127, x1 = the sound's centre c << 16 (c 1..126), or -1 for a
; source without a centre. Out: a1 = e << 16 with a 16-bit fraction, piecewise linear through
; (0, 0), (64, c), (127, 127); without a centre e = knob. Every knob moves its value over the
; whole travel on every sound, and plays the sound's own value at 64.
knob_map:
move x1,a
tst a
jlt @knob_raw
move x0,a
cmp #>$40,a
jge @knob_upper
lsl #17,a
move a1,y0
mpy x1,y0,a
rts
knob_upper:
move #>$7f,b
sub a,b
move b1,y0
move #>$20820,y1
mpy y1,y0,b
asr b
move b0,y0
move #>$7f0000,a
sub x1,a
move a1,y1
mpy y1,y0,b
move #>$7f0000,a
sub b,a
rts
knob_raw:
; issue #120: a negative centre word other than -1 is an offset centre, $800000 | c << 16 (attack, decay,
; release): e = clamp(k + c - 64, 0, 127). -1 (no centre): e = k.
move x0,a
lsl #16,a
move x1,b
cmp #>$ffffff,b
jeq @knob_raw_end
and #>$7f0000,b
move b1,y1
add y1,a
sub #>$400000,a
jge @knob_off_high
clr a
jmp @knob_raw_end
knob_off_high:
cmp #>$7f0000,a
jle @knob_raw_end
move #>$7f0000,a
knob_raw_end:
rts

; smooth: a = target, r5 -> the voice's smoother word (negative: a note start, take the target).
; Out: a1 = the new smoothed value, stored.
smooth:
move x:(r5),b
tst b
jlt @smooth_take
sub b,a
asr #5,a,a
add b,a
smooth_take:
move a1,x:(r5)
rts

; rate_of: b1 = e << 16. Out: y0 = the envelope rate, linear between the table entries.
rate_of:
move b1,x0
move b1,a
lsr #16,a
add #>RATE,a
move a1,r2
move x0,a
and #>$ffff,a
lsl #7,a
move a1,x1
move x:(r2)+,a
move x:(r2),b
sub a,b
move b1,y0
mpy x1,y0,b
add b,a
move a1,y0
rts

; fade_q: the LFO fade-in from a Q16 value in x0: 5 ms x 2^(v x 10 / 127) (lfo_set_fade).
fade_q:
move #>$7f0000,a
sub x0,a
move a1,x0
move #>$50a143,y0
move #>2182,x1
jsr @lfo_exp
move a1,x:(r1+$9)
rts

; ---- one voice, one block (r4 = voice) ----------------------------------------------------------
voice_render:
; 1. Effective values: EFF[i] = knob_map(RAW[i], centre i of the sound), e << 16, i = 0..20.
move x:(r4+V_SND),a
add #>$5,a
move a1,r5
move #>RAW,r2
move #>EFF,r3
do #<$15,>@eff_end
move x:(r2)+,x0
move x:(r5)+,x1
jsr @knob_map
move a1,x:(r3)+
; WP4: two NOPs keep the two-word JSR at LA-4 (A.3.1: no call at LA-3..LA-1).
nop
nop
eff_end:
; Morph, shift and bandwidth move the formant filters; a jump in one of them (a lock, a
; PARAM) rings the cascade, so each follows its knob with a one-pole smoother, 1/32 per block
; (time constant about 21 ms). A note starts at the value.
move x:>EFF+0,a
move r4,b
add #>V_SMM,b
move b1,r5
nop
jsr @smooth
move a1,x:>G_MOR
move x:>EFF+5,a
move r4,b
add #>V_SMS,b
move b1,r5
nop
jsr @smooth
move a1,x:>G_SHF
move x:>EFF+6,a
move r4,b
add #>V_SMB,b
move b1,r5
nop
jsr @smooth
move a1,x:>G_U
; 2. Amplitude envelope (ADSR), rates from the rate table.
move x:(r4+V_ENV),a
move x:(r4+V_STATE),b
cmp #>$1,b
jeq @env_attack
cmp #>$2,b
jeq @env_decay
cmp #>$3,b
jeq @env_release
cmp #>$4,b
jeq @env_kill
; damp: this block ramps to zero; then the pending ONSET is installed, or the lane is off
clr a
move a1,x:(r4+V_ENV)
move x:(r4+V_PEND),b
tst b
jeq @env_damp_off
move #>$6,b
move b1,x:(r4+V_STATE)
jmp @env_done
env_damp_off:
clr b
move b1,x:(r4+V_STATE)
jmp @env_done
env_attack:
move x:>EFF+1,b
jsr @rate_of
move x:(r4+V_ENV),a
move y0,x0
add x0,a
cmp #>$7fffff,a
jlt @env_store
move #>$7fffff,a
move #>$2,b
move b1,x:(r4+V_STATE)
jmp @env_store
env_decay:
move x:>EFF+2,b
jsr @rate_of
move x:(r4+V_ENV),a
move x:>EFF+3,b
sub a,b
move b,x1
mpy x1,y0,b
add b,a
jmp @env_store
env_release:
move x:>EFF+4,b
jsr @rate_of
move x:(r4+V_ENV),a
move a,x1
mpy x1,y0,b
sub b,a
jmp @env_floor
env_kill:
move a,x1
move #>$200000,y0
mpy x1,y0,a
env_floor:
cmp #>$200,a
jge @env_store
clr a
clr b
move b1,x:(r4+V_STATE)
env_store:
move a1,x:(r4+V_ENV)
env_done:
; morph envelope: decays from full at the note start
move x:>EFF+11,b
jsr @rate_of
move x:(r4+V_MENV),x1
mpy x1,y0,b
move x1,a
sub b,a
move a1,x:(r4+V_MENV)
; 3. Pitch: vibrato (sine, rate, depth, delay and fade) and drift (random slew).
move r4,b
add #>V_VIB,b
move b1,r1
move x:>EFF+17,x0
jsr @vib_set_rate
move x:>EFF+18,x0
jsr @lfo_set_depth_q
jsr @lfo_block
move x:(r1+$5),x0
move x0,x:>G_T0
move r4,b
add #>V_DRF,b
move b1,r1
move x:>EFF+20,x0
jsr @lfo_set_depth_q
jsr @lfo_block
move x:(r1+$5),x0
; x = vibrato x 1/6 octave + drift x 1/20 octave
move #>$066666,y0
mpy y0,x0,a
move x:>G_T0,x0
move #>$155555,y0
mac y0,x0,a
move a,x0
jsr @lfo_pitch
move x:(r4+V_INC),x0
mpy y0,x0,a
asl a
move a1,x:>G_INC
; source level: 60 harmonics up to 466 Hz, 20 above
move a1,b
move #>SRC0,a
cmp #>$27ba7,b
jle @level_ready
move #>SRC1,a
level_ready:
move a1,x:>G_TBL
; 4. Vowel position u = start vowel + (morph - 64) / 128 + (amount - 64) / 64 x 0.4 x morph
; envelope, cyclic over a e i o u a; segment = floor(5 u), weight = frac(5 u).
move x:(r4+V_VOW),a
move x:>G_MOR,b
sub #>$400000,b
move b1,x0
add x0,a
move x:>EFF+10,b
sub #>$400000,b
asl b
move b1,x0
move #>$333333,y0
mpy y0,x0,b
move b,x0
move x:(r4+V_MENV),y0
mpy y0,x0,b
add b,a
and #>$7fffff,a
move a1,x0
move #>$500000,y0
mpy y0,x0,a
move a1,x1
move x1,a
lsr #20,a
move a1,x0
lsl #3,a
add x0,a
move x:(r4+V_FDP),x0
add x0,a
move a1,x:>G_PA
move x1,a
and #>$fffff,a
lsl #3,a
move a1,x:>G_W
; shift factor 2^((s - 64) / 64) and bandwidth factor 2^((b - 64) / 64), both halved
move x:>G_SHF,a
sub #>$400000,a
asl a
move a1,x0
jsr @lfo_pitch
move y0,x:>G_SH
move x:>G_U,a
sub #>$400000,a
asl a
move a1,x0
jsr @lfo_pitch
move y0,x:>G_BW
; stage coefficients: lerp between the two vowel records, then shift and bandwidth, clamped
move x:>G_PA,r2
move #<$9,n2
move #>COEF,r5
lua (r2)+n2,r3
move x:>G_W,x1
do #<$4,>@coef_end
move x:(r2)+,a
move x:(r3)+,b
sub a,b
move b,y0
mac x1,y0,a
move a,x0
move x:>G_SH,y0
mpy y0,x0,a
asl a
move #>$6ccccc,y1
cmp y1,a
tgt y1,a
move a,x:(r5)+
move x:(r2)+,a
move x:(r3)+,b
sub a,b
move b,y0
mac x1,y0,a
move a,x0
move x:>G_BW,y0
mpy y0,x0,a
asl a
move #>$79999a,y1
cmp y1,a
tgt y1,a
move #>$028f5c,y1
cmp y1,a
tlt y1,a
move a,x:(r5)+
coef_end:
move x:(r2),a
move x:(r3),b
sub a,b
move b,y0
mac x1,y0,a
move a,x:>G_NORM
; 5. Output gain target: envelope x velocity x normalization. It is applied after the cascade
; (step 9), so every note end fades the ringing formants too. Cascade input gain: the
; ensemble factor / 4 (one source 0.75, two 0.375, three 0.25).
move #>$180000,a
move x:(r4+V_NENS),b
cmp #>$2,b
jlt @amp_ens
move #>$0c0000,a
jeq @amp_ens
move #>$080000,a
amp_ens:
move a1,x:>G_GIN
move x:(r4+V_ENV),x0
move x:(r4+V_VEL),y0
mpy y0,x0,a
move a,x0
move x:>G_NORM,y0
mpy y0,x0,a
move x:(r4+V_AMP),b
move a1,x:(r4+V_AMP)
move b1,r7
sub b,a
asr #5,a,a
move a1,n7
; 6. Sources into SBUF: one to three detuned copies of the blended pulse.
move x:>G_TBL,r6
move #>$1ff,m5
move x:>EFF+9,a
move a1,y1
move x:(r4+V_PH0),r3
move x:>G_INC,n3
jsr @source_write
move r3,x:(r4+V_PH0)
move x:(r4+V_NENS),a
cmp #>$2,a
jlt @sources_done
move x:(r4+V_SND),r2
nop
move x:(r2+$3),x0
move x:>G_INC,y0
mpy y0,x0,a
asl a
move a1,n3
move x:(r4+V_PH1),r3
jsr @source_add
move r3,x:(r4+V_PH1)
move x:(r4+V_NENS),a
cmp #>$3,a
jlt @sources_done
move x:(r4+V_SND),r2
nop
move x:(r2+$4),x0
move x:>G_INC,y0
mpy y0,x0,a
asl a
move a1,n3
move x:(r4+V_PH2),r3
jsr @source_add
move r3,x:(r4+V_PH2)
sources_done:
move #>$ffffff,m5
; 7. Breath: ((1 - breath) x pulse + breath x noise) x input gain; the lane's own noise.
move x:>EFF+7,a
move a1,y1
move #>$7fffff,a
sub y1,a
move a1,x0
move x:>G_GIN,y0
mpy y0,x0,a
move a,x1
move y1,x0
mpy y0,x0,a
move a,y1
move #>SBUF,r2
move r4,a
sub #>VOICES,a
lsr #1,a
add #>NOISE,a
move a1,r3
do #<$20,>@mix_end
move x:(r2),x0
move x:(r3)+,y0
mpy x1,x0,a
mac y1,y0,a
move a,x:(r2)+
mix_end:
; 8. Four state-variable low-pass stages in cascade, in place on SBUF:
; L += f B; H = x - L - q B; B += f H; out = L.
move #>COEF,r5
move r4,b
add #>V_ST,b
move b1,r3
do #<$4,>@cascade_end
move x:(r5)+,y0
move x:(r5)+,y1
move x:(r3)+,a
move x:(r3)-,x1
move #>SBUF,r2
do #<$20,>@stage_end
mac x1,y0,a x:(r2),x0
tfr x0,b
sub a,b
mac -y1,x1,b
tfr x1,b b,x0
mac y0,x0,b a,x:(r2)+
move b,x1
stage_end:
move a,x:(r3)+
move x1,x:(r3)+
cascade_end:
; 9. The output gain ramp, then add the voice to the output (x 2), limited.
move x:>G_OUT,r6
move #>SBUF,r2
do #<$20,>@output_end
move x:(r2)+,x0
move r7,y0
mpy y0,x0,a (r7)+n7
asl a
move y:(r6),x0
add x0,a
move a,y:(r6)+
output_end:
rts

; source_write / source_add: 32 samples of one source into SBUF (write, or add).
; r3 phase, n3 increment, r6 level base (512-aligned), m5 = $1ff, y1 buzz.
; v = g + buzz x d at the two neighbouring table points, then linear interpolation.
source_write:
move #>SBUF,r2
do #<$20,>@source_write_end
move r3,a
lsr #15,a
and #>$1fe,a
move a1,n6
move r3,a
and #>$ffff,a
lsl #7,a
lua (r6)+n6,r5
move a1,x0
move x:(r5)+,a
move x:(r5)+,y0
mac y1,y0,a x:(r5)+,b
move x:(r5)+,y0
mac y1,y0,b
sub a,b
move b,y0
mac y0,x0,a (r3)+n3
move a,x:(r2)+
source_write_end:
rts
source_add:
move #>SBUF,r2
do #<$20,>@source_add_end
move r3,a
lsr #15,a
and #>$1fe,a
move a1,n6
move r3,a
and #>$ffff,a
lsl #7,a
lua (r6)+n6,r5
move a1,x0
move x:(r5)+,a
move x:(r5)+,y0
mac y1,y0,a x:(r5)+,b
move x:(r5)+,y0
mac y1,y0,b
sub a,b
move b,y0
mac y0,x0,a (r3)+n3
move x:(r2),b
add b,a
move a,x:(r2)+
source_add_end:
rts

; vib_set_rate: INC from x0 = e << 16 (e 0..127): 2 Hz x 2^(e x 2.5 / 127), 2 Hz to 11.3 Hz.
vib_set_rate:
move #>$142863,y0
move #>44695,x1
jsr @lfo_exp
move a1,x:(r1+$1)
rts

; ---- LFO routines, copied from engines/lfo/src/lfo.asm (SHA-256 in NOTICE.md) ------------------
; Only the label of the random seed is this engine's (LFO_SEED). Tempo sync is not used.
; Record (X:r1 + offset): +0 PH, +1 INC, +2 SHP, +3 FLG, +4 PREV, +5 OUT, +6 STEP, +7 DEP,
; +8 FADE, +9 FINC, +a DLY, +b DLYN, +c RA, +d RB, +e DIV, +f RAW.
lfo_block:
    move x:(r1+$3),a
    and #>$2,a
    jne @lfo_shape_now
    move x:(r1),b
    move x:(r1+$1),x0
    add x0,b
    move #>$7fffff,y1
    cmp y1,b
    jle @lfo_phase_store
    move x:(r1+$3),a
    and #>$1,a
    jeq @lfo_wrap_free
    move x:(r1+$3),a
    or #>$2,a
    move a1,x:(r1+$3)
    move y1,b
    jmp @lfo_phase_store
lfo_wrap_free:
    jsr @lfo_new_random
lfo_phase_store:
    move b1,x:(r1)
lfo_shape_now:
    jsr @lfo_shape
    move a,x:(r1+$f)
lfo_post:
    move x:(r1+$a),b
    tst b
    jeq @lfo_fade
    sub #>$1,b
    move b1,x:(r1+$a)
    clr b
    jmp @lfo_apply
lfo_fade:
    move x:(r1+$8),b
    move x:(r1+$9),x1
    add x1,b
    move #>$7fffff,y1
    cmp y1,b
    jle @lfo_fade_store
    move y1,b
lfo_fade_store:
    move b1,x:(r1+$8)
lfo_apply:
    move x:(r1+$f),x0
    move x:(r1+$7),y0
    mpyr y0,x0,a
    move a,x0
    move b,y0
    mpyr y0,x0,a
    move x:(r1+$5),b
    move b,x:(r1+$4)
    move a,x:(r1+$5)
    sub b,a
    asr #5,a,a
    move a,x:(r1+$6)
    rts
lfo_shape:
    move x:(r1+$2),a
    move x:(r1),x0
    tst a
    jeq @lfo_sine
    cmp #>$1,a
    jeq @lfo_tri
    cmp #>$2,a
    jeq @lfo_saw
    cmp #>$3,a
    jeq @lfo_square
    cmp #>$4,a
    jeq @lfo_sh
lfo_slew:
    move x:(r1+$d),a
    move x:(r1+$c),y0
    sub y0,a
    asr a
    move a,x1
    move x0,b
    asr b
    add #>$400000,b
    move b,y1
    mpy y1,x1,a
    asl a
    add y0,a
    rts
lfo_sh:
    move x:(r1+$d),a
    rts
lfo_saw:
    move x0,a
    rts
lfo_square:
    move x0,a
    tst a
    jge @lfo_square_low
    move #>$7fffff,a
    rts
lfo_square_low:
    move #>$800000,a
    rts
lfo_tri:
    move x0,a
    add #>$400000,a
    move a1,x1
    move x1,a
    abs a
    sub #>$400000,a
    asl a
    neg a
    rts
lfo_sine:
    move x0,a
    add #>$400000,a
    move a1,x1
    move x1,a
    abs a
    sub #>$400000,a
    asl a
    neg a
    move a,x0
    mpyr x0,x0,a
    move a,y0
    move #>$04995e,x1
    mpy x1,y0,a
    add #>$d6e79e,a
    move a,x1
    mpy x1,y0,a
    add #>$64801f,a
    move a,x1
    mpy x1,x0,a
    asl a
    rts
lfo_new_random:
    move x:(r1+$d),a
    move a1,x:(r1+$c)
    move x:>LFO_SEED,x0
    move #>$19660d,y0
    mpy y0,x0,a
    asr a
    move a0,x0
    move #>$6ef35f,a
    add x0,a
    move a1,x:>LFO_SEED
    move a1,x:(r1+$d)
    rts
lfo_reset:
    move #>$800000,x0
    move x0,x:(r1)
    jsr @lfo_new_random
lfo_note:
    clr a
    move a1,x:(r1+$8)
    move x:(r1+$b),x0
    move x0,x:(r1+$a)
    move x:(r1+$3),a
    and #>$fffffd,a
    move a1,x:(r1+$3)
    rts
lfo_exp:
    ; this engine passes the value already as v << 16 (the copied entry shifted v here)
    mpy y0,x0,a
    move a1,b
    lsr #19,b
    move b1,y1
    asl #4,a,a
    and #>$7fffff,a
    move a1,x0
    jsr @lfo_exp2f
    move a,y0
    mpy x1,y0,a
    asl y1,a,a
    rts
lfo_exp2f:
    move #>$0511af,y0
    mpy y0,x0,a
    add #>$0e5b8a,a
    move a,y0
    mpy y0,x0,a
    add #>$2c92c6,a
    move a,y0
    mpy y0,x0,a
    add #>$3ffe3e,a
    rts
lfo_pitch:
    move x0,a
    tst a
    jge @lfo_pitch_up
    sub #>$800000,a
    move a,x0
    jsr @lfo_exp2f
    asr a
    move a,y0
    rts
lfo_pitch_up:
    jsr @lfo_exp2f
    move a,y0
    rts
lfo_set_depth_q:
    ; this engine passes the value already as v << 16 (the copied entry shifted v here)
    mpyr x0,x0,a
    move a,x0
    move #>$410308,y0
    mpyr y0,x0,a
    asl a
    move a,x:(r1+$7)
    rts
fmt_code_end:
