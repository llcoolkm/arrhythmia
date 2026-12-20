# SPDX-License-Identifier: MIT
"""Two-pass label assembler for the resonator engine source.

Same rules as tools/dspvoice300fm/assembler.py: local JMP/JSR labels use the two-word
absolute forms 0x0AF080/0x0BF080, local conditional labels use long relative Bcc, DO
loop ends are labels, and every other instruction goes through the guarded
tools/dspvoice/assemble.encode, whose multiply decode guard refuses silent MPYSU/MACSU
substitution and altered parallel moves.

One addition: an arithmetic instruction with two parallel move fields. The pinned line
assembler drops the second field or substitutes MPYSU/MACSU there. Every parallel move
class keeps the arithmetic opcode in bits 7..0, and the no-move arithmetic form is 0x2000xx
(DSP56300 Family Manual rev. 5, section 13), so the word is (move & 0xFFFF00) | (alu & 0xFF):
* X:Y (13-128, 13-129): the move field comes from the backend's own "move X Y" encoding.
* R:Y class I (13-124): acc,x0/x1 with a Y register-indirect field; the backend has no
  encoder for it, so this file builds 0001deff W1MMMRRR from the manual's field tables.
Every composed word is disassembled by the backend and must decode back to the source
text, with the multiply guard applied to that decode.
"""
import hashlib
from pathlib import Path
import re
import subprocess

from dspvoice import assemble_guarded as guarded

GUARDED_WRAPPER_SHA256 = 'a9b40ba8b00783f4517bdb31e652fc7b493933a0e05ccef182292f5c9bbba7c3'
LONG = {'jmp': 0x0AF080, 'jsr': 0x0BF080}
CONDITIONS = {'jeq': 'beq', 'jne': 'bne', 'jge': 'bge',
              'jgt': 'bgt', 'jle': 'ble', 'jlt': 'blt', 'jcc': 'bcc', 'jcs': 'bcs'}
LABEL = re.compile(r'@(\w+)')
NAME = re.compile(r'[A-Za-z_]\w*\Z')
# Two parallel move fields: X:Y (memory and memory), X:R or R:Y (memory and register).
XY = re.compile(r'^(\w+) ([^ ]+) ([^ ]+,[^ ]+) ([^ ]+,[^ ]+)$')


def verify_guard():
    digest = hashlib.sha256(Path(guarded.__file__).read_bytes()).hexdigest()
    if digest != GUARDED_WRAPPER_SHA256 or not hasattr(guarded, 'verify_multiply_decode'):
        raise ValueError('tools/dspvoice/assemble_guarded.py is not the guarded wrapper')


def records(source):
    """Source lines without comments and blanks, with their 1-based line numbers."""
    rows = []
    for number, line in enumerate(source.splitlines(), 1):
        text = re.sub(r'\s+', ' ', line.split(';', 1)[0].strip())
        if text:
            rows.append((number, text))
    return rows


def xy_parts(line):
    """(alu text, move text) for an arithmetic instruction with two move fields, else None."""
    match = XY.match(line.lower())
    if not match or match[1] in ('move', 'do', 'rep', 'jclr', 'jset', 'lua') or ':' not in match[0]:
        return None
    return f'{match[1]} {match[2]}', f'move {match[3]} {match[4]}'


def disassemble_one(executable, at, word):
    out = subprocess.run([str(executable), 'dis'], input=f'{at:06x}\t{word:06x} 000000\n',
                         text=True, capture_output=True, check=True).stdout.split('\t')
    return out[2].strip()


EA_MODES = {r'\(r([0-7])\)-n\1': 0, r'\(r([0-7])\)\+n\1': 1, r'\(r([0-7])\)-': 2,
            r'\(r([0-7])\)\+': 3, r'\(r([0-7])\)': 4, r'\(r([0-7])\+n\1\)': 5, r'-\(r([0-7])\)': 7}
RY_FIELD = re.compile(r'^([ab]),(x[01])$')
YREG = {'y0': 0, 'y1': 1, 'a': 2, 'b': 3}


def ea_bits(text):
    """MMMRRR of a register-indirect effective address (Table 12-13)."""
    for pattern, mode in EA_MODES.items():
        match = re.fullmatch(pattern, text)
        if match:
            return mode << 3 | int(match[1])
    raise ValueError(f'unsupported effective address {text!r}')


