# Notices

Own program, MIT licensed, copyright 2026 km (see `tools/dspvoice/LICENSE`).

* `engine.asm` is ported from this repository's own FM 1.0.0 instrument source
  (`tools/dspvoice207live/instrument.asm` and `live.asm`).
* `tables.py` copies the arithmetic of this repository's own table generators
  (`tools/dspvoice206/tables.py`, `tools/dspvoice207/tables.py`). Table provenance and the FM comparison reference:
  [VERSION 206 NOTICE.md](../dspvoice206/NOTICE.md).
* The sounds (`sounds.py`, `release_bank.py`), the sound record (`record.py`), the store (`store.py`) and the
  packager (`packaging/`) are own work. The algorithm numbers name the YM2151 connections; no Yamaha table or ROM
  data is included.

No firmware, no msfa source, no Yamaha table and no assembler binary is included. The 384 shim words at the start of
the body are not built from this source set; see `README.md`.

The line assembler frontend and its build recipe are in `tools/dspvoice/toolchain`. The upstream DSP56300 library it
links is GPLv3; its licences are in [UPSTREAM.md](../dspvoice/toolchain/UPSTREAM.md) and
[NOTICES.md](../dspvoice/toolchain/NOTICES.md). The MIT notice does not cover those dependencies.
