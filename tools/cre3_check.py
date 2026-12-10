# SPDX-License-Identifier: MIT
"""Static file and platform checks for a CRE3 engine over USB.

Format minor
------------
The format minor (+6, u16) versions the file layout. The queue ABI minor (+20) is a separate fact.
Minor 0 is the legacy layout: +27 is 0 and the file has no engine config declarations.
Minor 1 is the stable layout of firmware 0.3.2: every header byte below has a defined meaning.
FM shaped sounds (format minor 2 kinds 7 on surface 0, 8 to 12; ABI 0x302 with the QUERY capability; checks 25 and 26) is read from firmware build
fm3_from_app_build of the policy. Minor 2 is read by firmware build 7448 and later (policy field format_minor_2_from_app_build): it
adds engine page knobs 5 to 8 (sources 22 to 25) and the per-source knob rule of check 23. It also
admits the two step tool records (kind 7 on surface 1, tool 0 accent, 1 slide; check 24), which need
firmware build 7452 and later (policy field step_tools_from_app_build; build 7448 refuses them at
check 17). A
checker refuses a minor it does not define (3 and above) at check 1. A reserved byte or bit that
is not 0 refuses the file at every minor. A minor-0 file stays valid at minor 1 by changing only +6
and the header CRC. A minor-1 file stays valid at minor 2 by changing only +6 and the header CRC
when it has no kind 4 surface 0 declaration on a class other than FM and its kind 4 surface 2
records are in source order 17, 18, ... without gaps (engine_file.py ui3 --minor 2 does this).

Header bytes 0 to 63 (little-endian fields; "same" means the minor-0 rule applies at minor 1 and 2):

| Bytes | Field | Minor 0 | Minor 1 | Minor 2 |
|---|---|---|---|---|
| 0-3 | magic | the bytes CRE3 (check 1) | same | same |
| 4-5 | H, header size | 64 + 8T + 8C to 4096, a multiple of 4 (check 1) | same | same |
| 6-7 | format minor | 0 (check 1) | 1 (check 1) | 2 (check 1); 3 and above refused |
| 8-11 | n, body words | 389 to 8192; file size H + 3n (checks 1, 10) | same | same |
| 12-15 | body CRC | zlib CRC-32 of the 3n body bytes (check 10) | same | same |
| 16-19 | platform id | a platform the firmware composes; 1 (check 4) | same | same |
| 20-23 | queue ABI | 0x300 + ABI minor; 0x300 on platform 1 (checks 3, 5) | same | same |
| 24 | engine class | 1 to 255, 0 refused; host policy 1 to 127 (check 16) | same | same |
| 25 | T, table descriptors | 0 to 15, 0 below ABI minor 2 (check 12) | same | same |
| 26 | C, control records | 0 to 16 (check 17) | same | same |
| 27 | engine config | 0 only (check 16) | 0 legacy, 0x80 explicit, 0x81 explicit with chords and FM class 1 only (check 16) | same |
| 28-31 | engine version | any value, information only | same | same |
| 32-35 | engine capabilities | bit 0 CORE required; bits defined at the ABI minor; bits 24 to 31 zero (check 5) | same | same |
| 36-39 | host needs | bits defined at the ABI minor; bits 24 to 31 zero (checks 5, 6) | same | same |
| 40-43 | wanted sources | bits 0 to 21 defined at the ABI minor; bits 22 to 31 zero (check 5) | same | bits 0 to 25 defined at the ABI minor (22 to 25 are engine page knobs 5 to 8); bits 26 to 31 zero (check 5) |
| 44 | lanes | 1 to 4, or 5 to 8 with LANES8 (check 7) | same | same |
| 45 | K | 4 to 16 (check 7) | same | same |
| 46 | sound slots | 0 to 128 (check 7); above 16, no choice or toggle on the Sample view (check 17) | same | same |
| 47 | flags | bit 0 pitch form, only with NOTEPITCH; bits 1 to 7 zero (check 8) | same | same |
| 48-51 | release tail | any value; 0 the firmware default | same | same |
| 52-55 | declared cycles | 1 to E (check 13) | same | same |
| 56-59 | memory claims | a subset of the granted windows (checks 9, 12) | same | same |
| 60-63 | header CRC | zlib CRC-32 of bytes 0 to H - 1, this field as zero (check 2) | same | same |

Minor 1 adds the meaning of +27 bit 7 and bit 0: kind 4 records on surface 0 (config macros 9 to 11)
and bytes 5 and 6 of the kind 6 record (FM polyphony). Bytes 64 to H - 1 (descriptors, control records,
metadata) keep their minor-0 grammar; check 17 rejects a declaration in a file with +27 = 0.

Minor 2 adds, in the control records, sources 22 to 25 on kind 4 surface 2 (engine page knobs 5 to 8)
and check 23, which runs after check 17 and only at minor 2: kind 4 surface 2 records name sources 17
to 20 or 22 to 25, each at most once; byte 7 bit 6 is zero; every wanted source 17 to 20 and 22 to 25
has its record; FM class 1 has no kind 4 surface 2 record; a class other than FM class 1 has no kind 4
surface 0 record (knobs 6 to 8 of such a class are sources 23 to 25); a knob record needs the kind 6
settings key. At minor 2 the knob is fixed by the source (17 to 20 are knobs 1 to 4, 22 to 25 are
knobs 5 to 8); at minor 0 and 1 it is the record's rank. Kinds 7 to 15 stay refused at every minor.
Metadata tags 0x10 and 0x11 accept source ids 22 to 25 at minor 2. A file that fails several checks
reports the first in the order 1 to 17, then 23 (the order of patches/src/cre3.h).
"""
from pathlib import Path
import json
import re
import struct
import zlib

