"""Build the curated public export tree from this private repo (release plan D7, docs/release-plan.md §2.5).

    uv run python -I tools/export_public.py OUTDIR [--ref HEAD] [--deny-file export-deny.json]
                                           [--firmware-dir DIR] [--bootloader FILE] [--allow-email ADDR] [--dry-run]
                                           [--web-modules DIR] [--fm-engine FILE]
                                           [--engine NAME FILE SHA256 ...] [--module NAME FILE SHA256 ...]

Copies only allow-listed paths (ALLOW, every file by name, minus EXCLUDE) as committed at --ref (never the working tree),
each to its own path or the one PUBLISH_AS names (docs/user/README.md becomes the export's README.md), and only after
every file passes these checks; if any file fails, nothing is written and the findings are listed (exit 1):

* novation-bytes: a run of 16 or more bytes equal to bytes of a Novation image: every firmware/*.syx decoded with
  tools/syx.py, and build/bootloader-4799.bin if present. Checked on the raw file bytes and on long hex strings decoded
  (patch and release JSON carry bytes as hex). Runs made of at most two distinct byte values (zero or FF fill) are
  ignored, and so are, in the raw file bytes only: runs of printable ASCII (0x20..0x7E, tab, CR, LF) of at most
  TEXT_RUN bytes (quoted log and error strings), and runs inside a JPEG's Huffman tables (DHT segments, standard
  tables). A deny-file bytes_exceptions entry (path -> hex strings) passes a reviewed run found in that path, raw or
  as hex. The index holds the images' 8-byte windows at every 4th offset, so any longer run that holds an indexed
  window that is not one repeated byte is found; every hit is confirmed byte for byte.
* serial, serial-pattern, marker: the unit serial, serial-shaped strings and the firmware's serial placeholder, from
  the deny file. A marker may be excepted for a named path in the deny file (reviewed exceptions only).
* email: any e-mail address not in the deny file's allowed_emails or --allow-email.
* hostname: internal host and domain names from the deny file; private IPv4 addresses (10/8, 172.16/12, 192.168/16)
  except the strings the deny file's ip_exceptions lists for a path (reviewed: e.g. a manual section number).
* string: other private strings from the deny file (local paths).
* path: paths in DENY_PATHS (private even if the allow-list ever grows to include them).
* listing: a run of LISTING_LINES or more disassembly-like lines (a flash address 0x080xxxxx, 080xxxx:, 08 0x xx xx,
  or a DSP P:xxxx, followed by hex bytes/words or an ARM/DSP56300 mnemonic), fenced code blocks included. Up to
  LISTING_GAP other lines (labels, comments, blank lines) may sit between listing lines of one run. A long listing
  reproduces Novation's code in a form the byte scan cannot see; short excerpts pass.
* hexdump: HEXDUMP_BYTES or more bytes written as hex that the byte scan does not match (they may come from an image
  that is not indexed): consecutive dump lines (optional address, then 4 or more whitespace-separated hex tokens of
  2, 4, 6 or 8 digits), or one unbroken hex string. Dumps of RUN bytes or more are also byte-scanned (a dump spread
  over short lines escapes the single-line hex scan above); a match is reported as novation-bytes.
  The values of JSON "hex" keys are exempt from this rule only: they are crpatch payloads built from our own code
  (release/, web/, test fixtures) and are still byte-scanned.
* Provenance rules (D7, curation 0.2), on every text file: decompiler-name (decompiler auto-names of stock code:
  function, thunk, data, label, pointer, unknown and pointer-prefixed labels, and the IDA sub_/loc_/off_
  forms of a flash address, and standalone function/pointer identifier prefixes); agent-name (assistant
  and provider names); decompilation
  (the words decomp / decompile... and the reverse-engineering tool's name, which also covers its scripts directory);
  private-path (a PRIVATE_DOCS, PRIVATE_TESTS or EXCLUDE path, an excluded tool or patch source by path, a docs/
  or tests/ path not published, or the bare
  file name of a private doc or test that no published file shares); commit-hash (a 40-hex git object name, or a 7
  to 12 hex short hash with a digit and a letter next to commit, branch, rev, review, an assistant name or @). The private DSP
  branch name is a deny-file string. A deny-file provenance_exceptions entry (path -> literals) passes a reviewed
  finding (e.g. an upstream project's public commit pin). SELF_EXEMPT: this tool names the private paths and the
  reverse-engineering tool in its deny lists, and its test uses synthetic paths; both are exempt from private-path
  and decompilation only.

The deny file is private: it holds the serial and host names, so it is outside the allow-list and in DENY_PATHS. The
canonical copy is the export-deny.json COMMITTED at --ref (#13), never a working-tree file, so the reviewed exceptions
travel with the commit and no checkout or worktree can hold a diverging copy. --deny-file is still accepted, but only
if it is byte-identical to the committed one (refusal names the two SHA-256 prefixes, never the contents). Firmware images are looked up in this checkout, then in the main checkout of
the same repository (worktrees share no ignored files).

--web-modules DIR: the release's module files (the release assets, e.g. a release packet's release/) go to
web/modules/ of the export, for the combined loader page web/loader.html. Exactly the files the page lists (its PUBLISHED
array) are taken from DIR; each must be there, pass tools/build_module.py check and every check above, or nothing is
written. Without it, an export that holds web/loader.html has no web/modules/ (a note says so).
--fm-engine FILE adds only the own-source fm.dse bound by the loader page metadata. Its header,
version, complete file hash, size, CRC and byte provenance are checked before anything is exported.
It is the single-engine form: a catalogue (web/engines/index.json) with more than one engine refuses it.
--engine NAME FILE SHA256 (repeatable, exclusive with --fm-engine) places FILE as web/engines/NAME, the name the loader
fetches. FILE must have the given SHA-256; the exported catalogue must list exactly the NAMEs given, and each file
must pass the catalogue binding (size, SHA-256, kind, version) and the shared CRE3 checker, and every check above.
--module NAME FILE SHA256 (repeatable) places FILE as web/modules/NAME. NAME must be in the page's PUBLISHED list,
FILE must have the given SHA-256, and the page's MODULE_ASSETS row for NAME must carry the same SHA-256 and size.
With --web-modules, DIR/NAME (if present) must be byte-identical to FILE; without it, every PUBLISHED module must be
pinned this way. Any mismatch refuses the export and nothing is written.

OUTDIR must not exist or be empty, and must not lie inside this repository or any of its worktrees.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import syx  # noqa: E402
import build_module  # noqa: E402
import engine_file  # noqa: E402

WEB_PAGE = "web/loader.html"
WEB_MODULES = "web/modules"
WEB_ENGINE = "web/engines/fm.dse"
WEB_ENGINES = "web/engines"
WEB_CATALOGUE = "web/engines/index.json"
ENGINE_NAME = re.compile(r"[a-z0-9]{1,8}\.dse")
# Independently rebuilt own-source asset: the sole reviewed match is eleven zero
# words plus two own startup words. Bind the exception to this exact file/range.
FM_ASSET_SHA = "236b20874ed999c46a8575cd3336b6ac26df9770d11f9f9dfdd6f711cd0029ad"
FM_MATCH = (0x287F, 39, "a5016d4eeffa0aaa5addf573fbf558cc518609f3698203d36aca11274e369b5b")

# Published paths, every one by name (release plan §2.1; D7): a new file anywhere stays private until it is listed here
# (public-maps review, 2026-10-19: tools/, patches/src/, release/ and web/ too, not only docs/
# and tests/). patches/*.json stay out: their "expect" fields carry stock bytes. modules/paint.c is the built-in module
# compiled into both 0.1 images, published so that their ARM bytes can be rebuilt and audited; patches/dspmeter.lst is
# the DSP meter's own program listing, which tools/dspmeter.py builds arrhythmia-devkit's DSP layer from.
# modules/stars.c is the one published example module (master, 2026-10-19); the other examples stay private.
PUBLIC_DOCS = ("CONTRIBUTING-engines.md", "docs/README.md", "docs/user/README.md", "docs/user/quickstart.md", "docs/user/install.md",
               "docs/user/synth.md", "docs/user/engines.md", "docs/user/engines-dev.md", "docs/user/euclid.md", "changelog.md",
               "docs/user/scales.md", "docs/user/developers.md", "docs/user/midi-export.md", "docs/user/modules.md", "docs/user/principles.md", "docs/led-map.md", "docs/led-map.json",
               "docs/img/led-map-verify.jpg", "docs/img/arrhythmia-logo.png", "docs/input-map.json", "docs/user/img/synth-page.png",
               "docs/user/img/scales-note-view.png", "docs/user/img/synth-sample-view.png",
               "docs/user/img/synth-macros.png",
               "docs/user/img/synth-page-lights.png", "docs/user/img/synth-page-arp.png",
               "docs/user/img/module-picker.png",
               "docs/user/img/web-modules.png",
               "docs/user/img/module-paint.png",
               "docs/user/img/module-euclid.png", "docs/user/img/module-euclid-values.png",
               "docs/user/img/module-euclid-pages.png", "docs/user/img/module-euclid-record.png",
               "docs/user/img/module-life.png",
               "docs/user/img/module-rain.png",
               "docs/user/img/module-balls.png",
               "docs/user/img/module-pulse.png",
               "docs/user/img/module-stars.png",
               "docs/user/img/module-snake.png",
               "docs/user/img/module-lights.png",
               "docs/user/img/module-mole.png",
               "docs/user/img/module-pong.png")
# Developer reference (master, 2026-10-19): curated from the private notes under D7, one file by name.
PUBLIC_DEV_DOCS = ("docs/dev/README.md", "docs/dev/hardware.md", "docs/dev/flashing.md",
                   "docs/dev/backup-and-recovery.md", "docs/dev/devkit-sysex.md", "docs/dev/modules-reference.md",
                   "docs/dev/dsp-meter-and-budget.md", "docs/dev/maps.md", "docs/dev/audio-capture.md",
                   "docs/dev/rhythm-vs-tracks.md", "docs/dev/design/project-extension-block.md",
                   "docs/dev/design/plock-fix.md", "docs/dev/design/scales.md",
                   "docs/dev/design/o1-fault-handling.md", "docs/dev/loader-scan.md")
PUBLIC_TESTS = ("tests/fixtures/two-builds.json", "tests/test_web_installer.py", "tests/test_web_installer.mjs",
                "tests/test_patch_transport.py", "tests/test_export_public.py", "tests/test_build_module.py",
                "tests/test_sequence_warning.py", "tests/test_cre3_host_policy.py", "tests/test_engine_ui_authoring.py", "tests/test_engine_catalogue.py",
                "tests/test_capture.py", "tests/test_flash_mock.py", "tests/test_norbackup.py",
                "tests/test_module_readback.py", "tests/test_web_modules.py", "tests/test_web_modules.mjs",
                "tests/test_lowercase_host.py", "tests/test_engine_semver.py", "tests/test_engine_export.py",
                "tests/test_web_loader.py", "tests/test_web_loader.mjs", "tests/test_web_loader_browser.mjs", "tests/test_web_loader_modules.mjs",
                "tests/test_web_loader_card_only.mjs", "tests/test_web_loader_catalogue_race.mjs", "tests/test_web_loader_chunked.mjs",
                "tests/fixtures/fm3-small.dse",
                "tests/test_midiexport.py", "tests/test_web_export.py", "tests/test_web_export.mjs", "tests/test_unitread.py")
PUBLIC_DSP_SEQUENCE_TOOLS = ("tools/dsp/abi3/seqcheck.py", "tools/dsp/abi3/sequence_warning.py")
# DSP emulator harness, patches and runners (GPL-3.0 directory): the owner ordered the emulator harness published on
# 2026-11-13, superseding the 2026-10-19 keep-private decision for these files only; the rest of tools/dsp/ stays
# excluded and denied.
PUBLIC_DSP_EMULATOR = ("tools/dsp/emulator/LICENSE", "tools/dsp/emulator/README.md",
                       "tools/dsp/emulator/access-hook.patch", "tools/dsp/emulator/peripherals-open.patch",
                       "tools/dsp/emulator/harness.cpp", "tools/dsp/emulator/CMakeLists.txt",
                       "tools/dsp/emulator/runners/abi3.py", "tools/dsp/emulator/runners/rig.py",
                       "tools/dsp/emulator/runners/measure.py")
PUBLIC_TOOLS = PUBLIC_DSP_SEQUENCE_TOOLS + PUBLIC_DSP_EMULATOR + ("tools/engine_catalogue.py", "tools/engine_kind_registry.json", "tools/cre3_check.py", "tools/abi3_usb_policy.json", "tools/build_lightshow.py", "tools/build_module.py", "tools/capture.py", "tools/capture_align.py",
                "tools/crpatch.py", "tools/crbc.py", "tools/engine_file.py", "tools/rel030_release.py", "tools/dspload.py", "tools/dspmeter.py", "tools/dspmeter/CMakeLists.txt",
                "tools/dspmeter/dspasm.cpp", "tools/dspmeter/NOTICE.md", "tools/export_public.py", "tools/farblob.py", "tools/flash.py", "tools/inputlog.py",
                "tools/ledmap.py", "tools/ledscan.py", "tools/levelmeter.py", "tools/levelview.py", "tools/module.py",
                "tools/norbackup.py", "tools/patch.py", "tools/syx.py", "tools/voicestack.py", "tools/wavio.py",
                "tools/crsong.py", "tools/midiexport.py", "tools/smf.py", "tools/unitread.py")
PUBLIC_SRC = ("patches/src/arp.c", "patches/src/arp.h", "patches/src/pwrite.c",
              "patches/src/carddsp.c", "patches/src/enginepack.c", "patches/src/enginepack.h", "patches/src/enginelist.c", "patches/src/crbc.h",
              "patches/src/cardwrite.c", "patches/src/a1_cmd.c", "patches/src/devkit_a2.c", "patches/src/devkit_abi3.c", "patches/src/devkit_o1.c",
              "patches/src/devkit_plock.c", "patches/src/devkit_tm.c", "patches/src/notetap.c", "patches/src/o1wait.c",
              "patches/src/arrhythmia.c", "patches/src/ad_life.h", "patches/src/ad_life207.h", "patches/src/plockfix.c", "patches/src/scales.c",
              "patches/src/synth_settings.h", "patches/src/synthpage.c", "patches/src/trackmodes.c",
              # Own CRE3 implementation and the production Main/Far include closure.
              'patches/src/core01lz.h',
              'patches/src/core0lz.h',
              'patches/src/crbc3.h',
              'patches/src/cre3.h',
              'patches/src/cre3controls.h',
              'patches/src/cre3firmware.h',
              'patches/src/cre3health.h',
              'patches/src/cre3loader.h',
              'patches/src/cre3policy.h',
              'patches/src/cre3producer.h',
              'patches/src/cre3scan.h',
              'patches/src/cre3scan_far.h',
              'patches/src/cre3scan_file.h',
              'patches/src/cre3settings.h',
              'patches/src/cre3state.h',
              'patches/src/engctl.c',
              'patches/src/engctl.h',
              'patches/src/engctl_lifecycle.c',
              'patches/src/engctl_lifecycle.h',
              'patches/src/engctl_ui.c',
              'patches/src/engctl_ui.h',
              'patches/src/enginequery.h',
              # FM 3.0.x sound page (arrhythmia.c includes fm3.c; core0feed.h and fm3core.h include fm3state.h).
              'patches/src/fm3.c',
              'patches/src/fm3core.h',
              'patches/src/fm3state.h',
              # 0.2 ARM sources compiled by arrhythmia-firmware-arm-fm.
              "patches/src/core0feed.c", "patches/src/core0feed.h", "patches/src/fm_patch.h", "patches/src/tune_pitch.h",
              "patches/dspmeter.lst", "modules/paint.c", "modules/stars.c", "modules/module_common.h",
              "modules/snake.c", "modules/life.c", "modules/balls.c", "modules/euclid.c", "modules/rain.c",
              "modules/mole.c", "modules/lights.c", "modules/pulse.c", "modules/pong.c")
# DSP voice source of arrhythmia-firmware 0.1.1 (build 7261): our assembly, generators, adapter, builder, the line
# assembler frontend and its licence notices, and the test; exactly the files that tools/dspvoice/source-manifest.json
# names, plus the manifest itself.
PUBLIC_DSPVOICE = ("tools/dspvoice/source-manifest.json", "tools/dspvoice/LICENSE", "tools/dspvoice/README.md",
                   "tools/dspvoice/adapter.py", "tools/dspvoice/assemble.py", "tools/dspvoice/build.py",
                   "tools/dspvoice/decoder.asm", "tools/dspvoice/guard.asm", "tools/dspvoice/voice.asm",
                   "tools/dspvoice/parameters.py", "tools/dspvoice/tables.py", "tools/dspvoice/symbols.json",
                   "tools/dspvoice/toolchain/CMakeLists.txt", "tools/dspvoice/toolchain/NOTICES.md",
                   "tools/dspvoice/toolchain/README.md", "tools/dspvoice/toolchain/UPSTREAM.md",
                   "tools/dspvoice/toolchain/dspasm.cpp", "tests/test_dspvoice_source.py")
# VERSION 206 own DSP source, exact files plus its source test and manifest.
PUBLIC_DSPVOICE206 = ('tests/test_dspvoice206_source.py',
                    'tools/dspvoice206/NOTICE.md',
                    'tools/dspvoice206/README.md',
                    'tools/dspvoice206/assembler.py',
                    'tools/dspvoice206/build.py',
                    'tools/dspvoice206/instrument.asm',
                    'tools/dspvoice206/startup.asm',
                    'tools/dspvoice206/suppression.asm',
                    'tools/dspvoice206/tables.py',
                    'tools/dspvoice206/source-manifest.json')
# VERSION 207 own DSP source; dependencies already listed above stay unchanged.
PUBLIC_DSPVOICE207 = ('tests/test_dspvoice207_source.py',
                    'tools/dspvoice207/NOTICE.md',
                    'tools/dspvoice207/README.md',
                    'tools/dspvoice207/build.py',
                    'tools/dspvoice207/instrument.asm',
                    'tools/dspvoice207/tables.py',
                    'tools/dspvoice207/source-manifest.json')
PUBLIC_DSPVOICE207RC = ('tests/test_dspvoice207rc_source.py', 'tools/dspvoice207rc/README.md', 'tools/dspvoice207rc/NOTICE.md', 'tools/dspvoice207rc/build.py', 'tools/dspvoice207rc/instrument.asm', 'tools/dspvoice207rc/source-manifest.json')
PUBLIC_DSPVOICE207REL = ('tests/test_dspvoice207rel_source.py', 'tools/dspvoice207rel/README.md', 'tools/dspvoice207rel/NOTICE.md', 'tools/dspvoice207rel/build.py', 'tools/dspvoice207rel/instrument.asm', 'tools/dspvoice207rel/source-manifest.json')
PUBLIC_DSPVOICE207M4 = ('tests/test_dspvoice207m4_source.py', 'tools/dspvoice207m4/README.md', 'tools/dspvoice207m4/NOTICE.md', 'tools/dspvoice207m4/build.py', 'tools/dspvoice207m4/instrument.asm', 'tools/dspvoice207m4/source-manifest.json', 'tools/dspvoice207m4/release.py', 'tools/dspvoice207m4/release-manifest.json', 'tools/dspvoice207m4/RELEASE.md', 'tests/test_dspvoice207m4_release.py')
PUBLIC_DSPVOICE207LIVE = ("tools/dspvoice207live/build.py", "tools/dspvoice207live/instrument.asm",
                         "tools/dspvoice207live/live.asm", "tools/dspvoice207live/README.md",
                         "tools/dspvoice207live/NOTICE.md", "tools/dspvoice207live/source-manifest.json",
                         "tests/test_dspvoice207live_source.py")
# DSP source of the four released engines (issue 269): per engine the files that build the released body (assembly,
# table generators, label assembler, build script), the packaging files where they rebuild the whole released file
# (Rings, 303), a README, the licence notice, a source manifest and the source test. The shim words are taken from the
# released file; the shim source stays private with tools/dsp/. The FM packaging manifest and release maker stay
# private (candidate history); FM cre3pack.py and usbfit.py are published because the Rings build imports them.
# tools/dspvoice300formant100/ holds the Formant 1.0.0 assembly and tables as released (tools/dspvoice300formant/ has
# moved on). The guarded wrapper is the assembler path of all four.
PUBLIC_ENGINE_SHARED = ("tools/dspvoice/assemble_guarded.py",)
PUBLIC_ENGINE_FM = ("tools/dspvoice300fm/engine.asm", "tools/dspvoice300fm/build.py", "tools/dspvoice300fm/assembler.py",
                    "tools/dspvoice300fm/tables.py", "tools/dspvoice300fm/record.py", "tools/dspvoice300fm/store.py",
                    "tools/dspvoice300fm/sounds.py", "tools/dspvoice300fm/release_bank.py",
                    "tools/dspvoice300fm/packaging/cre3pack.py", "tools/dspvoice300fm/packaging/usbfit.py",
                    "tools/dspvoice300fm/readme-public.md", "tools/dspvoice300fm/notice-public.md",
                    "tools/dspvoice300fm/source-manifest-public.json", "tests/test_dspvoice300fm_source.py")
PUBLIC_ENGINE_FORMANT = ("tools/dspvoice300formant100/engine.asm", "tools/dspvoice300formant100/build.py",
                         "tools/dspvoice300formant100/assembler.py", "tools/dspvoice300formant100/tables.py",
                         "tools/dspvoice300formant100/README.md", "tools/dspvoice300formant100/NOTICE.md",
                         "tools/dspvoice300formant100/source-manifest.json", "tests/test_dspvoice300formant100_source.py")
PUBLIC_ENGINE_RINGS = ("tools/dspvoice300rings/engine.asm", "tools/dspvoice300rings/build.py",
                       "tools/dspvoice300rings/assembler.py", "tools/dspvoice300rings/tables.py",
                       "tools/dspvoice300rings/layout.py", "tools/dspvoice300rings/packaging/manifest.json",
                       "tools/dspvoice300rings/README.md", "tools/dspvoice300rings/notice-public.md",
                       "tools/dspvoice300rings/source-manifest.json", "tests/test_dspvoice300rings_source.py")
PUBLIC_ENGINE_303 = ("tools/dspvoice303/engine.asm", "tools/dspvoice303/build.py", "tools/dspvoice303/assembler.py",
                     "tools/dspvoice303/tables.py", "tools/dspvoice303/packaging/cre3pack.py",
                     "tools/dspvoice303/packaging/manifest.json", "tools/dspvoice303/readme-public.md",
                     "tools/dspvoice303/notice-public.md", "tools/dspvoice303/source-manifest-public.json",
                     "tests/test_dspvoice303_source.py")
PUBLIC_ENGINE_SOURCE = PUBLIC_ENGINE_SHARED + PUBLIC_ENGINE_FM + PUBLIC_ENGINE_FORMANT + PUBLIC_ENGINE_RINGS + PUBLIC_ENGINE_303
PUBLIC_REL030_REBUILD = ("tools/rel030release/README.md", "tools/rel030release/source-manifest.json",
                        "tools/rel030release/test_release.py", "tools/rel030release/update_manifest.py")
PUBLIC_RELEASE = ("release/devkit-tm-6013.json", "release/v0.1.0.json", "release/v0.1.1.json", "release/v0.2.0.json", "release/v0.2.1.json", "release/v0.2.2.json", "release/v0.3.0.json", "release/v0.3.1.json", "release/v0.3.2.json", "release/v0.3.3.json", "web/index.html", "web/modules.html", "web/bank.html", "web/loader.html", "web/module-assets.json", "web/engines/index.json", ".github/workflows/community-engine-check.yml", ".github/CODEOWNERS", "web/export.html")
ALLOW = (("LICENSE", "RELEASE-NOTES-0.1.0.md", "RELEASE-NOTES-0.1.1.md", "RELEASE-NOTES-0.2.0.md", "RELEASE-NOTES-0.2.1.md",
          "RELEASE-NOTES-0.2.2.md", "RELEASE-NOTES-0.3.0.md", "RELEASE-NOTES-0.3.1.md", "RELEASE-NOTES-0.3.2.md",
          "RELEASE-NOTES-0.3.3.md") + PUBLIC_TOOLS + PUBLIC_SRC + PUBLIC_RELEASE
         + PUBLIC_DOCS + PUBLIC_DEV_DOCS + PUBLIC_TESTS + PUBLIC_DSPVOICE + PUBLIC_DSPVOICE206 + PUBLIC_DSPVOICE207 + PUBLIC_DSPVOICE207RC
         + PUBLIC_DSPVOICE207REL + PUBLIC_DSPVOICE207M4 + PUBLIC_DSPVOICE207LIVE + PUBLIC_REL030_REBUILD
         + PUBLIC_ENGINE_SOURCE)
# Allow-listed files published under another name (source path -> published path). The public README is
# docs/user/README.md, published at the export root; this repo's own root README.md is private (DENY_PATHS).
# An engine source directory whose README, NOTICE or source manifest is a private working document publishes a curated
# file under that name instead (issue 269).
PUBLISH_AS = {"docs/user/README.md": "README.md",
              "tools/dspvoice300fm/readme-public.md": "tools/dspvoice300fm/README.md",
              "tools/dspvoice300fm/notice-public.md": "tools/dspvoice300fm/NOTICE.md",
              "tools/dspvoice300fm/source-manifest-public.json": "tools/dspvoice300fm/source-manifest.json",
              "tools/dspvoice300rings/notice-public.md": "tools/dspvoice300rings/NOTICE.md",
              "tools/dspvoice303/readme-public.md": "tools/dspvoice303/README.md",
              "tools/dspvoice303/notice-public.md": "tools/dspvoice303/NOTICE.md",
              "tools/dspvoice303/source-manifest-public.json": "tools/dspvoice303/source-manifest.json"}
OPT_IN = ("docs/", "tests/", "tools/", "patches/", "release/", "web/", "modules/")   # opt-in by named file only
# Left out without a finding (they were once inside allow-listed directories; listing one by name refuses). Every EXCLUDE entry should also be in DENY_PATHS,
# so that dropping it from EXCLUDE refuses the export instead of publishing it. Public-maps review (2026-10-19):
# tooling that extracts, reads or runs stock code (DSP extraction and emulator harness, stock DSP readers, the
# Unicorn harness, the flash reader), and patch sources superseded by patches/src/arrhythmia.c.
EXCLUDE = ("docs/nor-backup.md", "docs/co" "dex-brief.md", "docs/release-plan.md", "docs/user-wishlist.md",
           "docs/export-audit.md",
           "tools/dsp/", "tools/dspmeter/meter_probe.cpp", "tools/dspmeter/scenes.py", "tools/dsp_extract.py",
           "tools/dsp_host_init.py", "tools/dsp_sample_params.py", "tools/dspcensus.py", "tools/dsppeek.py",
           "tools/dspxy.py", "tools/fxsweep.py", "tools/emu.py", "tools/dumpflash.py",
           "patches/src/devkit.c", "patches/src/devkit_dsp.c", "patches/src/devkit_input.c",
           "patches/src/devkit_mode.c", "patches/src/devkit_play.c", "patches/src/devkit_load.c",
           "patches/src/devkit_clock.c", "patches/src/lightshow.c", "patches/src/heapdiag.c",
           "patches/src/flashdump.c",
           # Local build variants and support tools stay outside the export.
           "patches/src/noplay.c", "tools/core0_bench_profile.py", "tools/core0_benchstack.py",
           "tools/core0_telem.py", "tools/core0_meter_read.py", "tools/rc_build.py")
# Never exported: an allow-listed path that is not excluded but matches DENY_PATHS refuses the whole export.
# docs/nor-backup.md holds the unit serial; the other four EXCLUDE docs are internal process documents (master,
# 2026-10-19). PRIVATE_DOCS / PRIVATE_TESTS: notes and tests built on maps of the stock firmware (decompilation,
# emulation of stock code); listed so that a later opt-in refuses instead of publishing (public-maps review).
PRIVATE_DOCS = ("docs/a1-notetap.md", "docs/a1-trace-t60-2s.txt", "docs/a1-trace.txt", "docs/arm-map.md",
                "docs/bootloader.md", "docs/capture.md", "docs/device-probe.md", "docs/diagrams/",
                "docs/dsp-budget.md", "docs/dsp-emulator.md", "docs/dsp-host-writes.md", "docs/dsp-hw-comparison.md",
                "docs/dsp-map.md", "docs/dsp-meter.md", "docs/dsp-peek.md", "docs/dsp-timing-audit.md",
                "docs/dsp-timing.md", "docs/fx-map.md", "docs/input-map.md", "docs/knob-map.md", "docs/memory.md",
                "docs/module-abi3.md", "docs/module-clock.md", "docs/note-path.md", "docs/o1-bounded-waits.md",
                "docs/pattern-map.md", "docs/phase1.md", "docs/phase4-prep.md", "docs/plock-fix.md",
                "docs/recovery.md", "docs/rhythm-vs-tracks.md", "docs/scales.md", "docs/sd-modules.md",
                "docs/synth-page.md", "docs/track-modes-t1.md", "docs/track-modes.md",
                "docs/tracks-generative-feasibility.md", "docs/tracks-on-rhythm.md", "docs/tracks-resources.md",
                "docs/v01-integration.md", "docs/voice-stream.md",
                "docs/dsp-source-bundle-handoff.md", "docs/core0-bench-plan.md", "docs/core0-bench-7287.md", "docs/core0-bench-7289.md",
                "docs/core0-arm-proto.md",
                "docs/core0-arm-feed.md", "docs/core0-fmpatch-arm.md",
                "docs/core0-fmpatch-replay-206.md", "docs/core0-bench-7303.md", "docs/core0-bench-7303-result.md",
                "docs/core0-fm-bankview.md", "docs/core0-bankview-arm.md",
                "docs/core0-timing-bench-206.md", "docs/core0-meter-read.md",
                "docs/core0-public-0.2-candidate.md", "docs/core0-public-0.2-curation.md", "docs/curation-0.2/")
PRIVATE_TESTS = ("tests/test_core0_telem.py", "tests/test_a1_notetap.py", "tests/test_a2_page.py", "tests/test_a2_regressions.py",
                 "tests/test_cmd08_meter.py", "tests/test_cmd7d.py", "tests/test_devkit.py", "tests/test_devkit_clock.py",
                 "tests/test_devkit_dsp.py", "tests/test_devkit_input.py", "tests/test_devkit_load.py",
                 "tests/test_devkit_mode.py", "tests/test_devkit_play.py", "tests/test_dsp_extract.py",
                 "tests/test_dsp_host_init.py", "tests/test_dsp_sample_params.py", "tests/test_dspmeter.py",
                 "tests/test_dsppeek.py", "tests/test_dumpflash_mock.py", "tests/test_emu_io.py",
                 "tests/test_flashdump.py", "tests/test_heapdiag.py", "tests/test_hello_stream.py",
                 "tests/test_knob_map.py", "tests/test_lightshow.py", "tests/test_module_abi3.py",
                 "tests/test_o1_bounded_waits.py", "tests/test_pattern_map.py", "tests/test_plock_fix.py",
                 "tests/test_scales.py", "tests/test_track_gate.py", "tests/test_track_modes.py",
                 "tests/test_trackmodes_t1.py", "tests/test_update_crc.py", "tests/test_version_reply.py",
                 "tests/test_voicestack.py", "tests/test_core0_bench.py", "tests/test_core0_joined.py",
                 "tests/test_core0_feed.py", "tests/test_core0_only.py", "tests/test_core0_fmpatch.py",
                 "tests/test_core0_joined206.py", "tests/test_core0_bench7303.py", "tests/test_core0_bankview.py",
                 "tests/test_core0_meter_read.py", "tests/test_core0_public02.py", "tests/test_core0_join207.py",
                 "tests/test_core0_rc02.py", "tests/test_core0_rc02m7.py",
                 "tests/test_core0_fb02diag.py", "tests/test_core0_rel02.py", "tests/test_card_write.py",
                 "tests/test_rc_images.py", "tests/test_rc_profile.py")
# 0.2 release preparation (PRIVATE): the checklist, the release JSON draft with placeholders (the published
# release/v0.2.0.json is generated by tools/crpatch.py at release) and the spec note rewriter.
PRIVATE_DOCS += ("docs/release-0.2-checklist.md",)
EXCLUDE += ("release/v0.2.0.draft.json", "tools/release_spec.py")
DENY_PATHS = EXCLUDE + PRIVATE_DOCS + PRIVATE_TESTS + ("README.md", "ghidra_scripts/", "export-deny.json", "firmware/",
                                                       "build/")
SKIP_PARTS = ("__pycache__",)

RUN = 16                    # shortest Novation byte run that is refused
WIN = 8                     # index window
STRIDE = 4                  # index step; RUN >= WIN + STRIDE - 1 puts an indexed window inside every run
MAXREFS = 256               # occurrences kept per window (identical code across firmware versions)
BOOTLOADER = "build/bootloader-4799.bin"

EMAIL = re.compile(rb"[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}")
IPV4 = re.compile(rb"(?<![\d.])(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})(?![\d.])")
HEXRUN = re.compile(rb"(?:[0-9A-Fa-f]{2}[ ]?){%d,}" % RUN)

LISTING_LINES = 24          # refuse a run of this many disassembly-like lines (or more)
LISTING_GAP = 2             # other lines tolerated between two listing lines of one run
HEXDUMP_BYTES = 64          # refuse this many unmatched hex-written bytes (or more)
TEXT_RUN = 64               # a matched run of printable ASCII up to this long is a quoted string and passes

_ARM = (rb"ldr|ldrb|ldrh|ldrsb|ldrsh|ldrd|ldm|ldmia|ldmdb|ldrex|str|strb|strh|strd|stm|stmia|stmdb|strex|mov|movs|"
        rb"movw|movt|mvn|mvns|add|adds|addw|adc|adcs|sub|subs|subw|sbc|sbcs|rsb|rsbs|mul|muls|mla|mls|umull|smull|"
        rb"umlal|smlal|sdiv|udiv|and|ands|orr|orrs|orn|eor|eors|bic|bics|lsl|lsls|lsr|lsrs|asr|asrs|ror|rors|cmp|cmn|"
        rb"tst|teq|b|bl|blx|bx|cbz|cbnz|it|itt|ite|ittt|itte|itet|itee|ittee|push|pop|nop|svc|bkpt|uxtb|uxth|sxtb|"
        rb"sxth|ubfx|sbfx|bfi|bfc|clz|rev|rev16|tbb|tbh|adr|dmb|dsb|isb|cpsid|cpsie|mrs|msr|wfi|wfe|vldr|vstr|vmov|"
        rb"vadd|vsub|vmul|vdiv|vmla|vcvt|vcmp|vcmpe|vmrs|vpush|vpop|vneg|vabs|vsqrt|vldm|vstm")
_DSP = (rb"move|movec|movem|movep|jmp|jsr|bra|bsr|rts|rti|do|dor|enddo|rep|mpy|mpyr|mac|macr|clr|tfr|asl|not|neg|"
        rb"abs|cmpm|bset|bclr|bchg|btst|jset|jclr|jsset|jsclr|brset|brclr|andi|ori|lua|lra|norm|rnd|max|maxm|"
        rb"extract|extractu|insert|merge|dec|inc|debug|wait|stop|illegal|trap|vsl|div|or")
_CC = rb"(?:cc|cs|ec|eq|es|ge|gt|lc|le|ls|lt|mi|ne|nr|pl|nn|hs|lo|hi|vs|vc|al)"
LISTING = re.compile(
    rb"^[ \t>*|`#/;-]*"
    rb"(?:(?:0x)?0?80[0-9A-Fa-f]{5}|08 0[0-9A-Fa-f] [0-9A-Fa-f]{2} [0-9A-Fa-f]{2}|[Pp]:\$?(?:0x)?[0-9A-Fa-f]{1,6})"
    rb":?[ \t]+"
    rb"(?:(?:[0-9A-Fa-f]{2}){1,4}(?:[ \t]|$)|(?:" + _ARM + rb"|" + _DSP + rb"|[bj]s?" + _CC + rb"|b" + _CC + rb")"
    rb"(?:\.[wn])?(?:[ \t]|$))", re.I)
DUMPADDR = re.compile(rb"^[ \t>*|`#/;-]*(?:(?:0x)?[0-9A-Fa-f]{4,8}:?|[PXYLpxyl]:\$?(?:0x)?[0-9A-Fa-f]{1,6}:?)[ \t]+")
HEXTOK = re.compile(rb"^(?:[0-9A-Fa-f]{2}){1,4}$")
# Provenance (D7). The tool's name is assembled so that the pattern itself is plain text.
_RE_TOOL = b"ghi" + b"dra"
_HASH_AGENT = b"co" + b"dex"
_AGENT_TERMS = (_HASH_AGENT, b"clau" + b"de", b"chat" + b"gpt", b"open" + b"ai", b"gem" + b"ini", b"anthro" + b"pic")
AGENT_NAME = re.compile(rb"(?<![A-Za-z0-9])(?:" + b"|".join(_AGENT_TERMS) + rb")(?![A-Za-z0-9])", re.I)
DECOMP_NAME = re.compile(rb"(?<![A-Za-z0-9_])(?:(?:thunk|PTR)_)*(?:FUN|DAT|LAB|PTR|UNK)_[0-9A-Fa-f]{6,8}(?![0-9A-Za-z])"
                         rb"|(?<![A-Za-z0-9_])(?:sub|loc|off|unk)_0?80[0-9A-Fa-f]{5}(?![0-9A-Za-z])"
                         rb"|(?<![A-Za-z0-9_])(?:thunk_)?(?:FUN|PTR)_[A-Za-z0-9_]+")
DECOMP_CITE = re.compile(rb"(?i)(?<![a-z])decomp(?:il\w*)?(?![a-z])|" + _RE_TOOL)
GIT_OBJECT = re.compile(rb"(?<![0-9A-Fa-f])[0-9a-f]{40}(?![0-9A-Fa-f])")
SHORT_HASH = re.compile(rb"(?<![0-9A-Za-z_])(?=[0-9a-f]*[0-9])(?=[0-9a-f]*[a-f])[0-9a-f]{7,12}(?![0-9A-Za-z_])")
HASH_BEFORE = re.compile(rb"(?i)(?<![a-z])(?:commits?|branch(?:es)?|rev|reviews?|" + _HASH_AGENT + rb"(?:'s)?)(?![a-z])|@")
HASH_AFTER = re.compile(rb"(?i)^[^\n]{0,48}?(?<![a-z])(?:commits?|branch(?:es)?|reviews?|" + _HASH_AGENT + rb")(?![a-z])")
HASH_CHAIN = re.compile(rb"^[ \t]*[/,][ \t]*$")
HASH_WINDOW = 64            # bytes before a short hash searched for its context word (the same comment, in practice)
REPO_PATH = re.compile(rb"(?<![A-Za-z0-9_./-])(?:docs|tests)/[A-Za-z0-9_./-]*[A-Za-z0-9_]")
SELF_EXEMPT = {"tools/export_public.py": ("private-path", "decompilation"),
               "tests/test_export_public.py": ("private-path", "decompilation")}   # synthetic fixture paths
HEXSTR = re.compile(rb"(?<![0-9A-Fa-f])[0-9A-Fa-f]{%d,}(?![0-9A-Fa-f])" % (2 * HEXDUMP_BYTES))
JSONHEX = re.compile(rb'"hex"[ \t]*:[ \t]*"$')


class Refused(Exception):
    pass


def git(repo, *args, data=False):
    r = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, check=True)
    return r.stdout if data else r.stdout.decode()


def opt_in_violations(allow):
    """Entries of allow that publish a whole directory (every path is opt-in by named file)."""
    return [a for a in allow if a.endswith("/")]


assert not opt_in_violations(ALLOW), opt_in_violations(ALLOW)


def excluded(path, rules):
    for rule in rules:
        if rule == "tools/dsp/" and (path in PUBLIC_DSP_SEQUENCE_TOOLS or path in PUBLIC_DSP_EMULATOR):
            continue
        if path == rule or (rule.endswith("/") and path.startswith(rule)):
            return True
    return False


def allowed(path, allow=ALLOW, exclude=EXCLUDE):
    if any(part in SKIP_PARTS for part in path.split("/")):
        return False
    if excluded(path, exclude):
        return False
    return any(path == a or (a.endswith("/") and path.startswith(a)) for a in allow)


def published(path, publish_as=None):
    """The path a source file is written to in the export."""
    return (PUBLISH_AS if publish_as is None else publish_as).get(path, path)


def denied(path):
    return excluded(path, DENY_PATHS)


# ---- Novation byte index -------------------------------------------------------------------------------------------

class ImageIndex:
    def __init__(self, images):
        self.images = [bytes(i) for i in images]
        self.index = {}
        for n, img in enumerate(self.images):
            for off in range(0, len(img) - WIN + 1, STRIDE):
                w = img[off:off + WIN]
                if w.count(w[0]) == WIN:
                    continue
                key = int.from_bytes(w, "little")
                ref = n << 32 | off
                old = self.index.get(key)
                if old is None:
                    self.index[key] = ref
                elif isinstance(old, list):
                    if len(old) < MAXREFS:
                        old.append(ref)
                else:
                    self.index[key] = [old, ref]

    def find(self, data, skip=None):
        """First (offset, length, image number) of a run >= RUN shared with an image and not trivial, or None.
        Runs for which skip(start, length) is true are passed over."""
        n = len(data)
        i = 0
        while i + WIN <= n:
            refs = self.index.get(int.from_bytes(data[i:i + WIN], "little"))
            if refs is not None:
                for ref in refs if isinstance(refs, list) else (refs,):
                    img = self.images[ref >> 32]
                    off = ref & 0xFFFFFFFF
                    if img[off:off + WIN] != data[i:i + WIN]:
                        continue
                    b = 0
                    while i - b > 0 and off - b > 0 and data[i - b - 1] == img[off - b - 1]:
                        b += 1
                    f = WIN
                    while i + f < n and off + f < len(img) and data[i + f] == img[off + f]:
                        f += 1
                    start, length = i - b, b + f
                    if length >= RUN and len(set(data[start:start + length])) > 2:
                        if skip is None or not skip(start, length):
                            return start, length, ref >> 32
            i += 1
        return None


def load_images(firmware_dirs, bootloader_paths, log):
    images, names = [], []
    for d in firmware_dirs:
        files = sorted(Path(d).glob("*.syx")) if Path(d).is_dir() else []
        if files:
            for f in files:
                try:
                    images.append(syx.parse(f.read_bytes())["image"])
                except ValueError as e:
                    raise Refused(f"cannot decode {f}: {e}; the byte scan would be incomplete")
                names.append(str(f))
            break
    if not images:
        raise Refused(f"no firmware/*.syx found in {', '.join(map(str, firmware_dirs))}; pass --firmware-dir")
    for b in bootloader_paths:
        if Path(b).is_file():
            images.append(Path(b).read_bytes())
            names.append(str(b))
            break
    else:
        log(f"note: no {BOOTLOADER} found; bootloader bytes not scanned")
    for nm in names:
        log(f"scanning against {nm}")
    return images, names


# ---- text rules ----------------------------------------------------------------------------------------------------

DENY_FILE = "export-deny.json"


def committed_deny(repo, ref, label=None):
    """The canonical deny file: the one committed at REF (#13). Returns its bytes; never printed. LABEL names the ref
    in messages (export() passes the requested ref while reading the resolved commit)."""
    try:
        return git(repo, "cat-file", "blob", f"{ref}:{DENY_FILE}", data=True)
    except subprocess.CalledProcessError:
        raise Refused(f"no {DENY_FILE} committed at {label or ref}: the deny file must travel with the exported "
                      "commit")


def canonical_deny(repo, ref, deny_file=None, label=None):
    """The committed deny file at REF. A --deny-file copy is admitted only if it is byte-identical (hashes only in
    the refusal; the contents are never printed)."""
    data = committed_deny(repo, ref, label)
    ref = label or ref
    if deny_file is not None:
        try:
            given = Path(deny_file).read_bytes()
        except FileNotFoundError:
            raise Refused(f"deny file {deny_file} not found")
        if given != data:
            raise Refused(f"deny file {deny_file} (sha256 {hashlib.sha256(given).hexdigest()[:8]}) is not the "
                          f"{DENY_FILE} committed at {ref} (sha256 {hashlib.sha256(data).hexdigest()[:8]}); "
                          f"omit --deny-file to use the committed copy")
    return data


def load_deny(path, data=None):
    try:
        cfg = json.loads(data if data is not None else Path(path).read_text())
    except FileNotFoundError:
        raise Refused(f"deny file {path} not found")
    for key in ("serials", "serial_patterns", "markers", "hostnames", "strings", "allowed_emails"):
        cfg.setdefault(key, [])
    cfg.setdefault("marker_exceptions", {})
    cfg.setdefault("ip_exceptions", {})
    cfg.setdefault("bytes_exceptions", {})
    cfg.setdefault("provenance_exceptions", {})
    if not cfg["serials"] or not cfg["hostnames"]:
        raise Refused(f"deny file {path} lists no serials or no hostnames; refusing to run without them")
    return cfg


def private_ip(m):
    a, b = int(m.group(1)), int(m.group(2))
    if any(int(x) > 255 for x in m.groups()):
        return False
    return a == 10 or (a == 172 and 16 <= b <= 31) or (a == 192 and b == 168)


def text_findings(path, data, cfg, allow_emails):
    out = []
    low = data.lower()
    for s in cfg["serials"]:
        if s.encode().lower() in low:
            out.append(("serial", s))
    for p in cfg["serial_patterns"]:
        for m in re.finditer(p.encode(), data):
            out.append(("serial-pattern", m.group().decode("latin-1")))
    for s in cfg["markers"]:
        if s.encode() in data and s not in cfg["marker_exceptions"].get(path, []):
            out.append(("marker", s))
    for h in cfg["hostnames"]:
        rx = re.compile(rb"(?<![A-Za-z0-9-])" + re.escape(h.encode()) + rb"(?![A-Za-z0-9-])", re.I)
        m = rx.search(data)
        if m:
            out.append(("hostname", m.group().decode("latin-1")))
    for m in IPV4.finditer(data):
        if private_ip(m) and m.group().decode() not in cfg["ip_exceptions"].get(path, []):
            out.append(("hostname", m.group().decode()))
    for s in cfg["strings"]:
        if s.encode() in data:
            out.append(("string", s))
    ok = {e.lower() for e in cfg["allowed_emails"]} | {e.lower() for e in allow_emails}
    for m in EMAIL.finditer(data):
        e = m.group().decode("latin-1")
        if e.lower() not in ok:
            out.append(("email", e))
    return out


def hex_runs(data):
    for m in HEXRUN.finditer(data):
        h = m.group().replace(b" ", b"")
        h = h[:len(h) & ~1]
        yield m.start(), bytes.fromhex(h.decode())


def listing_runs(data):
    """(first line, last line, listing lines) of every run of disassembly-like lines, 1-based line numbers."""
    runs, start, last, count = [], None, None, 0
    for n, line in enumerate(data.split(b"\n"), 1):
        if not LISTING.match(line):
            continue
        if start is not None and n - last - 1 <= LISTING_GAP:
            last, count = n, count + 1
            continue
        if start is not None:
            runs.append((start, last, count))
        start, last, count = n, n, 1
    if start is not None:
        runs.append((start, last, count))
    return runs


def dump_line(line):
    """Bytes of a hex dump line (optional address, then 4+ hex tokens), or None."""
    m = DUMPADDR.match(line)
    rest = line[m.end():] if m else line.lstrip(b" \t>*|`#/;-")
    toks = []
    for t in rest.split():
        if not HEXTOK.match(t):
            break
        toks.append(t)
    if len(toks) < 4:
        return None
    return bytes.fromhex(b"".join(toks).decode())


def hex_dumps(data):
    """(first line, last line, bytes) of every dump: consecutive dump lines, or one unbroken hex string."""
    out, cur, start = [], b"", None
    lines = data.split(b"\n")
    for n, line in enumerate(lines + [b""], 1):
        raw = dump_line(line)
        if raw is not None:
            if start is None:
                start, cur = n, b""
            cur += raw
            continue
        if start is not None:
            out.append((start, n - 1, cur))
            start = None
    for m in HEXSTR.finditer(data):
        if JSONHEX.search(data[max(0, m.start() - 16):m.start()]):
            continue
        h = m.group()[:len(m.group()) & ~1]
        n = data.count(b"\n", 0, m.start()) + 1
        out.append((n, n, bytes.fromhex(h.decode())))
    return out


def is_text(run):
    return len(run) <= TEXT_RUN and all(32 <= c <= 126 or c in (9, 10, 13) for c in run)


def jpeg_dht(data):
    """(start, end) of every DHT segment (marker FFC4) in the header of a JPEG file, before the scan data."""
    out, i = [], 2
    if not data.startswith(b"\xff\xd8"):
        return out
    while i + 4 <= len(data) and data[i] == 0xFF:
        marker, size = data[i + 1], int.from_bytes(data[i + 2:i + 4], "big")
        if marker == 0xDA or size < 2:
            break
        if marker == 0xC4:
            out.append((i, i + 2 + size))
        i += 2 + size
    return out


def private_names(allow=ALLOW, exclude=EXCLUDE):
    """Bare file names of private docs and tests that no published file shares (a citation without its directory)."""
    public = {a.rsplit("/", 1)[-1] for a in allow if not a.endswith("/")}
    return sorted({d.rsplit("/", 1)[-1] for d in PRIVATE_DOCS + PRIVATE_TESTS + exclude
                   if not d.endswith("/") and (d.startswith("docs/") or d.startswith("tests/"))} - public)


def provenance_findings(path, data, allow=ALLOW, exclude=EXCLUDE, passed=()):
    """Findings of the provenance rules; passed: reviewed literals (deny file provenance_exceptions) for this path."""
    out = []
    skip = SELF_EXEMPT.get(path, ())
    seen = set()

    def add(rule, detail):
        if rule not in skip and detail not in passed and (rule, detail) not in seen:
            seen.add((rule, detail))
            out.append((rule, detail))

    for m in AGENT_NAME.finditer(data):
        add("agent-name", m.group().decode())
    for m in DECOMP_NAME.finditer(data):
        add("decompiler-name", m.group().decode())
    for m in DECOMP_CITE.finditer(data):
        add("decompilation", m.group().decode())
    for m in REPO_PATH.finditer(data):
        ref = m.group().decode().rstrip(".")
        if denied(ref) or not (allowed(ref, allow, exclude) or any(a.startswith(ref.rstrip("/") + "/") for a in allow)):
            add("private-path", ref)
    for d in exclude:                         # excluded tools and sources cited by path (docs/ and tests/ above)
        if not d.endswith("/") and not d.startswith(("docs/", "tests/")):
            for m in re.finditer(rb"(?<![A-Za-z0-9_./-])" + re.escape(d.encode()) + rb"(?![A-Za-z0-9_-])", data):
                add("private-path", m.group().decode())
    names = private_names(allow, exclude)
    if names:
        rx = re.compile(rb"(?<![A-Za-z0-9_./-])(?:" + b"|".join(re.escape(n.encode()) for n in names)
                        + rb")(?![A-Za-z0-9_-])")
        for m in rx.finditer(data):
            add("private-path", m.group().decode())
    public_checkout = b"df4cb1c069e1874edd31" + b"b4311f1884172cec0e10"
    for m in GIT_OBJECT.finditer(data):
        # This exact public upstream action pin is not a source-project commit.
        line = data[data.rfind(b"\n", 0, m.start())+1:data.find(b"\n", m.end()) if b"\n" in data[m.end():] else len(data)]
        if (path == ".github/workflows/community-engine-check.yml"
                and m.group() == public_checkout
                and re.fullmatch(rb"[ \t]*uses: actions/checkout@" + public_checkout + rb" # v6\.0\.3[ \t]*", line)):
            continue
        # A 20-byte crpatch hex piece can have the width of a git object.
        # It remains subject to byte-origin and all other provenance checks.
        if JSONHEX.search(data[max(0, m.start()-16):m.start()]):
            continue
        add("commit-hash", m.group().decode())
    toks = [m for m in SHORT_HASH.finditer(data) if data[max(0, m.start() - 2):m.start()] not in (b"0x", b"0X")]
    hit = [bool(HASH_BEFORE.search(data[max(0, m.start() - HASH_WINDOW):m.start()]) or HASH_AFTER.search(data[m.end():]))
           for m in toks]
    for i in range(1, len(toks)):             # "hash / hash", "hash, hash": a neighbour of a hash is one too
        for a, b in ((i - 1, i), (i, i - 1)):
            if hit[a] and not hit[b] and HASH_CHAIN.match(data[toks[i - 1].end():toks[i].start()]):
                hit[b] = True
    for m, h in zip(toks, hit):
        if h:
            add("commit-hash", m.group().decode())
    return out


def check_file(path, data, cfg, index, allow_emails, allow=ALLOW, exclude=EXCLUDE):
    out = []
    if denied(path):
        out.append(("path", "private path"))
    out += text_findings(path, path.encode(), cfg, allow_emails)
    out += text_findings(path, data, cfg, allow_emails)
    excepted = [bytes.fromhex(h) for h in cfg["bytes_exceptions"].get(path, [])]
    dht = jpeg_dht(data)

    def reviewed(buf):
        return lambda start, length: any(buf[start:start + length] in e for e in excepted)

    def raw_ok(start, length):
        return (is_text(data[start:start + length]) or reviewed(data)(start, length)
                or reviewed_engine_match(path, data, start, length)
                or any(a <= start and start + length <= b for a, b in dht))

    hit = index.find(data, raw_ok)
    if hit:
        out.append(("novation-bytes", f"{hit[1]} bytes at file offset 0x{hit[0]:x} match image {hit[2]}"))
    for pos, raw in hex_runs(data):
        hit = index.find(raw, reviewed(raw))
        if hit:
            out.append(("novation-bytes", f"hex string at file offset 0x{pos:x}: {hit[1]} bytes match image {hit[2]}"))
            break
    if b"\0" in data:
        return out
    out += provenance_findings(path, data, allow, exclude, cfg.get("provenance_exceptions", {}).get(path, ()))
    for first, last, count in listing_runs(data):
        if count >= LISTING_LINES:
            out.append(("listing", f"lines {first}-{last}: {count} disassembly lines (limit {LISTING_LINES - 1})"))
    for first, last, raw in hex_dumps(data):
        hit = index.find(raw, reviewed(raw)) if len(raw) >= RUN else None
        where = f"line {first}" if first == last else f"lines {first}-{last}"
        if hit:
            out.append(("novation-bytes", f"hex dump at {where}: {hit[1]} bytes match image {hit[2]}"))
        elif len(raw) >= HEXDUMP_BYTES:
            out.append(("hexdump", f"{where}: {len(raw)} bytes written as hex, not in any indexed image"))
    return out


# ---- export --------------------------------------------------------------------------------------------------------

def worktrees(repo):
    paths = [Path(repo).resolve()]
    for line in git(repo, "worktree", "list", "--porcelain").splitlines():
        if line.startswith("worktree "):
            paths.append(Path(line[9:]).resolve())
    return paths


def main_checkout(repo):
    common = Path(git(repo, "rev-parse", "--path-format=absolute", "--git-common-dir").strip())
    return common.parent if common.name == ".git" else None


def check_target(repo, target):
    t = Path(target).resolve()
    for w in worktrees(repo):
        if t == w or w in t.parents:
            raise Refused(f"target {t} is inside the repository or its worktree {w}")
    if t.exists() and (not t.is_dir() or any(t.iterdir())):
        raise Refused(f"target {t} exists and is not an empty directory")
    return t


def page_modules(text):
    """The file names the module loader page publishes: its `const PUBLISHED = [...]` array."""
    m = re.search(r"const PUBLISHED = \[([^\]]*)\]", text)
    if not m:
        raise Refused(f"{WEB_PAGE}: no PUBLISHED list")
    names = re.findall(r"'([^']*)'", m.group(1))
    if not names or len(set(names)) != len(names) or any(not re.fullmatch(r"[0-9a-z_-]{1,8}\.mod", n) for n in names):
        raise Refused(f"{WEB_PAGE}: PUBLISHED must be distinct lower-case 8.3 .mod names")
    return names


def reviewed_engine_match(path, data, start, length):
    first, size, digest = FM_MATCH
    return (path == WEB_ENGINE and start >= first and start + length <= first + size
            and hashlib.sha256(data).hexdigest() == FM_ASSET_SHA
            and hashlib.sha256(data[first:first + size]).hexdigest() == digest)


def catalogue_engine(data, asset):
    """Bind the currently reviewed FM asset to the committed catalogue."""
    import engine_catalogue
    try:
        rows = engine_catalogue.validate_catalogue(json.loads(data))
        if len(rows) != 1 or rows[0]["file"] != "fm.dse" or rows[0]["kind"] != 1:
            raise ValueError("exactly the reviewed FM catalogue entry is required (a catalogue of several engines "
                             "takes one --engine per entry)")
        engine_catalogue.check_asset(rows[0], asset, engine_catalogue.catalogue_build())
        return rows[0]
    except (ValueError, KeyError, TypeError) as error:
        raise Refused(f"{WEB_ENGINE}: {error}") from None


def pinned_file(flag, source, expected):
    """The bytes of an explicitly named regular file that must have the expected SHA-256."""
    source = Path(source)
    if not isinstance(expected, str) or not re.fullmatch(r"[0-9a-f]{64}", expected):
        raise Refused(f"{flag}: the expected SHA-256 must be 64 lower-case hex digits")
    if source.is_symlink() or not source.is_file():
        raise Refused(f"{flag}: {source} is not a regular file")
    data = source.read_bytes()
    got = hashlib.sha256(data).hexdigest()
    if got != expected:
        raise Refused(f"{flag}: {source} is {got}, not the pinned {expected}")
    return data


def catalogue_engines(data, placed):
    """Bind every pinned engine to its row of the committed catalogue; the catalogue lists exactly these files."""
    import engine_catalogue
    try:
        rows = engine_catalogue.validate_catalogue(json.loads(data))
        listed = sorted(row["file"] for row in rows)
        if listed != sorted(placed):
            raise ValueError(f"the catalogue lists {listed}, the pinned engines are {sorted(placed)}")
        for row in rows:
            engine_catalogue.check_asset(row, placed[row["file"]], engine_catalogue.catalogue_build())
        return rows
    except (ValueError, KeyError, TypeError) as error:
        raise Refused(f"{WEB_CATALOGUE}: {error}") from None


def page_module_assets(text):
    """The loader page's MODULE_ASSETS rows by file name (the identities the page verifies before a write)."""
    m = re.search(r"const MODULE_ASSETS = (\[.*?\]);", text, re.S)
    try:
        rows = json.loads(m.group(1)) if m else None
        if not isinstance(rows, list):
            raise ValueError("no MODULE_ASSETS list")
        out = {}
        for row in rows:
            if not isinstance(row, dict) or not isinstance(row.get("file"), str) or row["file"] in out:
                raise ValueError("MODULE_ASSETS rows must name distinct files")
            out[row["file"]] = row
        return out
    except (ValueError, TypeError) as error:
        raise Refused(f"{WEB_PAGE}: {error}") from None


def page_engine(text, data):
    """Validate the explicit own-engine asset against the frozen loader page."""
    match = re.search(r"/\*\s*published-engines:\s*(.*?)\*/", text, re.S)
    try:
        rows = json.loads(match[1]) if match else None
        if not isinstance(rows, list) or len(rows) != 1:
            raise ValueError("exactly one published engine is required")
        row = rows[0]
        if row.get("name") != "fm.dse" or type(row.get("size")) is not int:
            raise ValueError("expected lowercase fm.dse and integer size")
        if len(data) != row["size"] or hashlib.sha256(data).hexdigest() != row["sha256"]:
            raise ValueError("engine size/SHA-256 differs from the page")
        import zlib
        if f"{zlib.crc32(data):08x}" != row["crc32"].lower():
            raise ValueError("engine whole-file CRC differs from the page")
        if data[:4] == b"CRE3":
            import cre3_check
            header = cre3_check.check(data)
            version = engine_file.decode_semver(header["version"])
            if header["kind"] != 1 or version is None or version != row["version"]:
                raise ValueError("engine compatibility/version differs from the page")
        else:
            header = engine_file.parse(data)
            if (header["magic"], header["kind"], header["abi"], header["base"], header["version"]) != (
                    "CRE2", 1, 0x207, 0xFE80B6B5, row["version"]):
                raise ValueError("engine compatibility/version differs from the page")
            if header["version"] is None:
                raise ValueError("published engine must carry its semantic version")
    except (ValueError, KeyError, TypeError, AttributeError) as error:
        raise Refused(f"{WEB_ENGINE}: {error}") from None
    return row


# Reviewed comment-only presentation edits. Original source blobs stay unchanged.
# Exact excerpts are matched inside C comments; strings and code are never edited.
PUBLIC_SOURCE_COMMENTS = {'patches/src/core01lz.h': (('Private C0Z1/C1Z1 storage, mode-1 LZ256. Derived from the bounded '
                             'WB02 decoder.',
                             'C0Z1/C1Z1 storage with a bounded mode-1 LZ256 decoder.'),),
 'patches/src/core0lz.h': (('Private C0Z1 storage, mode-1 LZ256. Derived from the bounded WB02 '
                            'decoder.',
                            'C0Z1 storage with a bounded mode-1 LZ256 decoder.'),),
 'patches/src/cre3.h': (('Private ABI-3 admission core.', 'ABI-3 admission core.'),),
 'patches/src/cre3producer.h': (('Private ABI-3 minor-0 producer core.',
                                 'ABI-3 minor-0 producer core.'),),
 'patches/src/engctl.h': (('Private Main-owned engine control integration.',
                           'Main-owned engine control integration.'),),
 'patches/src/engctl.c': (('This is private experimental code; timing of the masked CRC is not '
                           'qualified.',
                           'Timing of the masked CRC is not qualified.'),),
 'patches/src/cre3scan.h': (('two private rings', 'two decoder rings'),),
 'patches/src/cre3policy.h': (('The bench context is a separate build shape.',
                               'The test context is a separate build shape.'),),
 'patches/src/cre3firmware.h': (('still a private placeholder.', 'still a placeholder.'),
                                ('Private trial identity only.', 'Test identity only.'),
                                ('Private test context, not a production qualification or policy '
                                 'grant.',
                                 'Test context, not a production qualification or policy grant.'),
                                ('private parser context only;', 'parser context only;')),
 'patches/src/cardwrite.c': (('(tests/test_usb_large.py test_list_does_not_open_a_chunked_session)', '(a list session test pins it)'),),
 'patches/src/core0feed.c': (('(tests/test_abi3_masked_publish.py pins the undetected case)', '(a test pins the undetected case)'),),
 'patches/src/notetap.c': (('(W3 and W3a, docs/core0-fm-bankview.md)', '(W3 and W3a)'),)}

def curated_source(path, data):
    edits = PUBLIC_SOURCE_COMMENTS.get(path, ())
    if not edits:
        return data
    text = data.decode("utf-8")
    for before, after in edits:
        # Skip quoted C literals while finding actual comments.
        lexical = r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|/\*.*?\*/|//[^\n]*'
        comments = [m for m in re.finditer(lexical, text, re.S)
                    if m.group().startswith(("/*", "//"))]
        old = [m for m in comments if before in m.group()]
        new = [m for m in comments if after in m.group()]
        if len(old) == 1 and text.count(before) == 1:
            # An AFTER excerpt may itself be contained within BEFORE.
            if text.count(after) != before.count(after):
                raise Refused(f"{path}: duplicate reviewed comment excerpt")
            start, end = old[0].span()
            text = text[:start] + text[start:end].replace(before, after) + text[end:]
        elif not old and len(new) == 1 and text.count(after) == 1 and before not in text:
            pass  # The exact reviewed output is already curated.
        else:
            raise Refused(f"{path}: reviewed comment excerpt changed")
    return text.encode("utf-8")


def export(repo, target, ref="HEAD", deny_file=None, firmware_dirs=None, bootloader_paths=None, allow=ALLOW,
           allow_emails=(), dry_run=False, log=print, exclude=EXCLUDE, publish_as=None, web_modules=None,
           fm_engine=None, engines=None, modules=None):
    repo = Path(git(repo, "rev-parse", "--show-toplevel").strip())
    if engines and fm_engine is not None:
        raise Refused("--engine and --fm-engine are exclusive")
    t = check_target(repo, target)
    # #13: resolve --ref ONCE to a full commit id; policy, tree and provenance all read that commit (a branch or HEAD
    # moving during the export cannot pair one commit's deny policy with another commit's files)
    try:
        commit = git(repo, "rev-parse", "--verify", "--end-of-options", f"{ref}^{{commit}}").strip()
    except subprocess.CalledProcessError:
        raise Refused(f"--ref {ref!r} is not a commit") from None
    cfg = load_deny(f"{commit}:{DENY_FILE}", canonical_deny(repo, commit, deny_file, label=ref))
    main = main_checkout(repo)
    if firmware_dirs is None:
        firmware_dirs = [repo / "firmware"] + ([main / "firmware"] if main else [])
    if bootloader_paths is None:
        bootloader_paths = [repo / BOOTLOADER] + ([main / BOOTLOADER] if main else [])
    images, _ = load_images(firmware_dirs, bootloader_paths, log)
    index = ImageIndex(images)

    entries = []
    for line in git(repo, "ls-tree", "-r", "-z", commit, data=True).split(b"\0"):
        if not line:
            continue
        meta, path = line.split(b"\t", 1)
        mode, kind, obj = meta.split()
        path = path.decode()
        if kind == b"blob" and allowed(path, allow, exclude):
            entries.append((path, mode.decode(), obj.decode()))
    if not entries:
        raise Refused(f"no allow-listed files at {ref} ({commit[:12]})")

    findings, files = [], []
    for path, mode, obj in entries:
        if mode == "120000":
            findings.append((path, "path", "symbolic link"))
            continue
        data = git(repo, "cat-file", "blob", obj, data=True)
        original = data
        data = curated_source(path, data)
        if data != original:
            log(f"curated {path}: source_sha256={hashlib.sha256(original).hexdigest()} output_sha256={hashlib.sha256(data).hexdigest()}")
        for rule, detail in check_file(path, data, cfg, index, allow_emails, allow, exclude):
            findings.append((path, rule, detail))
        files.append((path, mode, data))
    page = next((d for p, _, d in files if published(p, publish_as) == WEB_PAGE), None)
    pinned_modules = {}
    if modules:
        if page is None:
            raise Refused(f"--module: {WEB_PAGE} is not exported")
        listed, rows = page_modules(page.decode("utf-8")), page_module_assets(page.decode("utf-8"))
        for name, source, expected in modules:
            if name in pinned_modules:
                raise Refused(f"--module {name}: given twice")
            if name not in listed:
                raise Refused(f"--module {name}: not in the page's PUBLISHED list")
            data = pinned_file(f"--module {name}", source, expected)
            row = rows.get(name)
            if not row or row.get("sha256") != expected or row.get("size") != len(data):
                raise Refused(f"--module {name}: the page's MODULE_ASSETS row is not the pinned file")
            pinned_modules[name] = data
        if web_modules is None and sorted(pinned_modules) != sorted(listed):
            raise Refused(f"--module without --web-modules must pin every PUBLISHED module: {sorted(listed)}")
    if web_modules is not None or pinned_modules:
        if page is None:
            raise Refused(f"--web-modules: {WEB_PAGE} is not exported")
        for name in page_modules(page.decode("utf-8")):
            dest = f"{WEB_MODULES}/{name}"
            src = Path(web_modules) / name if web_modules is not None else None
            if name in pinned_modules:
                data = pinned_modules[name]
                if src is not None and (src.is_symlink() or src.is_file()) and (
                        src.is_symlink() or src.read_bytes() != data):
                    findings.append((dest, "pin", f"{src} is not the pinned --module file"))
            elif src is None or src.is_symlink() or not src.is_file():
                findings.append((dest, "path", f"{src} is missing (the page lists it)"))
                continue
            else:
                data = src.read_bytes()
            try:
                build_module.check(data)
            except ValueError as e:
                findings.append((dest, "module", str(e)))
            for rule, detail in check_file(dest, data, cfg, index, allow_emails, allow, exclude):
                findings.append((dest, rule, detail))
            files.append((dest, "100644", data))
    elif page is not None:
        log(f"note: {WEB_PAGE} is exported without --web-modules: {WEB_MODULES}/ stays empty")
    if fm_engine is not None:
        if page is None:
            raise Refused(f"--fm-engine: {WEB_PAGE} is not exported")
        source = Path(fm_engine)
        if source.is_symlink() or not source.is_file():
            raise Refused(f"--fm-engine: {source} is not a regular file")
        data = source.read_bytes()
        catalogue = next((body for name, _, body in files if name == "web/engines/index.json"), None)
        if catalogue is not None:
            catalogue_engine(catalogue, data)
        else:
            page_engine(page.decode("utf-8"), data)  # historical loader pages
        for rule, detail in check_file(WEB_ENGINE, data, cfg, index, allow_emails, allow, exclude):
            findings.append((WEB_ENGINE, rule, detail))
        files.append((WEB_ENGINE, "100644", data))
    elif engines:
        if page is None:
            raise Refused(f"--engine: {WEB_PAGE} is not exported")
        placed = {}
        for name, source, expected in engines:
            if not isinstance(name, str) or not ENGINE_NAME.fullmatch(name) or name in placed:
                raise Refused(f"--engine {name!r}: a distinct lower-case 8.3 .dse name")
            placed[name] = pinned_file(f"--engine {name}", source, expected)
        catalogue = next((body for path, _, body in files if published(path, publish_as) == WEB_CATALOGUE), None)
        if catalogue is None:
            raise Refused(f"--engine: {WEB_CATALOGUE} is not exported")
        catalogue_engines(catalogue, placed)
        for name, data in sorted(placed.items()):
            dest = f"{WEB_ENGINES}/{name}"
            for rule, detail in check_file(dest, data, cfg, index, allow_emails, allow, exclude):
                findings.append((dest, rule, detail))
            files.append((dest, "100644", data))
    elif page is not None:
        log(f"note: {WEB_PAGE} is exported without --fm-engine or --engine: {WEB_ENGINES}/ holds no engine file")
    dests = {}
    for path, _, _ in files:
        dests.setdefault(published(path, publish_as), []).append(path)
    for dest, srcs in sorted(dests.items()):
        if len(srcs) > 1:
            findings.append((dest, "path", "published by more than one file: " + ", ".join(sorted(srcs))))
    if findings:
        for path, rule, detail in findings:
            log(f"REFUSED {path}: {rule}: {detail}")
        raise Refused(f"{len(findings)} finding(s) in {len({f[0] for f in findings})} file(s); nothing written")
    if dry_run:
        log(f"dry run: {len(files)} files would be exported to {t}")
        return sorted(published(f[0], publish_as) for f in files)
    for path, mode, data in files:
        out = t / published(path, publish_as)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(data)
        os.chmod(out, 0o755 if mode == "100755" else 0o644)
    log(f"exported {len(files)} files from {ref} ({commit[:12]}) to {t}")
    return sorted(published(f[0], publish_as) for f in files)


def cli(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("outdir")
    ap.add_argument("--repo", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    ap.add_argument("--ref", default="HEAD")
    ap.add_argument("--deny-file")
    ap.add_argument("--firmware-dir", action="append")
    ap.add_argument("--bootloader", action="append")
    ap.add_argument("--allow-email", action="append", default=[])
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--web-modules")
    ap.add_argument("--fm-engine", help="the explicitly pinned own-source fm.dse asset for the loader page")
    ap.add_argument("--engine", nargs=3, action="append", metavar=("NAME", "FILE", "SHA256"),
                    help="a catalogue engine file placed as web/engines/NAME, pinned by SHA-256")
    ap.add_argument("--module", nargs=3, action="append", metavar=("NAME", "FILE", "SHA256"),
                    help="a PUBLISHED module placed as web/modules/NAME, pinned by SHA-256")
    a = ap.parse_args(argv)
    try:
        export(a.repo, a.outdir, a.ref, a.deny_file, a.firmware_dir, a.bootloader, ALLOW, a.allow_email, a.dry_run,
               web_modules=a.web_modules, fm_engine=a.fm_engine, engines=a.engine, modules=a.module)
    except Refused as e:
        print(f"refused: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(cli())
