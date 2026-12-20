# SPDX-License-Identifier: MIT
"""FM 3.0.0 stage 2: the sound store of the engine, live re-apply of an edited sound, and QUERY q 4 (ABI minor 2).

The firmware keeps up to seven shaped sounds per project (design DESIGN.md 6.2, minor2/DESIGN.md 5.4) and sends them to the engine
as engine parameters: id = 32 + 20 e + w for store record e (0..6) and word w (0..18), the 24-bit value being word w of the
56-byte sound record of record.py in its packed form (three bytes to a word, big endian). Byte 0 of a store record is the sound slot
that the record replaces (0..63), 0xFF while the record is unbound.

Engine side, as built here:

* PARAM, id 32..170 with w <= 18: the 24-bit value is checked against the forbidden-bit mask of its word (fm2_vmask, P, `vmask_words`)
  and, for word 0, the slot byte (0..63 or 0xFF). A value that fails the check, an id outside the 7 x 19 words, or a word 19 has
  no effect as a whole (the rule for a bank word, engines-dev.md, Required effects). The store is Y:3900..398B, stride 20 (id - 32 is
  the offset), unbound and zero after a reset (word 0 = 0xFF0000).
* Binding is by word 0: a record is bound to the slot named by byte 0 of its word 0, and only then. The publication rule of the
  minor 2 design (5.4) is the firmware's order: word 0 unbound, words 1..18, word 0 with the slot. The engine searches the seven
  words 0 at note start (no map to keep consistent): the lowest bound record whose slot is the sounding slot wins, no record gives
  the factory record in P. A note start therefore never reads a mixture of two records unless the firmware breaks the order.
* A write that changes a word marks its record dirty. Once per block (`st_live`, after the note handoff), one dirty record is
  processed: every voice that sounds the slot that the record is bound to now, or was bound to when it was last processed, is
  unpacked again from the store or the factory record and applied to the sounding voice with the macros that were latched at its
  ONSET: increments (phases keep running), levels, algorithm, LFO (kept running unless its word changed), envelope rates (the
  envelope value and stage continue; a sustaining operator takes the new floor), the gate release and the preset feedback. The live
  feedback amount, the phases and the output history of the voice are not touched.
* QUERY q 4, argument slot | part << 8 (slot 0..63, part 0..3): the reply words X:4D0A..4D0E are the factory record words
  5 part .. 5 part + 4 (part 3: 15..18 and 0). Any other QUERY, or an argument outside that form, answers zero words. The reply
  block is written in the order BEGIN (X:4D0F), TAG (X:4D09), the five answer words, END (X:4D08), with the request id CONS + 1
  of the block that consumes the request (engines-dev.md, Reply block).

`store_text()` patches the record engine of record.py (exact-once replacements, then the new routines). The ABI minor of the file is 2:
the ready header VERSION is 0x302 and the engine capabilities word has CORE and QUERY (0x5).
"""
from dspvoice300fm import record

# ------------------------------------------------------------------ data map
Y_STORE = 0x3900            # 7 records x stride 20, id - 32 is the offset (words 19 are never written)
Y_STORE_END = Y_STORE + 140 - 1
RECORDS, STRIDE, WORDS = 7, 20, 19
ST_DIRTY = 0x53B2           # 7 words: 1 when the record changed since it was last applied to the voices
ST_LAST = 0x53B9            # 7 words: the slot a record was bound to when it was last applied (0xFF none)
ST_LIVE = 0x53C0            # 1 while a sounding voice is re-applied
ST_CUR = 0x53C1             # the record being applied
ST_NEW = 0x53C2             # its slot now
ST_OLD = 0x53C3             # its slot at the last application
ST_LANE = 0x53C4            # the voice being applied
ST_LFOW = 0x53C5            # 4 words: preset word 3 (the LFO) of each voice's sound
ST_OFFS = 0x53C9            # 4 x 8 words: the index offsets latched at each voice's ONSET (record.OFFSETS layout)
ST_END = 0x53E9             # first free word; the reset of the globals clears X:5300..ST_END - 1
UNBOUND = 0xFF
SLOTS = 64
CAPABILITIES = 0x5          # CORE and QUERY
REPLY_BEGIN, REPLY_END, REPLY_TAG = 0x4D0F, 0x4D08, 0x4D09
REPLY_ANSWER = 0x4D0A


