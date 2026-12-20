# SPDX-License-Identifier: MIT
"""Formant engine tables: published vowel data, derived coefficients, source waves, sounds.

Provenance (NOTICE.md):

* Formant frequencies F1..F4 and the fundamental F0 are the group means of the steady-state
  measurements of Hillenbrand, Getty, Clark and Wheeler (1995), "Acoustic characteristics of
  American English vowels", J. Acoust. Soc. Am. 97(5), 3099-3111, as listed by the authors in
  the file vowdata.ds of their data set (h95-alldata.zip). The numbers below are copied from
  that file (three decimals as printed), checked against the file of the SHA-256 below.
  Groups: m men, w women, c children. Vowels (file codes): a = ah "hod", e = ei "haid", i = iy "heed",
  o = oa "boat", u = uw "who'd".
* Bandwidths are not in the data set. They are computed from the formant frequency with the
  formula of Tappert, Martony and Fant (1963) above 500 Hz, B = 50 (1 + F^2 / 6e6), and the
  low-frequency form of Khodai-Joopari and Clermont (2002) below 500 Hz,
  B = 52.08333 (1 + (F - 500)^2 / 1e5).
* Formant levels are not tabulated at all: the engine filters in cascade (series), so the level
  of every formant follows from the frequencies and bandwidths. Only a loudness normalization
  per vowel is stored; it is computed here from the same model (equal RMS of the cascade output
  for the glottal source, averaged over fundamentals one octave either side of the group mean F0).
* The glottal source is the trigonometric flow pulse of Rosenberg (1971), "Effect of glottal
  pulse shape on the quality of natural vowels", J. Acoust. Soc. Am. 49, 583-590 (opening 40 %,
  closing 16 % of the period), differentiated and band-limited. The buzz wave has the harmonic
  phases of that pulse and the 1/h magnitudes of a sawtooth.
* The envelope rate table is the formant prototype's own (engines/formant/build.py).

All arithmetic is own code. The P layout is generated: build.py places every table at a label.
"""
import cmath
import hashlib
import math

FS = 48046.875
Q23 = 1 << 23
MAXQ = Q23 - 1
GROUPS = ('m', 'w', 'c')
GROUP_NAMES = {'m': 'male', 'w': 'female', 'c': 'child'}
VOWELS = 'aeiou'
H95_CODES = {'a': 'ah', 'e': 'ei', 'i': 'iy', 'o': 'oa', 'u': 'uw'}
# vowdata.ds group means: (F0, F1, F2, F3, F4) in Hz.
H95 = {
    'm': {'a': (126.578, 756.489, 1308.933, 2534.867, 3684.094),
          'e': (129.489, 476.089, 2089.867, 2691.909, 3649.205),
          'i': (138.622, 342.689, 2322.778, 3000.651, 3657.611),
          'o': (129.778, 497.733, 910.356, 2459.178, 3384.278),
          'u': (143.600, 379.667, 992.244, 2355.267, 3377.676)},
    'w': {'a': (212.313, 921.125, 1525.830, 2831.938, 4290.927),
          'e': (219.583, 535.479, 2525.625, 3049.864, 4308.316),
          'i': (227.333, 437.250, 2761.313, 3372.756, 4352.711),
          'o': (217.667, 555.458, 1035.521, 2828.292, 3927.610),
          'u': (235.563, 459.667, 1105.521, 2735.396, 4115.894)},
    'c': {'a': (230.978, 991.913, 1688.932, 2937.326, 4278.541),
          'e': (237.870, 565.043, 2649.370, 3322.841, 4419.889),
          'i': (246.109, 452.152, 3081.674, 3702.487, 4572.256),
          'o': (238.435, 598.913, 1139.955, 3005.652, 4186.791),
          'u': (246.587, 492.674, 1403.933, 2992.200, 4267.750)},
}
VOWDATA_DS_SHA256 = '8d9c75980d2b0c1cd64b928c9c13de519eafffc66d8c1ac64a9b0fc01af20d14'
H95_ZIP_SHA256 = '2560548591e3a726c88549b6dc9d226995616c26874d601c69fee8b9eee9d730'
H95_MIRROR = ('https://github.com/santiagobarreda/hillenbrand_et_al_1995 '
              '(hosted with permission of J. Hillenbrand)')

