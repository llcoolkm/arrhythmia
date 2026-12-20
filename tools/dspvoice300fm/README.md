# FM engine source (FM 3.0.1)

Source of the four-voice FM engine of `web/engines/fm.dse` 3.0.1: four operators, eight algorithms, 64 sounds, the
sound page and the sound store. Engine ABI 3.0, queue ABI 0x302, CRE3 format minor 2, platform 1. Notices:
`NOTICE.md`.

| File | Content |
|---|---|
| `engine.asm` | the engine source: block target, queue, commands, render |
| `record.py` | the 56-byte sound record and the record engine patch of `engine.asm` |
| `store.py` | the sound store, live re-apply and QUERY patch of the record engine |
| `sounds.py`, `release_bank.py` | the 64 sounds |
| `tables.py` | the table generators and the generated P layout |
| `assembler.py` | the label assembler; every instruction goes through `tools/dspvoice/assemble_guarded.py` |
| `build.py` | layout, static scan and data map; writes the engine words from P:0x2180 |
| `packaging/cre3pack.py`, `packaging/usbfit.py` | the CRE3 packager and the USB staging arithmetic (the Rings build uses both) |
| `source-manifest.json` | SHA-256 of each file of this source set and the facts of the released file |
| `tests/test_dspvoice300fm_source.py` | builds from a copy of the listed files and compares with the released file |

## Requirements

* Python 3.
* The line assembler `dspasm` of [tools/dspvoice/toolchain](../dspvoice/toolchain/README.md). `build.py` refuses an
  assembler whose SHA-256 is not `e1dc1fadf1b21bece7237a95d18416f215cca5289e84d08fb714edfb376ca769`. The recipe of
  the toolchain README gives this file on Ubuntu x86-64 with GCC 15.2.0 and CMake 4.2.3. Other compilers can give
  other bytes.

## Build

```sh
A=build/dspvoice-toolchain/dspasm
python3 -I tools/dspvoice300fm/build.py --assembler $A --pad 0 --bank store64 --out out-fm
python3 -I tests/test_dspvoice300fm_source.py -v --assembler $A
```

* `build.py` writes `out-fm/origin-2184/engine.u24be`: the engine words from P:0x2180, 3 bytes each, most
  significant byte first. The bank `store64` is the released engine. The default bank `classic` is the FM 2.0 form.
* The test assembles the engine from a copy of only the listed files. It compares the engine words with the body of
  `web/engines/fm.dse` and the body CRC-32 (`c1aec46d`).
* The header of the released file (the 16 control records of the sound page, the metadata) is not rebuilt from this
  source set. Its packaging files are not published.

## Shim

Body words 0 to 383 are the shim image of platform 1 ([Body and shim block](../../docs/user/engines-dev.md#body-and-shim-block)).
The shim source is not part of this source set. The test takes the 384 shim words from the released file and checks
their SHA-256 and their CRC-32 (`b06fc4d4`, the shim image that the USB policy admits).
