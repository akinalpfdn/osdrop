import AppKit
import CoreBridge
import CoreMedia
import Foundation
import Testing

@testable import Osdrop

/// Sending a window and every way it comes back, with a window, display and mesh in memory.
@MainActor
@Suite("Window sharing")
struct WindowSharingTests {
    private let finder = FakeWindowFinder()
    private let staging = FakeStaging()
    private let permission = FakeRecordingPermission()
    private let captures = FakeCaptures()
    private let mesh = FakeWindowMesh()
    private let input = WindowInputFixture()
    private let pc = GroupFixture.pc

    private func makeController(trusted: Bool = true) -> WindowSharingController {
        WindowSharingController(
            mesh: mesh,
            services: .fake(
                finder: finder, staging: staging, permission: permission, trusted: trusted, captures: captures,
                input: input),
            releaseMove: { _ in },
            nameOf: { _ in "PC" })
    }

    private func waitUntil(_ condition: @MainActor () -> Bool) async throws {
        for _ in 0..<200 where !condition() {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(condition())
    }

    private func expectWindowBack(_ window: FakeWindow) {
        #expect(window.frame == FakeWindow.original)
        #expect(window.changed == nil)
        #expect(staging.open.isEmpty, "its display is gone")
    }

    @Test("The front window moves to its own display and its picture goes to the other computer")
    func sendsTheFrontWindow() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        #expect(controller.candidateTitle() == "main.swift")
        await controller.send(to: pc)

        #expect(controller.notice == nil)
        #expect(controller.windows.map(\.title) == ["main.swift"])
        #expect(window.frame == CGRect(x: 1470, y: 981, width: 900, height: 600))
        let look = WindowLook(pixelWidth: 1800, pixelHeight: 1260, scalePercent: 200, title: "main.swift")
        #expect(mesh.calls == [.share(look, appName: "Editor", grab: nil, pc)])
        #expect(captures.configurations.first?.displayID == 101)
        #expect(captures.configurations.first?.width == 1800)

        let buffer = try makeFrame(width: 64, height: 64, shade: 0)
        captures.captures[0].send(.frame(CapturedFrame(pixelBuffer: buffer, presentationTime: .zero)))
        #expect(mesh.frames.map(\.frame.isKeyframe) == [true], "the first frame decodes on its own")
        controller.handle(.keyframeNeeded(1))
        try await waitUntil { mesh.frames.count == 2 }
        #expect(mesh.frames[1].frame.isKeyframe, "a still window is encoded again")
    }

    @Test("The app's icon follows the window, as an image the other computer takes")
    func sendsTheIcon() async throws {
        let controller = makeController()
        let drawn = NSImage(size: CGSize(width: 512, height: 512), flipped: false) { area in
            NSColor.systemBlue.setFill()
            area.fill()
            return true
        }
        finder.window?.appIcon = drawn
        await controller.send(to: pc)
        try await waitUntil { mesh.calls.contains { if case .icon = $0 { true } else { false } } }
        let sent = mesh.calls.compactMap { if case .icon(1, let png) = $0 { png } else { nil } }
        let png = try #require(sent.first)
        #expect(png.count <= Tunables.Windows.iconBytes)
        #expect(AppIconImage.image(png)?.size == CGSize(width: 128, height: 128))
    }

