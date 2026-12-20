# SPDX-License-Identifier: MIT
"""Data layout of the resonator engine: every address the engine may touch, by name.

Platform 1 grants windows 0 X:4E00..4E8F, 1 X:5000..5BFF and 2 Y:3400..3FFF (mask 0x07; frozen page rev 10).
WP6 (owner, 2026-11-11): every word lives in these three windows. The four main lines are 878 words (146 shorter;
WP6b: A1 in tune), so the string models play no lower than 54.97 Hz, and the data of the old windows 3..5 sits in
the 146-word tail of
each 1,024-word line block (X: F0, F1, F2; Y: FY). A line is a modulo buffer at its 1,024-aligned base.
"""

VOICES = 4
MODES = 28                    # resonators per voice

# Window 0, core state.
OUTBASE = 0x4E00              # output base captured at block entry
T0, T1, T2, T3 = 0x4E01, 0x4E02, 0x4E03, 0x4E04   # routine scratch; T3: the exciter sounds
SRC = 0x4E08                  # raw sources 0..11
BANK = 0x4E14                 # raw source 16 (choice bank A)
SVC = 0x4E15                  # entries left to consume in this block
RR = 0x4E16                   # round-robin voice of the modal coefficient pass
LFOPH = 0x4E17                # vibrato phase (one cycle = 1.0)
RNG = 0x4E18                  # noise generator
LIMPK = 0x4E19                # limiter peak (Rings units / 32)
LIMG = 0x4E1A                 # limiter gain of the last block (0.4 x gain)
TMP = 0x4E1B                  # voice being rendered
VR = 0x4E1C                   # vibrato ratio / 2
VRI = 0x4E1D                  # inverse vibrato ratio / 2
PSIN = 0x4E1E                 # sin(pi x) / (8 x) of the last sincos
LANES = 0x4E20                # 8 words per lane
VREC = 0x4E40                 # 20 words per voice, to 0x4E8F
# Windows 1 and 2. Voice v: main line (LINE_WORDS of a 1,024-word block) and a 512-word Y block.
LINE_WORDS = 878              # 1,024 - 146: delays to 874 samples, A1 (873.6) in tune (WP6b; WP6: 874)
MAIN = ((0x5000, 'x'), (0x5400, 'x'), (0x5800, 'x'), (0x3C00, 'y'))
F0, F1, F2 = (base + LINE_WORDS for base, _ in MAIN[:3])   # X tails, 146 words each
FY = MAIN[3][0] + LINE_WORDS                                # Y tail, 146 words
# F0: string records of voices 0..2 (24 words, two per voice), then the modal pass scratch word.
SREC = F0                     # records 0..5
HS = F0 + 136                 # modal pass scratch: HS + 8 (F0 + 144) counts the high modes
# F1: string records of voice 3, routine scratch, voice and exciter buffers.
SREC_B = F1                   # records 6..7
SCR = F1 + 48                 # routine scratch, 16 words
VBUF = F1 + 64
EXC = F1 + 96
# F2: sympathetic input, string frame, exciter records, X constants.
SYM = F2                      # sympathetic input, 32 words
FR = F2 + 32                  # string frame, 32 words
PLK = F2 + 64                 # exciter records, 8 words per voice
XC = F2 + 96                  # X constants: polynomial coefficients and the FAST ratio table
XC_WORDS = 49
XC_EXP = XC + 9
XC_FAST = XC + 16
# FY (Y): the mix buffer.
MIX = FY
SECOND = (0x3400, 0x3600, 0x3800, 0x3A00)
LINE2_WORDS = 384             # Y block 0x000..0x17F: mode records, second string or stretch line
COMB = 0x180                  # Y block 0x180..0x1FB: plucker comb
COMB_WORDS = 124
RING = 0x1FC                  # Y block 0x1FC..0x1FF: exciter low-pass coefficients