# ------------------------------------------------------------------ the write mask of the store (the model of the engine check)
def vmask_words():
    """Per word of a record the bits that must be zero (the three bytes of the word: a byte's forbidden bits are those above its
    range, record.field_ranges). Byte 0 (the slot) is checked separately; byte 56, the padding, must be zero."""
    ranges = record.field_ranges()
    ranges[0] = (0, 255)
    ranges[56] = (0, 0)
    out = []
    for w in range(WORDS):
        mask = 0
        for j in range(3):
            hi = ranges[3 * w + j][1]
            mask |= (~hi & 0xFF) << (8 * (2 - j))
        out.append(mask)
    return out


def word_valid(w, value):
    """The engine's acceptance of word w of a store record (id 32 + 20 e + w) with the 24-bit `value`."""
    if not 0 <= w < WORDS or not 0 <= value < 1 << 24:
        return False
    if value & vmask_words()[w]:
        return False
    if w == 0:
        slot = value >> 16
        return slot < SLOTS or slot == UNBOUND
    return True


def param_id(e, w):
    return 32 + STRIDE * e + w


def decode_id(i):
    """(e, w) of a PARAM id, None when the engine uses no such id."""
    o = i - 32
    if not 0 <= o < RECORDS * STRIDE or o % STRIDE >= WORDS:
        return None
    return o // STRIDE, o % STRIDE


def words_of(rec, slot):
    """The 19 packed words of a store record: `rec` the 56-byte sound record, byte 0 replaced by `slot`."""
    b = bytearray(record.check_record(bytes([record.FORMAT]) + bytes(rec[1:])))
    b[0] = slot
    b += b'\0'
    return [int.from_bytes(b[i:i + 3], 'big') for i in range(0, 57, 3)]


def reset_state():
    """The words of the store after a reset: every word zero, word 0 of each record unbound."""
    return {(e, w): (UNBOUND << 16 if w == 0 else 0) for e in range(RECORDS) for w in range(WORDS)}


def record_bytes(words):
    return record.unpack_words(words)


def bound(state, slot):
    """The lowest record of the state bound to `slot`, or None (the factory record)."""
    for e in range(RECORDS):
        if state[(e, 0)] >> 16 == slot:
            return e
    return None


