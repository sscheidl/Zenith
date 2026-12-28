# The plug-in and the Summit

2026-12-29 · state of the branch `claude/milestone-2-plugin-session`. **NOT MEASURED on
a Summit**: everything below was tested with the fake transport or without a connection.

The plug-in (still named `Zenith Spike`, no real panel yet) publishes nine host
parameters and can carry them to the Summit and back. The logic sits in
`zenith_app` (`HostBridge`) without JUCE; `plugin/ZenithPlugin.cpp` adds the JUCE
parameters, the saved state, the MIDI port and a small header with the connection
controls above JUCE's generic parameter list.

## Rules

"Bridge" rules are in `HostBridge` and have tests. "Plug-in" rules are in
`plugin/ZenithPlugin.cpp`, which has no automated test.

| Rule | Where | Why |
| --- | --- | --- |
| A new or reloaded instance is never connected. The user chooses port, Single or Multi and the three channels, then clicks Connect. | Plug-in | Loading a song must not touch the Summit. Mode and channels cannot be read from the device yet, so they are chosen in view. |
| Loading a saved state or preset into a connected instance disconnects it, and an open editor then shows the loaded settings. | Plug-in | The loaded port, mode and channels would otherwise differ from the connection in use. |
| Every Connect starts with an empty session: no values, half-received sequences, expected echoes or queued events from an earlier connection. | Plug-in; the reset itself in `SessionTests` | Half of a two-message value from before must not be completed by the new connection. |
| Connecting sends nothing. Only a later change of a parameter is sent. | Plug-in and bridge | The song's values would otherwise overwrite the patch on the Summit. |
| A change recorded while the bridge was off is never sent, also when it is switched on before the next timer tick. | Bridge | The same. |
| Values loaded from a saved song are never sent. | Bridge | The same. |
| Switching the bridge off stops a tick that is running: at most the message already being sent still goes out. | Bridge | A state can be loaded on another thread while the timer is sending. |
| A parameter of a slot the mode does not address is not sent, now or later: Single parameters in Multi mode, Part parameters in Single mode. A change still waiting when the mode changes is dropped. | Bridge | The Summit has no such slot at that moment. |
| Between two timer ticks (30 per second) only the latest value of a parameter is sent. | Bridge | Host automation can change a value far more often than MIDI should carry. |
| A value that came from the Summit and is handed back by the host is not sent again, also when it comes back late, after a newer one, within 15 ticks (half a second). The host is then told the current value again. | Bridge | No feedback loop, and no old value written back to the Summit. |
| Where a host edit and a panel move cross, the session decides and the host is told its value. If the session lost queued events, every addressed parameter is compared. | Bridge | One source of truth. |
| A failed open, a lost port or a failed close ends the connection and shows in the status line; Connect works again afterwards. | Plug-in | The transport otherwise stays in a failed state. |
| The connection settings are kept behind a mutex, outside JUCE's state tree, and the plug-in never touches that tree directly. | Plug-in | A host may load a state on any thread. |
| No MIDI on the audio thread. A parameter change stores a number; a timer on the message thread sends and receives. | Plug-in | Architecture rule. |

The saved state holds the parameter values and the connection settings (port name,
mode, channels), not the connected state. The channel fields start at 1, 2 and 3; that is
a starting value to check against the Summit, not a detection.

## Known limits

- **A host edit to a value the host was just told.** If the Summit reported 30 and then
  70 and the user sets exactly 30 in the host within half a second, before any other
  edit of that parameter, the bridge takes it for late feedback and puts the host back
  to 70. Any real edit of the parameter ends this window for it.
- **Automation is an edit.** A value the host applies by itself after Connect, such as
  automation or a host that re-applies song values later, cannot be told from a user
  edit and is sent.
- **A failed send with no known device value** leaves the host showing the value that
  was not sent; the failure is counted in the status line.
- **Races that remain, by reading:** a message whose send had begun when a state load
  switched the bridge off still goes out (a user edit from before the load, never a
  loaded value). A device value applied to the host in the same instant as a load can
  overwrite one loaded parameter value in the host; nothing is sent.
- JUCE holds its own listener lock while it calls the parameter callback, so the path
  from the audio thread is not lock-free end to end.

## Checked

- `HostBridgeTests`, fake transport, covers the bridge rules above: bytes per slot and
  mode including the LFO phase NRPN, latest value only, values from saved state, a change
  from before enabling, a change waiting across a mode change, the bridge switched off
  during a send, feedback at once and late, the end of the feedback window, a failed
  send with a known and with an unknown device value, half of a controller pair failing,
  crossing edits, and a queue overflow.
- Deliberate faults, each of which made a test fail: 2026-12-28 five in the first
  version; 2026-12-29 seven more (epoch check, mode check, late feedback, the check
  before each send, resynchronizing, ending the window on an edit, clearing the queues
  on reset).
- The plug-in builds in Debug and Release. Its nine ParamIDs are unchanged and identical
  in both builds (`vstparam`). The standalone Debug build started, showed its window and
  stayed responsive, unconnected.

## Not checked

- Any connection to a Summit from the plug-in, in either direction.
- The plug-in in Studio Pro since the bridge was added: the editor header, Connect and
  Disconnect, and a song reopened with saved connection settings.
- Every plug-in rule above: disconnecting on a state load, the editor following a loaded
  state, recovery after a failed open or a lost port. They were built and read, not run.
- The thread interleavings themselves. The tests reproduce them on one thread through
  the fake transport's hook; no test runs two threads against the bridge.
- In which order Studio Pro delivers parameter notifications, and whether the Summit's
  driver lets two instances open the same port.
