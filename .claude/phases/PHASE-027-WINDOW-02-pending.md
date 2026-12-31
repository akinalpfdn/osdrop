# Phase 027 (WINDOW-02) — Windows dragged across the edge
Status: PENDING (works in the user's first try; the checks below are left, Phase 028 goes first)

DEVPLAN reference: Phase 25. Depends on: Phase 24

## Goal
A window dragged by its title bar through a crossing edge continues on the PC, and comes back the same way.

## Tasks
- [ ] A window drag is told apart from a file drag and from any other drag, and its window is identified.
- [ ] Pushing through the edge with the window held carries it across; it opens under the cursor and follows it until the button is released.
- [ ] macOS window tiling at the screen's edge does not take the window on its way out.
- [ ] Dragging the window on the PC back through the edge returns it to the Mac where it is dropped.
- [ ] Resizing on either side resizes the other: the PC's window, the virtual display and the Mac's window stay the same size, within the app's own minimum and maximum.
- [ ] Monitor scales that differ between the computers keep the text sharp.

## Acceptance Criteria
- [ ] VS Code, Xcode, Chrome and Finder windows go to the PC and back by dragging alone.
- [ ] File drags and ordinary window moves near the edge behave as before.
- [ ] Resizing shows no stretched or stale picture once it ends.

## Decisions Made This Phase
(append as you go; full entries go to DECISIONS.md)
- 2026-12-31: started before Phase 026's remaining checks, at the user's wish; resizing from the PC was taken into
  Phase 026 and is tried together with this phase.
- 2026-12-31: written on both sides (DECISIONS.md, "A window dragged across an edge is handed over"). Checked with
  the simulated network, Mac unit tests and the engine's mingw-w64 build. Not yet run: the MSVC build and the first
  try between the two computers.
- 2026-12-31, measured (`WindowDragHardwareTests`): the watcher knows a window moved to the edge and its place before
  the move; it is let go 60 points inside the edge at its own size while this Mac's input is captured, no button stays
  down and the capture goes on. All 12 open windows of other apps were found through Accessibility; listing them takes
  1 to 14 ms. A window let go right at the edge was not tiled either, so moving away first is only a precaution.
- 2026-12-31, first try between the two computers, the user's verdict: "very good"; dragging away and back and resizing
  from the PC work. Not told apart yet: the PC's own mouse, Xcode and Finder windows, file drags beside it.
- Left in this phase: a window whose app resizes itself while shared does not resize its display.
