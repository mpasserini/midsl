# MIDSL

MIDSL is a MIDI sequencer (VST3/AU) which allows creating your sequences using a concise yet powerful DSL (domain-specific language). The idea is to keep rhythm, harmony and musical lines (melodies and chords) separate. At the same time the sequencer allows programming complex rhythms which can also be applied to drums.

## Quick start

1. Insert the plugin on a MIDI-capable track in your DAW.
2. Route its MIDI output to an instrument or MIDI monitor.
3. Start host playback.

Here's a simple program you should try (copy paste it into the box), just an example of the basic capabilities:

```txt
rhythm [x o x x]
scale_degree 1
key c
octave 3
scale maj
velocity 100
degree_shift 0
transpose 0
channel 1
```

You should press **Apply** and start hearing MIDI notes being played.

Note: If your DAW of choice is Reaper, I recommend clicking on "+" on the Plugin, and "Send all keyboard input to plug-in", otherwise the keyboard's space and arrows buttons might not work.

Watch the full **video tutorial on Youtube** by clicking the picture below:

<a href="https://www.youtube.com/playlist?list=PLD27o2mXglxU">
  <img src="https://img.youtube.com/vi/3n8CxyvnZCk/hqdefault.jpg"
       alt="Watch the video tutorial" width="180">
</a>

For details on how to write sequences, look at the DSL reference linked in the next section.

## Documentation

- [Complete DSL reference](DSL.md)
- [Build and DAW smoke-test instructions](BUILD.md)
- [CodeMirror editor development](editor/README.md)

## Download

Prebuilt macOS VST3 and AudioUnit bundles are attached to [GitHub Releases](https://github.com/mpasserini/midsl/releases). The bundles are ad-hoc signed and not notarized; see the release notes for the Gatekeeper workaround.

**Note for REAPER users:** use the **VST3** bundle only. REAPER does not enumerate AudioUnit MIDI-processor (`aumi`) plug-ins, so the AU bundle never appears in its FX list — a known host limitation, not a defect in the bundle (see [this JUCE forum discussion](https://forum.juce.com/t/au-midi-effect-solved/19510)). Hosts that support AU MIDI effects, such as Logic Pro or AUM, can load either format.

Release builds are universal binaries that run natively on Apple Silicon and Intel Macs. They require **macOS 13 (Ventura) or newer** on either architecture. The version reported by the plug-in is defined in `config.h` and is bumped manually per release — see [Versioning](BUILD.md#versioning).

## Build on macOS

See [BUILD.md](BUILD.md) for detailed offline build instructions.

## Donations

If you enjoy these modules, please consider supporting the author with a donation:

<a href="https://paypal.me/mp4ss" target="_donate"><img src="https://www.paypalobjects.com/en_AU/i/btn/btn_donateCC_LG.gif" border="0" alt="Donate with PayPal"/></a>

## License

MIDSL is released under the [GNU General Public License v3.0](LICENSE.md). The plugin bundles embed a CodeMirror-based editor whose third-party runtime licenses are listed in `THIRD_PARTY_LICENSES.txt` inside each bundle. Dependencies such as iPlug2, PEGTL, and the CodeMirror packages keep their own licenses (see their repositories).
