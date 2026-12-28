# Hardware session 2: sending to the Summit

**MEASURED 2026-12-28** with the owner's approval, step by step on the owner's cue.
Summit OS 126.778 (read by the owner; official firmware, no community build), USB port `Summit` through WinMM, Fender Studio
Pro running at the same time. Tool: `zenith_probe`, which accepts control changes and
notes only. Zenith revision `1d2dc9c` plus the uncommitted tool. Nothing stored on the
Summit was written; controller edits reach the edit buffer only.

The raw logs stay outside the repository.

| Run | Sent | Result | Log SHA-256 |
| --- | --- | --- | --- |
| Open check | Nothing | Input and output opened together while Studio Pro was running. | not recorded |
| Note sequence | Seven notes on channel 1, 14 messages | The owner heard the sequence. Nothing came back. | `c59bb3ba3a0f538fd9b679cdfaf2be6df3e39fdbd8447d674f61ac868db27d9d` |
| Step 1, Resonance | Held note C3, then CC 79 = 0, 127, 64 on channel 1, 6 s apart | The owner heard the resonance change. The display did not show the received values. | `f190901c3e9c3cbc9eeae6beafef6dae4c8ca4c86788d04a4226ea1fd5a2307d` |
| Step 2, Filter Frequency in panel order | Held note C3, then CC 29 followed by CC 61 for the values 255, 0 and 101 on channel 1, 6 s apart | The owner heard the changes arrive. The display showed nothing. | `c401146a2d40169f5536c8787fadd4fe89e750c393cf1bc2dea26525ac10514f` |
| Step 3, Filter Frequency in the Noventa editor's order | Held note C3, then 0 as CC 29, CC 61; 200 as CC 61, CC 29; 0 as CC 61, CC 29, on channel 1, 6 s apart | The owner heard the same behaviour as in step 2. No display. | `121987ac489e3f88196caad2205485ffd9b0fd23b9a18284fc75bab8aa876f06` |
| Step 4, the two controllers alone | Held note C3, then six moments 6 s apart on channel 1: pair 0; CC 29 = 100 alone; CC 61 = 0 alone; pair 0; CC 61 = 64 alone; CC 29 = 127 alone | The owner reported that it works as before. Which of the six moments changed the sound was not reported. No display. | `b6c72df12fe2740baf4d84125da4425129e79fc8977bf414af45adbc9309b70a` |
| Step 4 repeated | The same six moments, 12 s apart | The owner reported "closed / open / closed" while the run was still sending. No display. Nothing received. | `0adf43df2aac89c26d3c39fa496a866f3f8cca0735aed7c817ae2fd79585d2df` |
| Step 4 with an audio recording | The same six moments, 4 s apart, 5 s lead, while the owner recorded the Summit in Studio Pro | Read from the owner's screenshot of the recorded waveform, see below. Nothing received. | `c69623b419e96fd63ed118e26b4419c5de771991af42436b9121e841e4474d78` |

## Observations

- **No echo.** The Summit returned no CC 79 after any of the three values. The 17
  messages received during step 1 are note on/off from keys played on the Summit.
  For assumption A4 this is one route in Single mode; the later steps show no echo for the pair or the NRPN either.
- **Shared port.** WinMM opened the Summit port while Studio Pro had the device
  configured. No clock or other traffic from Studio Pro appeared in the logs.

- **No display feedback.** Values received by MIDI change the sound without appearing
  on the Summit's display; the display reacts only when a panel control is turned. The
  owner observed this in all four send steps, for CC 79 and the Filter Frequency pair
  in Single mode. The owner's listening is therefore the only evidence that a value
  arrived, and exact received values are not verified.

- **Step 2.** No echo followed the values 255 and 0. About 0.2 s after the third value
  the log shows a Filter Frequency sweep from the Summit (up to about 163, back to 0, up
  to about 55) with keys being played. It looks like the panel control and not like an
  echo; the owner has not confirmed moving it. The owner did not say how each of the
  three values sounded, so "arrived" covers the step as a whole.

