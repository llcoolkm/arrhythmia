# SPDX-License-Identifier: MIT
"""Own FM table generators and the generated P table layout of the FM 2.0 port.

The arithmetic is copied unchanged from the repository's own generators
tools/dspvoice206/tables.py (VERSION 206 envelope/sine/filter/depth/ratio
tables) and tools/dspvoice207/tables.py (VERSION 207 attack, release and
32-point cosine weights). The complete digests refuse arithmetic drift. No
firmware, sampled data, msfa or Yamaha table is included.

TABLE_SYMBOLS names every P location the engine source addresses. The builder
emits them as labels inside the table placeholder, so every P table reference
of the engine is a generated symbol, never a numeric operand.
"""
from decimal import Decimal, ROUND_HALF_UP, localcontext
from fractions import Fraction
import hashlib
import math

FS = 48046.875
Q23 = 1 << 23
MAX = Q23 - 1
WORDS = 1089            # the 1,217 logical words of FM 1.0.0 without the second copy of the linear table
LOGICAL_WORDS = 1217
TABLE_SHA256 = '7983e39f6a9381887a8d909d2a3b39f6dd7865a13d6433dda0ebae0805095fc4'    # the 1,217 logical words
PACKED_SHA256 = '1df82abc859ba6d60d4457526c8db86c383775b7cb9b51629a63aabf07f801e0'
TABLE206_SHA256 = 'b3e5dc3efea197b0db27a7bb09b78a892e539bb771d9595b7ba7fabf08bea03c'
ATTACK_SHA256 = 'e8666e762d26ff083e4d5b5a499c36704a998137375b9862b26b9f360381bbda'
RELEASE_SHA256 = '4a611d66e1302575478de24ce0b8061934060941f017c303e2169b9af1b40672'
COSINE_SHA256 = '4b5ec61f443a566f4025bd8cab6dfbb869c35f0de4ba1e6c9750f92eeaf44b99'
ENTRY_SAMPLES = 288
ROTATION_C, ROTATION_S = 8388108, 91503
# Ratios are stored as twice the frequency ratio, allowing half-integers.
BANKS = (
    ('Unity', (2, 2, 2, 2)), ('Brass', (2, 4, 2, 6)),
    ('Warm', (2, 2, 4, 4)), ('Bright', (2, 4, 6, 8)),
    ('Hollow', (2, 6, 10, 14)), ('Octaves', (2, 4, 4, 4)),
    ('Organ', (2, 4, 8, 16)), ('Fifths', (2, 3, 4, 6)),
    ('Bell', (2, 5, 7, 11)), ('Metal', (2, 7, 10, 13)),
    ('Chime', (2, 9, 13, 17)), ('Sub', (2, 1, 4, 6)),
    ('Frost', (2, 1, 4, 3)), ('Wood', (2, 6, 6, 2)),
    ('Deep bell', (2, 11, 16, 23)), ('High metal', (2, 16, 24, 32)),
)
# Region offsets inside the 1217 resident words (VERSION 206 layout order).
REGIONS = (('attack', 0, 128), ('decay', 128, 128), ('sustain', 256, 128),
           ('release', 384, 128), ('sine', 512, 257), ('cutoff', 769, 128),
           ('resonance', 897, 128), ('depth', 1025, 128), ('ratio', 1153, 64))
# Engine-addressed P symbols: name -> word offset in the resident table.
TABLE_SYMBOLS = {
    'fm2_tbl_ad': 0,          # attack+decay, 256 words copied to X:5000
    'fm2_tbl_sustain': 256,   # copied to X:5100
    'fm2_tbl_release': 384,   # copied to X:5180
    'fm2_tbl_sine': 512,      # 257-word quarter wave, copied to Y:3400
    'fm2_tbl_sine_1': 513,    # second quadrant source, read upward
    'fm2_tbl_sine_ff': 767,   # first/third quadrant mirror, read downward
    'fm2_tbl_tone': 769,      # cutoff+resonance, 256 words copied to X:5500
    'fm2_tbl_depth': 256,     # copied to X:5700: the same 128 words as the sustain table (FM 3.0.x A1)
    'fm2_tbl_ratio': 1025,    # sixteen ratio banks, read by study_increments
}
COSINE_SYMBOL = 'release_cosine_weights'
COSINE_WORDS = 32


