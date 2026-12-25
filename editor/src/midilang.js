import {StreamLanguage} from "@codemirror/language"

const scales = "ionian|maj|dorian|phrygian|lydian|mixolydian|aeolian|min|locrian"
const scalePattern = new RegExp(`^(?:${scales})(?=[\\s,\\]*/]|$)`, "i")

// Tokenizes the next token of a line from `rest` (the unconsumed remainder).
// `key` is the current line's assignment key (null on the key itself). Returns
// {type, length} plus `key` when the token opens a new assignment. Pure, so
// tests can drive it without a CodeMirror stream.
export function scanToken(rest, key) {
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
    const atom = rest.match(/^[xo-](?=[\s,\]*/]|$)/i)
    if (atom)
      return {type: "atom", length: atom[0].length}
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
  startState: () => ({key: null}),
  token(stream, state) {
    if (stream.sol())
      state.key = null

    if (stream.eatSpace())
      return null

    const info = scanToken(stream.string.slice(stream.pos), state.key)
    if (info.key !== undefined)
      state.key = info.key
    stream.pos += info.length
    return info.type
  }
})

// Match the source locations used by the current C++ parser: the first rhythm
// assignment, with a bracket sequence on the same line. Ranges list every leaf
// token in DFS order (nested tokens included) so that the transport step —
// the active leaf's source index — selects the exact token to flash.
export function findRhythmRanges(text) {
  const ranges = []
  const lines = text.split("\n")
  let offset = 0
  let block = 0
  let index = 0

  for (const line of lines) {
    const trimmed = line.trim()
    if (trimmed === "---") {
      block++
      index = 0
      offset += line.length + 1
      continue
    }
    if (/^rhythm(?![a-z0-9_])/i.test(trimmed)) {
      const lineEnd = line.length
      const openPos = line.indexOf("[")
      if (openPos >= 0 && openPos < lineEnd) {
        let depth = 0
        let closePos = -1
        for (let i = openPos; i < lineEnd; i++) {
          if (line[i] === '[') depth++
          else if (line[i] === ']') {
            depth--
            if (depth === 0) {
              closePos = i
              break
            }
          }
        }

        if (closePos >= 0) {
          const isSpace = ch => ch === ' ' || ch === '\t' || ch === '\v' || ch === '\f' || ch === '\r' || ch === '\n' || ch === ','
          let i = openPos + 1
          while (i < closePos) {
            if (line[i] === '[') {
              i++
              continue
            }
            if (line[i] === ']' || isSpace(line[i])) {
              i++
              continue
            }
            const start = i
            while (i < closePos && line[i] !== '[' && line[i] !== ']' && !isSpace(line[i])) {
              i++
            }
            ranges.push({from: offset + start, to: offset + i, block, index: index++})
          }
        }
      }
    }
    offset += line.length + 1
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
// Returns null for comments, lines without a value, the rhythm line (flashed
// exactly via its step), and anything malformed.
function parseLineValue(line, offset) {
  const keyMatch = line.match(/^[ \t]*([a-z_][a-z0-9_]*)/i)
  if (!keyMatch)
    return null

  const key = keyMatch[1].toLowerCase()
  if (key === "rhythm")
    return null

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
      node = {children: [], parallel: [], repeat: 1, span: 1}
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
          node.children.push({children: [], parallel: group, repeat: 1, span: 1})
      }
    } else {
      const start = i
      while (i < n && line[i] !== ' ' && line[i] !== '\t' && line[i] !== '[' && line[i] !== ']' && line[i] !== ',' && line[i] !== '*' && line[i] !== '/')
        i++
      if (i === start)
        return null
      node = {leaf: {from: offset + start, to: offset + i}, children: [], parallel: [], repeat: 1, span: 1}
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
    root = {children: top, parallel: [], repeat: 1, span: spanSum}
  }

  return {key, valueStart, root, period: clampFactor(root.span)}
}

