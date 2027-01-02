import AppKit
import CoreBridge
import CoreVideo

@testable import Osdrop

/// For fakes of the whole mesh in tests that show no windows.
protocol ShowingNoWindows: ShownWindowDriving {}

extension ShowingNoWindows {
    var shownWindowEvents: AsyncStream<ShownWindowEvent> { AsyncStream { _ in } }
    var windowFrames: WindowFrameFeed { WindowFrameFeed() }
    func windowDragStarted(_ window: ShownWindowID) {}
    func returnWindow(_ window: ShownWindowID, _ reason: ShownWindowReturn) {}
    func requestWindowKeyframe(_ window: ShownWindowID) {}
    func setWindowPresence(_ window: ShownWindowID, _ presence: WindowPresence) {}
    func windowInput(_ window: ShownWindowID, _ input: ControlInput, ageMicroseconds age: UInt64) {}
    func resizeWindow(_ window: ShownWindowID, width: Int, height: Int) {}
}

/// What a shown window asks of the mesh, and the events a test sends it.
final class FakeShownMesh: ShownWindowDriving, @unchecked Sendable {
    enum Call: Equatable {
        case giveBack(ShownWindowID, ShownWindowReturn)
        case keyframe(ShownWindowID)
        case presence(ShownWindowID, WindowPresence)
        case input(ShownWindowID, ControlInput)
        case resize(ShownWindowID, width: Int, height: Int)
        case dragStarted(ShownWindowID)
        case dragStopped
    }

    let shownWindowEvents = AsyncStream<ShownWindowEvent> { _ in }
    let windowFrames = WindowFrameFeed()
    private let recorded = Locked<[Call]>([])
    var calls: [Call] { recorded.withLock { $0 } }
    private func record(_ call: Call) { recorded.withLock { $0.append(call) } }

    func windowDragStarted(_ window: ShownWindowID) { record(.dragStarted(window)) }
    func windowDragStopped() { record(.dragStopped) }
    func returnWindow(_ window: ShownWindowID, _ reason: ShownWindowReturn) { record(.giveBack(window, reason)) }
    func requestWindowKeyframe(_ window: ShownWindowID) { record(.keyframe(window)) }
    func setWindowPresence(_ window: ShownWindowID, _ presence: WindowPresence) { record(.presence(window, presence)) }
    func windowInput(_ window: ShownWindowID, _ input: ControlInput, ageMicroseconds age: UInt64) {
        record(.input(window, input))
    }
    func resizeWindow(_ window: ShownWindowID, width: Int, height: Int) {
        record(.resize(window, width: width, height: height))
    }
}

/// Counts what it is given.
final class FakeSink: FrameSink {
    private let shown = Locked<[UInt64]>([])
    var times: [UInt64] { shown.withLock { $0 } }
    func enqueue(_ frame: DecodedFrame) { shown.withLock { $0.append(frame.captureTimeMicroseconds) } }
}

@MainActor
final class FakePictureWindow: PictureWindowing {
    nonisolated let sink: any FrameSink = FakeSink()
    let appName: String
    let link: PictureWindowLink
    private(set) var look: WindowLook
    private(set) var cursor: WindowCursorKind?
    private(set) var isShown = false
    private(set) var activations = 0
    private(set) var isVanished = false
    /// Where its title bar was put, and how it is held.
    private(set) var holds: [CGPoint] = []
    private(set) var grab: CGFloat?
    let number: CGWindowID

    init(_ look: WindowLook, appName: String, link: PictureWindowLink, number: CGWindowID) {
        self.number = number
        self.look = look
        self.appName = appName
        self.link = link
    }
    var shownTimes: [UInt64] { (sink as? FakeSink)?.times ?? [] }
    func show() { isShown = true }
    func activate() { activations += 1 }
    func setLook(_ look: WindowLook) { self.look = look }
    func setCursor(_ kind: WindowCursorKind) { cursor = kind }
    func hold(at cursor: CGPoint, grab: CGFloat) {
        holds.append(cursor)
        self.grab = grab
    }
    func vanish() { isVanished = true }
    func close() { isShown = false }
}

/// Decodes every frame to a small buffer; an empty one fails.
struct FakeDecoders: VideoDecoderMaking {
    private final class Decoder: VideoDecoding {
        private let output: DecoderOutput
        init(output: @escaping DecoderOutput) { self.output = output }
        func decode(_ frame: WindowFrame) {
            var buffer: CVPixelBuffer?
            CVPixelBufferCreate(nil, 2, 2, kCVPixelFormatType_32BGRA, nil, &buffer)
            guard let buffer, !frame.data.isEmpty else {
                output(.failure(.invalidData))
                return
            }
            output(
                .success(
                    DecodedFrame(pixelBuffer: buffer, captureTimeMicroseconds: frame.captureTimeMicroseconds)))
        }
        func invalidate() {}
    }
    func makeDecoder(output: @escaping DecoderOutput) -> any VideoDecoding { Decoder(output: output) }
}

@MainActor
final class FakeDock: DockPresenting {
    private(set) var isShown = false
    private(set) var icon: NSImage?
    func show(_ icon: NSImage?) {
        isShown = true
        self.icon = icon
    }
    func hide() {
        isShown = false
        icon = nil
    }
}

/// The windows a controller opened, in order.
@MainActor
final class FakePictureWindows {
    private(set) var all: [FakePictureWindow] = []
    func make(_ look: WindowLook, _ appName: String, _ link: PictureWindowLink) -> any PictureWindowing {
        let window = FakePictureWindow(look, appName: appName, link: link, number: CGWindowID(50 + all.count))
        all.append(window)
        return window
    }
}

extension ShownWindowServices {
    @MainActor
    static func fake(
        windows: FakePictureWindows = FakePictureWindows(), dock: FakeDock = FakeDock(),
        drags: FakeDragWatcher = FakeDragWatcher(), cursor: @escaping @MainActor @Sendable () -> CGPoint = { .zero }
    ) -> ShownWindowServices {
        ShownWindowServices(
            makeWindow: { windows.make($0, $1, $2) }, decoders: FakeDecoders(), makeDock: { dock },
            drags: ShownWindowDragServices(
                makeWatcher: { drags }, cursorLocation: cursor,
                displays: { [CGRect(x: 0, y: 0, width: 1470, height: 956)] }))
    }
}