SOURCE_PEAK = 0.3               # three sources sum below 0.9
TABLE_LEN = 256                 # samples per source level
SOURCE_HARMONICS = (60, 20)     # level 0 below the level split, level 1 above
LEVEL_SPLIT_HZ = 466.0          # 60 x 466 Hz = 28 kHz: aliases fold above 20 kHz
F_CLAMP = 0x6CCCCC              # 0.85: SVF frequency coefficient ceiling, about 6.7 kHz
Q_MIN, Q_MAX = 0x028F5C, 0x79999A   # damping 0.02 .. 0.95
RECORD = 9                      # f1 q1 f2 q2 f3 q3 f4 q4 norm
SOUND_WORDS = 26                # 5 voicing words + 21 source centres (ids 0..20)


def q23(v):
    return max(-Q23, min(MAXQ, int(round(v * Q23)))) & 0xFFFFFF


def s24(w):
    return w - (1 << 24) if w & 0x800000 else w


# ---------------------------------------------------------------- bandwidths and the cascade model
def bandwidth(f):
    """Formant bandwidth in Hz (TMF 1963 above 500 Hz; Khodai-Joopari and Clermont 2002 below)."""
    if f < 500.0:
        return 52.08333 * (1.0 + (f - 500.0) ** 2 / 1e5)
    return 50.0 * (1.0 + f * f / 6e6)


def svf_coefficients(f_hz, b_hz):
    """Chamberlin state-variable coefficients: f = 2 sin(pi F / Fs), damping q = B / F."""
    return 2.0 * math.sin(math.pi * f_hz / FS), b_hz / f_hz


def svf_lowpass(freq, f, q):
    """Transfer function of one Chamberlin stage, low-pass output, at freq Hz (exact for the
    difference equations L += f B; H = x - L - q B; B += f H)."""
    u = cmath.exp(-2j * math.pi * freq / FS)
    band = f / ((1 - u) + f * f * u / (1 - u) + f * q * u)
    return f * u * band / (1 - u)


def cascade(freq, coefficients):
    out = 1.0
    for f, q in coefficients:
        out *= svf_lowpass(freq, f, q)
    return out


# ---------------------------------------------------------------- source waves
def rosenberg_flow(p, tp=0.40, tn=0.16):
    if p < tp:
        return 0.5 * (1.0 - math.cos(math.pi * p / tp))
    if p < tp + tn:
        return math.cos(math.pi * (p - tp) / (2.0 * tn))
    return 0.0


