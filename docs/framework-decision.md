# Framework for the Zenith plug-in and GUI: decision

2026-12-28 · **Decided by the owner on 2026-12-28: JUCE 9, binaries under AGPLv3.** Pinned to 9.0.7; a spike is built and measured (section 5), the real plug-in is not.

**Recommendation: JUCE 9, pinned to one release tag, with the τAUREON MIDI Engine kept
for all MIDI.** The decision that comes with it is the licence of the distributed
binaries (section 3).

## 1. What the framework must do

| Need | Where it comes from |
| --- | --- |
| One code base for a standalone program and a VST3 instrument on Windows | Plan, milestone 2 and the MCP route through Studio Pro |
| Host-visible parameters whose VST3 ParamIDs never change between builds, and a shipped id → ParamID list | MCP route: `vstp<ParamID>` |
| Saved plug-in state that reopens without hardware | Milestone 2 exit criterion |
| A dense custom panel with keyboard use, focus and readable scaling | Compact view and the owner's feedback on tab switching |
| No device I/O on the host audio thread | Architecture rule |
| Reuse by a second consumer later | Milestone 5 |

The Zenith libraries stay as they are in every option: `zenith_summit`, `zenith_patch`
and `zenith_modulation` have no GUI dependency, and the session takes an injected
transport.

## 2. Candidates

| | JUCE 9 | VST3 SDK 3.8 with VSTGUI | iPlug2 |
| --- | --- | --- | --- |
| Licence | AGPLv3 or the commercial JUCE licence. The commercial Starter tier is free up to 20,000 USD revenue per year, Indie up to 300,000 USD (figures from JUCE 8; JUCE states the JUCE 9 terms are unchanged). | SDK under MIT since 3.8 (October 2025). VSTGUI under a BSD-style licence. | zlib-like, permissive |
| Standalone and VST3 from one target | Yes | VST3 yes. Standalone only through a small sample wrapper. | Yes |
| ParamIDs | Derived from a string id per parameter, so stable while the string is stable. **To verify** in the spike. | Chosen freely as numbers. The most direct control. | By parameter position. Stable only if the order never changes. |
| GUI | Mature, custom drawing, scaling, keyboard focus | Workable, more manual effort | Workable, smaller set of controls |
| Fit with the owner's other work | The owner's two existing editors (PreenFM, Daisy Control Panel) are JUCE 9 with CMake. Their widgets and host experience carry over, and milestone 5 names them as the second consumer. | A second GUI toolkit next to JUCE | A third framework, no experience here |
| Risk | Licence choice. Large dependency. | Most code to write. No reuse. | Its own README calls it not production ready (may be dated). |

Qt is not a candidate: it is no plug-in framework, and an earlier design note already
advised against a shared JUCE/Qt widget layer.

Confirmed facts: the licences of the VST3 SDK and of JUCE as cited below, and the JUCE
versions in the owner's two editors (9.0.0 and 9.0.4, read from their build files).
Assumptions: the ParamID behaviour in the table, and the relative effort.

## 3. What JUCE means for the licence

Zenith's own source is MIT and can stay MIT. A binary that contains JUCE must be
distributed under one of two terms:

- **AGPLv3.** Free. Anyone who receives the plug-in may demand the complete source of
  that build. For a public MIT repository this costs nothing in practice. Both existing
  editors already go this way.
- **Commercial JUCE licence.** Needed only for a closed-source release. Free below the
  Starter revenue limit, paid above it.

The choice can change later without touching code, as long as no third-party code under
AGPL-only or GPL-only terms is added in the meantime.

## 4. Proposed first step after the decision

A spike, not the panel:

1. A JUCE plug-in target with the three measured parameters per part, built as VST3
   and standalone, with JUCE fetched at a pinned tag.
2. List its ParamIDs with the owner's `vstparam` tool, rebuild, list again: the IDs
   must be identical. Read and set one parameter in Studio Pro through
   `vstp<ParamID>`.
3. Save and reopen a Studio Pro song without the Summit connected.

Open decisions the spike needs from the owner: the JUCE tag to pin, and how Part A, B
and Both appear to the host (one parameter set plus a part selector, or one set per
part). A set from the host moves the hardware and needs the same consent as any other
device write.

## 5. Spike, first results (MEASURED 2026-12-28)

Owner decisions for the spike: JUCE 9.0.7 (commit `ae9ad0d`, checked at configure time)
and one parameter set per slot, so Single, Part A and Part B each have their own host
parameters. Build: `cmake --preset vs2022-x64-plugin`, then
`cmake --build --preset plugin-release` (run Debug and Release one after the other, not
at the same time). The plug-in is `Zenith Spike`; it sends no MIDI and opens no device.

