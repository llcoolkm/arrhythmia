; SPDX-License-Identifier: MIT
; Copyright (c) 2026 km
; FM 2.0: own-source FM engine body for engine ABI 3.0, ported from the FM 1.0.0
; instrument (tools/dspvoice207live, read-only oracle). The builder places the
; engine vector at P:2180, the zero pair at P:2182/2183 and this code at the
; generated block target; tables follow as generated symbols.
; Work package 1: relocation, multiply spelling, shim-owned call boundary and output.
; Work package 2: ready header ABI 0x000300 with words 4..15 (D3, D7), FM state moved to
; X:4E7C..4E7E, ABI 3 commands (D4), raw sources 0..11 in X:5B00..5B0B (D5) and
; min(4, d) entries per normal block (D6).
; Work package 5 (USB staging fit): removed the saturating diagnostic counters X:522C..522E
; (written, never read), the uncalled d_cancel_pending, the bank constants 0x3000..0x3300
; (pending +5 copied to voice +8, never read), the unreachable filter_map_bypass, four jumps
; to the next instruction, two redundant compares and three repeated loads. Arithmetic,
; tables, cosine weights and output are unchanged.
; Work package 6 (release tail): the stage-5 release pass runs by phase with E in registers and
; the entry-rate rotation from a count-indexed table (see release_render); every later modifier
; set is gone: m1..m7 are set linear at block entry and nothing sets them otherwise (the m4 $ff
; before the voice loop was never used for addressing), and six zero displacements use (Rn).
; Output words and the multiply words are unchanged.
; Multiply lines carry "; mul <reference file>:<line>" site tags.

; Block target. The first instruction captures the shim output base (D2c).
fm2_block:
move r0,x:>$4e7f
; Entry modifiers m1..m7 are undefined (interface-proposal 8.3.1); the reference relied on
; linear stock values (the dispatcher indexes r1 before setting m1). Establish them here.
move #>$ffffff,m1
move #>$ffffff,m2
move #>$ffffff,m3
move #>$ffffff,m4
move #>$ffffff,m5
move #>$ffffff,m6
move #>$ffffff,m7
; Ready check (engines-dev.md, Initialization): MAGIC, VERSION 0x000300 and READY.
move x:>$4e90,a
cmp #>$c0a10d,a
jne @init_tables
move x:>$4e91,a
cmp #>$300,a
jne @init_tables
move x:>$4e92,a
cmp #>$524459,a
jne @init_tables
; Normal block: TICK first, then the epoch, the fault or min(K, d) entries.
jsr @queue_poll
jmp @block_render
init_tables:
; 1. READY = 0. 2. INIT_COUNT + 1. 3. X:4D00..4D4F = 0.
clr a
move a1,x:>$4e92
move x:>$4e93,a
add #>$1,a
move a1,x:>$4e93
move #>$ffffff,m0
move #>$4d00,r1
clr a
do #>$50,>@init_queue_end
move a1,x:(r1)+
init_queue_end:
; WP6e: AD, sustain and release are adjacent in P (tables.py) and in X:5000..51FF, one copy;
; the P read sits at LA-3 (A.3.1: no MOVEM at LA-2/LA-1).
move #>@fm2_tbl_ad,r0
move #>$5000,r1
do #>$200,>@init_release_end
move p:(r0)+,x0
nop
nop
move x0,x:(r1)+
init_release_end:
move #>@fm2_tbl_sine,r0
move #>$3400,r1
do #>$101,>@cf_quarter_0
move p:(r0)+,x0
nop
nop
move x0,y:(r1)+
cf_quarter_0:
move #>@fm2_tbl_sine_ff,r0
do #>$100,>@cf_quarter_1
move p:(r0)-,x0
nop
nop
move x0,y:(r1)+
cf_quarter_1:
move #>@fm2_tbl_sine_1,r0
do #>$100,>@cf_quarter_2
move p:(r0)+,a
nop
neg a
move a1,y:(r1)+
cf_quarter_2:
move #>@fm2_tbl_sine_ff,r0
do #>$100,>@cf_quarter_3
move p:(r0)-,a
nop
neg a
move a1,y:(r1)+
cf_quarter_3:
move #>@fm2_tbl_tone,r0
init_saw_end:
move #>$5500,r1
do #>$100,>@tone_init_mapping_end
move p:(r0)+,x0
nop
nop
move x0,x:(r1)+
tone_init_mapping_end:
move #>@fm2_tbl_depth,r0
move #>$5700,r1
do #>$80,>@tone_init_depth_end
move p:(r0)+,x0
nop
nop
move x0,x:(r1)+
tone_init_depth_end:
; 4. Every voice and every value to the defaults of the engine; the entry-rate table (WP6).
jsr @engine_reset
jsr @rel_table
; 5. Ready header words 4..15: CORE, lanes 4 and K 4 (bits 3..0, 12..8), optional and reserved words 0.
move #>$1,a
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
; An initialization block consumes no entry, even with READY now valid: TICK only.
; The reset voices render silence below.
move x:>$4d07,a
add #>$1,a
move a1,x:>$4d07
block_render:
jsr @d_handoff
jsr @filter_prepare
jsr @fm_block_begin
; WP6b: the entry-rate table is rebuilt in the block whose SR arithmetic modes differ from the
; modes it was built under (X:59A0).
; No release pass is shared across blocks (sharing count key 0xFFFFFF; m1 is linear).
move m1,x:>$5a24
move x:>$59a0,b
move sr,x0
eor x0,b
and #>$326c00,b
jsne @rel_table
move x:>$4e7f,r0
move #>$ffffff,m0
nop
    move r0,r2
    clr a
    do #<$20,>@v_clear_end
    move a,y:(r0)+
v_clear_end:
    move #>$4e00,r1
    move #<$10,n1
    do #<$4,>@v_done
    move r2,r0
    move x:(r1+$7),a
    tst a
    jeq @v_idle
    cmp #<$1,a
    jeq @v_attack
    cmp #<$2,a
    jeq @v_decay
    cmp #<$5,a
    jeq @rel_voice
    cmp #<$4,a
    jeq @v_sustain
    clr a
    move a,x:(r1+$a)
    jmp @v_envelope_done
v_sustain:
    move x:(r1+$d),a
    move #>$4,x0
    move x0,x:(r1+$a)
    jmp @v_envelope_done
v_attack:
    move x:(r1+$4),a
    move x:(r1+$b),x0
    add x0,a
    cmp #>$7fffff,a
    jlt @v_attack_continue
    move #>$7fffff,a
    move #>$2,x0
    move x0,x:(r1+$a)
    jmp @v_envelope_done
v_attack_continue:
    move #>$1,x0
    move x0,x:(r1+$a)
    jmp @v_envelope_done
v_decay:
    move x:(r1+$4),x0
    move x:(r1+$c),y0
    mpyr y0,x0,a ; mul instrument.asm:609
    move x:(r1+$d),b
    tst b
    jne @v_decay_target
    cmp #>$400,a
    jge @v_decay_target
    clr a
    move a,x:(r1+$a)
    jmp @v_envelope_done
v_decay_target:
    cmp b,a
    jgt @v_decay_continue
    move b1,a
    move #>$4,x0
    move x0,x:(r1+$a)
    jmp @v_envelope_done
v_decay_continue:
    move #>$2,x0
    move x0,x:(r1+$a)
v_envelope_done:
    move a,x:(r1+$4)
    move a1,x0
    move x:(r1+$6),y0
    mpyr y0,x0,a ; mul instrument.asm:632
    move a,x:(r1+$9)
    move x:(r1+$5),b
    move b1,r7
    sub b,a
    asr #5,a,a
    move a1,n7
    jsr @release_render
    move #>$3f00,r3
    nop
    do #<$20,>@instrument_sample_end
    move y:(r3)+,y0
    move r7,y1
    move (r7)+n7
    mpyr y1,y0,a ; mul instrument.asm:648
    move y:(r0),y0
    add y0,a
    move a,y:(r0)+
instrument_sample_end:
v_finished:
    move x:(r1+$9),a
    move a,x:(r1+$5)
    move x:(r1+$a),a
    move a,x:(r1+$7)
    tst a
    jne @v_voice_done
    clr a
    move a,x:(r1+$4)
    move a,x:(r1+$5)
    jmp @v_voice_done
v_idle:
    nop
v_voice_done:
    move (r1)+n1
v_poly_last:
    nop
v_done:
    nop
    move r2,r0
    jsr @filter_process
    ; The forced-cut flag moved out of the ready header to X:4E7C (D3).
    move x:>$4e7c,a
    tst a
    jeq @restore
    ; Forced cut ramps the final filtered mix, then erases its residual state.
    ; Per-voice KILL deliberately does not reset a shared post-sum filter.
    move x:>$4e7f,r0
    move #>$ffffff,m0
    move #>$7c0000,r3
    move #>$fc0000,n3
    nop
    do #<$20,>@instrument_cut_end
    move r3,y1
    move (r3)+n3
    move y:(r0),y0
    mpyr y1,y0,a ; mul instrument.asm:693
    move a,y:(r0)+
instrument_cut_end:
    clr a
    move a1,x:>$4e7c
    jsr @filter_reset
restore:
jsr @track8_output_scale
; Every block path ends here: the shim return vector P:2004.
jmp @shim_return