def glottal_spectrum(n=TABLE_LEN):
    """Complex harmonic coefficients 1..n/2-1 of the differentiated Rosenberg pulse."""
    flow = [rosenberg_flow(k / n) for k in range(n)]
    deriv = [flow[(k + 1) % n] - flow[k] for k in range(n)]
    return [sum(deriv[k] * cmath.exp(-2j * math.pi * h * k / n) for k in range(n)) / n for h in range(n // 2)]


def synth(coefs, harmonics, n=TABLE_LEN):
    return [sum(2.0 * (coefs[h] * cmath.exp(2j * math.pi * h * k / n)).real for h in range(1, harmonics + 1))
            for k in range(n)]


def source_waves():
    """(glottal, buzz) per level as float lists; one scale for every level and both waves, so the
    level change keeps every harmonic it keeps at the same amplitude."""
    g = glottal_spectrum()
    buzz = [0j] + [abs(g[1]) / h * (g[h] / abs(g[h]) if abs(g[h]) > 1e-12 else 1) for h in range(1, len(g))]
    waves = [(synth(g, hmax), synth(buzz, hmax)) for hmax in SOURCE_HARMONICS]
    peak = max(abs(v) for pair in waves for wave in pair for v in wave)
    scale = SOURCE_PEAK / peak
    return [([v * scale for v in gw], [v * scale for v in bw]) for gw, bw in waves], g


def source_table_words():
    """Interleaved (glottal, buzz - glottal) pairs: level 0 then level 1, 512 words each."""
    waves, _ = source_waves()
    words = []
    for gw, bw in waves:
        for k in range(TABLE_LEN):
            words += [q23(gw[k]), q23(bw[k] - gw[k])]
    return words


# ---------------------------------------------------------------- vowel records
def vowel_rows():
    """Per group and vowel: F0, (F, B) x 4, SVF coefficients and the RMS of the cascade for the
    glottal source around the group mean F0."""
    _, g = source_waves()
    rows = {}
    for grp in GROUPS:
        for v in VOWELS:
            f0, *fs = H95[grp][v]
            bs = [bandwidth(f) for f in fs]
            co = [svf_coefficients(f, b) for f, b in zip(fs, bs)]
            # Mean power over 25 fundamentals, one octave either side of the group mean, so the
            # normalization does not depend on where one harmonic falls against F1.
            power = 0.0
            for step in range(-12, 13):
                pitch = f0 * 2 ** (step / 12)
                for h in range(1, min(len(g), int(FS / 2 / pitch))):
                    power += (abs(g[h]) * abs(cascade(h * pitch, co))) ** 2 / 25
            levels = [20 * math.log10(abs(cascade(f, co)) / abs(cascade(fs[0], co))) for f in fs]
            rows[grp, v] = dict(f0=f0, F=fs, B=bs, coefficients=co, rms=math.sqrt(power), levels_db=levels)
    quiet = min(r['rms'] for r in rows.values())
    for r in rows.values():
        r['norm'] = quiet / r['rms']
    return rows


def formant_words():
    """Three groups x six records (a e i o u a: the last segment needs no modulo) x 9 words."""
    rows = vowel_rows()
    words = []
    for grp in GROUPS:
        for v in VOWELS + 'a':
            r = rows[grp, v]
            for f, q in r['coefficients']:
                words += [min(q23(f), F_CLAMP), q23(q)]
            words.append(q23(r['norm']))
    return words


def rate_words():
    """Envelope rates per block: 0.9 x r^i, r = (6.5e-4 / 0.9)^(1/127) (the prototype's table)."""
    r = (6.5e-4 / 0.9) ** (1 / 127)
    return [q23(0.9 * r ** i) for i in range(128)]


# ---------------------------------------------------------------- sounds
# Voicing: group (0 male, 1 female, 2 child), vowel (0..4 = a e i o u), ensemble sources 1..3,
# detune of the extra sources in cents. Each sound has a centre per knob: the value the knob
# plays at 64. The engine maps a knob piecewise linearly through (0, 0), (64, centre), (127, 127),
# so every knob moves its value over the whole travel on every sound (review MAJOR-2). The
# centres are written as offsets from a reference value per knob (the WP1 defaults, with which
# the sounds were designed), clamped to 1..126 so neither half of the travel is flat; CENTRES
# overrides a clamped value where the clamp would lose the sound's character.
REFERENCE = {1: 10, 2: 64, 3: 110, 4: 40, 5: 64, 6: 64, 7: 0, 9: 0, 10: 64, 11: 64, 17: 64, 18: 48, 19: 40, 20: 30}
CENTRE_MIN, CENTRE_MAX = 1, 126
NO_CENTRE = 0xFFFFFF            # sources 0 (morph: knob - 64 is a vowel offset), 8, 12..16
SOURCE_IDS = {'morph': 0, 'attack': 1, 'decay': 2, 'sustain': 3, 'release': 4, 'shift': 5, 'bandwidth': 6,
              'breath': 7, 'buzz': 9, 'menv_amount': 10, 'menv_decay': 11, 'vib_rate': 17, 'vib_depth': 18,
              'vib_delay': 19, 'drift': 20}
SOUNDS = (
    ('Choir Ah', 1, 0, 3, 11, dict(attack=30, release=25, breath=12, vib_depth=6, drift=25)),
    ('Choir Oo', 1, 4, 3, 11, dict(attack=34, release=30, breath=10, vib_depth=6, drift=25)),
    ('Monk Om', 0, 4, 2, 7, dict(attack=20, release=20, menv_amount=-26, menv_decay=-24, vib_depth=-40,
                                 shift=-6)),
    ('Tenor Ee', 0, 2, 1, 0, dict(attack=12, vib_depth=16, vib_delay=20)),
    ('Soprano Oh', 1, 3, 1, 0, dict(attack=14, vib_depth=26, vib_rate=6, vib_delay=24)),
    ('Vowel Lead', 0, 0, 1, 0, dict(buzz=60, bandwidth=-14, vib_depth=6)),
    ('Talk Bass', 0, 3, 1, 0, dict(buzz=90, shift=-20, menv_amount=40, menv_decay=-30, vib_depth=-60,
                                   sustain=-30, release=-20)),
    ('Yoi Sweep', 2, 3, 1, 0, dict(menv_amount=-50, menv_decay=-10, buzz=30)),
    ('Whisper', 1, 0, 1, 0, dict(breath=127, vib_depth=-60, drift=-40)),
    ('Robot', 0, 1, 1, 0, dict(buzz=127, bandwidth=-30, vib_depth=-127, drift=-127)),
    ('Throat', 0, 3, 1, 0, dict(bandwidth=-60, buzz=40, menv_amount=20, menv_decay=-40, vib_depth=-60)),
    ('Wah Pad', 1, 0, 3, 13, dict(attack=50, release=40, menv_amount=-30, menv_decay=-46, breath=8)),
    ('Kids Choir', 2, 0, 3, 13, dict(attack=30, release=25, breath=14, vib_depth=4, drift=30)),
    ('Ghost', 1, 4, 2, 9, dict(breath=70, shift=10, attack=44, release=40, vib_rate=-30, vib_depth=10)),
    ('Vowel Pluck', 0, 0, 1, 0, dict(decay=-36, sustain=-110, release=-30, menv_amount=-44, menv_decay=-40,
                                     buzz=50, vib_depth=-60)),
    ('Giant', 0, 0, 2, 6, dict(shift=-30, attack=20, release=20, vib_rate=-20)),
)
DEFAULT_SOUND = 0


def detune_factor(cents):
    """Increment factor 2^(cents / 1200), stored halved (Q23)."""
    return q23(2 ** (cents / 1200) / 2)


CENTRES = {'Whisper': {7: 112}, 'Robot': {9: 112}}
# Issue #120 (owner's rulings 2026-11-13): attack, decay and release (sources 1, 2, 4) take the knob as an OFFSET from
# the sound's centre, e = clamp(k + c - 64, 0, 127), then the prototype rate table: at 64 every sound plays its
# centre, and the times keep one log slope (2.5 x per 16 steps) over the whole travel. Through the piecewise bend
# the lower half was squeezed (Choir Ah attack centre 40: knob 0..64 gave 1.3..7.3 ms). The sound table holds an
# offset centre as OFFSET_FLAG | c << 16. Sustain (3) and the other knobs keep the bend.
OFFSET = (1, 2, 4)
OFFSET_FLAG = 0x800000


def centres(slot):
    """Centre per source id 0..20 (None for a source without a centre)."""
    name, _, _, _, _, offsets = SOUNDS[slot]
    out = [None] * 21
    for sid, ref in REFERENCE.items():
        key = next((k for k, v in SOURCE_IDS.items() if v == sid), None)
        out[sid] = max(CENTRE_MIN, min(CENTRE_MAX, ref + offsets.get(key, 0)))
    for sid, value in CENTRES.get(name, {}).items():
        out[sid] = value
    assert all(c is None or CENTRE_MIN <= c <= CENTRE_MAX for c in out)
    return out


def knob_map(k, c, sid=None):
    """The engine's map in exact integer arithmetic: e << 16 for knob k and centre c (None: k << 16); for an
    offset source (sid in OFFSET) e = clamp(k + c - 64, 0, 127)."""
    if c is None:
        return k << 16
    if sid in OFFSET:
        return max(0, min(127, k + c - 64)) << 16
    cq = c << 16
    if k < 64:
        return (cq * (k << 17)) >> 23
    factor = (127 - k) * 0x20820
    return (127 << 16) - (((127 << 16) - cq) * factor >> 23) - (1 if ((127 << 16) - cq) * factor & 0x7FFFFF else 0)


def sound_words():
    words = []
    for slot, (name, group, vowel, ens, cents, offsets) in enumerate(SOUNDS):
        rec = [group, vowel, ens, detune_factor(cents), detune_factor(-cents)]
        rec += [NO_CENTRE if c is None else (OFFSET_FLAG if sid in OFFSET else 0) | c << 16 for sid, c in enumerate(centres(slot))]
        assert len(rec) == SOUND_WORDS and len(name) <= 12
        words += rec
    return words


# ---------------------------------------------------------------- the P layout
# (symbol, X destination, words): copied from P to X at initialization.
def table_blocks():
    return (('fmt_tbl_source', 0x5000, source_table_words()),
            ('fmt_tbl_formant', 0x5400, formant_words()),
            ('fmt_tbl_rate', 0x54B0, rate_words()),
            ('fmt_tbl_sound', 0x5530, sound_words()))


def table_data():
    return [w for _, _, words in table_blocks() for w in words]


def digest(words):
    return hashlib.sha256(b''.join(w.to_bytes(3, 'big') for w in words)).hexdigest()


if __name__ == '__main__':
    rows = vowel_rows()
    for (grp, v), r in rows.items():
        print(grp, v, ' '.join(f'{f:7.1f}/{b:5.1f}' for f, b in zip(r['F'], r['B'])),
              ' levels', ' '.join(f'{x:6.1f}' for x in r['levels_db']), f' norm {r["norm"]:.3f}')
    for name, _, words in table_blocks():
        print(name, len(words), digest(words))
