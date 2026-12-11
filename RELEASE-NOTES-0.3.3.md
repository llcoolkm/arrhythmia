# Arrhythmia 0.3.3 release notes

Arrhythmia is custom firmware for the Novation Circuit Rhythm. It ships as a patcher: you apply it to your own
copy of the official firmware file on your own computer, then send the result to the unit. No Novation firmware is
included.

Arrhythmia is not affiliated with or endorsed by Novation or Focusrite. The device name says only which hardware this
is for.

0.3.3 builds on 0.3.2. The firmware build is 7474. The release has four engine files for track 8: FM, formant, Rings
and the new 303 engine. The FM engine file `fm.dse` 3.0.1 adds a sound page and 64 sounds. Engine files of format
minor 2 can use all eight knobs of the engine page and can put the step tools Accent and Slide in the Sample view.
The release adds the Pong module.

## Changes since 0.3.2

### New

* **Setup page.** A web page, [setup](https://llcoolkm.github.io/arrhythmia/web/setup.html), installs the firmware, loads
  the engines and modules onto the microSD card and selects an engine for each pack, one step after another. The
  installer and the loader stay for single tasks.
* **FM sound page and 64 sounds.** `fm.dse` 3.0.1 has 64 factory sounds. Shift + Track 8 opens a sound page for the
  FM engine. Its sets are OP1 to OP4 and VOICE. The knobs of an operator set are level, attack, decay, sustain,
  release, ratio whole part, ratio fine part and detune. The knobs of the voice set are feedback, velocity to
  brightness, LFO rate, LFO depth and LFO delay. The pads set velocity sensitivity and key scaling per operator, and
  the algorithm, the LFO wave and the three LFO destinations of the voice. PLAY plays the sound. A project keeps up
  to seven shaped sounds. The project saves them and loads them again
  ([FM shaped sounds](docs/user/engines-dev.md#fm-shaped-sounds)).
* **Knob travel and lights on the sound page.** Every knob of the sound page has the travel of a knob of 0 to 127. A
  knob with a short range takes 2, 4 or 8 counts for one value. The knob lights of the engine page, the config macros
  and the sound page follow the stock macro lights: at the lowest value about a tenth of the light stays on.
* **FM bank editor.** The page `web/bank.html` edits the 64 factory sounds of `fm.dse` 3.0.1 on your computer, with
  the sets and knobs of the sound page. It writes a new `fm.dse`. A sound saved there is in the bank for every
  project. The page has no MIDI, USB or device access
  ([FM bank editor](docs/user/engines-dev.md#fm-bank-editor)).
* **The 303 engine.** `303.dse` 1.0.0 is a new engine file for track 8. It plays one note at a time. Its 16 stored
  sounds are presets. It uses the step tools Accent and Slide. The engine is built on Open303 by Robin Schmidt, MIT
  licence.
* **Step tools.** An engine file of format minor 2 can put the tools Accent and Slide on pads of the Sample view
  (firmware build 7466 and later). Hold a tool pad and tap steps. Accent sets the velocity of a step to 127, or to 96
  when the step has accent. Slide lengthens the gate so that the note is held into the next step, or sets gate 6
  when the step slides. While you hold the pad, the step pads show which steps have the property
  ([Sample view](docs/user/synth.md#choosing-a-sound-the-sample-view),
  [Step tools at format minor 2](docs/user/engines-dev.md#step-tools-at-format-minor-2)).
* **Eight knobs on the engine page.** An engine file of format minor 2 can use all eight knobs of the engine page
  (firmware build 7448 and later). Knobs 5 to 8 are saved in the project in a new record. The record of knobs 1 to 4
  and the pads does not change, so 0.3.2 still reads it
  ([Engine page knobs at format minor 2](docs/user/engines-dev.md#engine-page-knobs-at-format-minor-2)).
* **Rings 1.2.2.** `rings.dse` 1.2.2 has 9 sounds on page 2 of the Sample view. Each sound is one model with one
  exciter. The model row and the exciter row on page 1 have a fourth pad, Sound. At Sound, the row follows the
  selected sound. Each step can play its own sound, so one track can play several models
  ([Rings](docs/user/engines.md#rings)). The output level is 8 dB lower than in the 1.2.0 test file, which was
  much louder than the sample tracks.
  On 2026-12-11, 1.2.2 replaced 1.2.1 in this release: the modal model decays at the rate of the original Rings. In
  1.2.1, each modal note rang twice as long as on Rings.
* **Pong module.** `19pong.mod` is a Pong game for one or two players, on pad 19 of the picker. A hit plays a note
  ([Pong](docs/user/modules.md#pong-pad-19)).
* **Engine files above 15,360 bytes over USB.** The loader writes a file above 15,360 bytes, such as `fm.dse` 3.0.1,
  in parts. This needs firmware build 7442 or later. On an older build, use a card reader.
* **Loader catalogue.** The loader lists the four engine files of this release. The catalogue applies the same
  firmware build gates as the loader and `tools/module.py`.
* **Note order.** The order of note commands to a lane is stated as four guarantees, N1 to N4
  ([Note order](docs/user/engines-dev.md#note-order)). There is no change on the wire.

### Changed behaviour

* **Tune applies to FM only.** The Tune of the FM page applies to the FM engine only. Every other engine plays at the
  neutral tune (64), also in a project that holds an off-centre FM Tune. Firmware 0.3.2 applies that Tune to every
  engine.
* **The engine is named FM.** User texts, the loader and the bank editor name the engine FM.
* **Firmware 0.3.2 and format minor 2.** Firmware 0.3.2 refuses a file of format minor 2 at check 1. The pack then
  plays samples.
* **Install gates.** The loader and `tools/module.py` refuse a format minor 2 file on firmware below build 7448, a
  file with step tools or FM shaped sounds below build 7466, and every engine file below build 7400. When no unit is
  connected, the checks use the released minimum build.

### Fixed

* **Sound per step on track 8 with an engine.** In 0.3.2, for an engine with sound pads, a step stored no sound.
  Both gestures now store the sound of the step: hold a sound pad and tap a step, or hold a step and tap a sound pad.
  This applies to FM, formant, Rings 1.2.0 and the 303.
* **Startup animation.** While the unit loads the pack at power-on, the pads again show the heartbeat line over the
  load progress, and loaded pads are dim green, as in 0.2.1. Firmware 0.3.1 and 0.3.2 did not show it. A pack change
  and a SysEx transfer after power-on keep the normal progress display.
* **FM Tune on other engines.** In 0.3.2, a project with an off-centre FM Tune played every other engine detuned.
  Other engines now play at the neutral tune.
* **Rings.** `rings.dse` 1.0.0 had three defects. The modal model at a low structure gave a steady tone at about
  24 kHz. The string model played about two semitones sharp at the default structure. The string and sympathetic
  models were almost silent at the two ends of the position. Rings 1.1.0 and later remove the 24 kHz tone, play the
  string at the correct pitch, and keep the position ends audible. The pitch and position fixes differ from
  Mutable Instruments Rings on purpose. These fixes are measured offline only ([test status](#test-status)).

## Upgrade notes

* Update the firmware first, then the engine files. The loader and `tools/module.py` refuse every engine file on
  firmware below build 7400.
* This release ships `fm.dse` 3.0.1. It is format minor 2 and needs firmware build 7466 or later. Firmware 0.3.2
  refuses it at check 1 and the pack plays samples.
* `303.dse` 1.0.0 is format minor 2 with step tools and needs firmware build 7466 or later.
* `formant.dse` 1.0.0 is unchanged from 0.3.2.
* Replace `rings.dse` 1.0.0 with 1.2.2. In a project saved with an earlier Rings, the model row and the exciter row
  can keep their old model and exciter. Tap Sound in both rows to use the sounds.
* `fm.dse` 3.0.1 is 25,600 bytes. The loader writes it over USB in parts on firmware build 7442 and later. On an
  older build, use a card reader.
* A project saved by 0.3.3 opens on 0.3.2. Firmware 0.3.2 ignores the shaped sounds and knobs 5 to 8.
* Install revision 11 of `10euclid.mod`. An older revision plays on build 7474, but Rec and Clear do not write
  ([Euclid](docs/user/euclid.md)).

## Engine files

| File | Engine | Class | Version | Format minor | Voices | Size (bytes) | SHA-256 |
|---|---|---|---|---|---|---|---|
| `fm.dse` | FM | 1 | 3.0.1 | 2 | 4 | 25,600 | `6d83414f68218cba2c271a97bb8ea857b114cbb957c4df4f589e1d6250522ce9` |
| `formant.dse` | formant | 6 | 1.0.0 | 1 | 4 | 13,037 | `3d4c45bf4018309154d4d2fc72d80615b136c419ad2840c0635464f42017beab` |
| `rings.dse` | Rings | 5 | 1.2.2 | 1 | 4 | 15,347 | `c264bad645c457ae8cf3e4670eca3063ab2044e61c72d1070f064b9506ef1849` |
| `303.dse` | 303 | 3 | 1.0.0 | 2 | 1 | 14,893 | `d3049668c2c92ff8123ea0dd04fbcca76280d5fb52b36460f84dba5df83ae93a` |

* All four files are by km, MIT licence. `303.dse` is built on Open303 by Robin Schmidt, MIT licence.
* `rings.dse` ports the resonators of Mutable Instruments Rings under the MIT licence. The notice is in
  [the engines guide](docs/user/engines.md#notice-for-the-rings-port).
* Engine class 2 is reserved.
* **Levels.** No unit level measurements of the engine files of this release are recorded.

## What an engine author gets

The page [engines for developers](docs/user/engines-dev.md) is the contract. 0.3.3 adds format minor 2:

| Item | Value |
|---|---|
| format minor (header bytes 6 and 7) | 2: read by firmware build 7448 and later; 3 and above refused |
| engine page knobs | kind 4 records on surface 2: sources 17 to 20 for knobs 1 to 4, 22 to 25 for knobs 5 to 8 (check 23, build 7448) |
| step tools | kind 7 records on surface 1: Accent (0) and Slide (1) (check 24, build 7466); a tool counts as a choice, so a file with a tool has 16 sound slots at most |
| FM shaped sounds | sound descriptor (kind 7 on surface 0), set records (kinds 8 to 11 on surface 2), page hues (kind 12 on surface 1), FM class 1, queue ABI 0x302 with QUERY q 4 (checks 25 and 26, build 7466) |
| note order | guarantees N1 to N4 |

* `tools/engine_file.py minor2` and `ui3 --minor 2` write format minor 2.
* A minor 2 file with a step tool record needs build 7466. Build 7448 refuses it at check 17.

## Modules

The release has 11 module files. Pong is new. `10euclid.mod` is at revision 11: only its list of builds is new, and
it enables Rec and Clear on build 7474. The module logic is unchanged.

| File | Size (bytes) | SHA-256 |
|---|---|---|
| `01life.mod` | 3,148 | `5afda39947642c887b7d746328d4b84e823a4647598677b92d5e6fdc8176ae21` |
| `02rain.mod` | 3,036 | `52bb93a6ba80d3570435bb503d67d5d9fb88806d93f9ae28a44c07202bde4c59` |
| `03balls.mod` | 3,164 | `944c2bb7da3bb0f76e707704a2fd875875d35abf08f2c80252814bf978092f14` |
| `04stars.mod` | 164 | `fe63caa0e36500b0150f9580ca356e36dbdd5f31ecfe522f26206b58f56c5c27` |
| `05lights.mod` | 1,788 | `08c028a9c067f00ba59a3df0933b3690b002e540f87c5827c5a479a8049f7a8e` |
| `09paint.mod` | 1,612 | `c10fb6bf9a4462475171e47ee6c02c853a1dee8b8cc1e03f784003d770e08a28` |
| `10euclid.mod` | 12,520 | `39c06341b4578e179f120b37fe426957e47364f8bb8c504a829897d534cd211a` |
| `11pulse.mod` | 1,472 | `f94e225811cba83505cec20f74663ebe318997942356291d7a736a853369552a` |
| `17snake.mod` | 2,300 | `5cd832b88e0f1d02b282b7ee430778e96b26fab194c981917ee8a0484a410c40` |
| `18mole.mod` | 1,864 | `feaa70a5e5ccb1c22295315a911dfab7c7df76583969fa52182a4065d9a3133d` |
| `19pong.mod` | 3,696 | `d3ea4b32807bc196e24810af04f28c95fd64602c3ac6c717e39f29343a202ee8` |

## Known limitations

* **Live record does not store a sound per step.** With an engine on track 8, a sound pad press during a recording
  does not store the sound on the step. Use one of the two gestures above. A fix is planned for 0.3.4.
* **Seven shaped sounds per project.** A project keeps at most seven shaped FM sounds. An eighth is refused. With all
  seven slots used, the sound page of an unshaped sound shows no knob lights and no fields.
* **Shaped sounds under steady pad presses.** A shaped sound that is still loading waits while the pads send four or
  more entries on every pass of the main loop. This is more than the engine takes.
* **FM bank editor.** It cannot import a shaped sound from a project backup, and it cannot rename a sound.
* **MIDI out with the same pitch from two sources.** When the same pitch comes from two sources, for example a pad and
  MIDI in, MIDI out can send two note-ons and one note-off. A note can then hang on external gear. It is not known
  whether the stock firmware does the same.
* **An engine runs with full access to the sound processor.** A faulty engine can stop the DSP. Rec then blinks
  white and only a power cycle recovers the unit ([Rec blinks white](docs/user/install.md#rec-blinks-white)). Before the
  power cycle, set the pack to Samples with the loader, or the same engine loads again at power-on.
* All known limitations of [0.3.2](RELEASE-NOTES-0.3.2.md#known-limitations) and earlier that 0.3.3 does not change
  stay. 0.3.3 changes two of them: Euclid revision 11 writes on build 7474, and a file above 15,360 bytes installs
  over USB on build 7442 and later.

## Test status

The production build 7474 was installed on a unit with the installer: the install CRC passed, the build read back as
7474, and the fault report was clear. Each unit record below names its build.

**On a unit.**

* Test build 7475, built from the same source as 7474, passed the sound per step test by hand.
* On build 7474, the FM engine played by ear without clicks, dropouts or hanging notes. With `rings.dse` 1.2.0, the
  pitch was in tune and no tone above 20 kHz remained.
* On test build 7475 with `rings.dse` 1.2.0, a Rings model or exciter pad played a short test note.
* On build 7472, an earlier build of the 0.3.3 line, these were checked by hand: the startup animation, the envelope
  knobs of the sound page, the knob travel of the sound page, the knob lights at value 0, and the velocity of PLAY.
* An earlier candidate of `303.dse` was approved by ear on build 7472. The shipped 1.0.0 changes engine page knobs 2
  and 3. At their defaults, the emulator gives the same output as that candidate.
* On test build 7475, `fm.dse` 3.0.1 was written over USB in parts, read back, matched and loaded without a fault.
  A file from the FM bank editor, with sound 63 copied to slot 42, loaded the same way, and slot 42 then played the
  sound of slot 63.
* On test build 7475, `19pong.mod` of this release was written to the card, read back and played.

**Offline record.**

* The production image 7474 and its test build 7475 were built again from the release line. Both are byte for byte
  the same as the pinned images.
* The module tests of Euclid revision 11 pass against the 7474 image.
* The Rings fixes are measured in the emulator.
* Engine page knobs 2 and 3 of the 303 change accented notes in the emulator. Notes without accent do not change.

**Pending.**

* The production build 7474 on a unit.
* The step tools. No unit has run a step tool yet.
* Knobs 2 and 3 of the 303 engine page on a unit.
* The Rings fixes on a unit, and a model per step on Rings.
* The neutral tune of engines other than FM.
* Euclid Rec and Clear with revision 11 on build 7474.
* Unit levels of the four engine files.
* The release run of the test sets for 0.3.3.

## Install

Use the [setup](https://llcoolkm.github.io/arrhythmia/web/setup.html): it does all the steps below. To do them one at a
time: [install guide](docs/user/install.md).

1. Install arrhythmia-firmware with the installer page. The page shows build 7474.
2. Open the [loader](https://llcoolkm.github.io/arrhythmia/web/loader.html).
3. Under **Engines**, select **Scan card**.
4. Replace `fm.dse` with 3.0.1 of this release. Replace `rings.dse` with 1.2.2. Add the other engine files if you
   want them.
5. Under **Modules**, update `10euclid.mod` to revision 11. Add `19pong.mod` if you want it.
6. Save project edits on the unit.
7. Load a pack that selects an engine in the stock Packs view.

| Build | Number | Version query (SysEx `70`) ends | Bootloader mode shows |
|---|---|---|---|
| arrhythmia-firmware | 7474 | `00 3A 32` | `74 74` |
| arrhythmia-devkit | 7228 | `00 38 3C` | `72 28` |

arrhythmia-devkit 7228 is unchanged from 0.1.0 and is not re-released; the 0.1.0 asset stays valid. The SHA-256 of
each patched `.syx`: arrhythmia-firmware `3462ac2d67f7c99ff23ddcb0cf3b9c243b5d05f03c07e08ed794221fa10f3663`,
arrhythmia-devkit `66e1872c45b742992bdead24ebcbaffb9634d13b0a2db36caf5f2d1e6dd8354d`. The release file is
`release/v0.3.3.json`. The files of the earlier releases stay in the repository as their record.

**Input:** the official Circuit Rhythm firmware 2.0.1, build 5706, SHA-256
`11d604a6b6bef0d41378da03718658c7fe9c959ac24e7fef6563796b9932afaf`. The installer and `tools/crpatch.py` refuse any
other file.

## Source

The published ARM sources are in `patches/src/` and the host tools in `tools/`. The release patch reproduces build 7474
from the official input:

    python3 -I tools/crpatch.py apply release/v0.3.3.json circuit-rhythm-5706.syx Arrhythmia-firmware-7474.syx --build firmware

## Licence

MIT (see [LICENSE](LICENSE)) for the Arrhythmia code and documents. Novation's firmware is not included and not
covered.
