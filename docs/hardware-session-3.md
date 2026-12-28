# Hardware session 3: reading the edit buffer, and CC 61 on input

**MEASURED 2026-12-28** with the owner's approval. Summit OS 126.778 (official firmware),
USB port `Summit` through WinMM, Single edit buffer, channel 1. Tool: `zenith_probe`
with the new step `read=single`. Zenith revision `ff1452f` plus that uncommitted change.
Not recorded: Windows build and driver version. Nothing stored on the Summit was written.

## Reading the Single edit buffer

Request, 15 fixed bytes: `F0 00 20 29 01 11 01 33 40 00 00 00 00 00 F7`. The Summit
answered every one of 12 requests with one 527-byte frame, type 00 at byte 8. In the
first run the reply was complete about 6 ms after the request. Two reads without a
change in between were identical.

## CC 61 on input

Filter Frequency sits at bytes 0x91 (upper seven bits) and 0x92 (lowest bit as 0 or 64),
counted from F0. Each row was sent, then read back after 150 ms.

| Sent | Read back | Shows |
| --- | --- | --- |
| CC 29 = 50, CC 61 = 0 | 100 | |
| CC 29 = 50, CC 61 = 64 | 101 | CC 61 is used |
| CC 61 = 0 alone | 100 | it acts on its own |
| CC 61 = 64 alone | 101 | |
| CC 29 = 60 alone | 121 | CC 29 leaves the lowest bit as it was |
| CC 61 = 64, then CC 29 = 70 | 141 | the reverse order keeps the bit |
| CC 61 = 0, then CC 29 = 70 | 140 | |
| CC 29 = 127, CC 61 = 64 | 255 | full range |
| CC 29 = 74, CC 61 = 64 | 149 | starting value restored |

**The Summit applies each controller of the pair on its own, as it arrives, and in
either order. All 256 steps can be reached.** Only bytes 0x91 and 0x92 changed in any
read, and the last frame is byte-identical to the first. No echo.

Consequence for Zenith: always send both controllers. A lone CC 29 leaves the old lowest
bit in place and can end one step off.

## Not measured

- Stored slots. The Multi edit buffer and Multi mode followed in
  [session 4](hardware-session-4.md).
- The other CC pairs.
- Whether a front-panel move during a read affects the reply.