MAGIC = b'CRE3'
WINDOW_SIZES = {0: 144, 1: 3072, 2: 3072, 3: 176, 4: 96, 5: 192}
FILE_CHECKS = (1, 2, 5, 7, 8, 10, 11, 12, 15, 16, 17, 23, 24, 25, 26)
FORMAT_MINORS = (0, 1, 2)              # the format minors (+6) this checker defines


def need(condition, message):
    if not condition:
        raise ValueError(message)


def integer(value, low, high, name):
    need(type(value) is int and low <= value <= high, f'{name}: integer {low}..{high} required')
    return value


def source_entries(wanted):
    """Match the producer's greedy sparse PARAM3 packing; id is at most 10."""
    todo = {i for i in range(13) if wanted & (1 << i)}
    entries = (wanted >> 13).bit_count()
    while todo:
        base = min(min(todo), 10)
        todo.difference_update(range(base, base + 3))
        entries += 1
    return entries


def macro0_projection(value):
    """Platform macro-1 storage has 121 states; preserve its existing projection."""
    integer(value, 0, 127, 'source 0 default')
    raw = 4 + (value * 120 + 63) // 127
    return raw, ((raw - 4) * 127 + 60) // 120


def check_fm3(records, decoded, sound_slots, choice, keys, sounds, runs=True):
    """Checks 25 (the sound descriptor, kind 7 on surface 0, and the set records, kinds 8 to 11 on surface 2) and 26 (the page hues, kind 12 on
    surface 1) of format minor 2: the rules of patches/src/cre3.h (cre3_sets, cre3_hues), minor2/DESIGN.md 4.3 to 4.5 and section 6."""
    desc = [r for r, d in zip(records, decoded) if d[0] == 7 and d[1] == 0]
    sets = [(r, d[0]) for r, d in zip(records, decoded) if 8 <= d[0] <= 11]
    other = any(d[1] == 2 and 2 <= d[0] <= 4 for d in decoded)
    if not desc:
        need(not sets, 'check 25: set records need a sound descriptor')
    else:
        _, S, knobs_per_set, bank, rbytes, capacity, z1, z2 = desc[0]
        need(len(desc) == 1 and 1 <= S <= 5 and knobs_per_set == 8 and bank == 3 and rbytes == 1 + 11 * S and 1 <= capacity <= 7 and not z1 and not z2,
             'check 25: sound descriptor bytes')
        need(runs, 'check 25: a sound descriptor needs engine class 1, queue ABI 0x302 and the QUERY capability')
        need(keys and sounds, 'check 25: a sound descriptor needs the settings key and the sounds')
        need(not other, 'check 25: no kind 2, 3 or 4 record on surface 2 with a sound descriptor')
        full, selectors = (1 << S) - 1, 0
        used, bits, rows = [0] * S, [0] * S, [[0, 0] for _ in range(S)]
        for r, kind in sets:
            if kind == 8:
                selectors += 1
                need(selectors == 1 and not (r[1] or r[2] or r[3]) and r[4] == S and r[5] < S and not r[6] & 0x88 and not r[7], 'check 25: set selector bytes')
                continue
            mask = r[1]
            need(mask and not mask & ~full, 'check 25: set mask')
            if kind == 9:
                codes = [(r[3] >> 2 * j) & 3 for j in range(4)] + [(r[4] >> 2 * j) & 3 for j in range(4)]
                need(r[2] and not r[5] & 0xF8 and not r[6] and not r[7] and all(not c or r[2] >> j & 1 for j, c in enumerate(codes)), 'check 25: set knob bytes')
                for s in range(S):
                    if mask >> s & 1:
                        need(not used[s] & r[2], 'check 25: a knob of a set is in two records')
                        used[s] |= r[2]
                continue
            off, width, count = r[2], r[3], r[4]
            need((width == count == 1 and r[5] <= 1) if kind == 11 else (1 <= width <= 3 and 2 <= count <= min(8, 1 << width) and r[5] < count),
                 'check 25: set field bytes')
            need(off + width <= 24 and not r[6] & 0x88 and not r[7] & ~64, 'check 25: set field bytes')
            field = ((1 << width) - 1) << off
            for s in range(S):
                if mask >> s & 1:
                    need(not bits[s] & field, 'check 25: fields of a set overlap')
                    bits[s] |= field
                    row, col = rows[s]
                    if r[7] & 64 and col or col + count > 8:
                        row, col = row + 1, 0
                    need(row <= 2, 'check 25: the fields of a set need a row after row 4')
                    rows[s] = [row, col + count]
        need(selectors == 1, 'check 25: exactly one set selector')
    hues = [r for r, d in zip(records, decoded) if d[0] == 12]
    if hues:
        pages = ((16 if choice else 0) + sound_slots + 15) // 16
        need(len(hues) == 1 and sounds, 'check 26: one page hue record, with the sounds')
        need(all(not hues[0][p] or (p <= pages and not hues[0][p] & 0x88) for p in range(1, 8)), 'check 26: page hue bytes')