// Collects every leaf's time window [startBar, endBar) within the node's
// duration, mirroring the C++ CollectBounds walk (DFS order, stacks share
// their slot's window).
function collectLeafWindows(node, startBar, durationBar, out) {
  const repeat = clampFactor(node.repeat)
  const instDur = durationBar / repeat

  for (let rep = 0; rep < repeat; rep++) {
    const repStart = startBar + rep * instDur

    if (node.parallel.length > 0) {
      for (const item of node.parallel)
        collectLeafWindows(item, repStart, instDur, out)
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
      collectLeafWindows(child, pos, childDur, out)
      pos += childDur
    }
  }
}

// Active token ranges for every assignment line at the transport position.
// The rhythm line is excluded: it flashes exactly via transportRange.
// Scale definitions (semitone interval arrays or scale variables) do not advance
// step-by-step; instead, their intervals light up when those scale degrees are played.
export function findAllActiveRanges(text, transport) {
  if (!transport || !transport.playing || transport.revision < 0)
    return []

  const hasAbsBar = Number.isFinite(transport.absBar) && transport.absBar >= 0
  const hasBarProgress = Number.isFinite(transport.barProgress) && transport.barProgress >= 0
  if (!hasAbsBar && !hasBarProgress)
    return []

  const lines = text.split("\n")
  const parsedLines = []
  let offset = 0
  const scaleVarNames = new Set()

  for (const line of lines) {
    const trimmed = line.trim()
    if (trimmed && !trimmed.startsWith("#") && !trimmed.startsWith("//")) {
      const parsed = parseLineValue(line, offset)
      if (parsed) {
        parsedLines.push({key: parsed.key, line, offset, parsed})
        if (parsed.key === "scale") {
          const valPart = line.slice(parsed.valueStart).trim().toLowerCase()
          if (/^[a-z_][a-z0-9_]*$/.test(valPart)) {
            scaleVarNames.add(valPart)
          }
        }
      }
    }
    offset += line.length + 1
  }

  const systemKeys = new Set(["rhythm", "scale_degree", "key", "octave", "velocity", "degree_shift", "transpose", "scale"])

  for (const pl of parsedLines) {
    if (!systemKeys.has(pl.key)) {
      const windows = []
      collectLeafWindows(pl.parsed.root, 0., pl.parsed.period, windows)
      if (windows.length > 0) {
        const firstVal = text.slice(windows[0].from, windows[0].to).trim()
        if (firstVal === "0" || pl.key.includes("scale")) {
          scaleVarNames.add(pl.key)
        }
      }
    }
  }

  const activeScaleDegrees = []
  for (const pl of parsedLines) {
    if (pl.key === "scale_degree") {
      const pos = hasAbsBar ? modPos(transport.absBar, pl.parsed.period) : transport.barProgress * pl.parsed.period
      const windows = []
      collectLeafWindows(pl.parsed.root, 0., pl.parsed.period, windows)
      for (const window of windows) {
        if (pos >= window.start - 1e-9 && pos < window.end - 1e-9) {
          const valStr = text.slice(window.from, window.to).trim()
          const numMatch = valStr.match(/^(-?\d+)/)
          if (numMatch) {
            activeScaleDegrees.push(parseInt(numMatch[1], 10))
          }
        }
      }
    }
  }
  if (activeScaleDegrees.length === 0) {
    activeScaleDegrees.push(1)
  }

  const ranges = []

  for (const pl of parsedLines) {
    const isScaleDef = scaleVarNames.has(pl.key)
    if (isScaleDef) {
      // Custom scale definitions do not flash.
      continue
    } else if (pl.key !== "rhythm") {
      const pos = hasAbsBar ? modPos(transport.absBar, pl.parsed.period) : transport.barProgress * pl.parsed.period
      const windows = []
      collectLeafWindows(pl.parsed.root, 0., pl.parsed.period, windows)
      for (const window of windows) {
        if (pos >= window.start - 1e-9 && pos < window.end - 1e-9)
          ranges.push({from: window.from, to: window.to})
      }
    }
  }

  return ranges
}