# Lane record words.
L_GEN, L_PEND, L_M, L_E, L_VEL, L_SPARE, L_BANK, L_LAT = range(8)   # L_SPARE: the sound slot, no longer latched
# Voice record words.
(V_ST, V_GEN, V_MOD, V_EXT, V_F0, V_GAIN, V_REL, V_SPARE, V_AMP, V_CUT, V_E1, V_E2, V_FM, V_FE, V_LOG,
 V_EXC, V_NL, V_NH, V_LV, V_FLG) = range(20)
# Exciter record words.
P_REM, P_WP, P_DI, P_DF, P_G, P_DX, P_DY, P_H0 = range(8)
# String record words (24 per string).
S_WP, S_D, S_X1, S_X2, S_I1, S_I2, S_PH, S_CB, S_DN, S_DCX, S_DCY, S_SWP = range(12)
D_MAX0_SAMPLES = LINE_WORDS - 4              # 874: 54.97 Hz (WP6: 870, 55.2 Hz; WP3..WP5: 1,020, 47.1 Hz)
D_MAX0 = round(D_MAX0_SAMPLES / 1024 * (1 << 23))      # delays as Q23 of delay / 1024
D_MAX1 = round(380 / 1024 * (1 << 23))
D_MIN = round(4 / 1024 * (1 << 23))
AP_MAX = LINE2_WORDS - 4            # longest stretch all-pass delay (Rings: 1,024)
# Mode record words (Y, 8 per mode).
M_F, M_U, M_V, M_FB, M_AMP, M_R, M_G = range(7)

STATE_IDLE, STATE_ON, STATE_REL, STATE_STOP = range(4)
RELEASE_TAIL = 15669          # header +48 = 0: the firmware default
RELEASE_FORCE = RELEASE_TAIL - 8
EXC_STRIKE = 96               # blocks of the strike exciter
EXC_TAIL = 64                 # blocks after the noise burst

X_MAP = {
    'transport': (0x4D00, 0x4D07), 'reply block (minor 0: init clear only)': (0x4D08, 0x4D0F),
    'queue entries': (0x4D10, 0x4D4F),
    'output base and core state': (0x4E00, 0x4E1F), 'lane records': (0x4E20, 0x4E3F),
    'voice records': (0x4E40, 0x4E8F), 'ready header': (0x4E90, 0x4E9F),
    'main line of voice 0': (0x5000, F0 - 1), 'string records 0..5': (SREC, SREC + 143),
    'modal pass scratch': (HS + 8, HS + 8),
    'main line of voice 1': (0x5400, F1 - 1), 'string records 6..7': (SREC_B, SREC_B + 47),
    'routine scratch': (SCR, SCR + 15), 'voice and exciter buffers': (VBUF, EXC + 31),
    'main line of voice 2': (0x5800, F2 - 1), 'sympathetic input': (SYM, SYM + 31), 'string frame': (FR, FR + 31),
    'exciter records': (PLK, PLK + 31), 'X constants': (XC, XC + XC_WORDS - 1),
    'F0 spare (reset clear only)': (HS + 9, F0 + 149), 'F1 spare (reset clear only)': (EXC + 32, F1 + 149),
    'F2 spare (reset clear only)': (XC + XC_WORDS, F2 + 149),
}
Y_MAP = {'Y blocks of voices 0..3': (0x3400, 0x3BFF), 'main line of voice 3': (0x3C00, FY - 1),
         'mix buffer': (MIX, MIX + 31), 'FY spare (reset clear only)': (MIX + 32, FY + 149)}
GRANTED = {'X': ((0x4E00, 0x4E8F), (0x5000, 0x5BFF)), 'Y': ((0x3400, 0x3FFF),)}   # windows 0, 1, 2
CLAIMS = 0x07


def constants():
    """Layout names for engine.asm."""
    return {k: v for k, v in globals().items() if k.isupper() and isinstance(v, int)}
