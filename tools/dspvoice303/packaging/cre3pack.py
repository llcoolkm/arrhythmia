#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""303 CRE3 ABI 3.0.0 packager (from tools/dspvoice300fm/packaging; format minor 1 and 2 and the engine config byte added). Offline.

    cre3pack.py --manifest manifest.json --engine ENGINE.u24be --shim-pin PIN_DIR --out FILE.dse
                [--variant timerless] [--placeholder | --candidate | --release] [--report REPORT.json]

Layout of the produced file (frozen revision 9 engine interface, "The engine file"):

    fixed header 64 | control records 8*C | metadata, end marker 0xFF, zero pad to a multiple of 4
    body: 384 shim words (the pinned image, padding included) | engine words from P:0x2180

ENGINE.u24be is the assembled engine, big-endian 24-bit words from P:0x2180: the engine vector
(0x0AF080, target), the zero reserved pair, then code and tables. The packager recomputes the
body CRC, the header CRC (+60 taken as zero), H and n. It never edits engine words. It refuses
an engine whose vector or reserved pair is wrong. It is not the old reheader and it is not a
port of any old file. A file made with --placeholder or --candidate carries a metadata name and
description that say it is not a release; a final build without either flag is a separate, later act.

The independent checker is cre3check.py. It shares no code with this module.
"""
import argparse
import hashlib
import json
import struct
import sys
import zlib
from pathlib import Path

PIN_SHA256 = '71c1bd659f980366b76561c9b7de11f645ecf67e379dd56951a6b0f8235edf6e'
SHIM_WORDS = 384
ENGINE_BASE = 0x2180
JMP_ABS = 0x0AF080
MAX_BODY_WORDS = 8192
MAX_HEADER = 4096
METER_NEED = 0x20

CONTROL_KINDS = {1: 'sounds', 2: 'choice', 3: 'toggle', 4: 'continuous', 5: 'macro defaults', 6: 'identity', 7: 'step tool (minor 2)'}


class PackError(ValueError):
    pass


def need(condition, message):
    if not condition:
        raise PackError(message)


def num(value, low, high, name):
    if isinstance(value, str):
        value = int(value, 0)
    need(type(value) is int and low <= value <= high, f'{name}: integer {low}..{high} required, got {value!r}')
    return value


def ascii_text(value, low, high, name):
    need(isinstance(value, str) and low <= len(value) <= high and all(32 <= ord(c) <= 126 for c in value),
         f'{name}: printable ASCII, {low}..{high} characters')
    return value.encode('ascii')


def words_from_u24(data, name):
    need(len(data) % 3 == 0, f'{name}: whole 24-bit words required')
    return [int.from_bytes(data[i:i + 3], 'big') for i in range(0, len(data), 3)]


def load_shim(pin_dir, variant, expect_pin_sha256=PIN_SHA256):
    """Read the pinned preparation image. The pin file, the image and its padded CRC are all verified."""
    pin_dir = Path(pin_dir)
    pin_bytes = (pin_dir / 'shim-pin.json').read_bytes()
    need(hashlib.sha256(pin_bytes).hexdigest() == expect_pin_sha256, 'shim-pin.json is not the pinned file')
    pin = json.loads(pin_bytes)
    need(pin['region_words'] == SHIM_WORDS and variant in pin['variants'], f'unknown shim variant {variant!r}')
    entry = pin['variants'][variant]
    name = f'{variant}.u24be'
    image = (pin_dir / name).read_bytes()
    need(len(image) == 3 * SHIM_WORDS, f'{name}: exactly {SHIM_WORDS} words required')
    need(hashlib.sha256(image).hexdigest() == entry['files'][name], f'{name}: digest differs from the pin')
    need(f'{zlib.crc32(image):08x}' == entry['padded_crc32'], f'{name}: padded CRC differs from the pin')
    need(entry['total_words'] == SHIM_WORDS and entry['active_words'] + entry['padding_words'] == SHIM_WORDS,
         f'{name}: pin geometry')
    return image


def check_engine(engine):
    words = words_from_u24(engine, 'engine')
    n = SHIM_WORDS + len(words)
    need(len(words) >= 5 and n <= MAX_BODY_WORDS, f'engine words: 5..{MAX_BODY_WORDS - SHIM_WORDS} required')
    need(words[0] == JMP_ABS, 'engine word 0 is not the absolute jmp 0x0AF080')
    need(ENGINE_BASE + 4 <= words[1] < 0x2000 + n, 'engine vector target outside 0x2184 .. end of body')
    need(words[2] == 0 and words[3] == 0, 'reserved pair P:0x2182/0x2183 is not zero')
    return len(words)


def encode_controls(manifest):
    records = []
    for i, entry in enumerate(manifest.get('controls', [])):
        raw = bytes.fromhex(entry['hex'])
        need(len(raw) == 8, f'control record {i}: 8 bytes required')
        records.append(raw)
    need(len(records) <= 16, 'at most 16 control records')
    return b''.join(records)


def encode_descriptors(manifest):
    out = b''
    for i, d in enumerate(manifest.get('table_descriptors', [])):
        out += struct.pack('<4B2H', num(d['id'], 0, 15, 'table id'), num(d['window'], 0, 5, 'window'),
                           num(d['flags'], 0, 3, 'table flags'), 0, num(d['offset'], 0, 0xFFFF, 'offset'),
                           num(d['length'], 1, 0xFFFF, 'length'))
    need(len(out) // 8 <= 15, 'at most 15 table descriptors')
    return out


def tlv(tag, payload):
    need(1 <= tag <= 0xFE and len(payload) <= 255, 'tlv bounds')
    return bytes([tag, len(payload)]) + payload


def encode_metadata(meta):
    """Canonical order: 01 02 03 04, 10 by id, 11 by id, 12 by index, 30 by slot, 50, 60."""
    out = b''
    if 'name' in meta:
        out += tlv(0x01, ascii_text(meta['name'], 1, 24, 'name'))
    if 'author' in meta:
        out += tlv(0x02, ascii_text(meta['author'], 1, 32, 'author'))
    if 'licence' in meta:
        out += tlv(0x03, ascii_text(meta['licence'], 1, 32, 'licence'))
    if 'description' in meta:
        out += tlv(0x04, ascii_text(meta['description'], 1, 128, 'description'))
    for key in sorted(meta.get('source_labels', {}), key=int):
        out += tlv(0x10, bytes([num(key, 0, 255, 'source id')]) + ascii_text(meta['source_labels'][key], 1, 12, 'source label'))
    for key in sorted(meta.get('source_details', {}), key=int):
        d = meta['source_details'][key]
        out += tlv(0x11, bytes([num(key, 0, 255, 'source id'), num(d['live'], 0, 1, 'live'), num(d['default'], 0, 127, 'default')]))
    for key in sorted(meta.get('control_labels', {}), key=int):
        out += tlv(0x12, bytes([num(key, 0, 255, 'record index')]) + ascii_text(meta['control_labels'][key], 1, 12, 'control label'))
    for key in sorted(meta.get('sound_names', {}), key=int):
        out += tlv(0x30, bytes([num(key, 0, 255, 'slot')]) + ascii_text(meta['sound_names'][key], 1, 12, 'sound name'))
    if 'build' in meta:
        # A build tag without a commit carries the zero commit: no source commit (the release files).
        commit = bytes.fromhex(meta['build'].get('commit', '00' * 20))
        need(len(commit) == 20, 'build commit: 20 bytes')
        out += tlv(0x50, commit + ascii_text(meta['build']['assembler'], 1, 32, 'assembler identity'))
    for m in meta.get('measurements', []):
        out += tlv(0x60, struct.pack('<BIIB', num(m['lanes'], 0, 255, 'lanes'), num(m['cycles'], 0, 0xFFFFFFFF, 'cycles'),
                                     num(m['meter_build'], 0, 0xFFFFFFFF, 'meter build'), num(m['scene'], 0, 255, 'scene')))
    if out:
        out += b'\xff'
        out += bytes(-len(out) % 4)
    return out


OVERLAYS = ('placeholder', 'candidate', 'usb', 'release')


def overlay_name(placeholder):
    """True selects the placeholder overlay (the WP3 form); a string names an overlay; False or None: none."""
    if placeholder is True:
        return 'placeholder'
    if not placeholder:
        return None
    need(placeholder in OVERLAYS, f'unknown overlay {placeholder!r}')
    return placeholder


def apply_overlay(manifest, placeholder):
    """An overlay updates the base metadata; an overlay with "replace": true is the whole metadata (WP5 USB fit)."""
    meta = dict(manifest['metadata'])
    name = overlay_name(placeholder)
    if name:
        need(name in manifest, f'manifest has no {name!r} overlay')
        overlay = dict(manifest[name])
        replace = overlay.pop('replace', False)
        need(replace in (False, True), 'overlay replace flag')
        if replace:
            meta = overlay
        else:
            meta.update(overlay)
    return meta


def apply_placeholder(manifest):
    return apply_overlay(manifest, 'placeholder')


def build(manifest, engine, shim, placeholder=False, variant='timerless'):
    """Return the CRE3 file bytes. All CRCs, H and n are computed here."""
    need(manifest.get('format') == '303-cre3-manifest/1', 'manifest format')
    h = manifest['header']
    minor = num(h['format_minor'], 0, 2, 'format minor')
    config = num(h.get('engine_config', 0), 0, 0x81, 'engine config')
    need(config in (0, 0x80, 0x81) and (config == 0 or minor >= 1), 'engine config +27: 0, 0x80 or 0x81, and not 0 needs format minor 1 or 2')
    need(config != 0x81 or num(h['engine_class'], 1, 255, 'class') == 1, 'engine config 0x81 is FM class 1 only')
    engine_words = check_engine(engine)
    need(len(shim) == 3 * SHIM_WORDS, 'shim image: 384 words')
    body = shim + engine
    n = len(body) // 3
    needs = num(h['host_needs'], 0, 0xFFFFFF, 'host needs')
    need((variant == 'meter') == bool(needs & METER_NEED), 'the meter shim and the METER host need must be selected together')
    controls = encode_controls(manifest)
    descriptors = encode_descriptors(manifest)
    meta = apply_overlay(manifest, placeholder)
    metadata = encode_metadata(meta)
    size = 64 + len(descriptors) + len(controls) + len(metadata)
    need(size <= MAX_HEADER and size % 4 == 0, 'header size')
    header = bytearray(struct.pack(
        '<4sHHIIII4B4I4B4I', b'CRE3', size, minor, n, zlib.crc32(body), num(h['platform_id'], 0, 0xFFFFFFFF, 'platform id'),
        num(h['queue_abi'], 0x300, 0x3FF, 'queue abi'), num(h['engine_class'], 1, 255, 'class'), len(descriptors) // 8,
        len(controls) // 8, config, num(h['engine_version'], 0, 0xFFFFFFFF, 'version'), num(h['capabilities'], 1, 0xFFFFFF, 'caps'),
        needs, num(h['wanted_sources'], 0, 0x3FFFFF, 'wanted sources'), num(h['lanes'], 1, 8, 'lanes'),
        num(h['k'], 4, 16, 'K'), num(h['sound_slots'], 0, 128, 'slots'), num(h['flags'], 0, 1, 'flags'),
        num(h['release_tail'], 0, 0xFFFFFFFF, 'release tail'), num(h['declared_cycles'], 0, 0xFFFFFFFF, 'cycles'),
        num(h['memory_claims'], 0, 0x3F, 'memory claims'), 0))
    header += descriptors + controls + metadata
    need(len(header) == size, 'header length bookkeeping')
    struct.pack_into('<I', header, 60, zlib.crc32(bytes(header)))
    out = bytes(header) + body
    need(len(out) == size + 3 * n, 'file length bookkeeping')
    return out


def digests(data):
    return {'bytes': len(data), 'crc32': f'{zlib.crc32(data):08x}', 'sha256': hashlib.sha256(data).hexdigest()}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--manifest', required=True)
    ap.add_argument('--engine', required=True, help='assembled engine words from P:0x2180, big-endian 24-bit')
    ap.add_argument('--shim-pin', required=True, help='directory with shim-pin.json and the *.u24be images')
    ap.add_argument('--variant', default='timerless', choices=('timerless', 'meter'))
    label = ap.add_mutually_exclusive_group()
    label.add_argument('--placeholder', action='store_true', help='label the file as a placeholder, not a release')
    label.add_argument('--candidate', action='store_true', help='label the file as a private candidate, not a release')
    label.add_argument('--release', action='store_true', help='the release overlay: base metadata plus the zero-commit build tag')
    ap.add_argument('--out', required=True)
    ap.add_argument('--report')
    args = ap.parse_args(argv)
    manifest = json.loads(Path(args.manifest).read_text())
    engine = Path(args.engine).read_bytes()
    overlay = 'candidate' if args.candidate else ('release' if args.release else ('placeholder' if args.placeholder else None))
    data = build(manifest, engine, load_shim(args.shim_pin, args.variant), overlay, args.variant)
    out = Path(args.out)
    tmp = out.with_name(out.name + '.part')
    tmp.write_bytes(data)
    tmp.replace(out)
    report = {'file': out.name, **digests(data), 'header_size': struct.unpack_from('<H', data, 4)[0],
              'body_words': struct.unpack_from('<I', data, 8)[0], 'engine_sha256': hashlib.sha256(engine).hexdigest(),
              'engine_words': len(engine) // 3, 'shim_variant': args.variant, 'placeholder': args.placeholder, 'overlay': overlay}
    if args.report:
        Path(args.report).write_text(json.dumps(report, indent=1, sort_keys=True) + '\n')
    print(json.dumps(report, sort_keys=True))
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except PackError as exc:
        print(f'cre3pack: refused: {exc}', file=sys.stderr)
        sys.exit(2)
