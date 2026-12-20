# SPDX-License-Identifier: MIT
"""FM sound bank: 64 sounds as 56-byte records (record.py).

Written in musical units: levels 0..1 (7-bit in the record), ratios as coarse.fine, envelope times in seconds (attack: the
linear rise, decay and release: the 60 dB time, floor 0..1). Operators are numbered as in the engine: op3 = M1 (feedback),
op2 = C1, op1 = M2, op0 = C2. Algorithms are the YM2151 connections 0..7 (DX100 algorithm n + 1): 0 serial 3>2>1>0,
1 (3+2)>1>0, 2 (3+(2>1))>0, 3 ((3>2)+1)>0, 4 (3>2)+(1>0), 5 3>(2,1,0), 6 (3>2)+1+0, 7 all carriers. A modulator's level is
its index: beta = 2 pi level x brightness x envelope (rad), brightness 1 at macro 6 = 64 and at most 2. Every operator has an
envelope: attack (at least 10 ms), decay to the floor, release; the carriers' envelopes are the amplitude of the sound.
"""
from dspvoice300fm import record
from dspvoice300fm.release_bank import attack_index, decay_index

NAMES = []


def op(level, ratio=1.0, detune=0, a=0.0, d=None, f=1.0, r=0.2, ks=0, vs=0, env=True):
    """level 0..1, ratio as a number (fraction in 1/64), detune -32..31 (steps of 1/4096 of the increment), attack seconds
    (0: the 10 ms floor), decay 60 dB seconds (None: no decay), floor 0..1, release 60 dB seconds; ks 0..3, vs 0..7."""
    coarse, fine = int(ratio), round((ratio - int(ratio)) * 64)
    if fine == 64:
        coarse, fine = coarse + 1, 0
    return dict(level=min(127, round(level * 127)), coarse=coarse, fine=fine, detune=32 + detune,
                attack=attack_index(a) if a > 0 else 0, decay=decay_index(d) if d else 127,
                sustain=round(f * 127), release=decay_index(r), ks=ks, vs=vs)


def lfo(rate_hz, depth, dest, wave=0, delay_s=0.0):
    """rate in Hz (0.1 .. 25), depth 0..127, destinations (1 pitch, 2 brightness, 4 volume), wave 0 sine, 1 triangle,
    2 square, 3 sample and hold, delay in seconds (steps of 43 ms up to 1.3 s)."""
    import math
    rate = min(range(128), key=lambda i: abs(math.log(0.1 * 250 ** (i / 127) / rate_hz)))
    return (rate, depth, min(31, round(delay_s / 0.0426)), wave, dest)


def sound(name, algorithm, ops, feedback=0, vel=0, lfo=(0, 0, 0, 0, 0)):
    NAMES.append(name)
    return name, record.make_record(algorithm, ops, feedback, vel, lfo)


OFF = op(0.0)


def drafts():
    """The 32 draft sounds of the fm3 lane (release_bank.py), as records."""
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




# ---------------------------------------------------------------- the curated bank (stage 1)
# Operator lists are [op0 = C2, op1 = M2, op2 = C1, op3 = M1 (feedback)]. Measured engine rules the bank obeys: the carrier
# levels of a sound sum to less than 1.0 (a sum of 1.0 or more wraps around at the output), op3 feedback is scaled by op3's own
# level (level 0.5 with any feedback is noise, level 0.2 stays harmonic up to 120).
CARRIERS = {0: (0,), 1: (0,), 2: (0,), 3: (0,), 4: (0, 2), 5: (0, 1, 2), 6: (0, 1, 2), 7: (0, 1, 2, 3)}


def checked(name, algorithm, ops, **kw):
    total = sum(ops[k]['level'] for k in CARRIERS[algorithm])
    assert total <= 125, (name, total)
    assert len(name) <= 12 and name == name.upper(), name
    return sound(name, algorithm, ops, **kw)


