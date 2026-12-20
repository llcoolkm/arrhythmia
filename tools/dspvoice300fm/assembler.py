# SPDX-License-Identifier: MIT
"""Two-pass label assembler for the FM 2.0 own source.

Same rules as tools/dspvoice206/assembler.py:
local JMP/JSR labels use the two-word absolute forms 0x0AF080/0x0BF080, local
conditional labels use long relative Bcc, and every other instruction goes
through the guarded tools/dspvoice/assemble_guarded.encode, whose multiply decode guard
refuses silent MPYSU/MACSU substitution and altered parallel moves. The only
addition is a fixed external symbol table (the shim return vector P:2004),
which the pinned line assembler cannot express as a numeric long jump.
Both passes must agree on every instruction length.
"""
import hashlib
from pathlib import Path
import re

from dspvoice import assemble_guarded as guarded

# SHA-256 of tools/dspvoice/assemble_guarded.py, the guarded wrapper (2026-11-08).
GUARDED_WRAPPER_SHA256 = 'a9b40ba8b00783f4517bdb31e652fc7b493933a0e05ccef182292f5c9bbba7c3'
LONG = {'jmp': 0x0AF080, 'jsr': 0x0BF080}
CONDITIONS = {'jeq': 'beq', 'jne': 'bne', 'jge': 'bge',
              'jgt': 'bgt', 'jle': 'ble', 'jlt': 'blt', 'jec': 'bec', 'jes': 'bes',
              'jseq': 'bseq', 'jsne': 'bsne', 'jsge': 'bsge', 'jsgt': 'bsgt',
              'jsle': 'bsle', 'jslt': 'bslt', 'jsec': 'bsec', 'jses': 'bses'}
LABEL = re.compile(r'@(\w+)')
NAME = re.compile(r'[A-Za-z_]\w*\Z')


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
            size = len(guarded.encode(executable, [(0, probe)])[0][1])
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
            encoded = guarded.encode(executable, [(at, final)])[0][1]
        if len(encoded) != size:
            raise ValueError(f'instruction length changed during label resolution at line {number}')
        listing.append((at, encoded, final, number))
        words.extend(encoded)
    return words, listing, labels
