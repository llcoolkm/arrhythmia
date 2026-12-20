; SPDX-License-Identifier: MIT
; Copyright (c) 2026 km. Resonator algorithms ported from Mutable Instruments Rings
; (Copyright 2015 Emilie Gillet, MIT; see NOTICE.md): modal resonator bank, sympathetic
; strings and the dispersive string, with Rings' exciters, coefficient chains and tables,
; translated to DSP56300 24-bit fixed point. Engine ABI 3.0, minor 0, four lanes, K = 4.
; {NAME} and {expression} are layout constants (layout.py), substituted by build.py.
; Lines between ";#variant" and ";#end" are emitted once per main-line memory (x, y):
; {M} becomes the space and {V} the label suffix.

res_block:
move r0,x:>{OUTBASE}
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
jne @init
move x:>$4e91,a
cmp #>$300,a
jne @init
move x:>$4e92,a
cmp #>$524459,a
jne @init
jsr @queue_poll
jmp @render
init:
; 1. READY = 0. 2. INIT_COUNT + 1. 3. X:4D00..4D4F = 0.
clr a
move a1,x:>$4e92
move x:>$4e93,a
add #>$1,a
move a1,x:>$4e93
move #>$4d00,r1
clr a
do #>$50,@init_queue_end
move a1,x:(r1)+
init_queue_end:
; 4. Every voice and value to the defaults.
jsr @engine_reset
; 5. Ready header words 4..15: CORE; lanes 4, K 4; the rest 0.
move #>$1,a
move a1,x:>$4e94
move #>$404,a
move a1,x:>$4e95
move #>$4e96,r1
clr a
do #>$a,@init_header_end
move a1,x:(r1)+
init_header_end:
; 6. MAGIC, VERSION, READY last. No entry is consumed in an initialization block.
move #>$c0a10d,a
move a1,x:>$4e90
move #>$300,a
move a1,x:>$4e91
move #>$524459,a
move a1,x:>$4e92
move x:>$4d07,a
add #>$1,a
move a1,x:>$4d07
jmp @render

; ---------------------------------------------------------------- reset
; Clears every engine word (windows 0..5 except the output base), then the source defaults.
engine_reset:
clr a
move #>{T0},r0
do #>{0x4E90-T0},@rs_w0
move a,x:(r0)+
rs_w0:
; WP6: the data of the old windows 3..5 lives in the line block tails, cleared with windows 1 and 2.
move #>$5000,r0
do #>$c00,@rs_w1
move a,x:(r0)+
rs_w1:
move #>$3400,r0
do #>$c00,@rs_w2
move a,y:(r0)+
rs_w2:
; Sources: structure, brightness, damping, position, release, velocity, tone 64; drone 36;
; sound slot 0; vibrato 0; rate 64; drive 64. Bank 0 (modal, auto exciter).
move #>$40,a
move #>{SRC},r0
do #>$7,@rs_src
move a,x:(r0)+
rs_src:
move #>@tab_xc,r0
move #>{XC},r1
do #>{XC_WORDS},@rs_xc
; Appendix A.3.1: no P-space move at LA-1 or LA-2, so the table read sits at LA-3.
move p:(r0)+,x0
nop
nop
move x0,x:(r1)+
rs_xc:
move #>$24,a
move a,x:>{SRC+7}
move #>$40,a
move a,x:>{SRC+10}
move a,x:>{SRC+11}
move #>$5a5a5,a
move a,x:>{RNG}
move #>{GG1},a
move a,x:>{LIMG}
move #>{LIM_PEAK0},a
move a,x:>{LIMPK}
rts

; ---------------------------------------------------------------- queue
queue_poll:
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
cmp #>$4,a
jle @queue_count_ready
move #>$4,a
queue_count_ready:
move a1,x:>{SVC}
queue_next:
move x:>{SVC},a
tst a
jeq @queue_done
sub #>$1,a
move a1,x:>{SVC}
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
jsr @dispatch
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
jsr @engine_reset
move x:>$4d02,a
move a1,x:>$4d03
clr a
move a1,x:>$4d04
move x:>$4d00,a
move a1,x:>$4d01
rts
queue_fault:
jsr @engine_reset
move #>$1,a
move a1,x:>$4d04
move x:>$4d06,a
add #>$1,a
move a1,x:>$4d06
rts

; ---------------------------------------------------------------- commands
; y1 = word0, y0 = word1. Unknown, reserved and out-of-range commands have no effect.
dispatch:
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
rts
; Lane record pointer r1 and voice record pointer r2 for lane a (0..3).
d_ptrs:
move a1,x0
lsl #3,a
add #>{LANES},a
move a1,r1
move x0,a
lsl #2,a
move a1,x1
lsl #2,a
add x1,a
add #>{VREC},a
move a1,r2
rts
d_onset:
jset #4,y0,@d_none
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
jsr @d_ptrs
nop
move y0,a
and #>$f,a
move a1,x1
move x:(r1+{L_GEN}),a
add #>$1,a
and #>$f,a
move a1,a
cmp x1,a
jne @d_none
move x1,x:(r1+{L_GEN})
; M = 1 << 23 | m (word0 bits 15..0 = m 22..7, word1 bits 23..17 = m 6..0), e, velocity.
move y1,a
and #>$ffff,a
move a1,a
lsl #7,a
move a1,x1
move y0,a
lsr #17,a
and #>$7f,a
or x1,a
or #>$800000,a
move a1,x:(r1+{L_M})
move y0,a
lsr #12,a
and #>$1f,a
move a1,x:(r1+{L_E})
move y0,a
lsr #5,a
and #>$7f,a
move a1,x:(r1+{L_VEL})
; Latched at ONSET: bank, velocity amount and tone. A bank field at 3 (sound) takes its value from the sound slot
; (source 8): tab_sound[slot] = model | exciter << 2. S marks the fields at 3: t = b & (b >> 1) & 5, S = t | t << 1;
; the latched bank is b ^ ((b ^ sound) & S). A sounding voice keeps the model and exciter of its own ONSET (install).
move x:>{SRC+8},n0
move #>@tab_sound,r0
move x:>{BANK},a
move (r0)+n0
move a1,y1
move p:(r0),x1
lsr #1,a
and y1,a
and #>$5,a
move a1,x0
lsl #1,a
or x0,a
move a1,x0
move y1,a
eor x1,a
and x0,a
eor y1,a
move a1,x:(r1+{L_BANK})
move x:>{SRC+6},a
lsl #8,a
move x:>{SRC+5},x1
or x1,a
move a1,x:(r1+{L_LAT})
move #>$1,a
move a1,x:(r1+{L_PEND})
; A sounding lane is damped first: one block to silence, then the new note.
move x:(r2+{V_ST}),a
tst a
jeq @d_none
move #>{STATE_STOP},a
move a1,x:(r2+{V_ST})
d_none:
rts
d_release:
move #>$2,b
jmp @d_off
d_kill:
move #>$1,b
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
jsr @d_ptrs
nop
move y0,a
and #>$f,a
move a1,x1
; Test 1: the pending ONSET of this generation is cancelled.
move x:(r1+{L_GEN}),a
cmp x1,a
jne @d_off_sounding
move x:(r1+{L_PEND}),a
tst a
jeq @d_off_sounding
clr a
move a1,x:(r1+{L_PEND})
d_off_sounding:
; Test 2: the sounding note of this generation stops (KILL) or releases (RELEASE).
move x:(r2+{V_GEN}),a
cmp x1,a
jne @d_none
move x:(r2+{V_ST}),a
cmp #>{STATE_ON},a
jeq @d_off_on
cmp #>{STATE_REL},a
jne @d_none
cmp #>$1,b
jne @d_none
jmp @d_off_stop
d_off_on:
cmp #>$1,b
jeq @d_off_stop
move #>{STATE_REL},a
move a1,x:(r2+{V_ST})
clr a
move a1,x:(r2+{V_REL})
rts
d_off_stop:
move #>{STATE_STOP},a
move a1,x:(r2+{V_ST})
rts
d_alloff:
move y0,a
tst a
jne @d_none
move #>{LANES},r1
move #>{VREC},r2
move #>$8,n1
move #>$14,n2
do #>$4,@d_all_end
clr a
move a1,x:(r1+{L_GEN})
move a1,x:(r1+{L_PEND})
move x:(r2+{V_ST}),a
tst a
jeq @d_all_idle
move #>{STATE_STOP},a
move a1,x:(r2+{V_ST})
d_all_idle:
move (r1)+n1
move (r2)+n2
d_all_end:
rts
; PARAM: sources 0..11 (source 8 below 16) and 16 (the bank). Any other id: no effect.
d_param:
move y1,a
lsr #8,a
and #>$ff,a
move a1,a
cmp #>$10,a
jeq @d_param_bank
cmp #>$c,a
jge @d_none
move a1,x1
move #>$ffff80,b
cmp #>$8,a
jne @d_param_mask
move #>$fffff0,b
d_param_mask:
move b1,x0
move y0,a
and x0,a
move a1,a
tst a
jne @d_none
move x1,a
add #>{SRC},a
move a1,r1
nop
move y0,x:(r1)
rts
; Bank 16: model bits 1..0, exciter bits 3..2 (each 0..2, or 3: the sound slot gives it), every other bit 0, or no
; effect.
d_param_bank:
move y0,a
and #>$fffff0,a
move a1,a
tst a
jne @d_none
move y0,x:>{BANK}
rts
; PARAM3: base 0..10; a present sound component of 16 or more cancels the whole entry.
d_param3:
move y1,a
and #>$ff,a
move a1,a
cmp #>$b,a
jge @d_none
move a1,x1
move #>$8,b
sub a,b
jlt @d_p3_valid
cmp #>$2,b
jgt @d_p3_valid
tst b
jeq @d_p3_s0
cmp #>$1,b
jeq @d_p3_s1
jclr #23,y0,@d_p3_valid
move y0,a
lsr #14,a
jmp @d_p3_check
d_p3_s1:
jclr #22,y0,@d_p3_valid
move y0,a
lsr #7,a
jmp @d_p3_check
d_p3_s0:
jclr #21,y0,@d_p3_valid
move y0,a
d_p3_check:
and #>$70,a
move a1,a
tst a
jne @d_none
d_p3_valid:
move x1,a
add #>{SRC},a
move a1,r1
jclr #21,y0,@d_p3_v1
move x1,a
cmp #>$c,a
jge @d_p3_v1
move y0,a
and #>$7f,a
move a1,x:(r1)
d_p3_v1:
jclr #22,y0,@d_p3_v2
move x1,a
add #>$1,a
cmp #>$c,a
jge @d_p3_v2
move y0,a
lsr #7,a
and #>$7f,a
move a1,x:(r1+$1)
d_p3_v2:
jclr #23,y0,@d_none
move x1,a
add #>$2,a
cmp #>$c,a
jge @d_none
move y0,a
lsr #14,a
and #>$7f,a
move a1,x:(r1+$2)
rts

