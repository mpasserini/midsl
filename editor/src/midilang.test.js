import test from "node:test"
import assert from "node:assert/strict"
import {findRhythmRanges, findAllActiveRanges, scanToken, transportRange, transportRanges, tokenizeLine} from "./midilang.js"

const program = "rhythm [x o x x]\nscale_degree [1 2 3 5]\n"

test("finds each rhythm token with source offsets", () => {
  const ranges = findRhythmRanges(program)
  assert.deepEqual(ranges.map(range => program.slice(range.from, range.to)), ["x", "o", "x", "x"])
  assert.deepEqual(
    ranges[1], {from: 10, to: 11, block: 0, index: 1})
})

test("handles compact brackets and case-insensitive assignment names", () => {
  const text = "RHYTHM [X o X]"
  const ranges = findRhythmRanges(text)
  assert.deepEqual(ranges.map(range => text.slice(range.from, range.to)), ["X", "o", "X"])
})

test("returns no ranges for missing or malformed rhythm assignments", () => {
  assert.deepEqual(findRhythmRanges("scale_degree [1 2]"), [])
  assert.deepEqual(findRhythmRanges("rhythm []"), [])
  assert.deepEqual(findRhythmRanges("rhythm [x o\nscale_degree [1]"), [])
})

test("finds bare rhythm tokens without brackets", () => {
  const text = "rhythm x o"
  const ranges = findRhythmRanges(text)
  assert.deepEqual(ranges.map(range => text.slice(range.from, range.to)), ["x", "o"])
})

test("selects the current transport token, including rests", () => {
  const ranges = findRhythmRanges(program)
  const range = transportRange(program, ranges, {playing: true, step: 1, revision: 2})
  assert.equal(program.slice(range.from, range.to), "o")
})

test("handles nested rhythm brackets correctly", () => {
  const text = "rhythm [x [o x] o o o o o o]"
  const ranges = findRhythmRanges(text)
  assert.deepEqual(ranges.map(range => text.slice(range.from, range.to)), ["x", "o", "x", "o", "o", "o", "o", "o", "o"])
})

test("flashes every block's rhythm token across --- separators", () => {  const text = "note 36\nrhythm [x o x o]\nchannel 10\n---\nnote 37\nrhythm [o [x x] o x]\nchannel 10\n---\nnote 38\nrhythm [o x o x]\nchannel 10\n"
  const ranges = findRhythmRanges(text)
  assert.deepEqual(ranges.map(range => text.slice(range.from, range.to)),
    ["x", "o", "x", "o", "o", "x", "x", "o", "x", "o", "x", "o", "x"])
  assert.deepEqual(ranges.map(range => range.block), [0, 0, 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 2])

  // Block 0 at step 3, block 1 at step 2 (the second nested x), block 2 at step 1.
  const active = transportRanges(text, ranges, {playing: true, steps: [3, 2, 1], revision: 2})
    .map(range => text.slice(range.from, range.to))
  assert.deepEqual(active, ["o", "x", "x"])
})

// ---------------------------------------------------------------------------
// Variable references
// ---------------------------------------------------------------------------

const variableProgram = "a [x x]\nb [x x]\nrhythm a b\n"

test("findRhythmRanges resolves variable references to their definition tokens", () => {
  const ranges = findRhythmRanges(variableProgram)
  assert.deepEqual(ranges.map(range => variableProgram.slice(range.from, range.to)), ["x", "x", "x", "x"])
  assert.deepEqual(ranges.map(range => range.from), [3, 5, 11, 13])
  assert.deepEqual(ranges.map(range => range.index), [0, 1, 2, 3])
})

test("rhythm step selects the definition token whose turn it is", () => {
  const ranges = findRhythmRanges(variableProgram)
  // Second half of the bar: the rhythm plays b's first token.
  const active = transportRanges(variableProgram, ranges, {playing: true, steps: [2], revision: 2})
    .map(range => variableProgram.slice(range.from, range.to))
  assert.deepEqual(active, ["x"])
  // Ranges carry the block for multi-part programs.
  assert.deepEqual(ranges.map(range => range.block), [0, 0, 0, 0])
})

test("rhythm references flash on the rhythm line following the tempo", () => {
  const at = progress => findAllActiveRanges(variableProgram, {playing: true, step: -1, absBar: progress, revision: 2})
    .map(range => variableProgram.slice(range.from, range.to))

  // `rhythm a b` is a two-bar cycle: a plays during bar 1, b during bar 2.
  assert.deepEqual(at(0.1), ["a"])
  assert.deepEqual(at(0.6), ["a"])
  assert.deepEqual(at(1.6), ["b"])
  assert.deepEqual(at(1.8), ["b"])
})

