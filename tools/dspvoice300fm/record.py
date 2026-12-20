# SPDX-License-Identifier: MIT
"""FM 3.0.0 stage 1: the sound record (56 bytes, 19 P words) and the engine source that unpacks it at note start.

A sound is one record (design DESIGN.md section 4.2). In P it is packed big-endian, three bytes to a word, the last byte 0:

  byte 0                    record format 1
  1 + 8 k .. 8 + 8 k        operator k (0..3; operator 3 carries the feedback): level, attack, decay, sustain, release 0..127,
                            ratio coarse 0..31, ratio fine 0..63, detune 0..63 (32 none), the order of the knobs of the sound page
  33 .. 40                  voice: feedback 0..127, velocity to brightness 0..15, LFO rate, LFO depth, LFO delay 0..31, 0, 0, 0
  41 + 3 k .. 43 + 3 k      operator bank word of k (24 bit, little endian as the firmware keeps a bank word, minor2/DESIGN.md 4.3: the first
                            byte holds bits 0..7): bits 0..2 velocity sensitivity, bits 3..4 key scaling, bytes 42 + 3 k and 43 + 3 k zero
  53 .. 55                  voice bank word, little endian: bits 0..2 algorithm, bits 3..4 LFO wave, bits 5..7 LFO to pitch, brightness,
                            volume (byte 53), bytes 54 and 55 zero

At note start the engine unpacks the record into the 32 preset words of tables.py (X:5380..539F), after which the preset
path of FM 2.x/FM 3.0.x runs unchanged. Relative macros enter here: the attack, decay, sustain index of every carrier move by
(macro - 64) for the macros 2, 3, 4, every modulator's by the FM page knobs (sources 9, 10, 11), the release index of every
operator by macro 5. Every operator has an envelope. The voice stage is a gate: attack one block, sustain full, release the
release factor of the longest active carrier release.

record_text() turns engine.asm (the preset engine, which `run.py` without --record still verifies against FM 1.0.0) into the
record engine: exact-once replacements, then the unpack routines before fm2_code_end. All of the new routines are leaf
routines called from preset_apply and fm_note_start: no nesting, no DO loop (static stack depth stays 10 of 11).
"""
from dspvoice300fm import tables

RECORD_BYTES = 56
RECORD_WORDS = 19
FORMAT = 1
# X data map of the unpack (free words outside every named range of build.X_MAP)
R_BASE = 0x5340            # 57 words: the record bytes, one per word
S_BASE = 0x5380            # 32 words: the preset words
OFFSETS = 0x53A0           # carrier A, D, S, R then modulator A, D, S, R: signed index offsets
FLAGS = 0x53A9             # four words: offset set address of operator k
MAXREL = 0x53B0            # largest release index of the active carriers
COUNT = 0x53B1             # words of the P record still to split (an address would differ between the two origins)
SCRATCH = (0x5340, 0x53B2)  # [begin, end) of the whole scratch area
NEUTRAL = 64


# ------------------------------------------------------------------ record bytes
def field_ranges():
    r = {0: (1, 1)}
    for k in range(4):
        b = 1 + 8 * k
        r.update({b: (0, 127), b + 1: (0, 127), b + 2: (0, 127), b + 3: (0, 127), b + 4: (0, 127), b + 5: (0, 31),
                  b + 6: (0, 63), b + 7: (0, 63)})
    r.update({33: (0, 127), 34: (0, 15), 35: (0, 127), 36: (0, 127), 37: (0, 31), 38: (0, 0), 39: (0, 0), 40: (0, 0)})
    for k in range(4):
        r.update({41 + 3 * k: (0, 31), 42 + 3 * k: (0, 0), 43 + 3 * k: (0, 0)})
    r.update({53: (0, 255), 54: (0, 0), 55: (0, 0)})
    return r


def check_record(rec):
    rec = bytes(rec)
    if len(rec) != RECORD_BYTES:
        raise ValueError('a record has 56 bytes')
    for pos, (lo, hi) in field_ranges().items():
        if not lo <= rec[pos] <= hi:
            raise ValueError(f'record byte {pos} = {rec[pos]} outside {lo}..{hi}')
    return rec


