# Phase 026 (WINDOW-01) — A Mac window on the PC
Status: PENDING (the checks below are left; Phase 027 goes first, user decision 2026-12-31)

DEVPLAN reference: Phase 24. Depends on: Phases 11, 17

## Goal
A window of a Mac app, sent from the menu, opens as a window on the PC and is used from there.

## Tasks
- [ ] Osplay's virtual display, screen capture, H.264 encoder, packetizer, reassembler and Windows decoder copied at one recorded commit, adapted and owned by Osdrop; provenance in `docs/THIRD_PARTY.md`.
- [ ] The Mac's Screen Recording permission: asked for the first time a window is sent, never at the first start.
- [ ] "Send window to" in the Mac menu: the front window moves to a virtual display made for it and returns to its old place and size when it comes back.
- [x] Protocol: messages that open, resize and close a shared window, and an encrypted video stream with keys of its own. Decoders are fuzzed and fixtures cover them.
- [ ] The PC shows the picture in an ordinary window with the app's name and icon; closing it brings the window back to the Mac.
- [ ] The window takes input like any window of the PC: the cursor stays the PC's, a click gives the window the keyboard, and its mouse, scroll and key events go to the Mac, which injects them at the matching point of the virtual display. It works with the mouse on either computer.
- [x] The virtual display stays out of the arrangement.
- [ ] The window comes back to the Mac's own screen when the PC disconnects, either computer sleeps or Osdrop quits or crashes.
- [ ] A permission per device for sharing windows, enforced by the receiving `core`.

## Acceptance Criteria
- [ ] VS Code and Chrome are used from the PC for 30 minutes: typing, selecting, scrolling, menus and dialogs, with the mouse on the Mac and with the mouse on the PC.
- [ ] Go/no-go, the user's verdict: coloured code at the user's own font size reads as sharply as on a monitor connected to the Mac.
- [ ] End-to-end latency measured with Osplay's method, wired and on Wi-Fi, and recorded.
- [ ] Pulling the network cable and ending Osdrop on either computer never leaves a window on the invisible display, a key held down or the user without a cursor.

## Decisions Made This Phase
(append as you go; full entries go to DECISIONS.md)
- 2026-12-31: the wire and the media code are done in `core` (protocol minor 2; DECISIONS.md, "Pictures of
  shared windows"): packetizer, retransmit cache and reassembler from Osplay, video datagrams with keys of
  their own, messages 0x60-0x65. Still to copy: virtual display, capture, encoder, decoder and the pacing of
  large frames. No platform announces Capabilities bit 5 yet, so nothing changes for users.
- 2026-12-31, user decision: a shared window takes input like an ordinary window (DECISIONS.md).
- To measure on the Mac, with the user's go: whether macOS applies injected input to the virtual display
  while this Mac's own input is captured and its cursor frozen.
- 2026-12-31: `core/src/window` shares windows (open, update, frames, loss repair, pacing, every way back), with
  the per-device permission in the group state and the C API. Still in `core`: the window's input messages, after
  the measurement above, and the cursor's shape.
- `osdrop_permissions` gets a `windows` field together with the switches in both apps: the struct is mirrored in
  C# (`NativePermissions`), so both must change at once.
- 2026-12-31, Mac: sending a window is built and unit tested (stage, moving and putting back, picture, menu,
  Screen Recording permission). The menu shows it only for members that announce the windows feature, so not yet.
- 2026-12-31, measured on the M3 Air (macOS 27) with `SharedWindowHardwareTests`: the display is ready after 1.3 s
  exactly off the corner asked for, the user's displays do not move and nothing is left behind; a click and keys
  reach a window on it, also while this Mac's own input is captured, and the capture goes on; the picture gives
  59 frames in a second of typing and answers a keyframe request while still. Its menu bar is 30 points high.
  Open: whether macOS moves the cursor when the display comes and goes (the mouse was probably touched; the test
  now counts physical movements).
- 2026-12-31, input: messages 0x66-0x6A and WindowMotion, with a ledger of held keys and buttons per window in
  `core`; the Mac injects them (`WindowInput`), and its own mouse and keyboard win.
- 2026-12-31, PC: the window, its input and its picture are written (`windows/engine/src/{shown,video}`) and the
  engine announces the windows feature, so the Mac's menu offers the PC. Checked on the Mac only: the engine links
  with zig's mingw-w64 headers, and the portable tests carry a window, its frames and its input between two real
  meshes. Open: the MSVC build and the first run on the PC, the app's icon, the switches for the permission.
- 2026-12-31, first run on the PC, the user's verdict: go. VS Code and Chrome (video too) were used from the PC at
  the same time; sharpness "above my expectation", no latency felt, "exactly what I want". Still open: the
  measured latency, a pulled cable and quitting on either side, the app's icon, the switches for the permission.
- 2026-12-31, user request from that run: a window snapped to half of the PC's screen kept its shape. Resizing is
  taken from Phase 25 into this one (WindowResize, 0x6B).
- 2026-12-31, measured (`SharedWindowHardwareTests`): macOS gives a living virtual display another size in place;
  960x1010 points were ready after 0.71 s, exactly off the corner, and its picture went on. macOS calls 2x modes of
  640x480, 640x750, 700x510, 700x686 and 800x510 points unusable for a desktop, so sending a small window failed
  until now; 800x600 and 640x1010 are usable, and the smallest stages rest on those two. Not run on the real window
  server: a picture after going to 2560x1400 at 1x.
