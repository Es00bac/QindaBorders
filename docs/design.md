<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# QindaBorders design

## Pieces

| Module | Path | Responsibility |
| --- | --- | --- |
| Geometry | `src/core/geometry.*` | Monitor layouts, barrier lines, edge fractions, entry points, the sender's `RemoteCursor`. Pure. |
| Protocol | `src/core/protocol.*` | Frame codec, payload codecs, HMAC handshake proof. Pure. |
| Config | `src/core/config.*` | `~/.config/qindaborders/qindaborders.conf` + `secret` (0600). |
| DeviceCaps | `src/core/devicecaps.*` | What the three uinput devices advertise, and which one carries each mouse button. Pure; checked against the kernel's joydev rule. |
| PeerLink | `src/service/peerlink.*` | One authenticated TCP link to the peer; dial/listen, ping, latency. |
| PortalCapture | `src/service/portalcapture.*` | `org.freedesktop.portal.InputCapture` session, barriers, activation, release. |
| EiReceiver | `src/service/eireceiver.*` | libei receiver on the portal's EIS fd. |
| Injector | `src/service/injector.*` | Creates the uinput keyboard, absolute pointer and relative nudge mouse from the `DeviceCaps` tables and replays input through them. |
| Outputs | `src/service/outputs.*` | This machine's monitors from `org.qindaqt.Compositor1.Outputs`. |
| Controller | `src/service/controller.*` | The state machine; maps everything to Borders1 state. |
| BordersBus | `src/service/bordersbus.*` | `org.qindaqt.Borders1` ([contract](borders1.md)). |

## Crossing over

1. The capture session puts a pointer barrier on every whole outer screen
   edge facing the peer (`Layout::edgeBarriers`, matching the portal's rule).
2. When the user pushes against the barrier, the compositor activates the
   capture: local windows stop getting input and `Activated` reports the
   cursor position.
3. The sender converts it to a fraction along its edge, places a
   `RemoteCursor` at the same fraction just inside the peer's opposite edge
   (`Layout::entryPoint`), and sends `Enter`.
4. Each EIS motion delta (already accelerated by the sender's compositor)
   moves the `RemoteCursor`, clamped to the peer's monitors, and is sent as an
   absolute `Motion`. The peer moves its absolute uinput pointer there.
   Because only absolute positions cross, the peer never accelerates the
   motion twice, and the sender knows exactly where the cursor is.
5. When a motion overshoots one of the peer's barrier-carrying edges on the
   return side, the sender sends `Leave` and calls `Release` with the matching
   point on its own edge. The peer releases any keys and buttons still held.

Absolute uinput motion carries no relative delta, and the compositor's
barrier check needs one (qindaqt-kwin `eisinputcapturemanager.cpp`
BarrierSpy), so a cursor being driven remotely can never trip the receiving
machine's own barrier.

`SendToPeer` cannot ask the portal to activate. Instead it warps the local
cursor next to the edge and pushes it across with the relative nudge
device, which looks to the compositor exactly like the user doing it.

## Virtual input devices

The receiving machine replays input through three `/dev/uinput` devices.
Their capabilities are the tables in `src/core/devicecaps.cpp`:

| Device | Advertises | Why |
| --- | --- | --- |
| `QindaBorders keyboard` | `KEY_*` only, no `BTN_*` block | Typing. |
| `QindaBorders pointer` | `ABS_X`/`ABS_Y`, `BTN_LEFT`/`RIGHT`/`MIDDLE`, the four wheel axes, `MSC_SCAN` | Exact placement: udev tags it `ID_INPUT_MOUSE` with absolute axes (like a VM tablet) and libinput emits `POINTER_MOTION_ABSOLUTE`. |
| `QindaBorders nudge` | `REL_X`/`REL_Y`, `BTN_LEFT`, `BTN_SIDE`..`BTN_TASK` | Pushing the cursor over a barrier, and the side, extra, back, forward and task buttons. |

None of them may get a `/dev/input/js*` node, because older games that read
`js*` pick it instead of the real controller. The kernel's joydev driver
(`drivers/input/joydev.c`, same rule in Linux 6.18 and 7.3) gives one to any
device that could be a joystick (an `ABS_X` axis, or a joystick or gamepad
button), except touch screens, tablets and an "absolute mouse":

1. event types exactly `EV_ABS`, `EV_KEY` and `EV_SYN`, plus either nothing,
   or `EV_MSC`, or `EV_MSC` and `EV_REL` (so `EV_REL` without `EV_MSC` does
   not qualify);
2. absolute axes exactly `ABS_X` and `ABS_Y`;
3. keys exactly `BTN_LEFT`, `BTN_RIGHT` and `BTN_MIDDLE`.

So the pointer carries `MSC_SCAN` (its only job is to put `EV_MSC` next to
the wheels' `EV_REL`), and the other mouse buttons go out of the nudge
device, which is purely relative and never gets a `js*` node. 0.1.0 had
`BTN_LEFT`..`BTN_TASK` and no `EV_MSC` on the pointer, so joydev created
`js2` for it. `tests/tst_devicecaps.cpp` holds a copy of the joydev rule and
checks every table against it; `tests/tst_injector_live.cpp` (opt-in,
`QINDABORDERS_LIVE_UINPUT=1 ctest -L live`) creates the real devices with a
different name and asks the running kernel.

## Wire protocol

TCP, port 24861 by default. Each frame is `u32 length (big endian) | u8 type |
payload`, at most 64 KiB, with payloads in `QDataStream` (Qt 6.0, big
endian). Unknown types or oversized frames drop the connection. Types are
listed in `src/core/protocol.h`.

Handshake: each side sends `Hello{version, name, 32-byte nonce}`, then
`Auth{HMAC-SHA256(secret, "qindaborders/1/" + role + Hello(dialer) +
Hello(listener))}`, where role is the sender's own role (`dialer` or
`listener`). Nothing else is accepted before both proofs verify. Exactly one
side dials, the one whose name sorts lower, so there is never a pair of
racing connections.

## Security

- The peer can type on this machine, so the link is the trust boundary.
- Only a holder of the 32-byte shared secret gets past the handshake. The
  role and both nonces are bound into the proof, so it can't be replayed or
  reflected.
- The listener binds only to this machine's Tailscale address unless
  `listenAddress` says otherwise. Keystrokes are therefore encrypted by
  WireGuard between the two machines. Pointing `peer/address` at a LAN
  address sends input over the LAN unencrypted. Don't do that.
- While one link is open, extra connections are refused, so a stranger can't
  knock the real peer off. A rebooted peer gets back in once the stale link
  times out (7 s of silence).
- Consent: the desktop asks the user before each capture session. QindaQt
  never remembers that answer and ends the session on screen lock, so the
  question comes again after unlocking.

## Known limits (0.1)

- One peer. No clipboard sharing yet. The portal's Clipboard interface is the
  route for that.
- Keys are sent as evdev codes, so the receiving machine's keyboard layout
  applies.
- Apps that lock the pointer on the receiving machine (games) get absolute
  motion only.
