# Sources and open assumptions

Every address, value range and channel rule used in milestone 1 is listed here as
either **sourced** or an **open assumption**. Open assumptions carry an identifier that
also appears in the code and in the tests that depend on it. None of them is derived
from the vendor demo or from preset names. All of them are **NOT MEASURED** on a Summit.

Sources, read 2026-12-28:

- **[N-APP]** Novation, *Summit appendix*: "MIDI parameters list", "MIDI operation in
  single and multi patch modes", "Patch import via SysEx".
  <https://userguides.novationmusic.com/hc/en-gb/articles/25003993283986-Summit-appendix>
- **[N-DET]** Novation, *Summit in detail*: LFO menus, MIDI pages of the Settings menu.
  <https://userguides.novationmusic.com/hc/en-gb/articles/25003971047186-Summit-in-detail>
- **[MIDI]** MIDI 1.0 Detailed Specification: controller numbers 6, 38, 98–101 and the
  14-bit controller pairing (controller *n* and *n* + 32).
- **[N-CMS]** Novation, *Circuit Mono Station MIDI Parameters* (PDF, another Novation
  synth): "CC(8) denotes a CC pair where the second CC is used to create an 8-bit
  message for a 0-255 value range." Its table pairs controller *n* with *n* + 32, for
  example 29:61. It does not give the bit layout or the order.
  <https://fael-downloads-prod.focusrite.com/customer/dev/s3fs-public/novation/downloads/15733/circuit-mono-station-midi-parameters-v1.pdf>
- **[KC-2.2]** The Keyboard Chronicles, copy of the Peak and Summit 2.2 firmware release
  notes, bug fixes for Summit: "Ignores LSB in CC pairs – LSB is no longer ignored, this
  reduces stepping when controlling Summit via external MIDI". A secondary copy: the
  post names no origin, and Novation's download page lists no 2.2 document.
  <https://keyboardchronicles.com/2023/08/13/novation-peak-and-summit-2-2-firmware-release-notes/>
- **[GIPFEL]** README of `gipfel_mpe`, an unofficial MPE patch for the Summit by a third
  party (not Novation, not used by Zenith): "for Summit firmware **2.2 (build 2121)**
  only, with FPGA build 778", and a boot screen reading "MPE3 Ver 126.778". It names the
  three numbers together; it does not say what 126 stands for. Read 2026-12-28.
  <https://github.com/michaelkollmann/gipfel_mpe>
- **[PE]** Peak Editor by Patrik Pistol, published CC, NRPN and SysEx reference for Peak and
  Summit, last updated 2026-12-25. Third party. Names command 40 as the request for the
  current Single and command 42 for the Multi edit buffer. Only the reference was read,
  not the program code. <https://peakeditor.pistolinstruments.com/llms-full.txt>
- **[FILES]** Offline measurement of the owner's backup files, 2026-12-28, recorded in
  `zenith-transfer-evidence.md` of the L2A case and repeated by `LocalBackupTests`.

## Sourced

| Fact | Value | Source |
| --- | --- | --- |
| Filter Resonance | CC 79, range 0–127 | [N-APP] parameter list |
| Filter Frequency | "CC pair" 29, 61, range 0–255 | [N-APP] parameter list |
| LFO 1 Phase | NRPN 0:70, range 0–120 | [N-APP] parameter list |
| LFO Phase settings | "Free; 0deg to 357deg (in 3deg increments)"; with any setting but Free the LFO restarts at that point on each key press | [N-DET] LFO 1 and LFO 2 menus |
| Single patch channel | Data is sent and received on the Global channel only; the Part channels carry nothing | [N-APP] channel table |
| Multi patch, transmit | Each Part is transmitted on its own channel; nothing on the Global channel | [N-APP] channel table, [N-DET] PartA Chan |
| Multi patch, receive | Each Part accepts data on its assigned channel | [N-APP] channel table; MEASURED 2026-12-28 for resonance and cutoff, see [hardware-session-4.md](hardware-session-4.md) |
| Channel settings | `PartA Chan`, `PartB Chan`, `Globl Chan`, each 1–16 | [N-DET] MIDI pages |
| Panel moves are transmitted | Controls send MIDI when `Local` is On and `CC/NRPN` is Transmit or Rec+Tran | [N-DET] Local Control |
| Bank import destination | A bank keeps a reference to its original memory location and is loaded back there | [N-APP] Patch import via SysEx |
| NRPN transport | CC 99 and CC 98 select, CC 6 and CC 38 enter data; 127/127 deselects; an RPN selection takes over data entry | [MIDI] |
| Summit SysEx prefix | `F0 00 20 29 01 11 01 33`, shared by Single and Multi frames | engine profile `novation-summit.profile.json`, [FILES] |
| Measured file shapes | 1 × 527 bytes (Single patch), 128 × 527 (Single bank), 128 × 1,039 (Multi bank) | [FILES] |
| Peak prefix | `F0 00 20 29 01 10 00 7E` in the Peak reference bank, 128 × 527 bytes | [FILES] |