def ry_move(first, second):
    """R:Y class I move field (bits 23..8): S1,D1 with Y:ea,D2 or S2,Y:ea."""
    reg = RY_FIELD.match(first)
    if not reg:
        return None
    d, e = 'ab'.index(reg[1]), int(reg[2][1])
    read = re.fullmatch(r'y:(.+),(y0|y1|a|b)', second)
    write = re.fullmatch(r'(y0|y1|a|b),y:(.+)', second)
    if read:
        w, ff, ea = 1, YREG[read[2]], ea_bits(read[1])
    elif write:
        w, ff, ea = 0, YREG[write[1]], ea_bits(write[2])
    else:
        return None
    return 0x100000 | d << 19 | e << 18 | ff << 16 | w << 15 | 1 << 14 | ea << 8


def encode_xy(executable, at, line, parts):
    alu, move = parts
    (_, alu_words, alu_dec), = [(a, w, d) for a, w, d in guarded.encode(executable, [(at, alu)])]
    if len(alu_words) != 1 or alu_words[0] & 0xFFFF00 != 0x200000:
        raise ValueError(f'no single-byte arithmetic form for {line!r}')
    first, second = move.split(' ')[1:]
    field = ry_move(first, second)
    if field is None:
        (_, move_words, _), = [(a, w, d) for a, w, d in guarded.encode(executable, [(at, move)])]
        if len(move_words) != 1 or move_words[0] & 0xFF:
            raise ValueError(f'no one-word two-field move form for {line!r}')
        field = move_words[0]
    word = field & 0xFFFF00 | alu_words[0] & 0xFF
    decoded = disassemble_one(executable, at, word)
    if guarded.normalize_decode(decoded) != guarded.normalize_decode(line):
        raise ValueError(f'composed word decodes differently: {line!r} -> {decoded!r}')
    guarded.verify_multiply_decode(line, decoded)
    return [word]


def encode_line(executable, at, line):
    parts = xy_parts(line)
    if parts:
        return encode_xy(executable, at, line, parts)
    return guarded.encode(executable, [(at, line)])[0][1]


def assemble(executable, source, origin, externals=None):
    """Return (words, listing, labels); listing rows are (address, words, text, line)."""
    verify_guard()
    externals = dict(externals or {})
    if type(origin) is not int or not 0 <= origin <= 0xFFFFFF:
        raise ValueError('invalid program origin')
    labels, sized, pc = {}, [], origin
    for number, line in records(source):
        if line.endswith(':'):
            name = line[:-1]
            if not NAME.fullmatch(name) or name in labels or name in externals:
                raise ValueError(f'invalid or duplicate source label at line {number}')
            labels[name] = pc
            continue
        head = line.split(None, 1)[0].lower()
        if head in LONG and re.fullmatch(rf'{head}\s+@\w+', line):
            size = 2
        else:
            probe = LABEL.sub('$0', line)
            if head in CONDITIONS and '@' in line:
                probe = CONDITIONS[head] + probe[len(head):]
            try:
                size = len(encode_line(executable, 0, probe))
            except Exception as error:
                raise ValueError(f'line {number}: {line}: {error}') from error
        if pc + size > 0x1000000:
            raise ValueError('program exceeds unsigned 24-bit address space')
        sized.append((pc, line, size, number))
        pc += size
    symbols = {**labels, **externals}
    words, listing = [], []
    for at, line, size, number in sized:
        head = line.split(None, 1)[0].lower()
        if head in LONG and re.fullmatch(rf'{head}\s+@\w+', line):
            name = line.split('@', 1)[1]
            if name not in symbols:
                raise ValueError(f'undefined source label at line {number}: {name}')
            encoded = [LONG[head], symbols[name]]
            final = line.replace('@' + name, f'${symbols[name]:x}')
        else:
            def target(match):
                if match[1] not in symbols:
                    raise ValueError(f'undefined source label at line {number}: {match[1]}')
                value = symbols[match[1]]
                if head in CONDITIONS:
                    value = (value - at) & 0xFFFFFF
                return f'${value:x}'
            final = LABEL.sub(target, line)
            if head in CONDITIONS and '@' in line:
                final = CONDITIONS[head] + final[len(head):]
            encoded = encode_line(executable, at, final)
        if len(encoded) != size:
            raise ValueError(f'instruction length changed during label resolution at line {number}')
        listing.append((at, encoded, final, number))
        words.extend(encoded)
    return words, listing, labels
