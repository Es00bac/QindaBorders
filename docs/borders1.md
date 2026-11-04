<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Borders1 protocol 1

AGENT-CONTRACT: D-Bus `org.qindaqt.Borders1`. Owned by `qindabordersd` (this
repository); consumed by the QindaQt panel applet `qindaqt.applets.borders`
in the desktop repository (container-wm), which mirrors this table in
`docs/wiki/reference/borders1-v1.md`. A change here lands in this repository
first, together with `tests/tst_borders_bus`, then in the desktop mirror.

Session bus, name `org.qindaqt.Borders1`, object `/org/qindaqt/Borders1`,
interface `org.qindaqt.Borders1`. Structured values travel as JSON text, so no
client needs custom D-Bus types. The service is absent when the user service
`qindabordersd.service` is not running.

| Member | Kind | Meaning |
| --- | --- | --- |
| `Version` | property, `s` | program version |
| `Enabled` | property, `b` | sharing is switched on (persists across restarts) |
| `State` | property, `s` | see the state table below |
| `LocalName` | property, `s` | this machine's name as the peer sees it |
| `Peer` | property, `s` (JSON) | `{name, address, side, connected, latencyMs}`; `side` is where the peer's screen sits next to this one: `left` `right` `top` `bottom`; `latencyMs` is `-1` while unknown |
| `LastError` | property, `s` | plain-English reason for `error`, otherwise `""` |
| `SetEnabled(b)` | method | switch sharing on or off |
| `SetPeerSide(s)` | method | move the peer's screen to `left`/`right`/`top`/`bottom`; anything else is rejected with `org.freedesktop.DBus.Error.InvalidArgs` |
| `SendToPeer()` | method | hand this keyboard and mouse to the peer now (as if the cursor had crossed the edge); fails with `org.qindaqt.Borders1.Error.NotReady` unless `State == "ready"` |
| `TakeBack()` | method | return control to whichever machine physically owns the keyboard and mouse; harmless in any state |
| `Changed()` | signal | any property may have changed; refetch with `GetAll` |

Properties also emit the standard `org.freedesktop.DBus.Properties.PropertiesChanged`.

## States

| `State` | When | Suggested panel text |
| --- | --- | --- |
| `off` | sharing switched off | "Sharing is off" |
| `starting` | opening the input-capture session | "Starting…" |
| `consent` | the desktop is asking the user to allow input capture | "Waiting for your permission" |
| `searching` | on, but the peer is not reachable | "Looking for *peer*…" |
| `ready` | peer connected, screen edge armed | "Move past the *side* edge to reach *peer*" |
| `sending` | this keyboard and mouse are driving the peer | "Controlling *peer*" |
| `receiving` | the peer's keyboard and mouse are driving this machine | "*peer* is in control" |
| `error` | something needs the user; see `LastError` | the `LastError` text |

A client treats an unknown `State` string as `error` with the text
"QindaBorders reported something this panel does not understand."
