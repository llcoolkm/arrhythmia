# Notices

Own program, MIT licensed, copyright 2026 km (see `tools/dspvoice/LICENSE`). The catalogue
name of the engine is "Rings"; the source calls it the resonator engine.

## Ported algorithms, tables and coefficients

`engine.asm` and `tables.py` port algorithms, tables and coefficients from the Rings module
firmware (Mutable Instruments, repository `pichenettes/eurorack`, directory `rings/`). The port is translated to
DSP56300 24-bit fixed-point assembly. It does not include or copy any of that C++ source.

* `rings/dsp/resonator.cc`: the modal resonator bank (ComputeFilters: partial stretch from the
  stiffness table, Q from `500 x 10^(4 x damping)`, the brightness loss, CosineOscillator
  position amplitudes).
* `rings/dsp/string.cc`: the string with its damping FIR and IIR, delay compensation,
  dispersion all-pass, curved bridge, dispersion noise and pickup comb.
* `rings/dsp/part.cc`: the model gains, the sympathetic string notes and the per-string LFO rates.
* `rings/dsp/limiter.h`: the output limiter.
* `rings/dsp/plucker.h` (the plucker) and `rings/dsp/part.cc` (the internal strike exciter and its low-pass).
* `rings/resources/lookup_tables.py`: the stiffness table and the `lut_svf_shift` relation.

Its licence:

    Copyright 2015 Emilie Gillet.

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in
    all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
    THE SOFTWARE.

The approximations of `stmlib` (repository `pichenettes/stmlib`) are also ported:
`dsp/filter.h` (the FREQUENCY_FAST and FREQUENCY_DIRTY tangents, stored as ratio tables;
the state-variable filter), `dsp/delay_line.h` (Hermite interpolation) and `dsp/dsp.h`
(SoftLimit). Its licence is the same MIT text, under "Copyright 2012 Emilie Gillet." in its
`LICENSE` file (the ported headers carry the years 2012 to 2014).

The polynomial fits (sine, cosine, 2^x) and the per-block structure are this port's own.

## Not included

No firmware, no assembler binary and no third-party source file is included. The 384 shim words at
the start of the body are not built from this source set; see `README.md`. The line assembler and
the licences of its upstream dependencies: `tools/dspvoice/toolchain` (UPSTREAM.md, NOTICES.md).
