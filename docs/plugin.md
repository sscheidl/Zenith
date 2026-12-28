# The plug-in and the Summit

2026-12-28 · state of the branch `claude/milestone-2-plugin-session`. **NOT MEASURED on
a Summit**: everything below was tested with the fake transport or without a connection.

The plug-in (still named `Zenith Spike`, no real panel yet) publishes nine host
parameters and can carry them to the Summit and back. The logic sits in
`zenith_app` (`HostBridge`) without JUCE; `plugin/ZenithPlugin.cpp` adds the JUCE
parameters, the saved state, the MIDI port and a small header with the connection
controls above JUCE's generic parameter list.

## Rules

| Rule | Why |
| --- | --- |
| A new or reloaded instance is never connected. The user chooses port, Single or Multi and the three channels, then clicks Connect. | Loading a song must not touch the Summit. Mode and channels cannot be read from the device yet, so they are chosen in view. |
| Loading a saved state or preset into a connected instance disconnects it. | The loaded port, mode and channels would otherwise differ from the connection in use. |
| Every Connect starts with an empty session: no values, half-received sequences or expected echoes from an earlier connection. | Half of a two-message value from before must not be completed by the new connection. |
| Connecting sends nothing. Only a later change of a parameter is sent. | The song's values would otherwise overwrite the patch on the Summit. |
| Values loaded from a saved song are never sent. | The same. |
| A parameter of a slot the mode does not address is not sent, now or later: Single parameters in Multi mode, Part parameters in Single mode. | The Summit has no such slot at that moment. |
| Between two timer ticks (30 per second) only the latest value of a parameter is sent. | Host automation can change a value far more often than MIDI should carry. |
| A value that came from the Summit and is handed back by the host is not sent again. | No feedback loop. |
| Where a host edit and a panel move cross, the session decides and the host is told its value. | One source of truth. |
| No MIDI on the audio thread. A parameter change stores a number; a timer on the message thread sends and receives. | Architecture rule. |

The saved state holds the parameter values and the connection settings (port name,
mode, channels), not the connected state. The channel fields start at 1, 2 and 3; that is
a starting value to check against the Summit, not a detection.

## Checked

- `HostBridgeTests`, fake transport: each rule above except the last, the bytes per
  slot and mode, a failed send, and crossing edits. Each of five deliberate faults in the
  bridge made the test fail.
- The plug-in builds in Debug and Release. Its nine ParamIDs are unchanged and identical
  in both builds (`vstparam`). The standalone Debug build started, showed its window and
  stayed responsive for seven seconds, unconnected.

## Not checked

- Any connection to a Summit from the plug-in, in either direction.
- The plug-in in Studio Pro since the bridge was added: the editor header, Connect and
  Disconnect, and a song reopened with saved connection settings.
- Whether the JUCE parameter notifications arrive as assumed during a state load; the
  code marks loaded values before and after the load for that reason.
- Port loss while connected, and two instances on the same port.
- Disconnecting on a state load: it is plug-in code without an automated test. The
  session reset it relies on at the next Connect is tested in `SessionTests`.
