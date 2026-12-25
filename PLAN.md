# Midilang project plan

MIDSL is a VST/VST3/AudioUnit MIDI processor hosted in a DAW. It follows host transport start/stop state, song position, tempo, and time signature, and provides a CodeMirror editor for writing a small sequencing DSL with syntax and current-step highlighting.

For the implemented behavior, see the [current DSL reference](DSL.md). For build and usage instructions, see the [plugin README](README.md).

## DSL example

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

This is also the default text and active program when a new plugin instance loads.

## Sequencing model

- `rhythm` divides one bar into equally spaced steps. `x` triggers a note, `o` releases the sounding note, and `-` holds it. In 4/4, four tokens represent quarter notes and eight tokens represent eighth notes.
- `scale_degree` contains degrees relative to the selected scale, key, and octave. In the example, `maj` selects the major/ionian scale.
- `degree_shift` shifts scale degrees along the scale (e.g. `0`, `1`, `[1 2]`, `-1`).
- `transpose` shifts notes by chromatic semitones (e.g. `0`, `1`, `[1 2]`, `-1`).
- `velocity` can be one value for all notes or a sequence such as `[60 100 80 90]`.
- `scale`, `key`, `octave`, `degree_shift`, and `transpose` can also be scalar values or sequences.
- Any value is a tree: brackets subdivide duration into equal parts per item at any depth, and `/ n` / `* n` modifiers apply to any node. The program is parsed with a PEGTL grammar (see `MidilangParser.h` and the `PEGTL/` submodule).

## Sequence stretching

Sequences are mapped onto the rhythm grid by position. For example:

```txt
rhythm [x o x x]
melody [1 2]
```

The melody stretches to `[1 1 2 2]`. The resulting steps are degree 1, a rest, degree 2, and degree 2.

## Editing behavior

The initial program is active immediately. After an edit, pressing **Apply** or Cmd/Ctrl+Enter activates the new program immediately rather than waiting for the next bar. Clearing the text and applying it disables new generated notes. Invalid programs also disable new generated notes instead of restoring the previous valid program. Transport highlighting pauses for unapplied edits so stale token positions are never shown.

## Repository layout

- `MIDSL/`: plugin source, projects, resources, and build instructions.
- `docs/`: current user-facing DSL documentation.
- `Catch2/`, `PEGTL/`, `dev/`, `json/`, `spdlog/`, and `webview/`: supporting libraries and tools.
- `iPlug2/`: the iPlug2 framework now lives as a git submodule of `MIDSL/` (`MIDSL/iPlug2`), pointing at the `midilang` branch of the [mpasserini/iPlug2](https://github.com/mpasserini/iPlug2) fork; all framework patches are committed there.
