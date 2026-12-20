# Arrhythmia: the formant, Rings and 303 engines

Applies to Arrhythmia 0.3.3, firmware build 7474, with `formant.dse` 1.0.0 and `rings.dse` 1.2.2. The changes since
0.3.2 are in the [changelog](../../changelog.md). Known limitations of 0.3.2: see the
[0.3.2 release notes](../../RELEASE-NOTES-0.3.2.md).

Pluggable engines load on track 8. The 0.3.3 release has four engine files. The FM engine is described in
[synth.md](synth.md). This page describes the formant, Rings and 303 engines.

| File | Engine | Sounds | Voices |
|---|---|---|---|
| `fm.dse` 3.0.1 | FM synth ([synth.md](synth.md)) | 64 | 4 |
| `formant.dse` 1.0.0 | formant: a voice that sings vowels | 16, on page 2 of the Sample view | 4 |
| `rings.dse` 1.2.2 | Rings: struck and plucked resonators | 9, on page 2 of the Sample view | 4 |
| `303.dse` 1.0.0 | 303: a bass line synth with accent and slide | 16 presets, on page 2 of the Sample view | 1 |

## Change the engine of a pack

The engines must be on the card first: the [setup](https://llcoolkm.github.io/arrhythmia/web/setup.html) loads them ([install.md](install.md#add-the-engines)).
The setup also selects an engine for each pack (step 6). To change it later, use the loader:

1. Connect the unit by USB. Open the [loader](https://llcoolkm.github.io/arrhythmia/web/loader.html) in Chrome.
2. Click **Connect MIDI**, then **Scan card**.
3. Click the pack in the grid (its folder name, for example `05_Keys`).
4. Choose the engine, or **Samples**. Click **Save choice**.
5. On the unit, save your project. Then load the pack again: **Shift + Projects**, the pad of the pack, **Play**.

Track 8 now plays the engine. One pack plays one engine. The unit has no engine menu.

With a card reader, copy the file into the folder `engines` of the card. Write the file name, for example
`rings.dse`, as the one line of the pack's `engine.cfg`, or of `engines/default.cfg`
([Engines](synth.md#engines-on-track-8)). One pack plays one engine. Use another pack for another engine.

## Controls of every engine

* **Sample view.** The engine sets its pads. Down and Up change the page when the engine has more than one page. An engine has one page for every 16 sounds,
  at most 8 pages.
* **Step tools.** An engine file of format minor 2 (firmware build 7466 and later) can put the Accent and Slide tools
  on pads of the Sample view. Hold a tool pad and tap steps: a step with a note gets accent (velocity 127, or 96 when
  it has it) or slide (a longer gate, or gate 6 when it slides). While you hold the pad, the step pads show the steps
  that have the property. Of the files of this guide, only `303.dse` declares the tools. No unit has run a step tool
  yet ([Step tools at format minor 2](engines-dev.md#step-tools-at-format-minor-2)).
* **Macros 1 to 8.** The main controls of the engine. MIDI CC 21 to 28 and parameter locks operate on them,
  as with FM.
* **Shift + Track 8.** Page 1 is the engine page. Page 2 is the scales and page 3 the arpeggiator. Pages 2 and 3 are
  the same for every engine and belong to the project ([The synth page](synth.md#the-synth-page)).
* **Engine page.** Knob 5 is dark. A dark knob has no function. The pads of the engine page are dark: the choices of
  these engines are in the Sample view. An engine file of format minor 2 (firmware build 7448 and later) can use all
  eight knobs of the page; the formant and Rings files are minor 1 and keep the layout of their tables. `303.dse` is
  minor 2 and uses knobs 1 to 4
  ([Engine page knobs at format minor 2](engines-dev.md#engine-page-knobs-at-format-minor-2)).
* **Tune.** The Tune of the FM page does not apply to these engines. From firmware build 7448 they play at the
  neutral tune, also in a project that holds an off-centre FM Tune. Firmware 0.3.2 applies that Tune to every engine.
  This is not yet verified on a unit.
* **Clear + knob** resets a knob to its default where it has one.
* Chords, notes per press and poly are FM controls. Formant and Rings play one voice per note, up to 4 voices. The
  303 plays one note at a time.
  Sequencer steps overlap (release tails too, and more steps with a longer gate). A module note is no longer cut by a sequencer step.
* The project saves the values.

## Formant

A voice that sings vowels. Each note plays a buzz or breath source through the vowel formants of a male, female or
child voice. The vowel can move during the note.

### Sample view

| Page | Row 3 | Row 4 |
|---|---|---|
| 1 | voice: sound, male, female, child | vowel: sound, a, e, i, o, u |
| 2 | sounds 1 to 8 | sounds 9 to 16 |

* **Sound** on page 1 follows the voice or the vowel of the selected sound. Any other pad sets the voice or the
  vowel for every sound.
* A voice or vowel pad plays no note.
* A sound pad on page 2 selects the sound and plays it.

| Sound | Name | Sound | Name |
|---|---|---|---|
| 1 | Choir Ah | 9 | Whisper |
| 2 | Choir Oo | 10 | Robot |
| 3 | Monk Om | 11 | Throat |
| 4 | Tenor Ee | 12 | Wah Pad |
| 5 | Soprano Oh | 13 | Kids Choir |
| 6 | Vowel Lead | 14 | Ghost |
| 7 | Talk Bass | 15 | Vowel Pluck |
| 8 | Yoi Sweep | 16 | Giant |

### Macros

| Macro | Control |
|---|---|
| 1 | morph: moves the vowel through a, e, i, o, u |
| 2 | attack |
| 3 | decay |
| 4 | sustain |
| 5 | release |
| 6 | formant shift: up to 12 semitones down or up |
| 7 | bandwidth: narrow to wide formants |
| 8 | breath: noise in the source |

* At 64, every macro plays the sound as designed. The default of each macro is 64.
* Attack, decay and release move the time from the sound's own value.

### Engine page

| Knob | Control |
|---|---|
| 1 | vibrato rate |
| 2 | vibrato depth |
| 3 | vibrato delay |
| 4 | drift: slow random pitch movement |
| 5 | none; dark |
| 6 | buzz: the source from smooth to buzzy |
| 7 | morph amount: how far the vowel moves during the note, in both directions |
| 8 | morph decay: how fast the vowel moves |

## Rings

Resonators that you strike or pluck. The models are ports of the resonators of Mutable Instruments Rings by Emilie
Gillet, MIT licence ([notice](#notice-for-the-rings-port)). Set the model and the exciter with the pads or with a
sound, then set the macros.

### Sample view

From `rings.dse` 1.2.0, Rings has two pages. Version 1.0.0 has page 1 only, with three pads in each row and no Sound
pad.

| Page | Row 3 | Row 4 |
|---|---|---|
| 1 | model: modal, sympathetic, string, sound | exciter: auto, strike, pluck, sound |
| 2 | sounds 1 to 8 | sound 9 |

* **Modal:** a bank of resonators, from a harmonic tone to a bell.
* **Sympathetic:** the played string and a second string that rings along with it.
* **String:** one string.
* **Auto** strikes the modal model and plucks the string models.
* **Sound** on page 1 follows the model or the exciter of the selected sound. Any other pad sets the model or the
  exciter for every sound. A new project starts with both rows at Sound.
* A model or exciter pad plays a short test note.
* A sound pad on page 2 selects the sound and plays it.
* A new model applies from the next note. Sounding notes keep their model and ring on.
* The other pads are dark.

Each sound is one model with one exciter. The loader shows short names: Symp is sympathetic, Str is string.

| Sound | Name | Model | Exciter |
|---|---|---|---|
| 1 | Modal auto | modal | auto |
| 2 | Modal strike | modal | strike |
| 3 | Modal pluck | modal | pluck |
| 4 | Symp auto | sympathetic | auto |
| 5 | Symp strike | sympathetic | strike |
| 6 | Symp pluck | sympathetic | pluck |
| 7 | Str auto | string | auto |
| 8 | Str strike | string | strike |
| 9 | Str pluck | string | pluck |

* With both rows at Sound, sounds 1 and 2 sound the same, and sounds 7 and 9 sound the same. Auto strikes modal and
  plucks the strings.

### A model per step

Each step can play its own sound, so one track plays several models, as several instruments.

1. On page 1, set the model row and the exciter row to Sound.
2. On page 2, hold a sound pad and tap a step, or the reverse. A sound pad press during a recording does not store
   the sound.
3. Play the pattern. Each step plays the model and the exciter of its sound.

* Up to four notes sound at the same time. A note keeps its model while later steps play other models.
* With the model row on modal, sympathetic or string, every step plays that model. The sounds then set only the
  exciter, if the exciter row is at Sound.
* In a project saved with an earlier Rings, the rows can keep their old model and exciter. Tap Sound in both rows to
  use the sounds.
* Not yet verified on a unit. The emulator shows each note on its own model.

### Macros

| Macro | Control | Default |
|---|---|---|
| 1 | structure: the stretch of the partials (modal), the interval of the second string (sympathetic), the stiffness (string) | 64 |
| 2 | brightness | 64 |
| 3 | damping: from a short thud to a long ring | 64 |
| 4 | position: where the resonator is struck | 64 |
| 5 | release: the decay after the note ends | 64 |
| 6 | velocity: how much the velocity changes level and brightness | 64 |
| 7 | tone: the brightness of the exciter | 64 |
| 8 | drone: the pitch of the second string of the sympathetic model; no effect in the other models | 36 |

### Engine page

| Knob | Control |
|---|---|
| 1 to 5 | none; dark |
| 6 | vibrato depth |
| 7 | vibrato rate |
| 8 | drive: from clean to saturated |

## 303

A bass line synth in the style of the Roland TB-303, for acid lines. One oscillator blends saw and square into a
four-pole filter, with a filter envelope, accent and slide. The filter, the envelope laws, the accent and the slide are
a port of Open303 by Robin Schmidt, MIT licence ([notice](#notice-for-the-303-port)). The engine plays one note at a
time.

The loader catalogue lists `303.dse` 1.0.0: km, built on Open303 by Robin Schmidt, MIT. Install it and select it for a
pack as in [Change the engine of a pack](#change-the-engine-of-a-pack). The file is format minor 2 with step tools,
so it needs firmware build 7466 or later. The loader does not offer it to older firmware. Firmware 0.3.2 and build 7448
refuse it, and the pack plays samples.

### Sample view

| Page | Row 3 | Row 4 |
|---|---|---|
| 1 | Accent (red), Slide (cyan) | transpose: -12, -7, -5, 0, +3, +5, +7, +12 semitones (yellow) |
| 2 | presets 1 to 8 | presets 9 to 16 |

* **Accent** and **Slide** are the step tools ([Controls of every engine](#controls-of-every-engine)). Hold the pad
  and tap steps with a note. Accent sets the velocity to 127, or to 96 when the step has accent. Slide lengthens the
  gate into the next step, or sets gate 6 when the step slides. While you hold the pad, the step pads show the notes
  that have accent or slide: bright with, dim without, dark for no note.
* **Transpose** moves the whole line. The pad of the current value is bright, the others are dim. The fourth pad (0)
  is the default. The transpose applies from the next note. It is not a step value and cannot be locked.
* A preset pad on page 2 selects the preset and plays it. A preset applies from the next note.
* Preset per step: hold a preset pad and tap a step, or hold a step and tap a preset pad
  ([synth.md](synth.md#choosing-a-sound-the-sample-view)).

| Preset | Name | Preset | Name |
|---|---|---|---|
| 1 | Classic Acid | 9 | Zap |
| 2 | Squelch | 10 | Pluck |
| 3 | Deep Sub | 11 | Fat Drive |
| 4 | Hollow Sqr | 12 | Long Glide |
| 5 | Rubber | 13 | Reso Drone |
| 6 | Screamer | 14 | Bright Saw |
| 7 | Dark Roller | 15 | Wide Square |
| 8 | Open Lead | 16 | Hard Acid |

A new project starts on preset 1, Classic Acid.

### Accent and slide

* **Accent.** A note with a velocity of 100 or more is accented: a step or a hard pad hit. The threshold is fixed.
  An accented note is louder and brighter (macro 5 sets how much). Its filter envelope decays in 200 ms, whatever
  macro 4 says. Its release after the note ends is 50 ms instead of 1 ms.
* **Slide.** A step slides when its gate runs into the next step: gate 7 or more at 1/16. The pitch glides to the new
  note. The new note has no new attack: the filter and amplitude envelopes keep running. A step at gate 6 ends at the
  start of the next step and does not slide.
* Accent and slide are ordinary step values. They show in the Velocity and Gate views. Copy and save keep them.
* The step tools act on the visible half, steps 1 to 16 or 17 to 32.

### Macros

| Macro | Control | Range |
|---|---|---|
| 1 | cutoff: the filter frequency before the envelope | about 310 Hz to 2.4 kHz |
| 2 | resonance: the peak at the cutoff; the filter does not self-oscillate | 0 to 127 |
| 3 | env mod: how far the filter envelope opens the cutoff | 0 to 100 % |
| 4 | decay: the decay of the filter envelope; accented notes always 200 ms | 200 ms to 2 s |
| 5 | accent: how much louder and brighter an accented note is | 0 to 100 % |
| 6 | waveform: saw to square | 0 saw, 127 square |
| 7 | drive: gain into a soft saturator | 0 to +24 dB |
| 8 | slide time: how long the glide into a sliding note takes | about 10 ms to 360 ms |

* At 64, every macro plays the preset as designed. The default of each macro is 64. 0 and 127 are the ends of the
  range for every preset.
* Decay and accent apply from the next note. The other macros also change a note that sounds.
* A level makeup in the engine keeps the rise from drive 64 to 127 at 4 dB or less.
* The ranges are design values. They are not measured on the unit.

### Engine page

| Knob | Control | Default |
|---|---|---|
| 1 | tune: one semitone down (0) to one semitone up (127) | 64 |
| 2 | accent build-up: how the cutoff builds over a run of accents | 19 |
| 3 | accent sweep: how fast the filter opens on an accented note | 64 |
| 4 | amp decay: how fast a held note fades; from the next note | 64 |
| 5 to 8 | none; dark | |

* **Knob 3** sets how fast the cutoff of an accented note rises while you hold it. At 64 it takes 15 ms, as in
  Open303. Turn left for a snappier accent (about 4 ms at 0). Turn right for a slower swell (about 60 ms at 127).
* **Knob 2** sets how fast that accent boost falls back between accents, as a multiple of the knob 3 time: 0.7 times
  at 0, 1 time at 19, about 6 times at 127. At the default 19 the boost falls as fast as it rises, as in Open303, and
  every accent opens the filter by the same amount. Turn right and part of the boost is still there at the next
  accent, so the cutoff climbs over a run of accents.
* Knobs 2 and 3 change accented notes only. Notes without accent sound the same at any setting.
* **Knob 4** sets the fade of a held note. At 64 the level falls to about a third in 1.2 s. At 0 it does so in about
  0.15 s, at 127 in about 10 s. Hold a long note to hear it.
* Knobs 2 and 3 and the step tools are not yet verified on a unit. The emulator shows the effect of knobs 2 and 3 on
  accented notes.

## Levels

Unit measurements of the 0.3.2 engine files are in the [0.3.2 release notes](../../RELEASE-NOTES-0.3.2.md#engine-files).
No unit levels of the 0.3.3 engine files are recorded. Set the balance with the mixer level of track 8.

## Notice for the Rings port

`rings.dse` contains a port of algorithms, tables and coefficients of the Rings module firmware by Mutable
Instruments (repository `pichenettes/eurorack`, directory
`rings/`). The port is DSP56300 fixed-point code. It copies no C++ source. The DSP source of the port is in
[tools/dspvoice300rings](../../tools/dspvoice300rings/README.md).
The Rings engine itself is MIT licensed, copyright 2026 km.

The ported parts, by upstream file:

* `rings/dsp/resonator.cc`: the modal resonator bank (partial stretch from the stiffness table, Q from
  500 x 10^(4 x damping), the brightness loss, the position amplitudes of the cosine oscillator).
* `rings/dsp/string.cc`: the string with its damping FIR and IIR, delay compensation, dispersion all-pass, curved
  bridge, dispersion noise and pickup comb.
* `rings/dsp/part.cc`: the model gains, the sympathetic string notes, the per-string LFO rates, and the internal
  strike exciter with its low-pass.
* `rings/dsp/plucker.h`: the plucker.
* `rings/dsp/limiter.h`: the output limiter.
* `rings/resources/lookup_tables.py`: the stiffness table and the SVF shift relation.

It also ports approximations of `stmlib` (repository `pichenettes/stmlib`): `dsp/filter.h` (the fast and dirty filter tangents, stored as ratio
tables, and the state-variable filter), `dsp/delay_line.h` (Hermite interpolation) and `dsp/dsp.h` (the soft limiter).
`stmlib` has the same MIT text under "Copyright 2012 Emilie Gillet." in its LICENSE file; the ported headers carry the
years 2012 to 2014.

The polynomial fits (sine, cosine, 2^x) and the per-block structure are the port's own. No third-party source file is
included.

The licence of Rings:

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

## Notice for the 303 port

`303.dse` contains a port of the method of Open303 by Robin Schmidt (repository `RobinSchmidt/Open303`, directory
`Source/DSPCode/`). The port is DSP56300 fixed-point code. The source was read; no code is copied, and no Open303
source file is included. The DSP source of the port is in [tools/dspvoice303](../../tools/dspvoice303/README.md).
The 303 engine itself is MIT licensed, copyright 2026 km.

The ported parts, by upstream file:

* `rosic_TeeBeeFilter.cpp` (the TB_303 mode): the four-pole filter recurrence, the polynomials of `b0` and of the
  feedback gain `k` against the cutoff, and the highpass of 150 Hz in the feedback path.
* `rosic_Open303.cpp`: the cutoff range of the knob, the envelope modulation law with its constants, the structure of
  the accent (the cutoff boost with the filter smoother, the amplitude boost, the sweep over consecutive accents) and of
  the slide (a tied note glides without a retrigger), and the cutoffs of the highpass before the filter (44.486 Hz)
  and after it (24.167 Hz).
* `rosic_MipMappedWaveTable.cpp`: the constants of the tanh shaper of the square wave.

The port also takes from Open303: the coefficients of its decimation lowpass, its allpass, notch and amplitude
declicker filters with their frequencies, and its envelope and slide laws.

The oscillator, the envelopes in block form, the pitch slide, the accent build-up and sweep knobs, the tune, transpose,
amplitude decay and drive controls, the saturator, the 16 presets and the note handling are the engine's own.

The licence of Open303:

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
