# SPDX-License-Identifier: MIT
# Copyright (c) 2026 km
"""303 engine tables, constants and the data layout (the single source for engine.asm and the model).

Provenance (NOTICE.md): the filter polynomials (b0 and the feedback gain k against cutoff), the cutoff, envelope
modulation and accent constants and the tanh shaper of the square follow Open303 by Robin Schmidt (MIT, Copyright
(c) 2009 Robin Schmidt, https://github.com/RobinSchmidt/Open303, directory Source/DSPCode/), read from its
source; no code is copied. Since the port (issue 152) also the feedback gain table, the highpass,
allpass and notch frequencies, the decimation lowpass (factored into biquads here), the amplitude declicker and the
envelope and slide laws are Open303's. Everything else (oscillator with PolyBLEP, double-precision ladder states,
envelopes in block form, the slide per block, sound table, packing) is own work.

The P layout is generated: build.py places every table at a label and the engine copies it to X at
initialization. The data layout below becomes `NAME equ $hex` lines in front of engine.asm.
"""
import hashlib
import math

import numpy as np

FS = 48046.875
OS = 4
FS4 = FS * OS
BLOCK = 32
Q23 = 1 << 23
MAXQ = Q23 - 1
NTAP = 64
TAP_CUTOFF_HZ, TAP_BETA = 19500.0, 7.0

# Open303 constants (see the provenance note)
C0, C1 = 3.138152786059267e+002, 2.394411986817546e+003      # nominal cutoff range of the knob, Hz
OFC, OFK = 0.294391201442418, 0.048292930943553                # envelope offset = OFC + OFK c
SLOC, SLOF = 0.736965594166206, 3.773996325111173              # scaler at low cutoff = SLOC + SLOF e
SHIC, SHIF = 0.864344900642434, 4.194548788411135              # scaler at high cutoff
FLO, FHI = 200.0, 20000.0                                      # filter cutoff clamp
SQ_A, SQ_B = 10 ** (36.9 / 20), 4.37                           # tanh shaper of the square
IN_SCALE = 1.0 / 16                                            # oscillator level into the ladder (headroom)
FB_HP_HZ, PRE_HP_HZ, POST_HP_HZ = 150.0, 44.486, 24.167       # Open303
AP_HZ, NOTCH_HZ, NOTCH_BW = 14.008, 7.5164, 4.7               # Open303's allpass and notch after the decimation (at 1 x)


def ap_notch_words():
    """Open303's one-pole allpass (DAFX, x = (t - 1) / (t + 1), t = tan(pi f / fs)) and its band reject biquad (RBJ, the
    bandwidth in octaves) at FS, as Q23 words: x, then the notch's b0 = b2 = 1 / (1 + alpha), c / (1 + alpha) (the
    engine doubles it: a1 = -b1 = 2 c / (1 + alpha)) and a2 = (alpha - 1) / (1 + alpha). The words move the response by
    at most 0.023 dB above 20 Hz (measured against the exact coefficients)."""
    t = math.tan(math.pi * AP_HZ / FS)
    w = 2 * math.pi * NOTCH_HZ / FS
    sn, cs = math.sin(w), math.cos(w)
    alpha = sn * math.sinh(0.5 * math.log(2.0) * NOTCH_BW * w / sn)
    sc = 1.0 / (1.0 + alpha)
    return [q23((t - 1.0) / (t + 1.0)), q23(sc), q23(cs * sc), q23((alpha - 1.0) * sc)]

Z_STEP = 1.0 / 16          # table step in octaves
Z_MAX = math.log2(FHI / FLO)
Z_ENTRIES = int(math.ceil(Z_MAX / Z_STEP)) + 2       # 109 entries: index 0..108 (a guard entry for interpolation)

# tanh table: x = wrap(s - S0) in [0, X1), 2^-12 step
def q23(v):
    return max(-Q23, min(MAXQ, int(round(v * Q23)))) & 0xFFFFFF


def s24(w):
    return w - (1 << 24) if w & 0x800000 else w


def u24(v):
    return int(v) & 0xFFFFFF


# ---------------------------------------------------------------- controls
# Main macros 1 to 8: cutoff, resonance, env mod, decay, accent, waveform, drive, slide time (sources 0 to 7). Engine
# page knobs 1 to 4: tune, accent build-up, accent sweep time, amplitude decay (sources 17 to 20). Source 16 is the
# transpose choice (bank A, 3 bits at bit 0). The accent threshold is fixed at ACCENT_THRESHOLD (stage 1 design).
SOURCE_IDS = {'cutoff': 0, 'resonance': 1, 'envmod': 2, 'decay': 3, 'accent': 4, 'waveform': 5, 'drive': 6, 'slide': 7,
              'transpose': 16, 'tune': 17, 'buildup': 18, 'sweep': 19, 'vegdecay': 20}