def validate_controls(records, wanted, sound_slots, ui_capabilities=0, engine_class=1, format_minor=1, abi=0x302, caps=4):
    need(len(records) <= 16, 'check 17: control count')
    masks, continuous, macros, sounds, keys = {}, set(), set(), [], []
    macro_knobs=set()
    decoded, positions = [], {}
    m2, bad, knob_sources = format_minor >= 2, [], 0      # minor 2: knob records by source; check 23 runs after check 17
    bad24, tools = [], 0                                  # minor 2: step tool records (kind 7 surface 1); check 24 runs after check 23
    for i, raw in enumerate(records):
        need(len(raw) == 8, 'check 17: record length')
        code, source, offset, width, count, default, colour, flags = raw
        kind, surface = code & 15, code >> 4 & 3
        need(code & 0xc0 == 0 and (1 <= kind <= 6 or m2 and (kind == 7 and surface < 2 or 8 <= kind <= 11 and surface == 2 or kind == 12 and surface == 1))
             and surface != 3, 'check 17: kind/surface')
        decoded.append((kind, surface, source, count, flags))
        if kind == 7 and surface == 0 or kind >= 8:       # FM 3.0.x: the sound descriptor, the set records, the page hues (checks 25 and 26, below)
            continue
        if kind == 7:                                     # 24: one pad of the Sample view, no value, no key, no enable reference
            if source > 1 or tools >> source & 1 or offset or width or count or default or colour & 15 > 7 or colour >> 4 > 7 or flags & ~64:
                if not bad24:
                    bad24.append('check 24: step tool record bytes or a tool declared twice')
            else:
                tools |= 1 << source
            continue
        if kind == 5:
            need(surface == 0 and source in (0, 6) and source not in macros, 'check 17: macro source')
            need(all(v <= 127 for v in raw[2:]) and (source != 6 or raw[4] == 0), 'check 17: macro defaults')
            need(wanted & (0x3f << source) == 0x3f << source, 'check 17: macro sources wanted')
            macros.add(source)
            continue
        if kind == 6:
            need(surface == 0 and any(raw[1:5]) and flags == 0 and default & ~15 == 0
                 and (1 <= colour <= 4 and default & (1 << (colour-1)) if default else colour == 0)
                 and (ui_capabilities != 0 and engine_class == 1 or default == colour == 0), 'check 17: identity/poly')
            keys.append(i)
            continue
        need(wanted & (1 << source), 'check 17: record source not wanted')
        need(flags & 0x80 == 0, 'check 17: flags')
        reference = flags & 31
        need(reference != 0 or flags & 32 == 0, 'check 17: inversion without reference')
        if reference:
            need(reference - 1 < i and decoded[reference - 1][0] == 3 and decoded[reference - 1][4] & 31 == 0,
                 'check 17: enable reference')
        need(colour & 15 <= 7 and colour >> 4 <= 7, 'check 17: hue')
        if kind == 1:
            need(surface == 1 and source == 8 and offset == width == 0 and count == sound_slots > 0 and default < count,
                 'check 17: sounds')
            sounds.append(i)
        elif kind in (2, 3):
            need(surface in (1, 2) and source in (16, 21) and offset + width <= 24, 'check 17: bank field')
            if kind == 2:
                need(1 <= width <= 3 and 2 <= count <= min(8, 1 << width) and default < count, 'check 17: choice')
            else:
                need(width == count == 1 and default <= 1, 'check 17: toggle')
            mask = ((1 << width) - 1) << offset
            need(not masks.get(source, 0) & mask, 'check 17: overlapping bank masks')
            masks[source] = masks.get(source, 0) | mask
        elif surface == 0 and 9 <= source <= 11:
            need(ui_capabilities & 128 and source not in macro_knobs and offset == width == count == 0
                 and default <= 127 and colour <= 7, 'check 17: macro declaration')
            macro_knobs.add(source)
            if m2 and engine_class != 1:
                bad.append('check 23: a class other than FM has no config macro declarations; knobs 6 to 8 are sources 23 to 25')
        elif m2 and kind == 4 and surface == 2:
            need(source <= 25, 'check 17: record source')
            if engine_class == 1:
                bad.append('check 23: FM class 1 has no engine page knob records')
            elif not (17 <= source <= 20 or source >= 22):
                bad.append('check 23: an engine page knob record names source 17 to 20 or 22 to 25')
            elif knob_sources >> source & 1:
                bad.append('check 23: an engine page knob source is declared twice')
            elif offset or width or count or default > 127 or colour > 7 or flags & 64:
                bad.append('check 23: engine page knob record bytes')
            knob_sources |= 1 << source
            positions[i] = {'knob': source - 16 if source < 21 else source - 17, 'surface': 2}
        else:
            need(surface == 2 and 17 <= source <= 20 and source not in continuous and offset == width == count == 0
                 and default <= 127 and colour <= 7, 'check 17: continuous')
            positions[i] = {'knob': len(continuous) + 1, 'surface': 2}
            continuous.add(source)
    need(len(sounds) == bool(sound_slots) and len(keys) <= 1, 'check 17: sounds/identity count')
    need(not any(k in (2, 3) or k == 4 and surf == 2 and not m2 for k, surf, *_ in decoded) or len(keys) == 1, 'check 17: settings key required')
    for source in (16, 21):
        need(not wanted & (1 << source) or source in masks, 'check 17: bank has no fields')
    for source in range(17, 21):
        need(m2 or not wanted & (1 << source) or source in continuous, 'check 17: source has no knob')
    sample_choices = any(k in (2, 3) and s == 1 for k, s, *_ in decoded)
    sample_tools = any(k == 7 and surf == 1 for k, surf, *_ in decoded)       # a step tool counts as a choice for the sound rule (24.3)
    need(sound_slots <= 32 or not sample_choices, 'check 17: slots over 32 must be alone')
    need(not (sample_choices and sound_slots) or sound_slots <= 16, 'check 17: sounds category overflow')
    for surface in (1, 2):
        row = col = 0
        last = 1 if surface == 1 and (sample_choices or sample_tools) and sound_slots else 3
        for i, (kind, surf, _, count, flags) in enumerate(decoded):
            if kind not in (2, 3, 7) or surf != surface:
                continue
            size = count if kind == 2 else 1
            if flags & 64 and col or col + size > 8:
                row, col = row + 1, 0
            if kind == 7:
                if row > last and not bad24:
                    bad24.append('check 24: step tool records overflow the Sample view rows')
            else:
                need(row <= last, 'check 17: placement overflow')
            positions[i] = {'surface': surface, 'row': row, 'column': col, 'pads': size}
            col += size
    if sounds:
        positions[sounds[0]] = {'surface': 1, 'first_row': 2 if sample_choices or sample_tools else 0, 'slots': sound_slots}
    if m2:
        need(not bad, bad[0] if bad else '')
        need(wanted & 0x3de0000 == knob_sources, 'check 23: every wanted knob source 17 to 20 and 22 to 25 needs its record')
        need(not knob_sources or len(keys) == 1, 'check 23: engine page knob records need the settings key')
        need(not bad24, bad24[0] if bad24 else '')
        need(not (sample_tools and sound_slots > 16), 'check 24: step tool records and more than 16 sounds')
        check_fm3(records, decoded, sound_slots, sample_choices or sample_tools, bool(keys), bool(sounds), engine_class == 1 and abi == 0x302 and bool(caps & 4))
    return {'positions': positions, 'bank_masks': masks, 'settings_key': int.from_bytes(records[keys[0]][1:5], 'little') if keys else None}


