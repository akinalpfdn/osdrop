# Phase 028 (WINDOW-03) — A PC window on the Mac
Status: ACTIVE

DEVPLAN reference: Phase 26. Depends on: Phase 25

## Goal
A window of a Windows app is dragged to the Mac and used from there.

## Tasks
- [x] Osplay's signed Virtual Display Driver bundled with the installer, and its device control moved into `OsdropService` behind the pipe's validated command set.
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