KNOB_SOURCES = (0, 1, 2, 3, 4, 5, 6, 7, 17, 18, 19, 20)      # the sound table order (and the engine's EFF order)
NO_CENTRE = 0xFFFFFF
# Sources with a sound centre: the eight macros. Tune, the accent build-up, the accent sweep time and the amplitude
# decay are project settings: the knob plays its value.
CENTRED = (0, 1, 2, 3, 4, 5, 6, 7)
ACCENT_THRESHOLD = 100       # a velocity at or above it is an accent (the Open303 rule); fixed
TRANSPOSE = (-12, -7, -5, 0, 3, 5, 7, 12)       # semitones of the choice pads 0 to 7
TRANSPOSE_DEFAULT = 3
BUILDUP_DEFAULT = 19                    # knob 19: the accent smoother rc2 discharges at its charge time (Open303's rc2)
DEFAULT_KNOBS = {0: 64, 1: 64, 2: 64, 3: 64, 4: 64, 5: 64, 6: 64, 7: 64, 9: 64, 10: 64, 11: 64, 16: TRANSPOSE_DEFAULT,
                 17: 64, 18: BUILDUP_DEFAULT, 19: 64, 20: 64}

# Sounds: values of the centred knobs at knob 64 (the sound's own setting), clamped to 1..126. Issue 170: Screamer drive 50 -> 42
# and Hard Acid 60 -> 52, so their accents stay over 7.5 and 6.0 dB in the acid line with the tanh saturator (7.68, 6.78).
SOUND_FIELDS = ('cutoff', 'resonance', 'envmod', 'decay', 'accent', 'waveform', 'drive', 'slide')
SOUNDS = (
    ('Classic Acid', dict(cutoff=52, resonance=92, envmod=84, decay=24, accent=100, waveform=1, drive=26, slide=64)),
    ('Squelch', dict(cutoff=36, resonance=116, envmod=112, decay=20, accent=110, waveform=1, drive=40, slide=64)),
    ('Deep Sub', dict(cutoff=18, resonance=22, envmod=30, decay=74, accent=70, waveform=96, drive=27, slide=64)),
    ('Hollow Sqr', dict(cutoff=46, resonance=80, envmod=44, decay=82, accent=90, waveform=126, drive=34, slide=64)),
    ('Rubber', dict(cutoff=30, resonance=100, envmod=92, decay=34, accent=96, waveform=40, drive=30, slide=48)),
    ('Screamer', dict(cutoff=72, resonance=124, envmod=104, decay=44, accent=126, waveform=1, drive=42, slide=64)),
    ('Dark Roller', dict(cutoff=14, resonance=62, envmod=60, decay=92, accent=80, waveform=1, drive=34, slide=70)),
    ('Open Lead', dict(cutoff=92, resonance=50, envmod=34, decay=104, accent=88, waveform=64, drive=31, slide=80)),
    ('Zap', dict(cutoff=60, resonance=104, envmod=126, decay=14, accent=100, waveform=1, drive=28, slide=40)),
    ('Pluck', dict(cutoff=40, resonance=72, envmod=100, decay=22, accent=92, waveform=32, drive=36, slide=56)),
    ('Fat Drive', dict(cutoff=56, resonance=70, envmod=70, decay=64, accent=100, waveform=20, drive=104, slide=64)),
    ('Long Glide', dict(cutoff=44, resonance=84, envmod=76, decay=70, accent=100, waveform=1, drive=26, slide=112)),
    ('Reso Drone', dict(cutoff=48, resonance=126, envmod=40, decay=96, accent=80, waveform=1, drive=22, slide=64)),
    ('Bright Saw', dict(cutoff=112, resonance=30, envmod=22, decay=110, accent=90, waveform=1, drive=40, slide=64)),
    ('Wide Square', dict(cutoff=64, resonance=60, envmod=58, decay=60, accent=100, waveform=110, drive=50, slide=64)),
    ('Hard Acid', dict(cutoff=40, resonance=108, envmod=118, decay=38, accent=124, waveform=1, drive=52, slide=64)),
)
DEFAULT_SOUND = 0
SOUND_CENTRES = len(KNOB_SOURCES)
SOUND_WORDS = SOUND_CENTRES + 2          # the centres, the level trim of the sound (post clip gain, Q23, at most 1), its makeup scale
# Level trims of the 16 sounds (measured: levels.py trims, power mean RMS at velocity 96 equal to the reference). Issue 170
# (the tanh saturator, LEVEL_PRE 1.08, the two drive centres above): Screamer 0.523 -> 0.626, Fat Drive 0.185 -> 0.198,
# Hard Acid 0.447 -> 0.537, measured in the levels.py drive sweep at knob 64.
SOUND_TRIMS = [1.0, 0.74, 0.96, 0.936, 0.99, 0.626, 0.77, 0.947, 0.969, 0.919, 0.198, 0.917, 0.865, 0.622, 0.698, 0.537]


