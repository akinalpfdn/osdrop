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
        for _ in 0..<60 where Self.allDisplays().count != before.count {
            try await Task.sleep(for: .milliseconds(50))
        }
        #expect(Self.allDisplays() == before)
        // Only a mouse nobody touched tells whether macOS moved the cursor.
        let touched = Self.physicalMovements() - movements
        measured("cursor from \(start) to \(cursor()), \(touched) movements of the mouse meanwhile")
        #expect(touched != 0 || cursor() == start)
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