Zenith does not hard-code channel numbers. The session takes all three channels as
explicit configuration.

## Open assumptions

| ID | Assumption | Why it is open | Where it lives | How to close it |
| --- | --- | --- | --- | --- |
| A1 | A "CC pair" is a MIDI 14-bit controller holding a left-aligned 8-bit value: the first controller carries the upper seven bits, the second carries the lowest bit as 0 or 64. The first controller is sent first. | [N-APP] gives the two numbers and the range, not the split or the order. 61 = 29 + 32 matches the [MIDI] pairing. | `split_pair`, `join_pair` in `Parameters.hpp`; a second byte other than 0 or 64 is reported and never decoded | **Closed for panel output, MEASURED 2026-12-28:** 531 Filter Frequency pairs and 538 LFO 1 Rate pairs (CC 30/62) arrived first controller first, second byte only 0 or 64, all values 0–255 seen. See [hardware-session-1.md](hardware-session-1.md). On input the Summit acts on CC 29 at once and in either order ([hardware-session-2.md](hardware-session-2.md)). **Second controller on input, MEASURED 2026-12-28:** each controller is applied on its own and in either order, confirmed by reading the edit buffer back ([hardware-session-3.md](hardware-session-3.md)). [KC-2.2] says firmware before 2.2 ignored it. The owner's OS 126.778 is probably firmware 2.2: [GIPFEL] names firmware 2.2, FPGA build 778 and the boot string 126.778 together. The owner confirms official firmware, no community build. The link to 2.2 is an inference from a third-party source, not a Novation statement. |
| A2 | An NRPN edit is CC 99 (0), CC 98 (70), then the value in CC 6. CC 38 is not sent and is ignored when received. "0:70" means MSB 0, LSB 70. | [N-APP] lists the address only. | `encode_edit`, `ControlStream` | **Closed for panel output, MEASURED 2026-12-28:** 145 edits of LFO 1 Phase per part arrived as CC 99 = 0, CC 98 = 70, CC 6 = value, address repeated for every step, no CC 38. See [hardware-session-1.md](hardware-session-1.md). **Input, MEASURED 2026-12-28:** the Summit acts on the same three messages without CC 38 (values 0, 1 and 61, Single mode); see [hardware-session-2.md](hardware-session-2.md). How it treats a received CC 38 is not measured. |
| A3 | LFO 1 Phase raw 0 is Free and raw *n* is (*n* − 1) × 3 degrees. | [N-DET] gives 121 settings and [N-APP] the range 0–120; the order of the mapping is not stated. | `start_phase_cycles` | **Confirmed at the three points, MEASURED 2026-12-28:** the owner read Free, 0° and 357° on the display; the log holds 0, 1 and 120 at those points, and no value above 120. The 3° step in between was not read off the display. |
| A4 | An edit Zenith sent may come back within 250 ms and is then an echo. An echo never replaces a genuine device edit that arrived in between. | Whether a stock Summit or its MIDI route returns received control data, and in which order relative to panel moves, is unknown. | `SessionConfig::echo_window`, `SummitSession::apply_incoming` | **MEASURED 2026-12-28:** a stock Summit on USB returned none of the edits sent in sessions 2 to 5, so no echo confirms an edit; a readback does. See [hardware-session-5.md](hardware-session-5.md). A panel move and an edit at the same moment are not measured. |
| A5 | Every observed key press restarts the model LFO at the set phase. | [N-DET] describes the restart; per-voice LFO state, legato and Mono trigger rules are not modelled. | `LfoPreview::note_on` | Milestone 3 retrigger tests |
| A6 | The preview's waveform shapes, polarity, rate in Hz and depth in destination units are fixture inputs. | No source maps Summit LFO rate, depth or waveform to these units. | `LfoRoute` | Milestone 3 waveform and rate tests |

## Explicitly not established

- **Patch type and destination from the header.** The eight prefix bytes are the same
  for the Single patch, Single bank and Multi bank files. `classify_header` therefore
  answers only "Summit or not". Bytes 8 and 13 were *observed* ([FILES]: byte 8 is
  `00`, `01`, `03` in the three shapes; byte 13 runs 0–127 through each bank, in the
  Peak bank too). Their meaning is undocumented. Zenith uses byte 8 only as an extra
  consistency requirement for a measured shape and never reads a bank, slot or patch
  type from either byte. `Destination` has the single value `not_established`.
- **Other Summit file shapes.** A lone 1,039-byte frame, other frame counts or lengths,
  mixed files and settings or "All" dumps are reported as `summit_unverified`. They
  still import and export byte for byte.
- **Global-channel data in a Multi patch.** [N-APP] makes reception depend on Layer,
  Split or Dual mode and on Multipart Control. The session ignores and reports such
  input, and sends only on Part channels.
- **Both Parts on one channel.** Input is reported as ambiguous and not applied, and
  sends are refused.
- **Mode, patch and channel detection from the device.** Not implemented; the session
  is told.
- **Device telemetry of modulation.** No stock-firmware path is known. The provenance
  value `hardware` exists and is never produced.
