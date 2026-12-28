# Building MIDSL

These instructions use the macOS Xcode project in `projects/MIDSL-macOS.xcodeproj`.

## Prerequisites

- macOS with full Xcode installed.
- The `iPlug2` and `PEGTL` git submodules. `iPlug2` points at the `midilang` branch of the [mpasserini/iPlug2](https://github.com/mpasserini/iPlug2) fork, which carries the project's framework fixes (multiline text entry, WebView arrow-key monitor, REAPER key forwarding). After cloning, initialize submodules with:

  ```bash
  git submodule update --init --recursive
  ```

  After changing iPlug2 code: commit on the `midilang` branch in `iPlug2/`, push the branch to the fork, then commit the submodule pointer in this repository.
- macOS WebKit is used for the embedded CodeMirror editor; no separate WebView download is required.
- Node.js is **not** required for normal plugin builds because the generated CodeMirror bundle is committed. It is only needed to modify the frontend, as described below.
- Xcode command-line tools pointed at the full Xcode installation:

  ```bash
  sudo xcode-select -s /Applications/Xcode.app/Contents/Developer
  ```

- If prompted, accept the Xcode license:

  ```bash
  sudo xcodebuild -license accept
  ```

The VST3 build also requires the Steinberg VST3 SDK, which is **not** part of the submodules. See [VST3 SDK troubleshooting](#vst3-sdk-troubleshooting) if the SDK is missing.

## Build from the terminal

Start in the repository root, then enter the plugin directory:

```bash
cd MIDSL
```

List the available schemes if needed:

```bash
xcodebuild -project projects/MIDSL-macOS.xcodeproj -list
```

### VST3 Debug build

```bash
xcodebuild -project projects/MIDSL-macOS.xcodeproj -scheme "macOS-VST3" -configuration Debug build
```

### AUv2 Debug build

```bash
xcodebuild -project projects/MIDSL-macOS.xcodeproj -scheme "macOS-AUv2" -configuration Debug build
```

### All macOS targets

```bash
xcodebuild -project projects/MIDSL-macOS.xcodeproj -scheme "All macOS" -configuration Debug build
```

The build scripts copy the built plug-ins into the current user's Audio Units and VST3 folders. They also copy `resources/web/` into each bundle so CodeMirror runs entirely offline.

## Automated releases

Pushing a tag named `v*` (e.g. `git tag v1.0.1 && git push origin v1.0.1`) triggers [.github/workflows/release.yml](.github/workflows/release.yml), which on a GitHub-hosted macOS runner:

1. Checks out the repository and fetches all submodules with full history (`iPlug2`, `PEGTL`, and the CodeMirror editor vendors).
2. Downloads the Steinberg VST3 SDK into `iPlug2/Dependencies/IPlug/VST3_SDK` with the repository's own `download-vst3-sdk.sh` script (the SDK is not part of the submodules).
3. Builds the `macOS-VST3` and `macOS-AUv2` schemes in **Release** configuration with code signing disabled, then ad-hoc signs the bundles.
4. Zips each plug-in bundle with `ditto`, generates SHA-256 checksums, and attaches them to a GitHub release with auto-generated notes.

The workflow can also be run manually from the GitHub **Actions** tab via **workflow_dispatch**; manual runs publish the zips as workflow artifacts without creating a release, which is useful for testing the pipeline before tagging a release.

## Versioning

The version reported to hosts and shown in bundle metadata (`MIDSL v1.1.0 Copyright ...`) comes from `config.h` — it does not follow release tags automatically. Before tagging a release, bump both values:

```c
#define PLUG_VERSION_HEX 0x00010100
#define PLUG_VERSION_STR "1.1.0"
```

- `PLUG_VERSION_STR` is the semver string, e.g. `"1.1.0"`.
- `PLUG_VERSION_HEX` is `major << 16 | minor << 8 | patch`: `1.0.0` is `0x00010000`, `1.1.0` is `0x00010100`, `1.0.1` is `0x00010001`.

After editing `config.h`, force the change into incremental builds with `touch MIDSL.cpp` (or a clean build) — `config.h` is not listed as a project file, so Xcode does not track edits to it and may otherwise ship stale metadata.

## Rebuild the CodeMirror frontend (optional)

Only do this after changing files under `editor/src/` or the editor dependencies. Use Node.js 18 or newer:

```bash
cd editor
npm ci
npm test
npm run build
```

Commit the regenerated `resources/web/editor.js` and `resources/web/THIRD_PARTY_LICENSES.txt` together with the source changes. See [editor/README.md](editor/README.md) for the bridge and transport-highlighting design.

## Parser tests

The DSL parser is header-only (`MidilangParser.h`) and ships with a small
self-contained test suite in `Tests/MidilangParserTests.cpp`. It covers the
name-classification rules (field keys vs. variables vs. parts/patterns —
e.g. the regression where a top-level `note` assignment was silently dropped)
and core assembly behaviors. Run it with any C++17 compiler; only the PEGTL
submodule is required:

```bash
clang++ -std=c++17 -Wall -Wextra -I. -IPEGTL/include \
  Tests/MidilangParserTests.cpp -o /tmp/midilang_parser_tests
/tmp/midilang_parser_tests
```

The release workflow runs the same commands before building the plug-ins
(see the "Run parser tests" step in [.github/workflows/release.yml](.github/workflows/release.yml)).

## Windows WebView2

The Visual Studio projects use the same WebView2 and Windows Implementation Library NuGet packages as iPlug2's WebView examples. Enable NuGet package restore in Visual Studio, or run:

```bat
nuget restore MIDSL.sln
```

A WebView2 Runtime is required on Windows versions that do not include it. The pre/post-build scripts copy `resources/web/` beside the built binaries and into the relevant plug-in destinations.

## Installation paths

Check the installed bundles with:

```bash
find ~/Library/Audio/Plug-Ins -iname "*MIDSL*"
```

Typical paths are:

- VST3: `~/Library/Audio/Plug-Ins/VST3/MIDSL.vst3`
- AUv2: `~/Library/Audio/Plug-Ins/Components/MIDSL.component`

After building AUv2, you can validate it with:

```bash
auval -v aumi mqQN Mpas
```

`mqQN` and `Mpas` are the subtype and manufacturer IDs currently defined in `config.h`. (Apple's `auval` requires at least one uppercase character in the manufacturer code.)

## DAW smoke test

Use a DAW and plug-in format that support routing MIDI from the plugin to another instrument.

1. Insert **MIDSL** and route its MIDI output to an instrument or MIDI monitor.
2. Confirm that the CodeMirror editor contains the default program documented in the [DSL guide](DSL.md#quick-start), with colored assignment names, numbers, note names, scales, and rhythm tokens.
3. Set the host to 4/4 and start playback. Without pressing **Apply**, the default program (`rhythm o`) emits a note at the start of every bar.
4. Change `scale maj` to `scale dorian`. Transport highlighting should pause while the edit is unapplied. Press **Apply** or **Cmd+Enter** on macOS / **Ctrl+Enter** on Windows. The change is immediate, and transport highlighting resumes.
5. Clear the text and press **Apply**. No new generated notes should be emitted; the plugin does not wait for the next bar.
6. Stop host transport. Any active generated note should receive a note-off and the transport highlight should clear.
7. Restore a valid program and press **Apply**, then restart playback to confirm that sequencing resumes.

See the [DSL reference](DSL.md) for note durations, sequence stretching, scale degrees, and invalid-program behavior.

## VST3 SDK troubleshooting

If VST3 compilation reports missing files such as:

- `VST3_SDK/.../fbuffer.cpp`
- `VST3_SDK/.../vstcomponent.cpp`

clone the Steinberg SDK, including its submodules, into the iPlug2 submodule's dependency directory. From the `MIDSL` directory:

```bash
git clone --recursive https://github.com/steinbergmedia/vst3sdk.git iPlug2/Dependencies/IPlug/VST3_SDK
```

Verify the required files:

```bash
ls iPlug2/Dependencies/IPlug/VST3_SDK/base/source/fbuffer.cpp
ls iPlug2/Dependencies/IPlug/VST3_SDK/public.sdk/source/vst/vstcomponent.cpp
```

Then clean and rebuild VST3:

```bash
xcodebuild -project projects/MIDSL-macOS.xcodeproj -scheme "macOS-VST3" -configuration Debug clean
xcodebuild -project projects/MIDSL-macOS.xcodeproj -scheme "macOS-VST3" -configuration Debug build
```