- **Step 3.** The Summit acts on Filter Frequency with CC 61 sent before CC 29 as well.
  By ear this shows that the upper seven bits arrive in either order. Whether the lowest
  bit is taken from a CC 61 that comes first is not audible and stays unverified. No
  echo; the 75 received messages are notes from the Summit's keys.

- **Step 4.** By ear the owner heard the filter close, open and close again, without
  times. The third run was recorded and settles the timing. Read from a screenshot of
  the waveform against the ruler, to about 0.3 s, with the tone starting at 9.5:

  | Moment | Sent, seconds after the tone starts | Expected on the ruler | Waveform |
  | --- | --- | --- | --- |
  | Tone starts | 0 | 9.5 | Sound begins at about 9.5 |
  | T1 pair 0 | 3 | 12.5 | Sound fades out, gone by about 14 |
  | T2 CC 29 = 100 alone | 7 | 16.5 | Sound returns at about 16.3 |
  | T3 CC 61 = 0 alone | 11 | 20.5 | No visible change |
  | T4 pair 0 | 15 | 24.5 | Sound fades out, gone by about 25.7 |
  | T5 CC 61 = 64 alone | 19 | 28.5 | Stays silent |
  | T6 CC 29 = 127 alone | 23 | 32.5 | Sound returns at about 32.2 |
  | Tone ends | 27 | 36.5 | Sound fades out, gone by about 38.5 |

  **The Summit acts on CC 29 as soon as it arrives and does not wait for CC 61.** CC 61
  alone caused no visible change; it carries one step of 255, so this says nothing about
  whether it was applied. The ruler is in seconds, as the owner confirmed, and all five audible
  events fit it; the audio file itself was not analysed. A sound before 4 on the ruler
  precedes the run. No echo in any of the three runs.

## Step 5: LFO 1 Phase by NRPN

Sent on channel 1 as CC 99 = 0, CC 98 = 70, CC 6 = value, no CC 38. Three notes C3
(3 s on, 1.5 s off) followed each value. 36 messages transmitted, 0 received, 0 send
failures, so no echo.

| Block | Value | Sent at (s since open) | Notes on at (s) |
| --- | --- | --- | --- |
| A | 0 (Free) | 5.0 | 5.5, 10.0, 14.5 |
| B | 1 (0 deg) | 19.0 | 19.5, 24.0, 28.6 |
| C | 61 (180 deg, by the 3-degree steps) | 33.1 | 33.6, 38.1, 42.6 |
| D | 0 (Free) | 47.1 | 47.6, 52.1, 56.6 |

**The Summit accepts the NRPN and acts on it: MEASURED 2026-12-28** from the owner's
recording (57.0 s, 48 kHz, 24-bit stereo, SHA-256 `0544dc4b...8834ff`, kept by the owner).
Method: level over time in one frequency band per note, 0.25 to 2.95 s after the note
starts, straight-line trend removed, notes compared pairwise by correlation.

| Compared notes | 600 Hz to 3 kHz | above 3 kHz |
| --- | --- | --- |
| Within B (value 1) | 0.86 to 0.89 | 0.84 to 0.87 |
| Within C (value 61) | 0.87 to 0.89 | 0.86 to 0.89 |
| B against C | 0.62 to 0.71 | 0.56 to 0.69 |
| Within A (Free) | 0.62 to 0.65 | 0.70 to 0.74 |
| Within D (Free) | 0.70 to 0.76 | 0.67 to 0.77 |

- With a fixed phase the notes repeat; with Free they do not; the two fixed values give
  different courses. This held for four assumed start offsets and for both halves of the
  note. Below 600 Hz the groups do not separate clearly.
- Of 9,240 ways to pick two groups of three notes, at most 4 are as uniform as B and C
  over the full note. Single Free notes can match by chance: A1 resembles C, A3 resembles B.
- **Not shown:** that value 61 is exactly 180 degrees. The sound has other movement, and
  no clean LFO wave could be isolated. The angle rests on the manual's 3-degree steps.
- Tested in Single mode on the Global channel only.