def overrides():
    """Draft sounds changed (same names): wrap fixes and level balance. Every other draft is used as drafted."""
    o = {}
    # wrap fixes: the drafts' carrier levels sum to 1.05 .. 1.1, which wraps at the attack (measured)
    o['SLAP BASS'] = checked('SLAP BASS', 4, [op(.25, .5, d=1.2, f=.4, r=.1), OFF, op(.72, 1, d=1.5, f=.3, r=.1, vs=2),
                                              op(.4, 3, d=.08, f=.05, r=.05, vs=6)], feedback=20, vel=6)
    o['SYN LEAD'] = checked('SYN LEAD', 4, [op(.18, 1, 3, r=.1), op(.25, 1, r=.1), op(.52, 1, r=.1), op(.35, 1, r=.1)],
                            feedback=35, vel=2, lfo=lfo(6.0, 30, 1, 0, 0.5))
    o['PLUCK'] = checked('PLUCK', 4, [op(.22, 1, -5, d=.7, f=0, r=.1), OFF, op(.74, 1, d=.5, f=0, r=.1, vs=2),
                                      op(.35, 2, d=.1, f=0, r=.05, vs=5)], vel=5)
    # level balance (rms of the first 0.85 s against the bank median)
    o['SUB BASS'] = checked('SUB BASS', 4, [op(.29, .5, d=None, f=1, r=.15), OFF, op(.43, 1, a=.01, r=.15),
                                            op(.08, 1, d=.5, f=.2, r=.1)], vel=1)
    o['CLARINET'] = checked('CLARINET', 0, [op(.48, 1, a=.04, f=.9, r=.08), op(.25, 2, a=.06, f=.8, r=.08, vs=3), OFF, OFF],
                            vel=3, lfo=lfo(5.0, 12, 1, 0, 0.3))
    o['SQUARE LEAD'] = checked('SQUARE LEAD', 4, [OFF, OFF, op(.44, 1, r=.1), op(.2, 2, r=.1)], vel=1)
    o['FLUTE'] = checked('FLUTE', 4, [OFF, OFF, op(.6, 1, a=.08, f=.9, r=.12), op(.03, 1, a=.1, f=.6, r=.1)], feedback=10,
                         vel=2, lfo=lfo(5.0, 18, 1, 0, 0.4))
    o['STRINGS'] = checked('STRINGS', 7, [op(.32, 1, -6, a=.15, r=.4), op(.22, 1, 6, a=.15, r=.4),
                                          op(.24, 2, -5, a=.18, r=.4), op(.18, 2, 7, a=.18, r=.4)],
                           lfo=lfo(5.0, 22, 1, 0, 0.3))
    o['SAX'] = checked('SAX', 0, [op(.70, 1, a=.05, f=.9, r=.1), op(.3, 1, a=.08, d=1.5, f=.6, r=.1, vs=3),
                                  op(.15, 1, f=.5, r=.1), op(.1, 1, r=.1)], feedback=40, vel=4, lfo=lfo(5.0, 20, 1, 0, 0.4))
    o['TRUMPET'] = checked('TRUMPET', 0, [op(.78, 1, a=.03, d=3, f=.9, r=.1, vs=1), op(.55, 1, a=.05, d=.5, f=.5, r=.08, vs=4),
                                          OFF, OFF], vel=5, lfo=lfo(5.5, 14, 1, 0, 0.4))
    # DC fix: op1 (1:1 modulator of the only carrier op0) carried detune 3, op0 none: DC +0.0126 at v127 (measured)
    o['PAD'] = checked('PAD', 1, [op(.6, 1, a=.4, r=.8), op(.2, 1, 0, a=.5, r=.8), op(.15, 2, a=.6, r=.8), op(.1, 1, -4, a=.6, r=.8)],
                       lfo=lfo(0.9, 45, 2, 1))
    return o


PERCUSSIVE = set()


def perc(t):
    PERCUSSIVE.add(t[0])
    return t


