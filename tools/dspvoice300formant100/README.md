# Formant engine source (Formant 1.0.0)

Source of the four-voice formant engine of `web/engines/formant.dse` 1.0.0: a glottal pulse blended toward a buzz
wave, breath noise, four cascaded state-variable formant stages from published vowel data, vowel morph, formant
shift, vibrato and drift. Engine ABI 3.0, CRE3 format minor 1, platform 1. Notices and data sources: `NOTICE.md`.

This directory holds `engine.asm` and `tables.py` as released in Formant 1.0.0. The private development tree of the
engine has changed since the release; this copy does not follow it.

| File | Content |
|---|---|
| `engine.asm` | the engine source: block target, queue, commands, render, LFO routines |
| `tables.py` | the published data, derived coefficients, source waves, rates, the 16 sounds, the P layout |
| `assembler.py` | the label assembler; every instruction goes through `tools/dspvoice/assemble_guarded.py` |
| `build.py` | layout, static scan and data map; writes the engine words from P:0x2180 |
| `source-manifest.json` | SHA-256 of each file of this source set and the facts of the released file |
| `tests/test_dspvoice300formant100_source.py` | builds from a copy of the listed files and compares with the released body |

## Requirements

* Python 3.
* The line assembler `dspasm` of [tools/dspvoice/toolchain](../dspvoice/toolchain/README.md). `build.py` refuses an
  assembler whose SHA-256 is not `e1dc1fadf1b21bece7237a95d18416f215cca5289e84d08fb714edfb376ca769`. The recipe of
  the toolchain README gives this file on Ubuntu x86-64 with GCC 15.2.0 and CMake 4.2.3. Other compilers can give
  other bytes.

## Build

```sh
A=build/dspvoice-toolchain/dspasm
python3 -I tools/dspvoice300formant100/build.py --assembler $A --pad 0 --out out-formant
python3 -I tests/test_dspvoice300formant100_source.py -v --assembler $A
```

* `build.py` writes `out-formant/origin-2184/engine.u24be`: the engine words from P:0x2180, 3 bytes each, most
  significant byte first.
* The test assembles the engine from a copy of only the listed files. It compares the engine words with the body of
  `web/engines/formant.dse` and the body CRC-32 (`e5973c87`).
* The header of the released file is not rebuilt from this source set. It carries class 6, format minor 1 and UI
  declarations that later release steps wrote; the body does not depend on them.

## Shim

Body words 0 to 383 are the shim image of platform 1 ([Body and shim block](../../docs/user/engines-dev.md#body-and-shim-block)).
The shim source is not part of this source set. The test takes the 384 shim words from the released file and checks
their SHA-256 and their CRC-32 (`b06fc4d4`, the shim image that the USB policy admits).
