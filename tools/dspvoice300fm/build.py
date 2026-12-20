# SPDX-License-Identifier: MIT
"""Build the offline FM 2.0 engine body (work packages 1 and 2) at one or more origins.

Layout (frozen revision 8 interface-proposal 8.1, revision 9 engines-dev.md):
P:2180/2181 engine vector (0x0AF080, target), P:2182/2183 zero pair, optional
zero padding, the block target at or above P:2184, the engine code, then the
generated tables and cosine weights. Every P table reference is a generated
label. No startup, no fixed helper origin and no P:2200 entry remain.

Outputs are offline fixtures only: engine.u24be (P:2180 onward) and, when a
shim image is supplied, harness-body.u24be (shim words 0..383 + engine) for
the emulator harness. This is not a CRE3 file and not a release artifact.
Work package 2 adds the ABI 3.0 ready header, queue lifecycle, decoder, raw
sources and K = 4 service (D3..D7); X_MAP names every data word the engine
may touch, and the access inventory is checked against it.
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
from dspvoice300fm import assembler, tables  # noqa: E402

VECTOR, ZERO_PAIR, TARGET_MIN, CEILING = 0x2180, 0x2182, 0x2184, 0x4000
SHIM_WORDS, SHIM_RETURN = 384, 0x2004
MAX_ENGINE_WORDS = CEILING - VECTOR          # 7,808
EXTERNALS = {'shim_return': SHIM_RETURN}
ASSEMBLER_SHA256 = 'e1dc1fadf1b21bece7237a95d18416f215cca5289e84d08fb714edfb376ca769'
TIMERLESS_SHA256 = '03c98f2144a44b814abeaf8192e7eb8fe4a44b8daff8933f5195d124837a650a'
GAIN_Q23 = 0x50C336
# Named data map of the engine (ranges inclusive). Window 0 X:4E00..4E8F, window 1 X:5000..5BFF,
# window 2 Y:3400..3FFF are claims, not grants; the fixed transport and ready header words are
# the frozen page's. Words of a window outside every named range are never touched.
X_MAP = {
    'transport': (0x4D00, 0x4D07), 'reply block (minor 0: init clear only)': (0x4D08, 0x4D0F),
    'queue entries': (0x4D10, 0x4D4F),
    'voices, lanes, spare and register saves (0x76-word clear)': (0x4E00, 0x4E75),
    'FM state moved from the ready header (D3): cut flag, tone cache, cutoff/resonance cache': (0x4E7C, 0x4E7E),
    'output base (D2c)': (0x4E7F, 0x4E7F), 'envelope latches': (0x4E80, 0x4E83),
    'ready header': (0x4E90, 0x4E9F),
    'envelope tables': (0x5000, 0x51FF), 'filter block': (0x5200, 0x522E), 'FM globals (X:530D velocity to depth, X:530E sound slot, X:530F preset scratch, X:5310 velocity table word, FM3)': (0x5300, 0x5327),
    'voice FM records': (0x5400, 0x547F), 'tone mapping table': (0x5500, 0x55FF),
    'tone scratch': (0x5600, 0x560C), 'depth table': (0x5700, 0x577F),
    'modulator latch': (0x5800, 0x5802), 'key-scale and modulator scratch': (0x5804, 0x5807),
    'sound latch': (0x5808, 0x5808), 'live feedback': (0x5809, 0x580A),
    'pending modulator snapshots': (0x5810, 0x581F), 'pending sound snapshots': (0x5820, 0x5823),
    'WP6 entry-rate table (count-indexed) and its SR-mode tag': (0x5880, 0x59A0),
    'release records and scratch; WP6 rate and weight buffers': (0x5A00, 0x5A7F),
    'FM3 depth ramp table (block pass)': (0x5AA0, 0x5ABF),
    'FM3 operator envelope records and routing words': (0x5480, 0x54FF), 'FM3 preset feedback per voice': (0x5780, 0x5783), 'FM3 LFO state per voice': (0x5790, 0x57AF),
    'FM3 stage 1: the clear of the globals and the record unpack scratch: record bytes, preset words, index offsets, flags (record.py)': (0x5328, 0x53B1),
    'raw sources 0..11 (D5)': (0x5B00, 0x5B0B), 'service count and source group mask (D5, D6)': (0x5B0C, 0x5B0D),
}
Y_MAP = {'sine table': (0x3400, 0x3800), 'voice render buffer': (0x3F00, 0x3F1F),
         'WP6b release scratch: R and the Elo of each sample': (0x3F20, 0x3F41),
         'FM3 operator block buffers (op3 history and outputs, op2, op1), level tables and the modulator sum': (0x3D00, 0x3E1F)}
# Engine code must never name these (interface-proposal 8.3.1, 8.3.3).
FORBIDDEN = (r'\bsp\b', r'\bsc\b', r'\bssh\b', r'\bssl\b', r'\bsz\b', r'\bep\b', r'\bomr\b',
             r'\bvba\b', r'\bmovep\b', r'[xyp]:[<>]*\$ffff[0-9a-f]{2}\b', r'x:[<>]*\$4f[0-3][0-9a-f]\b')
# Control-flow and P operands must be labels: a numeric operand here is an unrelocated P address.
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


def layout_source(engine_text, pad, slots=None, bank='classic'):
    if type(pad) is not int or pad < 0:
        raise ValueError('invalid padding')
    head = ['fm2_vector:', 'jmp @fm2_block', 'fm2_zero_pair:', 'nop', 'nop']
    if pad:
        head += ['fm2_pad:'] + ['nop'] * pad
    return '\n'.join(head) + '\n' + engine_text + tables.placeholder_source(slots, bank) + 'fm2_end:\n'


def static_scan(engine_text):
    """Refuse forbidden names and any numeric literal inside the P engine range."""
    findings = []
    for number, text in assembler.records(engine_text):
        low = text.lower()
        for pattern in FORBIDDEN:
            if re.search(pattern, low):
                findings.append((number, text, pattern))
        for pattern in NUMERIC_P_OPERAND:
            if re.search(pattern, low):
                findings.append((number, text, pattern))
    if findings:
        raise ValueError(f'engine source names forbidden resources: {findings[:4]}')


def numeric_p_range_literals(engine_text):
    """Every numeric literal in [0x2000, 0x4000), with its source line, for the audit."""
    rows = []
    for number, text in assembler.records(engine_text):
        for literal in re.findall(r'\$([0-9a-f]+)\b', text.lower()):
            value = int(literal, 16)
            if 0x2000 <= value < 0x4000:
                rows.append({'line': number, 'text': text, 'value': value})
    return rows


def slot_text(engine_text, slots):
    """The ABI accepts sound slots 0..31 (PARAM masks); a test build with more presets widens both masks."""
    if slots == 32:
        return engine_text
    if slots != 64:
        raise ValueError('slots must be 32 or 64')
    for old, new in (('move #>$ffffe0,b\nd_param_mask:', 'move #>$ffffc0,b\nd_param_mask:'),
                     ('d_param3_sound_check:\nand #>$60,a', 'd_param3_sound_check:\nand #>$40,a')):
        if engine_text.count(old) == 1:
            engine_text = engine_text.replace(old, new)
    return engine_text


def abi_text(engine_text, minor):
    """The ready header VERSION is 0x000300 + the ABI minor of the file header (+20, check 14): minor 1 is needed above 32
    sound slots (engines-dev.md, header table, +46 and check 7), minor 2 for engine parameters and QUERY (FM 3.0.0 stage 2). The
    engine checks and writes the same word."""
    if minor == 0:
        return engine_text
    if minor not in (1, 2):
        raise ValueError('abi minor must be 0, 1 or 2')
    for old, new in (('move x:>$4e91,a\ncmp #>$300,a', f'move x:>$4e91,a\ncmp #>$30{minor},a'),
                     ('move #>$300,a\nmove a1,x:>$4e91', f'move #>$30{minor},a\nmove a1,x:>$4e91')):
        if engine_text.count(old) != 1:
            raise ValueError('ready header VERSION site not found exactly once')
        engine_text = engine_text.replace(old, new)
    return engine_text


DEFAULT_ABI_MINOR = 0        # run.py --abi-minor 1 builds every fixture at ABI minor 1 (the 64-sound file's VERSION word)


DEFAULT_BANK = 'classic'        # run.py --record builds every fixture with the record bank


def build(executable, pad, shim=None, engine_text=None, slots=None, bank=None, abi_minor=None):
    """Build at one origin. engine_text replaces engine.asm (source mutants of the runner only). Bank 'release' is the
    32-sound release build (ABI minor 0), 'release64' the 64-sound build (64 slots, ABI minor 1)."""
    executable = Path(executable)
    bank = DEFAULT_BANK if bank is None else bank
    if sha(executable.read_bytes()) != ASSEMBLER_SHA256:
        raise ValueError('assembler differs from the supported pin')
    if engine_text is None:
        engine_text = (HERE / 'engine.asm').read_text()
    slots = {'release': 32, 'release64': 64, 'record64': 64, 'record64w': 64, 'store64': 64, 'store64w': 64}.get(bank, tables.SLOTS) if slots is None else slots
    if abi_minor is None:
        abi_minor = 1 if bank == 'release64' else 2 if bank in tables.STORE_BANKS else DEFAULT_ABI_MINOR
    if bank in tables.RECORD_BANKS and 'ru_split:' not in engine_text:        # mutants arrive patched
        from dspvoice300fm import record
        engine_text = record.record_text(engine_text)
    if bank in tables.STORE_BANKS and 'st_param:' not in engine_text:
        from dspvoice300fm import store
        engine_text = store.store_text(engine_text)
    engine_text = abi_text(slot_text(engine_text, slots), abi_minor)
    static_scan(engine_text)
    source = layout_source(engine_text, pad, slots, bank)
    words, listing, labels = assembler.assemble(executable, source, VECTOR, EXTERNALS)
    target = labels['fm2_block']
    if words[0] != 0x0AF080 or words[1] != target or words[2:4] != [0, 0]:
        raise ValueError('engine vector or zero pair malformed')
    if labels['fm2_zero_pair'] != ZERO_PAIR or target != TARGET_MIN + pad:
        raise ValueError('vector geometry moved')
    if any(words[4:4 + pad]):
        raise ValueError('padding is not zero')
    # The first block-target instruction captures the output base (D2c).
    first = next(row for row in listing if row[0] == target)
    if first[2] != 'move r0,x:>$4e7f':
        raise ValueError('output capture is not the first block-target instruction')
    order = ('fm2_block', 'fm2_code_end', 'fm2_tables_begin', 'fm2_tables_end', 'fm2_presets', 'fm2_presets_end', 'fm2_algs', 'fm2_algs_end',
             'fm2_lfo', 'fm2_lfo_end', tables.COSINE_SYMBOL, 'fm2_cosine_end', 'fm2_end')
    addresses = [labels[name] for name in order]
    if addresses != sorted(addresses) or labels['fm2_code_end'] != labels['fm2_tables_begin']:
        raise ValueError('generated extents overlap or are out of order')
    if labels['fm2_tables_end'] - labels['fm2_tables_begin'] != tables.WORDS:
        raise ValueError('table extent differs')
    if labels['fm2_presets_end'] - labels['fm2_presets'] != tables.preset_region(slots, bank) or labels['fm2_presets'] != labels['fm2_tables_end']:
        raise ValueError('preset extent differs')
    if labels['fm2_algs_end'] - labels['fm2_algs'] != tables.ALGORITHM_WORDS or labels['fm2_algs'] != labels['fm2_presets_end']:
        raise ValueError('algorithm table extent differs')
    if labels['fm2_lfo_fades'] - labels['fm2_lfo'] != len(tables.LFO_RATES):
        raise ValueError('LFO fade table misplaced')
    if labels['fm2_lfo_end'] - labels['fm2_lfo'] != tables.LFO_WORDS or labels['fm2_lfo'] != labels['fm2_algs_end']:
        raise ValueError('LFO table extent differs')
    if labels['fm2_cosine_end'] - labels[tables.COSINE_SYMBOL] != tables.COSINE_WORDS:
        raise ValueError('cosine extent differs')
    end = labels['fm2_end']
    if end > CEILING or end - VECTOR > MAX_ENGINE_WORDS:
        raise ValueError('engine exceeds P:3FFF')
    for name, offset in tables.TABLE_SYMBOLS.items():
        if labels[name] != labels['fm2_tables_begin'] + offset:
            raise ValueError(f'table symbol {name} misplaced')
    data = tables.table_data()
    at = labels['fm2_tables_begin'] - VECTOR
    if words[at:at + tables.WORDS] != [0] * tables.WORDS:
        raise ValueError('table placeholders are not zero')
    words[at:at + tables.WORDS] = data
    at = labels['fm2_presets'] - VECTOR
    if words[at:at + tables.preset_region(slots, bank)] != [0] * tables.preset_region(slots, bank):
        raise ValueError('preset placeholders are not zero')
    words[at:at + tables.preset_region(slots, bank)] = tables.preset_words(slots, bank)
    at = labels['fm2_algs'] - VECTOR
    if words[at:at + tables.ALGORITHM_WORDS] != [0] * tables.ALGORITHM_WORDS:
        raise ValueError('algorithm placeholders are not zero')
    words[at:at + tables.ALGORITHM_WORDS] = tables.algorithm_words()
    at = labels['fm2_lfo'] - VECTOR
    if words[at:at + tables.LFO_WORDS] != [0] * tables.LFO_WORDS:
        raise ValueError('LFO placeholders are not zero')
    words[at:at + tables.LFO_WORDS] = tables.lfo_words()
    at = labels[tables.COSINE_SYMBOL] - VECTOR
    if words[at:at + 32] != [0] * 32:
        raise ValueError('cosine placeholders are not zero')
    words[at:at + 32] = tables.cosine32()
    if len(words) != end - VECTOR:
        raise ValueError('assembled length differs from labels')
    symbols = {name: labels[name] for name in
               ('fm2_vector', 'fm2_zero_pair', 'fm2_block', 'fm2_code_end', 'fm2_tables_begin',
                'fm2_tables_end', 'fm2_presets', 'fm2_presets_end', 'fm2_algs', 'fm2_algs_end', 'fm2_lfo', 'fm2_lfo_end', tables.COSINE_SYMBOL, 'fm2_cosine_end', 'fm2_end',
                *tables.TABLE_SYMBOLS)}
    symbols.update(EXTERNALS)
    layout = dict(
        format='fm20-wp2-layout/1', origin_pad=pad, vector=VECTOR, target=target,
        engine_words=len(words), code_words=labels['fm2_code_end'] - target,
        table_words=tables.WORDS, preset_words=tables.preset_region(slots, bank), cosine_words=tables.COSINE_WORDS,
        extents={'vector': [VECTOR, VECTOR + 2], 'zero_pair': [ZERO_PAIR, ZERO_PAIR + 2],
                 'padding': [TARGET_MIN, target], 'code': [target, labels['fm2_code_end']],
                 'tables': [labels['fm2_tables_begin'], labels['fm2_tables_end']],
                 'presets': [labels['fm2_presets'], labels['fm2_presets_end']],
                 'algorithms': [labels['fm2_algs'], labels['fm2_algs_end']],
                 'lfo': [labels['fm2_lfo'], labels['fm2_lfo_end']],
                 'cosine': [labels[tables.COSINE_SYMBOL], labels['fm2_cosine_end']]},
        end=end, ceiling=CEILING, max_engine_words=MAX_ENGINE_WORDS,
        body_words_with_shim=SHIM_WORDS + len(words), gain_q23=GAIN_Q23)
    result = dict(words=words, listing=listing, labels=labels, symbols=symbols,
                  layout=layout, source=source)
    if shim is not None:
        shim_words = unpack(Path(shim).read_bytes())
        if sha(Path(shim).read_bytes()) != TIMERLESS_SHA256 or len(shim_words) != SHIM_WORDS:
            raise ValueError('shim image differs from the pinned timerless image')
        result['harness_body'] = shim_words + words
    return result


def disassemble(executable, words, origin):
    """Backend disassembly of final words (not an independent decoder)."""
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
    listing = ''.join(f'{at:06x}\t{" ".join(f"{w:06x}" for w in ws)}\t{text}\t{line}\n'
                      for at, ws, text, line in result['listing'])
    files['listing.tsv'] = listing.encode()
    dis = disassemble(executable, words, VECTOR)
    files['disassembly.tsv'] = ''.join(f'{a:06x}\t{n}\t{d}\n' for a, (n, d) in sorted(dis.items())).encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    (out / 'SHA256SUMS').write_text(''.join(f'{sha(d)}  {n}\n' for n, d in sorted(files.items())))
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--assembler', type=Path, required=True)
    parser.add_argument('--shim', type=Path, help='pinned timerless.u24be, for the harness body')
    parser.add_argument('--pad', type=int, action='append', required=True,
                        help='zero words between P:2184 and the block target (repeatable)')
    parser.add_argument('--bank', help=f'sound bank and engine form (default {DEFAULT_BANK}; the FM 3.0.1 release is store64)')
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    if args.out.exists():
        parser.error('output directory already exists')
    args.out.mkdir(parents=True)
    for pad in args.pad:
        result = build(args.assembler.resolve(), pad, args.shim, bank=args.bank)
        write(result, args.assembler.resolve(), args.out / f'origin-{result["layout"]["target"]:04x}')
        print(f'pad {pad}: target {result["layout"]["target"]:#06x}, '
              f'{result["layout"]["engine_words"]} engine words, end {result["layout"]["end"]:#06x}')


if __name__ == '__main__':
    main()
