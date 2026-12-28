# Hardware session 4: Multi edit buffer, and Parts A and B

**MEASURED 2026-12-28** with the owner's approval. Summit OS 126.778 (official firmware),
switched to Multi by hand, USB port `Summit` through WinMM. Channels as set by the owner:
Global 1, Part A 2, Part B 3. Tool: `zenith_probe` with the new step `read=multi`. Zenith
revision `264db3d` plus that uncommitted change. Not recorded: Windows build and driver
version. Nothing stored on the Summit was written.

## Reading the Multi edit buffer

Request, 15 fixed bytes: `F0 00 20 29 01 11 01 33 42 00 00 00 00 00 F7`. The Summit
answered all 9 requests (two runs) with one 1,039-byte frame, type 02 at byte 8. In the
first run the replies were complete about 9 ms after the request. Two reads without a
change in between were identical.

One `read=single` in Multi mode returned a 527-byte type 00 frame with another patch name
than the Multi. So command 40 does not return the Multi. Which Single it returns was not
checked.

## Parts A and B

Each row was sent on the Part's own channel, then the Multi was read back after 150 ms.
Cutoff is 0 to 255 and was sent as CC 29 then CC 61. Offsets count from F0.

| Sent | A resonance | A cutoff | B resonance | B cutoff | Bytes changed |
| --- | --- | --- | --- | --- | --- |
| nothing (start) | 53 | 111 | 27 | 88 | |
| channel 2, resonance 90 | **90** | 111 | 27 | 88 | 0x90 |
| channel 2, cutoff 160 | 90 | **160** | 27 | 88 | 0x91, 0x92 |
| channel 3, resonance 100 | 90 | 160 | **100** | 88 | 0x290 |
| channel 3, cutoff 201 | 90 | 160 | 100 | **201** | 0x291, 0x292 |
| channel 2, start values | **53** | **111** | 100 | 201 | 0x90 to 0x92 |
| channel 3, start values | 53 | 111 | **27** | **88** | 0x290 to 0x292 |

**An edit on a Part channel changes that Part only.** Part B's bytes sit 0x200 after
Part A's. No other byte changed in any read, and the last frame is byte-identical to the
first. No echo: the run received 7 messages, all of them the requested replies.

## Not measured

- Edits on the Global channel in Multi mode, and both Parts on one channel.
- LFO 1 Phase (NRPN) per Part, and the other CC pairs.
- Stored slots.
- Multi split and dual settings: only the one Multi that was loaded was tested.
