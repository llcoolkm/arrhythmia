# SPDX-License-Identifier: MIT
"""FM 3.0.0 release bank: the 32 sound slots.

Written with the preset fields of tables.py in musical units: levels 0..1, ratios as coarse.fine, envelope times in
seconds (attack: time of the linear rise; decay and release: time for 60 dB; floor 0..1). Operators are numbered as in
the engine: op3 = M1 (feedback), op2 = C1, op1 = M2, op0 = C2. Algorithms are the YM2151 connections 0..7
(DX100 algorithm n + 1): 0 serial 3>2>1>0, 1 (3+2)>1>0, 2 (3+(2>1))>0, 3 ((3>2)+1)>0, 4 (3>2)+(1>0), 5 3>(2,1,0),
6 (3>2)+1+0, 7 all carriers. A modulator's level is its index: beta = 2 pi level x depth knob x envelope (rad).
An operator at level 0 is silent in every algorithm; two-operator sounds use connection 4 with one stack silent.
"""
import math

from dspvoice300fm import tables

NAMES = []


def attack_index(seconds):
    """Nearest attack table index for a linear rise time (tables.attack_table is 10 ms .. 8 s)."""
    table = tables.attack_table()
    steps = seconds * tables.FS / 32
    return min(range(128), key=lambda i: abs((tables.MAX / table[i]) - steps))


def decay_index(seconds):
    """Nearest decay table index for a 60 dB time (0.05 s .. 8 s; also the release table of the operators)."""
    def t(i):
        return 0.05 * 40 ** (i / 64) if i <= 64 else 2 * 4 ** ((i - 64) / 63)
    return min(range(128), key=lambda i: abs(math.log(t(i) / seconds)))


def op(level, ratio=1.0, detune=0, a=0.0, d=None, f=1.0, r=0.2, ks=0, vs=0, env=True):
    """level 0..1, ratio as a number (fraction in 1/64), envelope attack seconds (0 = the 10 ms floor), decay 60 dB
    seconds (None: no decay), floor, release seconds; ks 0..3, vs 0..7."""
    coarse, fine = int(ratio), round((ratio - int(ratio)) * 64)
    if fine == 64:
        coarse, fine = coarse + 1, 0
    enable = env and (d is not None or a > 0 or f < 1.0)
    return tables.preset_op(
        min(0x7FFFFF, round(level * 0x800000)), ratio6=coarse * 64 + fine, detune=detune, keyscale=ks, vsens=vs,
        attack=attack_index(a) if a > 0 else 0, decay=decay_index(d) if d else 127, floor=round(f * 127),
        release=decay_index(r), enable=bool(enable))


def lfo(rate_hz, depth, dest, wave=0, delay_s=0.0):
    """LFO word: rate in Hz (0.1 .. 25), depth 0..127, destinations (1 pitch, 2 FM depth, 4 amplitude), wave 0 sine,
    1 triangle, 2 square, 3 sample and hold, delay in seconds (steps of 43 ms up to 1.3 s)."""
    rate = min(range(128), key=lambda i: abs(math.log(0.1 * 250 ** (i / 127) / rate_hz)))
    return tables.preset_lfo(rate, depth, dest, wave, min(31, round(delay_s / 0.0426)))


def sound(name, algorithm, ops, feedback=0, vel=0, lfo=0):
    NAMES.append(name)
    return tables.preset(algorithm, ops, vel_index=vel, feedback=feedback, lfo=lfo)


OFF = op(0.0, env=False)