    @Test("An icon full of detail is sent smaller")
    func shrinksTheIcon() throws {
        var seed: UInt64 = 1
        let bitmap = try #require(
            NSBitmapImageRep(
                bitmapDataPlanes: nil, pixelsWide: 128, pixelsHigh: 128, bitsPerSample: 8, samplesPerPixel: 4,
                hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0))
        let pixels = try #require(bitmap.bitmapData)
        for index in 0..<bitmap.bytesPerRow * 128 {  // noise, which PNG cannot make smaller
            seed = seed &* 6_364_136_223_846_793_005 &+ 1
            pixels[index] = index % 4 == 3 ? 255 : UInt8(truncatingIfNeeded: seed >> 33)
        }
        let noise = NSImage(size: CGSize(width: 128, height: 128))
        noise.addRepresentation(bitmap)
        let png = try #require(AppIconImage.png(noise))
        #expect(png.count <= Tunables.Windows.iconBytes)
        #expect(AppIconImage.image(png)?.size.width == 64)
    }

    @Test("Bringing a window back restores its place before its display goes")
    func bringsBack() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        await controller.send(to: pc)
        staging.onClose = { #expect(window.frame == FakeWindow.original) }
        controller.bringBack(1)
        expectWindowBack(window)
        #expect(controller.windows.isEmpty)
        try await waitUntil { mesh.calls.contains(.close(1, .broughtBack)) && captures.captures[0].isStopped }
    }

    @Test(
        "The other computer gives a window back; the user hears why unless someone closed it",
        arguments: [
            (WindowReturnReason.closedByUser, WindowNotice?.none), (.disconnected, .disconnected(name: "PC")),
            (.notPermitted, .refused(name: "PC")), (.failed, .failed),
        ])
    func returned(_ reason: WindowReturnReason, _ notice: WindowNotice?) async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        await controller.send(to: pc)
        controller.handle(.returned(1, reason))
        expectWindowBack(window)
        #expect(controller.notice == notice)
        #expect(mesh.calls.count == 1, "the other computer already knows")
    }

    @Test("A window given back before its ID is known does not stay on the hidden display")
    func returnedEarly() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        mesh.beforeReturning { id in await MainActor.run { controller.handle(.returned(id, .busy)) } }
        await controller.send(to: pc)
        expectWindowBack(window)
        #expect(controller.windows.isEmpty)
        #expect(controller.notice == .refused(name: "PC"))
    }

    @Test("Quitting or sleeping puts every window back at once")
    func bringsAllBack() async throws {
        let controller = makeController()
        let first = try #require(finder.window)
        await controller.send(to: pc)
        let second = FakeWindow()
        finder.window = second
        await controller.send(to: pc)
        #expect(staging.slots == [0, 1], "each has a corner of its own")
        controller.bringAllBack()
        expectWindowBack(first)
        expectWindowBack(second)
    }

    @Test("Quitting while a window is on its way still puts it back")
    func bringsBackAWindowOnItsWay() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        staging.whileMaking = { controller.bringAllBack() }
        await controller.send(to: pc)
        expectWindowBack(window)
        #expect(controller.windows.isEmpty)

        staging.whileMaking = nil
        mesh.beforeReturning { _ in await MainActor.run { controller.bringAllBack() } }
        await controller.send(to: pc)
        expectWindowBack(window)
        #expect(controller.windows.isEmpty)
        try await waitUntil { mesh.calls.contains(.close(1, .broughtBack)) }
    }

    @Test("A window its app closes is closed on the other computer and not moved")
    func appClosesTheWindow() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        await controller.send(to: pc)
        let shared = window.frame
        window.changed?(.closed)
        #expect(window.frame == shared)
        #expect(staging.open.isEmpty)
        try await waitUntil { mesh.calls.contains(.close(1, .appClosed)) }
    }

    @Test("A new title reaches the other computer, cut to what may travel")
    func titleChanges() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        await controller.send(to: pc)
        window.title = String(repeating: "ğ", count: 200)
        window.changed?(.title)
        #expect(controller.windows[0].title.utf8.count == 254)
        try await waitUntil { mesh.calls.count == 2 }
        window.changed?(.title)
        #expect(controller.windows[0].title.utf8.count == 254)
    }

    // MARK: - Another size

    private var lastLook: WindowLook? {
        mesh.calls.reversed().lazy.compactMap { if case .update(_, let look) = $0 { look } else { nil } }.first
    }

    @Test("A size given on the other computer reaches the display, the window and the picture")
    func takesAnotherSize() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        await controller.send(to: pc)
        controller.handle(.resize(1, width: 960, height: 1009))
        try await waitUntil { captures.captures.count == 2 }
        #expect(captures.captures[0].isStopped)
        #expect(window.frame?.size == CGSize(width: 960, height: 980), "even, without the menu bar")
        #expect(captures.configurations[1].width == 1920)
        #expect(captures.configurations[1].height == 2020)
        try await waitUntil { lastLook != nil }
        #expect(lastLook == WindowLook(pixelWidth: 1920, pixelHeight: 2020, scalePercent: 200, title: "main.swift"))

        let buffer = try makeFrame(width: 64, height: 64, shade: 0)
        captures.captures[1].send(.frame(CapturedFrame(pixelBuffer: buffer, presentationTime: .zero)))
        #expect(mesh.frames.map(\.frame.isKeyframe) == [true], "the new size starts with a keyframe")
        controller.bringBack(1)
        expectWindowBack(window)
    }

    @Test("An app that keeps a size of its own decides", arguments: [(400, 300), (3000, 2000)])
    func followsTheAppsLimits(width: Int, height: Int) async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        window.smallest = CGSize(width: 900, height: 650)
        window.largest = CGSize(width: 1000, height: 780)
        await controller.send(to: pc)
        controller.handle(.resize(1, width: width, height: height))
        try await waitUntil { lastLook != nil }
        let size = try #require(window.frame?.size)
        #expect(size == (width == 400 ? window.smallest : window.largest))
        #expect(staging.stages[0].size == StageSize(window: size), "nothing is cut off or empty around it")
        #expect(lastLook?.pixelWidth == UInt16(size.width * 2))
    }

    @Test("Of several sizes in a row the last one counts, and the same size changes nothing")
    func takesTheLastSize() async throws {
        let controller = makeController()
        await controller.send(to: pc)
        let stage = staging.stages[0]
        controller.handle(.resize(1, width: 900, height: 630))
        try await waitUntil { lastLook?.pixelWidth == 1800 }
        #expect(stage.resizes == 0, "the answer comes, and the picture goes on")
        #expect(!captures.captures[0].isStopped)
        controller.handle(.resize(9, width: 700, height: 700))
        for width in stride(from: 1000, through: 1200, by: 20) {
            controller.handle(.resize(1, width: width, height: 800))
        }
        try await waitUntil { stage.size.points.width == 1200 && captures.captures.count == 2 }
        #expect(stage.resizes == 1)
        #expect(controller.notice == nil)
    }

    @Test("A window that goes back while its size changes stays back")
    func goesBackWhileResizing() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        await controller.send(to: pc)
        staging.stages[0].whileResizing = { controller.bringBack(1) }
        staging.stages[0].resizeError = .displayDestroyed
        controller.handle(.resize(1, width: 1000, height: 800))
        try await waitUntil { staging.stages[0].resizes == 1 && controller.windows.isEmpty }
        try await Task.sleep(for: .milliseconds(50))
        expectWindowBack(window)
        #expect(captures.captures.count == 1, "no picture of a display that is gone")
        #expect(controller.notice == nil)
    }

    @Test("A display that takes no other size brings the window back and says so")
    func resizeFails() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        await controller.send(to: pc)
        staging.stages[0].resizeError = .settingsRejected
        controller.handle(.resize(1, width: 1000, height: 800))
        try await waitUntil { controller.notice == .failed }
        expectWindowBack(window)
        try await waitUntil { mesh.calls.contains(.close(1, .failed)) }
    }

    @Test("A picture that fails brings the window back and says so")
    func pictureFails() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        await controller.send(to: pc)
        captures.captures[0].send(.stopped(.stoppedBySystem))
        try await waitUntil { controller.notice == .failed }
        expectWindowBack(window)

        captures.fail(with: .permissionDenied)
        await controller.send(to: pc)
        expectWindowBack(window)
        #expect(controller.notice == .needsScreenRecording)
    }

    @Test("What keeps a window from leaving is explained, and the window stays where it was")
    func explainsFailures() async throws {
        let untrusted = makeController(trusted: false)
        await untrusted.send(to: pc)
        #expect(untrusted.notice == .needsAccessibility)
        #expect(untrusted.candidateTitle() == nil)

        let controller = makeController()
        let window = try #require(finder.window)
        permission.isGranted = false
        await controller.send(to: pc)
        #expect(controller.notice == .needsScreenRecording)
        #expect(permission.requests == 1)
        permission.isGranted = true

        window.isFullScreen = true
        await controller.send(to: pc)
        #expect(controller.notice == .fullScreen)
        window.isFullScreen = false

        window.refusesToMove = true
        await controller.send(to: pc)
        #expect(controller.notice == .cannotMove)
        #expect(staging.open.isEmpty)
        window.refusesToMove = false

        staging.error = .notPlaced
        await controller.send(to: pc)
        #expect(controller.notice == .failed)
        staging.error = nil

        for (error, notice) in [
            (CoreError.unsupportedVersion, WindowNotice.needsUpdate(name: "PC")),
            (.notPermitted, .refused(name: "PC")), (.invalidState, .disconnected(name: "PC")),
        ] {
            mesh.fail(with: error)
            await controller.send(to: pc)
            #expect(controller.notice == notice)
            expectWindowBack(window)
        }
        mesh.fail(with: nil)

        finder.window = nil
        await controller.send(to: pc)
        #expect(controller.notice == .noWindow)
        controller.dismissNotice()
        #expect(controller.notice == nil)
    }

    @Test("At most four windows are away at once")
    func limitsWindows() async throws {
        let controller = makeController()
        for _ in 0..<Tunables.Windows.maximumShared {
            finder.window = FakeWindow()
            await controller.send(to: pc)
        }
        #expect(Set(staging.slots) == [0, 1, 2, 3])
        await controller.send(to: pc)
        #expect(controller.notice == .tooMany)
        controller.bringBack(2)
        await controller.send(to: pc)
        #expect(staging.slots.last == 1, "the corner that became free")
    }

    @Test("The other computer's input lands on the window, and the cursor goes back where it was")
    func appliesInput() async throws {
        let controller = makeController()
        let window = try #require(finder.window)
        await controller.send(to: pc)
        controller.start()
        let raises = window.raises
        mesh.send(.input(1, .key(page: 7, usage: 4, action: 1)))
        mesh.send(.presence(1, hovered: true, keyboard: false))
        // 1/16 pixel at two pixels per point: 3200 is 100 points into the display.
        mesh.send(.input(1, .pointer(position: CoordPoint(x: 3_200, y: 6_400), delta: CoordPoint(x: 0, y: 0))))
        try await waitUntil { !input.injector.calls.isEmpty }
        #expect(input.injector.calls == [.move(CGPoint(x: 1_570, y: 1_151))], "nothing before the cursor came")
        try await waitUntil { mesh.cursors == [.arrow] }
        input.cursorKinds.kind = .text
        try await waitUntil { mesh.cursors == [.arrow, .text] }

        mesh.send(.presence(1, hovered: true, keyboard: true))
        mesh.send(.input(1, .capsLock(true)))
        mesh.send(.input(1, .key(page: 7, usage: 4, action: 1)))
        try await waitUntil { input.injector.calls.last == .key(.keyboard(4), .down) }
        #expect(window.raises == raises + 1, "the window gets this Mac's keyboard focus")
        #expect(input.capsLock.isOn)

        mesh.send(.presence(1, hovered: false, keyboard: false))
        try await waitUntil { input.injector.calls.last == .place(WindowInputFixture.home) }
        #expect(input.injector.calls.contains(.releaseAll))
        #expect(input.localInput.used == nil)
        controller.stop()
    }

    @Test("A window that goes back takes the cursor with it")
    func inputEndsWithTheWindow() async throws {
        let controller = makeController()
        await controller.send(to: pc)
        controller.handle(.presence(1, hovered: true, keyboard: true))
        controller.bringBack(1)
        #expect(input.injector.calls.suffix(2) == [.releaseAll, .place(WindowInputFixture.home)])
        controller.handle(.input(1, .key(page: 7, usage: 4, action: 1)))
        #expect(input.injector.calls.last == .place(WindowInputFixture.home))
    }

    @Test("Someone using this Mac's own mouse gets it back at once, and the other computer waits")
    func localInputWins() async throws {
        let controller = makeController()
        await controller.send(to: pc)
        controller.handle(.presence(1, hovered: true, keyboard: false))
        let move = WindowEvent.input(1, .pointer(position: CoordPoint(x: 0, y: 0), delta: CoordPoint(x: 0, y: 0)))
        input.cursor = CGPoint(x: 1_500, y: 1_000)  // on the window's display
        input.localInput.used?()
        #expect(input.injector.calls == [.releaseAll, .place(WindowInputFixture.home)])
        input.cursor = CGPoint(x: 340, y: 260)
        controller.handle(move)
        input.now += .milliseconds(900)
        input.localInput.used?()
        input.now += .milliseconds(900)
        controller.handle(move)
        #expect(input.injector.calls.count == 2, "still in use, and the cursor is not moved again")
        input.now += .milliseconds(200)
        controller.handle(move)
        #expect(input.injector.calls.last == .move(CGPoint(x: 1_470, y: 951)))
        controller.handle(.presence(1, hovered: false, keyboard: false))
        #expect(input.injector.calls.last == .place(CGPoint(x: 340, y: 260)), "where its user left it")
    }

    @Test("A cursor that is not on the window's display stays where its user moves it")
    func localCursorStays() async throws {
        let controller = makeController()
        await controller.send(to: pc)
        controller.handle(.presence(1, hovered: false, keyboard: true))
        input.cursor = CGPoint(x: 1_469, y: 500)  // it came home from the other computer
        input.localInput.used?()
        #expect(input.injector.calls == [.releaseAll])
    }

    @Test("Positions outside the picture stay on its display")
    func clampsPositions() {
        let target = WindowInput.Target(
            window: FakeWindow(), frame: CGRect(x: 100, y: 50, width: 640, height: 480), scale: 1)
        #expect(WindowInput.point(CoordPoint(x: -160, y: 16), on: target) == CGPoint(x: 100, y: 51))
        #expect(WindowInput.point(CoordPoint(x: 99_999, y: 99_999), on: target) == CGPoint(x: 739, y: 529))
    }

    @Test("A window whose display went away meanwhile comes back to the main one")
    func reachablePlace() {
        let main = CGRect(x: 0, y: 0, width: 1470, height: 956)
        let away = CGRect(x: 3000, y: 100, width: 2000, height: 500)
        #expect(WindowSharingController.reachable(FakeWindow.original, on: [main]) == FakeWindow.original)
        #expect(
            WindowSharingController.reachable(away, on: [main]) == CGRect(x: 0, y: 228, width: 1470, height: 500))
        #expect(WindowSharingController.reachable(away, on: []) == away)
    }
}

