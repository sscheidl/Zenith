# Milestone 1 handoff

2026-12-28 · branch `claude/milestone-1-offline-foundation` · for owner review and the
independent Codex review.

Everything below marked **MEASURED** was run on 2026-12-28 on the toolchain in
[BUILD.md](BUILD.md). No MIDI port was opened, nothing was sent to a Summit and no
file in the owner's backup was changed. Everything about the hardware is
**NOT MEASURED**.

## Deliverables against the acceptance criteria

| Work | State | Evidence |
| --- | --- | --- |
| Build and MIDI boundary | Done | Engine package 0.5.0 at `d96d252`, consumed through `find_package(... EXACT)` plus a revision stamp. Clean configure, Debug and Release build with `/W4 /WX`, offline test run. Libraries and tools link the Core component only; one test links WinMM and never opens a port. The Summit meaning lives in `zenith_summit`; the engine is unmodified. |
| First Summit state and controls | Done | `SummitSession`: Single/Multi, Part A/B, origin `device` / `editor` / `host`. Three parameters in both directions over the fake transport. `ControlStreamTests`, `SessionTests`. Sources and open assumptions A1–A4 in [SOURCES.md](SOURCES.md). |
| Offline patch and bank regression | Done | `zenith_patch` on the engine's `load_syx_file`, `save_syx_raw`, `save_syx_frames`. `PatchFileTests` with synthetic data; `LocalBackupTests` against the five verified backup files, in place. |
| Modulation preview | Done | `LfoPreview`, two deterministic fixtures, `zenith_preview` with one dial per snapshot. `ModulationTests`, `PreviewIntegrationTests`. |
| Audio-return baseline | Prepared, not run | [audio-return-baseline.md](audio-return-baseline.md) and [audio-return-results.csv](audio-return-results.csv). Needs a hardware approval. |

## Commands run and results

**MEASURED 2026-12-28.**

| Command | Result |
| --- | --- |
| `./tools/AcquireEngine.ps1 -RunEngineTests` | Engine `d96d252` built in Debug and Release; engine suite 18 of 18 passed in each; installed to `build/engine` |
| `cmake --preset vs2022-x64` (after deleting the build tree) | Configured, "TAUREON MIDI Engine 0.5.0 @ d96d252…" |
| `cmake --build --preset debug`, `cmake --build --preset release` | Built, 0 warnings, 0 errors |
| `ctest --preset debug`, `ctest --preset release` | 7 passed, `LocalBackupTests` skipped (variable not set), in each configuration |
| `ctest --preset release -R Stress --repeat until-fail:10` | Passed 10 of 10 |
| `ctest --preset release -R LocalBackupTests` with `ZENITH_SUMMIT_BACKUP_DIR` set | Passed |
| `zenith_preview --out …` from the Debug and the Release build | Text and HTML byte-identical between the two; the page was opened and checked by eye |

Three mutation probes, each reverted afterwards: letting an echo overwrite the visible
value makes `SessionTests` fail (3 checks), classifying a bank without the byte 8
requirement makes `PatchFileTests` fail (2 checks), and removing the lock from the
session's message handler makes `SessionStressTests` crash with heap corruption.

### What the tests cover

- **Channels and parts.** Single uses the Global channel only. Multi maps each Part
  channel to its part; Global-channel input and a shared Part channel are reported and
  not applied. Part A and Part B streams are interleaved message by message, including
  half-finished pairs and NRPN selections.
- **Limits.** 0 and maximum for each parameter in both directions; 121–127 for LFO 1
  Phase is reported and not applied; out-of-range edits send nothing.
- **Incomplete sequences.** First half only, repeated first half, orphan second half,
  unexpected second byte, data entry without or with half a selection, a pair torn by
  reported data loss, truncated and empty messages. None produces a value.
- **Echo.** Immediate loopback from inside `send()`, delayed echo, expiry, three quick
  sends, an echo for the other part. A genuine edit that arrives between a send and
  its echo stays visible with origin `device`, for a single CC and for a CC pair.
