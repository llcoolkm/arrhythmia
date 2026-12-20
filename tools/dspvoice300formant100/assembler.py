# SPDX-License-Identifier: MIT
"""Two-pass label assembler for the formant engine source.

The rules of tools/dspvoice300fm/assembler.py: local JMP/JSR labels use the two-word absolute
forms 0x0AF080/0x0BF080, local conditional labels use long relative Bcc, every other
instruction goes through the guarded tools/dspvoice/assemble_guarded.encode (which refuses a silent
MPYSU/MACSU substitution), and the external symbol shim_return is P:2004.

Two additions:
* `NAME equ $hex` lines (capital names) define constants; `NAME` and `NAME+n` in operands are
  replaced by the hexadecimal value before assembly.
* Every instruction, not only the multiplies, must disassemble back to its own source text
  (normalized). The pinned line assembler drops some parallel moves silently (for example the
  second move of `move a,x:(r2)+ b,y1`); this check refuses that.
"""
import hashlib
from pathlib import Path
import re

from dspvoice import assemble_guarded as guarded

GUARDED_WRAPPER_SHA256 = 'a9b40ba8b00783f4517bdb31e652fc7b493933a0e05ccef182292f5c9bbba7c3'
LONG = {'jmp': 0x0AF080, 'jsr': 0x0BF080}
CONDITIONS = {'jeq': 'beq', 'jne': 'bne', 'jge': 'bge', 'jgt': 'bgt', 'jle': 'ble', 'jlt': 'blt',
              'jcc': 'bcc', 'jcs': 'bcs'}
LABEL = re.compile(r'@(\w+)')
NAME = re.compile(r'[A-Za-z_]\w*\Z')
EQU = re.compile(r'([A-Z][A-Z0-9_]*)\s+equ\s+\$([0-9a-fA-F]+)\Z')
SYMBOL = re.compile(r'\b([A-Z][A-Z0-9_]*)(?:\+(\$[0-9a-fA-F]+|\d+))?\b')


_CACHE = {}


def encode_one(executable, at, text, cacheable):
    """One line through the guarded wrapper; address-independent lines are cached by text."""
    key = (str(executable), text)
    if cacheable and key in _CACHE:
        return _CACHE[key]
    try:
        row = guarded.encode(executable, [(at, text)])[0]
    except Exception as error:
        raise ValueError(f'assembler refused "{text}": {error}') from None
    if cacheable:
        _CACHE[key] = row
    return row


def verify_guard():
    digest = hashlib.sha256(Path(guarded.__file__).read_bytes()).hexdigest()
    if digest != GUARDED_WRAPPER_SHA256 or not hasattr(guarded, 'verify_multiply_decode'):
        raise ValueError('tools/dspvoice/assemble_guarded.py is not the guarded wrapper')


def records(source):
    """Source lines without comments and blanks, with their 1-based line numbers."""
    rows = []
    for number, line in enumerate(source.splitlines(), 1):
        text = line.split(';', 1)[0].strip()
        if text:
            rows.append((number, text))
    return rows


def equates(source):
    table = {}
    for number, text in records(source):
        m = EQU.fullmatch(text)
        if m:
            if m[1] in table:
                raise ValueError(f'duplicate equ {m[1]} at line {number}')
            table[m[1]] = int(m[2], 16)
    return table


def substitute(text, table, number):
    def repl(m):
        if m[1] not in table:
            raise ValueError(f'unknown symbol {m[1]} at line {number}')
        value = table[m[1]]
        if m[2]:
            value += int(m[2][1:], 16) if m[2].startswith('$') else int(m[2])
        return f'${value:x}'
    text = SYMBOL.sub(repl, text)
    total = re.compile(r'\$([0-9a-fA-F]+)\+\$([0-9a-fA-F]+)\b')
    while total.search(text):
        text = total.sub(lambda m: f'${int(m[1], 16) + int(m[2], 16):x}', text)
    return text


def normalize(text):
    """Cosmetic normalization of source and listing text (case, spaces, short/long forms,
    leading zeros, decimal immediates, the backend's func_ label names)."""
    text = re.sub(r'\s+', ' ', text.lower()).strip()
    text = re.sub(r'\s*,\s*', ',', text)
    text = re.sub(r'#\s*[<>]?(\d+)\b(?!\$)', lambda m: f'#${int(m[1]):x}', text)
    text = re.sub(r'func_0*([0-9a-f]+)', r'$\1', text)
    text = re.sub(r'([#,:(\s])[<>]{1,2}', r'\1', text)
    text = re.sub(r'\$0*([0-9a-f]+)', r'$\1', text)
    return text


def check_decode(source, decoded, number):
    if normalize(source) != normalize(decoded):
        raise ValueError(f'line {number}: "{source}" disassembles as "{decoded}"')


def assemble(executable, source, origin, externals=None):
    """Return (words, listing, labels); listing rows are (address, words, text, line)."""
    verify_guard()
    externals = dict(externals or {})
    table = equates(source)
    if type(origin) is not int or not 0 <= origin <= 0xFFFFFF:
        raise ValueError('invalid program origin')
    labels, sized, pc = {}, [], origin
    for number, line in records(source):
        if EQU.fullmatch(line):
            continue
        if line.endswith(':'):
            name = line[:-1]
            if not NAME.fullmatch(name) or name in labels or name in externals:
                raise ValueError(f'invalid or duplicate source label at line {number}')
            labels[name] = pc
            continue
        line = substitute(line, table, number)
        head = line.split(None, 1)[0].lower()
        if head in LONG and re.fullmatch(rf'{head}\s+@\w+', line):
            size = 2
        else:
            probe = LABEL.sub('$0', line)
            if head in CONDITIONS and '@' in line:
                probe = CONDITIONS[head] + probe[len(head):]
            try:
                size = len(encode_one(executable, 0, probe, True)[1])
            except ValueError as error:
                raise ValueError(f'line {number}: {error}') from None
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
                raise ValueError(f'undefined source label at line {number}')
            encoded = [LONG[head], symbols[name]]
            final = line.replace('@' + name, f'${symbols[name]:x}')
        else:
            def target(match):
                if match[1] not in labels:
                    raise ValueError(f'undefined source label at line {number}')
                value = labels[match[1]]
                if head in CONDITIONS:
                    value = (value - at) & 0xFFFFFF
                return f'${value:x}'
            final = LABEL.sub(target, line)
            if head in CONDITIONS and '@' in line:
                final = CONDITIONS[head] + final[len(head):]
            row = encode_one(executable, at, final, '@' not in line)
            encoded = row[1]
            expect = final
            if head in CONDITIONS and '@' in line:
                expect = f'{CONDITIONS[head]} ${labels[LABEL.search(line)[1]]:x}'
            check_decode(expect, row[2], number)
        if len(encoded) != size:
            raise ValueError(f'instruction length changed during label resolution at line {number}')
        listing.append((at, encoded, final, number))
        words.extend(encoded)
    return words, listing, labels