@Suite("The display of a shared window")
struct WindowStageTests {
    @Test("It holds the window and a menu bar, at two pixels per point while the encoder can")
    func stageSizes() {
        let editor = StageSize(window: CGSize(width: 1301, height: 800))
        #expect(editor.points == DisplaySize(width: 1302, height: 830))
        #expect(editor.pixels == DisplaySize(width: 2604, height: 1660))
        let large = StageSize(window: CGSize(width: 2560, height: 1400))
        #expect(large.scale == 1)
        #expect(large.pixels == DisplaySize(width: 2560, height: 1430))
        // Smaller ones macOS does not use as a desktop.
        func points(_ width: Int, _ height: Int) -> DisplaySize {
            StageSize(picture: CGSize(width: width, height: height)).points
        }
        #expect(points(100, 50) == DisplaySize(width: 800, height: 600))
        #expect(points(640, 1008) == DisplaySize(width: 800, height: 1008))
        #expect(points(640, 1010) == DisplaySize(width: 640, height: 1010))
        #expect(points(300, 1200) == DisplaySize(width: 640, height: 1200))
        #expect(StageSize(window: CGSize(width: 9000, height: 9000)).pixels == Tunables.Windows.largestPicture)
    }

    @Test("It touches the user's displays in one point and covers none of them")
    func cornersStayFree() throws {
        // A MacBook with an external display above and to the left, and one to the right.
        let displays = [
            CGRect(x: 0, y: 0, width: 1470, height: 956), CGRect(x: -500, y: -1440, width: 2560, height: 1440),
            CGRect(x: 1470, y: 200, width: 1920, height: 1080),
        ]
        let size = CGSize(width: 1300, height: 826)
        var placed: [CGRect] = []
        for corner in DisplayCorner.allCases {
            let origin = try #require(corner.origin(for: size, around: displays))
            let frame = CGRect(origin: origin, size: size)
            for display in displays + placed {
                #expect(frame.intersection(display).isEmpty, "\(corner)")
            }
            let touched = displays.filter { !frame.intersection($0).isNull }
            #expect(touched.count == 1, "macOS keeps every display attached to another")
            #expect(touched.allSatisfy { frame.intersection($0).size == .zero })
            placed.append(frame)
        }
        #expect(DisplayCorner.bottomRight.origin(for: size, around: []) == nil)
    }