test("referenced definitions no longer flash on their own cycle", () => {
  // a's second token covers [0.5, 1) on the definition's own cycle, and b's
  // tokens cover the same windows; neither may flash there.
  const at = progress => findAllActiveRanges(variableProgram, {playing: true, step: -1, absBar: progress, revision: 2})
    .map(range => variableProgram.slice(range.from, range.to))
  assert.deepEqual(at(0.1), ["a"])
  assert.deepEqual(at(1.6), ["b"])
})

test("reference spans propagate to the reference flash windows", () => {
  const text = "a [x x]\nb [x x]\nrhythm a b / 4\n"
  const at = progress => findAllActiveRanges(text, {playing: true, step: -1, absBar: progress, revision: 2})
    .map(range => text.slice(range.from, range.to))

  // Each reference occupies two bars of the four-bar cycle.
  assert.deepEqual(at(0.5), ["a"])
  assert.deepEqual(at(2.5), ["b"])
})

test("variables referenced from other fields flash on that field's timeline", () => {
  const text = "a [1 2 3 4]\nscale_degree a b\nb [5 6]\nrhythm [x x x x]\n"
  const at = progress => findAllActiveRanges(text, {playing: true, step: -1, absBar: progress, revision: 2})
    .map(range => text.slice(range.from, range.to))

  // scale_degree a b spans two bars: a's degrees cover bar 1, b's bar 2, and
  // the reference tokens flash during their own slice.
  assert.deepEqual(at(0.1), ["1", "a"])
  assert.deepEqual(at(0.4), ["2", "a"])
  assert.deepEqual(at(1.6), ["6", "b"])
  // The definitions do not flash on their own cycle.
  assert.equal(at(0.1).includes("3"), false)
})

test("unreferenced variables keep flashing on their own cycle", () => {
  const text = "a [x x]\nrhythm [x o x o]\n"
  const at = progress => findAllActiveRanges(text, {playing: true, step: -1, absBar: progress, revision: 2})
    .map(range => text.slice(range.from, range.to))

  assert.deepEqual(at(0.1), ["x"])
  assert.deepEqual(at(0.6), ["x"])
})

test("chained variable references expand transitively", () => {
  const text = "a [x x]\nb [a a]\nrhythm b\n"
  const ranges = findRhythmRanges(text)
  assert.deepEqual(ranges.map(range => text.slice(range.from, range.to)), ["x", "x", "x", "x"])
  // All four leaves come from a's definition.
  assert.deepEqual(ranges.map(range => range.from), [3, 5, 3, 5])
})

test("cyclic variable references produce no ranges", () => {
  assert.deepEqual(findRhythmRanges("a b\nb a\nrhythm a\n"), [])
})

test("findAllActiveRanges flashes the active token on every line", () => {
  const text = "rhythm [x o x x]\nscale_degree [[1 3 5 8]]\nkey [c f g c]\noctave 3\n"
  const at = progress => findAllActiveRanges(text, {playing: true, step: -1, absBar: progress, revision: 2})
    .map(range => text.slice(range.from, range.to))

  assert.deepEqual(at(0.1), ["1", "c", "3"])
  assert.deepEqual(at(0.35), ["3", "f", "3"])
  assert.deepEqual(at(0.6), ["5", "g", "3"])
  assert.deepEqual(at(0.85), ["8", "c", "3"])
})

test("findAllActiveRanges handles stacks, nesting, comments, and custom variables", () => {
  const text = "# comment\nmy_degrees [1,3,5] [2 4]\n// another comment\nvel [[10 20] 30 40] * 2\n"
  const at = progress => findAllActiveRanges(text, {playing: true, step: -1, absBar: progress, revision: 2})
    .map(range => text.slice(range.from, range.to))

  // First half of the bar: the [1,3,5] stack and the first repetition of [[10 20] 30 40].
  const firstHalf = at(0.04)
  assert.deepEqual(firstHalf.slice(0, 3), ["1", "3", "5"])
  assert.ok(firstHalf.includes("10"))
  // Later slices walk through the remaining leaves of both lines.
  assert.ok(at(0.6).includes("20"))
  assert.ok(at(0.7).includes("30"))
})

test("findAllActiveRanges respects multi-bar spans", () => {
  const text = "melody [1 2] / 2\n"
  const at = progress => findAllActiveRanges(text, {playing: true, step: -1, absBar: progress, revision: 2})
    .map(range => text.slice(range.from, range.to))

  // Bar 1 of the two-bar cycle holds degree 1; bar 2 holds degree 2.
  assert.deepEqual(at(0.5), ["1"])
  assert.deepEqual(at(1.5), ["2"])
})

