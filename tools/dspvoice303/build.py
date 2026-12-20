# SPDX-License-Identifier: MIT
"""Build the formant engine body at one or more origins (offline fixtures, not a CRE3 file).

Layout (engines-dev.md, Body and shim block): P:2180/2181 engine vector (0x0AF080, target),
P:2182/2183 zero pair, optional zero padding, the block target at or above P:2184, the code,
then the generated tables (b3_tbl_*, copied to X at initialization). Every P table reference
is a generated label.

Outputs: engine.u24be (P:2180 onward) and, with a shim image, harness-body.u24be (shim words
0..383 + engine) for the emulator harness. X_MAP names every data word the engine may touch;
the access inventory of run.py fails on any other.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from dspvoice303 import assembler, tables  # noqa: E402

VECTOR, ZERO_PAIR, TARGET_MIN, CEILING = 0x2180, 0x2182, 0x2184, 0x4000
SHIM_WORDS, SHIM_RETURN = 384, 0x2004
MAX_ENGINE_WORDS = CEILING - VECTOR
EXTERNALS = {'shim_return': SHIM_RETURN}
ASSEMBLER_SHA256 = 'e1dc1fadf1b21bece7237a95d18416f215cca5289e84d08fb714edfb376ca769'
TIMERLESS_SHA256 = '03c98f2144a44b814abeaf8192e7eb8fe4a44b8daff8933f5195d124837a650a'
OUTPUT_CAPTURE = 'move r0,x:>$5a00'
# Named data map (inclusive). Window 1 X:5000..5BFF is a claim, not a grant.
def _x_map():
    L = tables.LAYOUT
    rows = {
        'transport': (0x4D00, 0x4D07), 'reply block (minor 0: init clear only)': (0x4D08, 0x4D0F),
        'queue entries': (0x4D10, 0x4D4F), 'ready header': (0x4E90, 0x4E9F),
        'history, oscillator, filter and voice state': (tables.STATE_BEGIN, tables.STATE_END),
        'raw sources 0..20': (L['RAW'], L['RAW'] + 20), 'effective sources': (L['EFF'], L['EFF'] + 11),
        'sounds': (L['SOUND'], L['SOUND'] + 16 * tables.SOUND_WORDS - 1),
        'output base, caller SR, service count': (0x5A00, 0x5A02),
    }
    for name, _, words in tables.table_blocks():
        if name != 'b3_tbl_sound':
            at = next(a for n, a, w in tables.table_blocks() if n == name)
            rows['table ' + name[len('b3_tbl_'):]] = (at, at + len(words) - 1)
    return rows


X_MAP = _x_map()
Y_MAP = {}
FORBIDDEN = (r'\bsp\b', r'\bsc\b', r'\bssh\b', r'\bssl\b', r'\bsz\b', r'\bep\b', r'\bomr\b',
             r'\bvba\b', r'\bmovep\b', r'[xyp]:[<>]*\$ffff[0-9a-f]{2}\b', r'x:[<>]*\$4f[0-3][0-9a-f]\b')
NUMERIC_P_OPERAND = (r'^(jmp|jsr|jeq|jne|jge|jgt|jle|jlt|jcc|jcs|bra|bsr)\s+[<>]*\$',
                     r'^(jclr|jset|brclr|brset|jsclr|jsset)\s.*,[<>]*\$[0-9a-f]+$',
                     r'^do\s.*,[<>]*\$[0-9a-f]+$', r'\bp:[<>]*\$')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def packed(words):
    return b''.join(w.to_bytes(3, 'big') for w in words)


def unpack(data):
    if len(data) % 3:
        raise ValueError('incomplete 24-bit word')
    return [int.from_bytes(data[i:i + 3], 'big') for i in range(0, len(data), 3)]


def copy_tables_source():
    """The initialization code that copies every table from P to X (generated, one loop per table)."""
    rows = []
    for k, (name, dest, words) in enumerate(tables.table_blocks()):
        rows += [f'move #>@{name},r0', f'move #>${dest:x},r1', f'do #>${len(words):x},>@init_copy_{k}_end',
                 'move p:(r0)+,x0', 'nop', 'nop', 'move x0,x:(r1)+', f'init_copy_{k}_end:']
    return '\n'.join(rows) + '\n'


def engine_source():
    """engine.asm with the generated equates in front and the table copy code at its marker."""
    text = (HERE / 'engine.asm').read_text()
    if text.count(';@COPY_TABLES@') != 1:
        raise ValueError('engine.asm must have exactly one table copy marker')
    return tables.equ_text() + text.replace(';@COPY_TABLES@', copy_tables_source())


def table_source():
    rows = ['b3_tables_begin:']
    for name, _, words in tables.table_blocks():
        rows.append(f'{name}:')
        rows += ['nop'] * len(words)
    rows.append('b3_tables_end:')
    return '\n'.join(rows) + '\n'


def layout_source(engine_text, pad):
    if type(pad) is not int or pad < 0:
        raise ValueError('invalid padding')
    head = ['b3_vector:', 'jmp @b3_block', 'b3_zero_pair:', 'nop', 'nop']
    if pad:
        head += ['b3_pad:'] + ['nop'] * pad
    return '\n'.join(head) + '\n' + engine_text + table_source() + 'b3_end:\n'


def static_scan(engine_text):
    findings = []
    for number, text in assembler.records(engine_text):
        low = text.lower()
        for pattern in FORBIDDEN + NUMERIC_P_OPERAND:
            if re.search(pattern, low):
                findings.append((number, text, pattern))
    if findings:
        raise ValueError(f'engine source names forbidden resources: {findings[:4]}')


def build(executable, pad, shim=None, engine_text=None):
    executable = Path(executable)
    if sha(executable.read_bytes()) != ASSEMBLER_SHA256:
        raise ValueError('assembler differs from the supported pin')
    if engine_text is None:
        engine_text = engine_source()
    static_scan(engine_text)
    source = layout_source(engine_text, pad)
    words, listing, labels = assembler.assemble(executable, source, VECTOR, EXTERNALS)
    target = labels['b3_block']
    if words[0] != 0x0AF080 or words[1] != target or words[2:4] != [0, 0]:
        raise ValueError('engine vector or zero pair malformed')
    if labels['b3_zero_pair'] != ZERO_PAIR or target != TARGET_MIN + pad:
        raise ValueError('vector geometry moved')
    if any(words[4:4 + pad]):
        raise ValueError('padding is not zero')
    first = next(row for row in listing if row[0] == target)
    if first[2] != OUTPUT_CAPTURE:
        raise ValueError('output capture is not the first block-target instruction')
    order = ('b3_block', 'b3_code_end', 'b3_tables_begin', 'b3_tables_end', 'b3_end')
    addresses = [labels[name] for name in order]
    if addresses != sorted(addresses) or labels['b3_code_end'] != labels['b3_tables_begin']:
        raise ValueError('generated extents overlap or are out of order')
    end = labels['b3_end']
    if end > CEILING:
        raise ValueError('engine exceeds P:3FFF')
    data = tables.table_data()
    at = labels['b3_tables_begin'] - VECTOR
    if labels['b3_tables_end'] - labels['b3_tables_begin'] != len(data) or any(words[at:at + len(data)]):
        raise ValueError('table placeholders differ')
    words[at:at + len(data)] = data
    offset = 0
    for name, _, block in tables.table_blocks():
        if labels[name] != labels['b3_tables_begin'] + offset:
            raise ValueError(f'table symbol {name} misplaced')
        offset += len(block)
    if len(words) != end - VECTOR:
        raise ValueError('assembled length differs from labels')
    symbols = {name: labels[name] for name in ('b3_vector', 'b3_zero_pair', 'b3_block', 'b3_code_end',
                                               'b3_tables_begin', 'b3_tables_end', 'b3_end',
                                               *(n for n, _, _ in tables.table_blocks()))}
    symbols.update(EXTERNALS)
    layout = dict(format='formant-layout/1', origin_pad=pad, vector=VECTOR, target=target,
                  engine_words=len(words), code_words=labels['b3_code_end'] - target, table_words=len(data),
                  table_sha256=tables.digest(data),
                  extents={'vector': [VECTOR, VECTOR + 2], 'zero_pair': [ZERO_PAIR, ZERO_PAIR + 2],
                           'padding': [TARGET_MIN, target], 'code': [target, labels['b3_code_end']],
                           'tables': [labels['b3_tables_begin'], labels['b3_tables_end']]},
                  end=end, ceiling=CEILING, max_engine_words=MAX_ENGINE_WORDS,
                  body_words_with_shim=SHIM_WORDS + len(words))
    result = dict(words=words, listing=listing, labels=labels, symbols=symbols, layout=layout, source=source)
    if shim is not None:
        raw = Path(shim).read_bytes()
        if sha(raw) != TIMERLESS_SHA256 or len(unpack(raw)) != SHIM_WORDS:
            raise ValueError('shim image differs from the pinned timerless image')
        result['harness_body'] = unpack(raw) + words
    return result


def disassemble(executable, words, origin):
    lines = ''.join(f'{origin + i:06x}\t{w:06x} {words[i + 1] if i + 1 < len(words) else 0:06x}\n'
                    for i, w in enumerate(words))
    rows = subprocess.run([str(executable), 'dis'], input=lines, text=True,
                          capture_output=True, check=True).stdout.splitlines()
    return {int(r.split('\t')[0], 16): (int(r.split('\t')[1]), r.split('\t')[2]) for r in rows}


def write(result, executable, out):
    out.mkdir(parents=True, exist_ok=False)
    words = result['words']
    files = {'engine.u24be': packed(words),
             'labels.json': (json.dumps(result['labels'], indent=1, sort_keys=True) + '\n').encode(),
             'symbols.json': (json.dumps(result['symbols'], indent=1, sort_keys=True) + '\n').encode(),
             'layout.json': (json.dumps(result['layout'], indent=1, sort_keys=True) + '\n').encode(),
             'source-resolved.asm': result['source'].encode()}
    if 'harness_body' in result:
        files['harness-body.u24be'] = packed(result['harness_body'])
    files['listing.tsv'] = ''.join(f'{at:06x}\t{" ".join(f"{w:06x}" for w in ws)}\t{text}\t{line}\n'
                                   for at, ws, text, line in result['listing']).encode()
    dis = disassemble(executable, words, VECTOR)
    files['disassembly.tsv'] = ''.join(f'{a:06x}\t{n}\t{d}\n' for a, (n, d) in sorted(dis.items())).encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    (out / 'SHA256SUMS').write_text(''.join(f'{sha(d)}  {n}\n' for n, d in sorted(files.items())))
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--assembler', type=Path, required=True)
    parser.add_argument('--shim', type=Path)
    parser.add_argument('--pad', type=int, action='append', required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    if args.out.exists():
        parser.error('output directory already exists')
    args.out.mkdir(parents=True)
    for pad in args.pad:
        result = build(args.assembler.resolve(), pad, args.shim)
        write(result, args.assembler.resolve(), args.out / f'origin-{result["layout"]["target"]:04x}')
        lay = result['layout']
        print(f'pad {pad}: target {lay["target"]:#06x}, {lay["engine_words"]} engine words '
              f'({lay["code_words"]} code, {lay["table_words"]} tables), end {lay["end"]:#06x}')


if __name__ == '__main__':
    main()
