# Phase 028 (WINDOW-03) — A PC window on the Mac
Status: ACTIVE

DEVPLAN reference: Phase 26. Depends on: Phase 25

## Goal
A window of a Windows app is dragged to the Mac and used from there.

## Tasks
- [x] Osplay's signed Virtual Display Driver bundled with the installer, and its device control moved into `OsdropService` behind the pipe's validated command set.
- [ ] Installing next to Osplay, which uses the same driver, breaks neither; uninstalling one leaves the other working.
- [x] Osplay's Windows capture and encoder, and its Mac decoder and renderer, copied and adapted.
- [ ] The window moves to the virtual monitor, returns to its place, and is identified and dragged as on the Mac.
- [ ] The Mac shows it in an ordinary window with the app's name and icon.
- [x] The Mac sends its apps' icons, and shows the one that comes.
- [ ] The PC sends the app's icon (`osdrop_mesh_set_window_icon`, once after sharing) and shows the icon of a Mac window
  in its own window (`window_icon` callback, `WindowPresenter`).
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
From Osplay's documentation. Answered by the measurements of 2027-01-01 below:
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
- 2027-01-01, measured on the PC (RTX 3080, two monitors, driver 25.7.23 as Osplay installs it) with a tool outside the
  repository; everything it made was removed again:
  - The signed INF also matches the hardware ID `MttVDD`. Windows installed the driver on such a device, and Osplay does
    not see it: it looks for `Root\MttVDD` only. Restarting OsplayHelper left Osdrop's monitor running. Osplay needs no
    change for this (DECISIONS.md).
  - The settings file is read when a device starts. Putting Osplay's file back while the monitor ran changed nothing, so
    each program writes its modes right before it starts a device. Osdrop keeps Osplay's modes in the file.
  - Mode list: 96 modes work; with 160 the device runs but no monitor arrives (318 the same). The limit between is not
    known. A monitor starts in a mode Windows remembers (3420x2214), not in the first one, so the mode is always set.
  - A living monitor takes any listed size in 150 to 290 ms, odd ones such as 1237x811 too. A size that is not listed
    needs a start of the device: gone after 0.2 s, there again after 0.3 s. A new device took 0.6 s (3.7 s the first time).
  - Position: exact off the two left corners of the primary monitor, with another size too. Off the right corners, next to
    the second monitor, Windows moved it to share an edge. The place has to be read back and another corner tried.
  - Off the top left corner the cursor did not enter it, pushed diagonally and along both edges (injected movement).
  - Disabling a device 0.3 s after its monitor came was refused once: `dwm.exe` still held it, the call took 5.4 s and the
    monitor stayed. The next try worked. Removal needs retries and has to report a monitor that stays.
- 2027-01-01: `OsdropService` starts and stops the monitors (pipe, rules, settings file, devices; DECISIONS.md). Unit
  tests cover the rules with fakes. Run on this PC with `OsdropInputTool monitor`, the service installed: the first start,
  which adds the device, answered after 1.1 s and the later ones after 0.1 s, with the monitor there 0.4 to 0.5 s after the
  tool started; stopping took 0.2 s, and 0.5 s one second after the monitor came. Killing the client took the monitor away
  within 0.2 s. Osplay's settings file and its devices were unchanged. Not checked yet: that the monitor takes the size
  asked for, which the engine will set.
