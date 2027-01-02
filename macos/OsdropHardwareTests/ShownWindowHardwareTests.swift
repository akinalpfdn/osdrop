import AppKit
import ApplicationServices
import CoreBridge
import CoreMedia
import CoreVideo
import ScreenCaptureKit
import Testing

@testable import Osdrop

/// A window of another computer as macOS really shows it (DEVPLAN Phase 26): whether its picture
/// lands on the display pixel for pixel, and what reaches it from the mouse and keyboard. Runs only
/// through the `OsdropHardware` scheme; nobody may touch the mouse or keyboard meanwhile.
///
/// Every test prints what it measured on lines starting with "MEASURED".
@MainActor
@Suite(
    "A window of another computer on real hardware", .serialized,
    .enabled(if: AXIsProcessTrusted(), "Osdrop needs Accessibility access"))
struct ShownWindowHardwareTests {
    @MainActor
    private final class Log {
        var inputs: [ControlInput] = []
        var presences: [WindowPresence] = []
        var sizes: [CGSize] = []
        var closes = 0
    }

    private static let look = WindowLook(pixelWidth: 1200, pixelHeight: 800, scalePercent: 200, title: "Osdrop test")

    private func measured(_ text: String) {
        print("MEASURED \(text)")
    }

    private func makeWindow(_ log: Log) -> PictureWindow {
        PictureWindow(
            Self.look, appName: "Test",
            link: PictureWindowLink(
                presence: { log.presences.append($0) }, input: { input, _ in log.inputs.append(input) },
                resize: { log.sizes.append($0) }, close: { log.closes += 1 }, used: {}))
    }

