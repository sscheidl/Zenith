# Hardware session 1: listening to the panel

**MEASURED 2026-12-28** with the owner's approval. Receive only: `zenith_listen` opened the
WinMM input `Summit` (USB) and no output; its end line reports 0 transmitted, 0 dropped.
Zenith revision `7a4b970` plus the uncommitted `zenith_listen`. Engine 0.5.0 at `d96d252`.

Summit OS 126.778, as read by the owner later that day; official firmware, no community build. Not recorded: Windows build and
driver version.

The raw log stays outside the repository. SHA-256 of the 480 s capture:
`d598b45a16d650ee61dc14a8cab7939957118b504157f46a05064bd288aea5a7` (3,965 messages).

## Setup reported by the owner

Channels on the panel: Global 1, Part A 2, Part B 3. The owner moved the controls by
hand; the steps below are matched to the log by their pauses, not by markers.

## Results

| Observation | Evidence in the log | Consequence |
| --- | --- | --- |
| **Idle.** Nothing is sent: no timing clock, no active sensing. | 8 s probe, 0 messages; 234 s of silence before the first move | Silence does not mean a lost connection. |
| **Resonance, Single.** CC 79 on channel 1, one message per step, 0–127. | 254 messages, 128 distinct values | Matches the mapping. |
| **Filter Frequency, Single.** CC 29 first, then CC 61, on channel 1. CC 61 is only 0 or 64. Value = CC 29 × 2 + (CC 61 >> 6), all 256 values seen. The two messages are at most 0.63 ms apart. A slow sweep moves in steps of 1. | 531 pairs, order (29, 61) in every one | Closes assumption A1 for panel output. The first controller alone is never sent. |
| **LFO 1 Rate, Single.** CC 30 first, then CC 62, same split, 0–255. | 538 pairs in three moves | Second CC pair with the same behaviour. Not yet a Zenith parameter. |
| **Patch change.** CC 32 (bank, values 1–3 seen) followed by Program Change, on channel 1. CC 123 value 0 appears six times among them. | 78 CC 32 and 78 Program Change | The panel announces patch changes. Bank numbering and the meaning of CC 123 here are not established. |
| **One NRPN.** CC 99 = 62, CC 98 = 0, CC 6 = 1, on channel 1, no CC 38. It falls between the patch changes and the first Multi message. | One occurrence at 346.7 s | The NRPN form of assumption A2 is seen once. What address 62:0 means is open; a Single/Multi switch is a guess from its position. |
| **Multi, Part A.** Resonance is CC 79 on channel 2. | 211 messages, channel 2 only | Part A uses its own channel. |
| **Multi, Part B.** Resonance is CC 79 on channel 3. | 204 messages, channel 3 only | Part B uses its own channel. |
| **Multi, Both.** Each step is sent twice with the same value: channel 2 first, then channel 3, under 1 ms apart. | 219 of 219 steps | An edit with Both arrives as two device edits, one per part. |
| **Multi, Both, Filter Frequency.** Part A's complete pair, then Part B's complete pair. | 128 steps: (ch 2: 29, 61), (ch 3: 29, 61) | Pairs of the two parts are not interleaved by the panel. |
| **Global channel in Multi.** No parameter message on channel 1 after the switch. | Segments from 359 s on contain channels 2 and 3 only | Consistent with the session's rule; a short observation, not a proof. |

One CC 80 with value 127 arrived during the first Resonance move. CC 80 is not mapped in
Zenith.

## Second capture: LFO 1 Phase

**MEASURED 2026-12-28**, same tool and conditions, 240 s, 870 messages, 0 dropped,
0 transmitted. SHA-256 `fb8c231b120842446f78377104fad8141dc572671eb920d3795d0fbd3ed95a3b`.

The Summit was in Multi mode with Both selected, not in Single as planned: every edit
arrived on channels 2 and 3.

| Observation | Evidence in the log | Consequence |
| --- | --- | --- |
| **NRPN form.** CC 99 = 0, CC 98 = 70, CC 6 = value. The address is repeated for every step. No CC 38, no NRPN reset. | 145 edits per channel, 870 messages, nothing else in the log | Closes assumption A2 for panel output. |
| **Value mapping.** The owner read Free, 0°, 357°, Free on the display. The log holds 1 at the step to 0°, then rising values up to 120, and 0 at the end. | Lowest value 0, highest 120; two values between 2 and 120 were skipped in the upward sweep | Raw 0 is Free, 1 is 0°, 120 is 357°: assumption A3 holds at these points. |
| **Both.** Each step is the complete NRPN for Part A, then the complete NRPN for Part B, with the same value. | 145 of 145 steps | Same order as for controllers. |

No Single/Multi switch was captured, so NRPN 62:0 from the first capture stays open.

## Not measured in these captures

- LFO 1 Phase in Single mode.
- Anything sent to the Summit: accepted pair order, echo behaviour (A4), dump requests.
- The DIN route and the route through the 16Rig.
