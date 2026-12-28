# Build record

## Pinned engine

| Item | Value |
| --- | --- |
| Repository | `https://github.com/sscheidl/TAUREON-Synth-Tool-V4` |
| Source revision | `d96d252cead0457d18d1b9df17f3cbf16d9b48a0` (`main`, includes the WMS watcher shutdown fix `1efaa26`) |
| Package | `TaureonMidiEngine` **0.5.0**, requested `EXACT` |
| Components linked by Zenith | Libraries and tools: `Core` only (`TaureonMidiEngine::MidiEngine`). One test: `WinMM` (`TaureonMidiEngine::WinmmTransport`) |
| Pin files | [cmake/engine-revision.txt](../cmake/engine-revision.txt), [cmake/ZenithEngine.cmake](../cmake/ZenithEngine.cmake) |

The revision is the one the D-50 librarian already pins, so both consumers build
against the same engine. The reuse audit in the L2A case reviewed `c6aea7c`, a branch
that advertises package 0.3.0; `main` at `d96d252` was chosen because it is the merged
line and carries the watcher fix that audit asks for.

The engine is consumed through its existing CMake package interface, as an installed
package in a private prefix. `tools/AcquireEngine.ps1` fetches exactly the pinned
revision, builds it, installs it to `build/engine` and writes a revision stamp.
`cmake/ZenithEngine.cmake` refuses to configure when the package version or the stamp
differs from the pin.

Every Zenith library and the preview tool link the `Core` component alone, and
`CMakeLists.txt` fails the configure step if one of the libraries ever links a
backend. The `WinMM` component is linked by a single test, `WinmmBoundaryTests`. It
constructs the transport, asks Windows which ports exist and puts a `SummitSession` on
the closed transport; it never calls `open()`, so no port is opened and nothing is
sent. The WMS transport is not built.

## Toolchain (MEASURED 2026-12-28)

| Tool | Version |
| --- | --- |
| Windows | 11 Pro, 10.0.26300 |
| Visual Studio Build Tools 2022 | 17.14.37314.3 |
| MSVC | 19.44.35227.0 (toolset 14.44.35207), x64 |
| CMake | 4.4.2, generator `Visual Studio 17 2022` |
| Git | 2.53.0.windows.1 |
| Language | C++20, `/W4 /WX /permissive- /utf-8` for all Zenith code |

No other dependency: no test framework, no GUI toolkit.

## Commands

From the repository root, in PowerShell.

Engine, once per pin change (`-RunEngineTests` also runs the engine's own
hardware-free suite):

```powershell
./tools/AcquireEngine.ps1 -RunEngineTests
```

Clean configure, build and offline test run:

```powershell
cmake --preset vs2022-x64
cmake --build --preset debug
ctest --preset debug
cmake --build --preset release
ctest --preset release
```

Modulation preview:

```powershell
./build/vs2022-x64/Release/zenith_preview.exe --out build/preview/modulation-preview.html
```

Optional in-place check of the owner's verified backups. The variable names the
`Presets` folder of the Summit backup; without it the test reports *Skipped*:

```powershell
$env:ZENITH_SUMMIT_BACKUP_DIR = '<path to the Summit backup>\Presets'
ctest --preset release -R LocalBackupTests -V
```

Plug-in, optional (what it does: [plugin.md](plugin.md)). The first configure fetches JUCE 9.0.7 (used under AGPLv3,
see [framework-decision.md](framework-decision.md)) and refuses any other commit. It
needs about 1.7 GB in `build/vs2022-x64-plugin`. Build the two configurations one after
the other; started at the same time they collide in the shared folder:

```powershell
cmake --preset vs2022-x64-plugin
cmake --build --preset plugin-release
cmake --build --preset plugin-debug
```

The result is `build/vs2022-x64-plugin/plugin/ZenithSpike_artefacts/<config>/VST3/Zenith Spike.vst3`
and a standalone program beside it. The presets above this block never fetch JUCE.

Everything generated lands in `build/`, which is ignored by git and can be deleted.

## Layout

| Target | Links | Purpose |
| --- | --- | --- |
| `zenith_modulation` | nothing | LFO model, snapshots, HTML rendering |
| `zenith_summit` | engine Core | Parameter map, CC pair and NRPN assembly, session |
| `zenith_patch` | engine Core | `.syx` classification on the engine's framing and file handling |
| `zenith_app` | `zenith_summit`, `zenith_modulation` | One-way feed from session observations to the preview; session script runner |
| `zenith_preview` | `zenith_modulation` | Shows the reference fixtures |
| `zenith_session` | `zenith_app`, engine WinMM | Runs a session script on a physical port; sends only through the session |

`CMakeLists.txt` fails the configure step if `zenith_modulation` or `zenith_preview`
ever links anything else: the preview has no device write path by construction.

## Tests

| Test | Subject |
| --- | --- |
| `ControlStreamTests` | Parameter map, CC pair and NRPN encoding and assembly |
| `SessionTests` | Channels and parts, limits, incomplete sequences, echo, failures |
| `SessionStressTests` | The session with handlers on several threads, an editor sending and a reader polling; five runs of 20,000 rounds |
| `SessionScriptTests` | Script steps for `zenith_session`: what is accepted, what is sent, what is reported |
| `HostBridgeTests` | Host parameters to the session and back: what is sent, what never is, no feedback loop |
| `HostParamTests` | The host parameter list and its pinned VST3 ParamIDs |
| `PatchFileTests` | File shapes and byte-preserving round trips on synthetic data |
| `ModulationTests` | LFO model, fixtures, repeatable output |
| `PreviewIntegrationTests` | Fake MIDI stream to snapshot, with nothing transmitted |
| `WinmmBoundaryTests` | The installed WinMM backend behind the session, never opened |
| `LocalBackupTests` | Optional, the owner's backups in place |

## Fake transport

`tests/support/FakeTransport.hpp` implements the engine's `IMidiTransport`. It follows
the engine's own `FakeMidiTransport` (a private test seam that is not part of the
installed package): sends are recorded, received messages and data loss are injected
by the test, and with loopback on a send returns to the message handler from inside
`send()`.