def parse_metadata(data, controls, wanted, slots, minor, format_minor=1):
    result, warnings, seen = [], [], set()
    at = 0
    while at < len(data):
        tag = data[at]
        at += 1
        if tag == 255:
            need(not any(data[at:]), 'metadata: end padding')
            return result, warnings
        need(tag != 0 and at < len(data), 'metadata: tag/length')
        size = data[at]
        at += 1
        need(at + size <= len(data), 'metadata: truncated record')
        value = data[at:at + size]
        at += size
        ascii_ok = lambda b: all(32 <= v <= 126 for v in b)
        if tag == 0x12:
            valid = 2 <= size <= 13 and value[0] < controls and ascii_ok(value[1:]) and (tag, value[0]) not in seen
            if not valid:
                warnings.append('ignored invalid optional control label')
                continue
            seen.add((tag, value[0]))
        elif tag in (1, 2, 3, 4, 0x10, 0x11, 0x20, 0x30, 0x40, 0x50, 0x60):
            need(tag != 0x40, 'metadata: retired table tag')
            bounds = {1:(1,24),2:(1,32),3:(1,32),4:(1,128),0x10:(2,13),0x11:(3,3),0x20:(11,22),0x30:(2,13),0x50:(21,52),0x60:(10,10)}
            lo, hi = bounds[tag]
            need(lo <= size <= hi, 'metadata: known tag length')
            key = (tag, value[0]) if tag in (0x10,0x11,0x20,0x30) else (tag,)
            need(tag == 0x60 or key not in seen, 'metadata: duplicate tag')
            seen.add(key)
            if tag in (1,2,3,4):
                need(ascii_ok(value), 'metadata: printable ASCII')
            if tag == 3:
                need(re.fullmatch(rb'[A-Za-z0-9][A-Za-z0-9.+-]*', value) is not None, 'metadata: SPDX identifier')
            if tag in (0x10,0x11):
                need(value[0] <= (25 if format_minor >= 2 else 21) and wanted & (1 << value[0]), 'metadata: source id')
                need(ascii_ok(value[1:]) if tag == 0x10 else value[1] <= 1 and value[2] <= 127, 'metadata: source detail')
            if tag == 0x20:
                need(minor >= 2 and value[0] >= 32 and ascii_ok(value[10:]), 'metadata: parameter')
                vals = [int.from_bytes(value[x:x+3], 'little') for x in (1,4,7)]
                need(vals[0] <= vals[2] <= vals[1], 'metadata: parameter bounds')
            if tag == 0x30:
                need(value[0] < slots and ascii_ok(value[1:]), 'metadata: sound name')
            if tag == 0x50:
                need(ascii_ok(value[20:]), 'metadata: assembler identity')
        result.append({'tag': tag, 'data': value.hex()})
    need(not data, 'metadata: missing end marker')
    return result, warnings


