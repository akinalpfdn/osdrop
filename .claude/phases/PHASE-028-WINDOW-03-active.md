# Phase 028 (WINDOW-03) — A PC window on the Mac
Status: ACTIVE

DEVPLAN reference: Phase 26. Depends on: Phase 25

## Goal
A window of a Windows app is dragged to the Mac and used from there.

## Tasks
- [ ] Osplay's signed Virtual Display Driver bundled with the installer, and its device control moved into `OsdropService` behind the pipe's validated command set.
- [ ] Installing next to Osplay, which uses the same driver, breaks neither; uninstalling one leaves the other working.
- [ ] Osplay's Windows capture and encoder, and its Mac decoder and renderer, copied and adapted.
- [ ] The window moves to the virtual monitor, returns to its place, and is identified and dragged as on the Mac.
- [ ] The Mac shows it in an ordinary window with the app's name and icon.
- [ ] Elevated windows are carried or refused with a reason.

## Order of Work
The branch is `feature/window-01-mac-window-on-pc`, for all window phases. Steps 1 and 2 are done on the PC, step 3
on the Mac, step 4 on both.

1. PC: the driver and a virtual monitor of Osdrop's own, next to Osplay. Nothing else starts before this holds.
2. PC: a window sent from the tray panel moves to that monitor, its picture is captured, encoded and sent, input from
   the Mac reaches it, and it returns to its place on every way out.
3. Mac: decoder, renderer and an ordinary window; the Mac then announces the windows feature.
   Go/no-go here, the user's verdict: sharpness and latency.
4. Dragging it across and back.

## What Exists Already
- `core` treats owner and viewer alike on both platforms: sharing, frames, repairs, input, resizing and window drags
  are in the C API (`osdrop.h`) and tested with either side as the owner. The PC only has to call the owner's half,
  which `macos/CoreBridge/SharedWindows.swift` and `WindowSharingController` show in use. `GroupEngine` wires only
  the viewer's callbacks so far.
- The Mac's rules hold here too: every way out puts the window back first and removes the monitor after; the virtual
  monitor stays out of the screens reported to other computers; a dragged window opens on the other side before its
  picture is ready; someone using the PC's own mouse gets it back at once.
- Osplay's parts, at commit `a0dba1ad486dbf2fa960b6812551500795c9023a` as before: `windows/helper` (driver devices,
  settings file), `windows/engine/src/{display,capture,encode}`, `media/h264_stream`, and for the Mac
  `macos/Shared/VideoDecoding`. Read its `docs/ARCHITECTURE.md`, "Virtual Display Driver control surface", first.

## Open Questions for Step 1
From Osplay's documentation, not measured:
- Every driver device reads one settings file, only when it starts, and Osplay rewrites that file before each session.
  Can Osdrop's modes stay in it, or does each write have to keep the other program's?
- Osplay's helper disables the driver devices it knows when it starts and when a session ends. Does that include
  devices Osdrop added? If so Osplay has to tell its own apart (it already gives them a `DeviceGroupId` starting with
  `Osplay.`), which is a change there; ask the user before touching Osplay.
- A device needs a process of its own, or it offers another device's modes. Can a living monitor take another size, or
  only a new start of its device? Resizing from the Mac depends on it.
- Can a virtual monitor sit off a corner of the desktop, so the cursor does not wander onto it?

## Acceptance Criteria
- [ ] Explorer, Chrome and Visual Studio windows go to the Mac and back by dragging.
- [ ] With no window shared, Windows has no virtual monitor.
- [ ] Osplay and Osdrop work on the same PC, installed and uninstalled in either order.

## Decisions Made This Phase
(append as you go; full entries go to DECISIONS.md)
