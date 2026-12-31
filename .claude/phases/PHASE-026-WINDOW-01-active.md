# Phase 026 (WINDOW-01) — A Mac window on the PC
Status: ACTIVE

DEVPLAN reference: Phase 24. Depends on: Phases 11, 17

## Goal
A window of a Mac app, sent from the menu, opens as a window on the PC and is used from there.

## Tasks
- [ ] Osplay's virtual display, screen capture, H.264 encoder, packetizer, reassembler and Windows decoder copied at one recorded commit, adapted and owned by Osdrop; provenance in `docs/THIRD_PARTY.md`.
- [ ] The Mac's Screen Recording permission: asked for the first time a window is sent, never at the first start.
- [ ] "Send window to" in the Mac menu: the front window moves to a virtual display made for it and returns to its old place and size when it comes back.
- [ ] Protocol: messages that open, resize and close a shared window, and an encrypted video stream with keys of its own. Decoders are fuzzed and fixtures cover them.
- [ ] The PC shows the picture in an ordinary window with the app's name and icon; closing it brings the window back to the Mac.
- [ ] The cursor entering the picture hands the input to the Mac at the matching point of the virtual display, and leaving the picture hands it back to the PC, with the mouse on either computer.
- [ ] The virtual display stays out of the arrangement.
- [ ] The window comes back to the Mac's own screen when the PC disconnects, either computer sleeps or Osdrop quits or crashes.
- [ ] A permission per device for sharing windows, enforced by the receiving `core`.

## Acceptance Criteria
- [ ] VS Code and Chrome are used from the PC for 30 minutes: typing, selecting, scrolling, menus and dialogs, with the mouse on the Mac and with the mouse on the PC.
- [ ] Go/no-go, the user's verdict: coloured code at the user's own font size reads as sharply as on a monitor connected to the Mac.
- [ ] End-to-end latency measured with Osplay's method, wired and on Wi-Fi, and recorded.
- [ ] Pulling the network cable and ending Osdrop on either computer never leaves a window on the invisible display, a key held down or the user without a cursor.

## Decisions Made This Phase
(append as you go; full entries go to DECISIONS.md)
