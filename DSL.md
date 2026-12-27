# Midilang DSL

This guide describes the behavior currently implemented in **MIDSL**.

## Quick start

A new plugin instance opens with the following program in the CodeMirror editor:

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

You should change from rhythm o to e.g. [x x o x]. After editing the text, press **Apply**, or **Cmd+Enter** on macOS / **Ctrl+Enter** on Windows, to parse and activate the new program immediately. Clearing the text and applying it disables new generated notes. An invalid program also disables new generated notes rather than restoring the previous valid program. The editor highlights syntax and flashes the rhythm token for the current transport step; this transport highlight pauses while the text has unapplied changes. When the rhythm references variables, the reference tokens flash following the tempo, and the tokens inside the referenced definitions flash only while it is their turn to play.

## Assignments and defaults

Write one assignment per line, in any order: the key, whitespace, then the value. Assignments do not use `=` to keep the syntax compact, since the key or variable name being assigned is always the leftmost word.

```txt
key value
```

Lines starting with `#` or `//` are comments and are ignored; a comment may also follow a value on the same line.

Keys are case-insensitive. Values may be scalars or square-bracket sequences, both nestable; sequences must not be empty.

| Key | Required | Accepted form | Default when omitted |
| --- | --- | --- | --- |
| `rhythm` | Yes | `x`, `o`, `-`, `0`, `[x o x x]`, or any nested value tree (see below) | `0` |
| `scale_degree` | No | Nonzero integer or nested sequence of nonzero integers | `1` |
| `note` | No | MIDI note number (`0..127`) or note name with octave (`C4`, `db3`, `g#2`), or nested sequence/stack | — |
| `velocity` | No | Integer or nested sequence of integers | `100` |
| `key` | No | Note name or nested sequence of note names | `c` |
| `octave` | No | Integer or nested sequence of integers | `3` |
| `scale` | No | Scale name or nested sequence of scale names | `ionian` |
| `degree_shift` | No | Integer or nested sequence of integers | `0` |
| `transpose` | No | Integer or nested sequence of integers | `0` |
| `channel` | No | Integer between `1` and `16`, or nested sequence/stack of channel numbers | `1` |

A missing `rhythm`, empty brackets, or an invalid token makes the whole program invalid.

