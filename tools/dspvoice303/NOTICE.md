# Notices

Own program, MIT licensed, copyright 2026 km (see `tools/dspvoice/LICENSE`). The engine is called "303".

## Ported method of Open303

`engine.asm` and `tables.py` port the method of Open303 by Robin Schmidt (repository
`RobinSchmidt/Open303`, directory `Source/DSPCode/`) to DSP56300 24-bit fixed-point assembly. The source was read;
no code is copied, and no Open303 source file is included. The algorithms, polynomials and constants below are taken
from it.

* `rosic_TeeBeeFilter.cpp` (the TB_303 mode): the four-pole filter recurrence, the polynomials of `b0` and of the
  feedback gain `k` against the cutoff, and the highpass of 150 Hz in the feedback path.
* `rosic_Open303.cpp`: the cutoff range of the knob (about 313.8 to 2,394.4 Hz), the envelope modulation law (the
  offset and the scaler at a low and a high cutoff, with their constants), the structure of the accent (the cutoff
  boost with the filter smoother, the amplitude boost, the sweep that builds over consecutive accents) and of the
  slide (a tied note glides without a retrigger), and the cutoffs of the highpass before the filter (44.486 Hz) and
  after it (24.167 Hz).
* `rosic_MipMappedWaveTable.cpp`: the constants of the tanh shaper of the square wave (36.9 dB and the offset 4.37).

Its licence:

    The Open303 source code is released under the terms of the MIT license:

    The MIT License

    Copyright (c) 2009 Robin Schmidt (www.rs-met.com)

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

## Own work

The oscillator (PolyBLEP at both hard edges, four times oversampled, with the saw and square blend), the double
precision ladder states, the envelopes in block form, the slide in the pitch domain, the accent build-up, the note
state machine and the queue handling, the tabulation of the coefficients against the cutoff on a 1/16 octave grid with
their linear ramp across the block, the knob laws (tune, transpose, amplitude decay, drive, accent and sweep), the
16 sounds, the saturator, and the packaging. The queue, the ready header and the initialization follow
the FM 2.0 port (`tools/dspvoice300fm/engine.asm`) through the formant engine, both own work.

The port also takes from Open303, read from its source: the coefficients of its decimation lowpass (factored here
into six biquads), its allpass, notch and amplitude declicker filters with their frequencies, its feedback gain
polynomial as is, and its envelope and slide laws.

## Not included

No firmware, no assembler binary and no third-party source file is included. The 384 shim words at the start of the
body are not built from this source set; see `README.md`. The line assembler and the licences of its upstream
dependencies: `tools/dspvoice/toolchain` (UPSTREAM.md, NOTICES.md).