- 2027-01-01, a real Osplay session from the Mac while Osdrop's monitor (1600x1000) ran; only the displays and devices were
  recorded; the picture on the Mac was normal (the user's word):
  - Osplay's monitor came 39 s after Osdrop's and both ran for the remaining 21 s. Removing Osdrop's left Osplay's
    running, and neither program changed the other's devices.
  - Osdrop's monitor started in 3420x2214 again and had 1600x1000 only after Osplay's monitor came, so a listed size is
    taken next to Osplay, but the engine still has to set it.
  - The desktop is rearranged by the other program: Osplay's start moved Osdrop's monitor twice and the PC's second
    monitor from 2560,200 to 7580,0. Removing Osdrop's put the second monitor back and moved Osplay's from 2560,0 to
    4480,0. The engine has to follow its monitor's place after every display change.
  - Second run, Osdrop's monitor started during a session: both ran for 33 s. Osplay's session then ended and Osdrop's
    monitor was still there 11 s later, when it was closed. Osplay's settings file was unchanged.
  - Windows remembers a mode for each set of monitors: Osdrop's monitor had 1600x1000 next to Osplay's and went to
    3420x2214 when Osplay's left. The engine has to set the mode again after a display change, not only at the start.
- 2027-01-01, the driver package, run on this PC with the services' own install and uninstall commands (the ones the
  uninstallers call), a 4 s monitor after each change, not with the built installers:
  - Osdrop uninstalled next to Osplay: its device went, the package and Osplay's three devices stayed.
  - Osplay uninstalled with "remove the driver": the package was gone. The next monitor request added Osdrop's copy,
    replaced the device and answered after 1.3 s, with the monitor there after 1.7 s.
  - Osdrop uninstalled after that: no device and no package left.
  - Both installed again: both services run, Osdrop's monitor comes. Osplay has one device instead of three. A session
    from the Mac then worked (the user's word; its log shows the monitor coming and going), after Osplay was restarted:
    a running Osplay does not connect again to a helper that was replaced, and fails with engine error 6.
- 2027-01-02, `Osdrop-Setup.exe` from `Build-Installer.ps1` installed over 0.2.0 next to Osplay: no error in the setup
  log, the driver step kept the one package, Osplay's device unchanged, the service runs from `C:\Program Files\Osdrop`.
  An Osdrop run from another folder (the development build) was not closed by the installer.
  The installed service then started a monitor, there after 0.4 s, and stopped it again.
- Left in step 1: an Osplay session after this install. Adding the package on a PC that never accepted the driver's
  publisher is not tried.
- 2027-01-02, step 2, a virtual monitor as the place of a window, measured with five sizes (main monitor 100%):
  - Windows offers 200% from some size on: 1280x960 and 1600x1000 get at most 150%, 2000x1400 225%, 3200x2000 300%. So a
    window gets a monitor of twice its pixels at 200%, sharp on a Retina display, and never below 800x640 points.
  - Mode and place in one call took 230 to 340 ms, off the bottom left corner exact every time; the scale another 100 ms.
  - Windows puts a taskbar on the monitor too (48 points), up to a second later, and the work area changed back once. The
    monitor is made that much higher and the picture leaves the strip out.
  - A window that changes scale on the way ends up too large; placing it a second time fits exactly.
  - Desktop Duplication started in 4 to 8 ms. The first picture was black and about 110 to 140 pictures a second came in
    the first 1.5 s; whether that goes on for a still window is to be measured with the real pipeline.
- 2027-01-02, step 2, the first trial of the whole path on this PC: a tool outside the repository stood in for the other
  computer and had a window of its own sent (1000x700 points, main monitor 100%, NVIDIA encoder):
  - Sent in 1.9 s: the monitor was there after 1.4 s, the encoder took most of the rest. Picture 1972x1386 at 200%,
    monitor exactly off the bottom left corner. Text in the picture is sharp.
  - Moving content: 164 pictures in 3 s, each at most 40 to 100 ms old when it was handed over. A key was in the picture
    14 to 30 ms after it was sent. Click, typing and the cursor kinds arrived.
  - The window came back exactly to its place, and maximised when it had been maximised. No virtual monitor was left.
  - A still window made 30 pictures a second: an animated wallpaper showed at its round corners. Fixed with a black
    backdrop (DECISIONS.md), not tried yet.
  - Resizing failed: the service did not answer for 30 s, twice, because the driver hung while a new device was stopped.
    A window whose new monitor does not come now keeps its size.
  - When the second device came, Windows gave the first monitor another mode and place (3420x2214 at 4480,0).
- 2027-01-02, the second trial, with the backdrop and with new devices marked as disabled:
  - A still window: 2 pictures in 4 s. Moving content: 178 pictures in 3 s, 11 ms old on average and at most 20 ms. A key
    was in the picture after 41 to 52 ms.
  - Another size took 2.3 and 1.9 s, with the new picture after 3.0 and 2.4 s. A window that moved itself was put back.
  - Two windows at once worked and the second came back exactly to its place, in 0.16 s.
  - The third monitor hung the service for a minute again: Windows started the device although it was marked as disabled.
    The cause is the driver's pipe (DECISIONS.md). Three hangs followed, each ended by Windows after 60 s, and the
    monitors were gone after three minutes. The rest of the trial got no monitor.
  - After a monitor went, Windows gave the remaining one another mode and place. A window that was resized is now checked
    for this at once, and a monitor that touches another display is placed again.
  - Meanwhile Windows had moved the PC's second monitor from 2560,200 to 6232,0, and put it back when the virtual ones were
    gone. Whether that happens without a hang is to be measured.
- 2027-01-02, the third trial, with the driver's pipes woken, ran to its end without a hang:
  - Three virtual monitors at once worked, and stopping the newer one before the older one did too. No virtual monitor was
    left after any of the ways back.
  - Back exactly to its place: brought back (0.2 to 1.3 s), the other computer gone, maximised with its normal place kept,
    and after it was minimised while away, which puts it back on its monitor. An app that closes ends the sharing. The
    cursor went home. Sending took 1.4 to 2.0 s, another size 2.7 to 3.5 s, and 4.7 s next to a second window.
  - With three virtual monitors Windows moved the PC's second monitor from 2560,200 to as far as 8232,0, and for 7 s in all
    it was not in its place. With one or two it stayed. This happens without a hang, so Osdrop has to deal with it.
  - Two still windows together sent 85 pictures a second, and one 50 after it was resized, though a decoded recording shows
    no changed pixel: Desktop Duplication reports changes that are none. About 1 to 1.5 Mbit/s for a window; the cause is
    not known.
- 2027-01-02, the fourth trial, with Osdrop putting the PC's own monitors back (DECISIONS.md), ran to its end without a
  hang:
  - The PC's second monitor was out of its place for about 1.5 s in all instead of 7 s, 0.7 s at most at a time, and always
    came back.
  - With two virtual monitors, one off each left corner, Windows moved one to the main monitor's left edge, where the
    cursor can get onto it. All placements measured so far fit one rule: Windows closes the gap between two monitors that
    share a row or a column of pixels. The virtual ones now stand in a diagonal row off one corner.
  - A maximised window came back maximised, but its normal place was 667x467 instead of 1000x700: the app had resized it on
    its way from 150% to 100%. It is now set again once the window has arrived.
  - These last two fixes have unit tests (the first) or none (the second) and were not tried on the screen.
- Left in step 2: those two on the screen, and the pictures without a change.
- Open: Osplay ending a session while an older monitor of Osdrop's runs (DECISIONS.md).
- Left for the real Mac (step 3): input while the PC's own mouse is captured, edge crossings, UAC and the lock screen, an
  elevated window, and Explorer, Chrome and Visual Studio.
- 2027-01-02, step 3 on the Mac: the decoder, the renderer and the window are written and unit tested, and the Mac
  announces the windows feature (docs/ARCHITECTURE.md, "Shared windows").
  - User decision: the icon is the one of the app on the other computer, shown in the Dock and in ⌘Tab. The new message
    WindowIcon (0x6C) and its C API are in core, and the Mac shows an icon that arrives. Nobody sends one yet.
  - Both computers need a build of this commit or later before one sends an icon: an older one ends the session at a
    message it does not know.
  - `windows/shared` with Clang on the Mac: all 567 tests pass, core's included.
  - Measured on the Mac's own Retina display with a picture from the Mac's encoder (`ShownWindowHardwareTests`): columns
    one pixel wide keep a contrast of 254 of 255, so the picture lands pixel for pixel. The window opens without taking
    the keyboard, the click that brings it up reaches the app, ⌘W arrives whole with every key coming up again, ⌘Q asks
    to close only the window, and zooming asks for one size. A display that is not Retina is not measured.
- 2027-01-02, go/no-go of step 3, the user's verdict after using a PC window on the Mac: go. Sharpness (an external monitor
  was asked about too) and latency are fine, another size arrives, and closing gives the window back to its place. Also
  fine: resizing one of two windows (cursor and second monitor of the PC), and a maximised window keeping its normal size.
