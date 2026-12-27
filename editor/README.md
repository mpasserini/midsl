# Midilang CodeMirror editor

The plugin uses iPlug2's `IWebViewControl` to embed CodeMirror in the existing `IGraphics` window. The standalone `webview/` repository is not needed: iPlug2 already wraps WKWebView on macOS and WebView2 on Windows without creating a separate window or event loop.

## Files

- `src/main.js`: editor setup, native bridge, and transport decorations.
- `src/midilang.js`: Midilang syntax mode and rhythm-token source mapping.
- `src/midilang.test.js`: source-mapping and transport-decoration tests.
- `../resources/web/index.html`: WebView page and editor styling.
- `../resources/web/editor.js`: generated, self-contained browser bundle. Commit this file so normal plugin builds do not need Node.js.
- `../resources/web/THIRD_PARTY_LICENSES.txt`: generated licenses for the bundled runtime.

## Rebuild after frontend changes

Use Node.js 18 or newer:

```bash
cd editor
npm ci
npm test
npm run build
```

`npm run build` regenerates both `editor.js` and the license file. Do not edit those generated files directly.

## Native bridge

The WebView exposes `window.midilang` with these functions:

- `setDocument({text, revision})`: replace the document after the page loads.
- `markApplied({revision})`: mark the current document as the active sequencer program.
- `setTransport({playing, step, revision})`: flash the current rhythm token.
- `requestApply()`: send the current text to C++ for parsing and activation.
- `key(name, shift)`: replay a navigation key (arrow, Home/End, PageUp/PageDown) as if pressed in the editor. Hosts that route keyboard input to the plugin instead of the web view (REAPER's VST3 wrapper with "Send all keyboard input to plugin") forward these through `MIDSL::OnKeyDown`, which calls this function.

The transport flash maps the C++ step — the active leaf's index in the expanded rhythm tree — onto the matching source token. Rhythm lines made of variable references therefore flash the tokens inside the definitions in turn, while the reference tokens on the rhythm line flash by time window (all lines with references behave this way). Variable definitions referenced by a flashing line no longer flash on their own cycle. With parts and a `sequence` line, programs are indexed like the C++ parser (one program per playing part, ordered by first appearance in the flattened groups), a part's rhythm tokens flash only while that part's entry is active, and its other fields restart at each entry.

The native Apply button calls `requestApply()`. Cmd+Enter on macOS or Ctrl+Enter on Windows does the same. Unapplied edits clear the transport decoration so it cannot highlight stale source offsets.

On the audio thread, `ProcessBlock()` only publishes atomics for the transport-running state and current rhythm step. `OnIdle()` reads them on the UI thread and evaluates JavaScript only when the step, playing state, or program revision changes.
