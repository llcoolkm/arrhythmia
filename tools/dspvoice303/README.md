# 303 engine source (303 1.0.0)

Source of the one-lane TB-303 style engine of `web/engines/303.dse` 1.0.0: saw and square blend, the diode ladder
filter in the TB_303 mode of Open303, filter envelope, accent, slide, drive into a saturator, 16 sounds. Engine ABI
3.0, CRE3 format minor 2, platform 1. It is a port of the method of Open303 by Robin Schmidt (MIT); notices:
`NOTICE.md`.

| File | Content |
|---|---|
| `engine.asm` | the engine source: block target, queue, commands, render |
| `tables.py` | the constants, the knob laws, the 16 sounds, the filter and wave tables, the P layout |
| `assembler.py` | the label assembler; every instruction goes through `tools/dspvoice/assemble_guarded.py` |
| `build.py` | layout, static scan and data map; writes the engine words from P:0x2180 |
| `packaging/cre3pack.py`, `packaging/manifest.json` | the CRE3 packager and the header facts |
| `source-manifest.json` | SHA-256 of each file of this source set and the facts of the released file |
| `tests/test_dspvoice303_source.py` | builds from a copy of the listed files and compares with the released file |

## Requirements

* Python 3 with numpy (`tables.py`).
* The line assembler `dspasm` of [tools/dspvoice/toolchain](../dspvoice/toolchain/README.md). `build.py` refuses an
  assembler whose SHA-256 is not `e1dc1fadf1b21bece7237a95d18416f215cca5289e84d08fb714edfb376ca769`. The recipe of
  the toolchain README gives this file on Ubuntu x86-64 with GCC 15.2.0 and CMake 4.2.3. Other compilers can give
  other bytes.

## Build

```sh
A=build/dspvoice-toolchain/dspasm
python3 -I tools/dspvoice303/build.py --assembler $A --pad 0 --out out-303
python3 -I tests/test_dspvoice303_source.py -v --assembler $A
```

* `build.py` writes `out-303/origin-2184/engine.u24be`: the engine words from P:0x2180, 3 bytes each, most
  significant byte first.
* The test assembles the engine from a copy of only the listed files. It compares the engine words with the body of
  `web/engines/303.dse`, the body CRC-32 (`1441440d`) and the whole file. The release recipe (format minor 2, the
  METER host need, declared cycles 65,626, the release overlay with a zero build commit) is in the test.

## Shim

Body words 0 to 383 are the shim image of platform 1 ([Body and shim block](../../docs/user/engines-dev.md#body-and-shim-block)).
The shim source is not part of this source set. The test takes the 384 shim words from the released file and checks
their SHA-256 and their CRC-32 (`b06fc4d4`, the shim image that the USB policy admits).
