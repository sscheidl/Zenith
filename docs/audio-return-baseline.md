# Audio-return baseline: Studio One and AudioFuse 16Rig

**Status: prepared, NOT MEASURED.** This procedure sends MIDI notes to the Summit and
records audio. It needs a separate hardware approval from the owner before it is run.
It writes nothing to the synth: no patch, bank, settings or firmware action.

The goal is a baseline in which **Studio One owns the audio**: the Summit plays through
the 16Rig into an Audio or Aux channel. Any integrated return in a later milestone is
compared against these numbers, with the same procedure and the same sheet.

Results go into [audio-return-results.csv](audio-return-results.csv), one row per test
and configuration.

## Two different delays

They are measured in separate tests and never added up or subtracted from each other.

| Quantity | What it contains | Test |
| --- | --- | --- |
| **Analog round-trip latency** | D/A conversion, cable, A/D conversion, driver and buffer delay of the 16Rig. No MIDI, no synth. | A |
| **MIDI-to-audio onset** | MIDI output delay and jitter, the Summit's own response, A/D conversion and input delay. | B |

A Pipeline XT ping or a loopback measures only the first. It says nothing about when a
MIDI note makes the synth speak.

## Before the session

1. Get the owner's approval for this session and note it in the sheet (`approval`).
2. Record the versions: Windows build, Studio One, Arturia driver and AudioFuse Control
   Center, 16Rig firmware, Summit OS version (stock), Zenith revision if it is running.
3. Wiring, written down exactly:
   - Summit Main L/R to two named 16Rig line inputs.
   - One loopback cable from a named spare 16Rig line output to a named spare input.
   - MIDI: USB or DIN, and through which port.
4. In AudioFuse Control Center, turn off direct monitoring of the Summit inputs and of
   the loopback input. In all tests there is **one monitor owner per signal**, and the
   sheet names it (`studio-one`, `16rig-direct` or `none`).
5. Studio One, *Options › Audio Setup*: note device, sample rate, device block size and
   the input and output latency Studio One reports. Note the *Record Offset* value.
6. Summit: select a patch with an immediate attack and no modulation of level, for
   example the Init patch with Amp Envelope attack at 0. Use a Single patch. Selecting
   it on the front panel is enough; nothing is saved.
7. Confirm each physical input pair once with an isolated signal before measuring.

A configuration is one combination of sample rate, block size and route. Start with
48 kHz at 128 and 512 frames. Extend to 44.1 and 96 kHz and to 64 and 256 frames where
the driver supports them. After every rate or block-size change, repeat test A before
test B.

## Test A: analog loopback

1. New song at the configuration's sample rate. No Summit involved.
2. Audio track 1: place one short click (a single-sample impulse or a 1 ms burst) on
   each bar line for 16 bars. Output: the spare line output.
3. Audio track 2: input is the loopback input, monitoring off. Record all 16 bars.
4. For each click, measure the distance in samples from the click on track 1 to the
   first sample of the recorded click on track 2 whose absolute value exceeds −40 dBFS.
   Zoom to sample level or export both tracks and measure in an editor.
5. Enter repetitions, missed clicks, median, 95th percentile, minimum and maximum in
   samples (`test` = `analog-loopback`).
6. Host compensation: Studio One shifts recordings by the reported latency. Write down
   what was applied (`host_compensation`), and the *Record Offset* in samples. A result
   near zero means the host compensated the path; it does not mean the path is free of
   delay. To see the uncompensated loop, also note the reported input plus output
   latency.

## Test B: MIDI-triggered note onset, host-owned return

1. Same song and configuration, after test A.
2. Add the Summit as an *External Instrument* on the MIDI route from step 3 above.
   Instrument track: 32 quantised quarter notes of one pitch at 120 BPM, velocity 100,
   each a sixteenth long, exactly on the grid.
3. Return, first as an **Audio track**: input is the Summit pair, monitoring off.
   Record the 32 notes (`route` = `host-audio-track`).
4. For each note, measure the distance in samples from the note's grid position to the
   first recorded sample that exceeds −40 dBFS.
5. Enter repetitions, missed notes, median, 95th percentile, minimum and maximum
   (`test` = `midi-onset`). Write down the host compensation in effect, as in test A.
6. Repeat with an **Aux channel** as the live return (`route` = `host-aux`): the Aux
   input is the Summit pair, and Studio One is now the monitor owner. To capture what
   the Aux delivers, bounce or record its output to a track and measure as in step 4.
   Note the monitoring latency Studio One reports.
7. Listen for doubled signals. If hardware monitoring and the Aux are both audible, the
   configuration is invalid; fix the monitor owner and repeat.

## What the baseline must show before any integrated return is compared

- For each configuration, test A and test B results with median and tails, from the
  same session.
- The monitor owner and the host compensation for every row.
- Whether results repeat after closing and reopening the song.

Only then is a plugin-owned return measured, with the same clicks, notes, thresholds
and sheet, `route` = `integrated-return`, in both plugin variants and in both open
orders of Studio One and the plugin. Driver coexistence (ASIO together with shared
WASAPI), dropouts, long runs, a second instance and reconnects belong to that later
session and to the validation matrix in the Zenith design.

## Sheet columns

| Column | Meaning |
| --- | --- |
| `run_id`, `date`, `approval` | Row identifier, date of measurement, reference to the owner's approval |
| `configuration` | Short name, e.g. `48k-128` |
| `versions` | Windows, Studio One, Arturia driver and AFCC, 16Rig firmware, Summit OS, Zenith and engine revision where used |
| `route` | `loopback`, `host-audio-track`, `host-aux` or, later, `integrated-return` |
| `wiring` | Physical outputs and inputs used, MIDI route |
| `sample_rate_hz`, `buffer_frames` | As set in Studio One |
| `monitor_owner` | `studio-one`, `16rig-direct` or `none` |
| `test` | `analog-loopback` or `midi-onset` |
| `host_reported_in_ms`, `host_reported_out_ms` | Latency shown by Studio One |
| `host_compensation` | What the host already applied to the recording or the monitored path, and the Record Offset |
| `repetitions`, `missed` | Events sent and events without a detected onset |
| `analog_loopback_*_samples` | Median, p95, min, max for test A; empty for test B |
| `midi_onset_*_samples` | Median, p95, min, max for test B; empty for test A |
| `status` | `NOT MEASURED` or `MEASURED` |
| `notes` | Anything that affects the reading: dropouts, doubled monitoring, patch used |

The sheet ships with the planned rows for the first two configurations, all marked
`NOT MEASURED`.
