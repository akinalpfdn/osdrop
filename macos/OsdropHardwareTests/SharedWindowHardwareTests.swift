import AppKit
import ApplicationServices
import CoreMedia
import Testing

@testable import Osdrop

/// What a shared window needs from macOS, on the real window server (DEVPLAN Phase 24): a display
/// nobody sees, input that reaches a window on it while this Mac's own input is captured, and its
/// picture. Runs only through the `OsdropHardware` scheme; nobody may touch the mouse meanwhile.
///
/// Every test prints what it measured on lines starting with "MEASURED".
@MainActor
@Suite(
    "A shared window on real hardware", .serialized,
    .enabled(if: AXIsProcessTrusted(), "Osdrop needs Accessibility access"))
struct SharedWindowHardwareTests {
    /// HID keyboard usages of the digits 1 to 5.
    private static let digits: [UInt16] = [0x1E, 0x1F, 0x20, 0x21, 0x22]

    private let originalCursor = CGEvent(source: nil)?.location ?? .zero

    private func measured(_ text: String) {
        print("MEASURED \(text)")
    }

    private func cursor() -> CGPoint { CGEvent(source: nil)?.location ?? .zero }

    private static func allDisplays() -> [CGDirectDisplayID: CGRect] {
        var ids = [CGDirectDisplayID](repeating: 0, count: 32)
        var count: UInt32 = 0
        guard CGGetOnlineDisplayList(UInt32(ids.count), &ids, &count) == .success else { return [:] }
        return Dictionary(uniqueKeysWithValues: ids.prefix(Int(count)).map { ($0, CGDisplayBounds($0)) })
    }

    /// A display goes a moment after it is destroyed, and the next test would take it for the user's.
    private func waitUntilOnly(_ displays: [CGDirectDisplayID: CGRect]) async throws {
        for _ in 0..<60 where Self.allDisplays().count != displays.count {
            try await Task.sleep(for: .milliseconds(50))
        }
        #expect(Self.allDisplays() == displays)
    }

    /// Movements the mouse or trackpad reported since the Mac started.
    private static func physicalMovements() -> UInt32 {
        CGEventSource.counterForEventType(.hidSystemState, eventType: .mouseMoved)
    }

    /// Runs `body` with a stage for a 900×600 window, which is gone afterwards however it ends.
    private func withStage(_ body: @MainActor (any WindowStage) async throws -> Void) async throws {
        let stage = try await VirtualDisplayStaging().makeStage(for: CGSize(width: 900, height: 600), slot: 0)
        do {
            try await body(stage)
        } catch {
            stage.close()
            throw error
        }
        stage.close()
    }

    /// Puts the test's window where a shared window goes.
    private func place(_ window: TestWindow, on stage: any WindowStage) {
        let primaryHeight = NSScreen.screens.first?.frame.height ?? 0
        let frame = stage.windowFrame
        window.window.setFrame(
            NSRect(x: frame.minX, y: primaryHeight - frame.maxY, width: frame.width, height: frame.height),
            display: true)
    }

    @Test("The display appears off a corner, stays out of the arrangement and leaves nothing behind")
    func stageComesAndGoes() async throws {
        let before = Self.allDisplays()
        let userDisplays = CGScreenDescriber.userDisplays()
        let movements = Self.physicalMovements()
        let start = cursor()
        let started = ContinuousClock.now
        try await withStage { stage in
            let bounds = CGDisplayBounds(stage.displayID)
            let wanted = DisplayCorner.bottomRight.origin(for: bounds.size, around: Array(before.values))
            measured("stage ready after \(ContinuousClock.now - started)")
            measured("stage at \(bounds), asked for \(String(describing: wanted))")
            measured("window area \(stage.windowFrame), pixels \(stage.size.pixels)")
            #expect(bounds.size == CGSize(width: stage.size.points.width, height: stage.size.points.height))
            #expect(CGDisplayCopyDisplayMode(stage.displayID)?.pixelWidth == stage.size.pixels.width)
            #expect(bounds.contains(stage.windowFrame))
            #expect(DisplayUnits.collides(stage.displayID, units: DisplayUnits.current()) == false)
            #expect(CGScreenDescriber.userDisplays() == userDisplays, "other computers never see it")
            for (id, frame) in before {
                #expect(CGDisplayBounds(id) == frame, "the user's displays did not move")
                let shared = bounds.intersection(frame)
                #expect(shared.isNull || shared.size == .zero, "only a corner touches display \(id)")
            }
        }
        try await waitUntilOnly(before)
        // Only a mouse nobody touched tells whether macOS moved the cursor.
        let touched = Self.physicalMovements() - movements
        measured("cursor from \(start) to \(cursor()), \(touched) movements of the mouse meanwhile")
        #expect(touched != 0 || cursor() == start)
    }