def bank():
    del NAMES[:]
    p = []
    # keys
    p.append(sound('E.PIANO 1', 4, [op(.46, 1, 4, d=4, f=0, r=.3, vs=2), op(.10, 1, d=1.5, f=.15, r=.3, vs=4),
                                    op(.46, 1, d=3, f=0, r=.3, vs=2), op(.22, 14, d=.35, f=.03, r=.2, vs=6, ks=1)], vel=6, lfo=lfo(4.5, 22, 4)))
    p.append(sound('E.PIANO 2', 4, [op(.46, 1, -3, d=3.5, f=0, r=.3, vs=2), op(.12, 7, d=.25, f=0, r=.2, vs=5),
                                    op(.46, 1, d=2.5, f=0, r=.3, vs=2), op(.28, 1, d=.6, f=.05, r=.2, vs=4)], vel=5, lfo=lfo(4.0, 18, 4)))
    p.append(sound('CLAVINET', 0, [op(.9, 1, d=1.2, f=.3, r=.05, vs=1), op(.25, 1, d=.2, f=.2, r=.05, vs=5),
                                   op(.30, 3, d=.15, f=.1, r=.05, vs=5), op(.2, 1, d=.3, f=.1, r=.05)], vel=8))
    p.append(sound('HARPSICHORD', 0, [op(.9, 1, d=1.5, f=.1, r=.04), op(.28, 2, d=.1, f=.3, r=.04),
                                      op(.10, 4, d=.05, f=0, r=.04), op(.1, 1, d=.2, f=.1, r=.04)], vel=3))
    p.append(sound('TINE PIANO', 4, [op(.46, 1, 5, d=3, f=0, r=.3, vs=2), op(.08, 1, d=.8, f=.1, r=.3, vs=4),
                                     op(.46, 1, d=2.5, f=0, r=.3, vs=2), op(.30, 5, d=.12, f=0, r=.15, vs=6, ks=1)], vel=7, lfo=lfo(5.0, 20, 4)))
    p.append(sound('FM PIANO', 1, [op(.8, 1, d=5, f=0, r=.3, vs=2), op(.30, 1, d=3, f=0, r=.3, vs=3),
                                   op(.12, 1, d=1.2, f=.1, r=.2, vs=4), op(.20, 14, d=.3, f=0, r=.15, vs=6, ks=1)], vel=6))
    # mallets and bells
    p.append(sound('VIBES', 4, [op(.45, 1, d=4, f=0, r=.5, vs=1), op(.12, 4, d=.6, f=0, r=.3, vs=3),
                                op(.45, 1, 2, d=5, f=0, r=.5, vs=1), op(.08, 10, d=.15, f=0, r=.2, vs=4)], vel=3, lfo=lfo(5.5, 45, 4)))
    p.append(sound('MARIMBA', 0, [op(.9, 1, d=1.1, f=0, r=.1, vs=1), op(.30, 4, d=.10, f=0, r=.05, vs=4), OFF, OFF], vel=4))
    p.append(sound('XYLOPHONE', 0, [op(.9, 1, d=.55, f=0, r=.06, vs=1), op(.35, 3, d=.07, f=0, r=.04, vs=4), OFF, OFF], vel=5))
    p.append(sound('GLOCKEN', 4, [op(.45, 4, d=2.5, f=0, r=.4, vs=1), op(.15, 7, d=.4, f=0, r=.2, vs=3),
                                  op(.40, 1, d=3, f=0, r=.4, vs=1), OFF], vel=4))
    p.append(sound('TUBE BELL', 1, [op(.7, 1, d=5, f=0, r=.8), op(.35, 3.5, d=2.5, f=0, r=.5, vs=2),
                                    op(.25, 1.41, d=1.5, f=0, r=.4), op(.2, 2.74, d=.9, f=0, r=.3)], vel=3))
    p.append(sound('CHURCH BELL', 0, [op(.6, .5, d=7, f=0, r=1.5), op(.30, 1.19, d=4, f=0, r=1), op(.2, 2.7, d=2.5, f=0, r=.6),
                                      op(.15, 5.4, d=1, f=0, r=.3)], vel=2))
    # bass
    p.append(sound('FM BASS', 4, [OFF, OFF, op(.85, 1, d=3, f=.6, r=.12, vs=2), op(.32, 1, d=.8, f=.25, r=.1, vs=5)], feedback=55, vel=4))
    p.append(sound('SLAP BASS', 4, [op(.3, .5, d=1.2, f=.4, r=.1), OFF, op(.8, 1, d=1.5, f=.3, r=.1, vs=2),
                                    op(.4, 3, d=.08, f=.05, r=.05, vs=6)], feedback=20, vel=6))
    p.append(sound('SUB BASS', 4, [op(.4, .5, d=None, f=1, r=.15), OFF, op(.6, 1, a=.01, r=.15), op(.08, 1, d=.5, f=.2, r=.1)], vel=1))
    p.append(sound('WOOD BASS', 0, [op(.8, 1, d=.9, f=.05, r=.08, vs=2), op(.25, 2, d=.12, f=0, r=.05, vs=4),
                                    op(.1, 1, d=.2, f=0, r=.05), op(.1, 1, d=.2, f=0, r=.05)], feedback=30, vel=4))
    p.append(sound('SYN BASS', 4, [OFF, OFF, op(.8, 1, d=6, f=.8, r=.1), op(.4, 1, d=1, f=.6, r=.08, vs=3)], feedback=70, vel=3))
    # brass and winds
    p.append(sound('BRASS', 0, [op(.85, 1, a=.06, d=2, f=.8, r=.15, vs=1), op(.4, 1, a=.10, d=1, f=.7, r=.1, vs=3),
                                op(.1, 1, f=.5, r=.1), op(.1, 1, r=.1)], feedback=20, vel=4, lfo=lfo(5.5, 16, 1, 0, 0.5)))
    p.append(sound('TRUMPET', 0, [op(.85, 1, a=.03, d=3, f=.9, r=.1, vs=1), op(.55, 1, a=.05, d=.5, f=.5, r=.08, vs=4),
                                  OFF, OFF], vel=5, lfo=lfo(5.5, 14, 1, 0, 0.4)))
    p.append(sound('FLUTE', 4, [OFF, OFF, op(.8, 1, a=.08, f=.9, r=.12), op(.03, 1, a=.1, f=.6, r=.1)], feedback=10, vel=2, lfo=lfo(5.0, 18, 1, 0, 0.4)))
    p.append(sound('CLARINET', 0, [op(.8, 1, a=.04, f=.9, r=.08), op(.25, 2, a=.06, f=.8, r=.08, vs=3), OFF, OFF], vel=3, lfo=lfo(5.0, 12, 1, 0, 0.3)))
    p.append(sound('SAX', 0, [op(.8, 1, a=.05, f=.9, r=.1), op(.3, 1, a=.08, d=1.5, f=.6, r=.1, vs=3),
                              op(.15, 1, f=.5, r=.1), op(.1, 1, r=.1)], feedback=40, vel=4, lfo=lfo(5.0, 20, 1, 0, 0.4)))
    # organ, strings, pads
    p.append(sound('ORGAN 1', 7, [op(.30, 1), op(.25, 2), op(.20, 3), op(.15, 4)], lfo=lfo(6.5, 10, 5)))
    p.append(sound('ORGAN 2', 7, [op(.30, .5), op(.30, 1), op(.20, 2), op(.10, 4)]))
    p.append(sound('STRINGS', 7, [op(.25, 1, -6, a=.25, r=.4), op(.25, 1, 6, a=.25, r=.4),
                                  op(.20, 2, -5, a=.3, r=.4), op(.20, 2, 7, a=.3, r=.4)], lfo=lfo(5.0, 22, 1, 0, 0.3)))
    p.append(sound('PAD', 1, [op(.6, 1, a=.4, r=.8), op(.2, 1, 3, a=.5, r=.8), op(.15, 2, a=.6, r=.8), op(.1, 1, -4, a=.6, r=.8)], lfo=lfo(0.9, 45, 2, 1)))
    p.append(sound('CHOIR', 6, [op(.30, 1, -4, a=.2, r=.5), op(.25, 2, 4, a=.25, r=.5), op(.25, 3, 0, a=.3, r=.5),
                                op(.12, 1, a=.3, f=.7, r=.4)], feedback=15, lfo=lfo(5.0, 25, 1, 0, 0.4)))
    # leads, plucks, percussion
    p.append(sound('SYN LEAD', 4, [op(.3, 1, 3, r=.1), op(.25, 1, r=.1), op(.8, 1, r=.1), op(.35, 1, r=.1)], feedback=35, vel=2, lfo=lfo(6.0, 30, 1, 0, 0.5)))
    p.append(sound('SQUARE LEAD', 4, [OFF, OFF, op(.8, 1, r=.1), op(.2, 2, r=.1)], vel=1))
    p.append(sound('PLUCK', 4, [op(.25, 1, -5, d=.7, f=0, r=.1), OFF, op(.8, 1, d=.5, f=0, r=.1, vs=2),
                                op(.35, 2, d=.1, f=0, r=.05, vs=5)], vel=5))
    p.append(sound('KALIMBA', 4, [OFF, OFF, op(.8, 1, d=1.2, f=0, r=.2, vs=2), op(.2, 4.2, d=.15, f=0, r=.1, vs=5)], vel=4))
    p.append(sound('STEEL DRUM', 0, [op(.8, 1, d=1.5, f=0, r=.2, vs=1), op(.4, 2.75, d=.3, f=0, r=.1, vs=3),
                                     op(.2, 1, d=.2, f=0, r=.1), OFF], vel=3))
    assert len(p) == 32, len(p)
    return p


def release_words():
    return [w for preset in bank() for w in preset]


# The classic grid of FM 1.0.0 (tables.classic_preset), named as in the FM 2.0 manifest: sixteen ratio families under
# connection 0 (serial), then the same sixteen under connection 4 (dual stack); slot = family + 16 x algorithm.
CLASSIC_NAMES = [f'Serial {i:02d}' for i in range(1, 17)] + [f'Dual {i:02d}' for i in range(1, 17)]


def release64_words():
    """The 64-sound bank: slots 0..31 the 32 sounds above, slots 32..63 the classic 32 (words of tables.classic_preset)."""
    return release_words() + [w for slot in range(32) for w in tables.classic_preset(slot)]


def names64():
    """The 64 sound names in slot order (the 32 names of bank() are filled by release_words())."""
    release_words()
    return list(NAMES) + CLASSIC_NAMES