def parse(data):
    need(len(data) >= 64, 'check 1: short header')
    magic, h, fmt, n, crc, platform, abi = struct.unpack_from('<4sHHIIII', data)
    cls, tables, count, reserved = data[24:28]
    version, caps, needs, wanted = struct.unpack_from('<4I', data, 28)
    lanes, k, slots, flags = data[44:48]
    release, cycles, claims, header_crc = struct.unpack_from('<4I', data, 48)
    need(magic == MAGIC, 'check 1: magic')
    need(fmt in FORMAT_MINORS, f'check 1: format minor {fmt} is not defined; this checker reads minors 0, 1 and 2')
    need(64 + 8*tables + 8*count <= h <= 4096 and h % 4 == 0 and len(data) == h + 3*n, 'check 1: header/EOF')
    header = bytearray(data[:h]); header[60:64] = bytes(4)
    need(zlib.crc32(header) == header_crc, 'check 2: header CRC')
    # ABI support is platform check 3, but the file grammar is the ABI-3 family.
    need(0x300 <= abi <= 0x3ff, 'check 5: ABI-3 family required')
    minor = abi - 0x300
    cap_mask = 0x19 | (6 if minor >= 2 else 0)
    need_mask = 0x20 | (0x18 if minor >= 1 else 0) | (6 if minor >= 2 else 0)
    source_mask = 0x3fcfff | (0x3000 if minor >= 1 else 0) | (0x3c00000 if fmt >= 2 else 0)
    need(caps & 1 and caps & ~cap_mask == 0 and needs & ~need_mask == 0 and wanted & ~source_mask == 0,
         'check 5: undefined capability/need/source')
    need(1 <= lanes <= (8 if needs & 16 else 4) and 4 <= k <= 16 and slots <= 128, 'check 7: lanes/K/slots')
    need(flags & ~1 == 0 and (not flags & 1 or needs & 8), 'check 8: flags')
    body = data[h:]
    need(389 <= n <= 8192 and zlib.crc32(body) == crc, 'check 10: body bounds/CRC')
    words = [int.from_bytes(body[i:i+3], 'big') for i in range(1152, 1164, 3)]
    need(words[0] == 0x0af080 and 0x2184 <= words[1] < 0x2000+n and words[2:] == [0,0], 'check 11: engine vector')
    need(tables <= 15 and (not tables or minor >= 2), 'check 12: table count/minor')
    descriptors, previous, occupied = [], -1, {}
    for i in range(tables):
        tid, window, tf, zero, offset, length = struct.unpack_from('<4B2H', data, 64+8*i)
        need(previous < tid <= 15 and window in WINDOW_SIZES and claims & (1 << window) and tf & ~3 == 0 and zero == 0
             and 1 <= length <= WINDOW_SIZES[window] and offset+length <= WINDOW_SIZES[window], 'check 12: descriptor')
        need(all(offset+length <= lo or offset >= hi for lo,hi in occupied.get(window, [])), 'tool: overlapping tables')
        occupied.setdefault(window, []).append((offset, offset+length)); previous = tid
        descriptors.append({'id':tid,'window':window,'flags':tf,'offset':offset,'length':length})
    s = source_entries(wanted)
    need(s + lanes <= 24, 'check 15: press size')
    need(reserved in (0,128,129) and cls != 0 and (reserved != 129 or cls == 1), 'check 16: UI capabilities/class')
    need(fmt >= 1 or reserved == 0, 'check 16: engine config declarations (+27 not 0) need format minor 1')
    records = [data[64+8*tables+8*i:72+8*tables+8*i] for i in range(count)]
    layout = validate_controls(records, wanted, slots, reserved, cls, fmt, abi, caps)
    metadata, warnings = parse_metadata(data[64+8*tables+8*count:h], count, wanted, slots, minor, fmt)
    labelled = {bytes.fromhex(r['data'])[0] for r in metadata if r['tag'] == 0x12}
    warnings += [f'control record {i}: missing optional label' for i in range(count) if i not in labelled]
    for i, record in enumerate(records):
        if record[0] == 5 and record[1] == 0:
            raw, actual = macro0_projection(record[2])
            if actual != record[2]:
                warnings.append(f'control record {i}: source 0 default {record[2]} projects through stored macro value {raw} to {actual}')
    if cycles > 0xFFFFFF:
        warnings.append('declared cycle budget exceeds the platform meter range (24-bit); load eligible, runtime unready')
    return dict(magic='CRE3', header_size=h, format_minor=fmt, words=n, body_crc=crc, platform=platform, abi=abi,
                engine_class=cls, ui_capabilities=reserved, version=version, capabilities=caps, needs=needs, wanted_sources=wanted, lanes=lanes,
                k=k, sound_slots=slots, flags=flags, release_tail=release, declared_cycles=cycles, memory_claims=claims,
                header_crc=header_crc, descriptors=descriptors, controls=[r.hex() for r in records], layout=layout,
                source_entries=s, press_entries=s+lanes, metadata=metadata, warnings=warnings, body=body)