def sound_centres(slot):
    values = SOUNDS[slot][1]
    out = []
    for src in KNOB_SOURCES:
        if src in CENTRED:
            name = next(k for k, v in SOURCE_IDS.items() if v == src)
            out.append(max(1, min(126, values[name])))
        else:
            out.append(None)
    return out


# The makeup scale of the sounds (issue 150, review 2 S1): the makeup is looked up at e x scale, so a sound whose accents fell
# as the drive rose (velocity 100, knob 64 to 127: Screamer -1.81, Hard Acid -1.66, Squelch -1.44, Reso Drone -1.20 dB, Fat Drive
# -0.45) gets less of it above its own drive. Measured (levels.py sweep at velocity 100): the smallest steps of 0.02 that keep
# the level at velocity 100 within 0.3 dB of its value at knob 64 for every knob above; 1.0 where it already does.
# Issue 152 (the Open303 core, makeup refitted): the scale closest to the one above that keeps the rise from knob 64 to 127
# at most 4.0 dB (predicted from the sweep without the makeup, then measured: at most 4.00, accents at most 0.01 dB down).
SOUND_MK_SCALE = [1.0, 0.94, 1.0, 1.0, 1.0, 0.86, 1.0, 1.0, 1.0, 1.0, 0.94, 1.0, 0.96, 1.0, 1.0, 0.82]


def mk_scale_word(slot):
    return q23(SOUND_MK_SCALE[slot]) if SOUND_MK_SCALE[slot] < 1 else Q23 - 1


def mk_scale(slot):
    return s24(mk_scale_word(slot)) / Q23


def sound_pivot(slot):
    """The sound's output word: its trim divided by the drive makeup at the sound's own drive centre, so that the makeup
    leaves the level of the sound at its centre as the trim set it (the engine multiplies by 4 again). Above 1."""
    return SOUND_TRIMS[slot] / mk_at(sound_centres(slot)[6] * mk_scale(slot))


def sound_words():
    words = []
    for slot in range(len(SOUNDS)):
        words += [NO_CENTRE if c is None else c << 16 for c in sound_centres(slot)] + [q23(sound_pivot(slot) / 4), mk_scale_word(slot)]
    return words


def knob_map(k, c):
    """The engine's map in exact integer arithmetic: e << 16 for knob k and centre c (None: k << 16).
    Piecewise linear through (0, 0), (64, c), (127, 127)."""
    if c is None:
        return k << 16
    cq = c << 16
    if k < 64:
        return (cq * (k << 17)) >> 23
    factor = (127 - k) * 0x20820
    return (127 << 16) - (((127 << 16) - cq) * factor >> 23) - (1 if ((127 << 16) - cq) * factor & 0x7FFFFF else 0)


# ---------------------------------------------------------------- drive makeup (issue 150, S1)
# The level of a held note rose 19.5 to 23.4 dB over the drive knob (0 to 127). The post clip gain MK(e) takes 1 - MK_KAPPA of
# that rise out: MK_DB(e) = (MK_KAPPA - 1) (P(e) - P(0)), P the measured loudness of the drive law (dB, power mean over the
# notes, trim removed, fitted over all sounds and knob values; MK_P_POLY highest power first, e in knob units). The rise
# of every sound over the knob is then MK_KAPPA times its own, 2.0 to 5.9 dB at 0.20 (levels.py gates 6 dB).
MK_KAPPA = 0.19
MK_P_POLY = (-1.4647070880769542e-10, 3.417547857054028e-08, -2.6513336617837587e-06, 7.49894768667507e-05,
             0.18851534536599668, -38.86067610645605)   # refitted on the Open303 core (issue 152): rise 23.4 to 24.0 dB without the makeup


def mk_db(e):
    p = lambda x: sum(c * x ** (len(MK_P_POLY) - 1 - i) for i, c in enumerate(MK_P_POLY))
    return (MK_KAPPA - 1.0) * (p(e) - p(0.0))


def mk_table():
    """The makeup on the grid e = 0, 4, ..., 128 (33 entries, Q23, 1 at e = 0 and falling)."""
    return [q23(10 ** (mk_db(x) / 20)) for x in range(0, 129, 4)]