; ---------------------------------------------------------------- math helpers
; sincos: x0 = x in [0, 0.5] (Q23). Out: x1 = sin(pi x), y1 = cos(pi x), PSIN = sin(pi x) / (8 x).
; Coefficients from X:XC in reading order. Uses a, b, x0, y0, r0.
sincos:
move #>{XC},r0
mpyr x0,x0,a x:(r0)+,x1
move a,y0
move x:(r0)+,a
macr x1,y0,a x:(r0)+,b
move a,x1
macr x1,y0,b x:(r0)+,a
move b,x1
macr x1,y0,a x:(r0)+,b
move a,x1
move x1,x:>{PSIN}
mpy x1,x0,a
asl #3,a,a
rnd a
move a,x1
move b,x0
move x:(r0)+,b
macr y0,x0,b x:(r0)+,a
move b,x0
macr y0,x0,a x:(r0)+,b
move a,x0
macr y0,x0,b x:(r0)+,a
move b,x0
macr y0,x0,a
asl #3,a,a
rnd a
move a,y1
rts
; exp2h: a = t in [0, 1) (Q23). Out: a = 2^t / 2. Uses b, x1, y0, r0.
exp2h:
move a,y0
move #>{XC_EXP},r0
nop
move x:(r0)+,x1
move x:(r0)+,a
macr x1,y0,a x:(r0)+,b
move a,x1
macr x1,y0,b x:(r0)+,a
move b,x1
macr x1,y0,a x:(r0)+,b
move a,x1
macr x1,y0,b x:(r0)+,a
move b,x1
macr x1,y0,a
rts
; pow2: a = v / 32 (Q23, -32 <= v < 16). Out: a = 2^v / 2^16. Uses b, x0, x1, y0, r0.
pow2:
move a1,b
asr #18,b,b
move b1,x0
and #>$3ffff,a
lsl #5,a
move a1,a
jsr @exp2h
move #>$f,b
sub x0,b
move b1,x0
normf x0,a
rts
; knob: x0 = raw 0..127. Out: a = raw / 127 (Q23), linear: 0 at 0, 0x7FFFFF at 127.
knob:
move x0,a
lsl #16,a
move a1,x1
move #>{K_KNOB},x0
mpy x1,x0,a
asl a
rts
; fdiv: a = numerator (0 <= a < x0), x0 = denominator > 0 (Q23). Out: x1 = a / x0 (Q23, truncated).
fdiv:
andi #$fe,ccr
rep #$18
div x0,a
move a0,x1
rts

; w2: a = x0 (2 - x0). Uses a.
w2:
mpy x0,x0,a
neg a
add x0,a
add x0,a
rts
; lut: a1 = table position << 15 (0 <= position < 256), r0 = table (P). Out: a = linear
; interpolation. Uses b, x0, x1, y0, n0, r0.
lut:
move a1,b
lsr #15,b
move b1,n0
and #>$7fff,a
lsl #8,a
move a1,y0
move (r0)+n0
nop
move p:(r0)+,x0
move p:(r0),a
sub x0,a
move a,x1
mpy x1,y0,a
add x0,a
rts
; modal_base: r4 = Y block of this voice (mode records, second line, comb, coefficient ring).
modal_base:
move x:>{TMP},a
lsl #9,a
add #>$3400,a
move a1,r4
nop
rts
; coef_ptr: r4 = exciter coefficient ring (Y, 4 words).
coef_ptr:
jsr @modal_base
move #>{RING},n4
nop
move (r4)+n4
rts
; plk_ptr: r5 = exciter record of this voice.
plk_ptr:
move x:>{TMP},a
lsl #3,a
add #>{PLK},a
move a1,r5
nop
rts

; ---------------------------------------------------------------- block render
render:
; Vibrato (sources 9, 10): one sine for every voice, 0.1 Hz to 12 Hz (log), depth 0 to 1 semitone.
; VR = 2^(v) / 2 and VRI = 2^(-v) / 2 to second order, v the deviation in octaves.
move x:>{SRC+10},a
lsl #16,a
move a1,x0
move #>{LFO_K},y0
mpy y0,x0,a
add #>{LFO_B},a
jsr @pow2
move x:>{LFOPH},b
add a,b
and #>$7fffff,b
move b1,x:>{LFOPH}
move b1,a
cmp #>$400000,a
jlt @r_lfo_pos
sub #>$400000,a
r_lfo_pos:
move a1,x0
jsr @sincos
mpy y1,x1,a
move x:>{LFOPH},b
cmp #>$400000,b
jlt @r_lfo_sign
neg a
r_lfo_sign:
move a,x1
move x:>{SRC+9},a
lsl #16,a
move a1,x0
move #>{VIB_K},y0
mpy y0,x0,b
move b,y0
mpy x1,y0,a
move a,x0
mpy x0,x0,b
asr #2,b,b
add #>$400000,b
asr a
move a,x0
move b,a
add x0,a
move a,x:>{VR}
sub x0,b
move b,x:>{VRI}
; Mix, then the voices.
clr a
move #>{MIX},r0
rep #$20
move a,y:(r0)+
move a,x:>{TMP}
r_voice_next:
jsr @voice
move x:>{TMP},a
add #>$1,a
move a1,x:>{TMP}
cmp #>{VOICES},a
jlt @r_voice_next
move x:>{RR},a
add #>$1,a
and #>$3,a
move a1,x:>{RR}
jmp @output

; ---------------------------------------------------------------- one voice
; r6 voice record, r7 lane record of voice x:TMP.
voice:
move x:>{TMP},a
move a1,x0
lsl #3,a
add #>{LANES},a
move a1,r7
move x0,a
lsl #2,a
move a1,x1
lsl #2,a
add x1,a
add #>{VREC},a
move a1,r6
nop
move x:(r6+{V_ST}),a
tst a
jne @v_active
move x:(r7+{L_PEND}),a
tst a
jeq @v_done
jsr @install
jmp @v_done
v_active:
move x:(r6+{V_ST}),a
cmp #>{STATE_REL},a
jne @v_params
move x:(r6+{V_REL}),a
add #>$1,a
move a1,x:(r6+{V_REL})
cmp #>{RELEASE_FORCE},a
jlt @v_params
move #>{STATE_STOP},a
move a1,x:(r6+{V_ST})
v_params:
jsr @params
jsr @exciter
clr a
move #>{VBUF},r0
rep #$20
move a,x:(r0)+
move x:(r6+{V_MOD}),a
tst a
jne @v_strings
; Modal: coefficients on the round-robin turn (fresh in the first block), amplitudes every block.
move x:(r6+{V_FLG}),a
tst a
jne @v_modal_amp
move x:>{RR},a
move x:>{TMP},x0
cmp x0,a
jne @v_modal_amp
jsr @modal_heavy
v_modal_amp:
jsr @modal_amp
jsr @modal_render
jmp @v_mix
v_strings:
jsr @strings
v_mix:
jsr @mix
clr a
move a1,x:(r6+{V_FLG})
move x:(r6+{V_ST}),a
cmp #>{STATE_STOP},a
jne @v_done
clr a
move a1,x:(r6+{V_ST})
v_done:
rts