POLICY_PATH = Path(__file__).with_name('abi3_usb_policy.json')
# The build fields of the policy; catalogue_app_build (the build of the release that ships web/engines/index.json) is at
# least each of them.
GATE_FIELDS = ('ui_minimum_app_build', 'sound_slots_over_32_from_app_build', 'usb_chunked_min_app_build',
               'format_minor_2_from_app_build', 'step_tools_from_app_build', 'fm3_from_app_build')


def policy():
    row = json.loads(POLICY_PATH.read_text())
    expected = dict(format='cre3-usb-policy/1', platform_id=1, queue_abi=0x300,
                    memory_grants=7, offered_capabilities=32, shim_crc32=0xB06FC4D4, usb_max_bytes=15360, file_max_bytes=28672)
    need(isinstance(row, dict) and all(row.get(key) == value for key, value in expected.items()),
         'unsupported CRE3 USB policy')
    version = row.get('release_version')
    need(isinstance(version, str) and re.fullmatch(r'(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)', version),
         'invalid release version')
    integer(row.get('minimum_app_build'), 6000, 9999, 'minimum application build')
    integer(row.get('cre2_refused_from_app_build',row['minimum_app_build']),6000,row['minimum_app_build'],'CRE2 refusal application build')
    legacy_version=row.get('cre2_refusal_release',version)
    need(isinstance(legacy_version,str) and re.fullmatch(r'(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)',legacy_version),
         'invalid CRE2 refusal release')
    if 'ui_minimum_app_build' in row:integer(row['ui_minimum_app_build'],row['minimum_app_build'],9999,'UI minimum application build')
    if 'sound_slots_over_32_from_app_build' in row:integer(row['sound_slots_over_32_from_app_build'],row['minimum_app_build'],9999,'sound slots over 32 application build')
    if 'usb_chunked_min_app_build' in row:
        integer(row['usb_chunked_min_app_build'],row['minimum_app_build'],9999,'chunked USB application build')
    if 'format_minor_2_from_app_build' in row:integer(row['format_minor_2_from_app_build'],row['minimum_app_build'],9999,'format minor 2 application build')
    if 'step_tools_from_app_build' in row:integer(row['step_tools_from_app_build'],row['minimum_app_build'],9999,'step tools application build')
    if 'fm3_from_app_build' in row:integer(row['fm3_from_app_build'],row['minimum_app_build'],9999,'FM shaped sounds application build')
    if 'catalogue_app_build' in row:
        integer(row['catalogue_app_build'],max(row.get(k,row['minimum_app_build']) for k in ('minimum_app_build',*GATE_FIELDS)),9999,
                'catalogue application build')
    integer(row.get('cycle_limit'), 1, 0xFFFFFF, 'cycle limit')
    return row