Values describe time as a tree: brackets subdivide the bar, a single item in brackets equals the bare item, commas group simultaneous voices into stacks, and `/ n` / `* n` modifiers apply to any node. See [Values: nesting and subdivisions](#values-nesting-and-subdivisions), [Stacks](#stacks-commas-group-simultaneous-voices) and [Multi-bar patterns](#multi-bar-patterns--and-).

## `rhythm`

`rhythm` divides every bar into an equally spaced step grid:

```txt
rhythm [x o x x]
```

- `x` triggers a note on that step (note-on).
- `o` releases the voice's sounding note on that step (note-off); the voice stays silent until its next `x`.
- `-` holds: no messages are scheduled, and the voice's sounding note sustains through the step.
- Tokens are case-insensitive. `0` and `1` are aliases for `x`; `rest` and `.` are aliases for `o`; `hold` is an alias for `-`.
- The number of items is the number of steps per bar; nested brackets subdivide individual steps (see [Values: nesting and subdivisions](#values-nesting-and-subdivisions)).
- A bare scalar is a one-step grid: `rhythm x` plays one note per bar.

In 4/4, four steps are quarter notes and eight steps are eighth notes. More generally, the steps always divide the current bar evenly, including in other time signatures.

### Holds: sustaining notes with `-`

`-` sustains whatever note is already sounding on that voice, so a note can last any number of steps:

```txt
rhythm [x - - -]
```

Triggers the note on step 1 and holds it for the whole bar.

Holds pair with stacks by voice index like every other field, so each voice of a chord can sustain independently:

```txt
rhythm [x,x,x -,o,o]
```

Voice 1 holds its note through the second step, while voices 2 and 3 release theirs at the half bar.

A hold with no note sounding (for example, a `-` before any `x` on that voice) does nothing, and a slot containing only holds generates no MIDI events.

## `scale_degree`

`scale_degree` contains **scale degrees**, not chromatic semitone offsets:

```txt
scale_degree [1 2 3 4# 5 6 7b]
```

A bracket sequence is the general form; a single degree may also be written bare (`scale_degree 1`). Degrees may be positive or negative, but never zero: the degree below 1 is `-1`. Degree 1 is the tonic (key); each higher integer moves one step up the selected scale, and each degree below 1 moves one step down, so in C major `-1` is B and `-2` is A. Degrees wrap by octave every scale step count (e.g., every 7 steps for standard scales).

### Chromatic alterations (`#` and `b`)

You can add chromatic alterations to any scale degree using `#` (sharp / raise by 1 semitone) or `b` (flat / lower by 1 semitone):

- `4#` raises the 4th degree by 1 semitone (augmented 4th / tritone).
- `7b` lowers the 7th degree by 1 semitone (minor 7th).

Multiple accidentals are supported (e.g., `2##` or `3bb`).

For C ionian at octave 3:

| Degree | Pitch | MIDI note |
| --- | --- | --- |
| -2 | A2 | 45 |
| -1 | B2 | 47 |
| 1 | C3 | 48 |
| 2 | D3 | 50 |
| 4# | F#3 | 54 |
| 7 | B3 | 59 |
| 7b | Bb3 | 58 |
| 8 | C4 | 60 |

The active `scale_degree`, `key`, `octave`, `scale`, `degree_shift`, and `transpose` at each rhythm step determine the emitted pitch. Final MIDI note numbers are clamped to `0..127`.

## `key`

`key` sets the tonic used by degree 1:

```txt
key c#
```

It can also vary across the bar:

```txt
key [c d eb f#]
```

Note names are case-insensitive and contain a letter plus an optional accidental:

- Naturals: `c d e f g a b`
- Accidentals: `cb c# db d# eb fb e# gb g# ab a# bb b#`

The octave is assigned separately with `octave`. Enharmonic spellings retain their octave displacement: `key cb` with `octave 3` sounds as B2, while `key b#` with `octave 3` sounds as C4.

## `octave`

`octave` sets the octave of the base note:

```txt
octave 3
```

or:

```txt
octave [3 3 4 2]
```

Midilang uses the convention **C3 = MIDI note 48**. Integer octaves outside the normal MIDI range are accepted, but the resulting note number is clamped to `0..127`.

## `scale`

`scale` selects the mode used to interpret melody degrees:

```txt
scale dorian
```

or:

```txt
scale [ionian lydian aeolian mixolydian]
```

Scale names are case-insensitive. The built-in intervals are semitone offsets from the root:

| Scale | Aliases | Intervals |
| --- | --- | --- |
| `ionian` | `maj` | `0 2 4 5 7 9 11` |
| `dorian` | — | `0 2 3 5 7 9 10` |
| `phrygian` | — | `0 1 3 5 7 8 10` |
| `lydian` | — | `0 2 4 6 7 9 11` |
| `mixolydian` | — | `0 2 4 5 7 9 10` |
| `aeolian` | `min` | `0 2 3 5 7 8 10` |
| `locrian` | — | `0 1 3 5 6 8 10` |

### Custom scales and variables

You can define custom scales using explicit semitone interval sequences or reusable scale variables:

```txt
new_scale_1 0 2 4 5 7 9 11
scale [new_scale_1 maj min dorian]/4
```

or with brackets:

```txt
scale [0 3 5 6 7 10]
```

Custom scales can have any number of notes (pentatonic, heptatonic, 12-tone, etc.), and octave wrapping automatically adapts to the number of notes in the active scale.

For example, with `key c` and `octave 3`, degree 3 produces E3 in `ionian` and Eb3 in `dorian` or `aeolian`.

## `degree_shift`

`degree_shift` shifts scale degrees along the selected scale:

```txt
degree_shift 1
```

or:

```txt
degree_shift [1 2]
```

- `degree_shift 0` means `scale_degree` is not modified.
- `degree_shift 1` shifts all notes of `scale_degree` up by 1 step to the next element of the scale.
- `degree_shift [1 2]` shifts the first half of the notes up by 1 step and the second half up by 2 steps.
- `degree_shift -1` shifts down by 1 scale step.

All nesting, subdivisions, stacks, and modifiers (`*` and `/`) apply to `degree_shift`.

## `transpose`

`transpose` shifts notes by chromatic semitones:

```txt
transpose 1
```

or:

```txt
transpose [1 2]
```

- `transpose 0` means no transposition.
- `transpose 1` shifts all notes up by 1 semitone.
- `transpose [1 2]` shifts the first half of the notes up by 1 semitone and the second half up by 2 semitones (1 tone).
- `transpose -1` shifts down by 1 semitone.

All nesting, subdivisions, stacks, and modifiers (`*` and `/`) apply to `transpose`.

## `velocity`

`velocity` is either one integer for every generated note:

```txt
velocity 127
```

or a sequence mapped across the rhythm steps:

```txt
velocity [60 127 80 100]
```

Values are clamped to the MIDI range `0..127`.

## Sequence mapping and stretching

Every value is a tree that covers a window of time (one bar by default). At any moment, the active value of a field is the tree item whose time slice contains that moment.

When a field has fewer items than the rhythm has steps, its items stretch: `scale_degree [1 2]` under `rhythm [x o x x]` gives degree 1 the first half of the bar and degree 2 the second half. When a field has more items than the rhythm has steps, several items share one step and the rhythm samples them: the mapping is based on the rhythm step position, **not** on the number of preceding `x` tokens. Rests therefore do not create a separate scale_degree cursor.

For a flat field of length `M` on a window of `N` rhythm steps, the selected zero-based item index at step `i` is `floor(i * M / N)` — for example, with four rhythm steps and eight scale_degree values, the selected indices are `0, 2, 4, 6`. Nested and modified trees generalize this by proportion; see [Values: nesting and subdivisions](#values-nesting-and-subdivisions).

### Stretch example

```txt
rhythm [x o x x]
scale_degree [1 2]
```

The scale_degree stretches to `[1 1 2 2]`, so the steps produce degree 1, a rest, degree 2, and degree 2.

## Values: nesting and subdivisions

Values are trees. Square brackets subdivide time: a bracket with `k` items divides its allotted duration into `k` equal parts, and items may themselves be bracketed. A single item in brackets is equivalent to the item without brackets, so a plain scalar is a one-item pattern.

```txt
rhythm [ [x x] x x x ]
```

The bar divides into four quarters; the first quarter divides into two eighths. This plays **x (8th), x (8th), x (4th), x (4th), x (4th)**.

Nesting can go as deep as you like:

```txt
rhythm [ [[x x x] o] x [x x o x x] x ]
scale_degree [ 1 [2 4] 4 [5 4 [3 [4 5] ] ]]
```

The first line is a bar of quarter notes where the first quarter splits into two eighths, the first of those eighths is itself a triplet, and the third quarter is a quintuplet. The second line gives the melody degrees `1, 2, 4, 4, 5, 4, 3, 4, 5`, each spanning the same amount of time as the rhythm slots it covers.

This applies to every assigned value, including future ones:

- `rhythm [x o x x] * 2` and `rhythm [x o x x] / 2` change the step grid (below).
- `octave [3 3 4 4]` holds octave 3 for the first half of the bar, octave 4 for the second half.
- `scale_degree [1 /2 2]` gives degree 1 two thirds of the bar and degree 2 one third.

Because a value tree describes time rather than a flat list, non-rhythm fields do not trigger notes. The rhythm tree decides **when** notes fire; the other trees decide **which value** is active at each of those moments.

## Stacks: commas group simultaneous voices

A comma-separated group inside brackets is a **stack** of parallel voices that sound at the same time. You can use them to define, for example, chords. Whitespace still separates time slots; commas separate voices within a slot.

```txt
scale_degree [1,3,5]
```

One slot holding three parallel degrees: every rhythm hit plays **C, E and G simultaneously** (a triad, over the default `rhythm [x o x x]`).

```txt
rhythm [x,o,x x,x,x x,x,x x,x,x]
scale_degree [1,3,5]
```

Four slots (one per beat), each a three-voice stack. On the first beat the middle voice is `o`, so **only the lower and higher notes play** (C and G); the other beats play the full stack C, E, G.

Stacks exist in every field and pair by voice index: note *k* takes each field's voice *k*, wrapping within that field's stack. A field without stacks gives every voice the same value, so plain programs behave exactly as before.

```txt
velocity [100,90,80]   voice 1 -> 100, voice 2 -> 90, voice 3 -> 80
octave [3,4]           voice 1 in octave 3, voice 2 in octave 4 (voice 3 wraps to 3)
```

More stack rules:

- Stack items may be any value: `scale_degree [1,[2,3]]` plays degree 1 on voice 1 while voice 2 subdivides its slot into degrees 2 and 3.
- `[1, 3, 5]` (whitespace after a comma) is the same stack; `[1 2,3]` is slot `1` followed by the stacked slot `2,3`.
- A comma at the top level groups parallel voices exactly like brackets: `scale_degree 1,3,5` is the same as `scale_degree [1,3,5]`.
- Modifiers and nesting compose with stacks: `scale_degree [1,3,5] * 2` plays the triad twice per bar; `scale_degree [1,3,5][2,4,6]` plays different triads in two juxtaposed bars.
- At most 32 items per stack.

Because stacks are polyphonic, generated output is no longer limited to one note at a time; see [Note and MIDI behavior](#note-and-midi-behavior).

Each voice has independent note-on, note-off, and hold behavior (x o -), that's a compact representation of polyphonic voice articulation. You can independently control the duration of individual chord tones without introducing separate tracks.

### Juxtaposed groups: one group per bar

Several bracket groups written side by side define successive bars:

```txt
rhythm [x o x x][x x x x]
```

This is a **two-bar rhythm**: group 1 plays in bar 1, group 2 in bar 2, and the two-bar pattern repeats. The same works for every field, mixed with bare scalars:

```txt
scale_degree [1 2 3 5][5 4 3 2]
octave 3 [4 4]
```

The melody plays degrees 1 2 3 5 in bar 1 and 5 4 3 2 in bar 2; the octave holds 3 through bar 1 and alternates 4 4 (half notes) in bar 2.

Groups may span different numbers of bars by giving a group its own `/ n`:

```txt
rhythm [x o] / 2 [x x]
```

a three-bar cycle: `x o` across bars 1–2, then `x x` in bar 3. A trailing modifier binds to the group it follows (`[x o x x][x x x x] * 2` doubles the second bar's content within its bar). To compress a multi-group sequence into a single bar, wrap it in an explicit bracket: `[[x o x x][x x x x]]`.

## Variables and Reuse

You can define reusable value fragments as named variables and combine or reference them in other variables or property assignments (`rhythm`, `scale_degree`, etc.):

```txt
a [x o x x]
b [x x o o]
c [a b]
rhythm a b c
```

This is equivalent to writing:

```txt
rhythm [x o x x] [x x o o] [[x o x x] [x x o o]]
```

Variables support nested references, repetition/span modifiers (`*` and `/`), and arbitrary complexity. Circular references are detected and reported as parse errors.

## Multi-bar patterns (`*` and `/`)

Multi-bar modifiers may follow any node — bracketed or not, at the top level or nested:

- `/ n`: the node occupies `n` of its parent's slots. At the top level this means the pattern spans `n` bars.
- `* n`: the node's content repeats `n` times within its own slot.

### Spanning bars with `/`

```txt
rhythm [x o x x]
scale_degree [1 2 3 5] / 2
```

The four melody values are distributed across two bars rather than one: each value now covers half a bar, and the melody pattern cycles every two bars. With the rhythm firing on steps 1, 3, and 4 of each bar, the program plays C3 D3 D3 | E3 G3 G3. A four-bar melody is written as `scale_degree [1 2 3 5 1 2 3 5] / 4` or, shorter, `scale_degree [1 2 3 5] * 2 / 4`.

### Repeating per bar with `*`

```txt
rhythm [x o x x]
scale_degree [1 2 3 5] * 2
```

The melody plays twice per bar: its eight values are sampled onto the four rhythm steps, so each bar produces C3 C3 E3.

### Applying the modifiers to `rhythm`

`rhythm` takes the same modifiers, and because the rhythm defines the step grid they change the grid itself:

```txt
rhythm [x o x x] * 2
```

The pattern plays twice per bar: eight equally spaced steps (eighth notes in 4/4) following `[x o x x x o x x]`.

```txt
rhythm [x o x x] / 2
```

The four steps are distributed across two bars: two steps per bar, each a half note in 4/4 — `x o | x x`. This is how longer multi-bar grooves are written, e.g.:

```txt
rhythm [x o o o x o o o x o o o x o x x] / 4
scale_degree [1 2 3 5] / 4
```

a four-bar phrase with four quarter-note steps per bar and the melody stretched over all four bars.

### Rules

- Modifiers are allowed on `rhythm`, `scale_degree`, `velocity`, `key`, `octave`, `scale`, `degree_shift`, `transpose`, and `note`, on bracket sequences and scalars (`octave 3 / 4` holds octave 3 for four bars; `[ [x x] /2 o o ]` gives the first pair two thirds of the bar). The same applies to `channel` (see below).
- `* n` repeats the node's content `n` times within its own slot; `/ n` makes the node occupy `n` of its parent's slots (top level: `n` bars).
- The rhythm tree defines the grid: without modifiers the top level is one bar; with `/ n` the rhythm's pattern cycle covers `n` bars.
- Every other field maps onto that grid with the proportional stretch mapping from the previous section, applied over the field's own pattern window; the window cycles with the field's own span.
- Patterns are anchored to the host timeline: an `n`-bar pattern always starts at a bar line of the host position, and all fields stay in phase with each other.
- Factors must be positive integers up to 1000000.

## `note`

`note` allows specifying direct MIDI note numbers (`0..127`) or note names with explicit octaves (`C4`, `db3`, `g#2`, case-insensitive) instead of relying on scale degrees, keys, and octaves:

```txt
note 36
velocity [100 127 100 127]
rhythm [x o x x x o x]*2
channel 10
```

- Accepts raw integers (`0..127`) or note names with octaves (e.g., `c3`, `f#4`, `bb2`).
- Supports nesting, subdivisions, multi-bar modifiers (`*` and `/`), and stacked simultaneous voices (`note [36,38 38 40 36,38]`).
- When `note` is specified, it overrides `scale_degree`, `key`, `octave`, `scale`, `degree_shift`, and `transpose`.
- Final note numbers are clamped to `0..127`.

## `channel`

`channel` sets the MIDI channel (1–16) used by the block's generated notes:

```txt
channel 1
```

Like every other field, it can vary over time. Channels are sampled at each rhythm step, so a sequence routes different hits to different channels — for example, splitting a drum pattern across channels:

```txt
rhythm [x x x x]
note [36 42 38 42]
channel [10 10 10 1]
```

- Accepts integers `1`..`16`, nested sequences, stacks, and the `*` / `/` modifiers: `channel 1 / 4` keeps channel 1 for four bars; `channel [1 2] * 2` alternates channels every eighth note.
- A stack sounds the note on several channels at once (`channel [1,2]` doubles every hit on channels 1 and 2).
- A note-off is always sent on the channel the note-on used, even when the channel changes afterwards.
- Channel numbers outside `1`..`16` make the program invalid.

## Parts (`name:`)

A line containing only `name:` — a name followed by a colon — opens a **part**. Every assignment after the header belongs to that part, until the next header:

```txt
bd:
rhythm [x o x x]
note 36
channel 10

snare:
rhythm [o o x o]
note 38
channel 10

melody:
rhythm [x x o o]
scale_degree [1 2 3 5]

sequence bd,snare,melody bd,snare
```

- A part is a complete program: it has its own `rhythm` (required), `note` or `scale_degree`, `velocity`, `channel`, and so on. Fields a part does not mention use their defaults — a part with only a `rhythm` plays C3, and `rhythm o` keeps a part silent.
- Without a `sequence` line, all parts play in parallel (each behaves like a `---` block).
- Variables can be defined anywhere in the program (inside or outside parts) and used in any part.
- Part, variable, and pattern names share one namespace: a name can only be defined once.
- An empty part (a header with no assignments), a part without `rhythm`, or a duplicate name is a parse error.

## Patterns and the sequence line

A definition whose value names only parts or other patterns is a **pattern** — a named group that can be arranged by the `sequence` line:

```txt
pattern_a bd,snare,melody1*2
pattern_b bd,snare,melody2

sequence pattern_a pattern_a pattern_b
```

- `sequence` is a reserved word. It may appear at most once per program (per `---` block), anywhere in the text; parts and patterns may be defined before or after it.
- Items separated by whitespace play one after another; items separated by commas sound at the same time. Patterns and inline groups mix freely: `sequence pattern_a bd,snare pattern_b`.
- Every `sequence` item must name a part or pattern defined in the same program. Parts and patterns the sequence never references are allowed — they stay defined but simply do not play (and do not flash in the editor). This makes patterns usable as a palette of alternative arrangements.
- Patterns may reference other patterns; circular references are errors. A pattern may also contain successive groups (`pattern_a bd,snare,melody1 bd,snare,melody2`), but inside a comma group only parts are allowed.
- A group lasts as long as its longest item (a part's `rhythm` span, times any `* n`); shorter parts **loop** until the group ends. Nothing is stretched — repetition never changes the tempo. Entries always start at a bar line, and the whole sequence cycle repeats, anchored to the host timeline.
- `* n` after an item repeats it: on a part it multiplies that item's window (`melody1*2` reserves two cycles of the group), and on a pattern it repeats the whole pattern. In a sequence context this is the same as writing the item twice.
- `/` is not allowed in pattern or sequence lines.
- When a `sequence` line is present, all field assignments must live inside parts; a field assignment outside any part is an error.
- A part's fields restart at each of its entries: a melody begins its pattern again every time the sequence reaches it. A note held at the end of a part's window sustains until that part's next entry, or until transport stop.
- In the editor, a pattern line's own tokens flash while their group plays — group by group, on the pattern's own timeline — and the `sequence` line's item tokens flash while the groups they reference play. A silent part (a gap between its entries) does not flash at all.
- Sequence cycle length is bounded (1000 bars), as is the number of events a part may expand to.

## Multi-part programs (`---`) — deprecated

`---` separates a program into independent parts that all play simultaneously. It is kept for compatibility with saved projects; new programs should use [parts](#parts-name) instead. The two constructs compose: each `---` block may contain its own parts, patterns, and `sequence` line.

You can combine multiple independent sequences (such as a melody and various drum tracks) in the same editor by separating them with a line containing `---`:

```txt
rhythm [x o x x]
note [C3 E3 G3 B3]
channel 1
---
rhythm [x o x o]
note 36
channel 10
---
rhythm [x x x x]
note 42
velocity [80 120 100 120]
channel 10
```

- Each block between `---` separators is parsed as an independent program with its own `rhythm`, `note`/`scale_degree`, `channel`, etc.
- All blocks are evaluated and played simultaneously in parallel on the host transport.- Playback requires a running host transport with valid position, tempo, and time-signature information.
- Sequencing starts from the current host position; it does not wait for the next bar.
- Scheduling runs continuously across audio blocks and uses per-block MIDI sample offsets.
- Host PPQ positions and tempo determine the timing.
- The current time signature determines the bar length:

```txt
beats per bar = numerator * 4 / denominator
```

Here, beats are quarter-note beats. Every rhythm item spans an equal share of its enclosing bracket's duration, so an unmodified `rhythm [x o x x]` gives a step duration of `beats per bar / 4`, nested and modified trees subdivide that bar proportionally, and a top-level `/ n` stretches the cycle across `n` bars.

## Note and MIDI behavior

- Generated output is polyphonic when stacks are used and monophonic per voice otherwise.
- Before a new generated note-on on a voice, the plugin sends a note-off for that voice's previous note if one is still active.
- `o` sends an immediate note-off for that voice at the step's sample position; the voice stays silent until its next `x`.
- `-` schedules no messages: the voice's active note sustains through the step and ends at that voice's next `x` or `o`, when its stack disappears, or when transport stops.
- Applying an empty or invalid program prevents new generated notes, but does not itself send a note-off for already active notes.
- On transport stop, all active generated notes are turned off and the runtime position state resets.
- The applied program text is stored in the plugin state: saving the project preserves it, and reloading the project (or the same track) restores the editor content, already applied. Unapplied edits are not saved.
- Incoming note, aftertouch, control-change, program-change, and pitch-bend messages are forwarded.
- Generated notes use the active `channel` value at each step (default channel 1); note-offs reuse the channel of their note-on.

## Minimal program

```txt
rhythm x
```

All other settings use their defaults. This emits C3 with velocity 100 (default value) at the start of every bar while the host transport is running. `rhythm [x]` is equivalent.