def make_record(algorithm, ops, feedback=0, vel=0, lfo=(0, 0, 0, 0, 0)):
    """ops: four dicts (level, coarse, fine, detune, attack, decay, sustain, release, vs, ks); lfo: (rate, depth, delay, wave,
    destination bits: 1 pitch, 2 brightness, 4 volume)."""
    rate, depth, delay, wave, dest = lfo
    b = bytearray(RECORD_BYTES)
    b[0] = FORMAT
    for k, o in enumerate(ops):
        b[1 + 8 * k:9 + 8 * k] = bytes([o['level'], o['attack'], o['decay'], o['sustain'], o['release'], o['coarse'], o['fine'],
                                        o['detune']])
        b[41 + 3 * k] = o.get('vs', 0) | o.get('ks', 0) << 3
    b[33], b[34], b[35], b[36], b[37] = feedback, vel, rate, depth, delay
    b[53] = algorithm | wave << 3 | dest << 5
    return check_record(b)


def worst_record():
    """The cycle test sound (slot 63 of the bank 'record64w'): connection 5 (3 > (2, 1, 0), the most work per block of the eight),
    envelopes running on every operator (attack 0, slowest decay to floor 0), the top ratio with the largest detune (the overflow path
    at note start), key scaling 3 and velocity sensitivity 7 on every operator, velocity to brightness 15, feedback 127, the LFO on
    pitch, brightness and volume with sample and hold at 25 Hz."""
    op = dict(level=127, coarse=31, fine=63, detune=63, attack=0, decay=127, sustain=0, release=127, vs=7, ks=3)
    ops = [dict(op, release=100) for _ in range(3)] + [op]         # the modulator's release is the largest: the carriers' decide the gate
    return make_record(5, ops, feedback=127, vel=15, lfo=(100, 127, 0, 3, 7))


def pack(rec):
    rec = check_record(rec) + b'\0'
    return [int.from_bytes(rec[i:i + 3], 'big') for i in range(0, 57, 3)]


def unpack_words(words):
    raw = b''.join(w.to_bytes(3, 'big') for w in words)
    return raw[:RECORD_BYTES]


# ------------------------------------------------------------------ model of the engine unpack
def clamp7(v):
    return max(0, min(127, v))


def offsets(macros=None, mod=None):
    """(carrier, modulator) offset sets from the raw macro values: macros = raw sources 1..4, mod = raw sources 9..11."""
    m = list(macros or (NEUTRAL,) * 4)
    q = list(mod or (NEUTRAL,) * 3)
    return (m[0] - 64, m[1] - 64, m[2] - 64, m[3] - 64), (q[0] - 64, q[1] - 64, q[2] - 64, m[3] - 64)