def install_route(size):
    """How a file of this size reaches the unit: 'usb' (at most usb_max_bytes) or 'card' (a card reader only).
    This is the static route of the catalogue: a 'card' file also installs over USB on firmware with the chunked
    writer (usb_route)."""
    return 'usb' if size <= policy()['usb_max_bytes'] else 'card'


def usb_route(size, app_build):
    """Whether a file of this size installs over USB on a unit with this application build: 'usb' (10 0E, every
    production build), 'chunked' (10 15, up to file_max_bytes, from usb_chunked_min_app_build) or 'card'."""
    row = policy()
    if size <= row['usb_max_bytes']:
        return 'usb'
    chunked = row.get('usb_chunked_min_app_build')
    return 'chunked' if size <= row['file_max_bytes'] and chunked is not None and type(app_build) is int and app_build >= chunked else 'card'


def firmware_gates(info, app_build=None):
    """The firmware build gates of the policy for a file that check() accepted: sound slots over 32, format minor 2, FM 3.0.x (ABI
    0x302, the sound descriptor and set records), step tool records and engine UI declarations. app_build is the connected
    unit's, or None when there is no unit (a static check): no unit means the released minimum build (minimum_app_build),
    so a gated feature is refused unless a build that has it is given. The repository catalogue check gives the build of the
    release that ships the catalogue instead (catalogue_app_build, engine_catalogue.catalogue_build). A policy without the gate key
    refuses the feature everywhere. A build below the minimum refuses every CRE3 file. One implementation for
    tools/module.py (the install paths) and tools/engine_catalogue.py (the public catalogue). The loader repeats it in
    web/loader.html (checkEngine) with the same keys and texts."""
    policy_ = policy()
    release = policy_['release_version']
    if app_build is None:
        app_build = policy_['minimum_app_build']
    if app_build < policy_['minimum_app_build']:
        raise ValueError(f"CRE3 engine files require firmware {release} or newer.")
    slots_min = policy_.get('sound_slots_over_32_from_app_build')
    if info['sound_slots'] > 32 and (slots_min is None or app_build < slots_min):
        raise ValueError(f"check 7: {info['sound_slots']} sound slots need application build {slots_min or 'a later release'} or newer; firmware {release} takes at most 32.")
    minor2_min = policy_.get('format_minor_2_from_app_build')
    if info['format_minor'] >= 2 and (minor2_min is None or app_build < minor2_min):
        raise ValueError(f"check 1: format minor 2 needs application build {minor2_min or 'a later release'} or newer; firmware {release} refuses it at check 1 and plays samples.")
    codes = [int(r[:2], 16) for r in info.get('controls', ())]
    fm3_min = policy_.get('fm3_from_app_build')
    if (info['abi'] == 0x302 or any(c == 0x07 or c & 15 > 7 for c in codes)) and (fm3_min is None or app_build < fm3_min):
        raise ValueError(f"check 3: FM shaped sounds (queue ABI 0x302, the sound descriptor and set records) need application build {fm3_min or 'a later release'} or newer; firmware {release} refuses it and plays samples.")
    tools_min = policy_.get('step_tools_from_app_build')
    if any(c == 0x17 for c in codes) and (tools_min is None or app_build < tools_min):
        raise ValueError(f"check 17: step tool records need application build {tools_min or 'a later release'} or newer; firmware {release} refuses them at check 17 or check 1.")
    ui_min = policy_.get('ui_minimum_app_build', policy_['minimum_app_build'])
    if info.get('ui_capabilities') and app_build < ui_min:
        raise ValueError(f"Engine UI declarations require application build {ui_min} or newer.")