def mk_at(e):
    """The engine's makeup at the knob value e (a sound's scaled centre is not an integer): the table words interpolated linearly (real, below 1)."""
    words = mk_table()
    i = int(e // 4)
    f = (e - 4 * i) / 4.0
    return (words[i] + (words[i + 1] - words[i]) * f) / Q23


# ---------------------------------------------------------------- knob laws (the spec; tables and model use these)
def res_skew(e):
    rr = e / 127.0
    return (1 - math.exp(-3 * rr)) / (1 - math.exp(-3))


DRIVE_DB = 24.0
OUT_LEVEL = 0.478      # the output level (the soft clip bound): the Open303 port raises it from 0.34 so the ceiling is 3 dB under full scale, see design.md Level
OUT_LEVEL_030 = 0.673  # the level of 0.3.0 (the common ceiling of the 0.3.2 engines); levels.py keeps it for the trim anchor and the mutant
LEVEL_PRE = 1.08       # make-up factor on the drive gain Gd (0.5 to 2: the table holds Gd / 32); set by measurement, see design.md Level
                       # (0.954 up to issue 170; with the tanh saturator 1.08 puts velocity 96 within 0.34 dB of FM 3.0.0, was 1.39)


def drive_gain(e):
    return LEVEL_PRE * 10 ** (DRIVE_DB * e / 127.0 / 20)


def block_coef(tau):
    return math.exp(-BLOCK / (FS * tau))


def meg_tau(e):
    return 0.2 * 10 ** (e / 127.0)


def slide_tau(e):
    """Slide time constant: the heard slide time is 10 ms x 36^(e / 127) (60 ms at e = 63.5); tau is 0.2 of it."""
    return 0.2 * 0.010 * 36 ** (e / 127.0)


def veg_tau(e):
    return 1.23 * 2 ** ((e - 64) / 21.3)


def rc2_tau(e):
    """The accent smoother rc2's time constant at the table index e (knob units): Open303's 15 ms at e = 64, doubling every
    32. The sweep time knob (source 19) e is the charge; the discharge reads e + KBU (k - BUILDUP_DEFAULT), k the build-up
    knob (source 18) (issue 147)."""
    return RC2_TAU * 2 ** ((e - 64) / 32.0)


ATTACK_TAU = 0.001           # the amplitude smoother before the port (kept for the record; the declicker replaced it)
DECLICK_HZ = 200.0           # Open303's amplitude declicker: a 2 pole lowpass (RBJ, q = sqrt(0.5)) on the amplitude at 1 x


def declick_words():
    """Open303's ampDeClicker (BiquadFilter LOWPASS12 at 200 Hz, q = sqrt(0.5)) at FS as Q23 words: b1 = (1 - c) / (1 +
    alpha) (b0 = b2 = b1 / 2), c / (1 + alpha) (the engine doubles it: a1 = 2 c / (1 + alpha)) and a2 = (alpha - 1) /
    (1 + alpha)."""
    w = 2 * math.pi * DECLICK_HZ / FS
    sn, cs = math.sin(w), math.cos(w)
    alpha = sn / (2.0 * math.sqrt(0.5))
    sc = 1.0 / (1.0 + alpha)
    return [q23((1.0 - cs) * sc), q23(cs * sc), q23((alpha - 1.0) * sc)]
RC2_TAU = 0.015              # accent filter path smoother (Open303 rc2)
ACCENT_MEG_TAU = 0.2
ACCENT_REL_TAU, NORMAL_REL_TAU = 0.050, 0.001
KILL_RATIO = 0.25            # amplitude per block of a quick stop
KILL_GRACE = 12              # blocks a KILL of a held note waits for the ONSET of a slide (the ABI bound 11 + 1)
LS_SNAP = 64                 # the snap point in units of 8 octaves / 2^23 (0.07 cent)
LS_SNAP_REL = 2 ** (8 * LS_SNAP / Q23) - 1      # the relative frequency offset of the slide below which it is taken as 0
LS_MAX = 15.0                # the relative offset at most: a glide starts at most 4 octaves above its target (the engine word holds ls / 16)
VEG_ACCENT_MIX, MEG_AMP_NORMAL, MEG_AMP_ACCENT = 0.45, 0.45, 4.0
def buildup_factor(k):
    """rc2's discharge time over its charge time at the build-up knob k: 8^((k - 19) / 127), 0.74 to 5.9, 1 at the default."""
    return 2 ** (KBU * (k - BUILDUP_DEFAULT) / 32.0)


RC2C_X0 = -16                # the rc2 table starts at x = -16 (index 0): the discharge reaches KBU x -19 = -14.4 below the charge
RC2C_N = 58                  # to x = 212: the discharge at sweep 127 and build-up 127 reads 127 + KBU x 108 = 208.6
KBU = 96.0 / 127.0           # table index of the discharge = e + KBU (k - 19) (the build-up knob k): 32 log2(factor)
SQUARE_SCALE = 0.5


# ---------------------------------------------------------------- filter tables (Open303 TB_303 polynomials)
def filter_b0_k(f_hz, clamp=True):
    f = min(max(f_hz, FLO), FHI) if clamp else f_hz
    fx = (2 * math.pi * f / FS4) * 0.7071067811865476 / (2 * math.pi)
    b0 = (0.00045522346 + 6.1922189 * fx) / (1.0 + 12.358354 * fx + 4.4156345 * fx * fx)
    k = fx * (fx * (fx * (fx * (fx * (fx + 7198.6997) - 5837.7917) - 476.47308) + 614.95611) + 213.87126) + 16.998792
    return b0, k


# The feedback gain table: Open303's k polynomial (the port, PORT-OPEN303.md departure 1). At resonance 100 % the loop runs
# at 0.47 (220 Hz) to 0.96 (6 kHz) of the self oscillation threshold of the ladder with the feedback highpass, as in
# Open303. KCRIT_LOG is a fit of log(threshold) on u = log2(f / 200) / log2(100), highest power first, for the feedback
# highpass of FB_HP_HZ, 150 Hz (max error 8.7e-5 on the 109 grid points, 3e-4 against an independent time domain bisect
# on the model core); the tests use it to keep the table below the threshold.
KCRIT_LOG = (-0.314840065165, -0.90983704693, 4.95111258437, -5.19728256974, 0.884141191524, 3.21976962619,
             -2.6870416268, 3.64875820548)


def k_threshold(f_hz):
    """The self oscillation threshold of the engine's ladder (with the feedback highpass) at the cutoff f_hz (the fit)."""
    f = min(max(f_hz, FLO), FHI)
    u = min(max(math.log2(f / FLO), 0.0), Z_MAX) / Z_MAX
    log_kcrit = 0.0
    for c in KCRIT_LOG:
        log_kcrit = log_kcrit * u + c
    return math.exp(log_kcrit)


def k_feedback(f_hz):
    """The feedback gain k at the cutoff f_hz: Open303's polynomial."""
    return filter_b0_k(f_hz)[1]


def z_tables():
    """B2 = 2 b0 (Q23) and KP = k / 64 (Q23) on the octave grid above 200 Hz. Every entry is the polynomial at its own
    grid point, also entry 107 (20.3 kHz, above the clamp), so the lookup at the clamp (index 106.3) interpolates the
    curve; entry 108 is the interpolation guard, equal to 107. (Before the port entry 107 held the value at the clamp,
    so the lookup there was 0.7 of a step low: about 1 % on b0 at 20 kHz.)"""
    b2, kp = [], []
    for i in range(Z_ENTRIES):
        b0, k = filter_b0_k(FLO * 2 ** (min(i, Z_ENTRIES - 2) * Z_STEP), clamp=False)
        b2.append(q23(2 * b0))
        kp.append(q23(k / 64.0))
    return b2, kp


KNOB_STEP = 4                  # the knob tables hold every fourth knob value; the engine interpolates linearly


def knob_tables():
    """res, megc, slidec, vegc, drv on the grid e = 0, 4, ..., 128 (33 entries) and the rc2 table (the per block coefficient
    1 - exp(-block / tau), rc2 += (x - rc2) c) on -16, -12, ..., 212 (58 entries)."""
    grid = range(0, 129, KNOB_STEP)
    res = [q23(res_skew(x)) for x in grid]
    megc = [q23(block_coef(meg_tau(x))) for x in grid]
    slidec = [q23(block_coef(slide_tau(x))) for x in grid]
    vegc = [q23(block_coef(veg_tau(x))) for x in grid]
    rc2c = [q23(1 - block_coef(rc2_tau(x))) for x in range(RC2C_X0, RC2C_X0 + RC2C_N * KNOB_STEP, KNOB_STEP)]
    drv = [q23(drive_gain(x) / 32.0) for x in grid]
    return res, megc, slidec, vegc, rc2c, drv


def transpose_words():
    """The factor 2^(n / 12) / 2 (the increment is multiplied by it and doubled) and the log2 shift n / 384 (the engine's
    log2 position is log2(increment) / 32 = n / 12 / 32), for the eight transpose choices."""
    return ([q23(2 ** (n / 12) / 2) for n in TRANSPOSE], [q23(n / 384.0) for n in TRANSPOSE])


# ---------------------------------------------------------------- oscillator tables
def tanh_window():
    """The soft edge of the square: with x = wrap(s - S0) (s the signed phase, Q23) the shaper is
    tanh(a (2 t - 1) + b) with t = s / 2 mod 1. u = a (2 t - 1) + b = a (s - 1) + b near s = 1, so the edge is
    centred at s = 1 - b / a. S0 = 1 - (5 + b) / a puts u = -5 at x = 0; the table covers x in [0, X1), X1 = 10 / (2 a)
    rounded up to 5/32."""
    s0 = 1.0 - (5.0 + SQ_B) / SQ_A
    return s0


TANH_S0 = tanh_window()
TANH_X1 = 5.0 / 32
TANH_STEP_SHIFT = 11          # index = x >> 11 (2^-12 of the unit range per entry, x in Q23)
TANH_N = int(round(TANH_X1 * 2 ** 12)) + 2        # 642 entries including a guard
SAT_U = 5.0                   # the saturator of the drive clamps u to +-SAT_U, the ends of the TANH table (issue 170)


def tanh_words():
    out = []
    for i in range(TANH_N):
        x = i / 2.0 ** 12                          # position in s units (1 = full scale)
        u = SQ_A * (x - (5.0 + SQ_B) / SQ_A) + SQ_B * 0 + 0.0
        # u = a (s - 1) + b with s = S0 + x: a (S0 + x - 1) + b = -5 - b + a x + b = -5 + a x
        u = -5.0 + SQ_A * x
        out.append(q23(math.tanh(u)))
    return out


# Open303's decimation lowpass (rosic_EllipticQuarterBandFilter.h): a 12th order elliptic quarter band filter at 4 x in
# direct form, every 4th output kept. The direct form needs coefficients up to 308, so the port runs it as six biquads:
# the pole pairs by radius, each with its nearest zero pair (all zeros are on the unit circle), unity gain at DC.
# Measured (Q23 words below against the direct form): passband to 21 kHz within 0.0001 dB, stopband from 24 kHz -76.5 dB
# as the direct form; the running peak gain through the sections 0.00 to 0.10 dB in this order.
DEC_A = (1.0, -9.1891604652189471, 40.177553696870497, -110.11636661771178, 210.18506612078195, -293.84744771903240,
         308.16345558359234, -244.06786780384243, 144.81877911392738, -62.770692151724198, 18.867762095902137,
         -3.5327094230551848, 0.31183189275203149)
DEC_B = (0.00013671732099945628, -0.00055538501265606384, 0.0013681887636296387, -0.0022158566490711852,
         0.0028320091007278322, -0.0029776933151090413, 0.0030283628243514991, -0.0029776933151090413,
         0.0028320091007278331, -0.0022158566490711861, 0.0013681887636296393, -0.00055538501265606384,
         0.00013671732099945636)
DEC_SECTIONS = 6


def dec_sections():
    """The six biquads (a1, a2, g, c1) of y = g (x + c1 x1 + x2) + a1 y1 + a2 y2, lowest pole radius first."""
    poles = sorted((r for r in np.roots(DEC_A) if r.imag > 0), key=abs)
    zeros = [r for r in np.roots(DEC_B) if r.imag > 0]
    out = []
    for q in reversed(poles):
        j = int(np.argmin([abs(q - z) for z in zeros]))
        z = zeros.pop(j)
        a1, a2, c1 = 2 * q.real, -abs(q) ** 2, -2 * z.real / abs(z)
        out.append((a1, a2, (1 - a1 - a2) / (2 + c1), c1))
    return out[::-1]


def dec_words():
    """The biquads as Q23 words, four per section: a1 / 2, a2, g, c1 / 2 (the engine doubles the halves)."""
    words = []
    for a1, a2, g, c1 in dec_sections():
        words += [q23(a1 / 2), q23(a2), q23(g), q23(c1 / 2)]
    return words


def dec_ring_words():
    """The decimator words in the engine's order (its constant ring, KRING + 6 on): c1 / 2, g, a2, a1 / 2 per section."""
    w = dec_words()
    return [w[4 * j + k] for j in range(DEC_SECTIONS) for k in (3, 2, 1, 0)]


DEC_DOUBLE = (4, 5)          # the sections whose output states the engine keeps in double precision (pole radii 0.973, 0.992)


def dec_state_words():
    """Words of the decimator states: x1, x2, y2, y1 per section; y2 and y1 two words each in a double section."""
    return sum(6 if j in DEC_DOUBLE else 4 for j in range(DEC_SECTIONS))


def fir_words():
    m = np.arange(NTAP) - (NTAP - 1) / 2
    fc = TAP_CUTOFF_HZ / FS4
    h = np.sinc(2 * fc * m) * 2 * fc * np.kaiser(NTAP, TAP_BETA)
    h = h / h.sum()
    return [q23(v) for v in h]


# ---------------------------------------------------------------- polynomials
def cheb_fit(fn, deg, n=2000):
    k = np.arange(n)
    x = (np.cos((2 * k + 1) * np.pi / (2 * n)) + 1) / 2
    return np.polyfit(x, fn(x), deg)


EXP2_DEG, LOG2_DEG = 5, 5


def _exp2_coef():
    """P(f) = 2^f / 2 = 0.5 + f h(f): exact at f = 0 (the identity of the default tune and no slide)."""
    k = np.arange(4000)
    x = (np.cos((2 * k + 1) * np.pi / 8000) + 1) / 2
    h = np.polyfit(x, (2 ** x / 2 - 0.5) / x, EXP2_DEG - 1)
    return np.concatenate([h, [0.5]])


EXP2_COEF = _exp2_coef()                                             # highest power first
LOG2_COEF = cheb_fit(lambda x: np.log2(1 + x) / 2, LOG2_DEG)         # L(m) = log2(1 + m) / 2


def poly_equ():
    rows = {}
    for i, c in enumerate(EXP2_COEF):
        rows[f'EXP2_C{EXP2_DEG - i}'] = q23(c)
    for i, c in enumerate(LOG2_COEF):
        rows[f'LOG2_C{LOG2_DEG - i}'] = q23(c) if abs(c) < 1 else None
    return rows


# ---------------------------------------------------------------- data layout (X window 1, X:5000..5BFF)
def _alloc(spec, start):
    out, at = {}, start
    for name, size in spec:
        out[name] = at
        at += size
    return out, at


GLOBALS = ('PH_H', 'PH_L', 'INC_H', 'INC_L', 'DINC_H', 'DINC_L', 'HP1X', 'HP1Y', 'FBX', 'FBY',
           'Y1H', 'Y1L', 'Y2H', 'Y2L', 'Y3H', 'Y3L', 'Y4H', 'Y4L', 'HP2X', 'HP2Y',
           'B2', 'KQ', 'GQ', 'DB2', 'DKQ', 'DGQ', 'GAIN', 'DGAIN',
           'APX', 'APYH', 'APYL', 'NTY2L', 'NTY1L', 'NTY2H', 'NTY1H', 'NTX2', 'NTX1', 'OUTP', 'GAINL', 'DGAINL',
           'DKX2', 'DKX1', 'DKY2L', 'DKY1L', 'DKY2H', 'DKY1H', 'GN', 'DKON',
           'CP_B2', 'CP_K', 'CP_G', 'CN_B2', 'CN_K', 'CN_G', 'CI_B2', 'CI_K', 'CI_G', 'WAVE', 'DRIVE', 'DRVN', 'DRVP', 'DDRV', 'OUTLN', 'OUTLP', 'DOUTL', 'TUNEF',
           'INC4H', 'INC4L', 'INC1', 'INC0', 'GEND', 'SLIM', 'OUTLV',
           'T0', 'T1', 'T2', 'T3', 'T4', 'T5', 'T6', 'T7', 'T8', 'T9')
VOICE_FIELDS = ('V_STATE', 'V_GEN', 'V_SGEN', 'V_PEND', 'V_PGEN', 'V_LINC', 'V_LVEL', 'V_LSLOT', 'V_L2', 'V_TIE',
                'V_KP', 'V_KCNT', 'V_ACC', 'V_AG', 'V_LS', 'V_L2C', 'V_MEG', 'V_VEG', 'V_RC2', 'V_CM',
                'V_CR', 'V_CV', 'V_GAINP', 'V_FRESH', 'V_SND', 'V_INCB', 'V_CONT', 'V_INCP', 'V_LSL')
SPEC_X = [('KRING', 32), ('DECS', dec_state_words())] + [(n, 1) for n in GLOBALS] + [(n, 1) for n in VOICE_FIELDS] + [('EFF', 12)]
LAYOUT, _END_STATE = _alloc(SPEC_X, 0x5000)
STATE_BEGIN, STATE_END = 0x5000, _END_STATE - 1
ARRAYS_SPEC = [('RAW', 21), ('SOUND', 16 * SOUND_WORDS), ('TB_B2', Z_ENTRIES), ('TB_KP', Z_ENTRIES),
               ('TB_RES', 33), ('TB_MEGC', 33), ('TB_SLIDEC', 33), ('TB_VEGC', 33), ('TB_RC2C', RC2C_N), ('TB_DRV', 33), ('TB_MK', 33), ('TB_TRF', 8), ('TB_TRL', 8),
               ('TB_DEC', 4 * DEC_SECTIONS), ('TANH', TANH_N)]
ARR_START = (_END_STATE + 0x1F) & ~0x1F
ARR, _ARR_END = _alloc(ARRAYS_SPEC, ARR_START)
LAYOUT.update(ARR)
assert LAYOUT['KRING'] % 32 == 0           # the constant ring (30 words, modulo 30) needs a base on a multiple of 32
assert _ARR_END <= 0x5A00, hex(_ARR_END)
LAYOUT.update({'G_OUT': 0x5A00, 'G_SR': 0x5A01, 'G_QN': 0x5A02})


def table_blocks():
    b2, kp = z_tables()
    res, megc, slidec, vegc, rc2c, drv = knob_tables()
    return (('b3_tbl_dec', LAYOUT['TB_DEC'], dec_ring_words()),
            ('b3_tbl_tanh', LAYOUT['TANH'], tanh_words()),
            ('b3_tbl_b2', LAYOUT['TB_B2'], b2),
            ('b3_tbl_kp', LAYOUT['TB_KP'], kp),
            ('b3_tbl_res', LAYOUT['TB_RES'], res),
            ('b3_tbl_megc', LAYOUT['TB_MEGC'], megc),
            ('b3_tbl_slidec', LAYOUT['TB_SLIDEC'], slidec),
            ('b3_tbl_vegc', LAYOUT['TB_VEGC'], vegc),
            ('b3_tbl_rc2c', LAYOUT['TB_RC2C'], rc2c),
            ('b3_tbl_drv', LAYOUT['TB_DRV'], drv),
            ('b3_tbl_mk', LAYOUT['TB_MK'], mk_table()),
            ('b3_tbl_trf', LAYOUT['TB_TRF'], transpose_words()[0]),
            ('b3_tbl_trl', LAYOUT['TB_TRL'], transpose_words()[1]),
            ('b3_tbl_sound', LAYOUT['SOUND'], sound_words()))


def table_data():
    return [w for _, _, words in table_blocks() for w in words]


def digest(words):
    return hashlib.sha256(b''.join(w.to_bytes(3, 'big') for w in words)).hexdigest()


# ---------------------------------------------------------------- constants as equ lines
def constants():
    """Named Q23 constants used by the engine."""
    zmax8 = Z_MAX / 8
    c = {
        'K127': q23(128.0 / 127.0 / 2),               # e / 127 = (e / 128) x K127 x 2
        'ZB0': q23(math.log2(C0 / FLO) / 8),
        'ZR': q23(math.log2(C1 / C0) / 8),
        'ZMAX': q23(zmax8),
        'SLO0': q23(SLOC / 8), 'SLO1': q23(SLOF / 8), 'SHI0': q23(SHIC / 8), 'SHI1': q23(SHIF / 8),
        'OFF0': q23(OFC), 'OFF1': q23(OFK),
        'S0': q23(TANH_S0),
        'X1': q23(TANH_X1),
        'AMPK': q23(1 - block_coef(ATTACK_TAU)),
        'MEGA': q23(block_coef(ACCENT_MEG_TAU)),
        'RELA': q23(block_coef(ACCENT_REL_TAU)),
        'RELN': q23(block_coef(NORMAL_REL_TAU)),
        'KILLR': q23(KILL_RATIO),
        'MEGAMP0': q23(MEG_AMP_NORMAL / 8),
        'NS0': u24(-q23(TANH_S0)),
        'KBU': q23(KBU), 'BUILDUP_DEF': BUILDUP_DEFAULT, 'BUILDUP_DEF16': BUILDUP_DEFAULT << 16, 'THRQ': ACCENT_THRESHOLD << 16,
        'RC2D': q23(block_coef(RC2_TAU)),
        'OUTL': q23(OUT_LEVEL),
        # the saturator of the drive (issue 170), u / 8 units: the clamp 5 / 8, x = (u / 8) (8 / SQ_A) + 5 / SQ_A on the TANH
        # grid (2 LSB up so x >= 0 at u = -5), u' / 8 = (SQ_A / 128) x 16 - 5 / 8
        'SATC': q23(SAT_U / 8), 'SATK': q23(8 / SQ_A), 'SATX': q23(SAT_U / SQ_A) + 2, 'SATM': q23(SQ_A / 128),
        'SOUND_WORDS': SOUND_WORDS, 'SOUND_CENTRES': SOUND_CENTRES,
        'KILL_GRACE_P1': KILL_GRACE + 1,
        'LS_SNAPH': int(LS_SNAP_REL / 16 * Q23), 'LS_SNAPL': int(round((LS_SNAP_REL / 16 * Q23 % 1) * (1 << 24))),
        'LS_TOP': q23(LS_MAX / 16),
        'KRING_DEC': 6, 'KRING_MOD': 6 + 4 * DEC_SECTIONS - 1,
        'DKB1': declick_words()[0], 'DKC': declick_words()[1], 'DKA2': declick_words()[2],
        'APC': ap_notch_words()[0], 'NTB0': ap_notch_words()[1], 'NTC': ap_notch_words()[2], 'NTA2': ap_notch_words()[3],
        'STATE_BEGIN': STATE_BEGIN, 'STATE_COUNT': STATE_END - STATE_BEGIN + 1,
    }
    for name, fc, fs in (('HP1', PRE_HP_HZ, FS4), ('FB', FB_HP_HZ, FS4), ('HP2', POST_HP_HZ, FS)):
        a1 = math.exp(-2 * math.pi * fc / fs)
        c[name + 'A'] = q23(a1)
        c[name + 'B'] = q23(0.5 * (1 + a1))
    return c


def equ_text():
    rows = ['; generated by tables.py: data layout and constants']
    for name, addr in LAYOUT.items():
        rows.append(f'{name} equ ${addr:x}')
    for name, v in constants().items():
        rows.append(f'{name} equ ${v:x}')
    for name, v in poly_equ().items():
        if v is not None:
            rows.append(f'{name} equ ${v:06x}')
    return '\n'.join(rows) + '\n'


if __name__ == '__main__':
    for name, _, words in table_blocks():
        print(f'{name:16s} {len(words):5d} {digest(words)[:16]}')
    print('state', hex(STATE_BEGIN), hex(STATE_END), 'arrays', hex(ARR_START), hex(_ARR_END))
    print('exp2', EXP2_COEF, 'log2', LOG2_COEF)