    /// Columns one pixel wide, black and white in turn: blurred, they become one grey.
    private func stripes() throws -> CVPixelBuffer {
        let buffer = try makeBuffer()
        CVPixelBufferLockBaseAddress(buffer, [])
        defer { CVPixelBufferUnlockBaseAddress(buffer, []) }
        let luma = try #require(CVPixelBufferGetBaseAddressOfPlane(buffer, 0))
        let stride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0)
        for row in 0..<CVPixelBufferGetHeightOfPlane(buffer, 0) {
            for column in 0..<CVPixelBufferGetWidthOfPlane(buffer, 0) {
                luma.storeBytes(of: column % 2 == 0 ? 235 : 16, toByteOffset: row * stride + column, as: UInt8.self)
            }
        }
        let chroma = try #require(CVPixelBufferGetBaseAddressOfPlane(buffer, 1))
        memset(chroma, 128, CVPixelBufferGetBytesPerRowOfPlane(buffer, 1) * CVPixelBufferGetHeightOfPlane(buffer, 1))
        return buffer
    }

    private func makeBuffer() throws -> CVPixelBuffer {
        var buffer: CVPixelBuffer?
        CVPixelBufferCreate(
            nil, Int(Self.look.pixelWidth), Int(Self.look.pixelHeight), kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
            [kCVPixelBufferIOSurfacePropertiesKey: [:]] as CFDictionary, &buffer)
        return try #require(buffer)
    }

    private func encoded(_ buffer: CVPixelBuffer) throws -> WindowFrame {
        let result = Locked<Result<EncodedFrame, VideoEncoderError>?>(nil)
        let encoder = try VideoToolboxEncoder(
            EncoderConfiguration(
                width: Int(Self.look.pixelWidth), height: Int(Self.look.pixelHeight), frameRate: 60,
                bitrateKbps: 80_000)
        ) { output in result.withLock { $0 = output } }
        try encoder.encode(buffer, presentationTime: CMTime(value: 1, timescale: 60), forceKeyframe: true)
        encoder.flush()
        encoder.invalidate()
        let frame = try #require(result.withLock { $0 }).get()
        return WindowFrame(data: frame.data, isKeyframe: true, captureTimeMicroseconds: 1)
    }

    /// The brightness of neighbouring pixels across the middle of the window, as macOS shows it.
    private func shownRow(of window: NSWindow) async throws -> [Int] {
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
        let listed = try #require(content.windows.first { $0.windowID == CGWindowID(window.windowNumber) })
        let configuration = SCStreamConfiguration()
        let scale = window.backingScaleFactor
        configuration.width = Int(window.frame.width * scale)
        configuration.height = Int(window.frame.height * scale)
        configuration.ignoreShadowsSingleWindow = true
        configuration.showsCursor = false
        let image = try await SCScreenshotManager.captureImage(
            contentFilter: SCContentFilter(desktopIndependentWindow: listed), configuration: configuration)
        let bitmap = NSBitmapImageRep(cgImage: image)
        return (0..<40).map { offset in
            let color = bitmap.colorAt(x: image.width / 2 + offset, y: image.height / 2)
            return Int((color?.usingColorSpace(.deviceRGB)?.greenComponent ?? 0) * 255)
        }
    }

    @Test(
        "A picture from another computer is shown pixel for pixel on a Retina display",
        .enabled(if: CGPreflightScreenCaptureAccess(), "needs Screen Recording access"))
    func isSharp() async throws {
        let window = makeWindow(Log())
        defer { window.close() }
        let picture = ShownPicture(
            decoders: VideoToolboxDecoderFactory(), sink: window.sink, keyframeNeeded: {}, failed: {})
        window.show()
        picture.decode(try encoded(try stripes()))
        try await Task.sleep(for: .milliseconds(600))
        let row = try await shownRow(of: window.window)
        let contrast = zip(row, row.dropFirst()).map { abs($0 - $1) }.min() ?? 0
        measured("scale \(window.window.backingScaleFactor), least contrast of neighbours \(contrast) of 255: \(row)")
        if window.window.backingScaleFactor == 2 {
            #expect(contrast > 150)
        }
        picture.stop()
    }

    @Test("The mouse and keyboard reach the window, ⌘ shortcuts whole, and ⌘Q closes only it")
    func takesInput() async throws {
        let home = CGEventInjector.currentCursorLocation()
        let log = Log()
        let window = makeWindow(log)
        let dock = AppDock()
        let injector = CGEventInjector()
        dock.show(nil)
        defer {
            injector.releaseAll()
            window.close()
            dock.hide()
            injector.placeCursor(at: home)
        }
        window.show()
        try await Task.sleep(for: .milliseconds(400))
        measured(
            "opened without the keyboard: \(!window.window.isKeyWindow), policy \(NSApp.activationPolicy().rawValue)")
        #expect(!window.window.isKeyWindow)

        let frame = window.window.frame
        let height = try #require(NSScreen.screens.first).frame.height
        let middle = CGPoint(x: frame.midX, y: height - frame.midY)
        let front = WindowServerDragWatcher.listedWindows().first { $0.frame.contains(middle) }
        try #require(front?.id == CGWindowID(window.window.windowNumber), "the test's window is not in front")
        window.setCursor(.text)
        injector.moveCursor(to: CGPoint(x: middle.x - 4, y: middle.y))
        injector.moveCursor(to: middle)
        try await Task.sleep(for: .milliseconds(200))
        measured("hovered \(log.presences.map(\.hovered)), moves \(log.inputs.count) before it was clicked")
        #expect(log.presences.last?.hovered == true)
        injector.button(.left, isDown: true, at: middle)
        injector.button(.left, isDown: false, at: middle)
        try await Task.sleep(for: .milliseconds(500))
        let clicks = log.inputs.filter { if case .button = $0 { true } else { false } }
        measured(
            "after a click: key \(window.window.isKeyWindow), active \(NSApp.isActive), buttons \(clicks.count), "
                + "cursor \(String(describing: SystemCursorKinds().current()))")
        #expect(clicks.count == 2, "the click that brings it up is the app's too")
        // Never a key into another app.
        try #require(NSApp.isActive && window.window.isKeyWindow, "the window did not get the keyboard")
        #expect(SystemCursorKinds().current() == .text)

        log.inputs.removeAll()
        let command = HIDKey.keyboard(0xE3)
        for (key, action) in [(4, KeyAction.down), (4, .up)] { injector.key(.keyboard(UInt16(key)), action) }
        injector.key(command, .down)
        injector.key(.keyboard(0x1A), .down)  // ⌘W, which would close a window of the Mac
        injector.key(.keyboard(0x1A), .up)
        injector.key(command, .up)
        try await Task.sleep(for: .milliseconds(400))
        measured("keys: \(log.inputs)")
        let expected: [ControlInput] = [(4, 1), (4, 2), (0xE3, 1), (0x1A, 1), (0x1A, 2), (0xE3, 2)].map {
            .key(page: 7, usage: $0.0, action: $0.1)
        }
        #expect(log.inputs == expected)
        #expect(log.closes == 0)

        try #require(NSApp.isActive && window.window.isKeyWindow)
        injector.key(command, .down)
        injector.key(.keyboard(0x14), .down)
        injector.key(.keyboard(0x14), .up)
        injector.key(command, .up)
        try await Task.sleep(for: .milliseconds(300))
        measured("after ⌘Q: asked to close \(log.closes) time(s)")
        #expect(log.closes == 1)

        window.window.zoom(nil)
        try await Task.sleep(for: .seconds(1))
        measured("zoomed to \(window.window.frame.size): asked for \(log.sizes)")
        #expect(log.sizes.count == 1)
    }
}