- **Failure.** A send refused halfway is not an edit and leaves no expected echo.
- **Threads.** Two device streams on separate channels, an editor whose echoes land
  between the halves of the device's CC pairs, and a polling reader, all at once. No
  sequence is torn or misrouted, origins stay correct, every echo is matched and only
  the editor's messages are transmitted. This is a stress test, not a proof: MSVC has
  no thread sanitizer.
- **Physical backend boundary.** The installed WinMM transport constructs, enumerates
  (37 endpoints on the test machine, none opened) and stays closed. A session on it
  refuses an edit cleanly: no value, no expected echo, nothing transmitted.
- **Files.** No-edit import/export returns every byte and every frame in order through
  both export routes; exports never overwrite. The three measured shapes are told
  apart. The header answers only "Summit or not". A Peak bank with the same size,
  frame count and frame length is `not_summit`. A lone Multi frame, 127 frames, wrong
  byte 8, odd and mixed lengths are `summit_unverified`; mixed devices, truncated files
  and stray bytes are named as such and damaged files are refused on export. The file
  name plays no part.
- **Modulation.** Analytic values at known phases, key retrigger, changed phase
  setting, Free phase, clamping, stale base, reset, clock start, stop, continue,
  missing clock and a clock gap. Identical output on repeated runs. No `hardware`
  provenance is ever produced. Driving the preview from a fake MIDI stream transmits
  nothing.

### Local reference files (MEASURED 2026-12-28, read in place)

| File | Bytes | Frames | Shape | SHA-256 matches the evidence |
| --- | --- | --- | --- | --- |
| `Single Presets/Crazy Sine.syx` | 527 | 1 | `summit-single-patch` | yes |
| `Factory Presets/Factory Bank A.syx` | 67,456 | 128 | `summit-single-bank` | yes |
| `ZEN/ZEN BANK.syx` | 67,456 | 128 | `summit-single-bank` | yes |
| `Factory Presets/Multi Bank A.syx` | 132,992 | 128 | `summit-multi-bank` | yes |
| `Factory Presets/FirstWeekPeak.syx` | 67,456 | 128 | `not-summit` | no hash recorded |

Each was exported through both routes into the build tree, compared byte for byte and
the copies deleted again. New observation: byte 8 is `00` / `01` / `03` for the three
Summit shapes and byte 13 runs 0–127 through every bank, the Peak bank included. Both
are recorded as observations only (see [SOURCES.md](SOURCES.md)).

## Decisions worth a second look

1. **Engine revision.** `main` at `d96d252` (package 0.5.0) instead of the audited
   branch `c6aea7c` (0.3.0). Reason and consequences in [BUILD.md](BUILD.md).
2. **CC pair split (A1).** The published list does not say how 0–255 is divided over
   controllers 29 and 61. The code assumes the MIDI 14-bit pairing and reports anything
   else instead of decoding it, so a wrong assumption shows up as
   `incomplete-sequence` events on first hardware contact, not as wrong values.
3. **Echo policy (A4).** A matching value inside the window is an echo and never
   changes the visible state. Limit: a genuine panel move to exactly the value the
   editor just sent, inside the window, is indistinguishable and is counted as the
   echo.
4. **Mode change clears all values.** Another mode means another patch, so nothing
   observed before describes it.
5. **The visible control is an HTML/SVG page**, written by `zenith_preview`. No GUI
   toolkit was pinned for this milestone; the compact panel stays a design reference.
6. **Byte 8 as a consistency requirement.** A file with the Summit header that does
   not match a measured combination of frame count, length and byte 8 is
   `summit_unverified`, not guessed.
7. **Test helper.** A small `CHECK` macro instead of a pinned test framework.

## Remaining checks

All need hardware and the owner's approval unless noted.

- Close assumptions A1–A6 in [SOURCES.md](SOURCES.md) on a stock Summit.
- Run the audio-return baseline and fill the sheet.
- Verify a physical transport on the pinned revision with an open port: route
  restoration, disconnect recovery, send behaviour. WinMM links and enumerates; it has
  not been opened. WMS is not built.
- Detect mode, patch and channels from the device; read one Single and one Multi patch.
- No hardware needed: non-MSVC toolchains are untested, and the session has no run
  under a thread sanitizer.
- The assignment file `zenith-claude-code-task.md` in the project folder is left
  untracked: it links into the private L2A case.
