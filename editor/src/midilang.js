import {StreamLanguage} from "@codemirror/language"

const scales = "ionian|maj|dorian|phrygian|lydian|mixolydian|aeolian|min|locrian"
const scalePattern = new RegExp(`^(?:${scales})(?=[\\s,\\]*/]|$)`, "i")

// Mirrors the C++ system keys used to detect variable definitions
// (MidilangParser.h ResolveVariables). Note: 'note' is intentionally absent,
// matching the C++ list; 'channel' is present.
const cppSystemKeys = new Set([
  "rhythm", "scale_degree", "velocity", "key", "octave", "scale",
  "degree_shift", "transpose", "channel"
])

// Tokenizes the next token of a line from `rest` (the unconsumed remainder).
// `key` is the current line's assignment key (null on the key itself). `vars`
// holds the variable names defined so far (for rhythm references). Returns
// {type, length} plus `key` when the token opens a new assignment. Pure, so
// tests can drive it without a CodeMirror stream.
export function scanToken(rest, key, vars) {
  // Multi-part program separator: a line containing ONLY '---' (the parser
  // compares the whole trimmed line, so trailing text does not split blocks).
  if (key === null) {
    const sep = rest.match(/^---[ \t]*$/)
    if (sep)
      return {type: "keyword", length: sep[0].length}
  }

  // Comments run to the end of the line.
  const comment = rest.match(/^(?:#|\/\/).*/)
  if (comment)
    return {type: "comment", length: comment[0].length}

  if (key === null) {
    const keyMatch = rest.match(/^[a-z_][a-z0-9_]*/i)
    if (keyMatch)
      return {type: "propertyName", length: keyMatch[0].length, key: keyMatch[0].toLowerCase()}
  }

  const ch = rest[0]
  if (ch === "[" || ch === "]" || ch === ",")
    return {type: "punctuation", length: 1}

  // Multi-bar modifiers: '* n' and '/ n', with or without a space.
  const modifier = rest.match(/^[*/][ \t]*\d+(?=[\s,\]]|$)/)
  if (modifier)
    return {type: "operator", length: modifier[0].length}

  // A scale degree is never zero: the degree below 1 is -1. Flag '0'
  // (with any sign or accidentals) as invalid right in the editor.
  if (key === "scale_degree") {
    const zero = rest.match(/^[+-]?0+(?:#|b)*(?=[\s,\]*/]|$)/i)
    if (zero)
      return {type: "invalid", length: zero[0].length}
  }

  const number = rest.match(/^-?\d+(?:#|b)*(?=[\s,\]*/]|$)/i)
  if (number)
    return {type: "number", length: number[0].length}

  if (key === "rhythm") {
    // Rhythm atoms: x/o/- plus the multi-char aliases the parser accepts.
    const atom = rest.match(/^(?:[xo.-]|rest|hold)(?=[\s,\]*/]|$)/i)
    if (atom)
      return {type: "atom", length: atom[0].length}
    // A variable reference is a valid rhythm value; anything else undefined
    // stays invalid. Names defined later in the document are only known to
    // the tokenizer once the stream reaches them.
    const ref = rest.match(/^[a-z_][a-z0-9_]*(?=[\s,\]*/]|$)/i)
    if (ref)
      return {type: vars && vars.has(ref[0].toLowerCase()) ? "atom" : "invalid", length: ref[0].length}
  }

  if (key === "key") {
    const note = rest.match(/^[a-g](?:#|b)?(?=[\s,\]*/]|$)/i)
    if (note)
      return {type: "string", length: note[0].length}
  }

  if (key === "scale") {
    const scale = rest.match(scalePattern)
    if (scale)
      return {type: "keyword", length: scale[0].length}
    const ident = rest.match(/^[a-z_][a-z0-9_]*(?=[\s,\]*/]|$)/i)
    if (ident)
      return {type: "keyword", length: ident[0].length}
  }

  return {type: "invalid", length: 1}
}

// Tokenizes a whole line into {text, type} pairs (used by tests and tooling).
export function tokenizeLine(line) {
  const tokens = []
  let pos = 0
  let key = null
  while (pos < line.length) {
    const ch = line[pos]
    if (ch === " " || ch === "\t") {
      pos++
      continue
    }
    const info = scanToken(line.slice(pos), key)
    if (info.key !== undefined)
      key = info.key
    const end = pos + Math.max(info.length, 1)
    tokens.push({text: line.slice(pos, end), type: info.type})
    pos = end
  }
  return tokens
}

export const midilangLanguage = StreamLanguage.define({
  name: "midilang",
  startState: () => ({key: null, vars: new Set()}),
  copyState: state => ({key: state.key, vars: new Set(state.vars)}),
  token(stream, state) {
    if (stream.sol()) {
      state.key = null
      // Variables are scoped to one --- block, like the C++ parser.
      if (/^---[ \t]*$/.test(stream.string))
        state.vars.clear()
    }

    if (stream.eatSpace())
      return null

    const info = scanToken(stream.string.slice(stream.pos), state.key, state.vars)
    if (info.key !== undefined) {
      state.key = info.key
      // Any non-system assignment key defines a variable (matching the C++
      // variable resolution), usable as a rhythm reference further down.
      if (!cppSystemKeys.has(info.key))
        state.vars.add(info.key)
    }
    stream.pos += info.length
    return info.type
  }
})

// ---------------------------------------------------------------------------
// Variable expansion
// ---------------------------------------------------------------------------

const kMaxLeaves = 4096
const kMaxNesting = 32

// Splits the document into `---` blocks and parses every assignment line.
// Returns [{lines: [{key, parsed}], vars: Map}] with one entry per block, in
// document order. Variables are scoped to their block, like the C++ parser.
function parseBlocks(text) {
  const lines = text.split("\n")
  const blocks = []
  let block = null
  let blockIndex = 0
  let offset = 0

  const pushBlock = () => {
    if (!block)
      block = {blockIndex, lines: [], vars: new Map()}
    blocks.push(block)
    block = null
    blockIndex++
  }

  for (const line of lines) {
    const trimmed = line.trim()
    if (trimmed === "---") {
      pushBlock()
      offset += line.length + 1
      continue
    }
    if (!block)
      block = {blockIndex, lines: [], vars: new Map()}
    const parsed = parseLineValue(line, offset)
    if (parsed) {
      const entry = {key: parsed.key, parsed}
      block.lines.push(entry)
      // Later definitions win, like the C++ variable map.
      if (!cppSystemKeys.has(parsed.key))
        block.vars.set(parsed.key, parsed)
    }
    offset += line.length + 1
  }
  pushBlock()

  return blocks
}

// Recursively substitutes variable references, mirroring ExpandVariables:
// a reference leaf is replaced by a copy of the variable's root; modifiers
// written on the reference override the variable's own. Reference sites are
// accumulated in `refs` (the reference token's source ranges, including
// chained references) so the window walk can flash them. Returns null when
// the expansion is cyclic or too deep — the C++ parser rejects those
// programs, so nothing would be applied or flashed anyway.
function expandNode(node, vars, depth, namesOut) {
  if (depth > kMaxNesting * 2)
    return null

  if (node.leaf) {
    const target = vars.get(node.leaf.text)
    if (!target)
      return {leaf: node.leaf, children: [], parallel: [], repeat: node.repeat, span: node.span, refs: node.refs}

    if (namesOut)
      namesOut.add(node.leaf.text)
    const inner = expandNode(target.root, vars, depth + 1, namesOut)
    if (!inner)
      return null
    if (node.repeat > 1)
      inner.repeat = node.repeat
    if (node.span > 1)
      inner.span = node.span
    inner.refs = inner.refs.concat(node.refs, [{from: node.leaf.from, to: node.leaf.to}])
    return inner
  }

  const out = {children: [], parallel: [], repeat: node.repeat, span: node.span, refs: node.refs}
  for (const child of node.children) {
    const expanded = expandNode(child, vars, depth + 1, namesOut)
    if (!expanded)
      return null
    out.children.push(expanded)
  }
  for (const item of node.parallel) {
    const expanded = expandNode(item, vars, depth + 1, namesOut)
    if (!expanded)
      return null
    out.parallel.push(expanded)
  }

  return out
}

// Expands a block's parsed tree. Returns null on cyclic/over-deep references.
// Names of all referenced variables are collected into `namesOut` so callers
// can stop flashing the definitions on their own cycle.
function expandParsed(parsed, vars, namesOut) {
  return expandNode(parsed.root, vars, 0, namesOut)
}

// Leaf nodes of the expanded tree in DFS order (stacks first, then children;
// repeats are NOT unrolled). This matches ConvertNode's sourceIndex order,
// which is what the C++ transport step reports.
function collectLeafNodes(node, out) {
  if (out.length >= kMaxLeaves)
    return
  if (node.leaf) {
    out.push(node)
    return
  }
  for (const item of node.parallel)
    collectLeafNodes(item, out)
  for (const child of node.children)
    collectLeafNodes(child, out)
}

// Match the source locations used by the current C++ parser. Ranges list the
// rhythm tree's leaf tokens in DFS order — tokens on the rhythm line itself,
// or, when the rhythm references variables, the tokens inside the variable
// definitions — so the transport step (the active leaf's source index in the
// expanded tree) selects the exact token to flash.
export function findRhythmRanges(text) {
  const ranges = []

  for (const block of parseBlocks(text)) {
    let index = 0
    for (const {key, parsed} of block.lines) {
      if (key !== "rhythm")
        continue
      const expanded = expandParsed(parsed, block.vars)
      if (!expanded)
        continue
      const leaves = []
      collectLeafNodes(expanded, leaves)
      for (const leaf of leaves) {
        if (index >= kMaxLeaves)
          break
        ranges.push({from: leaf.leaf.from, to: leaf.leaf.to, block: block.blockIndex, index: index++})
      }
    }
  }

  return ranges
}

// Active rhythm token range per block. `transport.steps[block]` is the leaf
// index C++ reports for that block's own rhythm line (falls back to the
// single-block `transport.step`).
export function transportRanges(text, ranges, transport) {
  if (!transport.playing || transport.revision < 0)
    return []

  const steps = Array.isArray(transport.steps)
    ? transport.steps
    : [transport.step]

  const out = []
  for (const range of ranges) {
    if (range.from < 0 || range.to > text.length || range.from >= range.to)
      continue
    const block = range.block ?? 0
    if (range.index === steps[block])
      out.push(range)
  }
  return out
}

export function transportRange(text, ranges, transport) {
  if (!transport.playing || transport.revision < 0)
    return null
  if (transport.step < 0 || transport.step >= ranges.length)
    return null

  const range = ranges[transport.step]
  if (!range || range.from < 0 || range.to > text.length || range.from >= range.to)
    return null

  return range
}

// ---------------------------------------------------------------------------
// Positional flashing for every assignment line (scale_degree, key, scale,
// custom variables, ...). Each line's value is parsed into the same tree the
// C++ parser builds (brackets subdivide, commas stack, * repeats, / spans),
// leaf time windows are derived the same way, and the leaf whose window
// contains the transport position is flashed.
// ---------------------------------------------------------------------------

const kMaxFactor = 1000000

function clampFactor(value) {
  return Math.max(1, Math.min(Math.floor(value) || 1, kMaxFactor))
}

function modPos(value, period) {
  let pos = value % period
  if (pos < 0)
    pos += period
  return pos
}

// Parses one assignment line's value into {key, valueStart, root, period}.
// Returns null for comments, lines without a value, and anything malformed.
// The rhythm line parses like any other: its leaves are x/o/- atoms, rhythm
// aliases, or variable references; expansion and flashing are handled by the
// callers.
function parseLineValue(line, offset) {
  const keyMatch = line.match(/^[ \t]*([a-z_][a-z0-9_]*)/i)
  if (!keyMatch)
    return null

  const key = keyMatch[1].toLowerCase()

  const n = line.length
  const valueStart = keyMatch[0].length
  let i = valueStart
  const skipH = () => {
    while (i < n && (line[i] === ' ' || line[i] === '\t'))
      i++
  }
  const atComment = () => i < n && (line[i] === '#' || (line[i] === '/' && line[i + 1] === '/'))

  skipH()
  if (i >= n || atComment())
    return null

  const parseNode = () => {
    skipH()
    if (i >= n || atComment())
      return null

    let node
    if (line[i] === '[') {
      i++
      node = {children: [], parallel: [], repeat: 1, span: 1, refs: []}
      while (true) {
        skipH()
        if (i >= n)
          return null // unclosed bracket
        if (line[i] === ']') {
          i++
          break
        }
        // A group of items joined by commas is one simultaneous stack slot.
        const group = []
        while (true) {
          const item = parseNode()
          if (!item)
            return null
          group.push(item)
          skipH()
          if (i < n && line[i] === ',') {
            i++
            continue
          }
          break
        }
        if (group.length === 1)
          node.children.push(group[0])
        else
          node.children.push({children: [], parallel: group, repeat: 1, span: 1, refs: []})
      }
    } else {
      const start = i
      while (i < n && line[i] !== ' ' && line[i] !== '\t' && line[i] !== '[' && line[i] !== ']' && line[i] !== ',' && line[i] !== '*' && line[i] !== '/')
        i++
      if (i === start)
        return null
      node = {leaf: {from: offset + start, to: offset + i, text: line.slice(start, i)}, children: [], parallel: [], repeat: 1, span: 1, refs: []}
    }

    // Trailing '* n' / '/ n' modifiers.
    while (true) {
      skipH()
      if (i >= n || (line[i] !== '*' && line[i] !== '/'))
        break
      if (line[i] === '/' && line[i + 1] === '/')
        break // comment
      const op = line[i]
      i++
      skipH()
      const digitsStart = i
      while (i < n && line[i] >= '0' && line[i] <= '9')
        i++
      if (i === digitsStart)
        return null
      const value = parseInt(line.slice(digitsStart, i), 10)
      if (op === '*')
        node.repeat = value
      else
        node.span = value
    }

    return node
  }

  const top = []
  while (true) {
    skipH()
    if (i >= n || atComment())
      break
    const item = parseNode()
    if (!item)
      return null
    top.push(item)
  }
  if (top.length === 0)
    return null

  let root
  if (top.length === 1) {
    root = top[0]
  } else {
    let spanSum = 0
    for (const item of top)
      spanSum += clampFactor(item.span)
    root = {children: top, parallel: [], repeat: 1, span: spanSum, refs: []}
  }

  return {key, valueStart, root, period: clampFactor(root.span)}
}

// Recursively collects every leaf's time window [startBar, endBar) within the
// node's duration, mirroring the C++ CollectBounds walk (DFS order, stacks share
// their slot's window). Reference sites (variable references expanded into the
// tree) are collected into `refsOut` as well: the site's window is the window
// of the node that replaced it, so the reference token flashes whenever any of
// its instances is active.
function collectLeafWindows(node, startBar, durationBar, out, refsOut) {
  const repeat = clampFactor(node.repeat)
  const instDur = durationBar / repeat

  for (let rep = 0; rep < repeat; rep++) {
    const repStart = startBar + rep * instDur

    if (refsOut && node.refs) {
      for (const ref of node.refs)
        refsOut.push({from: ref.from, to: ref.to, start: repStart, end: repStart + instDur})
    }

    if (node.parallel.length > 0) {
      for (const item of node.parallel)
        collectLeafWindows(item, repStart, instDur, out, refsOut)
      continue
    }

    if (node.leaf) {
      out.push({from: node.leaf.from, to: node.leaf.to, start: repStart, end: repStart + instDur})
      continue
    }

    let totalSpan = 0
    for (const child of node.children)
      totalSpan += clampFactor(child.span)
    if (totalSpan <= 0)
      return

    const base = instDur / totalSpan
    let pos = repStart
    for (const child of node.children) {
      const childDur = clampFactor(child.span) * base
      collectLeafWindows(child, pos, childDur, out, refsOut)
      pos += childDur
    }
  }
}

// Active token ranges for every assignment line at the transport position.
// The rhythm line's leaf tokens are excluded: they flash exactly via the
// step reported by C++ (transportRanges). Variable references are expanded
// into the referencing line's timeline, so tokens inside variable definitions
// flash only while their instance is active, and the definitions themselves
// no longer flash on their own cycle. Reference tokens flash on the
// referencing line during their slice. Scale lines are not expanded: scale
// definitions (semitone interval arrays or scale variables) do not advance
// step-by-step.
export function findAllActiveRanges(text, transport) {
  if (!transport || !transport.playing || transport.revision < 0)
    return []

  const hasAbsBar = Number.isFinite(transport.absBar) && transport.absBar >= 0
  const hasBarProgress = Number.isFinite(transport.barProgress) && transport.barProgress >= 0
  if (!hasAbsBar && !hasBarProgress)
    return []

  // Lines that never flash by window: rhythm leaves flash via their reported
  // step instead. 'note' and 'channel' lines do flash, as before.
  const flashSystemKeys = new Set([
    "rhythm", "scale_degree", "key", "octave", "velocity", "degree_shift", "transpose", "scale"
  ])

  const ranges = []

  for (const block of parseBlocks(text)) {
    const scaleVarNames = new Set()
    for (const {key, parsed} of block.lines) {
      if (key === "scale") {
        const valPart = text.slice(parsed.valueStart).trim().toLowerCase()
        if (/^[a-z_][a-z0-9_]*$/.test(valPart))
          scaleVarNames.add(valPart)
      }
    }
    for (const {key, parsed} of block.lines) {
      if (!flashSystemKeys.has(key)) {
        const windows = []
        collectLeafWindows(parsed.root, 0., parsed.period, windows)
        if (windows.length > 0) {
          const firstVal = text.slice(windows[0].from, windows[0].to).trim()
          if (firstVal === "0" || key.includes("scale"))
            scaleVarNames.add(key)
        }
      }
    }

    // Expand every flashed line, collecting the names of all referenced
    // variables; their definition lines are flashed through the referencing
    // lines instead of on their own cycle. Scale lines keep their unexpanded
    // trees (scales are not sequences in time).
    const referenced = new Set()
    const entries = []
    for (const {key, parsed} of block.lines) {
      if (key === "scale") {
        entries.push({key, root: parsed.root, period: parsed.period})
        continue
      }
      const root = expandParsed(parsed, block.vars, referenced)
      entries.push(root ? {key, root, period: clampFactor(root.span)} : null)
    }

    for (const entry of entries) {
      if (!entry)
        continue
      const {key, root, period} = entry
      if (scaleVarNames.has(key) || referenced.has(key))
        continue

      const pos = hasAbsBar ? modPos(transport.absBar, period) : transport.barProgress * period
      const refs = []

      if (key === "rhythm") {
        // Rhythm leaves flash via the reported step (transportRanges); only
        // the reference sites flash here, following the tempo.
        collectLeafWindows(root, 0., period, [], refs)
      } else {
        const windows = []
        collectLeafWindows(root, 0., period, windows, refs)
        for (const window of windows) {
          if (pos >= window.start - 1e-9 && pos < window.end - 1e-9)
            ranges.push({from: window.from, to: window.to})
        }
      }

      for (const ref of refs) {
        if (pos >= ref.start - 1e-9 && pos < ref.end - 1e-9)
          ranges.push({from: ref.from, to: ref.to})
      }
    }
  }

  return ranges
}
