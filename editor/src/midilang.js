import {StreamLanguage} from "@codemirror/language"

const scales = "ionian|maj|dorian|phrygian|lydian|mixolydian|aeolian|min|locrian"
const scalePattern = new RegExp(`^(?:${scales})(?=[\\s,\\]*/]|$)`, "i")

// Mirrors the C++ field keys (MidilangParser.h FieldKeys): keys with field
// semantics color as property names, everything else is a user variable,
// part or pattern definition. 'note' and 'channel' are field keys.
const cppSystemKeys = new Set([
  "rhythm", "note", "scale_degree", "velocity", "key", "octave", "scale",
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
    if (keyMatch) {
      const lower = keyMatch[0].toLowerCase()
      // 'sequence' is the reserved arrangement keyword; system field keys
      // (rhythm, key, ...) color differently from user-defined names
      // (variables and patterns).
      const type = lower === "sequence" ? "keyword"
        : cppSystemKeys.has(lower) ? "propertyName" : "variableName"
      return {type, length: keyMatch[0].length, key: lower}
    }
  }

  // A part header's colon (`name:` alone on a line) is punctuation.
  if (key !== null) {
    const colon = rest.match(/^[ \t]*:/)
    if (colon)
      return {type: "punctuation", length: colon[0].length}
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

  // Bare identifiers on non-system lines (variable chains, pattern
  // definitions, sequence items) name variables, parts or patterns.
  if (key !== null && !cppSystemKeys.has(key)) {
    const ref = rest.match(/^[a-z_][a-z0-9_]*(?=[\s,\]*/]|$)/i)
    if (ref)
      return {type: vars && vars.has(ref[0].toLowerCase()) ? "atom" : "invalid", length: ref[0].length}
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
  startState: () => ({key: null, vars: new Set(), headerKey: null}),
  copyState: state => ({key: state.key, vars: new Set(state.vars), headerKey: state.headerKey}),
  token(stream, state) {
    if (stream.sol()) {
      state.key = null
      state.headerKey = null
      // Variables are scoped to one --- block, like the C++ parser.
      if (/^---[ \t]*$/.test(stream.string))
        state.vars.clear()
      // A part header (`name:` alone on a line) makes the part name usable
      // in pattern and sequence lines, like a variable reference.
      const header = stream.string.match(/^[ \t]*([a-z_][a-z0-9_]*)[ \t]*:[ \t]*$/i)
      if (header) {
        state.vars.add(header[1].toLowerCase())
        state.headerKey = header[1].toLowerCase()
      }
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
    // Part headers get the heading tag (the vendored @lezer/highlight has
    // no 'label' tag to map this token type to).
    return state.headerKey && info.key === state.headerKey ? "heading3" : info.type
  }
})

// ---------------------------------------------------------------------------
// Variable expansion
// ---------------------------------------------------------------------------

const kMaxLeaves = 4096
const kMaxNesting = 32

// Splits the document into `---` blocks and parses every assignment line.
// Returns [{lines: [{key, parsed, part}], vars: Map, parts: [names]}] with
// one entry per block, in document order. Variables are scoped to their
// block, like the C++ parser; a `name:` header opens a part.
function parseBlocks(text) {
  const lines = text.split("\n")
  const blocks = []
  let block = null
  let blockIndex = 0
  let offset = 0
  let currentPart = null

  const pushBlock = () => {
    if (!block)
      block = {blockIndex, lines: [], vars: new Map(), parts: []}
    blocks.push(block)
    block = null
    blockIndex++
    currentPart = null
  }

  for (const line of lines) {
    const trimmed = line.trim()
    if (trimmed === "---") {
      pushBlock()
      offset += line.length + 1
      continue
    }
    if (!block)
      block = {blockIndex, lines: [], vars: new Map(), parts: []}

    const header = line.match(/^[ \t]*([a-z_][a-z0-9_]*)[ \t]*:[ \t]*$/i)
    if (header) {
      // Duplicates are kept: resolveBlockPrograms rejects them, like the
      // C++ "defined more than once" error.
      block.parts.push(header[1].toLowerCase())
      currentPart = header[1].toLowerCase()
      offset += line.length + 1
      continue
    }

    const parsed = parseLineValue(line, offset)
    if (parsed) {
      const entry = {key: parsed.key, parsed, part: currentPart}
      block.lines.push(entry)
      // Later definitions win, like the C++ variable map. 'sequence' is a
      // reserved directive, not a variable.
      if (!cppSystemKeys.has(parsed.key) && parsed.key !== "sequence")
        block.vars.set(parsed.key, parsed)
    }
    offset += line.length + 1
  }
  pushBlock()

  return blocks
}

// ---------------------------------------------------------------------------
// Program resolution (mirrors the C++ ParseProgramSetImpl)
// ---------------------------------------------------------------------------

// Resolves one block into the programs that play, in the C++ program order:
// without a sequence line, the implicit top-level program (if it has field
// assignments) followed by one program per part; with a sequence line, one
// program per referenced part, ordered by first appearance in the flattened
// groups. Each program carries the part's lines, the block's variables, and
// (for sequenced programs) its occurrence windows within the cycle. Returns
// {programs, patternKeys}; programs is empty when the C++ parser would
// reject the block (nothing plays, so nothing should flash).
function resolveBlockPrograms(block) {
  const partNames = block.parts
  if (new Set(partNames).size !== partNames.length)
    return {programs: [], patternKeys: new Set(), patternFlashes: new Map(), seqItemFlashes: []}

  const sequenceEntries = block.lines.filter(entry => entry.key === "sequence")
  if (sequenceEntries.length > 1)
    return {programs: [], patternKeys: new Set(), patternFlashes: new Map(), seqItemFlashes: []}

  // Bare-form pattern classification: a non-system definition whose leaves
  // all name known parts or patterns (fixed point, order independent).
  const patternNames = new Set()
  const patternEntries = new Map()
  const leafTexts = (node, out) => {
    if (node.leaf) {
      out.push(node.leaf.text.toLowerCase())
      return
    }
    for (const item of node.parallel)
      leafTexts(item, out)
    for (const child of node.children)
      leafTexts(child, out)
  }
  let changed = true
  while (changed) {
    changed = false
    for (const entry of block.lines) {
      if (entry.key === "sequence" || patternEntries.has(entry.key))
        continue
      if (cppSystemKeys.has(entry.key))
        continue
      const texts = []
      leafTexts(entry.parsed.root, texts)
      if (texts.length === 0)
        continue
      let allKnown = true
      for (const t of texts) {
        if (!partNames.includes(t) && !patternNames.has(t)) {
          allKnown = false
          break
        }
      }
      if (allKnown) {
        patternEntries.set(entry.key, entry)
        patternNames.add(entry.key)
        changed = true
      }
    }
  }

  // Pattern lines are structure, not part fields: they never join a part's
  // program, wherever they appear in the text.
  const partLines = new Map(partNames.map(name => [name, []]))
  const implicitLines = []
  for (const entry of block.lines) {
    if (entry.key === "sequence" || patternEntries.has(entry.key))
      continue
    if (entry.part && partLines.has(entry.part))
      partLines.get(entry.part).push(entry)
    else
      implicitLines.push(entry)
  }

  // Name conflicts and duplicate pattern definitions mirror C++ errors.
  for (const name of patternNames) {
    if (partNames.includes(name))
      return {programs: [], patternKeys: patternNames, patternFlashes: new Map(), seqItemFlashes: []}
  }
  const patternKeyCounts = new Map()
  for (const entry of block.lines) {
    if (patternEntries.has(entry.key))
      patternKeyCounts.set(entry.key, (patternKeyCounts.get(entry.key) || 0) + 1)
  }
  for (const count of patternKeyCounts.values()) {
    if (count > 1)
      return {programs: [], patternKeys: patternNames, patternFlashes: new Map(), seqItemFlashes: []}
  }

  // Variables available to this block, minus pattern definitions.
  const blockVars = new Map()
  for (const [key, parsed] of block.vars) {
    if (!patternEntries.has(key))
      blockVars.set(key, parsed)
  }

  if (sequenceEntries.length === 0) {
    if (patternEntries.size > 0)
      return {programs: [], patternKeys: patternNames, patternFlashes: new Map(), seqItemFlashes: []} // C++ requires a sequence line
    const programs = []
    if (implicitLines.some(entry => cppSystemKeys.has(entry.key)))
      programs.push({lines: implicitLines, vars: blockVars, partName: null, sequence: null})
    for (const name of partNames) {
      const lines = partLines.get(name)
      if (lines.length === 0)
        return {programs: [], patternKeys: patternNames, patternFlashes: new Map(), seqItemFlashes: []} // empty part
      programs.push({lines, vars: blockVars, partName: name, sequence: null})
    }
    return {programs, patternKeys: patternNames, patternFlashes: new Map()}
  }

  // Sequence path: a part's period is its (expanded) rhythm's root span.
  const partPeriod = new Map()
  for (const name of partNames) {
    const rhythmEntry = partLines.get(name).find(entry => entry.key === "rhythm")
    if (!rhythmEntry)
      return {programs: [], patternKeys: patternNames, patternFlashes: new Map(), seqItemFlashes: []}
    const expanded = expandParsed(rhythmEntry.parsed, blockVars)
    if (!expanded)
      return {programs: [], patternKeys: patternNames, patternFlashes: new Map(), seqItemFlashes: []}
    partPeriod.set(name, clampFactor(expanded.span))
  }
  if (implicitLines.some(entry => cppSystemKeys.has(entry.key)))
    return {programs: [], patternKeys: patternNames, patternFlashes: new Map(), seqItemFlashes: []} // fields must live in parts

  // Flatten the sequence tree into ordered groups of part references, and
  // record, per pattern, which group ranges each of its instances produced
  // (for flashing the pattern line's own tokens while it plays). Sequence
  // line items are recorded too, so their tokens can flash while the groups
  // they reference play.
  const flatGroups = []
  const patternRefs = new Map()
  const seqItemRefs = []
  const appendNameRef = (name, repeat, visiting) => {
    if (partPeriod.has(name)) {
      flatGroups.push({items: [{name, repeat}]})
      return true
    }
    const patternEntry = patternEntries.get(name)
    if (!patternEntry || visiting.has(name))
      return false
    visiting.add(name)
    const before = flatGroups.length
    if (!appendGroupsFrom(patternEntry.parsed.root, visiting)) {
      visiting.delete(name)
      return false
    }
    visiting.delete(name)
    const added = flatGroups.slice(before)
    if (added.length === 0)
      return false
    if (!patternRefs.has(name))
      patternRefs.set(name, [])
    for (let r = 0; r < repeat; r++) {
      if (r > 0) {
        if (flatGroups.length + added.length > 4096)
          return false
        // Clone the group shells: the start/window pass below mutates them,
        // and shared objects would make every copy show the last copy's
        // timeline.
        flatGroups.push(...added.map(group => ({items: group.items, window: group.window, start: group.start})))
      }
      patternRefs.get(name).push({first: flatGroups.length - added.length, count: added.length})
    }
    return true
  }
  const appendGroupsFrom = (node, visiting) => {
    if (node.leaf)
      return appendNameRef(node.leaf.text.toLowerCase(), clampFactor(node.repeat), visiting)
    if (node.parallel.length > 0) {
      // A parallel group may only contain parts.
      const items = []
      for (const item of node.parallel) {
        if (!item.leaf)
          return false
        const name = item.leaf.text.toLowerCase()
        if (!partPeriod.has(name))
          return false
        items.push({name, repeat: clampFactor(item.repeat)})
      }
      flatGroups.push({items})
      return true
    }
    for (const child of node.children)
      if (!appendGroupsFrom(child, visiting))
        return false
    return true
  }

  const seqRoot = sequenceEntries[0].parsed.root
  const visiting = new Set()
  const appendTopLevel = node => {
    const before = flatGroups.length
    let tokens = []
    if (node.leaf) {
      tokens = [{from: node.leaf.from, to: node.leaf.to}]
      if (!appendNameRef(node.leaf.text.toLowerCase(), clampFactor(node.repeat), visiting))
        return false
    } else if (node.parallel.length > 0) {
      // A parallel group may only contain parts.
      const items = []
      for (const item of node.parallel) {
        if (!item.leaf)
          return false
        const name = item.leaf.text.toLowerCase()
        if (!partPeriod.has(name))
          return false
        tokens.push({from: item.leaf.from, to: item.leaf.to})
        items.push({name, repeat: clampFactor(item.repeat)})
      }
      flatGroups.push({items})
    } else {
      // Deeper containers (brackets): recurse without recording; the C++
      // parser rejects those programs anyway.
      for (const child of node.children)
        if (!appendTopLevel(child))
          return false
    }
    if (flatGroups.length > before)
      seqItemRefs.push({tokens, first: before, count: flatGroups.length - before})
    return true
  }

  let rootOk = true
  if (seqRoot.leaf || seqRoot.parallel.length > 0)
    rootOk = appendTopLevel(seqRoot)
  else
    for (const child of seqRoot.children)
      if (!appendTopLevel(child)) {
        rootOk = false
        break
      }
  if (!rootOk || flatGroups.length === 0)
    return {programs: [], patternKeys: patternNames, patternFlashes: new Map(), seqItemFlashes: []}

  // Group windows, start bars, and per-part occurrences; cycle anchored at
  // bar 0.
  let cycle = 0
  const partOccurrences = new Map()
  const partOrder = []
  for (const group of flatGroups) {
    let window = 1
    for (const item of group.items)
      window = Math.max(window, partPeriod.get(item.name) * item.repeat)
    if (cycle + window > 1000)
      return {programs: [], patternKeys: patternNames, patternFlashes: new Map(), seqItemFlashes: []}
    group.window = window
    group.start = cycle
    for (const item of group.items) {
      if (!partOccurrences.has(item.name)) {
        partOccurrences.set(item.name, [])
        partOrder.push(item.name)
      }
      partOccurrences.get(item.name).push({start: cycle, window})
    }
    cycle += window
  }
  // Parts the sequence never references are allowed: they stay defined but
  // do not play, so they produce no program and no flashing.

  // Pattern flash windows: each instance's group k occupies the same window
  // as flatGroups[first + k], so the pattern line's k-th group lights up
  // exactly while that group of parts plays.
  const patternFlashes = new Map()
  for (const [name, refs] of patternRefs) {
    const flashes = []
    for (const ref of refs)
      for (let k = 0; k < ref.count; k++) {
        const group = flatGroups[ref.first + k]
        flashes.push({start: group.start, window: group.window, group: k})
      }
    patternFlashes.set(name, flashes)
  }

  const seqItemFlashes = seqItemRefs.map(ref => ({
    tokens: ref.tokens,
    windows: flatGroups.slice(ref.first, ref.first + ref.count)
      .map(group => ({start: group.start, window: group.window}))
  }))

  const programs = partOrder.map(name => ({
    lines: partLines.get(name),
    vars: blockVars,
    partName: name,
    sequence: {cycle, occurrences: partOccurrences.get(name)}
  }))
  return {programs, patternKeys: patternNames, patternFlashes, seqItemFlashes}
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
// rhythm tree's leaf tokens in DFS order per program (a --- block's plain
// program, a part, or a sequenced part), so the transport step (the active
// leaf's source index in that program's expanded rhythm tree) selects the
// exact token to flash. Programs are indexed globally in the C++ order.
export function findRhythmRanges(text) {
  const ranges = []
  let programIndex = 0

  for (const block of parseBlocks(text)) {
    const {programs} = resolveBlockPrograms(block)
    for (const program of programs) {
      let index = 0
      let rhythmFound = false
      for (const {key, parsed} of program.lines) {
        if (key !== "rhythm")
          continue
        if (rhythmFound)
          continue // first rhythm line wins, like the C++ conversion
        rhythmFound = true
        const expanded = expandParsed(parsed, program.vars)
        if (!expanded)
          continue
        const leaves = []
        collectLeafNodes(expanded, leaves)
        for (const leaf of leaves) {
          if (index >= kMaxLeaves)
            break
          ranges.push({from: leaf.leaf.from, to: leaf.leaf.to, block: programIndex, index: index++})
        }
      }
      programIndex++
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

  // Top level: whitespace separates successive slots, a comma joins items
  // into one parallel stack (same as wrapping in brackets).
  const slots = []
  let pendingStack = false
  while (true) {
    skipH()
    if (i >= n || atComment())
      break
    const item = parseNode()
    if (!item)
      return null
    if (pendingStack && slots.length > 0)
      slots[slots.length - 1].push(item)
    else
      slots.push([item])
    pendingStack = false
    skipH()
    if (i < n && line[i] === ',')
    {
      i++
      pendingStack = true
    }
  }
  if (slots.length === 0)
    return null

  const top = slots.map(slot => slot.length === 1
    ? slot[0]
    : {children: [], parallel: slot, repeat: 1, span: 1, refs: []})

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
    const {programs, patternKeys, patternFlashes, seqItemFlashes} = resolveBlockPrograms(block)
    if (programs.length === 0)
      continue // the C++ parser rejects this block; nothing plays

    const scaleVarNames = new Set()
    for (const {key, parsed} of block.lines) {
      if (key === "scale") {
        const valPart = text.slice(parsed.valueStart).trim().toLowerCase()
        if (/^[a-z_][a-z0-9_]*$/.test(valPart))
          scaleVarNames.add(valPart)
      }
    }
    for (const {key, parsed} of block.lines) {
      if (patternKeys.has(key) || key === "sequence")
        continue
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

    if (!programs[0].sequence) {
      // Plain or parallel-parts block: every field cycles from bar 0 with its
      // own period, so flashing stays per line as before.
      const referenced = new Set()
      const entries = []
      for (const {key, parsed} of block.lines) {
        if (key === "scale") {
          entries.push({key, root: parsed.root, period: parsed.period})
          continue
        }
        if (patternKeys.has(key) || key === "sequence")
          continue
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
      continue
    }

    // Sequenced block: each program (part) flashes only during its
    // occurrences; field windows restart at each occurrence and cycle with
    // the field's own period until the window ends, mirroring TileField.
    if (!hasAbsBar)
      continue

    const cycle = programs[0].sequence.cycle
    const pos = modPos(transport.absBar, cycle)

    // Pattern lines flash their own group tokens while that group plays.
    for (const {key, parsed} of block.lines) {
      if (!patternKeys.has(key))
        continue
      const flashes = patternFlashes.get(key)
      if (!flashes)
        continue

      const groups = []
      const collectGroup = node => {
        if (node.leaf) {
          groups.push([{from: node.leaf.from, to: node.leaf.to}])
          return
        }
        if (node.parallel.length > 0) {
          const tokens = []
          for (const item of node.parallel)
            if (item.leaf)
              tokens.push({from: item.leaf.from, to: item.leaf.to})
          groups.push(tokens)
          return
        }
        for (const child of node.children)
          collectGroup(child)
      }
      collectGroup(parsed.root)

      for (const flash of flashes) {
        if (pos >= flash.start - 1e-9 && pos < flash.start + flash.window - 1e-9)
          for (const token of groups[flash.group] ?? [])
            ranges.push({from: token.from, to: token.to})
      }
    }

    // Sequence line items flash while the groups they reference play.
    for (const item of seqItemFlashes)
      for (const window of item.windows)
        if (pos >= window.start - 1e-9 && pos < window.start + window.window - 1e-9) {
          for (const token of item.tokens)
            ranges.push({from: token.from, to: token.to})
          break
        }

    for (const program of programs) {
      const {cycle, occurrences} = program.sequence
      const pos = modPos(transport.absBar, cycle)

      const referenced = new Set()
      const entries = []
      for (const {key, parsed} of program.lines) {
        if (key === "scale") {
          entries.push({key, root: parsed.root, period: parsed.period})
          continue
        }
        const root = expandParsed(parsed, program.vars, referenced)
        entries.push(root ? {key, root, period: clampFactor(root.span)} : null)
      }

      for (const entry of entries) {
        if (!entry)
          continue
        const {key, root, period} = entry
        if (scaleVarNames.has(key) || referenced.has(key))
          continue

        const refs = []
        let windows = null
        if (key === "rhythm") {
          collectLeafWindows(root, 0., period, [], refs)
        } else {
          windows = []
          collectLeafWindows(root, 0., period, windows, refs)
        }

        for (const occ of occurrences) {
          for (let off = occ.start; off < occ.start + occ.window - 1e-9; off += period) {
            const tileEnd = Math.min(off + period, occ.start + occ.window)
            if (pos >= tileEnd - 1e-9 || pos < off - 1e-9)
              continue
            if (windows) {
              for (const window of windows) {
                if (pos >= off + window.start - 1e-9 && pos < Math.min(off + window.end, tileEnd) - 1e-9)
                  ranges.push({from: window.from, to: window.to})
              }
            }
            for (const ref of refs) {
              if (pos >= off + ref.start - 1e-9 && pos < Math.min(off + ref.end, tileEnd) - 1e-9)
                ranges.push({from: ref.from, to: ref.to})
            }
          }
        }
      }
    }
  }

  return ranges
}
