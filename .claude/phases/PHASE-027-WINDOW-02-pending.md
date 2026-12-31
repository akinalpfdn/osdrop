# Phase 027 (WINDOW-02) — Windows dragged across the edge
Status: PENDING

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
