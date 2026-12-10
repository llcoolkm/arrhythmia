# Arrhythmia quick start

1. **Back up.** Turn the unit off, remove the microSD card and copy it to your computer.
2. **Download** the Novation firmware 2.0.1: <https://components.novationmusic.com/api/v2/firmwares/169/file>.
3. **Connect.** Put the card back. Close Novation Components and all other music applications. Connect the unit by
   USB and turn it on.
4. **Install.** Open <https://llcoolkm.github.io/arrhythmia/web/> in Chrome. Press **Connect MIDI**, select the
   downloaded file and press **Install**.
5. **Confirm.** Press **Play** on the unit when it flashes. The installation takes approximately half a minute. The
   unit then restarts.
6. **Add the FM engine.** Pluggable engines load on track 8. Open the [loader](https://llcoolkm.github.io/arrhythmia/web/loader.html), connect and
   scan the card. Add the published `fm.dse` 3.0.1 and select it for a pack
   ([engines](synth.md#engines-on-track-8)). It needs firmware build 7466 or later. It replaces `fm.dse` 2.1.0 of
   0.3.2, 2.0.0 of 0.3.1 and 1.0.0 of 0.3.0. The formant, Rings and 303 engines install the same way
   ([engines.md](engines.md)). Save project
   edits, then load the pack on the unit in the stock Packs view.
7. **Play.** Play pads on track 8 to hear the FM synth. Macro 6 sets the FM depth.
8. **Select a sound.** Open the Sample view and tap the pads of rows 3 and 4. Each tap selects a sound
   and plays it. Press Down for the same 16 sounds under the second algorithm ([synth](synth.md)).

Troubleshooting, the return to stock and all other procedures: [install guide](install.md).
