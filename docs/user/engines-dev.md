# Engines for developers

Applies to Arrhythmia 0.3.3 (firmware build 7474) and engine ABI 3. The explicit engine config declarations below require firmware 0.3.2; FM files without declarations, 2.0.0 and 2.1.0, are format minor 0 and also load on firmware 0.3.1. The tools of 0.3.2 and 0.3.3 refuse to install any engine file on firmware below build 7400. The web loader shows a warning. Format minor 2 needs build 7448 or later; step tools and FM shaped sounds need build 7466 or later.

An engine is your own program for the digital signal processor (DSP) of the unit. Pluggable engines load on track 8:
the engine renders that track. This page is the contract between an engine and the firmware: the file, the checks
before a load, the memory, the command queue, the control sources, the engine controls on the unit, the notes and the
health rules.

**Two different "ABI" numbers.** Engine ABI 3 is the interface of the engines on this page. The module host table
also has an application binary interface (ABI) version ([developers.md](developers.md#abi-3-calling-the-host)). The
two numbers are not related.

**Status marks on this page.** "In development" means that the part is designed but not built or not released. Do
not rely on these parts as promises. The stability promise starts with the first firmware release that ships this
interface ([Versioning and compatibility](#versioning-and-compatibility)).

## Catalogue and local files

The [web loader](../../web/loader.html) offers the reviewed engine catalogue and a local `.dse` file selector.
Local files do not need a catalogue entry. Passing the static checks does not establish that an engine behaves
correctly; install local DSP code only when you trust its source. See [Contributing an engine](../../CONTRIBUTING-engines.md)
for catalogue submissions, source and licence information, and author checks.

## What an engine is

* An engine runs on core 0 of the DSP (DSP56300 family). The stock program runs on the same core, in every block.
* The firmware loads the engine from the microSD card when the current pack selects it
  ([synth.md](synth.md#engines-on-track-8)). One engine is resident at a time.
* The main processor of the unit (the ARM) sends notes and control values to the engine through a command queue in
  DSP memory.
* The engine writes one mono buffer of 32 samples per block. The mixer channel of track 8 applies level, pan, sends
  and effects after the engine.
* An engine runs with full access to core 0. The firmware cannot stop, contain or recover a running engine. It
  detects what it can and gives a verdict.

### What the firmware guarantees

* It loads only files that pass every pre-load file and platform check ([Checks](#checks)). After startup, it
  accepts the running engine only when check 14 passes. It refuses every other file and plays the samples of the
  pack. When the DSP fault state is set, or the DSP hangs, a refusal promises no audio ([Health](#health)).
* It sends only the commands, fields and sources that the engine declares in its file.
* It sends the opening facts (HELLO), then every wanted control value, after each epoch and before the first note.
* It owns the allocation of notes to lanes. It never sends a lane at or above the declared lane count.
* It lays out the controls that the engine declares with one fixed rule ([Engine controls on the
  unit](#engine-controls-on-the-unit)). It never sends a control value that the declaration does not allow.
* It provides a firmware-owned code block, the shim, inside every engine file. The shim saves and restores the
  registers of the stock program, gives the engine its output address and calls the stock track mixer.
* It publishes queue entries in a defined order with a bounded overtaking rule
  ([Publication order and fairness](#publication-order-and-fairness)).

Platform 1 grants the engine data windows 0 to 2, a stack depth of 11 locations below its entry and a cycle budget E
([Known limits](#known-limits)). The firmware admits an engine only when its declared cycles fit E. The meter counts
every armed normal block that runs over the declaration. The firmware cannot stop an engine that runs over. It does not
guarantee a wall-clock latency. The time that the ARM adds to the queue is not known.

The platform facts on this page assume that no SDK module writes a DSP peripheral register. A module that writes one
voids platform 1: those facts no longer hold. The firmware does not detect such a write.

### Terms

| Term | Meaning |
|---|---|
| word | one 24-bit DSP word |
| P, X, Y | the program, X data and Y data memory of core 0 |
| block | 32 audio frames, the unit of DSP processing, about 0.666 ms |
| normal block | a block in which READY is valid when the shim is entered; every other block is an initialization block |
| CRC | cyclic redundancy check; the body CRC and the shim CRC use CRC-32 with the zlib parameters |
| Q23 | signed 24-bit fraction: 0x800000 is -1, 0x7FFFFF is 1 - 2^-23 |
| lane | one voice slot that the ARM addresses; 1 to 8 per engine |
| epoch | a numbered session of the queue; a new epoch resets voices and values |
| platform | a written contract of the facts an engine sees: shim, memory grants, stack depth G, cycle budget E, output, block size; named by a platform id |
| control record | an 8-byte header record that declares one engine control ([Control records](#control-records)) |
| settings key | a 32-bit value that identifies the stored control values of one engine design |
| BPM | beats per minute |
| SR, SP, SC | status register, stack pointer, stack counter |
| LA, LC | loop address and loop counter registers |
| FM | frequency modulation |

Numbers written `0x...` are hexadecimal. Bit 0 is the least significant bit. Counters and sequence numbers count
modulo 2^24 unless a row states otherwise.

## The engine file

An engine file has the extension `.dse`. Its format is CRE3: a header of H bytes, followed by a body of n words. The
file size is exactly H + 3n bytes.

### Fixed header

All multi-byte header fields are little-endian.

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 4 | magic | 0x33455243 (the bytes `CRE3`) |
| 4 | 2 | H, header size | 64 + 8T + 8C to 4,096, a multiple of 4 |
| 6 | 2 | format minor | 0, 1 or 2 ([Format version](#format-version)); 3 and above are refused |
| 8 | 4 | n, body words | 389 to 8,192, the shim words included |
| 12 | 4 | body CRC | CRC-32 of the 3n body bytes |
| 16 | 4 | platform id | 1 for platform 1 |
| 20 | 4 | queue ABI | 0x000300 + ABI minor |
| 24 | 1 | engine class | 0 refused; 1 FM, 2 reserved, 3 subtractive, 4 wavetable, 5 drum or physical model, 6 formant; 7 to 127 for allocation; 128 to 255 experimental file values |
| 25 | 1 | T, table descriptors | 0 to 15; 0 below ABI minor 2 |
| 26 | 1 | C, control records | 0 to 16 ([Control records](#control-records)) |
| 27 | 1 | engine config | 0 legacy; 0x80 explicit controls; 0x81 explicit controls with chords, FM class 1 only; 0x80 and 0x81 need format minor 1 or 2 |
| 28 | 4 | engine version | information only; never a compatibility fact |
| 32 | 4 | engine capabilities | [Engine capability bits](#engine-capability-bits); bits 24 to 31 zero |
| 36 | 4 | host needs | [Host capability bits](#host-capability-bits); bits 24 to 31 zero |
| 40 | 4 | wanted sources | bit s = 1: the engine wants control source s ([Source ids](#source-ids)); bits 22 to 25 only at format minor 2 |
| 44 | 1 | lanes | 1 to 8 |
| 45 | 1 | K | 4 to 16: entries consumed per block ([Consumption](#consumption)) |
| 46 | 1 | sound slots | 0 to 128; 0: the Sample view of track 8 stays stock, unless a control record uses it |
| 47 | 1 | flags | bit 0 pitch form (0 increment, 1 note); bits 1 to 7 zero |
| 48 | 4 | release tail | blocks after RELEASE until a voice is silent; 0: the firmware default of 15,669 blocks |
| 52 | 4 | declared cycles | a declaration of the engine: its worst read-to-read span of a normal block, in DSP cycles, measured on a unit; 1 to E; 0 and values above E are refused (check 13) |
| 56 | 4 | memory claims | bit w = 1: the engine uses data window w ([Data memory](#data-memory)) |
| 60 | 4 | header CRC | CRC-32 of bytes 0 to H - 1, with this field taken as zero; see the notes below |
| 64 | 8T | table descriptors | [Table descriptors](#table-descriptors) |
| 64 + 8T | 8C | control records | [Control records](#control-records) |
| 64 + 8T + 8C | rest of H | metadata | [Metadata records](#metadata-records) |

* The class is a label for the loader. The firmware never changes the commands it sends because of the class.
  Platform 1's standard host tools accept classes 1 to 127. Ask for a class allocation before distributing an engine.
  The loader shows an unallocated class as unallocated.
* The file grammar can represent experimental classes 128 to 255, and `inspect3` can describe them. The platform 1
  host policy refuses them at check 16. The web loader shows a warning and lets you install the file. Firmware 0.3.1 itself still accepts every nonzero class byte; this host
  restriction is not an on-device guard. Its separate engine-status publication field is seven bits, so a class
  with its high bit set cannot be reported faithfully there. The full resident class is retained separately.
* The engine version is information only. The firmware never checks it.
* To give a semantic version, use the marked form of the older engine files: bit 31 is 1, bits 30 to 24 are 0, and
  bits 23 to 16, 15 to 8 and 7 to 0 hold major, minor and patch. Any other value is allowed. The tools show it as an
  unknown version and keep the raw word.
* The format minor (+6) and the ABI minor (+20) are different fields. The format minor versions the file layout.
  The ABI minor versions the commands, capabilities and sources.
* The header CRC covers the fixed header, the table descriptors, the control records and the metadata, with +60
  taken as zero. It does not cover the body, which has its own CRC at +12. The CRC parameters of +60 are not yet
  fixed in the design. The zlib parameters of the body CRC are intended.
* The declared cycles (+52) are an admission condition (check 13) and the budget B of the meter ([Shim
  counters](#shim-counters)). The figure is the larger of two worst cases, each in one normal block: every lane sounding
  in its costliest combination of states (held, onset or release) while the engine consumes K of its costliest commands;
  and an epoch reset with every lane sounding. It includes the fixed shim overhead F. Initialization blocks are not part
  of it ([Initialization](#initialization)).
* Measure the figure on a unit. Declare E for a first trial, run both worst cases, read the normal-block span maximum in
  `card engstatus`, then declare a figure from that maximum up to E. If the maximum is above E, the engine does not fit
  platform 1. A declaration equal to the maximum you observed fails a later trial that reaches a heavier block.
* A figure from the emulator is not silicon timing, and no conversion factor turns one into the other.
* A reserved field is always checked, never ignored.

### Format version

Firmware 0.3.2 declares the engine file format stable at format minor 1. Every header byte has a defined meaning. The
firmware states which minors it reads, and refuses any other at check 1. This page is the contract. The same table is
the docstring of `tools/cre3_check.py`, which applies it.

Format minor 2 has three parts, read from two firmware builds. Build 7448 and later read engine page knobs 5 to 8 and
the knob rules of [check 23](#check-23-engine-page-knob-records). Build 7466 and later also read the step tool records
(kind 7 on surface 1) and the rules of [check 24](#check-24-step-tool-records), and the FM sound records
(kind 7 on surface 0, kinds 8 to 11 on surface 2, kind 12 on surface 1), engine ABI 0x302 and the rules of
[check 25 and check 26](#check-25-and-26-fm-sound-records); see [FM shaped sounds](#fm-shaped-sounds). A minor 2 file that has a kind 7
record needs build 7466 or later; build 7448 refuses it at check 17 (kind 7). Status: the C grammar of minor 2 is
compiled on the host and compared with the Python checker (measured). No unit has loaded a minor 2 file yet. No
unit has run a step tool yet. The behaviour of builds 7448 and 7466 on a unit is not yet verified.

| Minor | Meaning |
|---|---|
| 0 | legacy layout: +27 is 0, and the file declares no config macros and no polyphony |
| 1 | stable layout of firmware 0.3.2: +27 may be 0, 0x80 or 0x81, with the declarations of [Engine config in firmware 0.3.2](#engine-config-in-firmware-032) |
| 2 | firmware build 7448 and later: the layout of minor 1, plus engine page knobs 5 to 8 (sources 22 to 25) and the per-source knob rule of [Engine page knobs at format minor 2](#engine-page-knobs-at-format-minor-2); from build 7466 also the step tool records (kind 7 on surface 1) of [Step tools at format minor 2](#step-tools-at-format-minor-2) |
| 3 and above | not defined; refused at check 1 |

Header bytes at each minor. "Same" means that the minor 0 rule applies.

| Bytes | Field | Minor 0 | Minor 1 | Minor 2 |
|---|---|---|---|---|
| 0 to 3 | magic | `CRE3` (check 1) | same | same |
| 4, 5 | H, header size | 64 + 8T + 8C to 4,096, a multiple of 4 (check 1) | same | same |
| 6, 7 | format minor | 0 (check 1) | 1 (check 1) | 2 (check 1) |
| 8 to 11 | n, body words | 389 to 8,192; file size H + 3n (checks 1 and 10) | same | same |
| 12 to 15 | body CRC | CRC-32 of the body (check 10) | same | same |
| 16 to 19 | platform id | 1 (check 4) | same | same |
| 20 to 23 | queue ABI | 0x000300 + ABI minor (checks 3 and 5) | same | same |
| 24 | engine class | 1 to 255; the host policy allows 1 to 127 (check 16) | same | same |
| 25 | T, table descriptors | 0 to 15; 0 below ABI minor 2 (check 12) | same | same |
| 26 | C, control records | 0 to 16 (check 17) | same | same |
| 27 | engine config | 0 only (check 16) | 0, 0x80, or 0x81 with FM class 1 (check 16) | same |
| 28 to 31 | engine version | any value; information only | same | same |
| 32 to 35 | engine capabilities | CORE set; bits defined at the ABI minor; bits 24 to 31 zero (check 5) | same | same |
| 36 to 39 | host needs | bits defined at the ABI minor; bits 24 to 31 zero (checks 5 and 6) | same | same |
| 40 to 43 | wanted sources | bits defined at the ABI minor; bits 22 to 31 zero (check 5) | same | bits defined at the ABI minor; bits 22 to 25 are the engine page knobs 5 to 8; bits 26 to 31 zero (check 5) |
| 44 | lanes | 1 to 4; 5 to 8 with LANES8 (check 7) | same | same |
| 45 | K | 4 to 16 (check 7) | same | same |
| 46 | sound slots | 0 to 128 (check 7); above 16, no choice or toggle on the Sample view (check 17) | same | same, and above 16 no step tool record either (check 24) |
| 47 | flags | bit 0 with NOTEPITCH only; bits 1 to 7 zero (check 8) | same | same |
| 48 to 51 | release tail | any value; 0 the firmware default | same | same |
| 52 to 55 | declared cycles | 1 to E (check 13) | same | same |
| 56 to 59 | memory claims | a subset of the granted windows (check 9) | same | same |
| 60 to 63 | header CRC | CRC-32 of bytes 0 to H - 1, this field as zero (check 2) | same | same |

* Bytes 64 to H - 1 keep the minor 0 grammar at every minor, with two additions at minor 2: kind 4 records on surface 2
  may name sources 22 to 25, and check 23 follows check 17; kind 7 records on surface 1 are the step tools, and check
  24 follows check 23 (build 7466 and later). Kinds 0 and 8 to 15, and kind 7 on surfaces 0 and 2, stay refused at
  every minor. A config macro
  declaration or a polyphony declaration in a file with +27 = 0 fails check 17, so a minor 0 file cannot carry one.
* A reserved bit that is not 0 refuses the file at every minor. A new field needs a higher format minor.
* Firmware 0.3.2 reads minors 0 and 1. Firmware 0.3.1 reads minor 0 only, and refuses a minor 1 file at check 1. The
  pack then plays samples.
* Firmware build 7448 and later read minors 0, 1 and 2. Firmware older than build 7448 refuses a minor 2 file at check 1,
  before it reads anything else, and the pack plays samples. `tools/module.py` does not offer a minor 2
  file to a unit below the build named by `format_minor_2_from_app_build` in the USB policy (7448 until a release
  names its own build). A minor 2 file with a step tool record (kind 7) is not offered below the build named by
  `step_tools_from_app_build` (7466 until a release names its own build). Build 7448 refuses such a file at check 17,
  and firmware 0.3.2 refuses every minor 2 file at check 1. The web loader shows a warning for such a file and lets you
  install it.
* A minor 0 file becomes a minor 1 file by a change of +6 and of the header CRC. The body and its CRC stay the same.
  The header CRC is part of the residency key, so the unit loads the changed file once more.
* A minor 1 file becomes a minor 2 file the same way, if it has no kind 4 record on surface 0 on a class other than
  FM class 1, and its kind 4 records on surface 2 are in source order 17, 18, ... without gaps. At minor 1 the knob of
  such a record is its rank in record order; at minor 2 it is fixed by the source, so only that order gives the
  same knobs. `engine_file.py minor2 in.dse out.dse` makes the change and refuses any other file with the reason.

**How an author chooses.**

* Without declarations (+27 = 0), write minor 0. The file loads on 0.3.1 and on 0.3.2. FM 2.0.0 and 2.1.0 are such files.
* With declarations (+27 = 0x80 or 0x81), write minor 1. The file needs firmware 0.3.2. Every engine of a class other
  than FM class 1 needs declarations on platform 1, so it is minor 1 or minor 2.
* With engine page knobs 5 to 8 (sources 22 to 25), write minor 2. The file needs firmware build 7448 or later and
  does not load on 0.3.2.
* With a step tool record (kind 7: accent or slide), write minor 2. The file needs firmware build 7466 or later; it
  does not load on build 7448 or on 0.3.2.
* `ui3` writes minor 1; `ui3 --minor 2` writes minor 2 when minor 2 reads the file as minor 1 does (see above). A file
  with +27 = 0 at minor 1 is valid, but it needs firmware 0.3.2 for no gain.

### Engine capability bits

Offset +32. The engine also writes bits 0 to 23 of this word into ready header word 4.

| Bit | Name | ABI minor | Meaning |
|---|---|---|---|
| 0 | CORE | 0 | implements the core set: ONSET, KILL, RELEASE, ALL OFF, HELLO, PARAM, PARAM3, NOP; required |
| 1 | DATA | 2 | accepts DATA BEGIN, DATA and DATA END for its descriptors |
| 2 | QUERY | 2 | answers QUERY through the reply block |
| 3 | VOICEMAP | 0 | keeps the voice activity bitmap in ready header word 6 |
| 4 | SHED | 0 | drops voices itself under load and counts them in ready header word 7 |
| 5 to 23 | reserved | | 0 |
| 24 to 31 | reserved, file only | | 0; the file is refused if one is set |

An engine with SHED keeps itself under its declared cycles by dropping voices. It counts the drops.

### Host capability bits

Offset +36 holds the needs of the engine. HELLO 1 holds the offer of the firmware.

| Bit | Name | ABI minor | Meaning |
|---|---|---|---|
| 0 | reserved | | 0; PARAM3 is part of the core on both sides |
| 1 | DATA | 2 | the firmware uploads tables; offered only to an engine with DATA |
| 2 | QUERY | 2 | the firmware can send QUERY; offered only to an engine with QUERY |
| 3 | NOTEPITCH | 1 | the firmware sends ONSET NOTE instead of ONSET |
| 4 | LANES8 | 1 | the firmware allocates more than 4 lanes |
| 5 | METER | 0 | the shim of the platform has the cycle meter |
| 6 to 23 | reserved | | 0 |
| 24 to 31 | reserved, file only | | 0; the file is refused if one is set |

* Set a needs bit only for a feature that the engine cannot work without. A firmware that does not offer a needed
  feature refuses the file. There is no fallback.
* A firmware on a platform without the meter never offers METER.
* The production shim of platform 1 is the meter variant. The meter reads timer 1 of core 0. It configures the timer
  only while the timer is stopped, and never stops it. Platform 1 is qualified by the 0.3.1 platform qualification.
* No capability bit gates the control records. Every ABI 3 firmware reads them.

### Table descriptors

ABI minor 2. A descriptor tells the firmware that a table exists, where it goes and whether the engine can play
without it. Each descriptor is 8 bytes.

| Offset | Size | Field | Rule |
|---|---|---|---|
| 0 | 1 | table id | 0 to 15; unique and ascending across the array |
| 1 | 1 | window bit | a data window that is set in the memory claims (+56) |
| 2 | 1 | flags | bit 0 REQUIRED; bit 1 FALLBACK (the engine has a built-in default); bits 2 to 7 zero |
| 3 | 1 | reserved | 0 |
| 4 | 2 | offset in the window, words | offset + length at most the window size, computed in 32 bits |
| 6 | 2 | length, words | 1 to the window size |

* The firmware checks every rule at admission. A failed rule refuses the file.
* The tools check that two tables in one window do not overlap. The firmware does not.
* The table data comes from a bank file of the pack (in development; proposed name `engine.bnk` beside
  `engine.cfg`). The descriptor only gives its shape.

### Metadata records

Metadata fills bytes 64 + 8T + 8C to H - 1. The firmware streams these bytes through the header CRC but does not
read them.
The loader, the card scan and the tools read them.

* A record is a tag (1 byte), a length L (1 byte) and L data bytes. Multi-byte data fields are little-endian.
* Tag 0xFF is the end marker: one byte, no length. Every byte after it, up to H, is 0x00.
* An empty metadata area (H = 64 + 8T + 8C) has no end marker. A metadata area with records must end with 0xFF.
* Tag 0x00 is invalid. A record that runs past H is invalid.
* The tools and the scan show a file with invalid metadata as invalid. The firmware still loads it if every
  admission check passes.
* The tools and the scan skip an unknown tag by its length and show it as unknown.

| Tag | L | Content | Count |
|---|---|---|---|
| 0x01 | 1 to 24 | name, printable ASCII 0x20 to 0x7E | at most one |
| 0x02 | 1 to 32 | author, printable ASCII | at most one |
| 0x03 | 1 to 32 | licence, SPDX (Software Package Data Exchange) identifier | at most one |
| 0x04 | 1 to 128 | description, printable ASCII | at most one |
| 0x10 | 2 to 13 | source label: source id (1 byte), label (1 to 12 ASCII) | at most one per source id |
| 0x11 | 3 | source detail: source id, latched (0) or live (1), default 0 to 127, information only | at most one per source id |
| 0x12 | 2 to 13 | control label: record index (1 byte), label (1 to 12 ASCII) | at most one per control record |
| 0x20 | 11 to 22 | engine parameter: id 32 to 255 (1), min (3), max (3), default (3), label (1 to 12) | at most one per id; ABI minor 2 |
| 0x30 | 2 to 13 | sound name: slot below +46 (1), name (1 to 12) | at most one per slot |
| 0x40 | | retired | never |
| 0x50 | 21 to 52 | build: source commit (20), assembler identity (1 to 32) | at most one |
| 0x60 | 10 | measurement: lanes held (1), cycles (4), meter image build (4), scene id (1) | any number |

* The firmware takes the defaults of control values from the control records, not from tag 0x11.
* The unit has no screen. The loader and the tools show the labels of tag 0x12.
* A missing or invalid tag 0x12 label gives a tool warning. It is not an admission failure. The other metadata rules
  still apply.

### Control records

An engine declares its controls on the unit with C control records (+26). The records start at byte 64 + 8T,
directly after the table descriptors. Each record is 8 bytes. The records are part of format minor 0 and ABI minor 0.
The config macro and polyphony declarations need format minor 1. Sources 22 to 25 need format minor 2. The step tool
record (kind 7) needs format minor 2 and firmware build 7466.
No capability bit gates them.

* An engine with C = 0 has no Sample view controls and no controls on the engine page. It plays its built-in defaults for every
  value that it does not receive.
* A record carries no label and no meaning. The engine owns the meaning of every value.
* The header CRC and the residency key cover the records. A change of a record forces a new load.
* A byte that a kind does not use must be 0.

| Byte | Field | Rule |
|---|---|---|
| 0 | kind and surface | bits 3 to 0 kind; bits 5 and 4 surface; bits 7 and 6 zero |
| 1 | source id | kind 1: 8; kinds 2 and 3: 16 or 21; kind 4: 9 to 11 on surface 0, or 17 to 20 on surface 2, and 22 to 25 on surface 2 at format minor 2; kind 7: the tool, 0 accent or 1 slide |
| 2 | bit offset | kinds 2 and 3: 0 to 23, the lowest bit of the field in the bank word |
| 3 | width | kind 2: 1 to 3 bits; kind 3: 1 |
| 4 | count | kind 1: equal to +46; kind 2: 2 to 8, and at most 2^width; kind 3: 1 |
| 5 | default | kinds 1 and 2: 0 to count - 1; kind 3: 0 or 1; kind 4: 0 to 127 |
| 6 | colours | kinds 1 to 3 and 7: bits 3 to 0 the bright hue, bits 7 to 4 the dim hue; kind 4: bits 3 to 0 the knob hue, bits 7 to 4 zero |
| 7 | flags | bits 4 to 0 enable reference; bit 5 enable sense; bit 6 new row, which kinds 2, 3 and 7 use (a kind 4 record at format minor 2 requires it 0); bit 7 zero; kind 7: bits 5 to 0 and bit 7 zero, so it has no enable reference |

Kinds 5 and 6 use bytes 1 to 7 as their table states.

| Kind | Name | Surface | Purpose |
|---|---|---|---|
| 1 | sounds | 1 | the sound slots of source 8: count, default and colours; at most one |
| 2 | choice | 1 or 2 | a radio field in a bank word: count pads, one current value |
| 3 | toggle | 1 or 2 | a one-bit field on one pad |
| 4 | continuous | 0 or 2 | surface 0 declares a config macro, source 9 to 11 ([Engine config in firmware 0.3.2](#engine-config-in-firmware-032)); surface 2 declares sources 17 to 20 on knobs 1 to 4 of the engine page, and at format minor 2 also sources 22 to 25 on knobs 5 to 8 ([Engine page knobs at format minor 2](#engine-page-knobs-at-format-minor-2)) |
| 5 | macro defaults | 0 | byte 1 the first source id, 0 or 6; bytes 2 to 7 the defaults 0 to 127 of the six sources from that id |
| 6 | identity and polyphony | 0 | bytes 1 to 4: nonzero settings key, little-endian; byte 5: allowed voice-count mask; byte 6: default count; byte 7: zero; at most one |
| 7 | step tool | 1 | format minor 2, build 7466 and later: one pad of the Sample view that is a tool for the steps of track 8, not a value; byte 1 the tool, 0 accent or 1 slide, each at most once; bytes 2 to 5 zero ([Step tools at format minor 2](#step-tools-at-format-minor-2)) |

* Kinds 0 and 8 to 15 are refused at every format minor, minor 2 included. Kind 7 is refused at minor 0 and 1, on
  surface 0 and on surface 2 (check 17); on surface 1 at minor 2 it is the step tool.
* Surface codes: 0 config macro declarations or table state; 1 the Sample view of track 8, rows 3 and 4; 2 the engine
  page, page 1 of the config page; 3 refused.
* In a kind 5 record with first id 6, the byte for source 8 is 0. Kind 1 gives the default of source 8.
* A kind 5 record names all six sources from its first id; with first id 6 that includes source 8. All six must be
  wanted (+40), also a source the engine does not use (check 17, rule 11).
* Source 0 (main macro 1) keeps the stored encoding of the firmware. Seven declared defaults reach the engine changed by
  one: 9 as 10, 27 as 28, 45 as 46, 63 as 64, 82 as 81, 100 as 99 and 118 as 117. The tools warn about such a default.
  The file is still admitted.
* Enable reference k: 0 means always enabled. A value k from 1 to 16 means that the record is enabled while toggle
  record k - 1 is on (bit 5 = 0) or off (bit 5 = 1).
* New row (bit 6) makes the field start on a new row ([Placement](#placement)).

Hue ids:

| Hue | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| Colour | white | red | orange | yellow | green | cyan | blue | magenta |

The hue ids and the roles bright, dim and dark are stable. The exact light levels are internal.

Capacity:

| Item | Limit |
|---|---|
| records per engine | 16 |
| Sample view | 16 pads on each of up to 8 pages: rows 3 and 4 of every page (at most 128 sound slots) |
| Sample view with choices and sounds | 16 choice pads on page 1 and 16 sound slots on page 2; a step tool counts as a choice |
| engine page | 32 pads in rows 1 to 4, and knobs 1 to 4 (knobs 1 to 8 at format minor 2) |
| pads per field | 1 for a toggle or a step tool, 2 to 8 for a choice; a field never spans two rows |
| bank words | 2 (sources 16 and 21), 24 bits each |
| fields | at most 16 in all, one per record; a step tool takes one pad and no bank bits |

### Body and shim block

The body is n words of 3 bytes each, most significant byte first. Body word i loads at P:0x2000 + i.

| Body words | P address | Content | Owner |
|---|---|---|---|
| 0 to 383 | P:0x2000 to P:0x217F | the shim image of the platform | firmware, inserted by the tools |
| 384, 385 | P:0x2180, P:0x2181 | engine vector: `jmp` absolute, 0x0AF080, then the target address t | engine |
| 386, 387 | P:0x2182, P:0x2183 | reserved, 0 | |
| 388 to n - 1 | P:0x2184 to P:0x2000 + n - 1 | engine code and tables | engine |

* The shim image is the same in every file for one platform. The firmware checks the CRC-32 of body bytes 0 to
  1,151 against the set of shim images it accepts for the platform id.
* The target t must satisfy 0x2184 <= t < 0x2000 + n. The first engine instruction is then a loaded word of the file.
  This check does not prove that the control flow of the engine is safe.
* The smallest body is 389 words: 384 shim words, the vector pair, two zero words and one engine instruction.
* The engine has at most 7,808 words: P:0x2180 to P:0x3FFF.
* Platform 1 reserves 384 words, P:0x2000 to P:0x217F, for the shim. The body layout, the shim CRC range, the smallest
  body and the entry bound depend on this reservation.
* The shim code can use fewer words. The pinned shim image fills the whole reservation, padding included.
* The production shim of platform 1 is assembled. It has 319 words of code and 65 zero words of padding, 384 words in
  all. Platform 1 is qualified by the 0.3.1 platform qualification.
* A different reservation would need a revision of this layout and of the platform contract.

**What the shim does.** It has three vectors at P:0x2000 (startup), P:0x2002 (block) and P:0x2004 (return).

* At startup after a DSP load, it sets SP and SC to 0 and writes 0 to READY (X:0x4E92). Then it continues the stock
  startup.
* At each block, it saves 37 register components of the stock program: SR, A2, A1, A0, B2, B1, B0, X0, X1, Y0, Y1,
  R0 to R7, N0 to N7, M0 to M7, LA and LC. It records SP and SC. It sets r0 to the output address of the block and
  restores SR. Then it jumps to the engine vector at P:0x2180.
* At P:0x2004 it counts the arrival and compares SP and SC with their values at entry. If they are equal, it restores
  the 37 components, calls the stock track mixer and returns to the stock program.
* If SP or SC differ, it counts a stack mismatch. It is designed to write silence into the 32 output words, rebuild the
  return frame, restore the 37 components and call the mixer. The 0.3.1 platform qualification exercised this path on a
  unit with a test engine. The shim does this in every block in which SP or SC differ; it does not stop calling the
  engine. Keep SP and SC balanced; never depend on the mismatch path.
* It does not save SP, SC, SSH, SSL, OMR, VBA, the stack contents or any peripheral register.
* The shim is a diagnostic aid. It is not a protection boundary.

### Build an engine file

The packaging commands are in development. Their arguments are not yet fixed.

1. Write the engine source with its origin at P:0x2180. Put the engine vector and the two zero words first.
2. Assemble the source to raw 24-bit words for P:0x2180 onwards. Use the
   [pinned line assembler](../../tools/dspvoice/toolchain/README.md#dsp-line-assembler) or your own assembler. The
   choice of assembler does not replace the conformance runner. Record the assembler in metadata tag 0x50.
3. Write a manifest with the header fields, the control records and the metadata of your engine. The declared cycles
   (+52) must be 1 to E ([Fixed header](#fixed-header)). To offer the step tools, add a kind 7 record for each of them
   and write format minor 2 ([Step tools at format minor 2](#step-tools-at-format-minor-2)); the engine needs no code
   for them.
4. Run `make3`. It inserts the pinned shim image of the platform as body words 0 to 383. It writes the control
   records and the control labels (tag 0x12). It computes the body CRC and the header CRC.
5. Run `check`. It applies every file rule of this page, check 17 included.
6. Run the conformance runner ([Building and conformance](#building-and-conformance)).

```sh
python3 -I tools/engine_file.py make3 ...        # in development
python3 -I tools/engine_file.py check3 myeng.dse
python3 -I tools/engine_file.py inspect3 myeng.dse
```

* `rewrap` (in development) replaces body words 0 to 383 with another pinned shim image and computes both CRCs again.
  The engine words do not change. The result is a new file and must pass the conformance runner again. Rewrap does
  not make a file compatible with any other change of the facts an engine sees.
* Use a file name of 1 to 8 lowercase letters or digits, then `.dse`. Every path of the firmware accepts these
  names.

### Source of the released engines

The DSP source of each engine in `web/engines/` is in `tools/`:

| Engine | Version | Source | Test |
|---|---|---|---|
| FM | 3.0.1 | [tools/dspvoice300fm](../../tools/dspvoice300fm/README.md) | `tests/test_dspvoice300fm_source.py` |
| Formant | 1.0.0 | [tools/dspvoice300formant100](../../tools/dspvoice300formant100/README.md) | `tests/test_dspvoice300formant100_source.py` |
| Rings | 1.2.2 | [tools/dspvoice300rings](../../tools/dspvoice300rings/README.md) | `tests/test_dspvoice300rings_source.py` |
| 303 | 1.0.0 | [tools/dspvoice303](../../tools/dspvoice303/README.md) | `tests/test_dspvoice303_source.py` |

* Each directory has the assembly (`engine.asm`), the table generators, the label assembler, the build script, a
  README, the licence notice (`NOTICE.md`) and `source-manifest.json`. The manifest lists every file of the source
  set with its SHA-256, and the SHA-256, size and body CRC-32 of the released file.
* All four use the [pinned line assembler](../../tools/dspvoice/toolchain/README.md#dsp-line-assembler) through
  `tools/dspvoice/assemble_guarded.py`. `build.py` refuses an assembler with another SHA-256.
* `build.py --assembler DSPASM --pad 0 --out DIR` writes the engine words from P:0x2180 to
  `DIR/origin-2184/engine.u24be`. For FM add `--bank store64`.
* The test copies only the listed files and assembles the engine. With `--assembler DSPASM` it compares the result
  with the released file: the engine words, the body CRC-32 and, for Rings and 303, the whole file.
* Body words 0 to 383 are the shim image ([Body and shim block](#body-and-shim-block)). The shim source is not
  published. The tests take the shim words from the released file and check their SHA-256 and CRC-32.

## Load and admission

### Selection and residency

* The pack selects the engine with `engine.cfg`. Packs without one, and the factory pack, use `engines/default.cfg`
  ([synth.md](synth.md#engines-on-track-8)).
* The firmware loads the engine at a pack load: at power-on and at a pack change. A project change inside a pack keeps
  the engine.
* A pack load reuses the resident engine when the platform id, the class, the body CRC and the header CRC are equal,
  and the resident engine is healthy. Any change of the header, metadata included, forces a new load.
* A new DSP load restarts both DSP cores. The firmware then uploads the samples of the pack again.

### Checks

Platform 1 admits every engine file that passes all the checks below. The firmware keeps no list of approved engines. It
refuses the file if one check fails. The pack then plays samples.

In addition to the checks below, the complete body must match the CRC at +12, the file must end at exactly H + 3n
bytes, and the transmission pass must retain its integrity checks.

| # | Check |
|---|---|
| 1 | magic 0x33455243; format minor 0, 1 or 2 ([Format version](#format-version)); H from 64 + 8T + 8C to 4,096 and a multiple of 4; file size exactly H + 3n |
| 2 | header CRC (+60) over all H bytes, the control records included |
| 3 | queue ABI is 0x000300. Firmware 0.3.2 and the 0.3.3 builds accept this word only, at any number of sound slots up to 128 |
| 4 | the platform id is one that this firmware composes |
| 5 | every bit set in +32, +36 and +40 is defined at the minor m of the file; bits 24 to 31 of +32 and +36 are zero; CORE (bit 0 of +32) is set |
| 6 | the host needs (+36) are a subset of the host capabilities that this firmware offers |
| 7 | lanes 1 to 4, or 5 to 8 with LANES8 in +36; K 4 to 16; sound slots 0 to 128 |
| 8 | flags: bit 0 set only with NOTEPITCH in +36; bits 1 to 7 zero |
| 9 | the memory claims (+56) are a subset of the windows that the platform grants |
| 10 | n from 389 to 8,192; the CRC-32 of body bytes 0 to 1,151 is in the accepted shim set of the platform |
| 11 | body word 384 is 0x0AF080; word 385, the target t, satisfies 0x2184 <= t < 0x2000 + n; words 386 and 387 are zero |
| 12 | table descriptors: T at most 15, only at minor 2 or later, every rule of [Table descriptors](#table-descriptors) |
| 13 | declared cycles (+52) from 1 to E, the platform budget ([Cycles per block](#cycles-per-block)) |
| 14 | after the load: ready header MAGIC, VERSION equal to +20, word 4 equal to bits 0 to 23 of +32, word 5 equal to +44 and +45 |
| 15 | the press size S + L is at most 24, with S computed from the actual wanted sources, 14 to 21 included (14 to 25 at format minor 2) ([How presses are staged](#how-presses-are-staged)) |
| 16 | +27 is 0, 0x80 or 0x81; 0x80 and 0x81 require format minor 1 or 2; 0x81 requires FM class 1; class (+24) is nonzero; host policy in `check3` and `cre3_check` also refuses classes 128 to 255; the web loader shows a warning |
| 17 | the control records and their placement ([Check 17](#check-17-control-records)); a kind 7 record is refused here at minor 0 and 1, on surfaces 0 and 2, and at minor 2 on firmware below build 7466 |
| 23 | format minor 2 only, after check 17: the engine page knob records ([Check 23](#check-23-engine-page-knob-records)) |
| 24 | format minor 2 only, after check 23: the step tool records ([Check 24](#check-24-step-tool-records)) |

`module.py card engine-put` admits more than 32 sound slots only for firmware that has the wider bound (`sound_slots_over_32_from_app_build` in the USB policy). On older firmware, including 0.3.2, it refuses such a file with check 7 before any transfer. The web loader shows the firmware warning.

The checks of the web loader are information. It shows each problem next to the file and lets you install it. The
unit's firmware checks each engine file when it loads it, and plays samples if it cannot use it. The USB writer of the
unit also refuses a file that fails a file check of that firmware. The web loader shows that answer.
For the firmware, the web loader shows one line with no check number: "This engine needs firmware build N or newer." or
"This engine needs firmware that is not released yet." N is the newest build that a part of the file needs. The web loader
refuses a file only if the write cannot work: the name is not a valid `.dse` name, the file is empty, too large or too
short for an engine header, or it is not an engine file. It also refuses a catalogue download with another size or
SHA-256. The setup page does not tick an engine with a warning.


* Check 5: wanted bits 14 to 21 are defined at ABI minor 0. Bits 12 and 13 need minor 1. Bits 22 to 25 are defined at format
  minor 2 only. Bits 22 to 31 are reserved at minor 0 and 1, bits 26 to 31 at minor 2.
* A file that fails several checks reports the first in the order 1 to 17, then 23, then 24. A file that breaks 17
  reports 17; one that breaks 23 and 24 reports 23. Checks 18 to 22 are I/O and loader results, not file checks.

### Who applies the checks

| Group | Checks | Applied by |
|---|---|---|
| File checks: they depend only on the file | 1, 2, 5, 7, 8, 11, 12, 15, 16, 17, 23, 24 and the bounds of 10 | the firmware in its load passes; the USB writer before it commits a file; the card scan, as a verdict; the tools |
| Platform checks: they depend on the firmware | 3, 4, 6, 9, 13 and the shim set of 10 | the firmware in its load passes; the card scan, as a verdict; the tools, against a platform table |
| Runtime check: it depends on the running engine | 14 | the firmware only, after streaming and startup |

* Every site uses the same written rule for each file and platform check. The USB writer never commits a file that
  the firmware would refuse on a file check. The scan never shows such a file as loadable.
* The scan and the tools never claim check 14. They report static eligibility, or a conformance result recorded
  separately.

### Engine config in firmware 0.3.2

Firmware 0.3.2 lets an engine file declare its own config page. Header byte +27 says how the firmware builds that
page. A file with +27 = 0x80 or 0x81 is format minor 1 ([Format version](#format-version)).

| +27 | Meaning | Engine classes |
|---|---|---|
| 0 | legacy: FM class 1 keeps the published FM controls, chords and polyphony included; other classes get no FM controls and no config macros | all |
| 0x80 | explicit: the file declares its config macros and, for FM, its polyphony | all |
| 0x81 | explicit, with the FM chord controls | FM class 1 only |

Any other value refuses the file at check 16.

**Config macro declarations.** A kind 4 record on surface 0 declares one config macro: source 9, 10 or 11. It needs
+27 = 0x80 or 0x81.

| Byte | Value |
|---|---|
| 0 | 0x04: kind 4, surface 0 |
| 1 | source id 9, 10 or 11; each at most once |
| 2 to 4 | 0 |
| 5 | default, 0 to 127 |
| 6 | knob hue, 0 to 7 ([hue ids](#control-records)) |
| 7 | flags: enable reference and sense as for the other records; 0 means always enabled |

* Declare only sources that the engine wants (+40).
* A config macro without a declaration has a dark knob with no function. So has a disabled declaration. A disabled
  declaration keeps its value.
* Use the default of the kind 5 record with first id 6 for that source. The authoring tool below copies it.
* A declaration alone needs no settings key.

**Polyphony, FM class 1 only.** With +27 = 0x80 or 0x81, bytes 5 and 6 of the kind 6 record declare the notes per
press and poly controls of the FM page.

1. Byte 5, bits 0 to 3, allow the counts 1 to 4.
2. Byte 6 is the default count. It must be one of the allowed counts.
3. Bytes 5 and 6 both 0 hide the controls.

With +27 = 0, and for every other class, bytes 5 and 6 are 0. Byte 7 is always 0.

**Other classes.** Chords, notes per press and poly are FM controls. An engine of another class plays one lane per
note, up to its declared lanes (+44). Its own model can still make more than one oscillator or resonance per lane.
An engine with 4 lanes plays 4 notes at a time. The settings key does not change when you add declarations.

**The config page.** Shift + Track 8 opens it ([synth.md](synth.md#the-synth-page)). The firmware builds it the same
way for every class. Down shows the next page. Up shows the previous page.

| Page | FM class 1 | Other classes | No engine: samples |
|---|---|---|---|
| 1 | the FM page | the engine page | scales |
| 2 | scales | scales | arpeggiator |
| 3 | arpeggiator | arpeggiator | none |

Knobs on page 1:

| Knob | FM class 1 | Other classes, format minor 0 and 1 | Other classes, format minor 2 |
|---|---|---|---|
| 1 to 4 | Tune, then sources 9 to 11 | the kind 4 records of surface 2 (sources 17 to 20), in record order | sources 17 to 20, knobs 1 to 4 by source |
| 5 | none (dark) | none (dark) | source 22 if declared, else dark |
| 6 to 8 | none (dark) | sources 9 to 11 | sources 23 to 25 if declared, else dark |

* Tune exists only on the FM page (knob 1). It is not a source. On the engine page of another class there is no Tune
  knob: pitch comes from the pads, the scale and MIDI notes. At format minor 0 and 1, knob 5 of that page is dark
  and has no function.
* The FM page keeps Tune and the three modulator knobs 2 to 4. Its knobs 5 to 8 stay dark and have no function at
  every format minor.
* A knob without a record or declaration is dark and has no function.
* The pads of the engine page are the choice and toggle records of surface 2 ([Placement](#placement)).
* The engine page exists for every loaded engine of another class, also without records. Then every knob and pad
  of the page is dark.
* Firmware 0.3.2 has no page 4. Surface 2 records in an FM class 1 file pass check 17, which does not test the class,
  but they have no page: page 1 of FM is the FM page, and only the other classes get the engine page. No panel
  control edits them. At format minor 2, check 23 refuses them.

**Compatibility.**

* Firmware 0.3.1 and earlier refuse a file with +27 not 0. Such a file is format minor 1, so they refuse it at
  check 1. The pack plays samples.
* Firmware 0.3.2 refuses a format minor 2 file at check 1 and plays samples. Firmware build 7448 and later read it
  ([Format version](#format-version)).
* `tools/module.py` of 0.3.2 refuses to install any engine file on firmware below build 7400, format
  minor 0 included. The web loader shows a warning. On older firmware, install the firmware first.
* A file with +27 = 0 loads on 0.3.1 and on 0.3.2. FM 2.0.0 and 2.1.0 are such files.
* The `check3` and `cre3_check` tools of 0.3.2 accept +27 = 0x80 and 0x81 at format minor 1. They refuse them at
  minor 0. The tools and the loader of 0.3.1 refuse a minor 1 file at check 1. The tools of the next
  release read minor 2, and refuse to install a minor 2 file on a unit below build 7448 (below the build of
  `format_minor_2_from_app_build`, or when the policy names none). The web loader shows a warning.
* Firmware build 7448 reads minor 2 but refuses a kind 7 record at check 17. The tools refuse to install
  a file with step tool records on a unit below the build of `step_tools_from_app_build` (7466), or when the policy
  names none. The web loader shows a warning ([Step tools at format minor 2](#step-tools-at-format-minor-2)).
* The config macro declarations (kind 4 surface 0) of a class other than FM are refused at format minor 2 (check 23).
  Such an engine declares its knobs 6 to 8 as sources 23 to 25 and reads those sources.

**Add declarations to an existing file.** The tool changes only the header. The DSP body does not change.

1. Run the tool:

   ```sh
   python3 -I tools/engine_file.py ui3 in.dse out.dse --macro-hues 4,4,4
   ```

2. For an FM class 1 engine, add `--chords 1 --poly-allowed 1,2,4 --poly-default 2` to declare those controls.
3. Check the result:

   ```sh
   python3 -I tools/engine_file.py check3 out.dse
   ```

* The tool accepts only a file with +27 = 0.
* It declares only the wanted sources among 9 to 11. It copies their defaults from the kind 5 record with first id 6,
  which must then exist.
* It keeps the settings key, writes +27, C and format minor 1, and computes the header CRC again. With `--minor 2` it
  then writes format minor 2 by the rule of [Format version](#format-version) and refuses a file that minor 2 would
  read differently, for instance an engine of a class other than FM with wanted sources 9 to 11 (their macro
  declarations are refused at minor 2). `engine_file.py minor2 in.dse out.dse` does the same for a file that
  already has its declarations.
* Hue ids follow the [hue table](#control-records).
* This is metadata authoring, not runtime qualification. Test the result on a unit with firmware 0.3.2.

### Engine page knobs at format minor 2

Firmware build 7448 and later. At format minor 2 the engine page has eight knobs, for every class other than FM
class 1. A kind 4 record on surface 2 names its knob by its source:

| Source | 17 | 18 | 19 | 20 | 22 | 23 | 24 | 25 |
|---|---|---|---|---|---|---|---|---|
| Knob | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |

Source 21 is bank B and is not a knob. At minor 0 and 1 the knob of a record is its rank among the kind 4 records of
surface 2, in record order. At minor 2 record order no longer places knobs.

| Byte | Value at format minor 2 |
|---|---|
| 0 | 0x24: kind 4, surface 2 |
| 1 | source id 17, 18, 19, 20, 22, 23, 24 or 25; each at most once; wanted (+40) |
| 2 to 4 | 0 |
| 5 | default, 0 to 127 |
| 6 | knob hue, 0 to 7 ([hue ids](#control-records)); bits 7 to 4 zero |
| 7 | flags: bits 4 to 0 enable reference, bit 5 enable sense, as for the other records; bit 6 zero; bit 7 zero |

* The kind 6 record (settings key) is required, as at minor 1.
* A source 22 to 25 is a PARAM single entry with a 7-bit value, like sources 17 to 20. The ARM issues it only to an
  engine that wants it. Staging, coalescing and the snapshot at a press are those of [How presses are staged](#how-presses-are-staged).
* S + L: the largest S at format minor 2 is 16 (sources 0 to 11 in 4 PARAM3 entries, 14 to 25 as 12 singles), so S + L
  is at most 20 with 4 lanes.
* The opening phase is at most 20 entries: 4 HELLO, 4 PARAM3 and 12 singles.
* Class FM 1 has no kind 4 record on surface 2 at minor 2. Its FM page keeps Tune and the three modulator knobs
  (sources 9 to 11); its knobs 5 to 8 stay dark.
* A class other than FM declares no config macro at minor 2 (kind 4 on surface 0 is refused). Its knobs 6 to 8 are
  sources 23 to 25. Sources 9 to 11 may still be wanted, because a kind 5 record with first id 6 requires them, and
  then reach the engine without a knob.
* Kinds 0 and 8 to 15 are refused at minor 2, as at every minor. Kind 7 is allowed on surface 1 only, from build 7466
  ([Step tools at format minor 2](#step-tools-at-format-minor-2)).
* Metadata: the source label (tag 0x10) and the source detail (tag 0x11) accept source ids 22 to 25 in a minor 2
  file, for a source that the file wants.

**Tune.** The stored FM Tune value (patch slot 7, byte +4 of the project) applies only to an engine that has a Tune
knob. From build 7448 that is FM class 1 only. Every other engine plays at the neutral Tune (64: no offset), at every
format minor, also when the project holds an off-centre FM Tune. The stored value is kept. Switching back to FM
gives the FM page its Tune again, and 0.3.2 detunes those engines again when it opens the same project. The change
applies at the next ONSET: a sounding note keeps its pitch. No file can declare a Tune knob of its own yet: a kind 4
record of surface 2 with any other source than 17 to 20 or 22 to 25 is refused at check 23. (Issue 132.)

**Status.** Read from the firmware source and measured on the host: the C grammar and the Python checker give the same
check number on one matrix of files, 17 before 23; the producer model sends sources 22 to 25 as PARAM singles. Not
verified on a unit: the lights, the knob input, the project storage and the Tune behaviour described on this page for
build 7448.

### Step tools at format minor 2

Firmware build 7466 and later; format minor 2 only. A step tool is a pad of the Sample view that the engine
file declares and that edits the steps of the sequencer. The tools are firmware. The engine file only declares them:
an engine has no code for a tool and gets no new command. Two tools exist, 0 accent and 1 slide.

| Byte | Value of a kind 7 record |
|---|---|
| 0 | 0x17: kind 7, surface 1 |
| 1 | the tool: 0 accent, 1 slide; each at most once; 2 to 255 are refused |
| 2 to 5 | 0 (no offset, width, count or default: a tool stores no value) |
| 6 | colours: bits 3 to 0 the bright hue, bits 7 to 4 the dim hue, each 0 to 7 ([hue ids](#control-records)) |
| 7 | flags: only bit 6 (new row); bits 5 to 0 and bit 7 are 0, so a tool has no enable reference |

* A tool needs no settings key and no wanted source. No value is stored in the project.
* A tool takes one pad. It is placed in the Sample view walk exactly as a kind 3 toggle, with the new row flag as for
  kinds 2 and 3 ([Placement](#placement)).
* A tool counts as a choice: the sounds then start on page 2, and +46 (sound slots) above 16 is refused
  ([Check 24](#check-24-step-tool-records)).
* A file with a kind 7 record needs build 7466 or later. Build 7448 refuses it at check 17 (kind 7). Firmware 0.3.2
  refuses every minor 2 file at check 1. The tools (`tools/module.py`) refuse to
  install such a file on firmware below the build named by `step_tools_from_app_build` in the USB policy, which is
  7466 next to `format_minor_2_from_app_build` = 7448. The web loader shows a warning.
* Every other engine file (minor 0, minor 1, minor 2 without tool records) plays and records as before. This is a
  statement about behaviour, not about identical code. Three differences exist for such files: the recorder clears bit 30
  of the entry of each new recorded note on track 8 (a write the stock never reads); the player reads the tool records
  at each newly played step of track 8 and writes one state byte (the output is unchanged; about a few hundred cycles
  a step, inferred); the stack depth of the pad hook is 16 bytes and that of the frame hook 48 bytes larger.

**The gesture.** In the Sample view, on the page of the tool pads: hold a tool pad and tap steps.

| Action | Effect |
|---|---|
| hold a tool pad | the 16 step pads show the property of the tool. Bright hue: a step with a note that has it. Dim hue: a step with a note without it. Dark: no note. The hues come from the record |
| tap a step with a note, Accent | the velocity becomes 127 when it is below 100, else 96 (the stock entry velocity) |
| tap a step with a note, Slide | when the step slides now, the gate becomes 6; else it becomes max(gate + 6, t(P)), at most 255 |
| tap a step without a note | nothing |
| a tool pad alone | nothing sounds and nothing is edited |
| press another pad of the engine while a tool pad is down | the tool ends |
| module picker, or a module has the pads | no tool tap |

* Accent is the velocity of a step: a step has it at velocity 100 or more (fixed).
* Slide is the gate of a step held into the next step. A step slides when floor(P x gate / 6) > P. P is the number of
  pulses per step of the pattern rate. The smallest gate that slides is t(P) = 6 + ceil(6 / P):

| Rate index | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| P, pulses per step | 2 | 3 | 4 | 6 | 8 | 12 | 16 | 24 |
| t(P) | 9 | 8 | 8 | 7 | 7 | 7 | 7 | 7 |

* The Slide tap is a lossy toggle: the gate that the step had before the slide was set is not kept. The tap that
  switches a slide off gives gate 6.
* The tools act on the visible half of the pattern, steps 1 to 16 or 17 to 32.
* The edit is an ordinary step edit. It shows in the Velocity and Gate views, goes out on MIDI, and is kept by copy,
  mutate, save and load.

**What an engine gets from a tool.** The firmware changes the notes that it sends only as follows, and only for an
engine file that declares the tool named.

| Name | Applies to | Effect |
|---|---|---|
| Same pitch tie | a file with the slide tool | Two steps of the same pitch are one held note for the engine when the first note still sounds at the second step (its gate runs past the start of the next step), the steps are different steps (a ratchet inside one step still retriggers), the second step is a plain one note step (not a step chord), the arpeggiator is off, and the earlier note still owns its voice. The engine then gets no RELEASE, no KILL and no ONSET at the second step; the off of the second step releases the note. The velocity and parameter snapshot of the second step do not apply. MIDI out still retriggers. If a step of another pitch or a pad press took the lane in between, the second step plays as before |
| Recorded legato | a file with the slide tool and without chords | In live recording (pads, MIDI), a note pressed while the previous note is still held lengthens the recorded gate of the previous note to at least t(P), so that playback overhangs. The stock records the earlier note from its own press to its own release, so a short overlap can round to gate 6 |
| One note per step key | a file with a step tool and without chords | In the Note view, holding a step and pressing a key sets the note of the step as on stock; no step chord is entered. Live recording does not make chord steps |

* "Without chords" means a file of a class other than FM class 1, or an FM class 1 file with +27 = 0x80 (no chord
  controls).
* Without the slide tool, a repeated pitch retriggers as before, and the recorder keeps its stock gate. The overlap
  words that an engine reads at a step boundary are in [Note order](#note-order).

**Status.** Read from the firmware source and measured on the host: the C grammar and the Python checker give the same
check number on one matrix of files, 17 before 23 before 24; the policy field and the loader reason exist. Offline
emulator tests only. No unit has run a step tool yet: the pads, the lights, the gesture, the tie and the recorded
legato are not verified on a unit. The values of t(P) are read from the formula and the
stock pulse table, not measured on a unit.

### Check 17: control records

Every site that applies the file checks applies check 17 with the same written rule. A failure refuses the file with
the reason "controls", and the pack plays samples.

1. C is at most 16. H is at least 64 + 8T + 8C.
2. Each kind, surface and source id is one that [Control records](#control-records) allows (kind 7 on surface 1 only at
   format minor 2). Every unused byte is 0.
3. Exactly one kind 1 record exists when +46 is not 0, and none when +46 is 0. Its count equals +46. Above 16 sound
   slots, no choice or toggle record uses the Sample view (a step tool record in that case is check 24).
4. At most two kind 5 records exist, with first ids 0 and 6, each at most once. The byte for source 8 is 0. Every
   default is 0 to 127.
5. At most one kind 6 record exists, and its key is not 0. A kind 2 or 3 record, or (below format minor 2) a kind 4 record on surface 2, requires it. With header +27 = 0, bytes 5 to 7 are zero. With explicit declarations, only FM class 1 may declare polyphony: byte 5 uses bits 0 to 3 for allowed counts 1 to 4; byte 6 must name a count in that set. An empty set requires default 0. Non-FM records require both bytes zero; byte 7 is always zero.
6. Kinds 2 and 3: offset + width is at most 24. In one bank word, the fields do not overlap.
7. Kind 2: count 2 to 8, count at most 2^width, default below count. Kind 3: width 1, count 1, default 0 or 1.
8. Kind 4: surface 2 allows sources 17 to 20 once each (at format minor 2, [check 23](#check-23-engine-page-knob-records) applies the rules of sources 17 to 20 and 22 to 25 instead). Surface 0 requires header bit 7, allows sources 9 to 11 once each, and has offset, width and count zero. Both forms require a default from 0 to 127 and hue from 0 to 7.
9. Every hue is 0 to 7.
10. An enable reference points to an earlier kind 3 record that has no enable reference of its own.
11. Every source that a record names is wanted (+40). Every wanted bank source (16, 21) has at least one field
    record. Every wanted source 17 to 20 has its kind 4 record (at format minor 2: check 23).
12. The fields fit their surfaces under the [placement rule](#placement). A step tool that does not fit is check 24, not 17.
13. Check 15 holds with the actual wanted sources.

### Check 23: engine page knob records

Format minor 2 only. It runs after check 17 has passed, so a file that breaks both reports 17. Check 17 still tests the
generic parts of a kind 4 record first (wanted source, flags bit 7, hue nibbles, enable reference) and still refuses
kinds 0 and 8 to 15, kind 7 outside surface 1 and every placement fault of a kind 2 or 3 record.

1. Every kind 4 record on surface 2 names source 17 to 20 or 22 to 25, once each; bytes 2 to 4 are 0; the default is
   0 to 127; byte 6 is 0 to 7; bit 6 of byte 7 is 0.
2. Every wanted source 17 to 20 and 22 to 25 has its record.
3. FM class 1 has no kind 4 record on surface 2.
4. A kind 4 record on surface 2 requires the kind 6 record (the settings key).
5. A class other than FM class 1 has no kind 4 record on surface 0 (no config macro declaration).

`tools/cre3_check.py` and the web loader give each rule the text "check 23: ...". The loader reason is "The engine page
knob records are invalid."

### Check 24: step tool records

Format minor 2 only, firmware build 7466 and later. It runs after checks 1 to 17 and 23, so a file that breaks 17
reports 17, and a file that breaks 23 and 24 reports 23. Check 17 admits a kind 7 record on surface 1 at minor 2 and
refuses every other kind 7 record.

1. Every kind 7 record: byte 1 is 0 or 1; bytes 2 to 5 are 0; both hues of byte 6 are 0 to 7; byte 7 is 0 or 64
   (only the new row bit).
2. Each tool (0 accent, 1 slide) is declared at most once.
3. A tool counts as a choice. For the 16 sound rule: a file whose only choice records are tools and that has more than
   16 sound slots (+46) fails 24; if kind 2 or 3 choice records on surface 1 exist, that rule stays check 17 as
   before. For the placement rows: a placement overflow caused by a kind 7 record is check 24, one caused by a kind 2
   or 3 record stays 17.

`tools/cre3_check.py` and the web loader give each rule the text "check 24: ...": "step tool record bytes or a tool
declared twice", "step tool records overflow the Sample view rows", "step tool records and more than 16 sounds". The
loader reason is "The step tool records are invalid."

### Check 25 and 26: FM sound records

Format minor 2 only, firmware build 7466 and later (policy field `fm3_from_app_build`). They run after checks 1 to 17,
23 and 24. Check 17 admits kind 7 on surface 0, kinds 8 to 11 on surface 2 and kind 12 on surface 1 at minor 2 and
treats them as no source and no pad; every other use of these kinds stays check 17. The records exist for FM class 1
(the engine page and the Sample view of a class 1 engine).

Check 25, the sound descriptor (kind 7 on surface 0) and the set records:

1. A file with any kind 8 to 11 record has exactly one descriptor; a file without a descriptor has none of them.
2. The descriptor: byte 1 is the number of sets S (1 to 5); byte 2 is 8, byte 3 is 3 (the knobs, bytes per word);
   byte 4 is 1 + 11 S (record bytes R); byte 5 is the slot capacity (1 to 7); bytes 6 and 7 are 0.
3. The file has the settings key (kind 6), the sound records (kind 1) and no kind 2 to 4 record on surface 2. A descriptor
   needs engine class 1, queue ABI 0x302 and the QUERY capability (header caps bit 2); without them check 25 refuses the file.
4. Exactly one kind 8 (the set selector): bytes 1 to 3 are 0, byte 4 is S, byte 5 (the default set) is below S, byte 6
   has no hue bit 3 or 7, byte 7 is 0.
5. Kind 9 (set knobs), kind 10 (fields) and kind 11 (toggles) name their sets by the mask in byte 1 (not empty, inside
   the S sets). Knobs of one set are claimed once. A field of width w (1 to 3) with n values (2 to 8, at most 2^w, the
   default below n) or a toggle (w 1, n 1) lies inside the 24 bank bits at its offset, overlaps no other field of that
   set, and fits the two pad rows of the page (bit 6 of byte 7 starts a row).

Check 26, the page hues (kind 12 on surface 1): at most one, only with kind 1 records, and no hue above 7 or for a page
that does not exist (page 1 is the first sound page; pages shift by one when the Sample view has a choice, toggle or
step tool).

`tools/cre3_check.py` and the web loader give the texts "check 25: ..." and "check 26: ..."; the loader reasons are
"The sound descriptor or the set records are invalid." and "The page hue record is invalid."

### FM shaped sounds

Build 7466 and later, an engine file with a sound descriptor, ABI 0x302 and the QUERY capability (header caps bit 2).
A file with a sound descriptor at ABI 0x300, at ABI 0x302 without QUERY, or of an engine class other than 1 is refused by check 25
(the firmware would never run shaped sounds for it).

* **Store.** Up to seven shaped sounds are kept per project, in the patch slots of tracks 1 to 7 of the project block
  (offset 0x88 + 64 e, e from 0). A slot is 64 bytes: byte 0 codec 3, byte 1 version (1 a shaped sound, 2 the copy of a
  factory sound that the sound page keeps while it is open), bytes 2 to 5 the settings key, bytes 6 to 61 the record,
  byte 62 the parts of a copy that have arrived, byte 63 zero. The record is 19 words (57 bytes with the slot byte):
  word 0 high byte the sound slot the shaped sound replaces (0 to 63, 0xFF unbound). A 0.3.2 firmware reads the same
  project and ignores these bytes; a project with other bytes there is left as it is and the slot is not used.
* **Parameters.** The firmware sends word w of record e as PARAM id 32 + 20 e + w (24-bit value). Order for a record:
  word 0 unbound (0xFF), words 1 to 18, word 0 with the slot last; at least one audio block between two records. After
  every engine reset (epoch) every record is sent again. A value outside the ranges of the descriptor is clamped by the
  firmware before it is sent; a record for a sound that does not exist is sent unbound. An engine binds by word 0 and
  plays the factory sound while no record binds.
* **QUERY q 4.** word0 0xA0D004, argument bits 7 to 0 the sound slot, bits 15 to 8 the part p (0 to 3). The reply
  (X:0x4D08 to X:0x4D0F): BEGIN (4D0F) and END (4D08) hold the commit word of the request (its sequence + 1), TAG
  (4D09) is 4, answers 4D0A to 4D0E are the factory words 5 p to 5 p + 4; part 3 gives words 15 to 18 and then word 0.
  The rule of one outstanding reply request is only approximately kept by the firmware job: a job that is dropped
  (another sound, the page closed) does not take back its request, which may still be in the queue or the ring; its reply
  is ignored by its id, and the next job asks again after 200 ms. An engine must answer every request it reads. HELLO 0 carries the ABI minor of the file (0x302 gives 2) and HELLO 1 the
  capability bit 2.
* **The sound page.** Shift+Track 8 engine configuration, view 3 (the first open since boot goes there for a file with
  a descriptor). The sets are the pads of the first row; PLAY plays the sound; the field pads of the shown
  set edit bank fields; knobs of the set edit the words (the delta is added up and written at most every 20 ms). A knob of a short range takes more encoder counts for one value, 2, 4 or 8 for the ranges 0 to 63, 0 to 31 and 0 to 15, so that every knob has the same travel as a knob of 0 to 127; counts that do not make a value yet wait for the next turn, in either direction; a change of set, another sound or leaving the page drops the counts that wait. Knobs 1 to 8 of
  an operator set: level; attack, decay, sustain, release (knobs 2 to 5, as on the eight macro knobs); ratio whole part (0 to 31),
  ratio fine part (0 to 63), detune (0 to 63, 32 is none). Knobs 1 to 5 of the voice set: feedback, velocity to brightness, LFO rate,
  LFO depth, LFO delay; knobs 6 to 8 are dark;
  the pads of the shown set, by row (the first row holds the sets and PLAY; the selected value of a row and a switch that is on are
  bright, the other pads of the row and a switch that is off are dim, in the hue of the row):

  | Set | Row | Pads | Meaning | Hue |
  |---|---|---|---|---|
  | OP1 to OP4 | 2 | 1 to 8 | velocity sensitivity 0 to 7 | cyan |
  | OP1 to OP4 | 3 | 1 to 4 | key scaling 0 to 3 | magenta |
  | VOICE | 2 | 1 to 8 | algorithm 1 to 8 | cyan |
  | VOICE | 3 | 1 to 4 | LFO wave: sine, triangle, square, random | magenta |
  | VOICE | 4 | 1 | LFO to pitch, on or off | green |
  | VOICE | 4 | 2 | LFO to brightness, on or off | yellow |
  | VOICE | 4 | 3 | LFO to volume, on or off | red |

  The sets are white (selected) and blue; PLAY is white. The knob lights are green for an operator set and yellow for the voice set.
  Clear + PLAY returns the whole sound to as made, Clear + a knob or set pad the knob or set. The first edit of a
  factory sound makes it the user's (the copy is written to a free slot, then the record is sent). At most seven sounds are
  shaped per project; an eighth is refused. The copy of the factory sound that the page keeps also takes a free slot: with
  all seven slots used, or taken by data saved under another settings key, the page of an unshaped sound shows no knob
  lights and no fields (there is no room for the copy). A shaped sound or a copy saved under one settings key is not
  used under another key; it keeps one of the seven slots of that project (the firmware does not remove data of another key). Nothing is held in
  RAM beyond 35 bytes in the queue block.
* **Save and load.** The shaped sounds are saved with the project in the same block and sent again after a project
  load; a sound that the project holds for another engine (other settings key) is kept but never sent.

### FM bank editor

The bank editor is the page `web/bank.html` of the web loader site (next to `loader.html`). It edits the 64 factory sounds of the
FM engine file `fm.dse` 3.0.1 on the PC and gives you a new file. A sound saved there is in the bank for every project. A shaped sound that a
project holds on its own is not changed by a new bank.

* Choose `fm.dse` 3.0.1: format minor 2, queue ABI 0x302, engine class 1, the QUERY capability, 64 sounds, the 64 record bank,
  both CRCs right, the sound page of `fm.dse` 3.0.1, and every static check of the engine file checker in card mode (it runs on the new file
  too). Any other file is refused with the reason. The file you choose is never changed.
* The sets and knobs are those of the sound page. OP1 to OP4: level, attack, decay, sustain, release, ratio whole part, ratio fine
  part, detune, velocity sensitivity, key scaling. VOICE: feedback, velocity to brightness, LFO rate, LFO depth, LFO delay,
  algorithm, LFO wave, LFO to pitch, brightness and volume. The ranges are those of the sound record; a value outside them is
  refused. The ratio of an operator is its whole part plus its fine part divided by 64. A sound can be copied to another slot; the
  copy takes the record only, so the destination slot keeps its own name (the page says so after the copy). The names are shown and
  are not changed.
* Make new file writes only the words of the records that changed and the two CRCs (the body CRC and the header CRC, both
  CRC-32). The size does not change. The page shows the size and the SHA-256 of the new file and offers it as `fm.dse`. Make new file stays off until a value differs from the file you chose; with no change there is nothing to save.
* The new file has the size of `fm.dse` 3.0.1, above 15,360 bytes. It needs firmware build 7466 or newer; older firmware refuses it and
  plays samples. Install it with a card reader ([card reader](synth.md#select-the-fm-engine-with-a-card-reader)), or over USB with the
  loader, which sends it in chunks.
* The page has no MIDI, USB or device access. It reads the file you choose and hands back a new file.
* Not built: import of a shaped sound from a project backup, and renaming (a name has its own length, and the header is padded to a
  multiple of 4, so a new name can change the file size).

### Refusals

* Every refusal gives samples on track 8. `tools/module.py card engstatus` shows the refusal reason. The loader shows
  the reason too (in development).
* A file in the older CRE2 format is refused at the magic check. The loader says that the engine needs its ABI 3
  build.
* A file for another platform id is refused with the reason "platform". Rewrap it for the new platform and run the
  conformance runner again.
* A file with declared cycles 0, or above E, is refused at check 13. To measure a new engine, declare E for its first
  trial ([Fixed header](#fixed-header)).
* A check 14 failure, or no ready header within 500 ms after the load, gives one stock DSP load and then samples.
* When the DSP fault state is set, or the DSP hangs, a refusal promises no audio ([Health](#health)).

## Memory and entry

### Program memory

| Range | Owner |
|---|---|
| P:0x0000 to P:0x1FFF | the stock program and its padding; never write |
| P:0x2000 to P:0x217F | the shim, body words 0 to 383 |
| P:0x2180 to P:0x2183 | the engine vector and two zero words |
| P:0x2184 to P:0x3FFF | engine code and tables |

* The DSP bootstrap loads P only. The stock startup clears X and Y after the load. Keep every table in P and copy it
  to X or Y at initialization, or receive it with DATA (ABI minor 2).
* Code, tables and the shim share the 8,192 words of the engine region.

### Data memory

The engine owns a data window only after the platform table grants it. A grant is a positive reservation after an
emulator watch of the stock program. Platform 1 grants windows 0, 1 and 2 (mask 0x07). Windows 3, 4 and 5 are not
granted: a file that claims one is refused (check 9).

| Window bit | Range | Words | Status |
|---|---|---|---|
| 0 | X:0x4E00 to X:0x4E8F | 144 | granted; used by the FM engine |
| 1 | X:0x5000 to X:0x5BFF | 3,072 | granted; partly used by the FM engine |
| 2 | Y:0x3400 to Y:0x3FFF | 3,072 | granted; partly used by the FM engine |
| 3 | X:0x4D50 to X:0x4DFF | 176 | not granted |
| 4 | X:0x4EA0 to X:0x4EFF | 96 | not granted |
| 5 | X:0x4F40 to X:0x4FFF | 192 | not granted |

Words with a fixed role:

| Range | Role |
|---|---|
| X:0x4D00 to X:0x4D07 | queue control ([Layout](#layout)) |
| X:0x4D08 to X:0x4D0F | reply block ([Reply block](#reply-block)) |
| X:0x4D10 to X:0x4D4F | queue entries |
| X:0x4E90 to X:0x4E9F | ready header ([Ready header](#ready-header)) |
| X:0x4F00 to X:0x4F3F | shim data; never write |
| X:0x5C00 to X:0x5E3F | DSP load meter of the devkit image; excluded |

* The granted windows 0, 1 and 2 total 6,288 words.
* Set a claim bit (+56) for every window the engine uses. The firmware cannot police data writes while the engine
  runs. The conformance runner checks the writes of the engine offline.

### Writable memory

This list is complete. The engine writes no other address.

| Region | When |
|---|---|
| the 32 output words at Y:r0 | in this block |
| X:0x4D01 (ACK) and X:0x4D03 to X:0x4D07 (CONS, FAULT, CONSUMED, REJECTED, TICK) | in normal operation |
| X:0x4D00 to X:0x4D4F, all of it | at initialization only |
| X:0x4D08 to X:0x4D0F, the reply block | only as [Reply block](#reply-block) states |
| X:0x4E90 to X:0x4E9F, the ready header | as [Initialization](#initialization) and [Ready header](#ready-header) state |
| the claimed windows | always |

* Never write P.
* Shared memory 0x030000 to 0x037FFF is one physical RAM for both cores, in P, X and Y. Never write it through any
  alias outside the 32 output words. Never write the output words through an X or P alias.
* Never write external memory. The stock program keeps samples and mixer buffers there.

### Registers at entry

At P:0x2180 in every block:

* SR equals the word that the shim saved at the stock call. The shim uses its own arithmetic modes for its own work
  only. The engine does not receive them.
* Platform 1 states these modes at engine entry. In SR: no scaling (S1:S0 = 00), two's-complement rounding (RM, bit 21,
  set), no arithmetic saturation (SM, bit 20, 0), no double-precision multiply (DM, bit 14, 0), sixteen-bit
  compatibility off (SC, bit 13, 0) and sixteen-bit arithmetic off (SA, bit 17, 0). In OMR: stack extension off (SEN 0).
  The ABI names no other mode value. The shim needs bits 13 and 17 to be 0 at the stock call.
* r0 holds the Y address of the 32 output words of this block. m0 is 0xFFFFFF.
* Every other register holds what the stock program and the shim left. The engine can change any register, except as
  below. It can return with any value in any register. r0 need not be unchanged.

The engine must:

1. Set every arithmetic mode it needs (scaling, rounding, saturation), unless the platform table states it.
2. Keep the interrupt mask of SR unchanged.
3. Keep bit 13 of SR at 0 at all times. Bit 13 is the sixteen-bit compatibility mode, not the stack counter SC.
4. Change other mode bits of SR only if it restores them before it jumps to P:0x2004. Restore bit 17 of SR to 0 in
   particular. DO, ENDDO and the loop end are allowed.
5. Never change OMR, VBA, the interrupt vectors or any peripheral register.
6. Never write X:0x4F00 to X:0x4F3F.

The shim does not repair the modes of an engine that breaks rules 3 or 4.

The engine needs no peripheral access. The shim finds the output half.

### Stack

* Use the hardware stack only through balanced JSR and RTS, BSR and RTS, and DO loops that end normally or by ENDDO.
* Never name SP, SC, SSH, SSL, SZ or EP in any instruction. The conformance runner scans for these names.
* At the jump to P:0x2004, SP and SC must equal their values at entry to P:0x2180.
* Never pop below the entry level. The location there holds the return address of the stock program. The shim cannot
  see an overwrite of that location.
* A JSR or BSR takes one stack location. A DO loop takes two.
* Without stack extension, the hardware stack has 15 usable locations. The ABI assumes the stack without extension.
  Use of stack extension would need its own contract.
* A stack overflow is not trapped on platform 1. The stock stack-error vector does nothing.
* The engine can nest at most G locations below its entry. G is 15 - D - H. D is SP at the shim entry. H is the deepest
  interrupt use during the block call.
* Platform 1: D = 2, H = 2, G = 11. H already covers interrupts; do not count them again.
* Count the depth below the entry level, not the absolute SP. An engine of depth 7 runs at SP 9, and at SP 11 with
  interrupts.
* The static depth of the engine over every path of its code must be at most 11. The static scan of the conformance
  runner checks it.
* With G = 11, the shim, the stock track mixer after the return, the startup and interrupt nesting all stay within the
  15 locations.
* The FM engine 2.0 reaches 7 locations.

### Output

* The output is exactly the 32 words Y:r0 to Y:r0 + 31 of this block, in initialization blocks too.
* The format is signed Q23 mono. +1 is not representable.
* Write all 32 words in every block, silence included.
* You can keep the output address in a word of a claimed window during the block. No ownership of the address or of
  the buffer half survives into the next block.

### Startup and the first blocks

| Step | Who | What happens |
|---|---|---|
| 1 | ARM | streams the composed P image: the stock program, the integration words and the engine file body |
| 2 | stock program and shim | the stock startup clears X and shared RAM; the shim startup sets SP and SC to 0 and READY to 0 |
| 3 | shim | first block: initializes its own data; the block is an initialization block |
| 4 | engine | READY is not valid: initializes, possibly over several blocks; writes silence and increments TICK in every block; writes READY last; consumes no queue entry before READY |
| 5 | ARM | polls the ready header for up to 500 ms; applies check 14 |
| 6 | ARM | arms the meter budget B: the declared cycles (+52) |
| 7 | ARM | requests an epoch |
| 8 | engine | acknowledges the epoch in a later block |
| 9 | ARM | sends HELLO 0 to 3, every wanted source, then the missing tables (ABI minor 2), then normal traffic |

* Write READY and acknowledge an epoch without waiting for HELLO, a source value or a table. An engine that waits
  for a command before READY or ACK deadlocks this order.
* The engine has no separate startup entry. The shim runs the startup. The engine initializes in its block code.
* Silence until the first ONSET is the normal state. A missing table makes voices silent. It never delays READY.

### The block and the return path

The order of steps 2 and 3 is the order of the FM engine. The bullets after the list are the rules.

1. The shim jumps to the engine vector at P:0x2180.
2. The engine checks the ready header. If it is not valid, the engine initializes ([Initialization](#initialization)).
3. The engine increments TICK before any queue work, in every block.
4. In a normal block, the engine services the epoch or consumes entries ([Consumption](#consumption)).
5. The engine writes its 32 output words.
6. The engine jumps to P:0x2004, with SP and SC equal to their entry values.

* Increment TICK before any queue work, in every block. Write the output before the jump to P:0x2004.
* The jump to P:0x2004 is the only return path. If the engine never jumps there, the shim cannot run. The stock track
  mixer is then not called and the stock program does not continue.
* A runtime reinitialization keeps the shim data and counters.

## The command queue

The ARM sends commands through a ring of 16 entries in X memory of core 0. All values are 24-bit. The transport is
unchanged from the queue of the older engine interface (ABI 0x207).

### Layout

| Address | Name | Written by | Meaning |
|---|---|---|---|
| X:0x4D00 | REQ | ARM | requested epoch |
| X:0x4D01 | ACK | engine | acknowledged epoch |
| X:0x4D02 | PROD | ARM | sequence number of the next entry that the ARM publishes |
| X:0x4D03 | CONS | engine | sequence number of the next entry that the engine consumes |
| X:0x4D04 | FAULT | engine | 0 healthy; not 0: the queue is faulted |
| X:0x4D05 | CONSUMED | engine | plus 1 for each consumed entry |
| X:0x4D06 | REJECTED | engine | plus 1 for each queue fault; set to 0 only by an initialization |
| X:0x4D07 | TICK | engine | plus 1 in every block |
| X:0x4D08 to X:0x4D0F | reply block | engine | [Reply block](#reply-block) |
| X:0x4D10 to X:0x4D4F | entries | ARM | 16 entries of 4 words |

### Entries and publication

The entry of sequence number s is at X:0x4D10 + 4 x (s mod 16).

| Word | Content |
|---|---|
| +0 | epoch: the current epoch |
| +1 | word0: the command |
| +2 | word1: the argument |
| +3 | commit: s + 1 |

* The ARM writes each entry in the order epoch, word0, word1, commit. It writes PROD once after the last entry of a
  write.
* Read the commit and the epoch of an entry before word0 and word1.
* The ARM never writes PROD before the epoch acknowledgement.

### Initialization

At each block entry, read MAGIC, VERSION and READY. If one differs from its value in the ready header table,
initialize:

1. Write 0 to READY.
2. Add 1 to INIT_COUNT.
3. Write 0 to X:0x4D00 to X:0x4D4F.
4. Reset every voice and every value to the defaults of the engine.
5. Write ready header words 4 to 15.
6. Write MAGIC, then VERSION, then READY. READY is last.

* After a DSP load, READY is 0, so the first blocks initialize.
* The ARM writes 0 to READY to request an initialization at run time, for example after a sample transfer. The
  engine loses its state and its tables.
* Finish a runtime initialization within 100 ms. This is a recommendation. The ARM waits 100 ms, then polls more
  slowly, and accepts a late completed initialization.
* An initialization block runs inside the audio block too. Keep each initialization block within E, and split long work
  over several blocks. The meter records the largest initialization span but counts no overrun.

### Epochs

1. The ARM writes REQ = ACK + 1.
2. When the engine sees REQ different from ACK, it resets in that block. Every voice stops at once, without a release
   tail, and every value returns to its default. A table upload in progress is cancelled. A completed table stays
   valid.
3. The engine writes CONS = PROD, then FAULT = 0, then ACK = REQ. ACK is last.
4. The engine consumes no entry after the reset in that block.

The ARM requests a new epoch after each DSP load, after a queue fault, after a runtime initialization and before some
sample transfers.

### Consumption

In every normal block with no epoch request and FAULT 0:

1. Read d = (PROD - CONS) mod 2^24 once.
2. Consume exactly min(K, d) entries, in order. K is the value in header +45.
3. Add 1 to CONS and to CONSUMED for each consumed entry.

Exceptions:

* An initialization block consumes no entry.
* A block that services an epoch request consumes no entry after the reset.
* A block that sets FAULT consumes no entry after the fault.

**Progress bound.** The ring holds 16 entries. An entry already published at ring position p (1 for the oldest) is
consumed within ceil(p / K) normal blocks after its publication. That is at most 4 normal blocks. Later publications
cannot delay it.

Scope of the bound:

* It covers entries already published in the ring, in normal blocks only.
* Initialization, epoch-reset and FAULT blocks are excluded.
* It is not a wall-clock bound from a pad press and not an admission guarantee for entries that wait on the ARM.

### Queue faults

The engine raises a queue fault only for these conditions:

* d is more than 16, as a 24-bit unsigned distance.
* The commit of the entry at CONS is not CONS + 1.
* The epoch of the entry at CONS is not ACK.

At a queue fault the engine resets as at an epoch reset, writes FAULT = 1 and adds 1 to REJECTED. It refuses every
entry until the next epoch. The firmware treats a fault as a failure of the engine ([Health](#health)).

### Commands

word0 bits 23 to 20 are the command class. Engine ABI 3 uses classes 0xA, 0xB and 0xC. "Exactly" means that every
bit of word0 not named in the row is 0. The sender writes reserved bits as 0.

Class 0xA:

| Command | word0 | word1 | Needs |
|---|---|---|---|
| NOP | 0xA00000 exactly | 0 | CORE |
| KILL | 0xA01000 \| lane << 9: lane in bits 11 to 9, bits 8 to 0 zero | bits 3 to 0 generation; bits 23 to 4 zero | CORE |
| RELEASE | 0xA02000 \| lane << 9: as KILL | as KILL | CORE |
| ALL OFF | 0xA03000 exactly | 0 | CORE |
| DATA BEGIN | 0xA04000 \| table in bits 3 to 0; bits 11 to 4 zero | length in words, equal to the descriptor's; bits 23 to 16 zero | DATA |
| DATA END | 0xA05000 \| table in bits 3 to 0; bits 11 to 4 zero | sum of the table words modulo 2^24 | DATA |
| HELLO | 0xA0C000 \| n in bits 3 to 0; bits 11 to 4 zero | host fact word n ([HELLO facts](#hello-facts)) | CORE |
| QUERY | 0xA0D000 \| q in bits 7 to 0; bits 11 to 8 zero | argument | QUERY |
| PARAM | 0xA10000 \| id << 8: id 0 to 255 in bits 15 to 8, bits 7 to 0 zero | value, 24 bits | CORE |
| PARAM3 | 0xA20000 \| id in bits 7 to 0 (0 to 10); bits 15 to 8 zero | bits 6 to 0 v0, 13 to 7 v1, 20 to 14 v2; bit 21 v0 present, bit 22 v1 present, bit 23 v2 present | CORE |
| ONSET | 0xA80000 \| lane << 16 \| m bits 22 to 7: lane 0 to 7 in bits 18 to 16, m bits 22 to 7 in bits 15 to 0 | bits 23 to 17 m bits 6 to 0; bits 16 to 12 e; bits 11 to 5 velocity; bit 4 zero; bits 3 to 0 generation | CORE |

Unused codes of class 0xA: 0xA0E000, 0xA0F000 and 0xA3xxxx are reserved. 0xA06000 to 0xA0BFFF and 0xA4xxxx to
0xA7xxxx stay unused.

Class 0xB:

| Command | word0 | word1 | Needs |
|---|---|---|---|
| DATA | 0xB00000 \| table << 16 \| offset: table 0 to 15 in bits 19 to 16, offset 0 to 65,535 in bits 15 to 0 | data word | DATA |

Class 0xC:

| Command | word0 | word1 | Needs |
|---|---|---|---|
| ONSET NOTE | 0xC00000 \| lane << 16 \| pitch: bit 19 zero, lane in bits 18 to 16, pitch in bits 15 to 0 | bits 11 to 5 velocity; bits 3 to 0 generation; bits 23 to 12 and bit 4 zero | NOTEPITCH |

### Field rules

* PARAM3 carries sources id, id + 1 and id + 2. Only sources 0 to 12 go in a triple. Pitch bend (13) is sent with
  PARAM only, so id is at most 10.
* Sources 14 to 25 are sent with PARAM only, also the 7-bit sources 17 to 20 and 22 to 25. They are never in a triple.
* ONSET pitch: the phase increment per sample is M << e, with M = 1 << 23 | m. m is the 23 bits sent. e is 0 to 23.
  Bit 23 of the mantissa is implicit.
* ONSET NOTE pitch: bits 15 to 9 are the semitone, 0 to 127. Bits 8 to 0 are the fraction in 1/512 semitone. The ARM
  applies the tune before it sends, and rounds to the nearest 1/512. From build 7448 the tune is the FM page Tune for
  FM class 1 and neutral (64) for every other class ([Tune](#engine-page-knobs-at-format-minor-2)).
* Velocity is 1 to 127. 0 is out of range.
* Generation: 4 bits per lane.
* A lane at or above the declared lane count is out of range.

### Required effects

| Command | Effect |
|---|---|
| ONSET, ONSET NOTE | If the generation is the stored generation of the lane plus 1 (modulo 16), store it and start the note on the lane. A sounding lane is damped first. A wrong generation has no effect. Latched values are taken at this moment. |
| KILL | Two independent tests. If the generation matches the pending ONSET of the lane, cancel it. If the generation matches the sounding note, stop that note quickly. |
| RELEASE | As KILL, but the sounding note goes to its release. A note that is already stopping stays stopping. A cancel does not change the stored generation. |
| ALL OFF | Stop every note quickly, cancel every pending ONSET, set every generation to 0. |
| HELLO | Store the fact or ignore it. No change of sound. |
| PARAM, PARAM3 | Set the value of the source or parameter. The engine decides whether the value is latched for the next ONSET or changes the live targets of sounding voices. Smoothing is the engine's choice. Values of one entry apply together. Values of two entries can apply in different blocks. An id that the engine does not use has no effect. A bank word (sources 16 and 21) with a declared field at or above its count, or with any undeclared bit set, has no effect as a whole. |
| DATA BEGIN | If a descriptor for the table exists and the length equals its length, open the table. The table is invalid from this moment until an accepted DATA END. A new BEGIN discards an open table. Otherwise no effect. |
| DATA | If the table is open and the offset is the next one expected (0, 1, 2 and so on), store the word and add it to the running sum. Otherwise no effect, and the END fails. |
| DATA END | If the table is open, every offset from 0 to length - 1 arrived once in order and the sum matches, the table becomes valid. Otherwise it stays invalid; no old content is kept. Write the reply. Never set FAULT. |
| QUERY | Write the reply. q 0: status (ready header word 8) and the table validity bits. q 1: the voice bitmap. q 2: the value of the source or parameter id in the argument. q 3: the state of the table in the argument. The positions and encoding of these answers are not yet decided. q 4 (the factory sound of a sound slot, part p) is decided: [FM shaped sounds](#fm-shaped-sounds). |

* A pending ONSET is an accepted ONSET that waits while its lane is damped.
* Every 3.0 command handler is bounded. No command makes the engine loop over a table. DATA END compares a sum that
  DATA accumulates.
* Write table words into their final storage. There is no staging copy.
* A completed table survives an epoch reset. An epoch reset cancels an upload in progress and the reply of an
  outstanding request.
* Only an initialization makes every table invalid.
* While a table without FALLBACK is invalid, the voices that need it are silent. While a table with FALLBACK is
  invalid, the engine uses its built-in default.
* The ARM uploads a missing or invalid table only in the opening phase of an epoch, before its first ONSET. A valid
  table needs no new upload after an epoch reset. An upload never overwrites a table that a sounding voice reads.

Panic and reset need no other command:

| Action | Commands |
|---|---|
| all notes off | RELEASE for each sounding lane |
| all sound off | ALL OFF |
| reset of voices and values | an epoch reset |
| full reinitialization | READY = 0 |

### Unknown commands

Consume with no effect, and never set FAULT:

* an unknown command;
* a field out of range;
* a reserved bit set in word0 or word1.

Example: KILL with word0 0xA01000 and word1 0x10 | g has no effect.

### HELLO facts

After every epoch acknowledgement, the ARM sends HELLO 0 to 3 before any other command. The engine can store them or
ignore them.

| HELLO n | word1 |
|---|---|
| 0 | bits 23 to 16 ABI major (3); bits 15 to 8 ABI minor of the firmware; bits 7 to 0 number of HELLO words sent |
| 1 | the host capability bits that the firmware uses with this engine |
| 2 | bits 7 to 0 frames per block (32); bits 11 to 8 output form (0: mono Q23); bits 15 to 12 lanes granted; bits 23 to 16 rate code (1: 48,046.875 Hz nominal) |
| 3 | firmware build number, information only |

Block size and rate are platform facts. An engine at ABI minor 0 must not need HELLO to learn them.

### Reply block

ABI minor 2. QUERY and DATA END write a reply. Below minor 2 the block stays zero.

| Word | Content |
|---|---|
| X:0x4D08 | END: the request id, written last |
| X:0x4D09 | TAG: the QUERY code q, or 0x100 + table for a DATA END |
| X:0x4D0A to X:0x4D0E | answer words; for DATA END, X:0x4D0A is 1 accepted or 0 not accepted; for QUERY q 4, the five words of the part ([FM shaped sounds](#fm-shaped-sounds)); for q 0 to 3, not yet decided |
| X:0x4D0F | BEGIN: the request id, written first |

**QUERY answers are decided for q 4 only** ([FM shaped sounds](#fm-shaped-sounds)); for q 0 to 3 they are not yet decided. The positions of the QUERY answers in X:0x4D0A to X:0x4D0E, the encoding of
the table state (q 3) and the value of unused answer words are not fixed. Do not implement QUERY q 0 to 3 until they are; q 4 is the one exception (the FM engines of ABI 0x302 with the QUERY capability). The
rules below apply to DATA END and QUERY q 4 now, and to QUERY q 0 to 3 when their answers are decided.

Engine rules:

1. Take the request id from the commit word of the request entry: CONS + 1 modulo 2^24 at the time of consumption.
2. In the block that consumes the request, before CONS passes it, write BEGIN.
3. Write TAG and the answer words.
4. Write END last.

* Write the reply block at no other time. Initialization clears it with the queue.

ARM rules:

* The ARM keeps at most one reply request (QUERY or DATA END) outstanding per epoch. It publishes the next one only
  after it has finished the previous one. One exception: a firmware job that is dropped does not take back its
  request, so a second request can follow while the first is still on its way (see QUERY q 4 under FM shaped
  sounds). An engine must answer every request it reads; the ARM ignores a reply whose id it no longer waits for.
* It reads the reply only after CONS has passed the request: for the request at sequence number i,
  1 <= (CONS - i) mod 2^24 <= (PROD - i) mod 2^24.
* It reads in ascending order, END first and BEGIN last. It accepts the reply only if END = BEGIN = the request id.
* It finishes or cancels the request before it has published 4,096 entries after it.
* An epoch request, READY = 0, a reload or a FAULT cancels the outstanding request.
* A read that does not match counts as no reply. The ARM never retries a read into the reply of a later request.

**Readability rule.** The reply block holds the reply from the consumption of the request until the ARM publishes the
next reply request. Ordinary entries can follow the request. They do not touch the block. The reply therefore stays
readable however far CONS advances.

One read of the 8 words takes about 0.9 ms. QUERY is a diagnostic tool, not a streaming channel.

### Opening phase

After every epoch acknowledgement, the ARM sends:

1. HELLO 0 to 3.
2. Every wanted source. It uses PARAM3 where three adjacent 7-bit sources fit, else PARAM. Sources 14 to 21 (14 to 25
   at format minor 2) go as PARAM singles. The values of sources 16 to 25 come from the stored project values, else from the record defaults.
3. From ABI minor 2: every missing or invalid table that the bank file of the pack provides, one at a time: BEGIN,
   DATA in offset order, END, then it reads the reply. A REQUIRED table that fails is uploaded once more in the same
   epoch.
4. Normal traffic. The first ONSET waits until every END of step 3 has its reply.

* The ARM always sends every wanted value, after every epoch. It keeps no copy of the defaults of the engine beyond
  the control records.
* If a REQUIRED table without FALLBACK is not accepted, or the bank file lacks it, the ARM sends no ONSET to this
  engine until the next load. Track 8 is silent and the status says why. This is never a queue fault.

### Publication order and fairness

The ARM promises this order:

1. ALL OFF and KILL go before every staged entry that is still waiting when they are published. The priority cap
   below decides when that is.
2. Staged entries reach the queue in staging order.
3. Every source entry of a press precedes the first ONSET of the press.
4. ONSETs go lowest lane first.

No other order and no atomicity across entries are promised.

**Fairness.** The staging list is strict FIFO (first in, first out). Presses, releases and knob changes are published
in staging order. An entry already in the ring is never overtaken. Before publication, only ALL OFF and KILL overtake.
The pending set bounds how many wait at one time. The priority cap bounds replenishment: at most L + 1 priority
entries, 9 at 8 lanes, go before each staged entry. At most L + 1 priority entries therefore overtake a waiting head
of the staging list. When the head is eligible under the knob reserve, it is the next publication. A knob-only head
can wait longer for its reserve of 4 free entries after it. At L = 8, K = 4 and a full ring, three normal blocks of
priority refill leave three positions free, and the knob entry is published after the fourth. That wait belongs to
the reserve, not to overtaking. This bounds overtaking, given publication opportunities. The rate of publication
opportunities is not known, so it is not a wall-clock bound. Entries deleted by an epoch change are cancelled, not
served.

* A press can span several writes. The ARM never holds back an entry of a press to keep the press together.
* Values of one entry apply together. If several sources must change together, give them adjacent ids in one PARAM3
  triple, or latch them. No multi-entry transaction exists.

## Control sources

The ARM forwards fixed control sources raw. The ARM normalizes each value. The engine owns its meaning. The ARM has no
mapping table for engines.

### Source ids

Values are 0 to 127 unless the row states otherwise.

| Id | Value | ABI minor | Binding (internal) |
|---|---|---|---|
| 0 | 0 to 127 | 0 | main macro 1 (the normalized value) |
| 1 to 4 | 0 to 127 | 0 | main macros 2 to 5 |
| 5 to 7 | 0 to 127 | 0 | main macros 6 to 8 |
| 8 | 0 to 127 | 0 | sound: the Sample view slot of track 8, the validated full-width value |
| 9 to 11 | 0 to 127 | 0 | config macros: FM page knobs 2 to 4; engine page knobs 6 to 8 with a declaration (format minor 0 and 1; at minor 2 a class other than FM has no declaration) |
| 12 | 0 to 127 | 1 | pad pressure of track 8 |
| 13 | 0 to 16,383, PARAM only | 1 | pitch bend |
| 14 | tempo: BPM x 16; 0 no tempo, else 320 to 4,080 (20 to 255 BPM); PARAM only | 0 | the clock of the unit |
| 15 | transport, 24-bit, PARAM only ([Tempo and transport](#tempo-and-transport)) | 0 | Play and Stop |
| 16 | choice bank A, 24-bit, PARAM only | 0 | choice and toggle records |
| 17 to 20 | 0 to 127, PARAM only | 0 | knobs 1 to 4 of the engine page (kind 4 records) |
| 21 | choice bank B, 24-bit, PARAM only | 0 | choice and toggle records |
| 22 to 25 | 0 to 127, PARAM only | 0, format minor 2 | knobs 5 to 8 of the engine page (kind 4 records) |
| 26 to 31 | reserved | | |
| 32 to 255 | 24-bit, PARAM only | 2 | engine parameters, set by the host over SysEx (in development) |

* The ids and the value encodings are in the frozen scope
  ([Versioning and compatibility](#versioning-and-compatibility)). The bindings in the last column are internal,
  except the surfaces and the placement rule of the engine controls.
* At ABI minor 0 the firmware has 20 fixed sources: 0 to 11 and 14 to 21. Minor 1 adds 12 and 13. Format minor 2 adds 22
  to 25 at ABI minor 0: 24 in all. A file below format minor 2 that wants one of them is refused at check 5.
* A bank word is the OR of each field value shifted left by its offset. Bits that no record declares are 0. The ARM
  never sends a field value at or above its count.
* Tune (knob 1 of the FM page) is part of the pitch, not a source. It has no knob on the engine page of another
  class, and from build 7448 it applies to FM class 1 only ([Engine page knobs at format minor 2](#engine-page-knobs-at-format-minor-2)).
* Set bit s of +40 for each source s that the engine wants. A bit for a source that is not defined at the minor of
  the file refuses the file.
* The labels on the unit do not change. The loader shows the source labels (tag 0x10) and the control labels (tag
  0x12) of the engine from its metadata.

### Tempo and transport

Source 14, tempo:

* The value is the tempo in BPM x 16. 0 means no tempo.
* With the internal clock, the value is the tempo of the unit x 16. With an external clock, it is the estimate of
  the unit x 16.
* The ARM sends it in the opening phase and at every change, while the transport runs or stops.

Source 15, transport:

| Bits | Content |
|---|---|
| 23 | running: 1 while the transport runs; the pulse is valid only then |
| 17 and 16 | Play counter: plus 1 at each Play, modulo 4 |
| 9 to 0 | pulse 0 to 767 in an eight-bar window counted from Play, 24 pulses per beat |
| all other bits | 0 |

* The ARM sends source 15 in the opening phase, at every Play and Stop, and at every beat (pulse modulo 24 = 0)
  while the transport runs.
* Every note length that an engine syncs to divides 768, triplets included. The phase is therefore continuous when
  the pulse wraps from 767 to 0.
* Each Play is staged as a new entry. A later value without a Play may replace only the latest eligible unpublished
  source 15 entry after the last queued Play edge, with no ONSET behind it. A matching counter in an older entry is
  not sufficient.
* At an epoch reset, set the stored Play counter to 0xFFFFFF. The first transport value of the epoch is then always
  a restart.
* Make the restart decision once per received value, and apply it to every element that follows the transport.
* If a transport event cannot be captured and staged coherently, or a Play cannot stage because the staging list is
  full, publication stops for queue reconciliation with a new epoch. While it waits, the ARM retains the latest
  transport state. Publication resumes only after the acknowledgement and the opening phase, which sends the latest
  transport value. Counter wrap or equality with an earlier value does not cancel the reconciliation.
* Intermediate Play events may be lost on this recovery path only. It adds no wire flag, does not reload the engine
  and promises no recovery from a DSP hang.
* No latency is promised. A beat entry has the latency of any entry without an ONSET behind it.

### How presses are staged

* The ARM keeps one issued copy per wanted source: the value of the last entry it staged for that source.
* At a press, the ARM stages, in this order: one PARAM or PARAM3 entry for every wanted source whose value differs
  from its issued copy, then the ONSETs of the press, lowest lane first.
* KILLs go into a pending set, not into the staging list.
* The source entries that a press stages carry its captured values. They never change after staging. A press that
  waits keeps its values when a later press stages new values. Only an eligible source-only entry, with no ONSET
  behind it, can be coalesced, as the next rule states.
* A knob change without a press stages a knob-only entry. While no ONSET stands behind it, the ARM can overwrite it in
  place with a newer value. An entry with an ONSET behind it is never overwritten.
* A control edit, a tempo value or a transport value staged without a press is a knob-only entry too, while no
  ONSET stands behind it. Source 15 also follows the rules of [Tempo and transport](#tempo-and-transport).
* A note press after a control edit carries the bank words in its snapshot, before its ONSETs.
* The ARM stages a press whole or not at all. If the staging list lacks room, the ARM refuses the press and counts it.
* Admission bound: S + L is at most 24. S is the number of entries that carry every wanted source with the PARAM3
  packing of the firmware. L is the lane count.

| Interface | Largest S | Lanes | Largest S + L |
|---|---|---|---|
| ABI minor 0: sources 0 to 11 and 14 to 21 | 12 | at most 4 | 16 |
| ABI minor 1: sources 12 and 13 added | 14 | at most 8 | 22 |
| ABI minor 0, format minor 2: sources 0 to 11 and 14 to 25 | 16 | at most 4 | 20 |

* The largest full sets in the table give this arithmetic: sources 0 to 11 take 4 PARAM3 entries, and each of
  sources 12 to 21 (to 25 at format minor 2) takes one PARAM entry. This is not an encoding rule. At ABI minor 1, source 12 can be in a PARAM3
  entry with base id 10. Sources 13 to 25 use PARAM singles, the 7-bit sources 17 to 20 and 22 to 25 included.
* A source added at a later minor must keep S + L within 24.
* An epoch change deletes the staged entries of the old epoch. The opening phase then sends every value again.
* The ARM assigns the generation bits of an ONSET when it publishes the ONSET.
* The ARM can cancel an ONSET that is not yet published. It removes the ONSET only. The source entries of the press
  are still published.

### Physical bindings

The physical control or MIDI binding that feeds a source id is internal. A later firmware can change it with the user
interface. Do not depend on a binding. Depend on the id and its value encoding.

The surfaces and the placement rule of the engine controls are not internal. They are frozen with the record format.

## Engine controls on the unit

The firmware has one renderer for every engine. It lays out the control records with one fixed rule. Records name a
surface and can force a new row. They never name a pad. The firmware has no mapping table for engines.

### Surfaces

| Surface | Where | When it exists |
|---|---|---|
| 1, Sample view of track 8 | every page: pad rows 3 and 4. Rows 1 and 2 stay the steps | when a kind 1 record or another surface 1 record (kinds 2, 3, 7) exists. A page exists only if a record uses it: 16 sound slots take one page, so +46 sound slots open (+46 + 15) / 16 pages, at most 8. Down shows the next page, Up the previous page; the Down light is off on the last page |
| 2, the engine page | page 1 of the config page, for engine classes other than FM: pad rows 1 to 4 and knobs 1 to 4 (knobs 1 to 8 at format minor 2) | for every loaded engine of another class; pads and knobs without a record are dark ([The config page](#engine-config-in-firmware-032)) |
| 0, the existing macros | main macros (sources 0 to 7) and the config macros (sources 9 to 11) | always; kind 5 gives only their defaults; with +27 = 0x80 or 0x81, kind 4 declares the config macros |

* With no surface 1 record and +46 = 0, the Sample view stays stock.
* For an engine with a low-frequency oscillator (LFO), the engine page is the page of its LFO controls.

### Placement

Only kinds 2, 3 and 7 take pads in the placement rule. Kind 1 takes the sound slots. Kind 4 takes knobs only. Kinds 5
and 6 take no position.

Permitted rows:

| Surface | Choice and toggle rows | Sound slot rows |
|---|---|---|
| Sample view, with sounds and choices | page 1, rows 3 and 4 (16 pads) | page 2, rows 3 and 4 (16 slots) |
| Sample view, with choices only | page 1 and page 2, four rows (32 pads) | none |

A step tool (kind 7) is a choice in this table.
| Sample view, with sounds only (no choice, no toggle, no step tool) | none | pages 1 to 8, rows 3 and 4 of each page (16 slots per page, at most 128) |
| engine page | rows 1 to 4 (32 pads) | none |

For each surface, the renderer places the kind 2, kind 3 and kind 7 records in record order:

1. A field takes count pads for kind 2 and 1 pad for kind 3 or kind 7.
2. A field with the new row flag starts a new row, unless it already starts at pad 1 of a row.
3. A field that does not fit in the rest of its row starts on the next row.
4. A field that needs a row after the last permitted row refuses the file (check 17; check 24 when the field is a step tool).

* Kind 1 places the sound slots left to right in their rows.
* Kind 4 records of surface 2 go to knobs 1 to 4 of the engine page, in record order, at format minor 0 and 1. At
  format minor 2 they go to the knob of their source: 17 to 20 to knobs 1 to 4, 22 to 25 to knobs 5 to 8. A kind 4
  record of surface 0 goes to the knob of its source.
* Pad i of a choice field, counted from 0, sets value i.
* Pads that no field uses are dark and have no function.
* The firmware never scrolls, truncates or adds a page. A fifth row is refused.
* Above 16 sound slots, the Sample view holds sound slots only. Choices then go to the engine page. A step tool has no
  other surface, so a file with a step tool has 16 sound slots at most (check 24).

### Lights

| Pad or knob | Light |
|---|---|
| selected sound slot | bright hue of kind 1 |
| other sound slots | dim hue of kind 1 |
| choice pad of the current value | bright hue |
| other choice pads of the field | dim hue |
| toggle on | bright hue |
| toggle off | dim hue |
| any pad of a disabled field | dark |
| unused pad | dark |
| step tool pad (kind 7) | bright hue while it is held, dim hue otherwise |
| the 16 step pads while a tool pad is held | bright hue of the tool: a step with a note that has the property; dim hue: a step with a note without it; dark: no note |
| knob of a kind 4 record (an engine page knob or a config macro knob); knob of the sound page that has a function | its hue, as the stock macro lights: about a tenth lit at value 0, rising to full at 127 (a knob of a short range runs over its own range) |
| knob of a disabled kind 4 record; knob without a record or declaration; knob of the sound page that has no function | dark |
| a knob of the engine page without a record (knob 5 at format minor 0 and 1, always) | dark |

### Input

| Input | Effect |
|---|---|
| sound slot pad | selects the slot (source 8) and plays it; a step can take it as a sound per step |
| choice pad i | the value of the field becomes i; no note plays; never a sound per step |
| toggle pad | the field changes to its other value; no note plays |
| step tool pad (kind 7), held | no note plays and nothing is edited; the step pads then show the property of the tool |
| step pad tapped while a step tool pad is held | the tool edits the step ([Step tools at format minor 2](#step-tools-at-format-minor-2)); the tap is not a step press |
| pad of a disabled field, unused pad | nothing |
| Clear held + a choice or toggle pad | the field returns to its default |
| kind 4 knob | sets its value 0 to 127; a disabled record ignores the turn |
| Clear held + a kind 4 knob, a main macro or a config macro | the declared default of kind 4 or kind 5; without a kind 5 record for that macro, nothing changes |
| Clear held + Tune (FM page knob 1) | Tune returns to 64 (no offset) |
| a knob of the engine page without a record (knob 5 at format minor 0 and 1), with or without Clear | nothing; the knob is dark |
| Shift + pad | the same as the pad |
| busy | the Track 8 light blinks red and the edit is ignored |

* A disabled field keeps its value. The ARM still stores and sends it. The engine decides what a disabled field
  means.
* Bank and continuous values have no parameter locks and no MIDI binding. They are project values. The main macros
  keep their locks and their MIDI control changes.
* Every knob is continuous and monotonic. Put a discrete choice on a choice or toggle record, never on a knob.

### Sound slots and starting sounds

* With declared sound slots (+46 greater than 0), source 8 stays the sound slot, 0 to +46 - 1. The engine latches
  it at ONSET. A step can lock it.
* The Sample view shows 16 sound slots on each page. Slot n is pad (n mod 16) + 1 of page (n div 16) + 1. Pads beyond +46
  are dark and do nothing. A selected slot above 31 is stored, sent to the engine and restored as a slot below 32 is.
* A sound slot selects a starting sound inside the engine. It changes nothing that a pad or a knob shows. The ARM
  keeps no values per sound.
* A choice never changes when a slot is selected. A slot never changes when a choice changes.
* An engine can declare no sound slots and put its choices on the Sample view. It can also declare slots and put its
  choices on Sample view page 1 or on the engine page.

### Values per project

The firmware saves the bank and continuous values of an engine in the project. The values of sources 0 to 11 stay
where the firmware already keeps them: the macros and the sound slot of track 8.

| Item | Rule |
|---|---|
| entry | one per settings key: the key, bank 16, bank 21 and the values of sources 17 to 20 (the EC record); the values of sources 22 to 25 are in the EK record below |
| capacity | six engines per project |
| order | most recently edited first |
| eviction | the first edit of a seventh engine evicts the least recently edited entry |
| lookup | at a pack load and a project load; it never writes and never changes the order |
| invalid stored value | that field uses its default; the other fields keep their stored values |
| bits and values that the current records do not declare | kept unchanged; an edit changes only the edited field |
| stored data that the firmware cannot read | read-only: the engine plays its defaults, edits are refused, the data is kept |
| read-only or busy project | edits are refused |

* Eviction loses the saved control values of that engine for this project. A later use starts from the defaults.
* **Knobs 5 to 8 (EK, format minor 2).** The EC record has no room for eight knobs for six engines, and it stays
  byte for byte as in 0.3.2. The values of sources 22 to 25 go in a second record, EK, in the reserved bytes +8 to +63
  of patch slot 7 of the project (the codec 2 slot that the FM page already uses).
  * Layout: bytes +8, +9 are 'E', 'K'; +10 is the version 1; +11 is n, 0 to 6; then n entries of 8 bytes, a settings
    key (u32, little-endian, nonzero, distinct) and one byte per knob 5 to 8; the rest to +63 is zero. A byte above
    127 reads as the record default.
  * All 56 bytes zero: no EK yet; knobs 5 to 8 are at their record defaults. Any other shape is unknown: knobs 5 to 8
    read their defaults, their edits are refused, and the bytes are never rewritten. EC and the knobs 1 to 4 are not
    affected.
  * Order and eviction are those of EC: most recent first, a new key evicts the sixth. An edit of knob 5 to 8 also
    moves the EC entry of that engine to the front, in the same staged edit, so the two records evict together on this
    firmware. An engine gets an EK entry when one of its knobs 5 to 8 is first edited.
  * The first EK write over an unset patch slot 7 creates its codec 2 version 3 content at the defaults, as the first
    FM page edit does. Those slots read as the defaults already, so no value changes.
  * A project saved by build 7448 or later and opened on 0.3.2: EC is byte for byte as 0.3.2 writes it, so engines of
    minor 0 and 1 keep their values. EK lies in bytes of the FM codec slot that 0.3.2 preserves and never reads. The
    minor 2 engines are refused by 0.3.2 anyway. If 0.3.2 evicts an EC entry (a seventh engine), the EK entry stays,
    and the engine returns with its knobs 1 to 4 at the defaults and knobs 5 to 8 as saved.
  * A project saved by 0.3.2 and opened on build 7448 or later: EC is read as before; knobs 5 to 8 start at their
    record defaults.
  * Status: the EK layout is read from the firmware source (`cre3settings.h`). What 0.3.2 does with the reserved bytes
    is read from its source, not tested. Neither is verified on a unit.
* A new project starts with the record defaults. The macros keep the stock values of a new project, unless a kind 5
  record gives their defaults. Kind 1 gives the default sound slot.
* An engine change at a pack load selects the entry of the new key, or the defaults. Entries of other engines do not
  change. Sources 0 to 11 keep their raw values. Kind 5 defaults are not applied at an engine change.
* A refused engine, or samples, reads and writes no control values.

### Settings key

* Kind 6 holds the settings key. It is required when the engine has a kind 2, 3 or 4 record (a kind 4 record on surface 0 needs none).
* Choose a random 32-bit value, not 0, once per engine design.
* Keep the key in an engine update that keeps the meaning and the offset of every field. The stored values then
  survive the update. A new body CRC or header CRC does not change the key.
* Change the key when the meaning of a field changes.
* The tools refuse a key that the release catalog already lists. This is not a check against every engine that exists.

## Notes and lanes

* The ARM owns the allocation of notes to lanes and the stealing of voices.
* The engine declares 1 to 8 lanes (+44). More than 4 lanes needs LANES8 on both sides (ABI minor 1).
* Polyphony equals the lane count. A mono engine declares 1 lane.
* Notes per press, chords and poly are FM class 1 controls ([Engine config in firmware 0.3.2](#engine-config-in-firmware-032)).
  Another class plays one lane per note.
* The ARM ranks voices with the declared release tail (+48). With 0, it uses 15,669 blocks. The ranking is a choice
  of the allocator. It is not a proof that a voice is silent.
* With VOICEMAP, the ARM can read ready header word 6 and rank a silent lane as free.
* User actions do not guarantee an off command. The ARM can cancel an ONSET that is not yet published, and a closed
  queue publishes nothing. Do not assume that every accepted ONSET gets a RELEASE.
* Arpeggiator notes use the ordinary off. With poly off, a lane replacement also sends KILL.
* Sequencer steps with 1 note follow the poly setting like pads and MIDI. With poly on, the off at the end of the
  gate of a step sends RELEASE for that note, and the next step does not cut it. With poly off, the next step sends
  KILL for the lane, as before. Steps with 2 to 4 notes replace the previous chord. When all lanes are busy, a step
  takes the lane that the sequencer has held longest before a lane held from any other source (pad, MIDI, arp, module). An engine with 1 lane
  receives the same commands as before in both cases.
* The engine does not choose voices in engine ABI 3.

Note commands in short:

| Command | Pending ONSET of the lane | Sounding note of the lane | Generation |
|---|---|---|---|
| ONSET, ONSET NOTE | not defined by the ABI; the generation rule still applies; the firmware never sends it without a KILL or RELEASE before it ([Note order](#note-order)) | damped, then the new note starts | stored if it is the stored value plus 1; else no effect |
| KILL | cancelled if the generation matches | stops quickly if the generation matches | unchanged |
| RELEASE | cancelled if the generation matches | goes to its release if the generation matches | unchanged |
| ALL OFF | all cancelled | all stop quickly | all set to 0 |

### Note order

The firmware guarantees the following order of commands to a lane. It applies to every format minor and every engine.
No wire word and no ABI number changes. Read from the firmware source; not run on a unit.

| # | Guarantee |
|---|---|
| N1 | When an ONSET of generation g + 1 goes to a lane whose ONSET g was sent, a KILL with generation g, a RELEASE with generation g, or an ALL OFF is sent before it |
| N2 | A KILL that belongs to a press is sent before that press's ONSET. Between them there can be PARAM entries and RELEASE entries created before the press. They can arrive in different blocks |
| N3 | No RELEASE with generation g is sent after the ONSET g + 1 of the same lane |
| N4 | From N1 to N3: an ONSET onto a pending ONSET of the same lane is never sent without a KILL or RELEASE for the pending generation before it. The undefined case of the note command table does not arise from this firmware |

The words of an overlapping step. Track 8, one lane, step A (generation g), then step B on the same lane. "Overlapping"
means that the off of A comes after the on of B: the gate of A overhangs into B (sequencer), or the player holds A
while pressing B (pads, MIDI). Square brackets mean zero or more entries; the order of everything else is promised.

| Case | Words on the wire, in order | The engine reads |
|---|---|---|
| overlap, different pitch | KILL g, [PARAM], ONSET g + 1; later, at the off of B, RELEASE g + 1. No RELEASE g ever | a tie (slide) |
| no overlap (the off of A first), any pitch | RELEASE g and KILL g in either order, [PARAM], ONSET g + 1 | a new note |
| gate of exactly one step (gate 6) | as "no overlap": the off of A is handled before the on of B | a new note |
| overlap, same pitch | an engine that declares the slide tool: nothing at the on of B; at the off of B, RELEASE g (the tie, one held note: no new ONSET, so the velocity and the PARAM snapshot of B do not apply). Every other engine: the off of A before the repeated on, as "no overlap" | a held note (slide tool); a new note (retrigger) otherwise |

* KILL g, then ONSET g + 1, with no RELEASE g between ONSET g and ONSET g + 1: the lane overlapped. The engine may play
  a tie: no damp, no new attack.
* RELEASE g and KILL g in either order before ONSET g + 1: a new note.
* A KILL that no ONSET follows can happen (a chord cut, a steal for another lane). The engine still stops the note.
* The engine must not rely on KILL and ONSET arriving in the same block, or within a fixed time (N2).
* A RELEASE dropped on a full queue makes that boundary read as an overlap (a known residual).
* The same pitch tie ([Step tools at format minor 2](#step-tools-at-format-minor-2)) changes only the last row. The
  recorded legato changes the gate that the recorder stores, so that playback gives the first row. Neither changes N1
  to N4.

## Health

### Ready header

X:0x4E90 to X:0x4E9F. The file is authoritative. The ready header must match it.

| Word | Address | Content |
|---|---|---|
| 0 | X:0x4E90 | MAGIC 0xC0A10D |
| 1 | X:0x4E91 | VERSION 0x000300 + minor, equal to header +20 |
| 2 | X:0x4E92 | READY 0x524459, written last |
| 3 | X:0x4E93 | INIT_COUNT |
| 4 | X:0x4E94 | engine capabilities, equal to bits 0 to 23 of header +32 |
| 5 | X:0x4E95 | bits 3 to 0 lanes; bits 12 to 8 K; equal to header +44 and +45 |
| 6 | X:0x4E96 | voice activity bitmap: bit l = lane l sounding (VOICEMAP) |
| 7 | X:0x4E97 | voices dropped for load, saturating (SHED) |
| 8 | X:0x4E98 | engine status: bit 0 a REQUIRED table without FALLBACK is invalid; bits 1 to 7 reserved; bits 8 to 23 engine-defined |
| 9 to 15 | X:0x4E99 to X:0x4E9F | reserved, 0 |

### TICK and FAULT

* TICK counts block entries. The engine increments it before queue work, also in fault and epoch blocks. TICK does
  not show that output or consumption completed.
* During the trial, the firmware checks every 1 s of eligible time that TICK advances by at least 0.75 per ms.
* The firmware reads CONS and FAULT under a 50 ms policy while entries are outstanding. This is not a watchdog.
* FAULT not 0, or a distance over 16, closes the queue. The firmware marks the resident engine failed and opens a new
  epoch on a later pass.

### Shim counters

The shim keeps counters in its data words. The ARM reads them and never resets them. They restart at the next DSP
load. They count modulo 2^24. `card engstatus` shows them.

| Counter | What it proves | What it does not prove |
|---|---|---|
| arrival count | the engine reached its jump to P:0x2004 that many times since the load | that the 32 output words were written, that SP and SC matched, that the mixer call completed, or that audio reached the output |
| stack mismatch count | SP or SC differed from their entry values at the return | the state of the stack below the entry level |
| overrun count (meter) | armed normal blocks whose span exceeded the budget | the cost of the stock program, the shim save and restore, and the mixer: they are outside the span |

* The arrival count is diagnostic only. No verdict uses it.
* The span is read to read: from the last timer read of the shim before the engine to the first timer read after
  P:0x2004. It contains the block code of the engine and a fixed shim overhead F.
* The meter also keeps the largest span of a normal block since the load, F included. This value is a maximum, not a
  counter. `card engstatus` shows it.
* The ARM sets the budget B once per load, after check 14 and before the first epoch. B is the declared cycles (+52).
  Check 13 has already bounded it to 1 to E, so every admitted engine runs armed. The meter counts the overruns at run
  time.
* The production shim of platform 1 has the meter. The meter uses timer 1 of core 0.
* F is 64 to 66 cycles on platform 1. The largest null-engine span observed was 196 cycles; other work can fall inside a
  span. F is inside every span and is never subtracted: the declared cycles, B and E all include it.
* E is in [Cycles per block](#cycles-per-block).

### TRY and BAD

* A new engine starts on trial (TRY). After 10 s of healthy time, the firmware confirms it.
* During the trial, these failures fail it: a TICK stall, a FAULT, the DSP fault state, and an overrun count above its
  value at arming.
* A failed trial blocks the engine body for the rest of the session. A later pack load plays samples.
* A stack mismatch, in any phase, marks the resident engine failed and fails the trial. The firmware will not load that
  engine again for the rest of the session. The engine stays resident until the next engine load or restart: the shim
  keeps calling it and repairing the stack every block. Do not rely on its output after a mismatch. The 0.3.1 platform
  qualification exercised this path on a unit with a test engine. Keep SP and SC balanced; never depend on the mismatch
  path.
* After a warm reset, an unconfirmed trial whose queue opened gets one retry. A trial that failed, that never opened
  its queue, or that was already retried becomes BAD. BAD blocks that engine body.
* The BAD marker survives a warm reset. A power cycle clears it.
* After confirmation, the firmware does not check TICK progress. FAULT, a queue distance over 16, a later initialization
  or a bounded DSP wait can still report a failure. After confirmation, the meter still counts overruns and
  `card engstatus` shows them; they are reported, not a failure.

### When track 8 plays samples

| Condition | Track 8 |
|---|---|
| an admission check fails | samples; `card engstatus` shows the reason |
| no ready header within 500 ms after the load | one stock DSP load, then samples |
| ready header words 1, 4 or 5 differ from the file | one stock DSP load, then samples |
| a DSP answer during the load takes over 500 ms in one wait | one stock DSP load, then samples |
| the trial fails and the firmware will not load the engine again this session, or the body is marked BAD | samples at the next pack load |
| a REQUIRED table without FALLBACK is not accepted | silent until the next load, not samples; status "table failed" or "bank missing" |
| a table with FALLBACK, or not REQUIRED, is not accepted | the engine plays with its default or without the table |
| the pack load ends without publication, for example when it does not traverse all 128 sample slots | the engine stays resident without publication; note-driven track 8 is silent until the next pack load |
| the DSP fault state | no promise of audio; see below |

### If the unit stops answering

* A hang of core 0 also stops the stock program. The firmware cannot interrupt a loop of the engine without a DSP
  reset.
* A hang sets the DSP fault state only at the next bounded DSP wait. The fault state stays until the unit restarts.
  Rec blinks white ([install.md](install.md#rec-blinks-white)).
* The firmware cannot recover from the fault state without a power cycle.

If Rec blinks white soon after you chose an engine:

1. Save the project.
2. Set the pack to Samples with the loader. Card writes do not need the DSP.
3. Power-cycle the unit.

A power cycle clears the BAD marker. Without step 2, the same engine loads again at power-on.

Recovery without a power cycle, a persistent BAD marker on the card and a swap of the engine without a pack load are
not part of engine ABI 3.

## Building and conformance

The conformance runner is in development. It runs the engine in a DSP emulator. It composes core 0 locally from your
own copy of the official firmware file. No stock code is distributed.

Result layers:

| Layer | Proves | Does not prove |
|---|---|---|
| file check (`engine_file.py check3`) | the file rules: header, CRCs, descriptors, control records (check 17), metadata, shim image, entry vector | that the engine behaves |
| static scan | no SP, SC, SSH, SSL, SZ or EP names; no write outside the writable list, where the scan can resolve it; static stack depth at most G (11 on platform 1) | the paths that the scan cannot resolve; the instruction sequence restrictions of Appendix A ([Restricted instruction sequences](#restricted-instruction-sequences)) |
| emulator conformance | the behaviour below, in the emulator | hardware behaviour or silicon timing |
| bench on a unit | hardware behaviour of the tested scenes | other scenes |

A file that passes the file check is not conformant. An engine that is conformant in the emulator is not
qualified on hardware. Emulated timing is not silicon timing.

### Restricted instruction sequences

Appendix A of the DSP56300 Family Manual restricts some sequences of instructions. These restrictions bind the DSP on
the unit. The emulator of the conformance runner does not detect them. A sequence that breaks one can play correctly in
the emulator and corrupt the hardware stack on a unit.

An engine must obey every restriction of Appendix A that applies to its code. These sections apply to every engine:

| Manual section | Restriction |
|---|---|
| A.3.1 | The last six words of a hardware loop, LA-5 to LA. Each position has its own list of forbidden instructions. A move to or from program memory counts as a MOVEM and is forbidden at LA-1 and LA-2. Jumps and calls are restricted near LA. Count program words, extension words included. |
| A.3.2 | Loop setup: the instructions before a DO or DOR, and the loop count. |
| A.3.3 | The instructions before an ENDDO. |
| A.3.4 | The instructions directly before a BRKcc: arithmetic and compare instructions, conditional instructions and control register writes. |
| A.3.5 | The instructions before an RTS. |
| A.3.6 | The separation between a write of SP or SC and a later SSH or SSL access. An engine never names these registers ([Stack](#stack)). |
| A.3.8 | The instructions that REP must not repeat. |

* Sections A.3.7, A.3.9, A.3.10, A.4 and A.5 cover fast interrupt routines, stack extension, peripherals and
  sixteen-bit mode. The engine rules of platform 1 exclude all of these: an engine has no interrupt routine, uses no
  stack extension, writes no peripheral register and keeps sixteen-bit modes off.
* The delays of section A.2 change cycle counts only. The declared cycles, measured on a unit, include them.
* Check every reachable path: loop exits, returns, and instructions reached through a branch or a call.

**What the firmware sees.** The firmware cannot detect a forbidden sequence. When a broken sequence corrupts the
stack, the shim counts a stack mismatch at the return: the trial fails and the firmware will not load the engine again
this session ([TRY and BAD](#try-and-bad)). A corrupted stack can also stop the DSP before the shim runs
([If the unit stops answering](#if-the-unit-stops-answering)).

**Check the listing.** From the exported tree, run the sequence check on the assembled listing of the engine, at the
addresses and instruction lengths of the file:

    python3 -I tools/dsp/abi3/sequence_warning.py path/to/assembled.lst

It reports the forbidden patterns that a listing shows, for loops started by DO and by DOR. A clean report does not
cover rules that depend on execution order, register state, memory placement or mode. Review those by hand.

A new engine must pass, in the emulator:

* the file rules;
* initialization from a cold start, across several blocks, and after READY = 0 at run time;
* READY and ACK without waiting for HELLO or a table;
* output: all 32 words in every block, the correct half, no alias writes;
* entry state: varied SR, LA, LC and address modifiers from the caller; the return with SP and SC unchanged; bit 13
  of SR never set; every changed SR mode, bit 17 included, restored before the jump to P:0x2004;
* the queue: all 16 slots, sequence and epoch wrap, distances 0, 16 and 17, wrong commit, wrong epoch, sticky FAULT;
* every command, every reserved bit and every field out of range, consumed with no effect;
* the generation rules of ONSET, KILL, RELEASE and ALL OFF, pending and sounding;
* minimum service: exactly min(K, d) entries per normal block at depths 0 to 16, and none in abnormal blocks;
* replies (ABI minor 2): a reply read after more than 16 later entries, cancellation, epoch and wrap;
* tables (ABI minor 2): required, optional and FALLBACK tables; out-of-order offsets; sum failure; a new BEGIN; a
  completed table that stays valid after an epoch reset and becomes invalid at an initialization;
* bank words: a field at or above its count, or an undeclared bit set, has no effect as a whole;
* transport: a continuous phase across the wrap of the pulse for every synced note length; the same restart
  decision for every element that follows the transport; a restart after every epoch reset;
* the worst normal block within the declared figure, in both worst cases of [Fixed header](#fixed-header). This is a
  check in the emulator. The declared figure itself is measured on a unit.
* outside the emulator: a clean `tools/dsp/abi3/sequence_warning.py` report on the assembled listing, and a review of
  the Appendix A rules that the tool cannot check ([Restricted instruction
  sequences](#restricted-instruction-sequences)).

The engine review also checks these rules, which a test cannot prove:

* Every knob is continuous and monotonic.
* No discrete choice hides in a knob.
* The selection of a sound slot changes nothing that a pad or a knob shows.

The tools and every site of the firmware give the same check 17 verdict for every refused control layout. The
firmware side of the controls (renderer, project values, staging, tempo and transport) has its own tests. An engine
author does not run them.

Engines on the release page pass the conformance runner before they ship.

## Versioning and compatibility

The stability promise starts with the first firmware release that ships engine ABI 3. From that release, within ABI
3.x:

* the items of the frozen scope below keep their encodings and their required effects;
* an engine file for a platform id keeps loading on later 3.x firmware that composes that platform
  ([Same-platform portability](#same-platform-portability));
* the firmware also checks the exact composition of the stock program and the integration words.

A firmware with a different composition must be qualified again. The grants of a platform (data windows, stack depth G
and budget E) belong to its platform contract. E is frozen per platform id: a firmware that changes E carries a new
platform id, so a declaration is never judged against another budget. Until the first release ships, this page can
change.

Firmware 0.3.2 defines header +27, kind 4 records on surface 0 and bytes 5 and 6 of the kind 6 record at format
minor 1 ([Format version](#format-version)). This follows the rule of the frozen scope below: an extension of the
control records takes a higher format minor. Minor 0 keeps its meaning. Firmware 0.3.2 also places surface 2 on page 1
of the config page instead of a page 4. Firmware 0.3.1 refuses a minor 1 file at check 1.

Firmware build 7448 defines sources 22 to 25 on kind 4 surface 2 and check 23 at format minor 2, by the same rule.
Minor 0 and 1 keep their meaning, with one change that applies to every format minor: the stored FM Tune applies to
FM class 1 only ([Engine page knobs at format minor 2](#engine-page-knobs-at-format-minor-2)).

Firmware build 7466 defines the step tool record (kind 7 on surface 1) and check 24 at format minor 2, by the same
rule. The USB policy names the build in `step_tools_from_app_build`, next to `format_minor_2_from_app_build`. Minor 0
and 1 keep their meaning.

### Frozen scope

| Item | Scope |
|---|---|
| queue transport: X:0x4D00 to X:0x4D4F layout, entry words, commit rule, epoch handshake, FAULT conditions | frozen; identical to the older interface |
| ready header words 0 to 3 and the initialization order | frozen |
| ready header words 4 to 15, the reply block | frozen |
| CRE3 fixed header, table descriptors and metadata rules | frozen at format minor 1; new fields only in reserved fields, defined at a higher format minor (minor 2 defines wanted bits 22 to 25) |
| platform contract: shim vectors, accepted shim images, entry state, return rules, memory grants, stack grant G, budget E, output facts | frozen per platform id; a change of E takes a new platform id |
| command encodings of ABI 3.0 and their required effects | frozen |
| source ids 0 to 11 and 14 to 21 at ABI minor 0, 12 and 13 at minor 1, 22 to 25 at format minor 2, and their value ranges | frozen; new ids only at a higher minor |
| control records: the byte format, the kinds, the hue ids, the surfaces and the placement rule | frozen for format minors 0 and 1; minor 2 adds sources 22 to 25 on kind 4 surface 2 and the step tool record, kind 7 on surface 1 (tools 0 and 1); an extension needs a higher format minor, and a new source also needs a higher ABI minor (22 to 25 are the exception, defined at format minor 2 under ABI minor 0) |
| minimum service per block | frozen |
| reply protocol | frozen from ABI minor 2 for DATA END and QUERY q 4; for QUERY q 0 to 3 after their answers are decided |
| minor versions | additive only |

### Internal

These can change with any firmware update:

* the pacing of the ARM: writes per pass, entries per write, the knob reserve, the coalescing intervals;
* the liveness thresholds and the recovery scheduling, never stricter than [Health](#health) states;
* which physical control or MIDI binding feeds a source id, except the surfaces and the placement rule of the engine
  controls;
* the exact light levels of the hues;
* the card file names and the loader;
* the internals of the shim.

### Rules for change

* A minor version only adds: new commands, capability bits, HELLO words, sources and metadata tags.
* New behaviour never comes from a reserved field. It needs a capability bit or a minor, declared by the engine and
  offered by the firmware.
* The firmware never sends a command, field or source that the engine did not declare.
* A change of the transport, of a 3.0 encoding or of an effect in the frozen scope needs a new major version.

| Case | Result |
|---|---|
| an engine of minor 0 on a firmware of a higher minor | loads; the firmware sends only what the engine declared |
| an engine of a higher ABI minor or format minor than the firmware | refused, samples |
| an engine that needs a host capability the firmware lacks | refused, samples |
| an engine for another platform id | refused, samples; rewrap it for that platform and test it again |
| a CRE2 engine on an ABI 3 firmware | refused at the magic check, samples, reason shown |
| a CRE3 engine on a firmware with the older interface | refused at the magic check, samples |

### Same-platform portability

* An engine file built for platform id p loads on every later 3.x firmware that composes p, from the first release
  that ships engine ABI 3.
* A firmware composes p only if it accepts every shim image ever pinned for p. The accepted set grows. It never
  shrinks.
* A shim change that cannot keep an older image acceptable takes a new platform id. Files for the old id are then
  refused with the reason "platform". Rewrap them.
* The platform id names a written contract in the firmware sources. It is not a checksum and not an authentication.
* The firmware also checks the exact composition of the stock program and the integration words. A damaged or foreign
  firmware image is still refused.
* The firmware accepts platform id 1 only with the exact composition that is qualified for it. Platform 1 is qualified
  by the 0.3.1 platform qualification.
* The shim CRC is an integrity check against accidents and wrong tools. It is not an authentication.

## Known limits

### Memory

| Item | Value |
|---|---|
| engine words in P | at most 7,808 (P:0x2180 to P:0x3FFF); the shim takes 384 of the 8,192-word region |
| smallest body | 389 words |
| granted X and Y | windows 0 to 2, 6,288 words |
| stack depth G | 11 locations below the entry (D = 2, H = 2) |
| preloaded X or Y data | not possible: P only is loaded |

### Cycles per block

| Item | Value |
|---|---|
| one block | 163,840 DSP cycles nominal, about 0.666 ms |
| platform budget E | 65,626 cycles, measured on a unit |
| fixed shim overhead F inside the span | 64 to 66 cycles; the largest null-engine span observed was 196 |
| shim save and restore | about 150 cycles, an estimate; outside the span |
| meter work outside the span | about 40 to 60 cycles, an estimate |
| FM engine 2.0, declared cycles | 65,626 cycles; its largest measured normal block was 64,940 cycles |

* E is the largest engine span measured on a unit with no dropout in the audio capture and clean health while the heavy
  reference runs: a stock scene that plays all eight tracks with reverb on. The measurements are in the 0.3.1 acceptance
  record. In them, the armed budget B is above the spans being measured, so the overrun count is a report, not the
  criterion.
* E stands only as measured on the unit. It is not computed from the block period or from other figures, and no reserve
  is added to it or taken from it.
* Do not add other cycle figures to E, or subtract them from the block, to judge a fit. A block of core 0 also contains
  waiting for core 1, so the figures are not additive.
* E is a span of the meter, in the same domain as the declared cycles. It includes F.
* The FM engine 2.0 declares E. In the 0.3.1 acceptance record, its largest normal block was 64,940 cycles and its
  largest initialization block 24,256 cycles, with no overrun, fault, stack mismatch or dropout in three scenes.

### Queue latency

These figures are conditional arithmetic, not wall-clock guarantees. They assume K = 4, entries published as fast as
the ring frees, no new priority entries and no cancellation. The ARM adds its own staging and publication time, which
is not known. The ARM promises no fixed write size and no fixed pass rate.

| Case | Normal blocks | Time |
|---|---|---|
| one ONSET, empty ring | 1 | 0.7 ms |
| largest press at ABI minor 0: 16 staged entries and 4 KILLs, empty ring | 5 | 3.3 ms |
| largest press at ABI minor 1: 22 staged entries and 8 KILLs, empty ring | 8 | 5.3 ms |
| largest press at ABI minor 1, behind 12 knob-only entries | 11 | 7.3 ms |
| any entry already in the ring | at most 4 | at most 2.7 ms |

* While the transport runs, source 15 adds 2 to 4 entries per second at normal tempos. A tempo change adds one
  entry.
* Tempo and transport entries have no latency limit.

| Data through the queue | 256 words | 4,096 words |
|---|---|---|
| DATA at 4 entries per block | about 43 ms | about 0.68 s |

### Engine controls

| Item | Value |
|---|---|
| control records | 16 per engine, 8 bytes each |
| Sample view | 16 pads on each of up to 8 pages; with choices (step tools included) and sounds, 16 choice pads and 16 sound slots |
| engine page | 32 pads and 4 knobs (8 knobs at format minor 2) |
| bank words | 2, 24 bits each, at most 16 fields in all |
| engines with stored values per project | 6; the least recently edited entry is evicted (EC for knobs 1 to 4 and the pads, EK for knobs 5 to 8) |

### File size

| Item | Value |
|---|---|
| USB writer staging area | 15,360 bytes for the whole file |
| USB writer in chunks (firmware after 0.3.2) | 28,672 bytes, staged 15,104 bytes at a time |
| largest CRE3 file over USB, H = 64 | n = 5,098 words, 15,358 bytes: 4,714 engine words |
| largest CRE3 file over USB, H = 4,096 | n = 3,754 words: 3,370 engine words |
| largest CRE3 file | 4,096 + 3 x 8,192 = 28,672 bytes |
| card scan | files under 32,768 bytes |
| card engine-verify | on 0.3.2, answers W_SIZE for a file above 15,360 bytes. That is the verify job's own limit and is not a failed install: check the file with `check3 --card` and the engine list instead. Firmware with the chunked writer verifies engine files up to 28,672 bytes |
| public catalogue | lists rows of up to 28,672 bytes: `card_install_listed` is set in `tools/abi3_usb_policy.json`, so a row over 15,360 bytes is listed (fm.dse 3.0.1 is 25,600 bytes). Without it such rows are refused. `usb_chunked_min_app_build` does not list them; it only selects the route of a listed row (`install` is `card`, from its size): the loader offers a USB write in chunks on firmware with the chunked writer and the card-only message elsewhere |
| card reader | the whole engine region |

* The shim words count against the USB limit. The production shim adds 1,152 bytes to every engine file.
* The USB writer accepts a file only if H + 3n is at most 15,360 bytes.
* The FM engine 2.1.0 file is 15,329 bytes. It fits the USB writer. The fm.dse 3.0.1 file is 25,600 bytes: it needs
  the chunked writer or a card reader.
* Install a larger file with a card reader ([synth.md](synth.md#select-the-fm-engine-with-a-card-reader)). The 0.3.2
  firmware has no append job for larger files.
* Firmware with the chunked writer (from application build `usb_chunked_min_app_build` of `tools/abi3_usb_policy.json`)
  takes files up to 28,672 bytes over USB. `module.py card engine-put` and the web loader send such a file in chunks
  of 15,104 bytes (cmd 10 15, then 10 16 per chunk). The unit checks each chunk as it arrives, appends it to
  `name.dst` and reads it back, and reads `name.dst` whole for its CRC-32 before it renames it to `name.dse`. An
  interrupted transfer leaves `name.dse` as it was. The next put or verify of that name removes the partial `name.dst`.
  Files of at most 15,360 bytes go as before (cmd 10 0E). On older firmware the tools refuse a larger file after the
  version query and send nothing else. On firmware with the chunked writer `card engine-verify` (cmd 10 0F) of a file
  of 15,361 to 28,672 bytes reports its size and CRC-32; 0.3.2 refuses it as too large.
* `python3 -I tools/engine_file.py check3 --card myeng.dse` (also `inspect3`) applies the card loader's bound of
  28,672 bytes instead of 15,360 and adds `install` (`usb` or `card`) and `classification` to the result. A file above
  15,360 bytes passes as "card install only"; without `--card` it is refused with a hint. Every other check is the same.
  A catalogue entry for such a file may carry `"install": "card"` (it is derived from the size; a stated value must
  agree). The web loader lists it as a card install and offers no USB write, unless the connected unit has the
  chunked writer.

### Load time

* The bootstrap sends about 25.6 us per word. An 8,192-word body adds about 83 ms of wire time over a 4,958-word
  engine, plus its card reads.
* A DSP load outside a pack load loses every sample. Per-project engines are therefore not part of engine ABI 3.

## The FM engine port

The FM engine 2.0.0 is the FM engine of 0.3.0, ported to engine ABI 3. It keeps the file name `fm.dse`, so a pack that
selects FM needs no change. In the reference scenes in the emulator, its output is word for word the output of FM 1.0.0.
FM 2.1.0, the file of 0.3.2, adds one output scaling step to the 2.0.0 engine. It was built to play 6 dB louder
than 2.0.0.
The measured unit level of the released file is in the [release notes](../../RELEASE-NOTES-0.3.2.md#engine-files).
Engines ship on their own cadence; the [changelog](../../changelog.md) lists each release.
