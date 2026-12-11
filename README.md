<p align="center"><img src="docs/img/arrhythmia-logo.png" alt="ARRHYTHMIA logo" width="700"></p>

# Arrhythmia

Arrhythmia is a custom firmware for the Novation Circuit Rhythm. It adds pluggable instruments, an arpeggiator,
scales and modules, and it corrects bugs of the stock firmware.

Current release: **0.3.3** ([release notes](RELEASE-NOTES-0.3.3.md)).

**Install:** open the [setup](https://llcoolkm.github.io/arrhythmia/web/setup.html) in Chrome and follow the steps. It installs the firmware, the engines and
the modules.

Film: [an overview of Arrhythmia 0.3.3](https://youtu.be/2QAi-_iHK5Q).

Many of the ideas in Arrhythmia, and some of the testing, came from my dear friend Cliff Lothar.

Arrhythmia is not affiliated with Novation or Focusrite. Novation and Focusrite do not endorse Arrhythmia.

## What it does

* **Pluggable instruments.** A pack can load an engine instead of its samples. An engine is a synthesizer in a file
  on the microSD card, and it plays on track 8. Arrhythmia 0.3.3 comes with four:

  | Engine | Version | What it is | Sounds | Voices | Film |
  |---|---|---|---|---|---|
  | FM | 3.0.1 | 4-operator FM synthesizer | 64 | 4 | <https://youtu.be/E9uurSj7wRs> |
  | Formant | 1.0.0 | a voice that sings vowels | 16 | 4 | <https://youtu.be/sAg9wP7lE0c> |
  | Rings | 1.2.2 | struck and plucked resonators | 9 | 4 | <https://youtu.be/ZmgQ_hZRcNo> |
  | 303 | 1.0.0 | bass line synthesizer with accent and slide | 16 | 1 | <https://youtu.be/XeHMX-cDEv4> |

  The eight knobs edit the sound. Shift + Track 8 opens the engine page with the controls of the engine
  ([engines](docs/user/engines.md), [FM](docs/user/synth.md)). To write an engine, refer to
  [engines for developers](docs/user/engines-dev.md).
* **Arpeggiator.** Mode, latch, rate, octaves and gate ([arpeggiator](docs/user/synth.md#the-arpeggiator)).
* **Chords.** A pad or a sequencer step plays 1 to 4 notes ([chords](docs/user/synth.md#notes-chords-and-voices)).
* **Scales.** The Note view of a track uses one of eight scales, in a key ([scales](docs/user/scales.md)).
* **Modules.** Small programs on the microSD card that use the pads, the lights, notes and MIDI. The release has 11:
  visualizers, a paint program, the drum sequencer Euclid and games ([modules](docs/user/modules.md)). To write a
  module, refer to [developers](docs/user/developers.md).
* **Loader.** A web page that puts engines and modules on the microSD card over USB
  ([loader](https://llcoolkm.github.io/arrhythmia/web/loader.html)).
* **MIDI export.** A web page that turns a project into a ZIP file for a DAW: a multitrack MIDI file, one track per
  unit track, the samples that the project plays and a note map for Drum Racks
  ([export page](https://llcoolkm.github.io/arrhythmia/web/export.html), [guide](docs/user/midi-export.md)).

## Quick how-to

| To | Do this |
|---|---|
| Install firmware, engines and modules | [Setup](https://llcoolkm.github.io/arrhythmia/web/setup.html), step by step ([Install](#install), below) |
| Put the engines on the card | [loader](https://llcoolkm.github.io/arrhythmia/web/loader.html): **Connect MIDI**, **Scan card**, **Put engines on the card** |
| Change the engine of a pack | [loader](https://llcoolkm.github.io/arrhythmia/web/loader.html): **Scan card**, click the pack, choose the engine, **Save choice**. On the unit: load the pack |
| Play the engine | Select **Track 8** and play the pads |
| Choose a sound or preset | **Track 8**, **Sample**, a pad. **Down** and **Up** change the page |
| Open the engine page | **Shift + Track 8**. **Down** and **Up** change the page |
| Turn scales on for a track | **Shift + Track 8**, **Down** to the scale page, the top-row pad of the track |
| Use the arpeggiator | **Shift + Track 8**, **Down** to the arp page |
| Start a module | **Shift + Sample Rec**, a lit pad |
| Stop a module | **Shift + Sample Rec** |
| Go back to stock | [Installer](https://llcoolkm.github.io/arrhythmia/web/): **Back to stock** |

One pack plays one engine. The unit has no engine menu.

## Bug fixes

* **Parameter locks.** On the stock firmware, a parameter lock stays active on the next steps until you turn the
  knob. In Arrhythmia, a step without a lock uses the knob value.
* **Sound processor fault.** On the stock firmware, the unit can stop when the sound processor does not answer.
  Arrhythmia limits the wait for an answer. After a timeout, **Rec** flashes white
  ([procedure](docs/user/install.md#rec-blinks-white)).

## Install

Before you start, make a backup of the microSD card ([procedure](docs/user/install.md#back-up-first)).

1. Download the Novation firmware 2.0.1: <https://components.novationmusic.com/api/v2/firmwares/169/file>.
2. Close Novation Components and all other music applications.
3. Connect the unit to the computer with a USB cable.
4. Open the setup in Chrome: <https://llcoolkm.github.io/arrhythmia/web/setup.html>.
5. Follow the steps. The setup installs the firmware, loads all engines and modules onto the microSD card, and
   selects an engine for each pack.

To do the steps one at a time: the [installer](https://llcoolkm.github.io/arrhythmia/web/) and the
[loader](https://llcoolkm.github.io/arrhythmia/web/loader.html).

Troubleshooting, other download procedures and the return to stock: [install guide](docs/user/install.md).

## Requirements

* A Circuit Rhythm with firmware 2.0.1 (build 5706) and bootloader 4799.
* The official firmware file 5706 from Novation.
* Chrome on Windows or Linux, or Python 3.12 on Linux. macOS is not tested.
* A USB cable. A microSD card reader for the backup.

## Limits

* One pack plays one engine. Without an engine, the samples of the pack play.
* A change of the engine selection applies at the next pack load. Save project edits before you load a pack.
* Each engine sets its own output level. Set the balance with the mixer level of track 8
  ([output level](docs/user/synth.md#output-level)).
* Arrhythmia is not for the Circuit Tracks or for other firmware versions of the Circuit Rhythm.

## Two images

| Image | For | Contents |
|---|---|---|
| **arrhythmia-firmware** | users | Engines, arpeggiator, chords, scales, modules, bug fixes |
| **arrhythmia-devkit** | developers | DSP load meter, module tools, scales, bug fixes. No engines. |

If you are not sure, install **arrhythmia-firmware**. To rebuild the images from source, refer to
[rebuilding the images](docs/README.md#rebuilding-the-images).

## Return to stock

Use **Back to stock** on the [installer](https://llcoolkm.github.io/arrhythmia/web/), or `tools/flash.py` on Linux
([procedure](docs/user/install.md#going-back-to-stock)). Novation Components cannot do this.

## Risks

* You install modified firmware at your own risk.
* Make a backup before the installation.

## Licence

MIT ([LICENSE](LICENSE)). The licence applies only to the Arrhythmia code and documents. It does not apply to the
Novation firmware. The Rings and 303 engines contain ports of MIT-licensed code by Emilie Gillet and Robin Schmidt
([notices](docs/user/engines.md#notice-for-the-rings-port)).

## Acknowledgements

[CIRCUITS-HACKS-RC](https://github.com/Ghillermo/CIRCUITS-HACKS-RC) by Ghillermo, a community modification for the
Circuit Tracks, gave useful information. Arrhythmia is a separate project.
