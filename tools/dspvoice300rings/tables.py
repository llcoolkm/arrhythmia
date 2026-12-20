# SPDX-License-Identifier: MIT
"""Constants and P tables of the resonator engine.

Ported from Mutable Instruments Rings (Copyright 2015 Emilie Gillet, MIT; see NOTICE.md):
the stiffness table (rings/resources/lookup_tables.py, stored / 64), the decay range
500 10^(4 damping) of lut_4_decades, the limiter, the model gains, and the stmlib tangent
approximations (FREQUENCY_FAST for the resonator modes, FREQUENCY_DIRTY for the exciter
filters), stored as effective-frequency ratio tables. The polynomial fits (sin, cos, 2^x)
are this port's own.
"""
import math

FS = 48046.875
Q23 = 1 << 23
MAX = Q23 - 1


def q(x):
    """Q23 word of x (-1 <= x < 1), rounded, saturated at the top."""
    v = round(x * Q23)
    if v >= Q23:
        v = MAX
    if v < -Q23:
        raise ValueError(f'{x} below -1')
    return v & 0xFFFFFF


# Own minimax fits on [0, 0.5] (z = x^2): sin(pi x) = x P(z), cos(pi x) = Q(z); 2^t on [0, 1).
SIN = (3.14158378, -5.16718958, 2.54223869, -0.55536659)
COS = (0.99999998, -4.93479471, 4.05844236, -1.3320549, 0.22002247)
EXP = (0.99999977, 0.69315676, 0.24013177, 0.05587644, 0.00894063, 0.00189439)
# Own minimax fit of atan(y) / pi = y (A1 + A3 y^2 + A5 y^4) on [0, 0.66], error 2.0e-5 (issue 159: the all-pass
# phase delay of the string model; |y| is at most 0.638 there).
ATAN = (0.31808738, -0.10162846, 0.03987443)

def rings_stiffness():
    """rings/resources/lookup_tables.py, stiffness table (257 entries)."""
    out = []
    for i in range(257):
        g = i / 256.0
        if g < 0.25:
            s = -(0.25 - g) * 0.25
        elif g < 0.3:
            s = 0.0
        elif g < 0.9:
            s = 0.01 * 10 ** ((g - 0.3) / 0.6 * 2.005) - 0.01
        else:
            s = 1.5 - math.cos(((g - 0.9) / 0.1) ** 2 * math.pi) / 2.0
        out.append(s)
    out[-1] = out[-2] = 2.0
    return out


def tan_fast(f):
    return f * (math.pi + f * f * (3.260e-01 * math.pi ** 3 + 1.823e-01 * math.pi ** 5 * f * f))


def tan_dirty(f):
    return f * (math.pi + 3.736e-01 * math.pi ** 3 * f * f)


def ratio_table(tangent):
    """Effective frequency over nominal frequency, atan(tangent(f)) / (pi f), at f = i / 128."""
    out = []
    for i in range(65):
        f = i / 128
        out.append(1.0 if i == 0 else math.atan(tangent(f)) / (math.pi * f))
    return out


def ratio_table33(tangent):
    """As ratio_table, at f = i / 64 (33 entries), for the X copy."""
    return [1.0 if i == 0 else math.atan(tangent(i / 64)) / (math.pi * i / 64) for i in range(33)]


def xc_words():
    """X constants (X:XC..): polynomial coefficients in the order the routines read them, then the
    FREQUENCY_FAST ratio table."""
    words = [q(v / 8) for v in reversed(SIN)] + [q(v / 8) for v in reversed(COS)]
    words += [q(v / 2) for v in reversed(EXP)] + [0]
    words += [q(v) for v in ratio_table33(tan_fast)]
    return words


def log2_table():
    return [math.log2(1 + i / 64) for i in range(65)]


# Rings Part::ConfigureResonators LFO rates of strings 4..7 (the second strings), Hz.
LFO_HZ = (0.211, 0.2, 0.171, 0.0)
# ComputeSympatheticStringsNotes offsets around the note, semitones (index 0, the tonic, is live).
SYMP_SEMITONES = (0.0, -12.0, -7.01955, 0.0, 7.01955, 12.0, 19.01955, 24.0, 24.0)