def new_sounds():
    p = []
    a = p.append
    # ---------------- page 1 row 4: FM keys
    # FELT KEYS: soft felted FM piano, low index, short-ish decay, octave layer for body
    a(perc(checked('FELT KEYS', 4, [op(.30, 2, d=1.2, f=0, r=.3, vs=3), op(.04, 1, d=.3, f=0, r=.2, vs=3),
                                    op(.55, 1, a=.015, d=2.2, f=0, r=.35, vs=3), op(.10, 1, d=.4, f=.15, r=.2, vs=4)], vel=4)))
    # PERC ORGAN: drawbar organ with the decaying third harmonic percussion and a key click
    a(checked('PERC ORGAN', 6, [op(.33, 1, r=.12), op(.25, 2, r=.12), op(.38, 3, d=.5, f=0, r=.1, vs=2),
                                op(.05, 1, d=.06, f=0, r=.05)], lfo=lfo(6.0, 8, 1)))
    # DIGI PIANO: DX style bright acoustic piano, 3:1 hammer bite over a 1:1 body
    a(perc(checked('DIGI PIANO', 2, [op(.80, 1, d=3.5, f=0, r=.35, vs=2), op(.20, 1, d=1.5, f=.1, r=.3, vs=4),
                                     op(.15, 3, d=.4, f=0, r=.2, vs=4), op(.12, 1, d=.8, f=.1, r=.2, vs=3)], feedback=20, vel=6)))
    # BELL PIANO: mellow electric piano layered with an inharmonic 3 : 1.41 bell
    a(perc(checked('BELL PIANO', 4, [op(.50, 1, d=3, f=0, r=.4, vs=2), op(.10, 1, d=1, f=.1, r=.3, vs=3),
                                     op(.35, 3, d=1.8, f=0, r=.5, vs=2), op(.18, 1.41, d=1.2, f=0, r=.3, vs=3)], vel=4)))
    # SYNTH ORGAN: one feedback modulator into three carriers at 1, 2, 4: buzzy sustained organ
    a(checked('SYNTH ORGAN', 5, [op(.35, 1, r=.12), op(.28, 2, r=.12), op(.20, 4, r=.12), op(.12, 1, r=.1)], feedback=60,
              lfo=lfo(6.0, 8, 1)))
    # GLASS KEYS: glassy keys, 1:7 shimmer sidebands plus a fourth harmonic carrier
    a(perc(checked('GLASS KEYS', 4, [op(.30, 4, d=1.2, f=0, r=.4, vs=2), op(.05, 1, d=.5, f=0, r=.3),
                                     op(.45, 1, 2, d=2.5, f=.1, r=.6, vs=2), op(.11, 7, 2, d=1.5, f=.2, r=.4, vs=3)], vel=3)))
    # SYNTH CLAV: serial feedback chain, sharp decaying index, funky and bright
    a(perc(checked('SYNTH CLAV', 0, [op(.85, 1, d=1, f=.25, r=.06, vs=2), op(.42, 1, d=.6, f=.2, r=.05, vs=4),
                                     op(.25, 2, d=.4, f=.15, r=.05), op(.15, 1, d=.4, f=.15, r=.05)], feedback=40, vel=4)))
    # CRYSTAL KEYS: very bright bell keys, 14:1 and 7:3 tines
    a(perc(checked('CRYSTAL KEYS', 4, [op(.35, 3, d=1.5, f=0, r=.4, vs=2), op(.30, 7, d=.5, f=0, r=.2, vs=4),
                                       op(.45, 1, d=2.5, f=0, r=.4, vs=2), op(.38, 14, d=.7, f=.05, r=.2, vs=5)], vel=3)))
    # ---------------- page 2 row 3: acoustic basses
    # MUTED BASS: palm muted electric bass, short dark thump
    a(perc(checked('MUTED BASS', 4, [OFF, OFF, op(.85, 1, d=.5, f=0, r=.06, vs=2), op(.12, 1, d=.08, f=.05, r=.05, vs=4)],
                   feedback=10, vel=4)))
    # FRETLESS: fretless bass, the index swells after the attack (the mwah), light vibrato
    a(checked('FRETLESS', 4, [OFF, OFF, op(.80, 1, d=4, f=.3, r=.15, vs=2), op(.20, 1, a=.12, d=.8, f=.2, r=.1, vs=3)],
              vel=3, lfo=lfo(5.0, 8, 1, 0, .5)))
    # BOWED BASS: arco double bass, slow bow attack, rosin feedback, delayed vibrato
    a(checked('BOWED BASS', 4, [op(.18, 2, a=.2, r=.25), op(.06, 3, a=.3, r=.2), op(.51, 1, a=.15, r=.25),
                                op(.22, 1, a=.2, f=.9, r=.2)], feedback=25, lfo=lfo(5.0, 14, 1, 0, .4)))
    # TUBA: low brass, slow index rise with the breath, darker than BRASS
    a(checked('TUBA', 0, [op(.70, 1, a=.07, d=2, f=.8, r=.12, vs=1), op(.22, 1, a=.1, d=.8, f=.6, r=.1, vs=3),
                          op(.04, 1, f=.5, r=.1), OFF], vel=4, lfo=lfo(5.0, 10, 1, 0, .5)))
    # FINGER BASS: finger plucked electric bass, warm with a little string brightness
    a(perc(checked('FINGER BASS', 4, [op(.10, 2, d=.5, f=0, r=.08), op(.05, 1, d=.2, f=0, r=.05), op(.75, 1, d=2.5, f=.2, r=.1, vs=2),
                                      op(.16, 1, d=.35, f=.25, r=.08, vs=4)], feedback=15, vel=4)))
    # PICK BASS: picked electric bass, bright pick click and growl
    a(perc(checked('PICK BASS', 4, [op(.25, 4, d=.15, f=0, r=.05, vs=4), op(.12, 1, d=.12, f=0, r=.05),
                                    op(.70, 1, d=2, f=.25, r=.08, vs=2), op(.42, 1, d=1.0, f=.4, r=.06, vs=5)], feedback=30, vel=3)))
    # ---------------- page 2 row 4: synth basses
    # BOOM BASS: 808 style long decaying sine with a click
    a(perc(checked('BOOM BASS', 4, [OFF, OFF, op(.85, 1, d=2.5, f=0, r=.3, vs=1), op(.30, 1, d=.05, f=0, r=.05)], vel=2)))
    # REESE BASS: two detuned feedback stacks (1 and 1 + 1/64), slow phasing
    a(checked('REESE BASS', 4, [op(.48, 1 + 1 / 64, r=.12), op(.22, 1 + 1 / 64, f=.9, r=.1), op(.48, 1, -10, r=.12),
                                op(.22, 1, -10, f=.9, r=.1)], feedback=15))
    # WOBBLE BASS: brightness LFO at 2.5 Hz on a feedback stack
    a(checked('WOBBLE BASS', 4, [OFF, OFF, op(.58, 1, r=.12), op(.25, 1, r=.1)], feedback=30, lfo=lfo(2.5, 100, 2)))
    # ACID BASS: serial feedback chain with a fast decaying index and strong velocity to brightness
    a(checked('ACID BASS', 0, [op(.95, 1, d=1.5, f=.5, r=.08), op(.60, 1, d=.6, f=.3, r=.06, vs=5), op(.20, 2, d=.5, f=.25, r=.05),
                               op(.15, 1, d=.4, f=.3, r=.05)], feedback=60, vel=4))
    # SYNC BASS: a 3:1 modulator sweeping down gives a sync like bark, sub octave carrier underneath
    a(checked('SYNC BASS', 4, [op(.22, .5, r=.1), OFF, op(.45, 1, r=.1), op(.90, 3, d=.8, f=.4, r=.08, vs=3)], vel=3))
    # ---------------- page 3 row 3: winds
    # OBOE: nasal double reed, a 3:1 modulator into a 1:1 modulator, delayed vibrato
    a(checked('OBOE', 1, [op(.55, 1, a=.04, f=.9, r=.1), op(.25, 1, a=.05, f=.85, r=.08, vs=2), op(.12, 3, a=.06, f=.9, r=.08),
                          op(.05, 1, r=.08)], feedback=25, vel=3, lfo=lfo(5.0, 14, 1, 0, .35)))
    # ---------------- page 3 row 4: pads and leads
    # SINE LEAD: near sine lead with a delayed vibrato
    a(checked('SINE LEAD', 4, [OFF, OFF, op(.45, 1, r=.15), op(.04, 2, r=.1)], lfo=lfo(5.5, 25, 1, 0, .3)))
    # SWEEP PAD: two detuned slow stacks under a slow triangle brightness sweep
    a(checked('SWEEP PAD', 4, [op(.37, 1, -3, a=.45, r=1.2), op(.15, 2, a=.6, r=1), op(.37, 1, 3, a=.45, r=1.2),
                               op(.18, 1, 3, a=.6, r=1)], lfo=lfo(.25, 70, 2, 1)))
    # BELL PAD: an inharmonic 4 : 1.41 bell strike over a slowly rising pad
    a(checked('BELL PAD', 4, [op(.58, 1, a=.5, r=1.2), op(.06, 1, a=.6, r=1), op(.36, 4, d=2, f=0, r=.8),
                              op(.12, 1.41, d=1.5, f=0, r=.5)], lfo=lfo(4.5, 10, 4)))
    # SYN BRASS: two detuned feedback stacks with a brassy index envelope, poly stab
    a(checked('SYN BRASS', 4, [op(.45, 1, -2, a=.03, d=1, f=.8, r=.2), op(.30, 1, -2, a=.08, d=.5, f=.5, r=.15, vs=4),
                               op(.36, 1, 2, a=.03, d=1, f=.8, r=.2), op(.30, 1, 2, a=.08, d=.5, f=.5, r=.15, vs=4)],
              feedback=30, vel=6))
    # SAW LEAD: heavy feedback stack (saw like) doubled by a detuned 1:1 stack, delayed vibrato
    a(checked('SAW LEAD', 4, [op(.25, 1, 8, r=.1), op(.45, 1, 8, r=.1), op(.47, 1, r=.1), op(.22, 1, r=.1)], feedback=110,
              lfo=lfo(5.5, 20, 1, 0, .4)))
    # ---------------- page 4 row 4: metallic and percussive FM
    # FM TOM: low tom, a sine body struck by a short burst of feedback noise
    a(perc(checked('FM TOM', 4, [OFF, OFF, op(.80, 1, d=.7, f=0, r=.2, vs=3), op(.15, 1, d=.03, f=0, r=.05)], feedback=127, vel=3)))
    # LOG DRUM: wooden slit drum, partials 1, 2.76, 5.4 that die fast
    a(perc(checked('LOG DRUM', 6, [op(.10, 5.4, d=.08, f=0, r=.05), op(.25, 2.76, d=.2, f=0, r=.08),
                                   op(.50, 1, d=.5, f=0, r=.1, vs=2), op(.10, 2, d=.05, f=0, r=.05)], vel=3)))
    # GONG: inharmonic carriers 1 and 2.27 with modulators that bloom in slowly, long decay
    a(perc(checked('GONG', 4, [op(.35, 2.27, a=.05, d=5, f=0, r=1.6), op(.15, 3.58, a=.8, d=4, f=0, r=1.2),
                               op(.55, 1, a=.02, d=7, f=0, r=2), op(.25, 1.41, a=.5, d=5, f=0, r=1.5)])))
    # COWBELL: two square-ish partials near 2 and 2.97 x the note (523 and 777 Hz at C4)
    a(perc(checked('COWBELL', 4, [op(.40, 2.97, d=.45, f=0, r=.1), op(.10, 5.94, d=.45, f=0, r=.1),
                                  op(.50, 2, d=.5, f=0, r=.1), op(.12, 4, d=.5, f=0, r=.1)], vel=2)))
    # CLANG: one feedback modulator at 1.41 into carriers 1, 2.76, 5.4: metal bar clang
    a(perc(checked('CLANG', 5, [op(.30, 1, d=1.2, f=0, r=.3), op(.30, 2.76, d=.8, f=0, r=.2), op(.30, 5.4, d=.6, f=0, r=.15),
                                op(.38, 1.41, d=.8, f=0, r=.2)], feedback=20, vel=3)))
    # NOISE HIT: snare like, a feedback noise modulator on a short carrier plus a 1.5 tone body
    a(perc(checked('NOISE HIT', 4, [op(.30, 1.5, d=.12, f=0, r=.08), op(.05, 1, d=.1, f=0, r=.05), op(.60, 1, d=.25, f=0, r=.15),
                                    op(.60, 1, d=.3, f=0, r=.1)], feedback=127, vel=4)))
    # HI HAT: very bright metallic noise, closed hat length
    a(perc(checked('HI HAT', 4, [op(.20, 11.7, d=.08, f=0, r=.05), op(.50, 13.2, d=.08, f=0, r=.05), op(.70, 7, d=.1, f=0, r=.06),
                                 op(.80, 9.3, d=.1, f=0, r=.05)], feedback=127, vel=4)))
    assert len(p) == 32, len(p)
    return p