| Question | Result |
| --- | --- |
| Are the ParamIDs derived from the string id? | Yes. `VST3ClientExtensions::convertJuceParameterId` hashes the id and clears the top bit; read in the JUCE 9.0.7 source. |
| Do they match the list Zenith computes without JUCE? | Yes, all nine, read from the built plug-in with the owner's `vstparam` tool. `HostParamTests` pins the numbers. |
| Are they the same in two builds? | Yes, the Debug and the Release plug-in list identical parameters. |
| Does the host list stay readable? | Only after setting `JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0`. By default JUCE added 2,048 "MIDI CC" parameters. Now: nine parameters plus JUCE's Bypass. |

| ParamID | String id | Host name |
| --- | --- | --- |
| 157447710 | `summit.filter.resonance/single` | Single Filter Resonance |
| 815484240 | `summit.filter.frequency/single` | Single Filter Frequency |
| 1017888749 | `summit.lfo1.phase/single` | Single LFO 1 Phase |
| 965722315 | `summit.filter.resonance/a` | A Filter Resonance |
| 1404416601 | `summit.filter.frequency/a` | A Filter Frequency |
| 300241308 | `summit.lfo1.phase/a` | A LFO 1 Phase |
| 965722316 | `summit.filter.resonance/b` | B Filter Resonance |
| 1404416602 | `summit.filter.frequency/b` | B Filter Frequency |
| 300241309 | `summit.lfo1.phase/b` | B LFO 1 Phase |

### In Studio Pro (MEASURED 2026-12-28)

`Zenith Spike` loaded on an instrument track by the owner; read and set through the
owner's `fender-studio-mcp` server (`live_instrument_params`,
`live_set_instrument_param`). Studio Pro version not recorded.

| Question | Result |
| --- | --- |
| Does the host reach the parameters as `vstp<ParamID>`? | Yes, all nine. An invented id was reported as missing. |
| What does the host report per parameter? | A raw range of 0 to 10,000 and the plug-in's own value text, the Summit value as an integer ("201"). |
| Can a value be set? | Yes, by value text ("201", "61") and by normalised value (90/127 gave the text "90"). The other parameters stayed at 0. |

The owner's screenshots of the plug-in's generic editor show the nine parameters, and
after the sets the values 61, 90 and 201 at the three parameters that were set.

**A saved song reopens with the values.** The owner saved, closed and reopened the song
and reported the same window. Read through `vstp<ParamID>` afterwards: 61, 90 and 201
at the three parameters, 0 at the other six.

All three questions of the spike are answered with yes. **NOT MEASURED:** a restart of
Studio Pro itself (the bridge session was the same before and after, so the program kept
running), host automation of the parameters, and any connection to the Summit: the
spike has none.

## Sources

- JUCE licence file in the 9.0.4 release (AGPLv3 or JUCE 9 End User Licence Agreement).
- JUCE forum, "JUCE 9: No pricing or EULA changes", and "Revenue limits for JUCE
  tiers" (Starter 20,000 USD, Indie 300,000 USD; JUCE 8 figures).
- Steinberg VST 3 developer portal, "VST 3 License" (MIT since 3.8; VSTGUI BSD-like).
- iPlug2 repository README (licence, maturity statement).

## Deutsch (Kurzfassung)

**Entschieden am 28.12.2026: JUCE 9 unter AGPLv3, auf eine Version festgelegt. MIDI läuft weiter über die
τAUREON MIDI Engine.** Die beiden vorhandenen Editoren (PreenFM, Daisy Control Panel)
nutzen bereits JUCE 9, ihre Bedienelemente und die Host-Erfahrung lassen sich
übernehmen. JUCE liefert Standalone und VST3 aus einem Projekt.

Die Alternative VST3 SDK mit VSTGUI hat die freiere Lizenz (MIT) und die direkteste
Kontrolle über die Parameter-IDs, bedeutet aber am meisten Eigenarbeit und ein zweites
GUI-Werkzeug. iPlug2 wäre ein drittes Framework ohne Erfahrung hier.

**Lizenzfolge bei JUCE:** Der Zenith-Quelltext bleibt MIT. Das ausgelieferte Plug-in
steht entweder unter AGPLv3 (kostenlos, Quelltext muss mitgegeben werden, bei einem
öffentlichen Repository ohnehin der Fall) oder unter der kommerziellen JUCE-Lizenz
(kostenlos bis 20.000 USD Jahresumsatz).

**Erster Schritt danach:** ein kleiner Versuch mit drei Parametern je Part. Er prüft,
ob die Parameter-IDs zwischen zwei Builds gleich bleiben, ob Studio Pro sie über
`vstp<ParamID>` erreicht und ob ein gespeicherter Song ohne Summit wieder öffnet.
