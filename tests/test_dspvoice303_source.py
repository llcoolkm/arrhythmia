# SPDX-License-Identifier: MIT
"""303 engine source: the listed files build the released web/engines/303.dse.

    python3 -I tests/test_dspvoice303_source.py -v [--assembler DSPASM] [--released FILE]

Always: the source manifest (file hashes), the import closure of the listed Python files and the licence notice.
With --assembler (the line assembler of tools/dspvoice/toolchain, SHA-256 pinned in build.py): a copy of only the
listed files assembles the engine; the body of the released file (the 384 shim words, then the engine words) and the
whole file are compared byte for byte. --released defaults to web/engines/303.dse; the check is skipped without it.
"""
import argparse
import ast
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
ENGINE = 'tools/dspvoice303'
# In the private tree the published source-manifest.json is source-manifest-public.json (tools/export_public.py).
MANIFEST = next(p for p in (ROOT / ENGINE / 'source-manifest-public.json', ROOT / ENGINE / 'source-manifest.json')
                if p.is_file())
OPTIONS = None

BUILD = r'''
import json, struct, sys, zlib, hashlib
from pathlib import Path
tree, assembler, released = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
sys.path[:0] = [str(tree / 'tools'), str(tree / 'tools/dspvoice303/packaging')]
from dspvoice303 import build
import cre3pack
data = released.read_bytes()
h = struct.unpack_from('<H', data, 4)[0]
shim = data[h:h + 1152]
engine = build.packed(build.build(assembler, 0, None)['words'])
# The release recipe of the 303: format minor 2 (every control record), the meter shim with the METER host need,
# declared cycles E = 65,626, the release overlay with a zero build commit.
manifest = json.loads((tree / 'tools/dspvoice303/packaging/manifest.json').read_text())
manifest['header']['format_minor'] = 2
manifest['metadata']['control_labels'] = {str(i): c['label'] for i, c in enumerate(manifest['controls'])}
manifest['header']['host_needs'] = '0x20'
manifest['header']['declared_cycles'] = 65626
manifest['release']['build']['commit'] = '0' * 40
rebuilt = cre3pack.build(manifest, engine, shim, 'release', 'meter')
print(json.dumps(dict(shim_sha256=hashlib.sha256(shim).hexdigest(), shim_crc32=f'{zlib.crc32(shim):08x}',
                      engine_match=data[h + 1152:] == engine, body_crc32=f'{zlib.crc32(shim + engine):08x}',
                      file_match=rebuilt == data)))
'''


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


class Source303Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = json.loads(MANIFEST.read_text())
        cls.temp = tempfile.TemporaryDirectory(prefix='dspvoice303-source-test-')
        cls.clean = Path(cls.temp.name)
        for name in cls.manifest['files']:
            (cls.clean / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / name, cls.clean / name)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_manifest_hashes(self):
        for name, digest in self.manifest['files'].items():
            self.assertEqual(sha(ROOT / name), digest, name)

    def test_import_closure(self):
        listed = {Path(name) for name in self.manifest['files']}
        packages = {parent for p in listed for parent in p.parents}
        allowed = set(sys.stdlib_module_names) | set(self.manifest.get('python_packages', ()))
        for name in listed:
            if name.suffix != '.py' or not name.parts[1].startswith('dspvoice'):
                continue
            bases = [name.parent, *map(Path, self.manifest['import_paths'])]

            def module_file(module):
                return any(b.joinpath(*module.split('.')).with_suffix('.py') in listed for b in bases)

            def package(module):
                return any(b.joinpath(*module.split('.')) in packages for b in bases)

            for node in ast.walk(ast.parse((ROOT / name).read_text(), filename=str(name))):
                if isinstance(node, ast.Import):
                    for alias in node.names:
                        if alias.name.split('.')[0] not in allowed:
                            self.assertTrue(module_file(alias.name) or package(alias.name),
                                            f'{name}: import {alias.name} is outside the listed files')
                elif isinstance(node, ast.ImportFrom) and node.level == 0 and node.module.split('.')[0] not in allowed:
                    if module_file(node.module):
                        continue
                    self.assertTrue(package(node.module), f'{name}: import {node.module} is outside the listed files')
                    for alias in node.names:
                        self.assertTrue(module_file(f'{node.module}.{alias.name}'),
                                        f'{name}: import {node.module}.{alias.name} is outside the listed files')

    def test_notice(self):
        notice = next(p for p in (ROOT / ENGINE / 'notice-public.md', ROOT / ENGINE / 'NOTICE.md')
                      if p.is_file() and 'Robin Schmidt' in p.read_text())
        text = notice.read_text()
        self.assertIn('Copyright (c) 2009 Robin Schmidt', text)
        self.assertIn('The above copyright notice and this permission notice shall be included', text)

    def test_build_reproduces_release(self):
        if not OPTIONS or not OPTIONS.assembler:
            self.skipTest('supply --assembler to build the engine')
        released = OPTIONS.released or ROOT / self.manifest['released']['file']
        if not released.is_file():
            self.skipTest(f'{released} is not present')
        want = self.manifest['released']
        self.assertEqual(sha(released), want['sha256'], 'the released file is not the one this source builds')
        out = subprocess.run([sys.executable, '-I', '-c', BUILD, str(self.clean), str(OPTIONS.assembler.resolve()),
                              str(released.resolve())], cwd=self.clean, capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        result = json.loads(out.stdout.splitlines()[-1])
        self.assertEqual(result['shim_sha256'], want['shim_sha256'])
        self.assertEqual(result['shim_crc32'], want['shim_crc32'])
        self.assertTrue(result['engine_match'], 'the engine words differ from the released body')
        self.assertEqual(result['body_crc32'], want['body_crc32'])
        self.assertTrue(result['file_match'], 'the rebuilt file differs from the released file')


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--assembler', type=Path)
    ap.add_argument('--released', type=Path)
    OPTIONS, rest = ap.parse_known_args()
    unittest.main(argv=[sys.argv[0], *rest])
