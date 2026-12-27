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

## v1.2.0 design: parts, patterns and sequences

Status: implemented on this branch (parser, plugin glue, editor flashing, and docs). The syntax decisions below record the design rationale; the user-facing reference lives in [DSL.md](DSL.md#parts-name) and [Patterns and the sequence line](DSL.md#patterns-and-the-sequence-line).

### Goals

- Replace the ad-hoc `---` parallel separator with **named parts**, and add serial arrangement (song structure). `---` stays working as deprecated sugar.
- Composable levels: parts (voices) → patterns (named groups) → `sequence` (the arrangement).

### Syntax

**Parts** — a line of the form `name:` opens a part; every assignment until the next header belongs to it. A part is a complete mini-program: unmentioned fields use their defaults (a `rhythm`-only part plays C3; write `rhythm o` to keep a part silent). A part must define `rhythm`.

**Patterns** — bare form, no keyword. A line whose value consists solely of references to known parts and/or patterns defines a pattern:

```txt
pattern_a bd,sd,melody1*2
pattern_b bd,sd,melody2
```

Patterns are named sequence fragments: they may contain successive groups (`pattern_a bd,sd,melody1 bd,sd,melody2`) and may reference other patterns. Eager validation: a reference to an unknown name errors immediately ("unknown part 'snaer' in pattern_a") instead of the line silently degrading into a variable definition.

**Sequence** — one line per program, placeable anywhere; `sequence` is the only new reserved word:

```txt
sequence pattern_a pattern_a pattern_b
```

Items may be parts, patterns, or inline groups; levels mix freely (`sequence pattern_a bd,sd pattern_b`).

**Separators and modifiers** — comma = simultaneous, whitespace = successive (the same rule as values). `* n` binds to the item it follows: on a part inside a pattern it repeats that part's cycle within the group window; on an item of the sequence line it repeats the whole pattern. A sequence/pattern item has no fixed parent slot, so `p*2` is equivalent to the value-world `p*2/2`: two playthroughs at the original tempo, twice the window. `/` is rejected in pattern and sequence lines with a clear error (no parent slot to occupy there, and the stretch misreading is too likely). Parenthesized groups are deferred.

**Program-level rules**

- No `sequence` line and no patterns: today's behavior. Parts without a `sequence` line play in parallel (`---` semantics).
- Patterns defined but no `sequence` line: error.
- When a `sequence` line is present, field assignments must live inside parts; bare field assignments outside parts are an error (variables may stay global).
- Parts, variables, and patterns share one namespace; duplicate names are errors. Definitions are order-independent; pattern references are cycle-checked like variables.
- Additional errors: unknown `sequence` item, part without `rhythm`, empty part, more than one `sequence` line.
- Comments (`#`, `//`) are unchanged.
- `---` blocks compose: each block may contain its own parts, patterns, and `sequence`.

### Timing model

- A pattern/group window equals the longest item (part period × repeat); shorter parts **loop** to fill it. Never stretch: stretching dilates events and kills the groove.
- Each group starts anchored at a host bar line; the whole sequence cycle is the sum of group windows, anchored to the host timeline.
- Implementation compiles to the existing slice model: resolve pattern references (ExpandVariables-style, with cycle detection) into a flat ordered group list, then expand each part's per-field slices over the full cycle (offset + repeat) and set every part's cycle period to the sequence length. One `ProgramState` per part keeps independent voice state (as `---` blocks do today); the audio thread keeps sampling slices at `pos mod period` and needs no changes.
- A sustained note at a part's window edge rings until that part's next window or transport stop (same rule as pattern boundaries today; documented).
- Add a cap on total sequence cycle length, in the spirit of `kMaxModifierValue`.

### Work items

- Parser: part headers, bare-pattern detection with eager validation, sequence line, pattern resolution, slice expansion, cycle-length cap.
- `MIDSL.cpp`: leave the `---` path untouched (deprecated); parts + sequence is a new path.
- Editor: token types for part headers, `sequence`, and commas in sequence lines; the JS mini-parser must implement the same resolution/expansion so the transport flash stays aligned; `midilang.test.js` coverage.
- Docs: `DSL.md` sections for parts, patterns, sequence, and the `---` deprecation note; document `#`/`//` comments while there; README mention.
