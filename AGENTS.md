<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# QindaBorders — Agent Instructions

Keyboard and mouse sharing between two QindaQt machines (C++20, Qt 6, libei).
Read `README.md`, `docs/design.md` and `docs/borders1.md` first.

## Rules

1. **The link is a trust boundary.** Anything that reaches the injector came
   through an authenticated PeerLink. Never accept frames before the
   handshake, never widen what the listener binds to by default, and never
   log key codes.
2. **Borders1 is a public contract.** `docs/borders1.md` is mirrored by the
   QindaQt desktop (container-wm `docs/wiki/reference/borders1-v1.md`, panel
   applet `qindaqt.applets.borders`). Change it here first, then there.
3. **Geometry and protocol stay pure.** `src/core` has no D-Bus, sockets or
   devices, and every mapping rule has a test in `tests/`.
4. **Portal and compositor facts are cited.** Behaviour that depends on
   qindaqt-kwin or the QindaQt portal backend carries an `AGENT-CONTRACT:` or
   `AGENT-NOTE:` naming the source file.
5. Files stay under 500 non-blank lines and every file has an SPDX header.
   Use `AGENT-NOTE:` / `AGENT-GUARD:` / `AGENT-CONTRACT:` markers.
6. Plain English in every user-facing string (`LastError`, CLI output).

## Verify

```
cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build
```

A live check needs both machines: run `qindabordersd` on each, allow the
consent dialog on both, and cross in both directions.