    /// The modes macOS lists for a display, also those it calls unusable for a desktop.
    private static func modes(of display: CGDirectDisplayID) -> [(points: DisplaySize, scale: Int, isUsable: Bool)] {
        let options = [kCGDisplayShowDuplicateLowResolutionModes: kCFBooleanTrue] as CFDictionary
        let modes = CGDisplayCopyAllDisplayModes(display, options) as? [CGDisplayMode] ?? []
        return modes.map {
            (
                DisplaySize(width: $0.width, height: $0.height), $0.pixelWidth / max($0.width, 1),
                $0.isUsableForDesktopGUI()
            )
        }
    }

    @Test("Every size a stage can have is offered as a mode, small ones included")
    func smallSizesAreOffered() async throws {
        let sizes = [(100, 100), (700, 1000), (100, 1010), (1024, 100), (2560, 1400)]
        let before = Self.allDisplays()
        let provider = CGVirtualDisplayProvider()
        var display: (any VirtualDisplayHandle)?
        for (width, height) in sizes {
            let size = StageSize(picture: CGSize(width: width, height: height))
            let configuration = try VirtualDisplayConfiguration.stage(size, slot: 0)
            let started = ContinuousClock.now
            if let display {
                try display.reconfigure(configuration)
            } else {
                display = try provider.createDisplay(configuration, spacerCount: 0)
            }
            let id = try #require(display).displayID
            var single: Duration?
            var wanted: (after: Duration, isUsable: Bool)?
            while ContinuousClock.now - started < .milliseconds(1500), wanted == nil {
                let modes = Self.modes(of: id)
                if single == nil, modes.contains(where: { $0.scale == 1 && $0.points == size.pixels }) {
                    single = ContinuousClock.now - started
                }
                if let mode = modes.first(where: { $0.scale == size.scale && $0.points == size.points }) {
                    wanted = (ContinuousClock.now - started, mode.isUsable)
                }
                try await Task.sleep(for: .milliseconds(10))
            }
            measured(
                "\(size.points) at \(size.scale)x: pixels listed after \(String(describing: single)), "
                    + "wanted mode \(String(describing: wanted))")
            if wanted == nil {
                measured(
                    "  listed instead: \(Self.modes(of: id).map { "\($0.points)@\($0.scale)\($0.isUsable ? "" : " unusable")" })"
                )
            }
            #expect(wanted?.isUsable == true, "\(size.points) at \(size.scale)x")
        }
        provider.destroyAll()
        try await waitUntilOnly(before)
    }

    @Test("The display takes other sizes in place, and its picture goes on")
    func stageChangesItsSize() async throws {
        let window = TestWindow()
        window.show()
        defer { window.close() }
        let before = Self.allDisplays()
        try await withStage { stage in
            // Half of a Full HD screen, a small window, and one too large for two pixels per point.
            for picture in [
                CGSize(width: 960, height: 1009), CGSize(width: 100, height: 100), CGSize(width: 2560, height: 1400),
            ] {
                let size = StageSize(picture: picture)
                let started = ContinuousClock.now
                try await stage.resize(to: size)
                measured("\(size.points) points at \(size.scale)x after \(ContinuousClock.now - started)")
                let bounds = CGDisplayBounds(stage.displayID)
                let wanted = DisplayCorner.bottomRight.origin(for: bounds.size, around: Array(before.values))
                measured("now at \(bounds), asked for \(String(describing: wanted)), window area \(stage.windowFrame)")
                #expect(bounds.size == CGSize(width: size.points.width, height: size.points.height))
                #expect(bounds.origin == wanted)
                #expect(CGDisplayCopyDisplayMode(stage.displayID)?.pixelWidth == size.pixels.width)
                #expect(DisplayUnits.collides(stage.displayID, units: DisplayUnits.current()) == false)
                for (id, frame) in before {
                    #expect(CGDisplayBounds(id) == frame, "the user's displays did not move")
                }
                guard CGPreflightScreenCaptureAccess() else { continue }
                place(window, on: stage)
                let frames = Locked<Int>(0)
                let failures = Locked<[WindowPipelineFailure]>([])
                let pipeline = WindowPipeline(
                    displayID: stage.displayID, size: size.pixels, captures: ScreenCaptureKitCaptureFactory(),
                    encoders: VideoToolboxEncoderFactory(), sink: { _ in frames.withLock { $0 += 1 } },
                    onFailure: { failure in failures.withLock { $0.append(failure) } })
                try await pipeline.start()
                try await Task.sleep(for: .milliseconds(300))
                await pipeline.stop()
                measured("\(frames.withLock { $0 }) frames, first after start within 300 ms")
                #expect(frames.withLock { $0 } > 0)
                #expect(failures.withLock { $0 }.isEmpty)
            }
        }
    }