; ---------------------------------------------------------------- install
install:
move x:(r7+{L_GEN}),a
move a1,x:(r6+{V_GEN})
clr a
move a1,x:(r7+{L_PEND})
move a1,x:(r6+{V_REL})
move #>$1,a
move a1,x:(r6+{V_FLG})
; f0 = M 2^(e - 25) (Q23 of the sample rate), F = M / 2, FE = 13 - e.
move x:(r7+{L_M}),a
lsr a
move a1,x:(r6+{V_FM})
move a1,a
move x:(r7+{L_E}),x0
move #>$18,b
sub x0,b
move b1,x1
normf x1,a
rnd a
move a1,x:(r6+{V_F0})
move #>$d,b
sub x0,b
move b1,x:(r6+{V_FE})
; Model; exciter (auto: strike for modal, pluck for the strings).
move x:(r7+{L_BANK}),a
and #>$3,a
move a1,x:(r6+{V_MOD})
move a1,x1
move x:(r7+{L_BANK}),a
lsr #2,a
and #>$3,a
tst a
jne @in_ext_set
move x1,a
tst a
jeq @in_ext_strike
move #>$2,a
jmp @in_ext_set
in_ext_strike:
move #>$1,a
in_ext_set:
sub #>$1,a
move a1,x:(r6+{V_EXT})
; Exciter level / 4 = 2^v / 4, v = -6.644 amount (1 - velocity) + (drive - 64) / 32.
move x:(r7+{L_LAT}),a
and #>$ff,a
lsl #16,a
move a1,x0
move x:(r7+{L_VEL}),b
move #>$80,a
sub b,a
lsl #16,a
move a1,y0
mpy y0,x0,a
move a,x0
move #>{VEL_K},y0
mpy y0,x0,a
neg a
move x:>{SRC+11},b
sub #>$40,b
lsl #13,b
add b,a
add #>{14*0x40000},a
jsr @pow2
move a,x:(r6+{V_AMP})
move #>$7fffff,a
move a1,x:(r6+{V_LV})
move #>{STATE_ON},a
move a1,x:(r6+{V_ST})
jsr @params
; Exciter cutoff (Rings, internal exciter): f0 2^((c - 0.5) 8), c = b (2 - b); tone adds
; (tone - 64) / 16 octaves; the plucker runs at 8 times the cutoff. At most 0.499.
move x:>{SCR+1},x0
jsr @w2
sub #>$400000,a
asr #2,a,a
move a,b
move x:(r7+{L_LAT}),a
lsr #8,a
and #>$7f,a
sub #>$40,a
lsl #14,a
add b,a
add #>{5*0x40000},a
move x:(r6+{V_EXT}),b
tst b
jeq @in_cut
add #>{3*0x40000},a
in_cut:
jsr @pow2
move a,x0
move x:(r6+{V_F0}),y0
mpy y0,x0,a
cmp #>{F499_2048},a
jlt @in_cut_ok
move #>{F499},a
jmp @in_cut_set
in_cut_ok:
asl #11,a,a
in_cut_set:
move a,x:(r6+{V_CUT})
move x:(r6+{V_EXT}),b
tst b
jne @in_pluck
jsr @strike_init
jmp @in_model
in_pluck:
jsr @pluck_init
in_model:
move x:(r6+{V_MOD}),a
tst a
jne @in_strings
jsr @modal_base
clr a
rep #{MODES*8}
move a,y:(r4)+
jsr @modal_heavy
jmp @in_gain
in_strings:
jsr @string_install
in_gain:
; Voice make-up gain, eighth (mix() adds the voice twice into MIX, which is in Rings units / 32): tab_vgain[2 model +
; exciter], exciter 0 strike, 1 pluck. Rings' limiter pre-gain per model (modal 1.4, sympathetic 1.0, string 1.4) times
; the level match of the 0.3.3 level work.
move x:(r6+{V_MOD}),a
asl a
move x:(r6+{V_EXT}),x0
add x0,a
move a1,n0
move #>@tab_vgain,r0
nop
move (r0)+n0
nop
move p:(r0),a
move a1,x:(r6+{V_GAIN})
rts

; ---------------------------------------------------------------- live parameters
; SCR+0..3: structure, brightness, damping, position, each raw / 127; SCR+4: the level
; factor per block (1 unless released).
params:
move x:>{SRC},x0
jsr @knob
cmp #>{F9995},a
jlt @pa_s_ok
move #>{F9995},a
pa_s_ok:
move a,x:>{SCR}
move x:>{SRC+1},x0
jsr @knob
move a,x:>{SCR+1}
move x:>{SRC+2},x0
jsr @knob
move a,x:>{SCR+2}
move x:>{SRC+3},x0
jsr @knob
move a,x:>{SCR+3}
; Release: half-life 5 ms 2^(r / 11.5); r = 127 holds. k = 1 - ln2 / half-life (blocks).
move #>$7fffff,a
move x:(r6+{V_ST}),b
cmp #>{STATE_REL},b
jne @pa_rel
move x:>{SRC+4},a
cmp #>$7f,a
jeq @pa_rel_hold
lsl #16,a
move a1,x0
move #>{REL_K},y0
mpy y0,x0,a
neg a
add #>{REL_A},a
jsr @pow2
move a,x0
move #>$7fffff,a
sub x0,a
jmp @pa_rel
pa_rel_hold:
move #>$7fffff,a
pa_rel:
move a,x:>{SCR+4}
rts

; ---------------------------------------------------------------- exciters
; svf_core: TPT state-variable coefficients for effective frequency x0 and y1 = k / 2 (k = 1 / Q):
; SCR+11 a2, +12 a3, +13 2 a1 - 1, +14 2 a2 (bounded form: a1 = C^2 / D, a2 = S C / D, a3 = S^2 / D,
; D = 1 + S C k). Leaves SCR+6 S, +7 C, +8 0.5 / D, +10 k / 2.
svf_core:
move y1,x:>{SCR+10}
jsr @sincos
move x1,x:>{SCR+6}
move y1,x:>{SCR+7}
mpy y1,x1,a
move a,x0
move x:>{SCR+10},y0
mpy y0,x0,a
add #>$400000,a
move a,x0
move #>$200000,a
jsr @fdiv
move x1,x:>{SCR+8}
move x1,y0
move x:>{SCR+6},x0
move x:>{SCR+7},x1
mpy x1,x0,a
move a,x0
mpy y0,x0,a
asl a
move a,x:>{SCR+11}
asl a
move a,x:>{SCR+14}
move x:>{SCR+6},x0
mpy x0,x0,a
move a,x0
mpy y0,x0,a
asl a
move a,x:>{SCR+12}
move x:>{SCR+7},x0
mpy x0,x0,a
move a,x0
mpy y0,x0,a
asl #2,a,a
add #>$800000,a
move a,x:>{SCR+13}
rts
; lp_coefs: exciter low-pass for cutoff x0 (stmlib FREQUENCY_DIRTY tangent, through the
; effective-frequency ratio table) and y1 = k / 2, into this voice's Y coefficient ring.
; Leaves SCR+5 fc, +9 ratio and the svf_core words.
lp_coefs:
move x0,x:>{SCR+5}
move x0,a
asr a
move #>@tab_dirty,r0
jsr @lut
move a,x:>{SCR+9}
move a,y0
move x:>{SCR+5},x0
mpy y0,x0,a
move a,x0
jsr @svf_core
jsr @coef_ptr
move x:>{SCR+11},x0
move x0,y:(r4)+
move x:>{SCR+12},x0
move x0,y:(r4)+
move x:>{SCR+13},x0
move x0,y:(r4)+
move x:>{SCR+14},x0
move x0,y:(r4)+
rts
; strike_init: Rings' modal exciter, one pulse 0.25 2^(2 fc^2) / fc into the low-pass (Q 1.5). The
; state after the pulse is set in bounded form; H0 is the pulse sample. Units: Rings / 32 x level.
strike_init:
jsr @plk_ptr
move x:(r6+{V_CUT}),x0
move #>{K15},y1
jsr @lp_coefs
move x:>{SCR+5},x0
mpy x0,x0,a
asl a
jsr @exp2h
move a,x0
move x:>{PSIN},y0
mpy y0,x0,a
move a,x0
move x:>{SCR+9},y0
mpy y0,x0,a
move a,x0
move x:(r6+{V_AMP}),y0
mpy y0,x0,a
move a,x0
move x:>{SCR+8},y0
mpy y0,x0,a
move a,x0
move x:>{SCR+7},y0
mpy y0,x0,a
asl a
move a,x:(r6+{V_E1})
move x:>{SCR+6},y0
mpy y0,x0,a
move a,x:(r5+{P_H0})
asl a
move a,x:(r6+{V_E2})
move #>{EXC_STRIKE},a
move a1,x:(r6+{V_EXC})
rts
; pluck_init: Rings' Plucker trigger: a noise burst of one comb period (0.9 p + 0.05) / f0, the comb
; at that period (halved until it fits 124 words), gain (1 - p) 0.8, the low-pass at Q 1.
pluck_init:
jsr @plk_ptr
move x:(r6+{V_CUT}),x0
move #>$400000,y1
jsr @lp_coefs
clr a
move a,x:(r6+{V_E1})
move a,x:(r6+{V_E2})
move a,x:(r5+{P_DX})
move a,x:(r5+{P_DY})
move x:>{SCR+3},x0
move #>{F09},y0
mpy y0,x0,a
add #>{F005},a
asr a
move x:(r6+{V_FM}),x0
jsr @fdiv
move x1,a
move #>$3,b
move x:(r6+{V_FE}),x0
sub x0,b
move b1,x0
normf x0,a
move a,x1
move x1,a
lsr #8,a
move a1,x:(r5+{P_REM})
add #>$1f,a
lsr #5,a
add #>{EXC_TAIL},a
move a1,x:(r6+{V_EXC})
move x1,a
pi_half:
cmp #>$7a00,a
jlt @pi_half_done
asr a
jmp @pi_half
pi_half_done:
cmp #>$100,a
jge @pi_d
move #>$100,a
pi_d:
move a1,b
lsr #8,b
move b1,x:(r5+{P_DI})
and #>$ff,a
lsl #15,a
move a1,x:(r5+{P_DF})
move x:>{SCR+3},x0
move #>$7fffff,a
sub x0,a
move a,x0
move #>{F08},y0
mpy y0,x0,a
move a,x:(r5+{P_G})
jsr @modal_base
move #>{COMB},n4
nop
move (r4)+n4
move r4,x:(r5+{P_WP})
clr a
rep #{COMB_WORDS}
move a,y:(r4)+
rts
; exciter: EXC = this block's excitation in Rings units / 8, or silence when it has ended.
; T3 = 1 when the exciter sounds in this block.
exciter:
move x:(r6+{V_EXC}),a
tst a
jne @ex_on
clr a
move a,x:>{T3}
move #>{EXC},r0
rep #$20
move a,x:(r0)+
rts
ex_on:
sub #>$1,a
move a1,x:(r6+{V_EXC})
move #>$1,a
move a1,x:>{T3}
jsr @plk_ptr
move x:(r6+{V_EXT}),b
tst b
jne @ex_pluck
clr a
move #>{EXC},r0
rep #$20
move a,x:(r0)+
move #>{EXC},r0
move #>$20,b
move x:(r6+{V_FLG}),a
tst a
jeq @ex_lp
move x:(r5+{P_H0}),a
move a,x:(r0)+
move #>$1f,b
jmp @ex_lp
ex_pluck:
jsr @pluck_src
move #>{EXC},r0
move #>$20,b
ex_lp:
; Low-pass in place (bounded TPT form): v3 = in - ic2, T = a2 ic1 + a3 v3, out = ic2 + T,
; ic2' = ic2 + 2 T, ic1' = (2 a1 - 1) ic1 + 2 a2 v3.
move b1,n2
jsr @coef_ptr
move #>$3,m4
move x:(r6+{V_E1}),a
move x:(r6+{V_E2}),b
do n2,@ex_lp_end
move a,x0
move x:(r0),a y:(r4)+,y0
sub b,a
move a,x1
mpy y0,x0,a y:(r4)+,y0
mac x1,y0,a y:(r4)+,y0
add a,b
add a,b b,x:(r0)+
mpy y0,x0,a y:(r4)+,y0
mac x1,y0,a
ex_lp_end:
move #>$ffffff,m4
move a,x:(r6+{V_E1})
move b,x:(r6+{V_E2})
; String models: Rings' DC blocker on the resonator input (pole 1 - 10 / 48000).
move x:(r6+{V_MOD}),a
tst a
jeq @ex_scale
move #>{EXC},r0
move #>{DC_IN},y0
move x:(r5+{P_DX}),x1
move x:(r5+{P_DY}),a
do #$20,@ex_dc_end
move a,x0
mpy y0,x0,a x:(r0),b
add b,a
sub x1,a b,x1
move a,x:(r0)+
ex_dc_end:
move x1,x:(r5+{P_DX})
move a,x:(r5+{P_DY})
ex_scale:
move #>{EXC},r0
do #$20,@ex_scale_end
move x:(r0),a
asl #2,a,a
move a,x:(r0)+
ex_scale_end:
rts
; pluck_src: EXC = noise burst (P_REM samples left) through the feedback comb, Rings units / 32.
pluck_src:
move #>{EXC},r0
move x:(r5+{P_REM}),a
move #>$20,b
cmp b,a
jlt @ps_n
move b,a
ps_n:
move a1,n2
move x:(r5+{P_REM}),b
sub a,b
move b1,x:(r5+{P_REM})
tst a
jeq @ps_rest
move x:>{RNG},x0
move #>{LCG_A},y0
move x:(r6+{V_AMP}),y1
do n2,@ps_burst_end
mpy y0,x0,a
asr a
move a0,a
add #>{LCG_C},a
move a1,x0
mpy x0,y1,a
asr #3,a,a
move a,x:(r0)+
ps_burst_end:
move x0,x:>{RNG}
ps_rest:
move n2,b
move #>$20,a
sub b,a
jeq @ps_comb
move a1,n2
clr a
rep n2
move a,x:(r0)+
ps_comb:
; Comb: out = in + g line(d) (linear), line <- out; the write pointer moves down.
jsr @modal_base
move r4,a
add #>{COMB},a
move a1,x0
move x:(r5+{P_WP}),a
move a1,r2
sub x0,a
move x:(r5+{P_DI}),x1
add x1,a
cmp #>{COMB_WORDS},a
jlt @ps_rd
sub #>{COMB_WORDS},a
ps_rd:
add x0,a
move a1,r1
move #>{COMB_WORDS-1},m1
move #>{COMB_WORDS-1},m2
move #>$fffffe,n1
move #>{EXC},r0
move x:(r5+{P_DF}),y0
move x:(r5+{P_G}),y1
do #$20,@ps_comb_end
move y:(r1)+,a
move y:(r1)+n1,b
sub a,b
move b,x0
mac y0,x0,a
move a,x0
mpy x0,y1,a x:(r0),b
add b,a
move a,y:(r2)-
move a,x:(r0)+
ps_comb_end:
move #>$ffffff,m1
move #>$ffffff,m2
move r2,x:(r5+{P_WP})
rts

