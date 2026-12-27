import {basicSetup, EditorView} from "codemirror"
import {Decoration, EditorView as View, keymap} from "@codemirror/view"
import {HighlightStyle, syntaxHighlighting} from "@codemirror/language"
import {Prec, StateEffect, StateField} from "@codemirror/state"
import {tags} from "@lezer/highlight"
import {findRhythmRanges, findAllActiveRanges, midilangLanguage, transportRanges} from "./midilang.js"

const setTransportDecoration = StateEffect.define()
const currentTransportMark = Decoration.mark({class: "cm-transport-current"})

const transportDecorations = StateField.define({
  create: () => Decoration.none,
  update(decorations, transaction) {
    decorations = decorations.map(transaction.changes)
    for (const effect of transaction.effects) {
      if (effect.is(setTransportDecoration))
        return effect.value
    }
    return decorations
  },
  provide: field => View.decorations.from(field)
})

const highlight = HighlightStyle.define([
  // System field keys (rhythm, key, octave, ...).
  {tag: tags.propertyName, color: "#7dcfff"},
  // User-defined names (variables and patterns).
  {tag: tags.variableName, color: "#c0caf5"},
  // Part headers (`name:` lines). The vendored @lezer/highlight has no
  // 'label' tag, so the heading tag is used instead.
  {tag: tags.heading3, color: "#7aa2f7", fontWeight: "700"},
  {tag: tags.operator, color: "#bb9af7"},
  {tag: tags.punctuation, color: "#a9b1d6"},
  {tag: tags.number, color: "#ff9e64"},
  {tag: tags.atom, color: "#9ece6a", fontWeight: "700"},
  {tag: tags.string, color: "#e0af68"},
  {tag: tags.keyword, color: "#bb9af7"},
  {tag: tags.comment, color: "#565f89", fontStyle: "italic"},
  {tag: tags.invalid, color: "#f7768e", textDecoration: "underline wavy"}
])

function requestApply() {
  if (typeof IPlugSendMsg === "function") {
    IPlugSendMsg({type: "apply", text: view.state.doc.toString()})
  }
}

const view = new EditorView({
  doc: "",
  parent: document.getElementById("editor"),
  extensions: [
    basicSetup,
    Prec.high(keymap.of([
      {
        key: "Mod-Enter",
        run: () => {
          requestApply()
          return true
        }
      },
      {
        key: "Space",
        run: (view) => {
          view.dispatch(view.state.replaceSelection(" "))
          return true
        }
      }
    ])),
    midilangLanguage,
    syntaxHighlighting(highlight),
    transportDecorations,
    View.updateListener.of(update => {
      if (update.docChanged) {
        appliedText = ""
        appliedRevision = -1
        rhythmRanges = []
        if (typeof IPlugSendMsg === "function") {
          IPlugSendMsg({type: "edited"})
        }
        Promise.resolve().then(updateTransportDecoration)
      }
    })
  ]
})

// iPlug2's injected key handler leaves text inputs alone but would otherwise
// cancel keys aimed at CodeMirror's contenteditable element.
view.contentDOM.setAttribute("type", "text")
view.contentDOM.type = "text"

let appliedText = ""
let appliedRevision = -1
let rhythmRanges = []
let transport = {playing: false, step: -1, steps: [], barProgress: -1, absBar: -1, revision: -1}
let decorationKey = ""

function updateTransportDecoration() {
  const documentIsApplied = appliedRevision >= 0 && transport.revision === appliedRevision && appliedText === view.state.doc.toString()
  const ranges = []
  if (documentIsApplied) {
    ranges.push(...transportRanges(appliedText, rhythmRanges, transport))
    ranges.push(...findAllActiveRanges(appliedText, transport))
  }
  ranges.sort((a, b) => a.from - b.from)
  const key = ranges.map(range => `${range.from}:${range.to}`).join(",") + `:${transport.revision}`

  if (key === decorationKey)
    return

  decorationKey = key
  const decorations = ranges.length > 0
    ? Decoration.set(ranges.map(range => currentTransportMark.range(range.from, range.to)))
    : Decoration.none
  view.dispatch({effects: setTransportDecoration.of(decorations)})
}

function setDocument(message) {
  const text = typeof message.text === "string" ? message.text : ""
  appliedText = ""
  appliedRevision = -1
  rhythmRanges = []
  view.dispatch({
    changes: {from: 0, to: view.state.doc.length, insert: text},
    selection: {anchor: 0}
  })
  appliedText = text
  appliedRevision = Number.isInteger(message.revision) ? message.revision : -1
  rhythmRanges = findRhythmRanges(text)
  updateTransportDecoration()
}

function markApplied(message) {
  appliedText = view.state.doc.toString()
  appliedRevision = Number.isInteger(message.revision) ? message.revision : -1
  rhythmRanges = findRhythmRanges(appliedText)
  updateTransportDecoration()
}

function setTransport(message) {
  transport = {
    playing: message.playing === true,
    step: Number.isInteger(message.step) ? message.step : -1,
    steps: Array.isArray(message.steps) ? message.steps.filter(Number.isInteger) : [],
    barProgress: Number.isFinite(message.barProgress) ? message.barProgress : -1,
    absBar: Number.isFinite(message.absBar) ? message.absBar : -1,
    revision: Number.isInteger(message.revision) ? message.revision : -1
  }
  updateTransportDecoration()
}

// Hosts with "send all keyboard input to plugin" (e.g. REAPER's VST3 wrapper)
// deliver navigation keys to the plugin instead of the web view, and WebKit
// consumes plain navigation keys natively. The native side forwards them here:
// focus the editor and replay the key so CodeMirror's standard keymap handles
// it (caret move or modifier selection).
function key(name, shift, alt, ctrl, meta) {
  if (typeof name !== "string" || name === "")
    return

  view.contentDOM.focus()
  view.contentDOM.dispatchEvent(new KeyboardEvent("keydown", {
    key: name,
    shiftKey: shift === true,
    altKey: alt === true,
    ctrlKey: ctrl === true,
    metaKey: meta === true,
    bubbles: true,
    cancelable: true
  }))
}

window.midilang = {setDocument, markApplied, setTransport, requestApply, key}