    @Test("A click and keys reach a window on that display", arguments: [false, true])
    func inputReachesTheWindow(whileCaptured: Bool) async throws {
        let window = TestWindow()
        let injector = CGEventInjector()
        let capture = EventTapCapture()
        try capture.start(layout: .current())
        window.show()
        defer {
            injector.releaseAll()
            capture.stop()
            window.close()
            injector.placeCursor(at: originalCursor)
        }
        try await withStage { stage in
            place(window, on: stage)
            window.textView.string = ""
            let point = window.point(in: window.textView, at: NSPoint(x: 20, y: 20))
            for _ in 0..<40 where !window.isTopmost(at: point) {
                try await Task.sleep(for: .milliseconds(50))
            }
            // Without this a click would reach whatever is there.
            try #require(window.isTopmost(at: point), "The test window is not on the stage; nothing was sent")
            #expect(CGDisplayBounds(stage.displayID).contains(point))

            if whileCaptured {
                capture.setMode(.capture)
                try #require(capture.mode == .capture)
            }
            let heartbeat = Task { @MainActor in
                while !Task.isCancelled {
                    capture.heartbeat()
                    try await Task.sleep(for: Tunables.Input.captureHeartbeatInterval)
                }
            }
            defer {
                heartbeat.cancel()
                capture.setMode(.observe)
            }

            injector.button(.left, isDown: true, at: point)
            injector.button(.left, isDown: false, at: point)
            try await Task.sleep(for: .milliseconds(300))
            let focused = NSApp.isActive && window.window.isKeyWindow
            measured("captured \(whileCaptured): cursor \(cursor()) for \(point), focused \(focused)")
            // Without focus the keys would go to the app the user works in.
            try #require(focused, "The click did not focus the window; nothing was typed")
            for usage in Self.digits {
                injector.key(.keyboard(usage), .down)
                injector.key(.keyboard(usage), .up)
            }
            try await Task.sleep(for: .milliseconds(300))
            measured(
                "captured \(whileCaptured): typed \"\(window.textView.string)\", \(window.deliveredEvents) events, "
                    + "mode \(capture.mode)")
            #expect(window.textView.string == "12345")
            #expect(capture.mode == (whileCaptured ? .capture : .observe), "the capture went on")
        }
    }

    @Test(
        "The window's picture is captured and encoded, starting with a keyframe",
        .enabled(if: CGPreflightScreenCaptureAccess(), "Osdrop needs Screen Recording access"))
    func pictureOfTheWindow() async throws {
        let window = TestWindow()
        window.show()
        defer { window.close() }
        try await withStage { stage in
            place(window, on: stage)
            let frames = Locked<[(isKeyframe: Bool, bytes: Int)]>([])
            let failures = Locked<[WindowPipelineFailure]>([])
            let pipeline = WindowPipeline(
                displayID: stage.displayID, size: stage.size.pixels, captures: ScreenCaptureKitCaptureFactory(),
                encoders: VideoToolboxEncoderFactory(),
                sink: { frame in frames.withLock { $0.append((frame.isKeyframe, frame.data.count)) } },
                onFailure: { failure in failures.withLock { $0.append(failure) } })
            try await pipeline.start()
            for line in 0..<30 {
                window.textView.string += "let value\(line) = \(line)\n"
                try await Task.sleep(for: .milliseconds(33))
            }
            let moving = frames.withLock { $0 }
            pipeline.requestKeyframe()
            try await Task.sleep(for: .milliseconds(300))
            let all = frames.withLock { $0 }
            await pipeline.stop()
            measured(
                "\(moving.count) frames in 1 s of typing, first keyframe \(moving.first?.bytes ?? 0) bytes, "
                    + "largest other \(moving.dropFirst().map(\.bytes).max() ?? 0) bytes")
            #expect(failures.withLock { $0 }.isEmpty)
            #expect(moving.first?.isKeyframe == true)
            #expect(moving.count >= 10)
            #expect(all.last?.isKeyframe == true, "a still window answers a keyframe request")
        }
    }
}