; ---------------------------------------------------------------- modal resonator
; modal_heavy: Rings Resonator::ComputeFilters for this voice. Per mode i: partial frequency
; pf = f0 (i + 1) stretch, Q = 1 + pf q, then the coupled-form coefficients: S, C of the effective
; frequency (FREQUENCY_FAST tangent), t = s / (2 Q + s) with s = 2 S C, r = 1 - 2 t,
; g = 0.125 s C (1 - t), fc = 2 S (S from pf 1/6 on: the high kernels). q = 500 10^(4 damping)
; runs as mantissa Mq and exponent Eq. Modes stop at pf 0.49 or MODES.
; Loop registers: r1 record + 3, r2 (i + 1) / 32, r3 stiffness / 64, r4 stretch / 64, r5 q_loss,
; n3 q_loss rate, n4 13 - e, n5 F, n6 Mq, n7 Eq; r0 holds s inside a mode.
modal_heavy:
jsr @mh_begin
move #>{MODES},x0
jsr @mh_loop
jmp @mh_finish
mh_begin:
move #>@tab_stiff,r0
move x:>{SCR},a
jsr @lut
move a,r3
move x:>{SCR},x0
move #>$7fffff,a
sub x0,a
move a,x0
mpy x0,x0,a
move a,x0
mpy x0,x0,a
move a,x0
mpy x0,x0,a
move a,x0
move #>{F02},y0
mpy y0,x0,a
neg a
add #>$7fffff,a
move a,y0
move x:>{SCR+1},x0
mpy x0,x0,a
move a,x0
mpy y0,x0,a
move a,x0
jsr @w2
move a,x0
move #>{F085},y0
mpy y0,x0,a
add #>{F015},a
move a,r5
move x:>{SCR},x0
jsr @w2
move a,x0
move #>{F01},y0
mpy y0,x0,a
move a,n3
move x:>{SCR+2},x0
move #>{QK},y0
mpy y0,x0,a
add #>{QB},a
move a1,b
asr #18,b,b
add #>$1,b
move b1,n7
and #>$3ffff,a
lsl #5,a
move a1,a
jsr @exp2h
move a,n6
jsr @modal_base
lua (r4+{M_FB}),r1
move #>$5,n1
move #>$20000,r4
move #>$40000,r2
move #>$40000,n2
move x:(r6+{V_FM}),n5
move x:(r6+{V_FE}),n4
clr a
move a1,x:>{HS+8}
rts
mh_loop:
do x0,@mh_end
move r2,x0
move r4,y0
mpy y0,x0,a
move a,x0
move n5,y0
mpy y0,x0,a
move n4,x0
normf x0,a
cmp #>{F049},a
nop                     ; Appendix A.3.4: no arithmetic directly before BRKcc
brkge
rnd a
move a1,x:>{T0}
move a1,x0
cmp #>$40000,a
jlt @mh_sc
move a1,b
lsr #17,b
move #>{XC_FAST},r0
move b1,n0
and #>$1ffff,a
lsl #6,a
move (r0)+n0
move a1,y1
move x:(r0)+,x1
move x:(r0),a
sub x1,a
move a,y0
mpy y1,y0,a
add x1,a
move a,y0
mpy y0,x0,a
move a,x0
mh_sc:
jsr @sincos
move x:>{T0},b
move x1,a
cmp #>{F1_6},b
jge @mh_high
asl a
jmp @mh_fc
mh_high:
move x:>{HS+8},b
add #>$1,b
move b1,x:>{HS+8}
mh_fc:
move a,y:(r1)+
move (r1)+
mpy y1,x1,a
asl a
move a,r0
move a,x0
mpy x0,y1,a
move a,y1
move r0,b
asr #2,b,b
add #>$400000,b
move n7,x0
normf x0,b
move x:>{T0},x0
move n6,y0
mpy y0,x0,a
asr a
add b,a
clb a,b
normf b1,a
move a,x0
move b1,x1
move r0,a
asr a
clb a,b
normf b1,a
asr a
move a1,a
move b1,y0
move n7,b
sub y0,b
add x1,b
andi #$fe,ccr
rep #$e
div x0,a
sub #>$a,b
move b1,x0
move a0,a
normf x0,a
asl a
neg a
add #>$7fffff,a
rnd a
move a,y:(r1)+
add #>$7fffff,a
asr a
move a,x0
mpy x0,y1,a
asr #3,a,a
move a,y:(r1)+n1
move r5,x0
move #>$7fffff,a
sub x0,a
move a,x1
move n3,y0
mpy x1,y0,a
add x0,a
move a,r5
move a,x0
move n6,y0
mpy y0,x0,a
clb a,b
normf b1,a
move a,n6
move n7,a
add b,a
; q = n6 2^n7 is held at 0 below 2^-8 (issue 159): the term (0.5 + s / 4) 2^-n7 above must stay inside the
; accumulator (below 2^8). At n7 = -9 it wrapped and gave modes with r near 0 or -1 (a tone at fs / 2 at
; structure 0). Q = 1 + f q then differs from Rings by less than 0.2 %.
move #>{Q_EMIN},x0
cmp x0,a
jge @mh_qok
move x0,a
move #>$0,n6
mh_qok:
move a1,n7
move r3,x0
move r4,a
add x0,a
move a,r4
move #>{F098},y0
move x0,a
tst a
jge @mh_pos
move #>{F093},y0
mh_pos:
mpy y0,x0,a
move a,r3
move (r2)+n2
mh_end:
rts
; modes = (i + 1) - 1 at the stop; low modes = modes - high modes
mh_finish:
move r2,a
lsr #18,a
sub #>$1,a
move x:>{HS+8},x0
move x0,x:(r6+{V_NH})
sub x0,a
move a1,x:(r6+{V_NL})
rts
; modal_amp: the vibrato on every mode frequency, then the mode amplitudes: Rings'
; CosineOscillator (approximate) at the position, with the odd minus even output sign.
modal_amp:
jsr @modal_base
move x:(r6+{V_NL}),a
move x:(r6+{V_NH}),b
add b,a
tst a
jeq @ma_done
move a1,x:>{T0}
move a1,n2
move #>$8,n4
move #>$8,n5
move r4,r5
lua (r4+{M_FB}),r4
move x:>{VR},y0
do n2,@ma_vib_end
move y:(r4)+n4,x0
mpy y0,x0,a
asl a
move a,y:(r5)+n5
ma_vib_end:
jsr @modal_base
move #>{M_AMP},n4
nop
move (r4)+n4
move #>$8,n4
move x:>{SCR+3},a
sub #>$200000,a
move #>$1,b
jge @ma_pos
neg a
jmp @ma_f
ma_pos:
cmp #>$400000,a
jle @ma_neg
sub #>$400000,a
jmp @ma_f
ma_neg:
clr b
ma_f:
move a,x0
asl a
neg a
add #>$7fffff,a
move a,y0
mpy y0,x0,a
asl #3,a,a
tst b
jne @ma_c
neg a
ma_c:
move a,y1
asr a
move a,x1
move #>$400000,x0
move x:>{T0},a
add #>$1,a
asr a
move a1,n2
do n2,@ma_end
move x0,a
add #>$400000,a
move a,y:(r4)+n4
mpy x0,y1,a
asl a
sub x1,a
move x0,x1
move a,x0
move x0,a
add #>$400000,a
neg a
move a,y:(r4)+n4
mpy x0,y1,a
asl a
sub x1,a
move x0,x1
move a,x0
ma_end:
ma_done:
rts
; modal_render: the resonator bank into VBUF. Coupled-form resonators per mode,
; u' = r u - fc v (+ g e), v' = v + fc u', out += amp u'; poles and peak gain matched to the
; Rings band-pass. Low modes first, then high modes (fc / 2, applied twice). The strike kernels
; read EXC while the exciter sounds. Record: f, u, v, fb, then the ring amp, r, g.
modal_render:
jsr @modal_base
move r4,r5
move #>$7,n5
move #>{VBUF-1},n0
move #>{EXC},n1
move x:>{T3},a
tst a
jne @mr_strike
move #>$1,m4
move x:(r6+{V_NL}),a
tst a
jeq @mr_fl_none
move a1,n2
do n2,@mr_fl_end
move y:(r5)+,y1
move y:(r5)+,x0
move y:(r5),x1
lua (r5+$3),r4
move n0,r0
move x1,b
move y:(r4)+,y0
move x:(r0),a
do #$20,@mr_fl_s
mpy y0,x0,a a,x:(r0)+ y:(r4)+,y0
mac -y1,x1,a
move a,x0
mac x0,y1,b x:(r0),a
mac y0,x0,a b,x1 y:(r4)+,y0
mr_fl_s:
move a,x:(r0)
move b,y:(r5)-
move x0,y:(r5)+n5
mr_fl_end:
mr_fl_none:
move x:(r6+{V_NH}),a
tst a
jeq @mr_fh_none
move a1,n2
do n2,@mr_fh_end
move y:(r5)+,y1
move y:(r5)+,x0
move y:(r5),x1
lua (r5+$3),r4
move n0,r0
move x1,b
move y:(r4)+,y0
move x:(r0),a
do #$20,@mr_fh_s
mpy y0,x0,a a,x:(r0)+ y:(r4)+,y0
mac -y1,x1,a
mac -y1,x1,a
move a,x0
mac x0,y1,b x:(r0),a
mac x0,y1,b
mac y0,x0,a b,x1 y:(r4)+,y0
mr_fh_s:
move a,x:(r0)
move b,y:(r5)-
move x0,y:(r5)+n5
mr_fh_end:
mr_fh_none:
jmp @mr_done
mr_strike:
move #>$2,m4
move x:(r6+{V_NL}),a
tst a
jeq @mr_sl_none
move a1,n2
do n2,@mr_sl_end
move y:(r5)+,y1
move y:(r5)+,x0
move y:(r5),x1
lua (r5+$3),r4
move n0,r0
move x1,b
move n1,r1
move y:(r4)+,y0
move x:(r0),a
do #$20,@mr_sl_s
mpy y0,x0,a a,x:(r0)+ y:(r4)+,y0
mac -y1,x1,a x:(r1)+,x1
mac x1,y0,a y:(r4)+,y0
move a,x0
mac x0,y1,b x:(r0),a
mac y0,x0,a b,x1 y:(r4)+,y0
mr_sl_s:
move a,x:(r0)
move b,y:(r5)-
move x0,y:(r5)+n5
mr_sl_end:
mr_sl_none:
move x:(r6+{V_NH}),a
tst a
jeq @mr_sh_none
move a1,n2
do n2,@mr_sh_end
move y:(r5)+,y1
move y:(r5)+,x0
move y:(r5),x1
lua (r5+$3),r4
move n0,r0
move x1,b
move n1,r1
move y:(r4)+,y0
move x:(r0),a
do #$20,@mr_sh_s
mpy y0,x0,a a,x:(r0)+ y:(r4)+,y0
mac -y1,x1,a
mac -y1,x1,a x:(r1)+,x1
mac x1,y0,a y:(r4)+,y0
move a,x0
mac x0,y1,b x:(r0),a
mac x0,y1,b
mac y0,x0,a b,x1 y:(r4)+,y0
mr_sh_s:
move a,x:(r0)
move b,y:(r5)-
move x0,y:(r5)+n5
mr_sh_end:
mr_sh_none:
mr_done:
move #>$ffffff,m4
rts

