# SPDX-License-Identifier: MIT
"""Build the resonator engine body (engine ABI 3.0, minor 0) at one or more origins.

Layout as FM 2.0 (tools/dspvoice300fm/build.py): P:2180/2181 engine vector (0x0AF080, target),
P:2182/2183 zero pair, optional zero padding, the block target, the engine code, then the
generated P tables. Every P table reference is a generated label. engine.asm names layout and
table constants as {NAME} or {expression}; they are substituted here (code only, never comments).
Lines between ';#variant' and ';#end' are emitted once per line memory, x and y: {M} becomes the
memory space and {V} the label suffix.

Outputs are offline fixtures: engine.u24be (P:2180 onward) and, with a shim image,
harness-body.u24be (shim words 0..383 + engine) for the emulator harness.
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
from dspvoice300rings import assembler, layout, tables  # noqa: E402
sys.path.insert(0, str(HERE.parent / 'dspvoice300fm' / 'packaging'))
import cre3pack  # noqa: E402
import usbfit  # noqa: E402

VECTOR, ZERO_PAIR, TARGET_MIN, CEILING = 0x2180, 0x2182, 0x2184, 0x4000
SHIM_WORDS, SHIM_RETURN = 384, 0x2004


def usb_header_bytes():
    """H of the USB file this engine ships as: the manifest's records and its 'usb' overlay. The build tag
    always carries a 40-digit commit, so a placeholder of that length gives the packed size."""
    manifest = json.loads((HERE / 'packaging' / 'manifest.json').read_text())
    manifest['usb']['build']['commit'] = '0' * 40
    meta = cre3pack.apply_overlay(manifest, 'usb')
    # The shipped file then goes through engine_file.py ui3, which adds one 8-byte kind 4 record for each wanted
    # config macro (sources 9..11).
    wanted = int(manifest['header']['wanted_sources'], 0)
    ui3_records = sum(1 for source in (9, 10, 11) if wanted >> source & 1)
    return (64 + len(cre3pack.encode_descriptors(manifest)) + len(cre3pack.encode_controls(manifest))
            + 8 * ui3_records + len(cre3pack.encode_metadata(meta)))


USB_H = usb_header_bytes()
BODY_CAP = usbfit.max_body_words(USB_H)      # shim + engine words under the USB staging cap at this H
EXTERNALS = {'shim_return': SHIM_RETURN}
ASSEMBLER_SHA256 = 'e1dc1fadf1b21bece7237a95d18416f215cca5289e84d08fb714edfb376ca769'
TIMERLESS_SHA256 = '03c98f2144a44b814abeaf8192e7eb8fe4a44b8daff8933f5195d124837a650a'
METER_SHA256 = '5985d59024afb8022503cce7e9dd9b1c2ce1bda8eaafa0847154c4f527cf6afb'   # shim-rev8/pin-01 meter
FORBIDDEN = (r'\bsp\b', r'\bsc\b', r'\bssh\b', r'\bssl\b', r'\bsz\b', r'\bep\b', r'\bomr\b',
             r'\bvba\b', r'\bmovep\b', r'[xyp]:[<>]*\$ffff[0-9a-f]{2}\b', r'x:[<>]*\$4f[0-3][0-9a-f]\b')
NUMERIC_P_OPERAND = (r'^(jmp|jsr|jeq|jne|jge|jgt|jle|jlt|jcc|jcs|bra|bsr)\s+[<>]*\$',
                     r'^(jclr|jset|brclr|brset|jsclr|jsset)\s.*,[<>]*\$[0-9a-f]+$',
                     r'^do\s.*,[<>]*\$[0-9a-f]+$', r'\bp:[<>]*\$')
FIRST = 'move r0,x:>$4e00'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def packed(words):
    return b''.join(w.to_bytes(3, 'big') for w in words)


def unpack(data):
    if len(data) % 3:
        raise ValueError('incomplete 24-bit word')
    return [int.from_bytes(data[i:i + 3], 'big') for i in range(0, len(data), 3)]


def names():
    out = dict(layout.constants())
    out.update(tables.constants())
    return out


def expand_variants(text):
    """Emit each ';#variant' block once with {M}=x/{V}=_x and once with {M}=y/{V}=_y."""
    out, block = [], None
    for line in text.splitlines():
        if line.strip() == ';#variant':
            block = []
            continue
        if line.strip() == ';#end':
            for space in ('x', 'y'):
                out += [b.replace('{M}', space).replace('{V}', '_' + space) for b in block]
            block = None
            continue
        (out if block is None else block).append(line)
    if block is not None:
        raise ValueError('unterminated variant block')
    return '\n'.join(out) + '\n'


def substitute(text):
    values = names()

    def one(match):
        expr = match[1]
        value = eval(expr, {'__builtins__': {}}, values)  # noqa: S307 (own source, own names)
        if type(value) is not int or not 0 <= value <= 0xFFFFFF:
            raise ValueError(f'constant {expr} = {value!r} is not a 24-bit word')
        return f'${value:x}'
    rows = []
    for line in text.splitlines():
        code, sep, comment = line.partition(';')
        rows.append(re.sub(r'\{([^{}]+)\}', one, code) + sep + comment)
    return '\n'.join(rows) + '\n'


def table_source():
    lines = ['res_tables_begin:']
    for name, words in tables.TABLES:
        lines.append(f'{name}:')
        lines += ['nop'] * len(words)
    lines.append('res_tables_end:')
    return '\n'.join(lines) + '\n'


def engine_source(engine_text=None):
    if engine_text is None:
        engine_text = (HERE / 'engine.asm').read_text()
    return substitute(expand_variants(engine_text))


def layout_source(engine, pad):
    if type(pad) is not int or pad < 0:
        raise ValueError('invalid padding')
    head = ['res_vector:', 'jmp @res_block', 'res_zero_pair:', 'nop', 'nop']
    if pad:
        head += ['res_pad:'] + ['nop'] * pad
    return '\n'.join(head) + '\n' + engine + 'res_code_end:\n' + table_source() + 'res_end:\n'


def static_scan(engine):
    findings = []
    for number, text in assembler.records(engine):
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
    engine = engine_source(engine_text)
    static_scan(engine)
    source = layout_source(engine, pad)
    words, listing, labels = assembler.assemble(executable, source, VECTOR, EXTERNALS)
    target = labels['res_block']
    if words[0] != 0x0AF080 or words[1] != target or words[2:4] != [0, 0]:
        raise ValueError('engine vector or zero pair malformed')
    if labels['res_zero_pair'] != ZERO_PAIR or target != TARGET_MIN + pad:
        raise ValueError('vector geometry moved')
    if any(words[4:4 + pad]):
        raise ValueError('padding is not zero')
    first = next(row for row in listing if row[0] == target)
    if first[2] != FIRST:
        raise ValueError('output capture is not the first block-target instruction')
    at = labels['res_tables_begin'] - VECTOR
    for name, data in tables.TABLES:
        start = labels[name] - VECTOR
        if start != at or words[start:start + len(data)] != [0] * len(data):
            raise ValueError(f'table {name} misplaced or placeholders not zero')
        words[start:start + len(data)] = data
        at += len(data)
    end = labels['res_end']
    if at != end - VECTOR or len(words) != end - VECTOR:
        raise ValueError('assembled length differs from labels')
    if end > CEILING:
        raise ValueError('engine exceeds P:3FFF')
    body = SHIM_WORDS + len(words) - pad          # the origin padding is a relocation test; the file ships at pad 0
    if body > BODY_CAP:
        raise ValueError(f'body {body} words over the USB cap {BODY_CAP} at H {USB_H}')
    layout_info = dict(
        format='resonator-layout/1', origin_pad=pad, vector=VECTOR, target=target,
        engine_words=len(words), code_words=labels['res_code_end'] - target,
        table_words=tables.table_words(), end=end, body_words_with_shim=body, body_cap=BODY_CAP, usb_h=USB_H,
        tables={name: labels[name] for name, _ in tables.TABLES})
    symbols = {k: v for k, v in labels.items()}
    result = dict(words=words, listing=listing, labels=labels, symbols=symbols, layout=layout_info,
                  source=source)
    if shim is not None:
        data = Path(shim).read_bytes()
        shim_words = unpack(data)
        if sha(data) not in (TIMERLESS_SHA256, METER_SHA256) or len(shim_words) != SHIM_WORDS:
            raise ValueError('shim image differs from the pinned timerless and meter images')
        result['harness_body'] = shim_words + words
    return result


def disassemble(executable, words, origin):
    lines = ''.join(f'{origin + i:06x}\t{w:06x} {words[i + 1] if i + 1 < len(words) else 0:06x}\n'
                    for i, w in enumerate(words))
    rows = subprocess.run([str(executable), 'dis'], input=lines, text=True,
                          capture_output=True, check=True).stdout.splitlines()
    return {int(r.split('\t')[0], 16): (int(r.split('\t')[1]), r.split('\t')[2]) for r in rows}


def write(result, executable, out):
    out.mkdir(parents=True, exist_ok=False)
    files = {'engine.u24be': packed(result['words']),
             'labels.json': (json.dumps(result['labels'], indent=1, sort_keys=True) + '\n').encode(),
             'layout.json': (json.dumps(result['layout'], indent=1, sort_keys=True) + '\n').encode(),
             'source-resolved.asm': result['source'].encode()}
    if 'harness_body' in result:
        files['harness-body.u24be'] = packed(result['harness_body'])
    files['listing.tsv'] = ''.join(f'{at:06x}\t{" ".join(f"{w:06x}" for w in ws)}\t{text}\t{line}\n'
                                   for at, ws, text, line in result['listing']).encode()
    dis = disassemble(executable, result['words'], VECTOR)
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
              f'({lay["code_words"]} code, {lay["table_words"]} table), body {lay["body_words_with_shim"]} '
              f'of {BODY_CAP}, end {lay["end"]:#06x}')


if __name__ == '__main__':
    main()