    @Test("A display that shares another's number is told apart from one whose number is unknown")
    func unitNumbers() {
        #expect(DisplayUnits.collides(5, units: [1: 0, 5: 3]) == false)
        #expect(DisplayUnits.collides(5, units: [1: 0, 4: 3, 5: 3]) == true)
        #expect(DisplayUnits.collides(5, units: [1: 0]) == nil)
    }

    @Test("Every window display has its own identity, set to render each pixel once")
    func configuration() throws {
        let identities = (0..<4).map { VirtualDisplayIdentity.window(slot: $0) }
        #expect(Set(identities).count == 4)
        #expect(identities.allSatisfy { $0.serialNumber != 0 })
        let retina = try VirtualDisplayConfiguration(
            name: "Osdrop", identity: identities[0], pixelSize: DisplaySize(width: 2600, height: 1650),
            refreshRate: 60, physicalSizeMillimeters: CGSize(width: 600, height: 381), isHiDPI: true)
        #expect(retina.resolution.points == DisplaySize(width: 1300, height: 825))
        #expect(retina.resolution.pixels == retina.pixelSize)
        #expect(retina.modes.contains(retina.resolution.points))
        #expect(throws: VirtualDisplayError.invalidConfiguration(.pixelSizeOutOfRange)) {
            try VirtualDisplayConfiguration(
                name: "Osdrop", identity: identities[0], pixelSize: DisplaySize(width: 100, height: 100),
                refreshRate: 60, physicalSizeMillimeters: CGSize(width: 10, height: 10), isHiDPI: false)
        }
    }

    @Test("A frame keeps its age on core's clock; bitrates stay within limits")
    func clockAndBitrate() {
        #expect(CaptureClock.coreMicroseconds(fromHostMicroseconds: 900, hostNow: 1_000, coreNow: 50_000) == 49_900)
        #expect(CaptureClock.coreMicroseconds(fromHostMicroseconds: 2_000, hostNow: 1_000, coreNow: 5) == 5)
        #expect(WindowPipeline.bitrateKbps(for: DisplaySize(width: 2940, height: 1912)) == 33_727)
        #expect(WindowPipeline.bitrateKbps(for: DisplaySize(width: 640, height: 480)) == 2_000)
        #expect(WireText.cut("a\u{7}b\nc", toBytes: 2) == "ab")
    }
}