def check(blob, *, card=False):
    """Check a file against the published limits and platform policy.

    Default (USB install): 64..usb_max_bytes, the ITCM staging area of the USB writer.
    card=True: 64..file_max_bytes, the grammar bound of the card loader (H + 3n, n at most 8192, H at most 4096).
    A card-mode result adds install ('usb' or 'card') and classification; a file above usb_max_bytes is
    'card install only'. Every other check is the same in both modes.
    """
    row = policy()
    if card:
        need(64 <= len(blob) <= row['file_max_bytes'], f'CRE3 file size must be 64..{row["file_max_bytes"]} bytes')
    else:
        need(64 <= len(blob) <= row['usb_max_bytes'], f'CRE3 file size must be 64..{row["usb_max_bytes"]} bytes'
             + (f' for a USB install; this file needs a card reader (card mode accepts up to {row["file_max_bytes"]})'
                if len(blob) <= row['file_max_bytes'] else ''))
    info = parse(blob)
    fm3 = 'fm3_from_app_build' in row                  # ABI 0x302 (QUERY, engine parameters) is read from this build on, at format minor 2
    need(info['abi'] == row['queue_abi'] or fm3 and info['abi'] == 0x302 and info['format_minor'] >= 2, 'check 3: queue ABI')
    need(info['capabilities'] & ~(0x1D if info['abi'] == 0x302 else 0x19) == 0, 'check 5: capability bit not offered (DATA never, QUERY at ABI 0x302)')
    need(info['platform'] == row['platform_id'], 'check 4: platform id')
    # Platform class policy is shared with firmware 0.3.2. Generic inspection remains available.
    need(1 <= info['engine_class'] <= 127,
         'check 16: engine classes 128 to 255 are experimental and are not supported by the platform 1 host policy')
    need(not info['needs'] & ~row['offered_capabilities'], 'check 6: host needs')
    need(not info['memory_claims'] & ~row['memory_grants'], 'check 9: memory grants')
    need(info['engine_class'] == 1 or info['ui_capabilities'] != 0,
         'check 16: non-FM engines require explicit engine config declarations; use engine_file.py ui3')
    need(zlib.crc32(info['body'][:1152]) == row['shim_crc32'], 'check 10: shim set')
    need(1 <= info['declared_cycles'] <= row['cycle_limit'], 'check 13: declared cycles')
    result = dict(info, kind=info['engine_class'], build=info['version'], base=info['platform'], crc=info['body_crc'],
                  engine_format='CRE3', static_eligible=True, device_admissible=False, runtime_check_14='NOT_RUN',
                  usb_policy=row)
    if card:
        route = install_route(len(blob))
        result.update(install=route, classification='USB or card install' if route == 'usb' else 'card install only')
    return result
