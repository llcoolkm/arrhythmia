# Changelog

## 0.3.3 (not released)

Changes since 0.3.2. Firmware build 7448 and later (step tools and FM: build 7466 and later; the startup animation is part of 0.3.3); not yet verified on a unit.

### Added

* FM bank editor (`web/bank.html`): edits the 64 factory sounds of an FM engine file (fm.dse 3.0.1) with the five sets
  and eight knobs of the sound page and writes a new `fm.dse` with both CRCs recomputed, so a shaped sound enters the bank for every
  project. The page has no device access ([engines for developers](docs/user/engines-dev.md#fm-bank-editor)).
* FM shaped sounds (firmware build 7466): format minor 2 with the sound descriptor (kind 7 on surface 0), set
  records (kinds 8 to 11 on surface 2) and page hues (kind 12 on surface 1), engine ABI 0x302 with QUERY q 4, a
  sound page (Shift+Track 8 engine configuration) with up to seven shaped sounds per project, saved and loaded with
  the project and sent to the engine after every reset. The knobs of an operator set are level, attack, decay, sustain,
  release, ratio whole part, ratio fine part, detune (attack to release on knobs 2 to 5, as on the macro knobs). Checks 25 and 26 test the records (policy field
  `fm3_from_app_build`); every knob of the sound page has the travel of a knob of 0 to 127 (a short range takes 2, 4 or 8 counts a value; a change of set, another sound or leaving the page drops the counts that wait); each row of pads of a set has its own hue, and the three LFO destination switches have a row of their own; the knob lights of the engine page, the config macros and the sound page follow the stock macro lights (about a tenth lit at the lowest value, not dark); engine files above 15,360 bytes (the stage 2 file is 25,600 bytes) install over USB with the
  chunked writer. Not verified on a unit
  ([engines for developers](docs/user/engines-dev.md#fm-shaped-sounds)).
* Engine file format minor 2: the engine page has eight knobs. A kind 4 record on surface 2 names its knob by its
  source, 17 to 20 for knobs 1 to 4 and 22 to 25 for knobs 5 to 8, and check 23 tests the records
  ([engines for developers](docs/user/engines-dev.md#engine-page-knobs-at-format-minor-2)).
* Knobs 5 to 8 of the engine page are saved in the project (patch slot 7 of the project block, the EK record). The
  record of knobs 1 to 4 and the pads is unchanged, so 0.3.2 still reads it.
* `engine_file.py minor2` and `ui3 --minor 2` write format minor 2. The loader and `tools/module.py` refuse a minor 2
  file on firmware below build 7448.
* The public engine catalogue (`tools/engine_catalogue.py`, `web/engines/index.json`) lists format minor 2 files with the
  same firmware build gates as the loader and `tools/module.py` (`cre3_check.firmware_gates`: minor 2, FM shaped sounds, step tools,
  sound slots): a file the policy has no gate for is refused, `--app-build N` also refuses what a unit of build N would.
* Check 25 refuses a sound descriptor (kind 7 on surface 0) unless the file is engine class 1 at queue ABI 0x302 with the
  QUERY capability, as the firmware only runs FM shaped sounds then (`cre3.h`, `tools/cre3_check.py`, the loader).
* No unit known means the released minimum build (`minimum_app_build`) in `cre3_check.firmware_gates`:
  `tools/module.py engine-put --check` refuses a file that needs a later build (minor 2, FM shaped sounds, step tools, more than 32
  sound slots), as the loader does; a build below the minimum refuses every CRE3 file in both. The repository catalogue
  check without `--app-build` checks each row for `catalogue_app_build` of the policy (7474, the production build of
  0.3.3, the release that ships the catalogue): a row that needs a later build than that is refused. The field is
  not a gate: each unit is still checked for its own build. The loader checks the catalogue again for the build of a unit that connects (and again when it leaves), so a
  refusal made before a unit was known is not kept. `module.engine_check(..., static=True)` skips the build gates only.
* Step tools: format minor 2 admits kind 7 records on surface 1, the tools Accent (0) and Slide (1), from firmware
  build 7466 (policy field `step_tools_from_app_build`). Hold a tool pad in the Sample view of track 8 and tap steps:
  Accent sets the velocity of a step to 127 or 96, Slide sets the gate so that the step is held into the next step, or
  to 6. Check 24 tests the records; a tool counts as a choice, so a file with a tool has 16 sound slots at most. Build
  7448 refuses such a file at check 17. The loader and `tools/module.py` refuse it below build 7466
  ([engines for developers](docs/user/engines-dev.md#step-tools-at-format-minor-2)). No unit has run a step tool yet.
* For an engine file that declares the slide tool: two steps of the same pitch with an overhanging gate are one held
  note (no RELEASE, KILL or ONSET at the second step; MIDI out still retriggers), and live recording lengthens the
  recorded gate of a held note to at least the smallest sliding gate when the next note is pressed over it (files
  without chords). For a file with a step tool and without chords, holding a step and pressing a key in the Note
  view sets the note of the step and enters no step chord. Every other engine file plays and records as before. Three internal differences remain for
  them: the recorder clears bit 30 of the entry of each new recorded note, which the stock never reads; the player
  reads the file's tool records at each new step of track 8; the firmware stack grows by 16 bytes (pad hook) and 48
  bytes (frame hook).
* The order of note commands to a lane is stated as four guarantees, N1 to N4, with the words of an overlapping step
  ([Note order](docs/user/engines-dev.md#note-order)). No wire change.
* The startup animation is back. While the unit loads the pack at power-on, the pads show the
  heartbeat line over the load progress, and loaded pads are dim green, as in 0.2.1. Firmware 0.3.1 and 0.3.2 did not show it. A pack
  change and a SysEx transfer after power-on keep the normal progress display. Verified in emulation only, not on a unit.

### Changed

* `fm.dse` 3.0.1 is the final package of the 3.0.0 engine, with release metadata: name "FM", description "FM synth,
  4 operators, 4 voices, 64 sounds", 25,600 bytes. The 3.0.0 candidate file was never released. The engine words, the
  body CRC and the control records are those of the candidate; only the metadata and the version word changed. The
  version is raised so that a unit that holds the candidate is offered the final file (issue #199).
* `10euclid.mod` stays at revision 11; only its host clauses are new. Rec and Clear are enabled on the 0.3.3 firmware
  images, each identified by its label, host table and two stock code windows. The module logic is unchanged.
* The Tune of the FM page applies to the FM engine only. Other engines play at the neutral tune (issue #132).
  Firmware 0.3.2 detunes them in a project that holds an off-centre FM Tune.
* Firmware 0.3.2 refuses a format minor 2 file at check 1; the pack plays samples.
* FM (build 7466): a project whose block cannot be read unbinds every shaped sound the engine holds; Clear (knob or set) and
  Save send only the changed words while the engine holds the record, so a held note keeps its sound (no factory sound in
  between); a record is sent in pieces of at most four entries, each behind at most four entries already queued (the first piece of a
  record also waits until the engine has taken the last word of the record before it), so a note never waits behind more than one piece, a
  press on every pass no longer holds a record back, and the queue keeps its reserve of four entries (the changed words of a
  Clear or Save as well); a knob turned before the copy of the factory
  sound is complete survives a Save (the Save step shows a red blink and the knob waits) and is dropped if the page moves to
  another sound first; the engine page is shown when the
  FM page was in front and the engine is removed; a missing engine header at the start of an epoch is not read.
* FM (build 7466): Save no longer writes knob turns that were made on another sound into the sound being saved; those
  turns are dropped. A project that is still loading a sound record no longer stalls when a pad is pressed on every
  second or third pass: the first edit takes effect and a seven-record load completes. A sound record that waits behind
  steady pad presses is now sent as soon as the engine has taken the last word of the record before it, also after a long
  time of steady presses and also when a voice or an All Off is sent ahead of that word; before, it could wait without end
  when a press arrived every second to fourth pass at two or three Main passes per engine block. It still waits when
  presses of four or more entries arrive on every Main pass, which is more than the engine takes.
  A knob turn that is dropped, for example because the project is busy with a new sound or the page moved to another
  sound, gives the refusal blink again, as build 7458 did; a turn dropped while the page is not in front (the player
  left the page or entered a mode) gives no blink, so it no longer plays late on another page.

## 0.3.2

Changes since 0.3.1. Full installation details, test status and limitations are in the
[release notes](RELEASE-NOTES-0.3.2.md).

### Added

* Engine config declarations: header byte 27, config macros for sources 9 to 11 with a default and a knob colour,
  and for the FM class the allowed voice counts ([engines for developers](docs/user/engines-dev.md#engine-config-in-firmware-032)).
* One config page layout for every engine on Shift + Track 8: page 1 the engine, page 2 scales, page 3 arpeggiator.
* The engine page for engines other than FM: knobs 1 to 4 the engine controls, knob 5 dark, knobs 6 to 8 the
  declared macros; undeclared knobs are dark and have no function.
* The Sample view of track 8 shows the pads that the engine declares: formant its voice and vowel pads and 16
  sounds, Rings its model and exciter pads and no sounds. FM keeps its 32 sounds.
* New engine files besides `fm.dse`: `formant.dse` 1.0.0 (class 6) and `rings.dse` 1.0.0 (class 5).
* `rings.dse` ports the resonators of Mutable Instruments Rings under the MIT licence. The notice is in [the engines guide](docs/user/engines.md#notice-for-the-rings-port).
* Engine file format minor 1, declared stable. Firmware 0.3.2 reads minors 0 and 1 and refuses any other.
* `engine_file.py ui3` adds declarations to an engine file without a change to its DSP body. The checker and the
  loader accept the declarations.

### Changed

* Page 1 of the FM engine no longer has the minor or major pad. Scales are set on the scale page.
* Without an engine, Shift + Track 8 opens two pages: scales and the arpeggiator.
* Chords and poly are FM controls. Other engines play one voice per note.
* `fm.dse` 2.1.0, 15,329 bytes, format minor 0. It plays 6 dB louder than 2.0.0 (measured on a unit). The measured unit level
  of the released file is in the release notes.
* Firmware 0.3.1 refuses engine files with the new declarations. `fm.dse` 2.0.0 and 2.1.0 load on both.
* The loader and `tools/module.py` refuse to install any engine file on firmware below build 7400.
* arrhythmia-firmware is build 7400. Euclid needs revision 10 of `10euclid.mod` to write on 7400. Rec and Clear on a
  unit running 7400 are not yet tested.
* arrhythmia-devkit 7228 is unchanged and not re-released.

### Fixed

* FM page read-only on projects whose FM settings were saved by 0.2.x.
* Slow sequencer on the track 8 view with an engine that has its own pad page.
* Silence of the whole unit after a pack switch from the panel, about once in sixteen loads, in 0.3.1 and the
  unpublished test builds of 0.3.2. The fix is tested offline. Its check on a unit is pending.
* Knob turns on the engine pages: a left turn no longer jumps to the maximum.

## 0.3.1

Module update 2026-11-12: `10euclid.mod` revision 9 enables Euclid Rec and Clear on firmware build 7388 (they
worked on 7358 only). Install it with the loader or by copying it to the card.

Changes since 0.3.0. Full installation details, test status and limitations are in the
[release notes](RELEASE-NOTES-0.3.1.md).

### Added

* Engine ABI 3: a written, stable interface for track 8 engines ([engines for developers](docs/user/engines-dev.md)).
* General engine admission: every engine file that passes the checks loads; no list of approved engines.
* Engine-defined controls on the Sample view of track 8 and on synth page 4, saved per project.
* Cycle meter: refusal of a declaration of 0 or above the platform budget, overrun counts, and the largest block
  in `card engstatus`.
* Measured platform budget E of 65,626 DSP cycles per block for platform 1.
* Author rule: the instruction sequence restrictions of Appendix A of the DSP56300 Family Manual, with a listing check.
* FM engine `fm.dse` 2.0.0 for engine ABI 3, 15,346 bytes; it installs over USB. Its output equals FM 1.0.0 in the
  reference scenes in the emulator.

### Changed

* `fm.dse` 1.0.0 and other engine files for 0.3.0 are refused. Install `fm.dse` 2.0.0.
* FM ALL OFF keeps the control values.

## 0.3.0

Changes since 0.2.2. Full installation details, test status and limitations are in the
[release notes](RELEASE-NOTES-0.3.0.md).

### Added

* Optional track 8 engines from the microSD card. `engines/fm.dse` is the FM engine, version 1.0.0,
  independent of firmware 0.3.0. Per-pack `engine.cfg` selects an engine or samples; `engines/default.cfg`
  supplies the selection for packs without their own file and for the factory pack.
* FM feedback reaches 8x and changes sounding notes immediately with this release's engine.
* Track 8 arpeggiator on synth page 3: on/off, five modes, latch, six rates, one to three octaves and four gates.
  Settings are saved per project. It accepts pad, MIDI, module and sequencer notes and sends generated notes
  to MIDI out; it also runs at project tempo with transport stopped.
* Scale toggle for track 8 on synth page 2, row 1 pad 8, with either an engine or samples.
* Combined engine and module loader over USB. It lists actual pack folder names, saved selections, engine names,
  versions and current engine state. It installs, updates and removes engines and saves pack/default selections.
* Staged module assignments, custom module files, colour preview, reset to default modules, and a review of
  writes/deletions before applying them. Known published assignments can be upgraded, including 0.2.2 Euclid.
* Expanded Euclid: four rows up to 32 steps, accent and chance, paged four-row overview and one-row detail,
  side-button row toggles, up to 24 supported note choices, keyboard feedback and 16-pad velocity/accent bars.
* Euclid explicit Rec writes and Clear undo, target-pattern suppression including off rows, duplicate-target
  refusals, operation lights and brief completed-result feedback. Unknown outcomes stay indicated without
  automatic retry; Clear without an undo is inactive. Keep stock Record off before opening Euclid for writing:
  Clear undoes only the last explicit Rec write, not earlier live recording.
* Euclid retains settings in RAM across closes and imports representable target patterns at first start after
  power on or project load. It always opens in overview. See the [Euclid guide](docs/user/euclid.md).

### Changed

* Euclid velocity and accent edits use 16 positive levels from 7 to 127, with accent off below them.
  Each row retains its keyboard display window while its pitch remains visible. An all-rows-off Rec refusal
  pulses all four row-toggle side buttons red. See the [Euclid guide](docs/user/euclid.md#the-macro-knobs)
  for imported values and first-edit behaviour.

* FM is a separate card file. Updating firmware alone leaves track 8 playing samples; existing synth projects
  need the engine installed and selected. Invalid or missing engine selections use samples, without falling
  back to another engine. Project changes within a pack keep its engine; pack loads apply selections.
* New Arrhythmia card paths and selection text use lowercase. Existing uppercase FAT names remain compatible;
  stock pack folders keep `Rhythm/NN_<Name>`.
* With FM selected, track 8's Sample view has two pages for the existing 16 families under each of two algorithms.
  It opens on the selected sound's page. Sample tracks keep eight pages.
* Synth page navigation reaches the new arp page. Page 1 row 1 pad 8 is inactive; synth-page macros 1 to 4 and
  their Clear defaults work on page 1 only. Without an engine, Shift + Track 8 opens only the scale page.
* The release still has ten module assets, with updated default names and pads: Life 1, Rain 2, Balls 3, Stars 4,
  Lights Out 5, Paint 9, Euclid 10, Pulse 11, Snake 17 and Whack-a-mole 18.
* The old module web page forwards to the combined loader. Firmware installation remains separate. The loader
  saves engine pointers; load packs on the unit in the stock Packs view. Save unsaved project edits first.
* Engine Scan card and Check status only read. Module List and Verify can recover interrupted-write helpers and
  change the card. Unknown files stay; conflicts and failed or unknown jobs stop the module plan without retry.
* arrhythmia-firmware is build 7358. arrhythmia-devkit 7228 is unchanged from 0.1.0.

Hardware qualification is still in progress. Physical FM voice count, stealing order and DSP headroom are
unmeasured. Earlier limitations remain: see [known limitations](RELEASE-NOTES-0.3.0.md#known-limitations).

## Earlier releases

The earlier release notes retain their original history and test scope:

* [0.2.2](RELEASE-NOTES-0.2.2.md)
* [0.2.1](RELEASE-NOTES-0.2.1.md)
* [0.2.0](RELEASE-NOTES-0.2.0.md)
* [0.1.1](RELEASE-NOTES-0.1.1.md)
* [0.1.0](RELEASE-NOTES-0.1.0.md)
