# MIDSL

MIDSL is an iPlug2 MIDI processor with a text-based sequencer. It follows the host transport and generates mono/polyphonic MIDI from a small DSL. Its embedded CodeMirror editor provides syntax highlighting and flashes the rhythm token at the current transport step.

## Quick start

1. Insert the plugin on a MIDI-capable track in your DAW.
2. Route its MIDI output to an instrument or MIDI monitor.
3. Start host playback.

A new instance opens with this program already in the editor and active:

```txt
rhythm o
scale_degree 1
key c
octave 3
scale maj
velocity 100
degree_shift 0
transpose 0
channel 1
```

In 4/4, this generates **C3, E3, and G3** on rhythm steps 1, 3, and 4. Step 2 is a rest. You do not need to press **Apply** for the initial program.

Edit the text and press **Apply**, or press **Cmd+Enter** on macOS / **Ctrl+Enter** on Windows, to activate changes immediately. Clearing the text and applying it disables new generated notes. Invalid programs also disable new generated notes; the previous valid program is not restored. Transport highlighting pauses while an edit is unapplied and resumes after Apply.

## Documentation

- [Complete DSL reference](DSL.md)
- [Build and DAW smoke-test instructions](BUILD.md)
- [CodeMirror editor development](editor/README.md)

Values support multi-bar modifiers, nested subdivisions, juxtaposed per-bar groups, and comma-delimited stacks: `scale_degree [1 2 3 5] / 2` spreads the pattern across two bars, `rhythm [ [x x] x x x ]` plays 8th, 8th, 4th, 4th, 4th, `rhythm [x o x x][x x x x]` defines a two-bar pattern, and `scale_degree [1,3,5]` plays a triad. Rhythm tokens control note lifetime: `x` triggers a note, `o` releases it, and `-` sustains it (`rhythm [x - - -]` holds one note across the bar). See [nesting and subdivisions](DSL.md#values-nesting-and-subdivisions), [Stacks](DSL.md#stacks-commas-group-simultaneous-voices), [Multi-bar patterns](DSL.md#multi-bar-patterns--and-) and [Holds](DSL.md#holds-sustaining-notes-with--).

## Build on macOS

From the repository root:

```bash
cd MIDSL
xcodebuild -project projects/MIDSL-macOS.xcodeproj -scheme "macOS-VST3" -configuration Debug build
```

See [BUILD.md](BUILD.md) for AU builds, installation paths, validation, and VST3 SDK troubleshooting.

## Download

Prebuilt macOS VST3 and AudioUnit bundles are attached to [GitHub Releases](https://github.com/mpasserini/midsl/releases). The bundles are ad-hoc signed and not notarized; see the release notes for the Gatekeeper workaround.

Release builds are universal binaries that run natively on Apple Silicon and Intel Macs. They require **macOS 13 (Ventura) or newer** on either architecture. The version reported by the plug-in is defined in `config.h` and is bumped manually per release — see [Versioning](BUILD.md#versioning).

## License

MIDSL is released under the [GNU General Public License v3.0](LICENSE.md). The plugin bundles embed a CodeMirror-based editor whose third-party runtime licenses are listed in `THIRD_PARTY_LICENSES.txt` inside each bundle. Dependencies such as iPlug2, PEGTL, and the CodeMirror packages keep their own licenses (see their repositories).
