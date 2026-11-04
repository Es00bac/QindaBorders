<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# QindaBorders

Share one keyboard and mouse between two QindaQt machines, like Mouse Without
Borders: push the pointer off the edge of this screen and it appears on the
other machine, and your keyboard follows it. Push it back to return.

- Runs as a user service, `qindabordersd`, on both machines.
- Uses the desktop's own input-capture portal (the screen-edge "barrier"), so
  nothing runs as root and nothing reads `/dev/input` directly.
- Replays the other machine's input through `/dev/uinput` (the `input` group).
- Talks over Tailscale, and only to a machine that proves it holds the same
  secret.
- Controlled from the **Borders** applet in the QindaQt top bar, or over
  D-Bus (`org.qindaqt.Borders1`, see [docs/borders1.md](docs/borders1.md)).

## Set up (once per pair)

On both machines (example: `qinda` with the laptop `qinda-top` to its left):

```
# on qinda-top
qindabordersd --peer qinda desktop.tail0000.ts.net --side right --enable
qindabordersd --new-secret          # prints a --set-secret line for the other machine

# on qinda
qindabordersd --peer qinda-top qinda-top.tail0000.ts.net --side left --enable
qindabordersd --set-secret <the 64 hex characters printed above>

# on both
systemctl --user enable --now qindabordersd
```

The first time sharing starts in each login (and after every screen lock),
the desktop asks whether QindaBorders may use the keyboard and mouse. Say
**Allow** on both machines.

`qindabordersd --show` prints the configuration. Changing which side the
other screen is on from the applet updates both machines.

## Using it

- Move the pointer past the edge facing the other machine: you are now typing
  and pointing there. Move it back past the same edge to return.
- **Switch to …** in the applet jumps across without moving the mouse.
- **Take back control** in the applet, or **Meta+Shift+Escape** on the
  machine whose keyboard is being shared, always brings control home.
- Keys and buttons still held when control leaves are released on the other
  machine, so nothing gets stuck.

## Build

```
cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build
```

Needs Qt 6.8+ (Core, Network, DBus) and libei. Install through Portage:
`gui-apps/qindaborders` in the `qindaqt` overlay.

See [docs/design.md](docs/design.md) for how it works and what it trusts.