def digest(words):
    return hashlib.sha256(b''.join(x.to_bytes(3, 'big') for x in words)).hexdigest()


def envelope_tables():
    """VERSION 206 attack/decay/sustain/release coefficients, each 128 words."""
    def nearest(x):
        return int(x.to_integral_value(rounding=ROUND_HALF_UP))
    with localcontext() as context:
        context.prec = 70
        fs = Decimal('48046.875')
        attack = [nearest(Decimal(MAX) / (Decimal(3) *
                  ((Decimal(2)*fs/32/3) ** (Decimal(i)/127)))) for i in range(128)]
        attack[0] = 0x2AAAAB
        decay = []
        for i in range(128):
            seconds = (Decimal('0.05') * Decimal(40) ** (Decimal(i)/64) if i <= 64
                       else Decimal(2) * Decimal(4) ** (Decimal(i-64)/63))
            decay.append(nearest(Decimal(Q23) * Decimal(10) **
                                 (-Decimal(3)*32/(seconds*fs))))
    sustain = [(i*MAX+63)//127 for i in range(128)]
    release = [round(Q23*10**(-3*32/(FS*.005*1600**(i/127)))) for i in range(128)]
    return attack, decay, sustain, release


def table206():
    """The VERSION 206 resident words; refuse arithmetic drift."""
    attack, decay, sustain, release = envelope_tables()
    sine = [round(MAX*math.sin(2*math.pi*i/1024)) for i in range(257)]
    cutoff = [round(Q23*math.tan(math.pi*(20*1000**(min(i, 126)/126))/FS)/4)
              for i in range(128)]
    low = math.sqrt(.5)
    resonance = [round(Q23/(2*(low*(4/low)**(i/127)))) for i in range(128)]
    depth = [(MAX*i+63)//127 for i in range(128)]
    ratio = [n for _, bank in BANKS for n in bank]
    words = attack + decay + sustain + release + sine + cutoff + resonance + depth + ratio
    if len(words) != LOGICAL_WORDS or any(not 0 <= word <= 0xFFFFFF for word in words):
        raise ValueError('VERSION206 resident table layout/range changed')
    if digest(words) != TABLE206_SHA256:
        raise ValueError('VERSION206 resident table arithmetic drift')
    return words


def attack_table():
    """VERSION 207 linear attack: 10 ms floor, 8 s upper endpoint; block quantized."""
    result = []
    for i in range(128):
        seconds = (Fraction(10, 1000) + Fraction(1990, 1000)*Fraction(i, 127)**2
                   + 6*max(Fraction(0), Fraction(i-64, 63))**2)
        blocks = max(3, round(seconds*Fraction(48046875, 1000)/32))
        result.append((MAX+blocks-1)//blocks)
    if digest(result) != ATTACK_SHA256:
        raise ValueError('VERSION207 attack arithmetic drift')
    return result


def entry_rates():
    """Exact integer cosine-rate rotation used by the release entry."""
    c, s = MAX, 0
    rates = []
    for _ in range(ENTRY_SAMPLES):
        rates.append((MAX-c)//2)
        c, s = ((c*ROTATION_C-s*ROTATION_S+Q23//2)//Q23,
                (s*ROTATION_C+c*ROTATION_S+Q23//2)//Q23)
    return rates


def release_table():
    """VERSION 207 D32 = 32 * Q23 * (1 - k_sample), fitted including the 288-sample entry."""
    rates = entry_rates()
    floor = .005*1600**(30/127)

    def timing(d):
        loss = sum(-math.log1p(-((d*r+Q23//2)//Q23)/(32*Q23)) for r in rates)
        return (ENTRY_SAMPLES+(math.log(1000)-loss)/(-math.log1p(-d/(32*Q23))))/FS

    result = []
    for i in range(128):
        target = floor+(8-floor)*(i/127)**2
        lo, hi = 1, MAX
        while hi-lo > 1:
            mid = (lo+hi)//2
            if timing(mid) > target:
                lo = mid
            else:
                hi = mid
        result.append(min((lo, hi), key=lambda d: abs(timing(d)-target)))
    if digest(result) != RELEASE_SHA256:
        raise ValueError('VERSION207 release arithmetic drift')
    return result


def cosine32():
    """Own 32-point cosine endpoint weights shared by release, KILL and S0."""
    result = [round(MAX*.5*(1+math.cos(math.pi*i/31))) for i in range(32)]
    result[-1] = 0
    if digest(result) != COSINE_SHA256:
        raise ValueError('VERSION207 terminal-weight arithmetic drift')
    return result


def logical_table_data():
    """The 1217 logical words of FM 1.0.0 (VERSION 207 layout), the depth table included."""
    result = table206()
    result[:128] = attack_table()
    result[384:512] = release_table()
    if len(result) != LOGICAL_WORDS or digest(result) != TABLE_SHA256:
        raise ValueError('VERSION207 resident table arithmetic drift')
    return result


def table_data():
    """The 1089 resident words: the logical table without the depth region, which is word for word the
    sustain region ((i*MAX+63)//127 in both generators); the init copy to X:5700 reads the sustain words."""
    result = logical_table_data()
    depth = REGIONS[7]
    sustain = REGIONS[2]
    if depth[0] != 'depth' or sustain[0] != 'sustain' or result[sustain[1]:sustain[1] + 128] != result[depth[1]:depth[1] + 128]:
        raise ValueError('the depth region is not the sustain region')
    result = result[:depth[1]] + result[depth[1] + 128:]
    if len(result) != WORDS or digest(result) != PACKED_SHA256:
        raise ValueError('packed resident table drift')
    return result


def placeholder_source(slots=None, bank='classic'):
    """Assembler source for the table region: labels at every symbol, one nop per word.

    The builder overlays the generated words after assembly and refuses any
    placeholder that did not assemble to a zero word.
    """
    at = {}
    for name, offset in TABLE_SYMBOLS.items():
        at.setdefault(offset, []).append(name)
    lines = ['fm2_tables_begin:']
    for offset in range(WORDS):
        lines += [f'{name}:' for name in at.get(offset, ())]
        lines.append('nop')
    lines += ['fm2_tables_end:', 'fm2_presets:']
    lines += ['nop'] * (preset_stride(bank) * preset_count(SLOTS if slots is None else slots, bank))
    if bank in STORE_BANKS:
        lines += ['fm2_vmask:'] + ['nop'] * VMASK_WORDS
    lines += ['fm2_presets_end:', 'fm2_algs:'] + ['nop'] * ALGORITHM_WORDS
    lines += ['fm2_algs_end:', 'fm2_lfo:'] + ['nop'] * len(LFO_RATES) + ['fm2_lfo_fades:'] + ['nop'] * len(LFO_FADES)
    lines += ['fm2_lfo_end:', f'{COSINE_SYMBOL}:']
    lines += ['nop'] * COSINE_WORDS
    lines.append('fm2_cosine_end:')
    return '\n'.join(lines) + '\n'


# ---------------------------------------------------------------- FM 3.0.x presets
# One preset is PRESET_STRIDE (32) words, read at note start by engine.asm preset_apply:
#   word 0  algorithm bits 0..2, velocity to depth index bits 3..6 (S = index / 16)
#   word 1  feedback 0..127 (bits 0..6)
#   words 2, 3  reserved (macro map, LFO)
#   words 4 + 4 k .. 7 + 4 k, operator k = 0..3 (0 is the carrier of serial4):
#     level word, Q23, used as it is
#     ratio word: fine bits 0..5, coarse bits 6..10 (ratio = coarse + fine / 64), detune bits 11..16 (signed, steps of
#       1/4096 of the increment), key scale bits 17..18, velocity sensitivity bits 19..21
#     envelope word: attack index bits 0..6, decay index bits 7..13, floor index bits 14..20 (the resident attack,
#       decay and sustain tables), enable bit 23
#     release word: release index bits 0..6 (the decay table)
PRESET_STRIDE = 32
# The eight 4-operator algorithms of the Yamaha OPM/OPP chips (DX100 algorithms 1..8 = connection 0..7), operators in
# the engine's numbering: op3 = M1 (feedback), op2 = C1, op1 = M2, op0 = C2. One row of four routing words per
# algorithm (operator 0..3): input mask bits 1..3 (bit j: the output of operator j modulates it), carrier flag bit 8.
CARRIER = 1 << 8
ALGORITHMS = (
    (0x02 | CARRIER, 0x04, 0x08, 0x00),                                 # 0: 3 > 2 > 1 > 0
    (0x02 | CARRIER, 0x0C, 0x00, 0x00),                                 # 1: (3 + 2) > 1 > 0
    (0x0A | CARRIER, 0x04, 0x00, 0x00),                                 # 2: (3 + (2 > 1)) > 0
    (0x06 | CARRIER, 0x00, 0x08, 0x00),                                 # 3: ((3 > 2) + 1) > 0
    (0x02 | CARRIER, 0x00, 0x08 | CARRIER, 0x00),                       # 4: (3 > 2) + (1 > 0)
    (0x08 | CARRIER, 0x08 | CARRIER, 0x08 | CARRIER, 0x00),             # 5: 3 > (2, 1, 0)
    (CARRIER, CARRIER, 0x08 | CARRIER, 0x00),                           # 6: (3 > 2) + 1 + 0
    (CARRIER, CARRIER, CARRIER, CARRIER),                               # 7: 3 + 2 + 1 + 0
)
ALGORITHM_WORDS = 4 * len(ALGORITHMS)
# LFO (preset word 3): rate index bits 0..6, depth index bits 7..13, destinations bits 14..16 (1 pitch, 2 FM depth,
# 4 amplitude), waveform bits 17..18 (0 sine, 1 triangle, 2 square, 3 sample and hold), delay index bits 19..23.
# The rate table is the phase step per block (2^24 per cycle, 1,501.46 blocks per second) for 0.1 Hz x 250^(i/127), the
# delay table the fade step per block for a fade of 64 i blocks (index 0: no delay).
LFO_RATES = [round((1 << 24) * 0.1 * 250 ** (i / 127) / (48046.875 / 32)) for i in range(128)]
LFO_FADES = [0x7FFFFF] + [0x7FFFFF // (64 * i) for i in range(1, 32)]
LFO_WORDS = len(LFO_RATES) + len(LFO_FADES)
PITCH_RANGE = 0x78000               # LFO pitch depth 1.0 is +-0.0586 of the increment (about one semitone)
CLASSIC_SLOTS = 32
SLOTS = 64                  # slots the test build accepts (the shipped build has 32 and a release bank)
TEST_PRESETS = 52           # presets stored in the test build: classic 0..31 and the test presets 32..51


def preset_op(level, ratio6=64, detune=0, keyscale=0, vsens=0, attack=0, decay=0, floor=0, release=0, enable=False):
    if not (0 <= level < 1 << 24 and 0 <= ratio6 < 2048 and -32 <= detune < 32 and 0 <= keyscale < 4
            and 0 <= vsens < 8 and all(0 <= v < 128 for v in (attack, decay, floor, release))):
        raise ValueError('preset operator field out of range')
    return [level, ratio6 | (detune & 0x3F) << 11 | keyscale << 17 | vsens << 19,
            attack | decay << 7 | floor << 14 | (1 << 23 if enable else 0), release]


def preset_lfo(rate=0, depth=0, dest=0, wave=0, delay=0):
    if not (0 <= rate < 128 and 0 <= depth < 128 and 0 <= dest < 8 and 0 <= wave < 4 and 0 <= delay < 32):
        raise ValueError('LFO field out of range')
    return rate | depth << 7 | dest << 14 | wave << 17 | delay << 19


def preset(algorithm, ops, vel_index=0, feedback=0, lfo=0):
    words = [algorithm | vel_index << 3, feedback, 0, lfo]
    for op in ops:
        words += op
    return words + [0] * (PRESET_STRIDE - len(words))


def classic_preset(slot):
    """The FM 1.0.0 sound slot as a preset: family = slot & 15 (ratios in halves), algorithm = slot >> 4;
    serial4 levels 0x7FFFFF, 0x400000, 0x080000, 0x400000; dual_stack 0x3FFFFF, 0x400000, 0x3FFFFF, 0x400000 and
    operator 2 at ratio 1."""
    algorithm, family = slot >> 4, slot & 15
    algorithm_id = 4 * algorithm                          # classic dual_stack is connection 4
    ratios = [2 * n for n in BANKS[family][1]]            # ratio words: twice the ratio times 32 = ratio * 64
    levels = (0x3FFFFF, 0x400000, 0x3FFFFF, 0x400000) if algorithm else (0x7FFFFF, 0x400000, 0x080000, 0x400000)
    ops = [preset_op(levels[k], ratio6=16 * (ratios[k] if algorithm == 0 or k != 2 else 4)) for k in range(4)]
    return preset(algorithm_id, ops)


def test_preset(slot):
    """Slots 32..63 of the test build: the FM 3.0.x fields that the classic bank leaves at zero."""
    n = slot - CLASSIC_SLOTS
    if n == 0:                                         # velocity to depth 0.75 on classic slot 0
        base = classic_preset(0)
        base[0] |= 12 << 3
        return base
    if n == 1:                                         # operator envelopes (openv scene) on classic slot 3
        base = classic_preset(3)
        for k, idx in enumerate(OPENV_INDEXES):
            if idx:
                a, d, f, r = idx
                base[4 + 4 * k + 2] = a | d << 7 | f << 14 | 1 << 23
                base[4 + 4 * k + 3] = r
        return base
    if n == 2:                                         # fractional ratios, detune, feedback 50
        ops = [preset_op(0x7FFFFF, ratio6=64), preset_op(0x400000, ratio6=2 * 64 + 16, detune=10),
               preset_op(0x300000, ratio6=48, detune=-7), preset_op(0x200000, ratio6=31 * 64 + 63, detune=31)]
        return preset(0, ops, feedback=50)
    if n == 3:                                         # every operator at the highest ratio and detune: overflow paths
        return preset(1, [preset_op(0x7FFFFF - 0x100000 * k, ratio6=2047, detune=-32 + 21 * k) for k in range(4)])
    if n == 4:                                         # key scaling and velocity sensitivity per operator
        return preset(0, [preset_op(0x7FFFFF, ratio6=64), preset_op(0x400000, ratio6=128, keyscale=2),
                          preset_op(0x300000, ratio6=192, vsens=5),
                          preset_op(0x500000, ratio6=256, keyscale=3, vsens=7)])
    if 5 <= n <= 12:                                   # the eight algorithms with four active operators (algorithms scene)
        return preset(n - 5, [preset_op(0x5A0000, ratio6=64), preset_op(0x500000, ratio6=128),
                              preset_op(0x480000, ratio6=192), preset_op(0x400000, ratio6=256)])
    if n == 14:                                        # preset feedback (algorithms scene, feedback check)
        return preset(0, [preset_op(0x5A0000, ratio6=64), preset_op(0x500000, ratio6=128),
                          preset_op(0x480000, ratio6=192), preset_op(0x400000, ratio6=64)], feedback=60)
    if 15 <= n <= 18:                                  # LFO presets (lfo scene): four waveforms, the three destinations
        lfo = {15: preset_lfo(80, 60, 1, 0, 0), 16: preset_lfo(100, 90, 2, 1, 0), 17: preset_lfo(110, 80, 4, 2, 0),
               18: preset_lfo(120, 100, 7, 3, 6)}[n]
        return preset(0, [preset_op(0x5A0000, ratio6=64), preset_op(0x500000, ratio6=128),
                          preset_op(0x480000, ratio6=192), preset_op(0x400000, ratio6=64)], lfo=lfo)
    if n == 19:                                        # slot 51, the worst-case cycle preset (four-starts, alloff-four scenes):
        # connection 5 (3 > (2, 1, 0), the most work per block of the eight), envelopes running on all four operators (attack
        # 0, slowest decay to floor 0), key scaling 3 and velocity sensitivity 7 on every operator, the top ratio with the
        # largest detune (the overflow path at note start), velocity to depth 15, feedback 127, the LFO on pitch, FM depth and
        # amplitude with sample and hold at 25 Hz.
        ops = [preset_op(0x7FFFFF, ratio6=2047, detune=31, keyscale=3, vsens=7, attack=0, decay=127, floor=0, release=127,
                         enable=True) for _ in range(4)]
        return preset(5, ops, vel_index=15, feedback=127, lfo=preset_lfo(100, 127, 7, 3, 0))
    if n == 13:                                        # only operator 0 overflows (carrier at the top ratio)
        return preset(0, [preset_op(0x7FFFFF, ratio6=2047)] + [preset_op(0x400000, ratio6=64) for _ in range(3)])
    return classic_preset(0)


# Operator envelope test indexes (attack, decay, floor, release), operator 2 without an envelope.
OPENV_INDEXES = ((2, 20, 50, 30), (0, 12, 70, 20), None, (10, 30, 64, 25))


def lfo_words():
    return LFO_RATES + LFO_FADES


def algorithm_words():
    return [w for row in ALGORITHMS for w in row]


STORE_BANKS = ('store64', 'store64w')       # FM 3.0.0 stage 2 (store.py): the record banks plus the write mask table of the sound store
RECORD_BANKS = ('record64', 'record64w') + STORE_BANKS
VMASK_WORDS = 19                            # fm2_vmask: one forbidden-bit mask per word of a sound record, after the 64 records


def preset_stride(bank='classic'):
    """Words per sound in P: 32 for the preset form, 19 for the record form (record.py)."""
    return 19 if bank in RECORD_BANKS else PRESET_STRIDE


def preset_count(slots, bank='classic'):
    """Presets stored: the test build keeps TEST_PRESETS, a release bank one per slot."""
    return slots if bank in ('release', 'release64') + RECORD_BANKS else min(slots, TEST_PRESETS)


def preset_region(slots, bank='classic'):
    """Words of the region fm2_presets..fm2_presets_end: the presets, and in a store build the write mask table behind them."""
    return preset_count(slots, bank) * preset_stride(bank) + (VMASK_WORDS if bank in STORE_BANKS else 0)


def preset_words(slots=None, bank='classic'):
    """The preset region: bank 'classic' is the FM 1.0.0 grid (slots 0..31) followed by the test presets, bank 'release'
    the 32 sounds of release_bank.py (32 slots), bank 'release64' those 32 followed by the 32 classic FM 1.0.0 grid sounds
    (64 slots)."""
    if bank in RECORD_BANKS:
        from dspvoice300fm import record, sounds
        if slots not in (None, 64):
            raise ValueError('the record banks have 64 slots')
        recs = [rec for _, rec in sounds.bank()]
        if bank in ('record64w', 'store64w'):       # the cycle test: slot 63 is the worst-case sound (record.worst_record)
            recs[63] = record.worst_record()
        words = [w for rec in recs for w in record.pack(rec)]
        if bank in STORE_BANKS:
            from dspvoice300fm import store
            words += store.vmask_words()
        return words
    if bank == 'release64':
        from dspvoice300fm import release_bank
        if slots not in (None, 64):
            raise ValueError('the release64 bank has 64 slots')
        return release_bank.release64_words()
    if bank == 'release':
        from dspvoice300fm import release_bank
        words = release_bank.release_words()
        if slots not in (None, 32):
            raise ValueError('the release bank has 32 slots')
        return words
    slots = preset_count(SLOTS if slots is None else slots)
    words = []
    for slot in range(slots):
        words += classic_preset(slot) if slot < CLASSIC_SLOTS else test_preset(slot)
    return words