DRAFT_PERCUSSIVE = {'E.PIANO 1', 'E.PIANO 2', 'TINE PIANO', 'FM PIANO', 'CLAVINET', 'HARPSICHORD', 'VIBES', 'MARIMBA',
                    'XYLOPHONE', 'GLOCKEN', 'TUBE BELL', 'CHURCH BELL', 'KALIMBA', 'STEEL DRUM', 'PLUCK', 'WOOD BASS',
                    'SLAP BASS'}

LAYOUT = [
    # page 1 keys
    'TINE PIANO', 'ORGAN 2', 'E.PIANO 2', 'HARPSICHORD', 'CLAVINET', 'E.PIANO 1', 'FM PIANO', 'ORGAN 1',
    'FELT KEYS', 'PERC ORGAN', 'DIGI PIANO', 'BELL PIANO', 'SYNTH CLAV', 'SYNTH ORGAN', 'GLASS KEYS', 'CRYSTAL KEYS',
    # page 2 bass
    'MUTED BASS', 'FINGER BASS', 'WOOD BASS', 'SLAP BASS', 'FRETLESS', 'TUBA', 'BOWED BASS', 'PICK BASS',
    'SUB BASS', 'BOOM BASS', 'FM BASS', 'REESE BASS', 'WOBBLE BASS', 'ACID BASS', 'SYN BASS', 'SYNC BASS',
    # page 3 winds and leads
    'FLUTE', 'STRINGS', 'CHOIR', 'TRUMPET', 'CLARINET', 'SAX', 'BRASS', 'OBOE',
    'SWEEP PAD', 'PAD', 'SINE LEAD', 'SYN BRASS', 'SQUARE LEAD', 'BELL PAD', 'SYN LEAD', 'SAW LEAD',
    # page 4 bells and percussion
    'VIBES', 'KALIMBA', 'MARIMBA', 'XYLOPHONE', 'STEEL DRUM', 'GLOCKEN', 'CHURCH BELL', 'TUBE BELL',
    'FM TOM', 'PLUCK', 'LOG DRUM', 'GONG', 'COWBELL', 'CLANG', 'NOISE HIT', 'HI HAT',
]


def bank():
    del NAMES[:]
    o = overrides()
    d = [o.get(n, (n, r)) for n, r in drafts()]
    PERCUSSIVE.clear()
    PERCUSSIVE.update(DRAFT_PERCUSSIVE)
    by = dict(d + new_sounds())
    assert len(by) == 64 and len(LAYOUT) == 64 and set(LAYOUT) == set(by), sorted(set(LAYOUT) ^ set(by))
    return [(n, by[n]) for n in LAYOUT]