- Left of step 3, not tried or not reported: input while the PC's own mouse is captured, edge crossings beside a shared
  window, UAC and the lock screen, an elevated window, Explorer and Visual Studio; the app's icon (the PC's part).
- 2027-01-02, step 4, the Mac's part: a PC window that is dragged here opens under the cursor and follows it, and goes back
  when the user moves it over the edge (`ShownWindowDrags`; DECISIONS.md). Unit tests with fakes, and the C API between
  two real meshes. Not tried on the screen or with a PC. Mac windows are now sent with their app's icon.
- Left for the PC in step 4, all with what core already has:
  1. Notice that the user moves a window of the PC by its title bar (not resizes it, and not one of Osdrop's) and tell core:
     `osdrop_mesh_window_drag_started(mesh, NULL, 0)`, then `_stopped`. Only while a member shows windows.
  2. `window_taken` with `window_id` 0 is such a window: end its move and release the button away from the edge, so Windows
     does not snap it, then `osdrop_mesh_share_window` with `grab`. It has to open on the Mac before its monitor is ready,
     with the size it had before the drag. `GroupEngine` takes every `window_taken` for a shown window so far.
  3. `window_returned` with reason `DRAGGED`: the window goes back at its old size with its title bar under the cursor, held
     at `grab`, and follows it while `window_held` is 1. From then on it can leave again.
  4. If the Mac refuses the cursor (locked), the window that was sent comes back.
  5. The icons, both ways (Tasks).
- The PC needs its new build before a Mac window is sent to it: the build of `dd4ffe6` ends the session when an icon comes.