; ---------------------------------------------------------------- strings
; Rings String (string.cc) per string: Hermite read of the delay line, the FIR damping filter,
; the IIR low-pass (Q 0.5) with its delay compensation, the comb (pickup) read at the clamped
; position; out - aux into VBUF. The sympathetic model adds Rings' second string, driven by
; 0.1 (out - aux) of the first. Parameters are per block. Units: Rings / 8.
; str_rec: r5 = record of string x0 (0, 1) of this voice.
str_rec:
move x:>{TMP},a
lsl #1,a
add x0,a
move a1,x0
lsl #3,a
move a1,b
lsl #1,a
add b,a
add #>{SREC},a
cmp #>{SREC+144},a
jlt @sr_a
add #>{SREC_B-SREC-144},a       ; records 6..7 (voice 3) are in the F1 tail
sr_a:
move a1,r5
nop
rts
string_install:
; base delay / 1024 = 2^(14 - e) / F (Q23), clamped to 874 samples: the string models play no lower than 54.97 Hz (A1 in tune)
move x:(r6+{V_FE}),b
cmp #>$5,b
jle @si_e
move #>$5,b
si_e:
add #>$3,b
neg b
move b1,y1
move x:(r6+{V_FM}),x0
move #>$200000,a
jsr @fdiv
move x1,a
normf y1,a
cmp #>{D_MAX0},a
jlt @si_fold_done
move #>{D_MAX0},a
si_fold_done:
move a,x:(r6+{V_NL})
; tonic offset base (octaves / 32): 13.4792 - e - log2(1 + m / 2^23)
move x:(r6+{V_FM}),a
asl a
add #>$800000,a
asr #2,a,a
move #>@tab_log2,r0
jsr @lut
asr #5,a,a
neg a
move x:(r6+{V_FE}),b
lsl #18,b
add b,a
add #>{C_TONIC},a
move a,x:(r6+{V_LOG})
; clear the lines and the string records
jsr @modal_base
clr a
rep #{LINE2_WORDS}
move a,y:(r4)+
move x:>{TMP},b
cmp #>$3,b
jeq @si_y
lsl #10,b
add #>$5000,b
move b1,r0
move b1,x1
rep #{LINE_WORDS}
move a,x:(r0)+
jmp @si_rec
si_y:
move #>$3c00,r0
move #>$3c00,x1
rep #{LINE_WORDS}
move a,y:(r0)+
si_rec:
move #>$0,x0
jsr @str_rec
move r5,r0
clr a
rep #$30
move a,x:(r0)+
move x1,x:(r5+{S_WP})
jsr @modal_base
move r4,x:(r5+{24+S_WP})
move r4,x:(r5+{S_SWP})
rts
; str_run: per-block coefficients of string r5 from FR+24 brightness, +25 damping, +26 position,
; +27 target delay / 1024, +28 glide. Out: FR+0 D0, +1 D1 (FIR), +2..5 IIR ring, +21 read delay,
; +22 comb delay (both Q13 samples).
str_run:
move x:(r5+{S_D}),x0
move x:>{FR+27},a
sub x0,a
move a,x1
move x:>{FR+28},y0
mpy x1,y0,a
add x0,a
move a,x:(r5+{S_D})
move a,x:>{FR+29}
; damping coefficient 2^-X, X = 10 delay / rt60, rt60 = 0.07 2^(8 lf) 48000, lf = d (2 - d)
move x:>{FR+25},x0
jsr @w2
move a,x0
move #>$200000,y0
mpy y0,x0,a
neg a
add #>$400000,a
jsr @pow2
move a,x0
move x:>{FR+29},y0
mpy y0,x0,a
move a,x0
move #>{K_RT},y0
mpy y0,x0,a
neg a
add #>$400000,a
jsr @pow2
move a,x:>{FR+30}
; brightness^2; damping cutoff 2 + 4 d^2 + 2 b^2 octaves, at most 7 (/ 32)
move x:>{FR+24},x0
mpy x0,x0,a
move a,x:>{FR+31}
asr #4,a,a
move a,b
move x:>{FR+25},x0
mpy x0,x0,a
asr #3,a,a
add b,a
add #>{F2_32},a
cmp #>{F7_32},a
jlt @sr_dco
move #>{F7_32},a
sr_dco:
move a,x:>{FR+14}
; damping_f = min(2^dco / delay, 0.499)
add #>{F6_32},a
jsr @pow2
move x:>{FR+29},x0
move a,b
asl b
cmp x0,b
jge @sr_fmax
jsr @fdiv
move x1,a
cmp #>{F499},a
jlt @sr_fset
sr_fmax:
move #>{F499},a
sr_fset:
move a,x:>{FR+13}
; above damping 0.95: crossfade to infinite decay
move x:>{FR+25},a
sub #>{F095},a
jlt @sr_fir
move a,x0
move #>{K20},y0
mpy y0,x0,a
asl #5,a,a
move a,y1
move x:>{FR+30},x0
move #>$7fffff,a
sub x0,a
move a,x1
mpy y1,x1,a
add x0,a
move a,x:>{FR+30}
move x:>{FR+31},x0
move #>$7fffff,a
sub x0,a
move a,x1
mpy y1,x1,a
add x0,a
move a,x:>{FR+31}
move x:>{FR+13},x0
move #>{F4999},a
sub x0,a
move a,x1
mpy y1,x1,a
add x0,a
move a,x:>{FR+13}
move x:>{FR+14},x0
move #>{F128_12_32},a
sub x0,a
move a,x1
mpy y1,x1,a
add x0,a
move a,x:>{FR+14}
sr_fir:
move x:>{FR+31},a
asr a
add #>$400000,a
move a,x0
move x:>{FR+30},y0
mpy y0,x0,a
move a,x:>{FR+0}
move x:>{FR+31},x0
move #>$7fffff,a
sub x0,a
asr #2,a,a
move a,x0
mpy y0,x0,a
move a,x:>{FR+1}
move x:>{FR+13},x0
move #>$7fffff,y1
jsr @svf_core
move x:>{SCR+11},x0
move x0,x:>{FR+2}
move x:>{SCR+12},x0
move x0,x:>{FR+3}
move x:>{SCR+13},x0
move x0,x:>{FR+4}
move x:>{SCR+14},x0
move x0,x:>{FR+5}
; compensation 1 - atan(2^-dco) / pi (Rings lut_svf_shift)
move x:>{FR+14},x0
move #>$400000,a
sub x0,a
jsr @pow2
move a,x0
mpy x0,x0,a
move a,y0
move #>{F02},x1
mpy x1,y0,a
add #>{F_M13},a
move a,x1
mpy x1,y0,a
move a,x1
mpy x1,x0,a
add x0,a
move a,x0
move #>{INV_PI},y0
mpy y0,x0,a
neg a
add #>$7fffff,a
move a,x0
; read delay = delay comp - 1 (FIR); comb delay = delay (0.5 - 0.75 |p - 0.5|). Rings has 0.98: the comb delay
; falls to 0.01 of the period at both ends of position and out - aux nearly cancels (-20 to -30 dB under the middle
; of the range). 0.75 stops it at 0.125 of the period: the ends are within about 8 dB of the middle (issue 159).
move x:>{FR+29},y0
mpy y0,x0,a
sub #>$2000,a
move a1,x:>{FR+21}
move x:>{FR+26},a
sub #>$400000,a
abs a
move a,x0
move #>{F075},y0
mpy y0,x0,a
neg a
add #>$400000,a
move a,x0
move x:>{FR+29},y0
mpy y0,x0,a
move a1,x:>{FR+22}
rts
; str_loop: one block of string r5: line modulo FR+17, input FR+16, space FR+20 (0 x, 1 y).
; Loop registers: r1 read (t - 1), r2 comb, r3 write, r0 input, r4 VBUF; n0 D1, n5 D0, n6 a2,
; n7 a3, r6 2 a1 - 1, r7 2 a2, r5 x_, n3 x__, n4 ic1; FR+9 ic2, +11 comb frac, +12 Hermite frac.
str_loop:
move x:>{FR+17},m1
move x:>{FR+17},m2
move x:>{FR+17},m3
move x:(r5+{S_WP}),r3
move x:(r5+{S_WP}),r1
move x:(r5+{S_WP}),r2
move x:>{FR+21},a
move a1,b
lsr #13,b
sub #>$1,b
move b1,n1
and #>$1fff,a
lsl #10,a
move a1,x:>{FR+12}
move (r1)+n1
move x:>{FR+22},a
move a1,b
lsr #13,b
sub #>$1,b
move b1,n2
and #>$1fff,a
lsl #10,a
move a1,x:>{FR+11}
move (r2)+n2
move #>$fffffc,n1
move #>$fffffe,n2
move r6,x:>{FR+18}
move r7,x:>{FR+19}
move r5,x:>{FR+23}
move x:(r5+{S_I2}),x0
move x0,x:>{FR+9}
move x:(r5+{S_X2}),n3
move x:(r5+{S_I1}),n4
move x:(r5+{S_X1}),r5
move x:>{FR+1},n0
move x:>{FR+0},n5
move x:>{FR+2},n6
move x:>{FR+3},n7
move x:>{FR+4},r6
move x:>{FR+5},r7
move x:>{FR+16},r0
move #>{VBUF},r4
move x:>{FR+20},a
tst a
jne @sl_y
jsr @sloop_x
jmp @sl_after
sl_y:
jsr @sloop_y
sl_after:
move r5,x0
move x:>{FR+23},r5
move x:>{FR+18},r6
move x:>{FR+19},r7
move #>$ffffff,m1
move #>$ffffff,m2
move #>$ffffff,m3
move x0,x:(r5+{S_X1})
move n3,x:(r5+{S_X2})
move n4,x:(r5+{S_I1})
move x:>{FR+9},x0
move x0,x:(r5+{S_I2})
move r3,x:(r5+{S_WP})
rts
;#variant
sloop{V}:
do #$20,@sloop{V}_end
move x:>{FR+12},y1
move {M}:(r1)+,y0
move {M}:(r1)+,x0
move {M}:(r1)+,x1
move x1,a
sub y0,a
asr a
move a,y0
move x0,b
sub x1,b
add b,a
add a,b
move a,x1
move {M}:(r1)+n1,a
sub x0,a
asr a
add b,a
move a,b
add x1,b
move a,x1
mpy y1,x1,a
sub b,a
move a,x1
mpy y1,x1,a
add y0,a
move a,x1
mpy y1,x1,a
add x0,a
move x:(r0)+,x1
add x1,a
move a,x1
move n3,b
add x1,b
move b,x0
move n0,y0
mpy y0,x0,a
move r5,x0
move x0,n3
move x1,r5
move n5,y0
mac y0,x0,a
move x:>{FR+9},b
sub b,a
move a,x1
move n4,x0
move n6,y0
mpy y0,x0,a
move n7,y0
mac x1,y0,a
add a,b
move b,y1
move b,{M}:(r3)-
add a,b
move b,x:>{FR+9}
move r6,y0
mpy y0,x0,a
move r7,y0
mac x1,y0,a
move a,n4
move {M}:(r2)+,a
move {M}:(r2)+n2,b
sub a,b
move b,x0
move x:>{FR+11},y0
mac y0,x0,a
move a,x0
move y1,a
sub x0,a
move x:(r4),x0
add x0,a
move a,x:(r4)+
sloop{V}_end:
rts
;#end
; Dispersion (string model; Rings String::ProcessInternal<true>), words at SYM: +1 ng / 8,
; +2 noise filter, +3 dispersion noise / 8, +4 8 noise amount, +5 16 bridge curving, +6 curved
; bridge / 16, +7 all-pass on, +8 all-pass gain, +9 ac blocking, +10, +11 dc blocker, +12 read
; delay before the delay modulation (Q13).
disp_setup:
move x:(r5+{S_CB}),x0
move x0,x:>{SYM+6}
move x:(r5+{S_DN}),x0
move x0,x:>{SYM+3}
move x:(r5+{S_DCX}),x0
move x0,x:>{SYM+10}
move x:(r5+{S_DCY}),x0
move x0,x:>{SYM+11}
; dispersion = (s - 0.24) 4.166 below 0.24, (s - 0.26) 1.35135 above 0.26, else 0
move x:>{SCR},a
cmp #>{F024},a
jge @ds_mid
sub #>{F024},a
move a,x0
move #>{F4166_8},y0
mpy y0,x0,a
asl #3,a,a
jmp @ds_set
ds_mid:
cmp #>{F026},a
jle @ds_zero
sub #>{F026},a
move a,x0
move #>{F135_2},y0
mpy y0,x0,a
asl a
jmp @ds_set
ds_zero:
clr a
ds_set:
move a,x:>{SCR+5}
; bridge curving (below zero): ac blocking -d, 16 (0.01 d^2)
clr b
move b,x:>{SYM+9}
move b,x:>{SYM+5}
move b,x:>{SYM+4}
move b,x:>{SCR+6}
move b,x:>{SYM+13}
tst a
jge @ds_pos
neg a
move #>$ffffff,b
move b,x:>{SYM+13}
move a,x:>{SYM+9}
move a,x0
mpy x0,x0,a
move a,x0
move #>{F016},y0
mpy y0,x0,a
move a,x:>{SYM+5}
jmp @ds_ap
ds_pos:
; stretch point d (2 - d) 0.475; noise amount 8 (0.025 (4 (d - 0.75))^2) above 0.75
move a,x0
jsr @w2
move a,x0
move #>{F0475},y0
mpy y0,x0,a
move a,x:>{SCR+6}
move x:>{SCR+5},a
sub #>{F075},a
jle @ds_ap
move #>$1,b
move b,x:>{SYM+13}
asl #2,a,a
move a,x0
mpy x0,x0,a
move a,x0
move #>{F02},y0
mpy y0,x0,a
move a,x:>{SYM+4}
ds_ap:
; all-pass gain -0.618 d / (0.15 + |d|)
move x:>{SCR+5},a
abs a
move a,x0
add #>{F015},a
asr a
move a,y0
move #>{F0309},x1
mpy x1,x0,a
move y0,x0
jsr @fdiv
move x1,a
move x:>{SCR+5},b
tst b
jlt @ds_apg
neg a
ds_apg:
move a,x:>{SYM+8}
; noise filter 2^(4 (b - 1)), noise gain 1 / (8 (0.2 + nf))
move x:>{FR+24},x0
move #>{F4_32},y0
mpy y0,x0,a
add #>{F12_32},a
jsr @pow2
move a,x:>{SYM+2}
add #>{F02},a
asr a
move a,x0
move #>{F00625},a
jsr @fdiv
move x1,x:>{SYM+1}
; all-pass delay = read delay x stretch point; on when it and the rest are 4 samples or more
move x:>{FR+21},x0
move x0,x:>{SYM+12}
move x0,x:>{SYM+14}
clr a
move a,x:>{SYM+7}
move a,x:>{SCR+8}
move x:>{SCR+6},y0
mpy y0,x0,a
move a1,x:>{SCR+7}
move x0,b
sub a,b
cmp #>$8000,b
jlt @ds_done
move x:>{SCR+7},a
cmp #>$8000,a
jlt @ds_done
lsr #13,a
cmp #>{AP_MAX},a
jle @ds_api
move #>{AP_MAX},a
ds_api:
move a1,x:>{SCR+8}
lsl #13,a
move a1,x0
move #>$1,b
move b1,x:>{SYM+7}
move x:>{FR+21},a
sub x0,a
move a1,x:>{SYM+12}
; Pitch (issue 159): the all-pass (-g + z^-D) / (1 - g z^-D) delays the fundamental by D + P atan(x) / pi,
; x = g sin t / (1 - g cos t), t = 2 pi D / P, P the period. Rings subtracts D only, so its string model plays
; sharp (+2.3 semitones at structure 0.5). The main delay gets P atan(|x|) / pi back (g < 0, x < 0).
move x0,a
move x:>{FR+29},x0
jsr @fdiv
move x1,x0
jsr @sincos
mpy y1,x1,a
asl a
move x1,y0
move a,x0
mpy y0,y0,b
asl b
neg b
add #>$7fffff,b
move b,y1
move x:>{SYM+8},y0
mpy -y0,x0,a
asr a
mpy y1,y0,b
asr b
neg b
add #>$400000,b
move b,x0
jsr @fdiv
move x1,x0
mpy x0,x0,a
move a,y0
move #>{AT5},x1
move #>{AT3},a
mac x1,y0,a
move a,x1
move #>{AT1},a
mac x1,y0,a
move a,y0
mpy y0,x0,a
move a,x0
move x:>{FR+29},y0
mpy y0,x0,a
move x:>{SYM+12},x0
add x0,a
move a1,x:>{SYM+12}
ds_done:
rts
; str_dloop: str_loop with the dispersion read: r5 / r6 the stretch line write / read (Y, modulo),
; r7 x_, FR+6 2 a1 - 1, FR+7 2 a2; the read pointer is set per sample.
str_dloop:
move x:>{FR+17},m1
move x:>{FR+17},m2
move x:>{FR+17},m3
move x:(r5+{S_WP}),r3
move x:(r5+{S_WP}),r2
move x:>{FR+22},a
move a1,b
lsr #13,b
sub #>$1,b
move b1,n2
and #>$1fff,a
lsl #10,a
move a1,x:>{FR+11}
move (r2)+n2
move #>$fffffe,n2
move r6,x:>{FR+18}
move r7,x:>{FR+19}
move r5,x:>{FR+23}
move x:(r5+{S_I2}),x0
move x0,x:>{FR+9}
move x:(r5+{S_X2}),n3
move x:(r5+{S_I1}),n4
move x:(r5+{S_X1}),r7
move x:(r5+{S_SWP}),r6
move x:>{SCR+8},n6
move x:(r5+{S_SWP}),r5
; modulo only now: (r5 + d) record reads follow M5 too
move #>{LINE2_WORDS-1},m5
move #>{LINE2_WORDS-1},m6
move (r6)+n6
move x:>{FR+1},n0
move x:>{FR+0},n5
move x:>{FR+2},n6
move x:>{FR+3},n7
move x:>{FR+4},x0
move x0,x:>{FR+6}
move x:>{FR+5},x0
move x0,x:>{FR+7}
move x:>{FR+16},r0
move #>{VBUF},r4
move x:>{FR+20},a
tst a
jne @dl_y
jsr @dloop_x
jmp @dl_after
dl_y:
jsr @dloop_y
dl_after:
move r7,x0
move r5,x1
move x:>{FR+23},r5
move x:>{FR+18},r6
move x:>{FR+19},r7
move #>$ffffff,m1
move #>$ffffff,m2
move #>$ffffff,m3
move #>$ffffff,m5
move #>$ffffff,m6
move x0,x:(r5+{S_X1})
move x1,x:(r5+{S_SWP})
move n3,x:(r5+{S_X2})
move n4,x:(r5+{S_I1})
move x:>{FR+9},x0
move x0,x:(r5+{S_I2})
move r3,x:(r5+{S_WP})
move x:>{SYM+6},x0
move x0,x:(r5+{S_CB})
move x:>{SYM+3},x0
move x0,x:(r5+{S_DN})
move x:>{SYM+10},x0
move x0,x:(r5+{S_DCX})
move x:>{SYM+11},x0
move x0,x:(r5+{S_DCY})
rts
;#variant
dloop{V}:
do #$20,@dloop{V}_end
; SYM+13: 0 a fixed read delay, 1 the dispersion noise (dispersion above 0.75), -1 the curved
; bridge (dispersion below 0); the two never overlap
move x:>{SYM+13},b
tst b
jeq @dl{V}_plain
jlt @dl{V}_bridge
move x:>{RNG},x0
move #>{LCG_A},y0
mpy y0,x0,a
asr a
move a0,a
add #>{LCG_C},a
move a1,x:>{RNG}
move a1,x0
move x:>{SYM+1},y0
mpy y0,x0,a
move x:>{SYM+3},x0
sub x0,a
move a,x1
move x:>{SYM+2},y0
mpy x1,y0,a
add x0,a
move a,x:>{SYM+3}
move a,x0
move x:>{SYM+4},y0
mpy y0,x0,a
jmp @dl{V}_fm
dl{V}_bridge:
move x:>{SYM+6},x0
move x:>{SYM+5},y0
mpy -y0,x0,a
dl{V}_fm:
; Rings: delay x (1 + fm) over the whole delay (all-pass included); the all-pass length is fixed
; per block, so the change lands on the main read, clamped to 2..874 samples (the line is 878)
move a,x0
move x:>{SYM+14},y0
mpy y0,x0,a
move x:>{SYM+12},y0
add y0,a
move #>{D_MAX0_SAMPLES<<13},b
cmp b,a
tgt b,a
move #>{2<<13},b
cmp b,a
tlt b,a
jmp @dl{V}_read
dl{V}_plain:
move x:>{SYM+12},a
dl{V}_read:
move a1,b
lsr #13,b
sub #>$1,b
move r3,r1
move b1,n1
and #>$1fff,a
lsl #10,a
move a1,y1
move (r1)+n1
move {M}:(r1)+,y0
move {M}:(r1)+,x0
move {M}:(r1)+,x1
move x1,a
sub y0,a
asr a
move a,y0
move x0,b
sub x1,b
add b,a
add a,b
move a,x1
move {M}:(r1),a
sub x0,a
asr a
add b,a
move a,b
add x1,b
move a,x1
mpy y1,x1,a
sub b,a
move a,x1
mpy y1,x1,a
add y0,a
move a,x1
mpy y1,x1,a
add x0,a
move x:>{SYM+7},b
tst b
jeq @dl{V}_ap
move a,x0
move y:(r6)-,y0
move x:>{SYM+8},x1
mpy x1,y0,b
add x0,b
move b,y:(r5)-
move b,x0
move y0,a
mac -x1,x0,a
dl{V}_ap:
move x:>{SYM+13},b
tst b
jge @dl{V}_in
move a,x0
move x:>{SYM+11},y0
move #>{DC_STR},x1
mpy x1,y0,b
add x0,b
move x:>{SYM+10},y0
sub y0,b
move x0,x:>{SYM+10}
move b,x:>{SYM+11}
sub x0,b
move b,y0
move x:>{SYM+9},x1
mac x1,y0,a
move a,b
abs b
sub #>{F_CB},b
jgt @dl{V}_cb
clr b
jmp @dl{V}_cbs
dl{V}_cb:
tst a
jgt @dl{V}_cbs
move b,x0
asr b
add x0,b
neg b
dl{V}_cbs:
move b,x:>{SYM+6}
dl{V}_in:
move x:(r0)+,x1
add x1,a
move a,x1
move n3,b
add x1,b
move b,x0
move n0,y0
mpy y0,x0,a
move r7,x0
move x0,n3
move x1,r7
move n5,y0
mac y0,x0,a
move x:>{FR+9},b
sub b,a
move a,x1
move n4,x0
move n6,y0
mpy y0,x0,a
move n7,y0
mac x1,y0,a
add a,b
move b,y1
move b,{M}:(r3)-
add a,b
move b,x:>{FR+9}
move x:>{FR+6},y0
mpy y0,x0,a
move x:>{FR+7},y0
mac x1,y0,a
move a,n4
move {M}:(r2)+,a
move {M}:(r2)+n2,b
sub a,b
move b,x0
move x:>{FR+11},y0
mac y0,x0,a
move a,x0
move y1,a
sub x0,a
move x:(r4),x0
add x0,a
move a,x:(r4)+
dloop{V}_end:
rts
;#end
; strings: string 0 (EXC), and for the sympathetic model string 1 (SYM).
strings:
move #>$0,x0
jsr @str_rec
move x:>{SCR+1},x0
move x0,x:>{FR+24}
move x:>{SCR+2},x0
move x0,x:>{FR+25}
move x:>{SCR+3},x0
move x0,x:>{FR+26}
move #>$7fffff,x0
move x0,x:>{FR+28}
move x:(r6+{V_NL}),x0
move x:>{VRI},y0
mpy y0,x0,a
asl a
cmp #>{D_MAX0},a
jlt @st_t0
move #>{D_MAX0},a
st_t0:
move a,x:>{FR+27}
move x:(r6+{V_FLG}),b
tst b
jeq @st_g0
move a,x:(r5+{S_D})
st_g0:
move #>{EXC},x0
move x0,x:>{FR+16}
move #>{LINE_WORDS-1},x0
move x0,x:>{FR+17}
move #>$0,x0
move x:>{TMP},a
cmp #>$3,a
jne @st_sp0
move #>$1,x0
st_sp0:
move x0,x:>{FR+20}
jsr @str_run
move x:(r6+{V_MOD}),a
cmp #>$2,a
jne @st_plain0
jsr @disp_setup
jsr @str_dloop
rts
st_plain0:
jsr @str_loop
move x:(r6+{V_MOD}),a
cmp #>$1,a
jne @st_done
; SYM = 0.1 (out - aux) of string 0 (Rings: 0.2 / two strings)
move #>{VBUF},r0
move #>{SYM},r1
move #>{F01},y0
do #$20,@st_sym
move x:(r0)+,x0
mpy y0,x0,a
move a,x:(r1)+
st_sym:
move #>$1,x0
jsr @str_rec
; brightness b (2 - b) twice; glide 2^(3 (b' - 1))
move x:>{SCR+1},x0
jsr @w2
move a,x0
jsr @w2
move a,x:>{FR+24}
move a,x0
move #>{F3_32},y0
mpy y0,x0,a
add #>{F13_32},a
jsr @pow2
move a,x:>{FR+28}
; damping 0.7 + 0.27 d, then + (0.95 - damping) / 2 (string index 1 / 2)
move x:>{SCR+2},x0
move #>{F0135},y0
mpy y0,x0,a
add #>{F0825},a
move a,x:>{FR+25}
; position p + lfo (0.5 - |0.5 - p|) 0.9; lfo = cos^2 (pi phase), Rings' per-string LFO rates
move #>@tab_lfo,r0
move x:>{TMP},n0
nop
move (r0)+n0
nop
move p:(r0),x0
move x:(r5+{S_PH}),a
add x0,a
and #>$7fffff,a
move a1,x:(r5+{S_PH})
cmp #>$400000,a
jle @st_lfo
neg a
add #>$7fffff,a
st_lfo:
move a1,x0
jsr @sincos
move y1,y0
mpy y0,y0,a
move a,x1
move x:>{SCR+3},a
sub #>$400000,a
abs a
neg a
add #>$400000,a
move a,x0
move #>{F09},y0
mpy y0,x0,a
move a,x0
mpy x1,x0,a
move x:>{SCR+3},x0
add x0,a
move a,x:>{FR+26}
; target delay D0 2^-off, folded below 380 samples, with the vibrato; at least 4 samples
jsr @symp_off
jsr @pow2
move a,x0
move x:(r6+{V_NL}),y0
mpy y0,x0,a
asl #7,a,a
st_f1:
cmp #>{D_MAX1},a
jlt @st_f1_ok
asr a
jmp @st_f1
st_f1_ok:
move a,x0
move x:>{VRI},y0
mpy y0,x0,a
asl a
cmp #>{D_MAX1},a
jlt @st_f1_v
move #>{D_MAX1},a
st_f1_v:
cmp #>{D_MIN},a
jge @st_f1_m
move #>{D_MIN},a
st_f1_m:
move a,x:>{FR+27}
move x:(r6+{V_FLG}),b
tst b
jeq @st_g1
move a,x:(r5+{S_D})
st_g1:
move #>{SYM},x0
move x0,x:>{FR+16}
move #>{LINE2_WORDS-1},x0
move x0,x:>{FR+17}
move #>$1,x0
move x0,x:>{FR+20}
jsr @str_run
jsr @str_loop
st_done:
rts
; symp_off: a = (9 - off) / 32, off the second string's interval in octaves (Rings
; ComputeSympatheticStringsNotes, two strings): tonic, -12, -7.02, 0, 7.02, 12, 19.02, 24, 24
; semitones, indexed by structure x 7 with Squash on the fraction.
symp_off:
move x:>{SCR},x0
move #>{F7_8},y0
mpy y0,x0,a
move a1,b
lsr #20,b
move b1,n0
and #>$fffff,a
lsl #3,a
move a1,a
cmp #>$400000,a
jge @so_hi
asl a
move a,x0
mpy x0,x0,a
move a,x0
mpy x0,x0,a
move a,x0
mpy x0,x0,a
move a,x0
mpy x0,x0,a
asr a
jmp @so_sq
so_hi:
neg a
add #>$7fffff,a
asl a
move a,x0
mpy x0,x0,a
move a,x0
mpy x0,x0,a
move a,x0
mpy x0,x0,a
move a,x0
mpy x0,x0,a
asr a
neg a
add #>$7fffff,a
so_sq:
move a,y1
move #>@tab_symp,r0
nop
move (r0)+n0
nop
move p:(r0)+,x0
move p:(r0),a
move n0,b
tst b
jne @so_n
; index 0: the tonic, MIDI 12 + 60 x drone / 127
move x:>{SRC+7},b
lsl #16,b
move b1,x0
move #>{K_DR},y0
mpy y0,x0,b
move x:(r6+{V_LOG}),x0
add x0,b
move b1,x0
so_n:
sub x0,a
move a,x1
mpy y1,x1,a
add x0,a
neg a
add #>{F9_32},a
cmp #>{F1599_32},a
jlt @so_done
move #>{F1599_32},a
so_done:
rts

; ---------------------------------------------------------------- mix
; MIX += VBUF x level x pre-gain (twice the eighth gain word; MIX is in Rings units / 32, two bits of headroom over the released / 8). The level ramps over the block to its target: held unchanged,
; released x k per block, stopping 0.
mix:
move x:(r6+{V_LV}),x0
move x:(r6+{V_ST}),b
move x0,a
cmp #>{STATE_REL},b
jne @mx_stop
move x:>{SCR+4},y0
mpy y0,x0,a
jmp @mx_set
mx_stop:
cmp #>{STATE_STOP},b
jne @mx_set
clr a
mx_set:
move a,x:(r6+{V_LV})
sub x0,a
move x:(r6+{V_GAIN}),y0
move a,x1
mpy x1,y0,a
asr #5,a,a
move a,y1
mpy y0,x0,b
move #>{VBUF},r0
move #>{MIX},r1
do #$20,@mx_end
add y1,b x:(r0)+,x0
move b,x1
move y:(r1),a
mac x1,x0,a
mac x1,x0,a
move a,y:(r1)+
mx_end:
rts

; ---------------------------------------------------------------- output
; Rings Limiter: peak follower (0.05 up, 0.00002 down per sample, here per block), gain 1 / peak
; above 1, soft limit of 0.8 x; MIX is in Rings units / 32 (headroom for the voice make-up gain). Then the output scale.
output:
move #>{MIX},r0
clr b
move y:(r0)+,a
do #$1f,@o_peak_end
maxm a,b y:(r0)+,a
o_peak_end:
maxm a,b
abs b
move x:>{LIMPK},x0
move b,a
sub x0,a
move a,x1
move #>{LIM_UP},y0
jgt @o_up
move #>{LIM_DOWN},y0
o_up:
mpy x1,y0,a
add x0,a
move a,x:>{LIMPK}
; GG = 0.4 gain, gain = (1/32) / peak above 1/32; w = 16 GG MIX = z / 4, z = 0.8 gain x (Rings units)
move #>{GG1},x1
cmp #>{LIM_THRESHOLD},a
jle @o_gain
move a,x0
move #>{LIM_THRESHOLD},a
jsr @fdiv
move #>{GG1},y0
mpy x1,y0,a
move a,x1
o_gain:
move x:>{LIMG},x0
move x1,x:>{LIMG}
move x1,a
sub x0,a
asr #5,a,a
move a,y1
move x0,b
move #>{MIX},r0
do #$20,@o_ramp_end
add y1,b y:(r0),x0
move b,x1
mpy x1,x0,a
asl #4,a,a
move a,y:(r0)+
o_ramp_end:
; SoftLimit(z) = z (27 + z^2) / (27 + 9 z^2) with w = z / 4: N = w (27 + 16 w^2) / 128,
; D = (27 + 144 w^2) / 512, y = N / D; |z| >= 3 gives 1 (SoftClip).
move x:>{OUTBASE},r1
move #>{MIX},r0
do #$20,@o_sl_end
move y:(r0)+,a
move a1,x:>{T0}
abs a
cmp #>$600000,a
jlt @o_sl_rat
move #>$7fffff,x1
jmp @o_sl_sign
o_sl_rat:
move a,x0
mpy x0,x0,a
move a,x1
asr #3,a,a
add #>{C27_128},a
move a,y0
mpy y0,x0,a
move #>{C144_512},y0
mpy x1,y0,b
add #>{C27_512},b
move b,x0
move a1,a
andi #$fe,ccr
rep #$18
div x0,a
move a0,x1
o_sl_sign:
move #>{OUT_GAIN},y0
mpy x1,y0,a
move x:>{T0},b
tst b
jge @o_sl_pos
neg a
o_sl_pos:
move a,y:(r1)+
o_sl_end:
jmp @shim_return