def expand(rec, macros=None, mod=None):
    """The 32 preset words and the largest active carrier release index, as the engine unpack makes them."""
    rec = check_record(rec)
    carrier, modulator = offsets(macros, mod)
    algorithm = rec[53] & 7
    routing = tables.ALGORITHMS[algorithm]
    w = [0] * 32
    w[0] = algorithm | rec[34] << 3
    w[1] = rec[33]
    w[3] = rec[35] | rec[36] << 7 | (rec[53] >> 5) << 14 | (rec[53] >> 3 & 3) << 17 | rec[37] << 19
    linear = [(i * tables.MAX + 63) // 127 for i in range(128)]
    maxrel = 0
    for k in range(4):
        b = 1 + 8 * k
        off = carrier if routing[k] & tables.CARRIER else modulator
        bank = rec[41 + 3 * k]
        w[4 + 4 * k] = linear[rec[b]]
        w[5 + 4 * k] = (rec[b + 6] | rec[b + 5] << 6 | ((rec[b + 7] ^ 0x20) & 0x3F) << 11 | (bank >> 3 & 3) << 17
                        | (bank & 7) << 19)
        a, d, s, r = (clamp7(rec[b + 1 + j] + off[j]) for j in range(4))
        w[6 + 4 * k] = a | d << 7 | s << 14 | 1 << 23
        w[7 + 4 * k] = r
        if routing[k] & tables.CARRIER and rec[b]:
            maxrel = max(maxrel, r)
    return w, maxrel


# ------------------------------------------------------------------ engine source
def clamp_asm(tag):
    return (f'tst a\njge @{tag}_pos\nclr a\njmp @{tag}_end\n{tag}_pos:\ncmp #>$7f,a\njle @{tag}_end\nmove #>$7f,a\n{tag}_end:\n')


def unpack_asm():
    """record_unpack: slot X:530E -> X:5340 (bytes), X:5380 (preset words). Three leaf subroutines, no DO loop, no nesting."""
    r = lambda n: R_BASE + n       # noqa: E731
    s = lambda n: S_BASE + n       # noqa: E731
    o = []
    add = o.append
    add(f'''
; ---- FM 3.0.0 stage 1: the sound record. ru_split: the 19 P words of the slot (X:530E) become 57 bytes in X:5340.. one per word.
ru_split:
move x:>$530e,a
move a1,x0
asl #4,a,a
add x0,a
add x0,a
add x0,a
add #>@fm2_presets,a
move a1,r6
move #>${RECORD_WORDS:x},a
move a1,x:>${COUNT:x}
move #>${R_BASE:x},r4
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
move x:>${COUNT:x},a
sub #>$1,a
move a1,x:>${COUNT:x}
jne @ru_split_loop
rts
; ru_head: the index offsets, preset words 0..3 and the offset set of each operator.
; Carriers: macros 2..5 as latched at the ONSET (voice words +B..+E); modulators: sources 9, 10, 11 (pending X:5810 + 4 lane)
; and macro 5. Offset = raw - 64.
ru_head:
clr a
move a1,x:>${MAXREL:x}
move x:(r0+$b),a
sub #>$40,a
move a1,x:>${OFFSETS:x}
move x:(r0+$c),a
sub #>$40,a
move a1,x:>${OFFSETS + 1:x}
move x:(r0+$d),a
sub #>$40,a
move a1,x:>${OFFSETS + 2:x}
move x:(r0+$e),a
sub #>$40,a
move a1,x:>${OFFSETS + 3:x}
move a1,x:>${OFFSETS + 7:x}
move r0,a
sub #>$4e00,a
lsr #4,a
asl #2,a,a
add #>$5810,a
move a1,r4
nop
move x:(r4)+,a
sub #>$40,a
move a1,x:>${OFFSETS + 4:x}
move x:(r4)+,a
sub #>$40,a
move a1,x:>${OFFSETS + 5:x}
move x:(r4)+,a
sub #>$40,a
move a1,x:>${OFFSETS + 6:x}
move x:>${r(53):x},a
and #>$7,a
move a1,x1
move x:>${r(34):x},a
asl #3,a,a
or x1,a
move a1,x:>${s(0):x}
move x:>${r(33):x},a
move a1,x:>${s(1):x}
clr a
move a1,x:>${s(2):x}
move x:>${r(35):x},a
move a1,x1
move x:>${r(36):x},a
asl #7,a,a
or x1,a
move a1,x1
move x:>${r(53):x},a
lsr #5,a
and #>$7,a
asl #14,a,a
or x1,a
move a1,x1
move x:>${r(53):x},a
lsr #3,a
and #>$3,a
asl #17,a,a
or x1,a
move a1,x1
move x:>${r(37):x},a
asl #19,a,a
or x1,a
move a1,x:>${s(3):x}
move x:>${s(0):x},a
and #>$7,a
asl #2,a,a
add #>@fm2_algs,a
move a1,r6
move #>${FLAGS:x},r4
nop
''')
    for k in range(4):                      # the carrier flag (bit 8 of the routing word) selects the offset set
        add(f'''move p:(r6)+,a
lsr #8,a
and #>$1,a
asl #2,a,a
move a1,x0
move #>${OFFSETS + 4:x},a
sub x0,a
move a1,x:(r4)+
''')
    add('rts\n')
    add(f'''; ru_ops: the four operators, four words each at X:5384.. (level, ratio word, envelope word, release word).
ru_ops:
move #>${r(1):x},r2
move #>${s(4):x},r3
move #>${r(41):x},r7
ru_ops_loop:
move r3,a
sub #>${s(4):x},a
lsr #2,a
add #>${FLAGS:x},a
move a1,r4
nop
move x:(r4),a
move a1,r4
move x:(r2)+,a
move a1,y0
add #>$5700,a
move a1,r6
nop
move x:(r6),a
move a1,x:(r3)+
move x:(r2+$4),a
asl #6,a,a
move a1,x1
move x:(r2+$5),a
or x1,a
move a1,x1
move x:(r2+$6),a
eor #>$20,a
asl #11,a,a
or x1,a
move a1,x1
move x:(r7),a
lua (r7+$3),r7
move a1,y1
and #>$7,a
asl #19,a,a
or x1,a
move a1,x1
move y1,a
lsr #3,a
and #>$3,a
asl #17,a,a
or x1,a
move a1,x:(r3)+
move x:(r2)+,a
move x:(r4),x0
add x0,a
{clamp_asm('ru_a')}move a1,x1
move x:(r2)+,a
move x:(r4+$1),x0
add x0,a
{clamp_asm('ru_d')}asl #7,a,a
or x1,a
move a1,x1
move x:(r2)+,a
move x:(r4+$2),x0
add x0,a
{clamp_asm('ru_s')}asl #14,a,a
or x1,a
or #>$800000,a
move a1,x:(r3)+
move x:(r2)+,a
lua (r2+$3),r2
move x:(r4+$3),x0
add x0,a
{clamp_asm('ru_r')}move a1,x:(r3)+
move r4,b
cmp #>${OFFSETS:x},b
jne @ru_ops_next
move y0,b
tst b
jeq @ru_ops_next
move x:>${MAXREL:x},b
cmp b,a
jle @ru_ops_next
move a1,x:>${MAXREL:x}
ru_ops_next:
move r3,a
cmp #>${s(20):x},a
jne @ru_ops_loop
rts
; record_gate: the voice stage is a gate (attack one block, sustain full, release of the longest active carrier release).
record_gate:
move #>$7fffff,a
move a1,x:(r0+$b)
move a1,x:(r0+$d)
move x:>${MAXREL:x},a
add #>$5180,a
move a1,r4
nop
move x:(r4),a
move a1,x:(r0+$e)
rts
''')
    return ''.join(o)


# ------------------------------------------------------------------ the engine text
def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'record patch site not found exactly once: {old[:60]!r} x{text.count(old)}')
    return text.replace(old, new)


