# Phase 028 (WINDOW-03) — A PC window on the Mac
Status: PENDING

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

## Acceptance Criteria
- [ ] Explorer, Chrome and Visual Studio windows go to the Mac and back by dragging.
- [ ] With no window shared, Windows has no virtual monitor.
- [ ] Osplay and Osdrop work on the same PC, installed and uninstalled in either order.

## Decisions Made This Phase
(append as you go; full entries go to DECISIONS.md)