# ------------------------------------------------------------------ engine source
def store_asm():
    s = []
    add = s.append
    add(f'''
; ---- FM 3.0.0 stage 2: the sound store (store.py).
; PARAM id 32..255 (a = id, y0 = value, y1 = word0): store word w of record e at Y:{Y_STORE:04X} + 20 e + w when the value passes the mask of
; the word (fm2_vmask) and, for word 0, the slot byte; any other id has no effect. A changed word marks its record dirty.
st_param:
sub #>$20,a
jlt @d_fallback
cmp #>${RECORDS * STRIDE:x},a
jge @d_fallback
clr b
st_div:
cmp #>$14,a
jlt @st_div_done
sub #>$14,a
add #>$1,b
jmp @st_div
st_div_done:
cmp #>${WORDS:x},a
jge @d_fallback
move a1,x1
move b1,r7
move x1,a
add #>@fm2_vmask,a
move a1,r6
nop
move p:(r6),x0
move y0,a
and x0,a
move a1,a
tst a
jne @d_fallback
move x1,a
tst a
jne @st_wok
move y0,a
lsr #16,a
move a1,a
cmp #>$ff,a
jeq @st_wok
cmp #>${SLOTS:x},a
jge @d_fallback
st_wok:
move r7,a
asl #2,a,a
move a1,x0
asl #2,a,a
add x0,a
add x1,a
add #>${Y_STORE:x},a
move a1,r4
nop
move y:(r4),a
cmp y0,a
jeq @st_param_done
move y0,y:(r4)
move r7,a
add #>${ST_DIRTY:x},a
move a1,r4
nop
move #>$1,a
move a1,x:(r4)
st_param_done:
rts
; Reset of the store: Y store zero, word 0 of every record unbound, the slot last applied to none.
st_reset:
move #>${Y_STORE:x},r4
clr a
do #>${RECORDS * STRIDE:x},>@st_reset_y
move a1,y:(r4)+
st_reset_y:
move #>${Y_STORE:x},r4
move #>${ST_LAST:x},r5
move #>$14,n4
move #>$ff0000,a
move #>$ff,b
do #>${RECORDS:x},>@st_reset_w0
move a1,y:(r4)
move b1,x:(r5)+
move (r4)+n4
st_reset_w0:
rts
; Once per block: one dirty record is applied to the sounding voices that play, or played, its slot.
st_live:
move #>$ffffff,m0
move #>${ST_DIRTY:x},r4
st_live_scan:
move x:(r4)+,a
tst a
jne @st_live_go
move r4,a
cmp #>${ST_DIRTY + RECORDS:x},a
jne @st_live_scan
rts
st_live_go:
move r4,a
sub #>${ST_DIRTY + 1:x},a
move a1,x:>${ST_CUR:x}
move r4,a
sub #>$1,a
move a1,r4
nop
clr a
move a1,x:(r4)
move x:>${ST_CUR:x},a
asl #2,a,a
move a1,x0
asl #2,a,a
add x0,a
add #>${Y_STORE:x},a
move a1,r4
nop
move y:(r4),a
lsr #16,a
move a1,a
move a1,x:>${ST_NEW:x}
move x:>${ST_CUR:x},a
add #>${ST_LAST:x},a
move a1,r4
nop
move x:(r4),a
move a1,x:>${ST_OLD:x}
move x:>${ST_NEW:x},a
move a1,x:(r4)
clr a
move a1,x:>${ST_LANE:x}
st_live_lane:
move x:>${ST_LANE:x},a
lsl #4,a
add #>$4e00,a
move a1,r0
nop
move x:(r0+$7),a
tst a
jeq @st_live_next
cmp #>$3,a
jeq @st_live_next
move x:>${ST_LANE:x},a
add #>$5820,a
move a1,r4
nop
move x:(r4),b
move b1,a
and #>$3,a
asl #4,a,a
move a1,x0
move b1,a
lsr #2,a
and #>$f,a
or x0,a
move a1,a
move x:>${ST_NEW:x},x0
cmp x0,a
jeq @st_live_hit
move x:>${ST_OLD:x},x0
cmp x0,a
jne @st_live_next
st_live_hit:
move #>$1,a
move a1,x:>${ST_LIVE:x}
jsr @cf_load_pending_fm
move x:>${ST_LANE:x},a
asl #5,a,a
add #>$5400,a
move a1,r5
move r5,r3
jsr @fm_note_clear_done
clr a
move a1,x:>${ST_LIVE:x}
st_live_next:
move x:>${ST_LANE:x},a
add #>$1,a
move a1,x:>${ST_LANE:x}
cmp #>$4,a
jne @st_live_lane
rts
; QUERY (y1 = 0xA0D000 | q, y0 = argument). q 4: the factory record words of slot | part << 8; every other request answers zero.
st_query:
move x:>$4d03,a
add #>$1,a
and #>$ffffff,a
move a1,x1
move x1,x:>${REPLY_BEGIN:x}
move y1,a
and #>$ff,a
move a1,a
move a1,x:>${REPLY_TAG:x}
cmp #>$4,a
jne @st_query_zero
move y0,a
and #>$fffcc0,a
move a1,a
tst a
jne @st_query_zero
move y0,a
and #>$3f,a
move a1,x0
asl #4,a,a
add x0,a
add x0,a
add x0,a
add #>@fm2_presets,a
move a1,r7
move y0,a
lsr #8,a
and #>$3,a
move a1,x0
asl #2,a,a
add x0,a
move r7,b
add b,a
move a1,r6
nop
move p:(r6)+,a
move a1,x:>${REPLY_ANSWER:x}
move p:(r6)+,a
move a1,x:>${REPLY_ANSWER + 1:x}
move p:(r6)+,a
move a1,x:>${REPLY_ANSWER + 2:x}
move p:(r6)+,a
move a1,x:>${REPLY_ANSWER + 3:x}
move p:(r6)+,a
move x0,b
cmp #>$3,b
jne @st_query_last
move p:(r7),a
st_query_last:
move a1,x:>${REPLY_ANSWER + 4:x}
jmp @st_query_end
st_query_zero:
clr a
move a1,x:>${REPLY_ANSWER:x}
move a1,x:>${REPLY_ANSWER + 1:x}
move a1,x:>${REPLY_ANSWER + 2:x}
move a1,x:>${REPLY_ANSWER + 3:x}
move a1,x:>${REPLY_ANSWER + 4:x}
st_query_end:
move x1,x:>${REPLY_END:x}
rts
''')
    return ''.join(s)


