# Rings engine source (Rings 1.2.2)

Source of the four-voice resonator engine of `web/engines/rings.dse` 1.2.2: the modal resonator, the sympathetic
strings and the string models, with the exciters. Engine ABI 3.0, CRE3 format minor 1, platform 1. It is a port of
algorithms, tables and coefficients of Mutable Instruments Rings by Emilie Gillet (MIT); notices: `NOTICE.md`.

| File | Content |
|---|---|
| `engine.asm` | the engine source: block target, queue, commands, render |
| `layout.py` | the data layout: every address the engine may touch, by name |
| `tables.py` | the constants and P tables |
| `assembler.py` | the label assembler; every instruction goes through `tools/dspvoice/assemble_guarded.py` |
| `build.py` | layout, static scan and data map; writes the engine words from P:0x2180 |
| `packaging/manifest.json` | the header facts; the packager is `tools/dspvoice300fm/packaging/cre3pack.py` |
| `source-manifest.json` | SHA-256 of each file of this source set and the facts of the released file |
| `tests/test_dspvoice300rings_source.py` | builds from a copy of the listed files and compares with the released file |

## Requirements

* Python 3.
* The line assembler `dspasm` of [tools/dspvoice/toolchain](../dspvoice/toolchain/README.md). `build.py` refuses an
  assembler whose SHA-256 is not `e1dc1fadf1b21bece7237a95d18416f215cca5289e84d08fb714edfb376ca769`. The recipe of
  the toolchain README gives this file on Ubuntu x86-64 with GCC 15.2.0 and CMake 4.2.3. Other compilers can give
  other bytes.

## Build

```sh
A=build/dspvoice-toolchain/dspasm
python3 -I tools/dspvoice300rings/build.py --assembler $A --pad 0 --out out-rings
python3 -I tests/test_dspvoice300rings_source.py -v --assembler $A
```

* `build.py` writes `out-rings/origin-2184/engine.u24be`: the engine words from P:0x2180, 3 bytes each, most
  significant byte first.
* The test assembles the engine from a copy of only the listed files. It compares the engine words with the body of
  `web/engines/rings.dse`, the body CRC-32 (`763198ef`) and the whole file. The release recipe (the usb overlay with
  a zero build commit, the METER host need, declared cycles 65,626, then `tools/engine_file.py ui3` with the macro
  hues 4, 4, 4) is in the test.

## Shim

Body words 0 to 383 are the shim image of platform 1 ([Body and shim block](../../docs/user/engines-dev.md#body-and-shim-block)).
The shim source is not part of this source set. The test takes the 384 shim words from the released file and checks
their SHA-256 and their CRC-32 (`b06fc4d4`, the shim image that the USB policy admits).
