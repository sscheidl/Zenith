# Zenith

Zenith is an independent editor for the Novation Summit on official firmware, and the
first reference product for reusable τAUREON editor components.

This repository currently holds **milestone 1, the Windows offline foundation**. It
builds and tests without MIDI ports, a Summit or a DAW. The Zenith libraries and the
preview tool link the engine's Core component only and cannot open a physical MIDI
port. One test links the engine's WinMM backend to prove the boundary; it lists ports
and never opens one.

| Part | What it does | Where |
| --- | --- | --- |
| Build and MIDI boundary | C++20, the pinned τAUREON MIDI Engine as an installed CMake package, an injectable transport | [docs/BUILD.md](docs/BUILD.md) |
| Summit state and controls | Single/Multi, Part A/B, edit origin; Filter Resonance (CC 79), Filter Frequency (CC 29/61), LFO 1 Phase (NRPN 0:70) in both directions against a fake MIDI stream | `include/zenith/summit`, [docs/SOURCES.md](docs/SOURCES.md) |
| Patch and bank files | Byte-preserving import/export and classification of the measured Summit file shapes, with a Peak negative case | `include/zenith/patch` |
| Modulation preview | One locally modelled LFO on one control, timestamped snapshots, observed values kept apart from estimates | `include/zenith/modulation`, `apps/zenith_preview.cpp` |
| Audio-return baseline | Measurement procedure and results sheet for Studio One and the AudioFuse 16Rig, to run under a separate hardware approval | [docs/audio-return-baseline.md](docs/audio-return-baseline.md) |

## Quick start

```powershell
./tools/AcquireEngine.ps1
cmake --preset vs2022-x64
cmake --build --preset debug
ctest --preset debug
```

Show the modulation preview:

```powershell
./build/vs2022-x64/Debug/zenith_preview.exe --out build/preview/modulation-preview.html
```

## Boundaries

- Physical MIDI and SysEx I/O, patch writes, bank restore and firmware actions need the
  owner's approval and are not part of this milestone.
- Every address, range and channel rule has a cited source or is listed as an open
  assumption in [docs/SOURCES.md](docs/SOURCES.md). Nothing is derived from the vendor
  demo or from preset names.
- Real presets are private. Shared tests use synthetic data; the optional local check
  reads the owner's backups in place and copies nothing into this tree.
- The integrated audio engine, full panel bindings, VST3 recall and MCP are later
  milestones.

State of the work, commands run and remaining checks:
[docs/milestone-1-handoff.md](docs/milestone-1-handoff.md).

## Licence

MIT, see [LICENSE](LICENSE).