test("findAllActiveRanges returns nothing when stopped or unapplied", () => {
  const text = "scale_degree [1 2 3 4]\n"
  assert.deepEqual(findAllActiveRanges(text, {playing: false, step: 0, absBar: 0.5, revision: 2}), [])
  assert.deepEqual(findAllActiveRanges(text, {playing: true, step: 0, absBar: 0.5, revision: -1}), [])
})

test("scale definitions are not highlighted during playback", () => {
  const text = "my_scale [0 2 4 5 7 9 11]\nscale_degree [1 2 3 4]\n"
  const ranges = findAllActiveRanges(text, {playing: true, step: -1, absBar: 0.1, revision: 2})
  const activeTexts = ranges.map(range => text.slice(range.from, range.to))
  assert.equal(activeTexts.includes("0"), false)
})

// ---------------------------------------------------------------------------
// Tokenizer (syntax highlighting)
// ---------------------------------------------------------------------------

const demoProgram = `rhythm [x x o x o x o x ]
scale_degree [1,3,5 1 5,7,9,11 1 3 4 1 5 ]
key [c g d f]/8
octave 3
scale [maj min]/4
velocity 100
degree_shift 0
transpose 0
channel 1
---
rhythm [x o o o x o o o]
note 36
channel 10
---
rhythm [o o x o o o x o x o x x o o x o]
note 37
channel 10`

test("no token in the stacked multi-part demo program is marked invalid", () => {
  const invalid = demoProgram.split("\n").flatMap(line => tokenizeLine(line))
    .filter(token => token.type === "invalid")
  assert.deepEqual(invalid, [])
})

test("stack commas, modifiers, separators and comments get their token types", () => {
  assert.deepEqual(tokenizeLine("scale_degree [1,3,5]").map(t => t.type),
    ["propertyName", "punctuation", "number", "punctuation", "number", "punctuation", "number", "punctuation"])

  assert.deepEqual(tokenizeLine("key [c g d f]/8").map(t => t.type),
    ["propertyName", "punctuation", "string", "string", "string", "string", "punctuation", "operator"])

  assert.deepEqual(tokenizeLine("melody [1 2] / 2").map(t => t.type),
    ["propertyName", "punctuation", "number", "number", "punctuation", "operator"])

  assert.deepEqual(tokenizeLine("---"), [{text: "---", type: "keyword"}])
  // Only a lone '---' splits blocks; trailing text makes the dashes junk.
  assert.ok(tokenizeLine("--- trailing comment").some(t => t.type === "invalid"))

  assert.deepEqual(tokenizeLine("# a comment"), [{text: "# a comment", type: "comment"}])
  assert.deepEqual(tokenizeLine("rhythm [x o x x] // swing").map(t => t.type),
    ["propertyName", "punctuation", "atom", "atom", "atom", "atom", "punctuation", "comment"])

  // Adjacent modifiers without a space still tokenize.
  assert.deepEqual(tokenizeLine("octave 3/4").map(t => t.type),
    ["propertyName", "number", "operator"])
})

test("malformed values are still marked invalid", () => {
  assert.deepEqual(tokenizeLine("rhythm [x y z]").filter(t => t.type === "invalid").map(t => t.text),
    ["y", "z"])
  assert.deepEqual(tokenizeLine("scale_degree [1a]").filter(t => t.type === "invalid").map(t => t.text),
    ["1", "a"])
})

test("rhythm variable references and aliases tokenize as atoms", () => {
  const vars = new Set(["a", "b"])
  assert.equal(scanToken("a", "rhythm", vars).type, "atom")
  assert.equal(scanToken("b ", "rhythm", vars).type, "atom")
  assert.equal(scanToken("q", "rhythm", vars).type, "invalid")
  assert.equal(scanToken("rest", "rhythm", vars).type, "atom")
  assert.equal(scanToken("hold", "rhythm", vars).type, "atom")
  assert.equal(scanToken(".", "rhythm", vars).type, "atom")
})

test("zero is invalid as a scale degree, everywhere else it stays a number", () => {
  assert.deepEqual(tokenizeLine("scale_degree [1 0 2]").map(t => t.type),
    ["propertyName", "punctuation", "number", "invalid", "number", "punctuation"])
  assert.deepEqual(tokenizeLine("scale_degree -0#").map(t => t.type), ["propertyName", "invalid"])
  // degree_shift, velocity, transpose, octave and rhythm still accept 0.
  assert.deepEqual(tokenizeLine("degree_shift 0").map(t => t.type), ["propertyName", "number"])
  assert.deepEqual(tokenizeLine("velocity 0").map(t => t.type), ["propertyName", "number"])
  assert.deepEqual(tokenizeLine("rhythm 0").map(t => t.type), ["propertyName", "number"])
})