# Voice make-up gain by 2 model + exciter (model 0 modal, 1 sympathetic, 2 string; exciter 0 strike, 1 pluck), effective
# (mix() adds the voice twice the table word, MIX in Rings units / 32). Part::model_gains_ (modal 1.4, sympathetic 1.0, string 1.4) is the
# base; the 0.3.3 level lane matches the native pairings (modal strike,
# sympathetic and string pluck) within 1.1 dB RMS at the reference setting and keeps modal strike unchanged.
# 1.2.2 (issue 247): the modal decay fix halves every mode's ring time and lowers the modal level about 4.7 dB;
# modal strike 1.4 -> 2.40 and modal pluck 1.4 -> 2.57 restore it (levels.py check native spread 0.63 dB).
VOICE_GAIN = (2.40, 2.57, 1.12, 3.2, 1.22, 4.2)

# Sound slot s (0..8) = model s // 3 | exciter s % 3 << 2 (model 0 modal, 1 sympathetic, 2 string; exciter 0 auto,
# 1 strike, 2 pluck), the fields a bank field at 3 (sound) takes at ONSET. Slots 9..15 (PARAM accepts below 16; the
# firmware sends below 9) play slot 0, as the firmware reads a slot at or above the count.
SOUNDS = 9
SOUND_BANK = [s // 3 | s % 3 << 2 for s in range(SOUNDS)] + [0] * (16 - SOUNDS)

TABLES = (
    ('tab_stiff', [q(v / 64) for v in rings_stiffness()]),
    ('tab_xc', xc_words()),
    ('tab_dirty', [q(v) for v in ratio_table(tan_dirty)]),
    ('tab_log2', [q(v) for v in log2_table()]),
    ('tab_lfo', [q(f * 32 / FS) for f in LFO_HZ]),
    ('tab_symp', [q(v / 12 / 32) for v in SYMP_SEMITONES]),
    ('tab_vgain', [q(g / 8) for g in VOICE_GAIN]),
    ('tab_sound', SOUND_BANK),
)


def constants():
    c = {}
    for i, v in enumerate(SIN):
        c[f'SIN{i}'] = q(v / 8)
    for i, v in enumerate(COS):
        c[f'COS{i}'] = q(v / 8)
    for i, v in enumerate(EXP):
        c[f'EXP{i}'] = q(v / 2)
    # Vibrato: rate 0.1 Hz 120^(r / 127), phase step per block f 32 / FS; pow2 takes v / 32.
    c['LFO_B'] = q((16 + math.log2(0.1 * 32 / FS)) / 32)
    c['LFO_K'] = q(math.log2(120) / 127 * 128 / 32)
    c['VIB_K'] = q(2 * (128 / 127) * math.log(2) / 12)
    # Velocity: 2^(-6.644 amount (1 - velocity)), amount and velocity / 128.
    c['VEL_K'] = q(6.644 / 32 * (128 / 127) ** 2)
    # Release: half-life 5 ms 2^(r / 11.5); x = ln2 / half-life in blocks; pow2 of log2(x) + 16.
    hb = 0.005 * FS / 32
    c['REL_A'] = q((16 + math.log2(math.log(2) / hb)) / 32)
    c['REL_K'] = q(128 / 11.5 / 32)
    # Rings resonator chain.
    c['QB'] = q(math.log2(500) / 32)
    c['QK'] = q(4 * math.log2(10) / 32)
    for name, v in (('F02', 0.2), ('F085', 0.85), ('F015', 0.15), ('F01', 0.1), ('F049', 0.49),
                    ('F1_6', 1 / 6), ('F098', 0.98), ('F093', 0.93), ('F9995', 0.9995), ('F499', 0.499),
                    ('F499_2048', 0.499 / 2048), ('K15', 1 / 3), ('F09', 0.9), ('F005', 0.05),
                    ('F08', 0.8)):
        c[name] = q(v)
    for name, v in zip(('AT1', 'AT3', 'AT5'), ATAN):
        c[name] = q(v)
    c['DC_IN'] = q(1 - 10 / 48000)
    # Lowest exponent of the mode Q factor q = n6 2^n7 in the modal pass (issue 159): -8 keeps the "1" term of
    # Q = 1 + f q, (0.5 + s / 4) 2^-n7, inside the 8 extension bits of the accumulator.
    c['Q_EMIN'] = -8 & 0xFFFFFF
    # Strings (string.cc): X / 32 = (delay / 1024) 2^(-8 lf) 1024 / (336 x 32), 336 = 0.07 x 48000 / 10.
    c['K_RT'] = q(1024 / (0.07 * 48000 / 10) / 32)
    for name, v in (('F2_32', 2 / 32), ('F7_32', 7 / 32), ('F6_32', 6 / 32), ('F095', 0.95), ('K20', 20 / 32),
                    ('F4999', 0.4999), ('F128_12_32', 128 / 12 / 32), ('F_M13', -1 / 3), ('INV_PI', 1 / math.pi),
                    ('F3_32', 3 / 32), ('F13_32', 13 / 32), ('F0135', 0.27 / 2), ('F0825', 0.35 + 0.475),
                    ('F7_8', 7 / 8), ('F9_32', 9 / 32), ('F1599_32', 15.99 / 32),
                    ('F024', 0.24), ('F026', 0.26), ('F4166_8', 4.166 / 8), ('F135_2', 1.35135 / 2),
                    ('F016', 0.16), ('F0475', 0.475), ('F075', 0.75), ('F0309', 0.618 / 2), ('F4_32', 4 / 32),
                    ('F12_32', 12 / 32), ('F00625', 0.0625), ('F_CB', 0.025 / 8), ('DC_STR', 1 - 20 / 48000)):
        c[name] = q(v)
    # Tonic (drone source 7): MIDI 12 + 60 dr / 127; octaves / 32 per raw step / 128.
    c['K_DR'] = q(5 / 127 * 128 / 32)
    # tonic - note (octaves) = 13.4792 - e - log2(1 + m / 2^23) + 5 dr / 127; V_LOG holds
    # (13 - e) / 32 + C_TONIC - log2(1 + x) / 32. 13.4792 = 25 - 4.75 - log2(FS / 440).
    c['C_TONIC'] = q((25 - 4.75 - math.log2(FS / 440) - 13) / 32)
    # Knobs 1..4: raw / 127 as (raw / 128) x (128 / 127), the factor halved for the fractional multiply.
    c['K_KNOB'] = q(64 / 127)
    c['LCG_A'] = 1664525 & 0xFFFFFF
    c['LCG_C'] = 1013904223 & 0xFFFFFF
    # Limiter per block of 32: 1 - 0.95^32 up, 1 - (1 - 0.00002)^32 down.
    c['LIM_UP'] = q(1 - 0.95 ** 32)
    c['LIM_DOWN'] = q(1 - (1 - 0.00002) ** 32)
    # MIX is in Rings units / 32: the limiter threshold is 1/32, the follower starts at half of it.
    c['LIM_THRESHOLD'] = q(1 / 32)
    c['LIM_PEAK0'] = q(0.5 / 32)
    # gain-headroom-01: soft-limit drive 0.7 instead of Rings' 0.4 (+4.86 dB into SoftLimit) with the output scale
    # below, so MIDI 60 velocity 100 (modal, defaults) is within 0.2 dB of FM 2.0 in the offline fixture.
    # gain-plus6-01 (owner's ruling 2026-11-13, unit 7400/7401: Rings louder than the samples): GG1 at its Q23
    # maximum (was 0.7) restores most of the level lost to the -4 dB ceiling below: modal mono 60 velocity 100
    # -26.06 dBFS offline, 1.00 dB under resnos03.
    c['GG1'] = 0x7FFFFF
    c['C27_128'] = q(27 / 128)
    c['C144_512'] = q(144 / 512)
    c['C27_512'] = q(27 / 512)
    # gain-headroom-01: SoftLimit never exceeds 1, so the output never exceeds OUT_GAIN; was 0.5, then 0x2B1456
    # (the largest output word of FM 2.0 in its 17-case offline matrix, 0.336558). gain-plus6-01 (owner's ruling
    # 2026-11-13, all three engines +6.02 dB): 0x5628AC = 2 x 0x2B1456 (0.673116, 3.44 dB below full scale).
    # gain-plus6-01 second ruling: 4.00 dB lower, 0x5628AC x 10^(-4/20) = 0x365CD2 (0.424706), so the loud state
    # (SoftLimit saturated) peaks at FM's chord peak.
    # 2026-12-09 owner on the unit, too loud (issue 208): 8.00 dB lower, 0x365CD2 x 10^(-8/20) = 0x15A463 (0.169079).
    c['OUT_GAIN'] = 0x15A463
    return c


def table_words():
    return sum(len(t) for _, t in TABLES)