def copy_offsets_asm(direction):
    """The eight index offsets between record.OFFSETS and the voice's slot of the latch ST_OFFS (r0 = the lane record)."""
    a = f'''move r0,a
sub #>$4e00,a
lsr #4,a
asl #3,a,a
add #>${ST_OFFS:x},a
move a1,r4
move #>${record.OFFSETS:x},r6
nop
'''
    if direction == 'save':
        body = 'move x:(r6)+,a\nmove a1,x:(r4)+\n' * 8
    else:
        body = 'move x:(r4)+,a\nmove a1,x:(r6)+\n' * 8
    return a + body


def store_text(text):
    """record engine -> the store engine."""
    rep = record.replace_once
    # --- unpack source: the store record bound to the slot, else the factory record in P
    start, end = text.index('ru_split:\n'), text.index('; ru_head:')
    c, r, s = record.COUNT, record.R_BASE, record.S_BASE
    split = f'''ru_split:
move x:>$530e,x0
move #>${Y_STORE:x},r4
move #>${RECORDS:x},b
ru_scan:
move y:(r4),a
lsr #16,a
move a1,a
cmp x0,a
jeq @ru_from_store
lua (r4+$14),r4
sub #>$1,b
jne @ru_scan
move x0,a
asl #4,a,a
add x0,a
add x0,a
add x0,a
add #>@fm2_presets,a
move a1,r6
move #>${record.RECORD_WORDS:x},a
move a1,x:>${c:x}
move #>${r:x},r4
ru_split_loop:
move p:(r6)+,a
move a1,x0
lsr #16,a
move a1,x:(r4)+
move x0,a
lsr #8,a
and #>$ff,a
move a1,x:(r4)+
move x0,a
and #>$ff,a
move a1,x:(r4)+
move x:>${c:x},a
sub #>$1,a
move a1,x:>${c:x}
jne @ru_split_loop
rts
ru_from_store:
move r4,r6
move #>${record.RECORD_WORDS:x},a
move a1,x:>${c:x}
move #>${r:x},r4
ru_split_store:
move y:(r6)+,a
move a1,x0
lsr #16,a
move a1,x:(r4)+
move x0,a
lsr #8,a
and #>$ff,a
move a1,x:(r4)+
move x0,a
and #>$ff,a
move a1,x:(r4)+
move x:>${c:x},a
sub #>$1,a
move a1,x:>${c:x}
jne @ru_split_store
rts
'''
    text = text[:start] + split + text[end:]
    # --- the index offsets: computed at the ONSET and kept per voice, loaded again when a sounding voice is re-applied
    text = record.replace_once(text, f'ru_head:\nclr a\nmove a1,x:>${record.MAXREL:x}\n',
                               f'ru_head:\nclr a\nmove a1,x:>${record.MAXREL:x}\nmove x:>${ST_LIVE:x},a\ntst a\njne @ru_off_load\n')
    text = record.replace_once(text, f'move a1,x:>${record.OFFSETS + 6:x}\nmove x:>${record.R_BASE + 53:x},a\nand #>$7,a\n',
                               f'move a1,x:>${record.OFFSETS + 6:x}\n' + copy_offsets_asm('save') + 'jmp @ru_off_done\nru_off_load:\n'
                               + copy_offsets_asm('load') + f'ru_off_done:\nmove x:>${record.R_BASE + 53:x},a\nand #>$7,a\n')
    # --- note start: LFO word kept per voice (a running LFO is not restarted by an edit that leaves it alone)
    text = rep(text, 'jsr @preset_lfo\nclr a\nmove a1,x:>$5804\n', f'''move a1,y1
move r5,b
sub #>$5400,b
lsr #5,b
add #>${ST_LFOW:x},b
move b1,r4
nop
move x:(r4),b
move y1,x:(r4)
move x:>${ST_LIVE:x},x0
jclr #0,x0,>@pl_run
cmp y1,b
jeq @pl_skip
pl_run:
move y1,a
jsr @preset_lfo
pl_skip:
clr a
move a1,x:>$5804
''')
    # --- the LFO test of preset_lfo: a delay index of 16 or more sets bit 23 of the word and the sign extension of A made every later AND look
    # non-zero, so a record with a delay and no destination (or no depth) started an LFO that does nothing; the sound page can make such a record
    text = rep(text, 'move x1,a\nlsr #14,a\nand #>$7,a\ntst a\njeq @preset_lfo_done\n', 'move x1,a\nlsr #14,a\nand #>$7,a\nmove a1,a\ntst a\njeq @preset_lfo_done\n')
    text = rep(text, 'move x1,a\nlsr #7,a\nand #>$7f,a\ntst a\njeq @preset_lfo_done\n', 'move x1,a\nlsr #7,a\nand #>$7f,a\nmove a1,a\ntst a\njeq @preset_lfo_done\n')
    # --- operator envelope: in a live re-apply the value, stage and history continue, the rates change, a sustaining operator takes the new floor
    text = rep(text, 'move x:(r6)+,y0\nclr b\nmove b1,x:(r7)\nmove y0,a\ntst a\njge @preset_env_s\nmove #>$1,b\npreset_env_s:\nmove b1,x:(r7+$1)\nmove y0,a\n',
               f'move x:(r6)+,y0\nmove x:>${ST_LIVE:x},x0\njset #0,x0,>@preset_env_steps\nclr b\nmove b1,x:(r7)\nmove y0,a\ntst a\njge @preset_env_s\nmove #>$1,b\npreset_env_s:\nmove b1,x:(r7+$1)\npreset_env_steps:\nmove y0,a\n')
    text = rep(text, 'move x:(r2),a\nmove a1,x:(r7+$4)\nmove x:(r6)+,a\n',
               f'move x:(r2),a\nmove a1,x:(r7+$4)\nmove x:>${ST_LIVE:x},x0\njclr #0,x0,>@preset_env_floor_done\nmove x:(r7+$1),b\ncmp #>$4,b\njne @preset_env_floor_done\nmove a1,x:(r7)\npreset_env_floor_done:\nmove x:(r6)+,a\n')
    # --- fm_note_start: a live re-apply keeps the phases, the live feedback amount and the feedback smoothing state of the voice
    text = rep(text, 'jsr @record_gate\nfm_increments_ready:\n',
               f'jsr @record_gate\nmove x:>${ST_LIVE:x},x0\njset #0,x0,>@fm_phase_keep\nfm_increments_ready:\n')
    text = rep(text, 'move b1,x:(r5+$6)\nmove b0,x:(r5+$7)\nmove x:>$5303,x0\n', 'move b1,x:(r5+$6)\nmove b0,x:(r5+$7)\nfm_phase_keep:\nmove x:>$5303,x0\n')
    text = rep(text, '''asl #23,a,a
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
''', f'''asl #23,a,a
move a1,x1
; FM 3.0.x: the preset feedback stays in X:5780 + v and is added to the live amount of the voice by the render.
move r5,a
sub #>$5400,a
lsr #5,a
add #>$5780,a
move a1,r4
nop
move x1,a
move a1,x:(r4)
move x:>${ST_LIVE:x},x0
jset #0,x0,>@fm_live_kept
jsr @live_init
fm_live_kept:
''')
    # --- block: the dirty record is applied after the note handoff
    text = rep(text, 'block_render:\njsr @d_handoff\n', 'block_render:\njsr @d_handoff\njsr @st_live\n')
    # --- reset
    text = rep(text, 'fm_reset_globals_done:\n', 'fm_reset_globals_done:\njsr @st_reset\n')
    text = rep(text, f'do #>${record.SCRATCH[1] - 0x5300:x},>@fm_reset_globals_done', f'do #>${ST_END - 0x5300:x},>@fm_reset_globals_done')
    # --- PARAM ids 12..255, QUERY, capabilities
    text = rep(text, 'cmp #>$c,a\njge @d_fallback\nmove a1,x1\nmove #>$ffff80,b\n', 'cmp #>$c,a\njge @st_param\nmove a1,x1\nmove #>$ffff80,b\n')
    text = rep(text, 'move y1,a\ncmp #>$a03000,a\njeq @d_alloff\nrts\n',
               'move y1,a\ncmp #>$a03000,a\njeq @d_alloff\nmove y1,a\nand #>$ffff00,a\nmove a1,a\ncmp #>$a0d000,a\njeq @st_query\nrts\n')
    text = rep(text, 'move #>$1,a\nmove a1,x:>$4e94\n', f'move #>${CAPABILITIES:x},a\nmove a1,x:>$4e94\n')
    # --- the routines, before the end of the code like the unpack
    return rep(text, 'fm2_code_end:\n', store_asm() + 'fm2_code_end:\n')


def extend_maps(build):
    """The named data map of a store build (idempotent): the store, the dirty and live words, the latched offsets."""
    build.Y_MAP['FM3 stage 2: the sound store, 7 records x stride 20'] = (Y_STORE, Y_STORE_END)
    build.X_MAP['FM3 stage 2: dirty flags, last applied slots, live flag, lane, latched offsets, LFO words'] = (ST_DIRTY, ST_END - 1)
