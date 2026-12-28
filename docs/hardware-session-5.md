# Hardware session 5: the Zenith session on the physical port

**MEASURED 2026-12-28** with the owner's approval. Summit OS 126.778 (official firmware),
Multi mode, USB port `Summit` through WinMM. Channels: Global 1, Part A 2, Part B 3.
Tools: `zenith_session` (a `SummitSession` on the port) and `zenith_probe` for the Multi
readback. Zenith revision `8da4239` plus the uncommitted `zenith_session`. Not recorded:
Windows build and driver version. Nothing stored on the Summit was written.

## Part 1: listening

30 s, input only, nothing transmitted. The owner was asked to turn resonance and cutoff
for Part A, then for Part B.

| Time (s) | The session reported | Device edits |
| --- | --- | --- |
| 2.3 to 5.6 | Part A, Filter Resonance | 242 |
| 6.4 to 8.5 | Part A, Filter Frequency | 195 |
| 10.6 to 12.5 | Part B, Filter Resonance | 194 |
| 13.1 to 15.2 | Part B, Filter Frequency | 227 |

1,280 messages were received and all are accounted for: 436 single controllers and 422
pairs make 858 device edits. No problem event, nothing dropped. The order matches what
the owner was asked to do; the owner did not report the order separately.

## Part 2: sending through the session

The Multi edit buffer was read before, after the edits and after the restore.

| Session step | Sent on | Read back |
| --- | --- | --- |
| start | | A: resonance 0, cutoff 0. B: resonance 0, cutoff 0 |
| resonance 90 (selected part A) | channel 2 | |
| cutoff 161 (selected part A) | channel 2 | |
| select part B, resonance 100 | channel 3 | |
| cutoff 200 | channel 3 | |
| resonance 91, part A named while B is selected | channel 2 | A: 91, 161. B: 100, 200 |
| the four start values, each part named | channels 2 and 3 | A: 0, 0. B: 0, 0 |

**The values the session holds are the values the Summit holds**, for both parts, with
the part chosen by selection and by name. After the restore the Multi frame is
byte-identical to the first read. 5 edits were 7 messages and 4 edits were 6, with no
send failure.

**No echo.** The Summit returned nothing, so every edit ended as `echo-expired` after
the 250 ms window and none is marked echo confirmed. On this route, confirmation of an
edit has to come from a readback, not from an echo (assumption A4).

A first restore attempt sent nothing: a stray character in the typed command made
`zenith_session` refuse the whole command line before it opened a port. The restore
above is the second attempt.

## Not measured

- Single mode through the session, and LFO 1 Phase through the session.
- A panel move and a session edit at the same moment.
- The Global channel in Multi mode. Stored slots.
- A saved VST3 state: there is no plug-in yet.