def record_text(text):
    """engine.asm -> the record engine."""
    # preset_apply reads the unpacked words from X
    head = 'preset_apply:\nmove x:>$530e,a\nasl #5,a,a\nadd #>@fm2_presets,a\nmove a1,r6\nnop\n'
    text = replace_once(text, head, f'preset_apply:\njsr @ru_split\njsr @ru_head\njsr @ru_ops\nmove #>${S_BASE:x},r6\nnop\n')
    start, end = text.index('preset_apply:\n'), text.index('candidate_zero_cap:\n')
    body = text[start:end]
    count = body.count('move p:(r6)+,')
    if count != 8:
        raise ValueError(f'preset reads: {count}')
    text = text[:start] + body.replace('move p:(r6)+,', 'move x:(r6)+,') + text[end:]
    # gate after the preset
    text = replace_once(text, 'jsr @preset_apply\nfm_increments_ready:', 'jsr @preset_apply\njsr @record_gate\nfm_increments_ready:')
    # macros: raw values latched (the voice words +B..+E hold the raw macros 2..5 until record_gate overwrites them)
    text = replace_once(text, '''apply_env_ad:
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
rts''', '''apply_env_ad:
move x:>$5b01,a
move a1,x:>$4e80
move x:>$5b02,a
move a1,x:>$4e81
rts''')
    text = replace_once(text, '''apply_env_sr:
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
rts''', '''apply_env_sr:
move x:>$5b03,a
move a1,x:>$4e82
move x:>$5b04,a
move a1,x:>$4e83
rts''')
    text = replace_once(text, '''apply_mod:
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
rts''', '''apply_mod:
move x:>$5b09,a
move a1,x:>$5800
move x:>$5b0a,a
move a1,x:>$5801
move x:>$5b0b,a
move a1,x:>$5802
rts''')
    # reset state: every relative macro at its centre
    text = replace_once(text, '''move #>$88889,a
move a1,x:>$4e80
move #>$7fb4b6,a
move a1,x:>$4e81
move #>$408102,a
move a1,x:>$4e82
move #>$16fa5e,a
move a1,x:>$4e83''', '''move #>$40,a
move a1,x:>$4e80
move a1,x:>$4e81
move a1,x:>$4e82
move a1,x:>$4e83''')
    text = replace_once(text, '''move #>$40,a
move a1,x:>$5b02
move a1,x:>$5b03
move a1,x:>$5b0a
move #>$7f,a
move a1,x:>$5b06
move a1,x:>$5b0b
rts''', '''move #>$40,a
move a1,x:>$5b00
move a1,x:>$5b01
move a1,x:>$5b02
move a1,x:>$5b03
move a1,x:>$5b04
move a1,x:>$5b05
move a1,x:>$5b09
move a1,x:>$5b0a
move a1,x:>$5b0b
move #>$7f,a
move a1,x:>$5b06
move #>$400000,a
move a1,x:>$5300
move a1,x:>$5301
rts''')
    text = replace_once(text, '''move #>$88889,a
move a1,x:>$5800
move #>$7fb4b6,a
move a1,x:>$5801
move #>$7fffff,a
move a1,x:>$5802''', '''move #>$40,a
move a1,x:>$5800
move a1,x:>$5801
move a1,x:>$5802''')
    text = replace_once(text, 'do #>$28,>@fm_reset_globals_done', f'do #>${SCRATCH[1] - 0x5300:x},>@fm_reset_globals_done')
    # macro 1: feedback offset, signed; the sums are limited at both ends
    text = replace_once(text, 'apply_fb:\nmove x:>$5b00,x0\n', 'apply_fb:\nmove x:>$5b00,a\nsub #>$40,a\nmove a1,x0\n')
    text = replace_once(text, 'move n6,a\nadd x0,a\ncmp #>$7fffff,a\njle @fm_op3_fb_sum', 'move n6,a\nadd x0,a\ntst a\njge @fm_op3_fb_pos\nclr a\nfm_op3_fb_pos:\ncmp #>$7fffff,a\njle @fm_op3_fb_sum')
    text = replace_once(text, 'move n6,x0\nadd x0,a\ncmp #>$7fffff,a\njle @fm_op3_g_sum', 'move n6,x0\nadd x0,a\ntst a\njge @fm_op3_g_pos\nclr a\nfm_op3_g_pos:\ncmp #>$7fffff,a\njle @fm_op3_g_sum')
    # macro 6: brightness. Ramp 0.5 is the sound as made; the modulator passes shift by two, so 127 is twice the depth.
    text = replace_once(text, 'and #>$7f,a\nadd #>$5700,a\nmove a1,r1\nnop\nmove x:(r1),a\nmove a1,x:>$5300\n', 'and #>$7f,a\nlsl #16,a\nmove a1,x:>$5300\n')
    text = replace_once(text, 'asl a y:(r5),b\nadd a,b\nmove b1,x1\nlsr #14,b', 'asl #2,a,a\nmove y:(r5),b\nadd a,b\nmove b1,x1\nlsr #14,b')
    # the voice modulator envelope is gone (it was unity): the modulators have their own envelopes
    start, end = text.index('me_note_start:\n'), text.index('filter_reset:\n')
    text = text[:start] + text[end:]
    text = replace_once(text, 'jsr @me_note_start\n', '')
    text = replace_once(text, 'jsr @me_prepare\n', '')
    return replace_once(text, 'fm2_code_end:', unpack_asm() + 'fm2_code_end:')