; Common mono output gain over this block's 32 output words (pointer only).
; gain-plus6-01: x 2 x 0.631 = 1.262 (+6.02 dB, owner's ruling 2026-11-13). 1.262 is not a Q23 word, so the
; product keeps 0x50C336 and doubles the rounded result: every output word is exactly twice the WP6e word.
; Largest WP6e output word 0x2B1456 (0.336558) -> 0x5628AC (0.673116): no limiting.
track8_output_scale:
move x:>$4e7f,r0
move #>$ffffff,m0
move #>$50c336,x0
nop
do #<$20,>@track8_output_scale_end
move y:(r0),y0
mpyr y0,x0,a ; mul instrument.asm:378
asl a
move a,y:(r0)+
track8_output_scale_end:
rts

; Reference helpers before the cosine weights (instrument.asm:5..330).
candidate_alpha_begin:
move x:>$5218,a
move a1,x:>$5229
rts
candidate_mix_begin:
move x:>$5218,a
move x:>$5229,b
sub b,a
tst a
jge @candidate_positive_step
add #>$1f,a
candidate_positive_step:
asr #5,a,a
move a1,x:>$522a
move x:>$5218,a
move x:>$5229,b
add b,a
rts
candidate_alpha_step:
move x:>$5229,a
move x:>$522a,b
add b,a
move a1,x:>$5229
move a1,y0
rts
candidate_mix_end:
move x:>$5218,a
move a1,x:>$5229
tst a
jne @candidate_mix_end_done
move a1,x:>$5200
move a1,x:>$5201
move a1,x:>$5202
move a1,x:>$5203
candidate_mix_end_done:
rts
candidate_state_guard:
move #>$400000,b
asl b
cmp b,a
jlt @candidate_state_lower
move #>$7fffff,a
move #>$ffffff,a0
rts
candidate_state_lower:
neg b
cmp b,a
jge @candidate_state_done
move #>$800000,a
move #>$0,a0
candidate_state_done:
rts
candidate_wet_limit:
asl #5,a,a
tst a
jge @candidate_positive
neg a
move #>$1,b
move b1,x:>$522b
jmp @candidate_abs_ready
candidate_positive:
clr b
move b1,x:>$522b
candidate_abs_ready:
cmp #>$400000,a
jle @candidate_signed
move #>$600000,b
asl b
cmp b,a
jgt @candidate_second_knee
sub #>$400000,a
asr #2,a,a
add #>$400000,a
jmp @candidate_signed
candidate_second_knee:
sub b,a
asr #4,a,a
add #>$600000,a
cmp #>$7c0000,a
jle @candidate_signed
move #>$7c0000,a
candidate_signed:
move x:>$522b,b
tst b
jeq @candidate_limit_done
neg a
candidate_limit_done:
rnd a
rts

; Stage 5 (release), work packages 6b and 6c. One FM rendering call, then the E48 steps of the whole
; phase with E in x1:y1 (weights Ehi to X:5A60..5A7F and Elo to Y:3F22..3F41, each one word
; behind from X:5A5F and Y:3F21), then the weights times the samples times G0 straight into the
; output (the reference applies the weight to the render buffer, then the instrument loop the
; gain; the render buffer is scratch). E never increases (release_proof.py), so a crossing below
; 0x400 shows in the last weight, the weights 0x7FFFFF are a prefix, and the crossing sample j is
; found by one bisection step and a scan; E_j comes from the buffers, and at the entry rate the
; rate of sample j is one product again (no rerun of the pass). Voices with equal inputs in one
; block share the computation (WP6c, below). The reference "move a,b; move a0,b0" and
; "move x1,b; move y1,b0; sub a,b" are "asr #24,a,b" and "neg a; add x,a" with S1:S0 = 00 and
; SA = 0 (README limits).
; Reached from the voice dispatch with stage 5; ends at v_finished. The envelope_done work is
; dead for stage 5 (rel_voice writes voice +4, +9 and +A itself and mixes with the gain G0 and
; no ramp).
rel_voice:
jsr @fm_render_voice
; Seven words per voice: Ehi, Elo, G0, C, S, count, E0. Indices 0..3.
move r1,a
sub #>$4e00,a
lsr #4,a
move a1,x0
asl #3,a,a
sub x0,a
add #>$5a00,a
move a1,r5
move x:(r1+$e),a
move a1,x:>$5a1e
move a1,x0
move x:(r5),x1
move x:(r5+$1),y1
move #>$5a5f,r4
move #>$3f21,r0
move x:(r5+$5),b
; Voices released together share one computation (WP6c). The key is the count and R of the last
; release voice computed in this block (X:5A24, X:5A25; count 0xFFFFFF from the block start) and
; its start E, which its pass or terminal fill left in X:5A5F, Y:3F21. Equal inputs give equal
; steps, crossing and fill, so a voice with the same key copies Ehi, Elo and the count from the
; record of that voice (X:5A26) and mixes the same weights X:5A60.. over the same length
; (X:5A27); X:5A1F and X:5A20 already hold the values it would write.
move x:>$5a24,a
cmp b,a
jne @rel_key
move x:>$5a25,a
cmp x0,a
jne @rel_key
move x:(r4),a
cmp x1,a
jne @rel_key
move y:(r0),a
cmp y1,a
jeq @rel_share
rel_key:
move b1,x:>$5a24
move x0,x:>$5a25
move r5,x:>$5a26
cmp #>$120,b
jge @rel_not_entry
; Entry rate (count < 0x120, the whole block): rate = R * (MAX - C_count) / 2, the operand from
; the table X:5880 + count, built under the current SR modes; R in Y:3F20.
move x0,y:>$3f20
move #>$3f20,r3
move b1,a
add #<$20,a
move a1,x:(r5+$5)
move #>$5880,a
add b,a
move a1,r6
move #<$1,n6
move #<$20,n5
; Entry-rate E48 steps: x1:y1 = E, r6 = X:5880 + count, r3 = Y:3F20 (R); ends with E in x1:y1
; and the last rate in y0.
rel_entry_pass:
do n5,>@rel_entry_end
move x:(r6)+,x0 y:(r3),y0
mpyr y0,x0,a ; mul instrument.asm:152
tfr y1,a a1,y0
eor #>$800000,a
move a1,x0
mpysu x0,y0,a ; mul instrument.asm:180
add y0,a x1,x0
asr #24,a,b
mpysu x0,y0,a ; mul instrument.asm:187
add b,a y1,x0
asr #5,a,a
neg a x1,x:(r4)+
add x,a y1,y:(r0)+
move a1,x1
move a0,y1
rel_entry_end:
move x1,x:(r4)+
move y1,y:(r0)+
move x1,a
cmp #>$400,a
jlt @rel_cross
move y0,x:>$5a20
jmp @rel_pass_store
rel_not_entry:
jgt @rel_tail
move x:>$5a1e,y0
move #<$0,n6
move y1,a
do #<$20,>@rel_full_end
eor #>$800000,a
move a1,x0
mpysu x0,y0,a ; mul instrument.asm:180
add y0,a x1,x0
asr #24,a,b
mpysu x0,y0,a ; mul instrument.asm:187
add b,a y1,x0
asr #5,a,a
neg a x1,x:(r4)+
add x,a y1,y:(r0)+
move a0,y1
tfr y1,a a1,x1
rel_full_end:
move x1,x:(r4)+
move y1,y:(r0)+
move x1,a
cmp #>$400,a
jlt @rel_cross
rel_pass_store:
move x1,x:(r5)
move y1,x:(r5+$1)
move x1,x:>$5a1f
move #<$20,n5
rel_mix:
; Output += G0 * (w * sample) for the first n5 samples (the terminal fill leaves the rest at
; weight 0, which leaves the output word as it is); a weight 0x7FFFFF keeps the sample (the
; prefix of u samples, only in a whole block: no crossing follows it within 32 steps).
move n5,x:>$5a27
move #>$5a60,r4
move x:(r5+$2),y1
move #>$3f00,r3
move r2,r0
move x:(r4),a
cmp #>$7fffff,a
jeq @rel_mix_unity
rel_mix_weighted:
do n5,>@rel_mix_end
move x:(r4)+,x0 y:(r3)+,y0
mpyr y0,x0,a ; mul instrument.asm:231
move a,y0
mpyr y1,y0,a ; mul instrument.asm:648
move y:(r0),y0
add y0,a
move a,y:(r0)+
rel_mix_end:
rel_post:
move x:>$5a1f,y0
move x:(r5+$5),a
cmp #>$140,a
jgt @release_complete
move #>$5,a
move a,x:(r1+$a)
move x:(r5+$2),x0
mpyr y0,x0,a ; mul instrument.asm:246
move a,x:(r1+$9)
move x:(r5+$6),x0
mpyr y0,x0,a ; mul instrument.asm:249
move a,x:(r1+$4)
jmp @v_finished
release_complete:
clr a
move a,x:(r1+$a)
move a,x:(r1+$9)
move a,x:(r1+$4)
jmp @v_finished
rel_share:
move x:>$5a26,r6
move x:>$5a27,n5
move x:(r6),x0
move x0,x:(r5)
move x:(r6+$1),x0
move x0,x:(r5+$1)
move x:(r6+$5),x0
move x0,x:(r5+$5)
jmp @rel_mix
rel_mix_unity:
; The weights 0x7FFFFF (one or two, in the first entry block) mix the sample with the gain only.
clr b
rel_mix_unity_next:
move (r4)+
move y:(r3)+,y0
mpyr y1,y0,a ; mul instrument.asm:648
move y:(r0),y0
add y0,a
move a,y:(r0)+
add #<$1,b
cmp #<$20,b
jeq @rel_post
move x:(r4),a
cmp #>$7fffff,a
jeq @rel_mix_unity_next
move n5,a
sub b,a
move a1,n5
jmp @rel_mix_weighted
rel_cross:
; j = the number of leading weights >= 0x400 (a prefix; the last weight is below): one bisection
; step on weight 15, then the scan stops at the first weight below 0x400; r4 = X:5A60 + j.
move #>$5a60,r4
move #>$400,x0
lua (r4+$10),r6
move x:(r4+$f),a
cmp x0,a
tge a,b r6,r4
nop
; WP6d: the scan is a branch loop, not DO with BRKcc: silicon returned with SP/SC changed after the
; BRKcc at LA-1 behind a compare (Family Manual A.3.1 and A.3.4; image 7387). The last weight is below
; 0x400 on this path, so the loop ends within the block; A and r4 end as before.
rel_scan:
move x:(r4)+,a
cmp x0,a
jge @rel_scan
move (r4)-
move r4,a
sub #>$5a60,a
move a1,n5
; E_j = (X:5A60 + j, Y:3F22 + j), stored by both loops.
move x:(r4),x1
add #>$3f22,a
move a1,r3
move x1,x:(r5)
move y:(r3),y1
move y1,x:(r5+$1)
move n6,b
tst b
jeq @rel_cross_set
; Entry rate: X:5A20 = the rate of sample j, R * the operand X:5880 + (count - 32) + j (the
; count is already advanced), the same product as in the pass.
move x:(r5+$5),a
add #>$5860,a
move n5,x0
add x0,a
move a1,r6
move y:>$3f20,y0
move x:(r6),x0
; Not reachable through the ABI (release_proof.py, fact 4); release_tail.py drives it.
rel_entry_cross_rate:
mpyr y0,x0,a ; mul instrument.asm:152
move a1,x:>$5a20
rel_cross_set:
move n5,x0
move r4,r6
move #>$121,a
move a1,x:(r5+$5)
move #>$20,a
sub x0,a
move a1,n5
jmp @rel_fill
rel_tail:
; The start E of the key (the fill keeps Ehi and Elo).
move x1,x:(r4)
move y1,y:(r0)
move #>$5a60,r6
move #<$20,n5
rel_fill:
; Terminal (count 0x121..0x140): the cosine weight times the frozen Ehi, count + 1, for
; min(n5, 0x141 - count) samples; the remaining weights are 0 and the mix skips them.
move x:(r5),x0
move x:(r5+$5),b
move b1,a
sub #>$121,a
add #>@release_cosine_weights,a
move a1,r4
move #>$141,a
sub b,a
move n5,x1
cmp x1,a
tgt x1,a
tst a
jle @rel_fill_zero
add a,b
move b1,x:(r5+$5)
move a1,n6
do n6,>@rel_fill_end
move p:(r4)+,y0
; WP6e: the NOP keeps the P read at LA-3 (A.3.1: no MOVEM at LA-2/LA-1).
nop
mpyr y0,x0,a ; mul instrument.asm:216
move a1,x:(r6)+
rel_fill_end:
move a1,x:>$5a1f
rel_fill_zero:
; Length L = the weights written; X:5A1F = the last weight of the block (0 when L < 32).
move r6,a
sub #>$5a60,a
move a1,n5
cmp #<$20,a
jeq @rel_mix
clr b
move b1,x:>$5a1f
tst a
jne @rel_mix
; No weight (count above 0x140, not reachable through the ABI): no mix, and the key is cleared.
move m1,x:>$5a24
jmp @rel_post


; Entry-rate table: X:5880 + k = ((MAX - C_k) >> 1).a1 for k = 0..287, C_k and S_k the rotation
; from (MAX, 0) by floor(Q*cos(pi/288)), floor(Q*sin(pi/288)) with the reference instructions;
; X:59A0 = the SR arithmetic modes (RM, SM, SA, DM, SC, S1:S0) it was built under.
rel_table:
move sr,a
and #>$326c00,a
move a1,x:>$59a0
move #>$5880,r4
move #>$7fffff,x0
move #<$0,x1
move #>$7ffe0c,y0
move #>$1656f,y1
do #>$120,>@rel_table_end
move #>$7fffff,a
move x0,b
sub b,a
asr a
move a1,x:(r4)+
mpysu x0,y0,a ; mul instrument.asm:158
macsu -x1,y1,a ; mul instrument.asm:159
rnd a
mpy x1,y0,b ; mul instrument.asm:162
mac x0,y1,b ; mul instrument.asm:163
rnd b
move a,x0
move b,x1
rel_table_end:
rts

release_capture:
; Called only at the existing accepted stage store. Stale generations and RELEASE during KILL are already excluded.
cmp #>$5,a
jne @release_capture_store
move x:(r0+$7),a
cmp #>$5,a
jeq @release_capture_store
move r4,x:>$5a1c
move r0,a
sub #>$4e00,a
lsr #4,a
move a1,x0
asl #3,a,a
sub x0,a
add #>$5a00,a
move a1,r4
move #>$7fffff,a
move a,x:(r4)
clr a
move a,x:(r4+$1)
move a,x:(r4+$5)
move x:(r0+$5),a
move a,x:(r4+$2)
move x:(r0+$4),a
move a,x:(r4+$6)
move x:>$5a1c,r4
release_capture_store:
move x1,a
move a,x:(r0+$7)
rts

release_render:
jsr @fm_render_voice
release_other_terminal:
; Shared terminal shaping follows the single FM rendering call (stages other than 5).
move x:(r1+$7),a
cmp #>$3,a
jeq @release_short_terminal
cmp #>$2,a
jne @release_done
move x:(r1+$a),a
tst a
jne @release_done
move x:(r1+$d),a
tst a
jne @release_done
release_short_terminal:
move #>$0,n7
move #>$3f00,r3
move #>@release_cosine_weights,r4
nop
do #>$20,>@release_short_end
move p:(r4)+,y0
move y0,a
cmp #>$7fffff,a
; WP6e: the unity weight 0x7FFFFF is out of line and comes back to LA, so the branch starts at LA-4
; and no jump sits in the loop end (A.3.1); the sample load follows the branch on both paths.
jeq @release_short_unity
move y:(r3),x0
mpyr y0,x0,a ; mul instrument.asm:321
release_short_store:
move a,y:(r3)+
release_short_end:
nop
release_done:
rts
release_short_unity:
move y:(r3),x0
move x0,a
jmp @release_short_store
; release_cosine_weights is a generated table symbol (builder).

; Queue, dispatcher, synthesis and filter (instrument.asm:739..2397).
; Every voice and every value to the defaults (initialization, epoch reset and queue fault).
; FM 1.0.0 kept the filter block, the tone scratch, the key-scale scratch and the voice render
; buffer across an epoch; the port clears them so that the state after a reset does not depend
; on history. The FM state moved out of the ready header to X:4E7C..4E7E (D3).
engine_reset:
move #>$ffffff,m0
move #>$4e00,r0
clr a
do #>$76,>@reset_state_end
move a1,x:(r0)+
reset_state_end:
move #>$ffffff,b
move b1,x:>$4e7d
move b1,x:>$4e7e
move a1,x:>$4e7c
jsr @fm_reset_all
move #>$5200,r0
clr a
do #>$2f,>@reset_filter_end
move a1,x:(r0)+
reset_filter_end:
move #>$5600,r0
do #>$d,>@reset_tone_scratch_end
move a1,x:(r0)+
reset_tone_scratch_end:
move #>$5804,r0
do #>$4,>@reset_scale_scratch_end
move a1,x:(r0)+
reset_scale_scratch_end:
move #>$3f00,r0
do #>$42,>@reset_render_buffer_end
move a1,y:(r0)+
reset_render_buffer_end:
; Envelope latches: attack 0, decay 64, sustain 64, release 0 (FM 1.0.0 reset values).
move #>$88889,a
move a1,x:>$4e80
move #>$7fb4b6,a
move a1,x:>$4e81
move #>$408102,a
move a1,x:>$4e82
move #>$16fa5e,a
move a1,x:>$4e83
; Raw source values X:5B00..5B0B (sources 0..11), the defaults that give the reset state above:
; feedback 0, A 0, D 64, S 64, R 0, depth 0, cutoff 127, resonance 0, sound 0, mod A 0, D 64, floor 127.
; The service count and the group mask (X:5B0C, 5B0D) are cleared with them.
move #>$5b00,r0
clr a
do #>$e,>@reset_sources_end
move a1,x:(r0)+
reset_sources_end:
move #>$40,a
move a1,x:>$5b02
move a1,x:>$5b03
move a1,x:>$5b0a
move #>$7f,a
move a1,x:>$5b06
move a1,x:>$5b0b
rts

; Engine ABI 3 classifier (engines-dev.md, Commands). Every unknown, reserved, retired (0xA06..0xA0B,
; 0xA4..0xA7) or out-of-range command, NOP and HELLO are consumed with no effect and never FAULT.
; Queue registers: y1 = word0, y0 = word1.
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
rts
; ONSET: word0 0xA80000 | lane << 16 | m bits 22..7; word1 m bits 6..0 << 17 | e << 12 |
; velocity << 5 | generation, bit 4 zero. e <= 23, velocity 1..127, lane < 4.
d_onset:
jset #4,y0,>@d_fallback
move y0,a
lsr #12,a
and #>$1f,a
move a1,a
cmp #>$18,a
jge @d_fallback
move y0,a
lsr #5,a
and #>$7f,a
move a1,a
tst a
jeq @d_fallback
move y1,a
lsr #16,a
and #>$7,a
move a1,a
cmp #>$4,a
jge @d_fallback
move #>$1,b
jmp @d_select
; KILL and RELEASE: word0 0xA01000 / 0xA02000 | lane << 9 (bits 8..0 zero, checked by the
; classifier); word1 generation in bits 3..0, bits 23..4 zero; lane < 4.
d_release:
move #>$5,b
jmp @d_off_validate
d_kill:
move #>$3,b
d_off_validate:
move y0,a
and #>$fffff0,a
move a1,a
tst a
jne @d_fallback
move y1,a
lsr #9,a
and #>$7,a
move a1,a
cmp #>$4,a
jge @d_fallback
d_select:
move r1,x:>$4e71
move a1,x0
lsl #3,a
add x0,a
add x0,a
add #>$4e40,a
move a1,r1
move x0,a
lsl #4,a
add #>$4e00,a
move a1,r0
move m0,x:>$4e74
move #>$ffffff,m0
move b1,a
cmp #>$1,a
jne @d_off_selected
move y0,a
and #>$f,a
move a1,x1
move x:(r1),a
add #>$1,a
and #>$f,a
move a1,a
cmp x1,a
jne @d_restore_fallback
move x1,x:(r1)
; M = 1 << 23 | m: word0 bits 15..0 are m bits 22..7, word1 bits 23..17 are m bits 6..0.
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
move a1,x1
move y0,a
lsr #12,a
and #>$1f,a
move a1,x0
clr a
move x1,a0
move x0,b
tst b
jeq @d_unshifted
rep x0
asl a
d_unshifted:
move a1,x:(r1+$2)
move a0,x:(r1+$3)
move y0,a
lsr #5,a
and #>$7f,a
move a1,a
lsl #16,a
move a1,y0
move #>$100000,x0
mpyr y0,x0,a ; mul instrument.asm:921
move a,x:(r1+$4)
move x:>$4e80,a
move a,x:(r1+$6)
move x:>$4e81,a
move a,x:(r1+$7)
move x:>$4e82,a
move a,x:(r1+$8)
move x:>$4e83,a
move a,x:(r1+$9)
move #>$1,a
move a,x:(r1+$1)
jsr @me_snapshot_pending
jsr @cf_snapshot_fm
move x:(r0+$7),a
tst a
jeq @d_onset_idle
move #>$3,a
move a,x:(r0+$7)
jmp @d_restore_accept
d_onset_idle:
jsr @d_install
jmp @d_restore_accept
d_off_selected:
move y0,a
and #>$f,a
move a1,x1
move x:(r1),a
cmp x1,a
jne @d_off_check_active
clr a
move a,x:(r1+$1)
d_off_check_active:
move x:(r0+$f),a
cmp x1,a
jne @d_restore_accept
move x:(r0+$7),a
tst a
jeq @d_restore_accept
move b1,x1
cmp #>$5,b
jne @d_off_store_stage
cmp #<$3,a
jeq @d_restore_accept
d_off_store_stage:
move x1,a
jsr @release_capture
jmp @d_restore_accept
; ALL OFF: word0 0xA03000 exactly (classifier), word1 0. Stops every note quickly, cancels every
; pending ONSET and sets every generation to 0. Source values, the live feedback included, stay:
; only an epoch or an initialization resets values (FM 1.0.0 also reset the live feedback here).
d_alloff:
move y0,a
tst a
jne @d_fallback
move #>$1,a
move a1,x:>$4e7c
move r1,x:>$4e71
move n1,x:>$4e72
move m0,x:>$4e74
move m1,x:>$4e75
move #>$ffffff,m0
move #>$4e00,r0
move #>$4e40,r1
move #<$10,n0
move #<$a,n1
do #<$4,>@d_all_end
move x:(r0+$7),a
tst a
jeq @d_all_idle
move #>$3,a
move a,x:(r0+$7)
d_all_idle:
clr a
move a,x:(r1)
move a,x:(r1+$1)
move (r0)+n0
move (r1)+n1
d_all_end:
nop
move x:>$4e75,m1
move x:>$4e72,n1
d_restore_accept:
move x:>$4e71,r1
move x:>$4e74,m0
rts
d_restore_fallback:
move x:>$4e71,r1
move x:>$4e74,m0
d_fallback:
rts
d_handoff:
move n0,x:>$4e70
move m0,x:>$4e74
move m1,x:>$4e75
move #>$ffffff,m0
move #>$4e00,r0
move #>$4e40,r1
move #<$10,n0
move #<$a,n1
do #<$4,>@d_handoff_end
move x:(r1+$1),a
tst a
jeq @d_handoff_next
move x:(r0+$7),a
tst a
jne @d_handoff_next
jsr @d_install
; WP6e: keeps the two-word JSR off LA-3 (A.3.1); only the install path runs it.
nop
d_handoff_next:
move (r0)+n0
move (r1)+n1
d_handoff_end:
nop
move x:>$4e75,m1
move x:>$4e74,m0
move x:>$4e70,n0
rts
d_install:
clr a
move a,x:(r0)
move a,x:(r0+$1)
move a,x:(r0+$4)
move a,x:(r0+$5)
move a,x:(r1+$1)
move x:(r1+$2),a
move a,x:(r0+$2)
move x:(r1+$3),a
move a,x:(r0+$3)
move x:(r1+$4),a
move a,x:(r0+$6)
move x:(r1+$6),a
move a,x:(r0+$b)
move x:(r1+$7),a
move a,x:(r0+$c)
move x:(r1+$8),a
move a,x:(r0+$d)
move x:(r1+$9),a
move a,x:(r0+$e)
move x:(r1),a
move a,x:(r0+$f)
move #>$1,a
move a,x:(r0+$7)
jsr @fm_note_start
rts
; PARAM: word0 0xA10000 | id << 8, bits 7..0 zero (classifier); word1 the value. The engine
; uses sources 0..11 (wanted 0xFFF): 7-bit values 0..127, the sound (8) a full slot 0..31 that is
; never masked. Any other id or value has no effect as a whole.
d_param:
move y1,a
lsr #8,a
and #>$ff,a
move a1,a
cmp #>$c,a
jge @d_fallback
move a1,x1
move #>$ffff80,b
cmp #>$8,a
jne @d_param_mask
move #>$ffffe0,b
d_param_mask:
move b1,x0
move y0,a
and x0,a
move a1,a
tst a
jne @d_fallback
clr a
move a1,x:>$5b0d
move y0,x0
move x1,a
jsr @src_store
jmp @src_apply
; PARAM3: word0 0xA20000 | id, id 0..10, bits 15..8 zero (classifier); word1 v0 | v1 << 7 |
; v2 << 14, presence bits 21..23. Sources id, id + 1, id + 2. Validation comes before any effect:
; a present sound slot (source 8) must be 0..31, else the whole entry has no effect. Then every
; present value of a source 0..11 is stored and the affected groups are applied together; a value
; for a source the engine does not use (12) has no effect.
d_param3:
move y1,a
and #>$ff,a
move a1,a
cmp #>$b,a
jge @d_fallback
move a1,x1
move #>$8,b
sub a,b
jlt @d_param3_valid
cmp #>$2,b
jgt @d_param3_valid
tst b
jeq @d_param3_sound0
cmp #>$1,b
jeq @d_param3_sound1
jclr #23,y0,>@d_param3_valid
move y0,a
lsr #14,a
jmp @d_param3_sound_check
d_param3_sound1:
jclr #22,y0,>@d_param3_valid
move y0,a
lsr #7,a
jmp @d_param3_sound_check
d_param3_sound0:
jclr #21,y0,>@d_param3_valid
move y0,a
d_param3_sound_check:
and #>$60,a
move a1,a
tst a
jne @d_fallback
d_param3_valid:
clr a
move a1,x:>$5b0d
jclr #21,y0,>@d_param3_v1
move y0,a
and #>$7f,a
move a1,x0
move x1,a
jsr @src_store
d_param3_v1:
jclr #22,y0,>@d_param3_v2
move y0,a
lsr #7,a
and #>$7f,a
move a1,x0
move x1,a
add #>$1,a
jsr @src_store
d_param3_v2:
jclr #23,y0,>@src_apply
move y0,a
lsr #14,a
and #>$7f,a
move a1,x0
move x1,a
add #>$2,a
jsr @src_store
jmp @src_apply
; Store raw value x0 of source a (0..11 only) at X:5B00 + a and mark its group in X:5B0D.
; Groups: 1 feedback (0), 2 attack/decay (1, 2), 4 sustain/release (3, 4), 8 tone (5..7),
; 16 sound (8), 32 modulator (9..11). Keeps x1, y0 and y1.
src_store:
cmp #>$c,a
jge @src_store_done
move a1,b
add #>$5b00,a
move a1,r4
nop
move x0,x:(r4)
move b1,a
move #>$1,x0
tst a
jeq @src_store_mark
move #>$2,x0
cmp #>$3,a
jlt @src_store_mark
move #>$4,x0
cmp #>$5,a
jlt @src_store_mark
move #>$8,x0
cmp #>$8,a
jlt @src_store_mark
move #>$10,x0
jeq @src_store_mark
move #>$20,x0
src_store_mark:
move x:>$5b0d,a
or x0,a
move a1,x:>$5b0d
src_store_done:
rts
; Apply every marked group once, in a fixed order, from the raw values. Bounded: no command
; loops over a table. Entered by a jump from the handler, so its RTS returns to the queue loop.
src_apply:
move x:>$5b0d,x0
jclr #0,x0,>@src_apply_ad
jsr @apply_fb
src_apply_ad:
move x:>$5b0d,x0
jclr #1,x0,>@src_apply_sr
jsr @apply_env_ad
src_apply_sr:
move x:>$5b0d,x0
jclr #2,x0,>@src_apply_tone
jsr @apply_env_sr
src_apply_tone:
move x:>$5b0d,x0
jclr #3,x0,>@src_apply_sound
jsr @apply_tone
src_apply_sound:
move x:>$5b0d,x0
jclr #4,x0,>@src_apply_mod
jsr @apply_sound
src_apply_mod:
move x:>$5b0d,x0
jclr #5,x0,>@src_apply_done
jsr @apply_mod
src_apply_done:
rts
; Sources 1, 2 (latched at ONSET): attack and decay through the AD table (FM 1.0.0 ENV AD).
apply_env_ad:
move x:>$5b01,a
add #>$5000,a
move a1,r4
nop
move x:(r4),a
move a1,x:>$4e80
move x:>$5b02,a
add #>$5080,a
move a1,r4
nop
move x:(r4),a
move a1,x:>$4e81
rts
; Sources 3, 4 (latched at ONSET): sustain and release (FM 1.0.0 ENV SR).
apply_env_sr:
move x:>$5b03,a
add #>$5100,a
move a1,r4
nop
move x:(r4),a
move a1,x:>$4e82
move x:>$5b04,a
add #>$5180,a
move a1,r4
nop
move x:(r4),a
move a1,x:>$4e83
rts
; Source 8 (latched at ONSET): the full slot 0..31, family = slot & 15, algorithm = slot >> 4
; (0 serial4, 1 dual_stack); the latched word keeps the FM 1.0.0 layout, feedback field 0.
apply_sound:
move x:>$5b08,a
move a1,x0
and #>$f,a
lsl #2,a
move a1,x1
move x0,a
lsr #4,a
or x1,a
move a1,x:>$5808
rts
; Sources 9..11 (latched at ONSET): modulator attack, decay and floor (FM 1.0.0 MOD_AD).
apply_mod:
move x:>$5b09,a
add #>$5000,a
move a1,r4
nop
move x:(r4),a
move a1,x:>$5800
move x:>$5b0a,a
add #>$5080,a
move a1,r4
nop
move x:(r4),a
move a1,x:>$5801
move x:>$5b0b,a
add #>$5100,a
move a1,r4
nop
move x:(r4),a
move a1,x:>$5802
rts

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
    ; d = (PROD - CONS) mod 2^24, read once; PROD is not read again in this block.
    move x:>$4d02,a
    move x:>$4d03,b
    sub b,a
    and #>$ffffff,a
    move a1,x1
    tst a
    jeq @queue_done
    ; Unsigned 24-bit distance: high bits set means >31, never a negative gap.
    move x1,a
    and #>$ffffe0,a
    tst a
    jne @queue_fault
    move x1,a
    and #>$1f,a
    cmp #>$10,a
    jgt @queue_fault
    ; Consume exactly min(K, d) entries, K = 4 (D6). The count survives the
    ; dispatcher in X:5B0C; each entry is checked before its command words are read.
    cmp #>$4,a
    jle @queue_count_ready
    move #>$4,a
queue_count_ready:
    move a1,x:>$5b0c
queue_next:
    move x:>$5b0c,a
    tst a
    jeq @queue_done
    sub #>$1,a
    move a1,x:>$5b0c
    move x:>$4d03,a
    and #>$f,a
    lsl #2,a
    add #>$4d10,a
    move a1,r0
    move #>$ffffff,m0
    nop
    ; Publication order is epoch, word0, word1, commit, then PROD. Read the commit
    ; and the epoch before either command word, and decode only after both checks.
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
    ; CONS and CONSUMED after each consumed entry, unknown commands included.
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
    ; Reset, then CONS = PROD, FAULT = 0 and ACK = REQ last. No entry after the reset.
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
    ; Entries consumed earlier in this block stay counted.
    jsr @engine_reset
    move #>$1,a
    move a1,x:>$4d04
    move x:>$4d06,a
    add #>$1,a
    move a1,x:>$4d06
    rts

fm_reset_all:
jsr @live_reset
move #>$5400,r5
clr a
do #>$80,>@fm_reset_voices_done
move a1,x:(r5)+
fm_reset_voices_done:
move #>$5300,r5
do #>$28,>@fm_reset_globals_done
move a1,x:(r5)+
fm_reset_globals_done:
move #>$88889,a
move a1,x:>$5800
move #>$7fb4b6,a
move a1,x:>$5801
move #>$7fffff,a
move a1,x:>$5802
move #>$5810,r4
clr a
do #>$10,>@me_reset_pending_done
move a1,x:(r4)+
me_reset_pending_done:
move #>$5820,r4
clr a
do #>$4,>@cf_reset_pending_done
move a1,x:(r4)+
cf_reset_pending_done:
move a1,x:>$5808
move #>$5a00,r4
nop
do #>$80,>@release_reset_done
move a1,x:(r4)+
release_reset_done:
; FM 3.0.x block-pass scratch (depth ramp table, operator buffers): zero at every reset, so that the state after an
; epoch does not depend on history; written before it is read within one voice render.
move #>$5aa0,r4
clr a
do #<$20,>@ramp_reset_done
move a1,x:(r4)+
ramp_reset_done:
move #>$3d00,r4
do #>$120,>@opbuf_reset_done
move a1,y:(r4)+
opbuf_reset_done:
move #>$5480,r4
do #>$80,>@oprec_reset_done
move a1,x:(r4)+
oprec_reset_done:
move #>$5780,r4
do #<$4,>@fbpre_reset_done
move a1,x:(r4)+
fbpre_reset_done:
move #>$5790,r4
do #<$20,>@lfo_reset_done
move a1,x:(r4)+
lfo_reset_done:
rts
fm_note_start:
jsr @cf_load_pending_fm
move r0,a
sub #>$4e00,a
lsr #4,a
move a1,x0
asl #5,a,a
add #>$5400,a
move a1,r5
move r5,r3
clr a
do #>$20,>@fm_note_clear_done
move a1,x:(r5)+
fm_note_clear_done:
move r3,r5
jsr @preset_apply
fm_increments_ready:
clr b
move x:(r5+$8),x1
move x:(r5+$9),x0
sub x,b
move b1,x:(r5)
move b0,x:(r5+$1)
clr b
move x:(r5+$a),x1
move x:(r5+$b),x0
sub x,b
move b1,x:(r5+$2)
move b0,x:(r5+$3)
clr b
move x:(r5+$c),x1
move x:(r5+$d),x0
sub x,b
move b1,x:(r5+$4)
move b0,x:(r5+$5)
clr b
move x:(r5+$e),x1
move x:(r5+$f),x0
sub x,b
move b1,x:(r5+$6)
move b0,x:(r5+$7)
move x:>$5303,x0
move #>$10204,y0
mpysu x0,y0,a ; mul instrument.asm:1304
asl #23,a,a
move a1,x:(r5+$17)
; FM 3.0.x: the preset feedback stays in X:5780 + v and is added to the live amount of the voice by the render.
move r5,a
sub #>$5400,a
lsr #5,a
add #>$5780,a
move a1,r4
nop
move x:(r5+$17),a
move a1,x:(r4)
clr a
move a1,x:(r5+$17)
jsr @live_init
jsr @ks_note_cap
jsr @ks_velocity
jsr @me_note_start
rts
fm_block_begin:
move x:>$5301,a
move a1,x:>$5305
move x:>$5300,b
sub a,b
asr #5,b,b
move b1,x:>$5304
move x:>$5300,a
move a1,x:>$5301
rts
fm_render_voice:
move r1,a
sub #>$4e00,a
lsr #4,a
move a1,x0
asl #5,a,a
add #>$5400,a
move a1,r5
move #>$3f00,r3
jsr @ks_prepare_voice_depth
jsr @me_prepare
jsr @lfo_block
move x:>$5315,a
and #>$2,a
tst a
jeq @fm_lfo_depth_done
move x:>$5312,x0
move x:>$5306,y0
move y0,x:>$531a
mpyr y0,x0,a ; mul instrument.asm:609
move a1,x:>$5306
move x:>$5307,y0
move y0,x:>$531b
mpyr y0,x0,a ; mul instrument.asm:609
move a1,x:>$5307
fm_lfo_depth_done:
; Depth ramp table X:5AA0..5ABF: entry n is the ramp word of sample n (the add chain of X:5306).
move x:>$5306,a
move x:>$5307,x0
move #>$5aa0,r6
do #<$20,>@fm_ramp_done
add x0,a a1,x:(r6)+
fm_ramp_done:
move a1,x:>$5306
; Operator envelopes (record X:5480 + 32 v + 8 k: E, S, A, D, floor, R, E before, spare) and the four level tables
; Y:3D80 + 32 k: level L k times the envelope, ramped over the block from the value before it to the value now.
move r7,n4
move r5,a
add #>$80,a
move a1,r6
move r5,a
add #>$10,a
move a1,r4
move #>$3d80,r3
move #<$8,n6
do #<$4,>@fm_envloop_done
move x:(r6+$1),a
tst a
jeq @fm_env_unity
move x:(r6),b
move b1,x:(r6+$6)
move x:(r1+$7),a
cmp #>$5,a
jne @fm_env_run
move #>$5,a
move a1,x:(r6+$1)
fm_env_run:
move x:(r6+$1),a
cmp #>$1,a
jeq @fm_env_attack
cmp #>$2,a
jeq @fm_env_decay
cmp #>$5,a
jeq @fm_env_release
jmp @fm_env_level
fm_env_attack:
move x:(r6+$2),x0
add x0,b
cmp #>$7fffff,b
jlt @fm_env_level
move #>$7fffff,b
move #>$2,a
move a1,x:(r6+$1)
jmp @fm_env_level
fm_env_decay:
move x:(r6+$3),x0
move b1,y0
mpyr y0,x0,a ; mul instrument.asm:609
move x:(r6+$4),b
cmp b,a
jgt @fm_env_decay_keep
move b1,a
move #>$4,x0
move x0,x:(r6+$1)
fm_env_decay_keep:
move a1,b
jmp @fm_env_level
fm_env_release:
move x:(r6+$5),x0
move b1,y0
mpyr y0,x0,a ; mul instrument.asm:609
move a1,b
fm_env_level:
move b1,x:(r6)
move x:(r4),x0
move b1,y0
mpyr y0,x0,a ; mul instrument.asm:609
move x:(r6+$6),y0
mpyr y0,x0,b ; mul instrument.asm:1477
sub b,a
asr #5,a,a
move a1,x1
jmp @fm_env_table
fm_env_unity:
move x:(r4),b
move #>$0,x1
fm_env_table:
do #<$20,>@fm_envtab_done
add x1,b b1,y:(r3)+
fm_envtab_done:
move (r6)+n6
move (r4)+
fm_envloop_done:
; Phase words of the four operators for the 32 samples: Y:3D02 (op3), Y:3D40 (op2), Y:3D60 (op1), Y:3F00 (op0).
move x:>$5315,a
and #>$1,a
tst a
jsne @lfo_pitch_apply
move x:(r5+$6),b1
move x:(r5+$7),b0
move x:(r5+$e),x1
move x:(r5+$f),x0
add x,b
move #>$3d02,r3
do #<$20,>@fm_gen_3_done
add x,b b1,y:(r3)+
fm_gen_3_done:
sub x,b
move b1,x:(r5+$6)
move b0,x:(r5+$7)
move x:(r5+$4),b1
move x:(r5+$5),b0
move x:(r5+$c),x1
move x:(r5+$d),x0
add x,b
move #>$3d40,r3
do #<$20,>@fm_gen_2_done
add x,b b1,y:(r3)+
fm_gen_2_done:
sub x,b
move b1,x:(r5+$4)
move b0,x:(r5+$5)
move x:(r5+$2),b1
move x:(r5+$3),b0
move x:(r5+$a),x1
move x:(r5+$b),x0
add x,b
move #>$3d60,r3
do #<$20,>@fm_gen_1_done
add x,b b1,y:(r3)+
fm_gen_1_done:
sub x,b
move b1,x:(r5+$2)
move b0,x:(r5+$3)
move x:(r5+$0),b1
move x:(r5+$1),b0
move x:(r5+$8),x1
move x:(r5+$9),x0
add x,b
move #>$3f00,r3
do #<$20,>@fm_gen_0_done
add x,b b1,y:(r3)+
fm_gen_0_done:
sub x,b
move b1,x:(r5+$0)
move b0,x:(r5+$1)
move x:>$5315,a
and #>$1,a
tst a
jsne @lfo_pitch_restore
; Operator 3 (feedback): the output replaces the phase words; history Y:3D00, Y:3D01 then the outputs.
move #>$3de0,r7
; The feedback amount is the live amount of the voice (X:5400 + 32 v + $17, smoothed to the target + $1E) plus the preset
; feedback of the voice (X:5780 + v), limited to 0x7FFFFF. n6 holds the preset feedback.
move r5,a
sub #>$5400,a
lsr #5,a
add #>$5780,a
move a1,r4
nop
move x:(r4),a
move a1,n6
move x:(r5+$1e),a
move x:(r5+$17),x0
cmp x0,a
jne @fm_op3_general
move n6,a
add x0,a
cmp #>$7fffff,a
jle @fm_op3_fb_sum
move #>$7fffff,a
fm_op3_fb_sum:
move a1,n5
tst a
jeq @fm_op3_pure
move x:(r5+$14),a
move a1,y:>$3d00
move x:(r5+$15),a
move a1,y:>$3d01
move #>$3d00,r6
move #>$3d02,r3
do #<$20,>@fm_op3_fb_done
move y:(r6)+,a
move y:(r6),x0
add x0,a
move a1,x0
move n5,y0
mpyr y0,x0,a ; mul instrument.asm:1357
move y:(r3),b
add a,b
move b1,x1
lsr #14,b
add #>$3400,b
move b1,r4
move x1,a
asl #10,a,a
lsr #1,a
move y:(r4)+,y1
move y:(r4),b
sub y1,b
move a1,y0
move b1,x0
mpyr y0,x0,b ; mul instrument.asm:1477
add y1,b y:(r7)+,x0
move b1,y0
mpyr y0,x0,a ; mul instrument.asm:1367
move a1,y:(r3)+
fm_op3_fb_done:
move y:>$3d20,a
move a1,x:(r5+$14)
move y:>$3d21,a
move a1,x:(r5+$15)
jmp @fm_op3_done
fm_op3_pure:
move #>$3d02,r3
do #<$20,>@fm_op3_pure_done
move y:(r3),a
move a1,x1
lsr #14,a
add #>$3400,a
move a1,r4
move x1,a
asl #10,a,a
lsr #1,a
move y:(r4)+,y1
move y:(r4),b
sub y1,b
move a1,y0
move b1,x0
mpyr y0,x0,b ; mul instrument.asm:1477
add y1,b y:(r7)+,x0
move b1,y0
mpyr y0,x0,a ; mul instrument.asm:1367
move a1,y:(r3)+
fm_op3_pure_done:
move y:>$3d20,a
move a1,x:(r5+$14)
move y:>$3d21,a
move a1,x:(r5+$15)
jmp @fm_op3_done
fm_op3_general:
move #>$3d02,r3
do #<$20,>@fm_op3_gen_done
move x:(r5+$1e),a
move x:(r5+$17),x0
sub x0,a
jsne @live_smooth
move x:(r5+$17),a
move n6,x0
add x0,a
cmp #>$7fffff,a
jle @fm_op3_g_sum
move #>$7fffff,a
fm_op3_g_sum:
tst a
jeq @fm_op3_g_pure
move a1,y0
move x:(r5+$14),a
move x:(r5+$15),x0
add x0,a
move a1,x0
mpyr y0,x0,a ; mul instrument.asm:1357
move a1,x0
move y:(r3),a
add x0,a
jmp @fm_op3_g_look
fm_op3_g_pure:
move y:(r3),a
fm_op3_g_look:
move a1,x1
lsr #14,a
add #>$3400,a
move a1,r4
move x1,a
asl #10,a,a
lsr #1,a
move y:(r4)+,y1
move y:(r4),b
sub y1,b
move a1,y0
move b1,x0
mpyr y0,x0,b ; mul instrument.asm:1477
add y1,b y:(r7)+,x0
move b1,y0
mpyr y0,x0,a ; mul instrument.asm:1367
move x:(r5+$15),b
move b1,x:(r5+$14)
move a1,x:(r5+$15)
move a1,y:(r3)+
fm_op3_gen_done:
fm_op3_done:
move r5,n3
; Algorithm driver: the routing word of operator k (the spare word of its envelope record, set by preset_apply) holds
; the input mask in bits 1..3 (bit j: the output of operator j modulates it) and the carrier flag in bit 8.
fm_drv2:
move n3,r5
move x:(r5+$97),a
and #>$e,a
tst a
jeq @fm_drv2_src
cmp #>$8,a
jne @fm_drv2_src
move #>$3d02,r3
jmp @fm_drv2_mod
fm_drv2_mod:
move #>$3d40,r5
move #>$3dc0,r7
jsr @fm_pass_mod
jmp @fm_drv2_done
fm_drv2_src:
move #>$3d40,r5
move #>$3dc0,r7
jsr @fm_pass_src
fm_drv2_done:
fm_drv1:
move n3,r5
move x:(r5+$8f),a
and #>$e,a
tst a
jeq @fm_drv1_src
cmp #>$4,a
jeq @fm_drv1_m4
cmp #>$8,a
jeq @fm_drv1_m8
cmp #>$c,a
jeq @fm_drv1_mc
jmp @fm_drv1_src
fm_drv1_m4:
move #>$3d40,r3
jmp @fm_drv1_mod
fm_drv1_m8:
move #>$3d02,r3
jmp @fm_drv1_mod
fm_drv1_mc:
move #>$3d02,r3
move #>$3d40,r5
jsr @fm_presum
move #>$3e00,r3
jmp @fm_drv1_mod
fm_drv1_mod:
move #>$3d60,r5
move #>$3da0,r7
jsr @fm_pass_mod
jmp @fm_drv1_done
fm_drv1_src:
move #>$3d60,r5
move #>$3da0,r7
jsr @fm_pass_src
fm_drv1_done:
fm_drv0:
move n3,r5
move x:(r5+$87),a
and #>$e,a
tst a
jeq @fm_drv0_src
cmp #>$2,a
jeq @fm_drv0_m2
cmp #>$4,a
jeq @fm_drv0_m4
cmp #>$8,a
jeq @fm_drv0_m8
cmp #>$6,a
jeq @fm_drv0_m6
cmp #>$a,a
jeq @fm_drv0_ma
jmp @fm_drv0_src
fm_drv0_m2:
move #>$3d60,r3
jmp @fm_drv0_mod
fm_drv0_m4:
move #>$3d40,r3
jmp @fm_drv0_mod
fm_drv0_m8:
move #>$3d02,r3
jmp @fm_drv0_mod
fm_drv0_m6:
move #>$3d40,r3
move #>$3d60,r5
jsr @fm_presum
move #>$3e00,r3
jmp @fm_drv0_mod
fm_drv0_ma:
move #>$3d02,r3
move #>$3d60,r5
jsr @fm_presum
move #>$3e00,r3
jmp @fm_drv0_mod
fm_drv0_mod:
move #>$3f00,r5
move #>$3d80,r7
jsr @fm_pass_mod
jmp @fm_drv0_done
fm_drv0_src:
move #>$3f00,r5
move #>$3d80,r7
jsr @fm_pass_src
fm_drv0_done:
; Carriers: the render buffer holds operator 0; every other carrier is added.
move n3,r5
move x:(r5+$8f),a
lsr #8,a
and #>$1,a
tst a
jeq @fm_car1_done
move #>$3f00,r3
move #>$3d60,r5
jsr @fm_pass_add
fm_car1_done:
move n3,r5
move x:(r5+$97),a
lsr #8,a
and #>$1,a
tst a
jeq @fm_car2_done
move #>$3f00,r3
move #>$3d40,r5
jsr @fm_pass_add
fm_car2_done:
move n3,r5
move x:(r5+$9f),a
lsr #8,a
and #>$1,a
tst a
jeq @fm_car3_done
move #>$3f00,r3
move #>$3d02,r5
jsr @fm_pass_add
fm_car3_done:
move x:>$5315,a
and #>$4,a
tst a
jeq @fm_lfo_amp_done
move x:>$5314,a
move x:>$5313,b
sub a,b
asr #5,b,b
move b1,x1
move #>$3f00,r3
do #<$20,>@fm_lfo_amp_loop
move y:(r3),y0
move a1,x0
mpyr y0,x0,b ; mul instrument.asm:1477
move b1,y:(r3)+
add x1,a
fm_lfo_amp_loop:
fm_lfo_amp_done:
fm_voice_done:
move n3,r5
move n4,r7
rts
; One operator pass over 32 samples (r3 the modulating buffer, r5 the operator buffer, in place, r7 the level table).
fm_pass_mod:
move #>$5aa0,r6
do #<$20,>@fm_pass_mod_done
move x:(r6)+,x0 y:(r3)+,y0
mpyr y0,x0,a ; mul instrument.asm:1382
asl a y:(r5),b
add a,b
move b1,x1
lsr #14,b
add #>$3400,b
move b1,r4
move x1,a
asl #10,a,a
lsr #1,a
move y:(r4)+,y1
move y:(r4),b
sub y1,b
move a1,y0
move b1,x0
mpyr y0,x0,b ; mul instrument.asm:1477
add y1,b y:(r7)+,x0
move b1,y0
mpyr y0,x0,a ; mul instrument.asm:1389
move a1,y:(r5)+
fm_pass_mod_done:
rts
fm_pass_src:
do #<$20,>@fm_pass_src_done
move y:(r5),a
move a1,x1
lsr #14,a
add #>$3400,a
move a1,r4
move x1,a
asl #10,a,a
lsr #1,a
move y:(r4)+,y1
move y:(r4),b
sub y1,b
move a1,y0
move b1,x0
mpyr y0,x0,b ; mul instrument.asm:1477
add y1,b y:(r7)+,x0
move b1,y0
mpyr y0,x0,a ; mul instrument.asm:1424
move a1,y:(r5)+
fm_pass_src_done:
rts
fm_presum:
move #>$3e00,r6
do #<$20,>@fm_presum_done
move y:(r3)+,a
move y:(r5)+,x0
add x0,a
move a1,y:(r6)+
fm_presum_done:
rts
fm_pass_add:
do #<$20,>@fm_pass_add_done
move y:(r3),a
move y:(r5)+,x0
add x0,a
move a1,y:(r3)+
fm_pass_add_done:
rts
; LFO of one voice, once per block (state X:5790 + 8 v: phase, step, depth, destinations | waveform << 4, fade step,
; fade, sample-and-hold value, previous amplitude gain). Sets X:5315 = destinations (0: no LFO), X:5311 pitch factor
; (+-0.0586 x depth), X:5312 FM depth gain, X:5313 amplitude gain, X:5314 the amplitude gain of the block before.
lfo_block:
clr a
move a1,x:>$5315
move r5,a
sub #>$5400,a
lsr #5,a
asl #3,a,a
add #>$5790,a
move a1,r3
nop
move x:(r3+$3),a
and #>$7,a
tst a
jeq @lfo_block_done
move a1,x:>$5315
move x:(r3),a
move a1,x:>$5316
move x:(r3+$1),x0
add x0,a
move a1,x:(r3)
move x:(r3+$5),a
move x:(r3+$4),x0
add x0,a
cmp #>$7fffff,a
jle @lfo_fade_ok
move #>$7fffff,a
lfo_fade_ok:
move a1,x:(r3+$5)
move x:(r3+$3),a
lsr #4,a
and #>$3,a
tst a
jeq @lfo_sine
cmp #>$1,a
jeq @lfo_triangle
cmp #>$2,a
jeq @lfo_square
move x:>$5316,a
eor #>$800000,a
move a1,y0
move x:(r3),a
eor #>$800000,a
move a1,x0
move y0,a
cmp x0,a
jle @lfo_hold
move x:(r3+$6),a
move a1,x0
asl #7,a,a
eor x0,a
move a1,x0
lsr #9,a
eor x0,a
move a1,x0
asl #8,a,a
eor x0,a
move a1,x:(r3+$6)
lfo_hold:
move x:(r3+$6),y1
jmp @lfo_wave_done
lfo_sine:
move x:(r3),a
move a1,x1
lsr #14,a
add #>$3400,a
move a1,r4
move x1,a
asl #10,a,a
lsr #1,a
move y:(r4)+,y1
move y:(r4),b
sub y1,b
move a1,y0
move b1,x0
mpyr y0,x0,b ; mul instrument.asm:1477
add y1,b
move b1,y1
jmp @lfo_wave_done
lfo_triangle:
move x:(r3),a
abs a
asl a
sub #>$7fffff,a
cmp #>$7fffff,a
jle @lfo_tri_ok
move #>$7fffff,a
lfo_tri_ok:
move a1,y1
jmp @lfo_wave_done
lfo_square:
move x:(r3),a
tst a
jge @lfo_square_high
move #>$800001,y1
jmp @lfo_wave_done
lfo_square_high:
move #>$7fffff,y1
lfo_wave_done:
move x:(r3+$2),y0
move x:(r3+$5),x0
mpyr y0,x0,a ; mul instrument.asm:609
move a1,x1
move y1,y0
move x1,x0
mpyr y0,x0,a ; mul instrument.asm:609
move a1,y0
move #>$78000,x0
mpyr y0,x0,a ; mul instrument.asm:609
move a1,x:>$5311
move #>$7fffff,a
sub y1,a
asr a
move a1,y0
move x1,x0
mpyr y0,x0,a ; mul instrument.asm:609
move #>$7fffff,b
sub a,b
move b1,x:>$5312
move b1,x:>$5313
move x:(r3+$7),a
move a1,x:>$5314
move b1,x:(r3+$7)
lfo_block_done:
rts
; Pitch LFO: the four increments of the voice record become inc + floor(inc x factor / 2^23) for this render (X:5311 the
; factor, the originals kept in X:5320..5327 and put back by lfo_pitch_restore).
lfo_pitch_apply:
move x:(r5+$8),x1
move x:(r5+$9),y1
move x1,x:>$5320
move y1,x:>$5321
move x:>$5311,y0
mpy x1,y0,b ; mul instrument.asm:162
asr b
asl #1,b,b
move y0,x0
move y1,y0
mpysu x0,y0,a ; mul instrument.asm:158
asr #24,a,a
add a,b
move x1,a
move y1,a0
add a,b
move b1,x:(r5+$8)
move b0,x:(r5+$9)
move x:(r5+$a),x1
move x:(r5+$b),y1
move x1,x:>$5322
move y1,x:>$5323
move x:>$5311,y0
mpy x1,y0,b ; mul instrument.asm:162
asr b
asl #1,b,b
move y0,x0
move y1,y0
mpysu x0,y0,a ; mul instrument.asm:158
asr #24,a,a
add a,b
move x1,a
move y1,a0
add a,b
move b1,x:(r5+$a)
move b0,x:(r5+$b)
move x:(r5+$c),x1
move x:(r5+$d),y1
move x1,x:>$5324
move y1,x:>$5325
move x:>$5311,y0
mpy x1,y0,b ; mul instrument.asm:162
asr b
asl #1,b,b
move y0,x0
move y1,y0
mpysu x0,y0,a ; mul instrument.asm:158
asr #24,a,a
add a,b
move x1,a
move y1,a0
add a,b
move b1,x:(r5+$c)
move b0,x:(r5+$d)
move x:(r5+$e),x1
move x:(r5+$f),y1
move x1,x:>$5326
move y1,x:>$5327
move x:>$5311,y0
mpy x1,y0,b ; mul instrument.asm:162
asr b
asl #1,b,b
move y0,x0
move y1,y0
mpysu x0,y0,a ; mul instrument.asm:158
asr #24,a,a
add a,b
move x1,a
move y1,a0
add a,b
move b1,x:(r5+$e)
move b0,x:(r5+$f)
rts
lfo_pitch_restore:
move x:>$5320,x0
move x0,x:(r5+$8)
move x:>$5321,x0
move x0,x:(r5+$9)
move x:>$5322,x0
move x0,x:(r5+$a)
move x:>$5323,x0
move x0,x:(r5+$b)
move x:>$5324,x0
move x0,x:(r5+$c)
move x:>$5325,x0
move x0,x:(r5+$d)
move x:>$5326,x0
move x0,x:(r5+$e)
move x:>$5327,x0
move x0,x:(r5+$f)
rts
ks_note_cap:
move x:>$5804,a
tst a
jne @candidate_zero_cap
move x:>$5805,x0
move #>$2aaaab,y0
mpyr y0,x0,a ; mul instrument.asm:1488
move x:(r0+$2),b
cmp b,a
jge @candidate_cap_ready
move b1,a
candidate_cap_ready:
cmp #>$2c9b7,a
jle @ks_full
cmp #>$5936e,a
jle @ks_segment_0
cmp #>$b26dc,a
jle @ks_segment_1
cmp #>$164db8,a
jle @ks_segment_2
cmp #>$2a1a84,a
jle @ks_segment_3
clr b
jmp @ks_store
ks_full:
move #>$7fffff,b
jmp @ks_store
ks_segment_0:
sub #>$2c9b7,a
asl #5,a,a
move a1,x0
move #>$5bd2e4,y0
mpyr y0,x0,a ; mul instrument.asm:1514
move #>$7fffff,b
sub a,b
jmp @ks_store
ks_segment_1:
sub #>$5936e,a
asl #3,a,a
move a1,x0
move #>$5bd2e4,y0
mpyr y0,x0,a ; mul instrument.asm:1523
move #>$3fffff,b
sub a,b
jmp @ks_store
ks_segment_2:
sub #>$b26dc,a
asl #1,a,a
move a1,x0
move #>$5bd2e4,y0
mpyr y0,x0,a ; mul instrument.asm:1532
move #>$1fffff,b
sub a,b
jmp @ks_store
ks_segment_3:
sub #>$164db8,a
move a1,x0
move #>$676f35,y0
mpyr y0,x0,a ; mul instrument.asm:1540
move #>$fffff,b
sub a,b
ks_store:
move b1,y1
move x:>$5805,a
cmp #>$2aaaab,a
jle @candidate_taper_done
move a1,x0
move #>$7fffff,a
sub x0,a
add #>$1,a
move a1,x0
asl a
add x0,a
asr a
move a1,x0
move a1,y0
mpyr y0,x0,a ; mul instrument.asm:1559
move a1,x0
move y1,y0
mpyr y0,x0,b ; mul instrument.asm:1562
candidate_taper_done:
tst b
jgt @ks_positive
clr b
ks_positive:
move b1,x:(r5+$18)
rts
; FM 3.0.x velocity to FM depth. The voice depth factor K (+18, key scaling, Q23) becomes K * (1 - S * (1 - v / 127)):
; v = the ONSET velocity 1..127 (voice +6 holds v << 13), S = the sensitivity word X:530D (Q23, reset to 0.75;
; 0 switches the feature off and renders as FM 2.1.0, 0x7FFFFF would take a v = 1 note to K / 127). The linear
; table X:5700 holds i / 127, so (127 - v) / 127 is one table read; v = 127 reads the first word (0) and leaves
; K exactly as it was. K only shrinks (S < 1), it never passes the key-scaling cap. Runs once per note, nothing
; per sample. Nothing writes X:530D after the reset yet; a preset will.
ks_velocity:
move x:(r0+$6),a
lsr #13,a
move a1,x0
move #>$7f,a
sub x0,a
add #>$5700,a
move a1,r4
nop
move x:(r4),x0
move x:>$530d,y0
mpyr y0,x0,a ; mul instrument.asm:1576
move a1,x0
move x:(r5+$18),y0
mpyr y0,x0,a ; mul instrument.asm:1576
move y0,b
sub a,b
move b1,x:(r5+$18)
rts
ks_prepare_voice_depth:
move x:(r5+$18),y0
move y0,a
cmp #>$7fffff,a
jeq @ks_unity_depth
move x:>$5305,x0
mpyr y0,x0,a ; mul instrument.asm:1576
move a1,x:>$5306
move x:>$5304,x0
mpyr y0,x0,a ; mul instrument.asm:1579
move a1,x:>$5307
rts
ks_unity_depth:
move x:>$5305,a
move a1,x:>$5306
move x:>$5304,a
move a1,x:>$5307
rts

; FM 3.0.x presets at note start. The preset of the sound slot X:530E is read from P: fm2_presets + 32 slot (layout in
; tables.py). Header: algorithm, velocity to depth index (S = index / 16 -> X:530D), feedback. Per operator k: the level
; word, the increment = base x (coarse + fine / 64) + base x detune / 4096 as exact integer arithmetic (the FM 1.0.0
; ratio loop gave the same words), the cap word X:5805 and overflow flag X:5804 as before, and the operator envelope
; record X:5480 + 32 v + 8 k (E, S, attack step, decay factor, floor, release factor, E before, spare) from the
; resident tables X:5000 (attack), X:5080 (decay), X:5100 (sustain as floor). Clobbers r3, r4, r6, r7, a, b, x0, y0, y1.
preset_apply:
move x:>$530e,a
asl #5,a,a
add #>@fm2_presets,a
move a1,r6
nop
move p:(r6)+,a
move a1,x0
and #>$7,a
move a1,x:(r5+$1f)
tst a
jeq @preset_flag_done
move #>$1,a
preset_flag_done:
move a1,x:(r5+$16)
move x0,a
lsr #3,a
and #>$f,a
asl #19,a,a
move a1,x:>$530d
move p:(r6)+,a
and #>$7f,a
move a1,x:>$5303
move p:(r6)+,a
move p:(r6)+,a
jsr @preset_lfo
clr a
move a1,x:>$5804
move a1,x:>$5805
move x:(r0+$2),x1
move x:(r0+$3),y1
move x:(r0+$6),a
lsr #13,a
move a1,x0
move #>$7f,a
sub x0,a
add #>$5700,a
move a1,r4
nop
move x:(r4),a
move a1,x:>$5310
move r5,a
add #>$80,a
move a1,r7
lua (r5+$10),r4
lua (r5+$8),r3
jsr @preset_op
jsr @preset_op
jsr @preset_op
jsr @preset_op
jsr @preset_route
rts
; LFO of the voice from preset word 3 (a), see tables.preset_lfo: the state words X:5790 + 8 v, all 0 when the LFO is off
; (no depth or no destination).
preset_lfo:
move a1,x1
move r5,a
sub #>$5400,a
lsr #5,a
asl #3,a,a
add #>$5790,a
move a1,r4
clr a
move a1,x:(r4)
move a1,x:(r4+$1)
move a1,x:(r4+$2)
move a1,x:(r4+$3)
move a1,x:(r4+$4)
move a1,x:(r4+$5)
move a1,x:(r4+$6)
move a1,x:(r4+$7)
move x1,a
lsr #14,a
and #>$7,a
tst a
jeq @preset_lfo_done
move a1,y1
move x1,a
lsr #7,a
and #>$7f,a
tst a
jeq @preset_lfo_done
move a1,x0
move #>$10204,y0
mpysu x0,y0,a ; mul instrument.asm:1304
asl #23,a,a
move a1,x:(r4+$2)
move x1,a
and #>$7f,a
add #>@fm2_lfo,a
move a1,r3
nop
move p:(r3),a
move a1,x:(r4+$1)
move x1,a
lsr #17,a
and #>$3,a
asl #4,a,a
move a1,x0
move y1,a
or x0,a
move a1,x:(r4+$3)
move x1,a
lsr #19,a
and #>$1f,a
add #>@fm2_lfo_fades,a
move a1,r3
nop
move p:(r3),a
move a1,x:(r4+$4)
cmp #>$7fffff,a
jne @preset_lfo_fade
move a1,x:(r4+$5)
preset_lfo_fade:
move #>$7fffff,a
move a1,x:(r4+$7)
move #>$5a5a5a,a
move a1,x:(r4+$6)
preset_lfo_done:
rts
; The routing words of the algorithm (tables.ALGORITHMS) become the spare words of the four operator records.
preset_route:
move x:(r5+$1f),a
asl #2,a,a
add #>@fm2_algs,a
move a1,r4
nop
move p:(r4)+,a
move a1,x:(r5+$87)
move p:(r4)+,a
move a1,x:(r5+$8f)
move p:(r4)+,a
move a1,x:(r5+$97)
move p:(r4)+,a
move a1,x:(r5+$9f)
rts
; floor(inc * m / 64) and floor(inc * m / 4096) of the 48-bit increment (hi x1, lo y1, unsigned) by a signed m in y0
; (exact: hi m << 18 + floor(lo m / 64), likewise << 12 and / 4096). The result is in b with its extension.
; One operator (r6 the preset words, r4 its level word in the record, r3 its increment words, r7 its envelope record; the
; base increment in x1 (high) and y1 (low), unsigned; r2 is used as an address: the engine sets it later in the block). Exact integer
; arithmetic: floor(inc m / 64) = (hi m << 18) + floor(lo m / 64) and floor(inc d / 4096) likewise, then key scaling
; level x (1 - ks / 4 x hi / 2^23) and velocity sensitivity level x (1 - vs / 8 x (127 - v) / 127) (both skipped when 0).
preset_op:
move p:(r6)+,a
move a1,x:(r4)
move p:(r6)+,a
move a1,x:>$530f
lsr #11,a
and #>$3f,a
cmp #>$20,a
jlt @preset_detune
sub #>$40,a
preset_detune:
move a1,y0
mpy x1,y0,b ; mul instrument.asm:162
asr b
asl #12,b,b
move y0,x0
move y1,y0
mpysu x0,y0,a ; mul instrument.asm:158
asr #13,a,a
add a,b
move b1,x:(r3)
move b0,x:(r3+$1)
move x:>$530f,a
and #>$7ff,a
move a1,y0
mpy x1,y0,b ; mul instrument.asm:162
asr b
asl #18,b,b
move y0,x0
move y1,y0
mpysu x0,y0,a ; mul instrument.asm:158
asr #7,a,a
add a,b
move x:(r3),a
move x:(r3+$1),a0
add a,b
move b2,a
tst a
jne @preset_over
move b1,a
tst a
jlt @preset_over
move x:>$5805,a
cmp b,a
jge @preset_max
move b1,x:>$5805
preset_max:
jmp @preset_store
preset_over:
move #>$1,a
move a1,x:>$5804
move #>$7fffff,a
move a1,x:>$5805
preset_store:
move b1,x:(r3)
move b0,x:(r3+$1)
move x:>$530f,a
lsr #17,a
and #>$1f,a
tst a
jeq @preset_scale_done
move b1,x0
move x:>$530f,a
lsr #17,a
and #>$3,a
tst a
jeq @preset_scale_vel
asl #21,a,a
move a1,y0
mpyr y0,x0,a ; mul instrument.asm:609
move #>$7fffff,b
sub a,b
move x:(r4),y0
move b1,x0
mpyr y0,x0,a ; mul instrument.asm:609
move a1,x:(r4)
preset_scale_vel:
move x:>$530f,a
lsr #19,a
and #>$7,a
tst a
jeq @preset_scale_done
asl #20,a,a
move a1,y0
move x:>$5310,x0
mpyr y0,x0,a ; mul instrument.asm:609
move #>$7fffff,b
sub a,b
move x:(r4),y0
move b1,x0
mpyr y0,x0,a ; mul instrument.asm:609
move a1,x:(r4)
preset_scale_done:
; envelope record (E, S, attack step, decay factor, floor, release factor, E before, routing word)
move p:(r6)+,y0
clr b
move b1,x:(r7)
move y0,a
tst a
jge @preset_env_s
move #>$1,b
preset_env_s:
move b1,x:(r7+$1)
move y0,a
and #>$7f,a
add #>$5000,a
move a1,r2
nop
move x:(r2),a
move a1,x:(r7+$2)
move y0,a
lsr #7,a
and #>$7f,a
add #>$5080,a
move a1,r2
nop
move x:(r2),a
move a1,x:(r7+$3)
move y0,a
lsr #14,a
and #>$7f,a
add #>$5100,a
move a1,r2
nop
move x:(r2),a
move a1,x:(r7+$4)
move p:(r6)+,a
and #>$7f,a
add #>$5080,a
move a1,r2
nop
move x:(r2),a
move a1,x:(r7+$5)
clr a
move a1,x:(r7+$6)
move a1,x:(r7+$7)
lua (r7+$8),r7
lua (r3+$2),r3
move (r4)+
rts
candidate_zero_cap:
clr b
jmp @ks_store

me_snapshot_pending:
move r0,a
sub #>$4e00,a
lsr #4,a
asl #2,a,a
add #>$5810,a
move a1,r4
move x:>$5800,a
move a1,x:(r4)
move x:>$5801,a
move a1,x:(r4+$1)
move x:>$5802,a
move a1,x:(r4+$2)
rts
me_note_start:
clr a
move a1,x:(r5+$19)
move #>$1,a
move a1,x:(r5+$1a)
move r0,a
sub #>$4e00,a
lsr #4,a
asl #2,a,a
add #>$5810,a
move a1,r4
nop
move x:(r4),a
move a1,x:(r5+$1b)
move x:(r4+$1),a
move a1,x:(r5+$1c)
move x:(r4+$2),a
move a1,x:(r5+$1d)
rts
me_prepare:
move x:(r5+$19),a
move a1,x:>$5806
move x:(r5+$1a),b
cmp #<$1,b
jeq @me_attack
cmp #<$2,b
jeq @me_decay
jmp @me_scale
me_attack:
move x:(r5+$19),a
move x:(r5+$1b),x0
add x0,a
cmp #>$7fffff,a
jlt @me_attack_continue
move #>$7fffff,a
move #>$2,b
move b1,x:(r5+$1a)
me_attack_continue:
move a1,x:(r5+$19)
jmp @me_scale
me_decay:
move x:(r5+$19),y0
move x:(r5+$1c),x0
mpyr y0,x0,a ; mul instrument.asm:1800
move x:(r5+$1d),b
cmp b,a
jgt @me_decay_continue
move b1,a
move #>$4,b
move b1,x:(r5+$1a)
me_decay_continue:
move a1,x:(r5+$19)
me_scale:
move x:>$5806,y0
move x:>$5306,x0
mpyr y0,x0,a ; mul instrument.asm:1813
move a1,x:>$5807
move x:>$5307,a
asl #5,a,a
move x:>$5306,x0
add x0,a
move a1,x0
move x:(r5+$19),y0
mpyr y0,x0,b ; mul instrument.asm:1821
move x:>$5807,a
sub a,b
asr #5,b,b
move b1,x:>$5307
move a1,x:>$5306
rts

filter_reset:
clr a
move a1,x:>$5200
clr a
move a1,x:>$5201
clr a
move a1,x:>$5202
clr a
move a1,x:>$5203
clr a
move a1,x:>$5218
move a1,x:>$5229
move a1,x:>$522a
rts
filter_prepare:
jsr @candidate_alpha_begin
move x:>$5215,a
move a1,x:>$5221
and #>1,a
jne @filter_latch_done
move x:>$5217,b
move x:>$5221,a
cmp b,a
jeq @filter_latch_done
move x:>$5210,a
move a1,x:>$521a
move x:>$5211,a
move a1,x:>$521b
move x:>$5212,a
move a1,x:>$521c
move x:>$5213,a
move a1,x:>$521d
move x:>$5214,a
move a1,x:>$521e
move x:>$5215,a
move x:>$5221,b
cmp b,a
jne @filter_latch_done
move x:>$521a,a
move a1,x:>$5224
move x:>$521b,a
move a1,x:>$5225
move x:>$521c,a
move a1,x:>$5226
move x:>$521d,a
move a1,x:>$5227
move x:>$521e,a
move a1,x:>$5228
move x:>$5221,a
move a1,x:>$5217
filter_latch_done:
move x:>$5218,a
tst a
jne @filter_smooth_start
move x:>$5228,a
tst a
jeq @filter_smooth_start
move x:>$5224,a
move a1,x:>$5204
move x:>$5225,a
move a1,x:>$5205
move x:>$5226,a
move a1,x:>$5206
move x:>$5227,a
move a1,x:>$520f
jmp @filter_smoothing_done
filter_smooth_start:
; WP6 (size): the four coefficient smoothers run one subroutine; targets X:5224..5227 (r6,
; advanced by the subroutine), states X:5204, 5205, 5206 and 520F (r4).
move #>$5224,r6
move #>$5204,r4
jsr @filter_smooth_one
move (r4)+
jsr @filter_smooth_one
move (r4)+
jsr @filter_smooth_one
move #>$520f,r4
jsr @filter_smooth_one
filter_smoothing_done:
move x:>$5228,a
tst a
jeq @filter_fade_out
move x:>$5218,a
add #>$100000,a
cmp #>$7fffff,a
jlt @filter_alpha_store
move #>$7fffff,a
jmp @filter_alpha_store
filter_fade_out:
move x:>$5218,a
sub #>$100000,a
jgt @filter_alpha_store
clr a
filter_alpha_store:
move a1,x:>$5218
filter_prepare_done:
rts
; One smoother: step = (target - state) / 4; the state moves by the step, or to the target when
; the step is 0 and the difference is not.
filter_smooth_one:
move x:(r6),a
move x:(r4),b
sub b,a
move a1,x0
asr #2,a,a
move a1,x1
move x1,a
tst a
jne @filter_smooth_one_step
move x0,a
tst a
jeq @filter_smooth_one_step
move x:(r6)+,a
move a1,x:(r4)
rts
filter_smooth_one_step:
move x:(r4),a
add x1,a
move a1,x:(r4)
move (r6)+
rts
filter_process:
move #>$ffffff,m0
jsr @candidate_mix_begin
tst a
jeq @filter_done
nop
nop
nop
do #<$20,>@filter_done
move y:(r0),x0
move x0,x:>$521f
move x:>$520f,y0
mpysu x0,y0,a ; mul instrument.asm:2015
move x:>$5202,b
move x:>$5203,b0
sub b,a
jses @candidate_state_guard
move a1,x:>$5207
move a0,x:>$5208
move x:>$5201,a
eor #>$800000,a
move a1,x0
move x:>$5204,y0
mpysu x0,y0,a ; mul instrument.asm:2026
move y0,b
add b,a
asr #24,a,a
move a,b
move a0,b0
move x:>$5200,x0
mpysu x0,y0,a ; mul instrument.asm:2033
add b,a
jses @candidate_state_guard
move a1,x:>$5209
move a0,x:>$520a
move x:>$5208,a
eor #>$800000,a
move a1,x0
move x:>$5205,y0
mpysu x0,y0,a ; mul instrument.asm:2042
move y0,b
add b,a
asr #24,a,a
move a,b
move a0,b0
move x:>$5207,x0
mpysu x0,y0,a ; mul instrument.asm:2049
add b,a
move x:>$5209,b
move x:>$520a,b0
add b,a
jses @candidate_state_guard
move a1,x:>$520b
move a0,x:>$520c
move x:>$5201,a
eor #>$800000,a
move a1,x0
move x:>$5205,y0
mpysu x0,y0,a ; mul instrument.asm:2061
move y0,b
add b,a
asr #24,a,a
move a,b
move a0,b0
move x:>$5200,x0
mpysu x0,y0,a ; mul instrument.asm:2068
add b,a
jses @candidate_state_guard
move a1,x:>$5209
move a0,x:>$520a
move x:>$5208,a
eor #>$800000,a
move a1,x0
move x:>$5206,y0
mpysu x0,y0,a ; mul instrument.asm:2077
move y0,b
add b,a
asr #24,a,a
move a,b
move a0,b0
move x:>$5207,x0
mpysu x0,y0,a ; mul instrument.asm:2084
add b,a
move x:>$5209,b
move x:>$520a,b0
add b,a
move x:>$5202,b
move x:>$5203,b0
add b,a
jses @candidate_state_guard
move a1,x:>$520d
move a0,x:>$520e
move x:>$520b,a
move x:>$520c,a0
asl a
move x:>$5200,b
move x:>$5201,b0
sub b,a
jses @candidate_state_guard
move a1,x:>$5200
move a0,x:>$5201
move x:>$520d,a
move x:>$520e,a0
asl a
move x:>$5202,b
move x:>$5203,b0
sub b,a
jses @candidate_state_guard
move a1,x:>$5202
move a0,x:>$5203
move x:>$520d,a
move x:>$520e,a0
jsr @candidate_wet_limit
move a,x:>$5220
jsr @candidate_alpha_step
move #>$7fffff,a
sub y0,a
move a1,y1
move x:>$5220,x0
mpysu x0,y0,a ; mul instrument.asm:2122
move x:>$521f,x0
mac x0,y1,a ; mul instrument.asm:2124
rnd a
move a,y:(r0)+
filter_done:
nop
jsr @candidate_mix_end
rts

filter_map:
move x0,x:>$5605
move x1,x:>$5606
move x0,a
add #>$5500,a
move a1,r1
nop
move x:(r1),x0
move x0,x:>$5607
move x1,a
add #>$5580,a
move a1,r2
nop
move x:(r2),y0
move y0,x:>$5608
mpy x0,x0,a ; mul instrument.asm:2149
asr a
move a,b
move a0,b0
mpysu x0,y0,a ; mul instrument.asm:2153
asr #2,a,a
add b,a
move #>$040000,b
add b,a
move #>$0,b
move b1,x:>$5609
filter_map_normalize:
cmp #>$400000,a
jge @filter_map_normalized
asl a
move x:>$5609,b
add #>$1,b
move b1,x:>$5609
jmp @filter_map_normalize
filter_map_normalized:
rnd a
move a1,x:>$560a
move a1,x0
move #>$3c3c3c,y0
mpysu x0,y0,a ; mul instrument.asm:2173
move #>$5a5a5a,b
sub a,b
asl b
rnd b
move b1,x:>$560b
filter_map_seeded:
filter_map_newton_0:
move x:>$560a,x0
move x:>$560b,y0
mpysu x0,y0,a ; mul instrument.asm:2183
asl a
move #>$400000,b
asl b
sub a,b
rnd b
move b1,x:>$560c
move x:>$560c,x0
move x:>$560b,y0
mpysu x0,y0,a ; mul instrument.asm:2192
move y0,b
add b,a
rnd a
move a1,x:>$560b
filter_map_newton_0_done:
filter_map_newton_1:
move x:>$560a,x0
move x:>$560b,y0
mpysu x0,y0,a ; mul instrument.asm:2201
asl a
move #>$400000,b
asl b
sub a,b
rnd b
move b1,x:>$560c
move x:>$560c,x0
move x:>$560b,y0
mpysu x0,y0,a ; mul instrument.asm:2210
move y0,b
add b,a
rnd a
move a1,x:>$560b
filter_map_newton_1_done:
filter_map_newton_2:
move x:>$560a,x0
move x:>$560b,y0
mpysu x0,y0,a ; mul instrument.asm:2219
asl a
move #>$400000,b
asl b
sub a,b
rnd b
move b1,x:>$560c
move x:>$560c,x0
move x:>$560b,y0
mpysu x0,y0,a ; mul instrument.asm:2228
move y0,b
add b,a
rnd a
move a1,x:>$560b
filter_map_newton_2_done:
move x:>$560b,a
asr #4,a,a
move x:>$5609,b
filter_map_rescale:
tst b
jeq @filter_map_rescaled
asl a
sub #>$1,b
jmp @filter_map_rescale
filter_map_rescaled:
rnd a
move a1,x:>$5600
move x:>$5607,x0
move x:>$5600,y0
mpysu x0,y0,a ; mul instrument.asm:2248
asl #2,a,a
rnd a
move a1,x:>$5601
move x:>$5601,y0
mpysu x0,y0,a ; mul instrument.asm:2253
asl #2,a,a
rnd a
move a1,x:>$5602
move #>$040000,a
move a1,x:>$5603
move #>$1,a
move a1,x:>$5604
rts

; Sources 5..7 (live): depth, cutoff and resonance of one entry together. The composed word
; depth | cutoff << 7 | resonance << 14 drives the FM 1.0.0 tone path; its caches moved from
; X:4E95/4E96 (ready header) to X:4E7D/4E7E (D3).
apply_tone:
move x:>$5b07,a
lsl #7,a
move x:>$5b06,x0
or x0,a
lsl #7,a
move x:>$5b05,x0
or x0,a
move a1,y0
move y0,a
move x:>$4e7d,b
cmp b,a
jeq @tone_done
move a1,x:>$4e7d
and #>$7f,a
add #>$5700,a
move a1,r1
nop
move x:(r1),a
move a1,x:>$5300
move x:>$4e7d,a
lsr #7,a
move x:>$4e7e,b
cmp b,a
jeq @tone_done
move a1,x:>$4e7e
move a1,b
and #>$7f,a
move a1,x0
cmp #>$7f,a
jeq @tone_bypass
move b1,a
lsr #7,a
move a1,x1
jsr @filter_map
; Only the queue consumer writes these targets; publish the full group last.
move x:>$5215,a
add #>$1,a
move a1,x:>$5215
move #>$5600,r0
move #>$5210,r1
move #>$ffffff,m0
nop
do #<$5,>@tone_publish_end
move x:(r0)+,a
move a1,x:(r1)+
tone_publish_end:
move x:>$5215,a
add #>$1,a
move a1,x:>$5215
tone_done:
rts
tone_bypass:
; Keep the old wet coefficients throughout the fade to dry.
move x:>$5215,a
add #>$1,a
move a1,x:>$5215
clr a
move a1,x:>$5214
move x:>$5215,a
add #>$1,a
move a1,x:>$5215
rts

cf_snapshot_fm:
move r0,a
sub #>$4e00,a
lsr #4,a
add #>$5820,a
move a1,r4
move x:>$5808,a
move a1,x:(r4)
rts
cf_load_pending_fm:
move r0,a
sub #>$4e00,a
lsr #4,a
add #>$5820,a
move a1,r4
move x:(r4),b
move b1,a
and #>$3,a
move a1,x:>$5302
move b1,a
lsr #2,a
and #>$f,a
move a1,x:>$530c
move b1,a
lsr #6,a
and #>$7f,a
move a1,x:>$5303
move b1,a
and #>$3,a
asl #4,a,a
move a1,x0
move b1,a
lsr #2,a
and #>$f,a
or x0,a
move a1,x:>$530e
rts

; Source 0 (live): feedback for sounding and idle voices and for the next ONSET, the FM-owned
; transfer of live.asm:26..37 (raw 0..127 times 0x010204, shifted to Q23); smoothing unchanged.
apply_fb:
move x:>$5b00,x0
move #>$10204,y1
mpy x0,y1,a ; mul live.asm:30
asl #23,a,a
move a1,x:>$541e
move a1,x:>$543e
move a1,x:>$545e
move a1,x:>$547e
move a1,x:>$580a
move #>$1,a
move a1,x:>$5809
rts

live_init:
move x:>$5809,a
tst a
jeq @live_init_snapshot
move x:>$580a,a
jmp @live_init_store
live_init_snapshot:
move x:(r5+$17),a
live_init_store:
move a1,x:(r5+$17)
move a1,x:(r5+$1e)
rts
live_reset:
clr a
move a1,x:>$5809
move a1,x:>$580a
move a1,x:>$541e
move a1,x:>$543e
move a1,x:>$545e
move a1,x:>$547e
rts

; First-order 1/64 per sample, exactly settle within 63 Q23 units.
; Caller supplies difference in A, current in X0 and skips exact equality.
; Only A/X0 clobbered, both dead at the top of the original sample loop.
live_smooth:
cmp #>$40,a
jge @live_smooth_step
cmp #>$ffffc0,a
jle @live_smooth_step
move x:(r5+$1e),a
move a1,x:(r5+$17)
rts
live_smooth_step:
asr #6,a,a
add x0,a
move a1,x:(r5+$17)
live_smooth_done:
rts
fm2_code_end:
