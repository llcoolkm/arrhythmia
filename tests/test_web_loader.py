"""Offline combined-loader contracts and Node/Chrome suites; no unit or MIDI device."""
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
NODE = shutil.which('node')
sys.path.insert(0,str(ROOT/'tools'))
import engine_catalogue



class LoaderContracts(unittest.TestCase):
    def test_published_engine_metadata(self):
        html = (ROOT / 'web/loader.html').read_text()
        catalogue=json.loads((ROOT/'web/engines/index.json').read_text())
        rows=engine_catalogue.validate_catalogue(catalogue)
        self.assertEqual([(r['file'],r['kind'],r['version']) for r in rows],
                         [('fm.dse',1,'3.0.1'),('formant.dse',6,'1.0.0'),('rings.dse',5,'1.2.1'),('303.dse',3,'1.0.0')])
        self.assertEqual([r['name'] for r in rows],['FM','Formant','Rings','303'])
        self.assertIn('Open303 by Robin Schmidt',rows[3]['author'])           # the origin stays credited where the engine is listed
        entry=rows[0]
        legacy=re.search(r'/\* published-engines: (.*?) \*/',html)
        if legacy:
            pinned=json.loads(legacy.group(1))[0]
            self.assertEqual((pinned['name'],pinned['size'],pinned['sha256'],pinned['version']),
                             (entry['file'],entry['size'],entry['sha256'],entry['version']))
        self.assertIn("catalogueBytes('engines/index.json'",html)
        self.assertIn("catalogueBytes('engines/'+entry.file",html)

    def test_compatibility_forward(self):
        html = (ROOT / 'web/modules.html').read_text()
        self.assertIn('url=loader.html', html)
        self.assertIn("location.replace('loader.html' + location.search + location.hash)", html)
        self.assertNotIn('requestMIDIAccess', html)

    @unittest.skipUnless(NODE, 'node not found')
    def test_loader_core(self):
        self.run_node('test_web_loader.mjs')

    @unittest.skipUnless(NODE, 'node not found')
    def test_module_plans(self):
        self.run_node('test_web_loader_modules.mjs')

    @unittest.skipUnless(NODE, 'node not found')
    def test_loader_browser(self):
        self.run_node('test_web_loader_browser.mjs')

    @unittest.skipUnless(NODE, 'node not found')
    def test_catalogue_runs_have_a_generation(self):
        self.run_node('test_web_loader_catalogue_race.mjs')

    @unittest.skipUnless(NODE, 'node not found')
    def test_card_rows(self):
        self.run_node('test_web_loader_card_only.mjs')

    @unittest.skipUnless(NODE, 'node not found')
    def test_shipped_fm_installs_in_chunks(self):
        """The listed fm.dse 3.0.1 (above the USB staging area) through the chunked writer model, at the build of its
        firmware gates (the chunked writer, format minor 2, FM shaped sounds); formant.dse is the USB-size file."""
        policy = json.loads((ROOT / 'tools/abi3_usb_policy.json').read_text())
        build = max(policy[k] for k in ('usb_chunked_min_app_build', 'format_minor_2_from_app_build', 'fm3_from_app_build'))
        self.run_node('test_web_loader_chunked.mjs', 'web/engines/formant.dse', 'web/engines/fm.dse', str(build))

    def run_node(self, script, *args):
        result = subprocess.run([NODE, str(ROOT / 'tests' / script), *(str(ROOT / a) if a.startswith('web/') else a for a in args)],
                                capture_output=True, text=True, timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
