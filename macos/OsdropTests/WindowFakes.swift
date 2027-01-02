import AppKit
import CoreBridge
import CoreMedia
import CoreVideo
import Foundation

@testable import Osdrop

/// A window that remembers where it was put.
@MainActor
final class FakeWindow: AppWindow {
    static let original = CGRect(x: 100, y: 80, width: 900, height: 600)

    var title = "main.swift"
    let appName = "Editor"
    var appIcon: NSImage?
    var frame: CGRect? = FakeWindow.original
    var isFullScreen = false
    var refusesToMove = false
    /// The app's own limits.
    var smallest = CGSize.zero
    var largest = CGSize(width: 10_000, height: 10_000)
    private(set) var raises = 0
    private(set) var changed: (@MainActor (AppWindowChange) -> Void)?

    func setFrame(_ frame: CGRect) -> Bool {
        guard !refusesToMove else { return false }
        self.frame = CGRect(
            origin: frame.origin,
            size: CGSize(
                width: min(max(frame.width, smallest.width), largest.width),
                height: min(max(frame.height, smallest.height), largest.height)))
        return true
    }
    func move(to origin: CGPoint) -> Bool {
        frame?.origin = origin
        return !refusesToMove
    }
    func raise() { raises += 1 }
    func follow(_ changed: @escaping @MainActor (AppWindowChange) -> Void) { self.changed = changed }
    func stopFollowing() { changed = nil }
}

@MainActor
final class FakeWindowFinder: AppWindowFinding {
    var window: FakeWindow? = FakeWindow()
    func frontWindow() -> (any AppWindow)? { window }
}

@MainActor
final class FakeStage: WindowStage {
    let displayID: CGDirectDisplayID
    private(set) var size: StageSize
    private(set) var resizes = 0
    var resizeError: VirtualDisplayError?
    /// Runs while the display changes its size, as something else on the main actor could.
    var whileResizing: (() -> Void)?
    var windowFrame: CGRect {
        CGRect(
            x: 1470, y: 981, width: size.points.width, height: size.points.height - Tunables.Windows.menuBarHeight)
    }
    var frame: CGRect { CGRect(x: 1470, y: 951, width: size.points.width, height: size.points.height) }
    private let onClose: () -> Void

    init(displayID: CGDirectDisplayID, size: StageSize, onClose: @escaping () -> Void) {
        self.displayID = displayID
        self.size = size
        self.onClose = onClose
    }
    func resize(to size: StageSize) async throws(VirtualDisplayError) {
        resizes += 1
        await Task.yield()
        whileResizing?()
        if let resizeError { throw resizeError }
        self.size = size
    }
    func close() { onClose() }
}

@MainActor
final class FakeStaging: WindowStaging {
    private(set) var slots: [Int] = []
    private(set) var open: Set<CGDirectDisplayID> = []
    private(set) var stages: [FakeStage] = []
    var error: VirtualDisplayError?
    /// Runs while the stage is being made, as something else on the main actor could.
    var whileMaking: (() -> Void)?
    /// Runs when a stage closes, before its display is gone.
    var onClose: (() -> Void)?

    func makeStage(for window: CGSize, slot: Int) async throws(VirtualDisplayError) -> any WindowStage {
        await Task.yield()
        whileMaking?()
        if let error { throw error }
        slots.append(slot)
        let id = CGDirectDisplayID(100 + slots.count)
        open.insert(id)
        let stage = FakeStage(displayID: id, size: StageSize(window: window)) { [self] in
            onClose?()
            open.remove(id)
        }
        stages.append(stage)
        return stage
    }
}

@MainActor
final class FakeRecordingPermission: ScreenRecordingPermissionChecking {
    var isGranted = true
    private(set) var requests = 0
    func request() { requests += 1 }
}

/// Captures that tests feed by hand.
final class FakeCaptures: ScreenCaptureMaking, @unchecked Sendable {
    final class Capture: ScreenCapturing, @unchecked Sendable {
        private let queue: DispatchQueue
        private let output: ScreenCaptureOutput
        private let error: ScreenCaptureError?
        private let lock = NSLock()
        private var ended = false

        init(queue: DispatchQueue, error: ScreenCaptureError?, output: @escaping ScreenCaptureOutput) {
            self.queue = queue
            self.error = error
            self.output = output
        }
        var isStopped: Bool { lock.withLock { ended } }
        func start() async throws(ScreenCaptureError) { if let error { throw error } }
        func stop() async { lock.withLock { ended = true } }
        func send(_ event: ScreenCaptureEvent) { queue.sync { output(event) } }
    }

    private let lock = NSLock()
    private var made: [Capture] = []
    private var configured: [ScreenCaptureConfiguration] = []
    private var failure: ScreenCaptureError?

    var captures: [Capture] { lock.withLock { made } }
    var configurations: [ScreenCaptureConfiguration] { lock.withLock { configured } }
    func fail(with error: ScreenCaptureError) { lock.withLock { failure = error } }

    func makeCapture(
        _ configuration: ScreenCaptureConfiguration, queue: DispatchQueue, output: @escaping ScreenCaptureOutput
    ) -> any ScreenCapturing {
        lock.withLock {
            let capture = Capture(queue: queue, error: failure, output: output)
            made.append(capture)
            configured.append(configuration)
            return capture
        }
    }
}

/// Encoders that hand every buffer straight back as a frame of one byte.
struct FakeEncoders: VideoEncoderMaking {
    private final class Encoder: VideoEncoding {
        private let output: EncoderOutput
        init(output: @escaping EncoderOutput) { self.output = output }
        func encode(
            _ pixelBuffer: CVPixelBuffer, presentationTime: CMTime, forceKeyframe: Bool
        ) throws(VideoEncoderError) {
            output(
                .success(
                    EncodedFrame(
                        data: Data([1]), isKeyframe: forceKeyframe,
                        captureTimeMicroseconds: UInt64(max(presentationTime.seconds, 0) * 1_000_000))))
        }
        func flush() {}
        func invalidate() {}
    }

    func makeEncoder(
        _ configuration: EncoderConfiguration, output: @escaping EncoderOutput
    ) throws(VideoEncoderError) -> any VideoEncoding { Encoder(output: output) }
}

final class FakeWindowMesh: WindowDriving, @unchecked Sendable {
    enum Call: Equatable {
        case share(WindowLook, appName: String, grab: Int?, DeviceID)
        case dragStarted
        case dragStopped
        case update(UInt32, WindowLook)
        case close(UInt32, WindowCloseReason)
        case icon(UInt32, Data)
    }

    let windowEvents: AsyncStream<WindowEvent>
    private let continuation: AsyncStream<WindowEvent>.Continuation
    private var cursorKinds: [WindowCursorKind] = []

    init() {
        (windowEvents, continuation) = AsyncStream.makeStream(of: WindowEvent.self)
    }
    func send(_ event: WindowEvent) { continuation.yield(event) }
    var cursors: [WindowCursorKind] { lock.withLock { cursorKinds } }
    func setWindowCursor(_ id: UInt32, _ kind: WindowCursorKind) async throws(CoreError) {
        lock.withLock { cursorKinds.append(kind) }
    }

    private let lock = NSLock()
    private var recorded: [Call] = []
    private var sent: [(id: UInt32, frame: WindowFrame)] = []
    private var lastID: UInt32 = 0
    private var error: CoreError?
    private var beforeReturning: (@Sendable (UInt32) async -> Void)?

    var calls: [Call] { lock.withLock { recorded } }
    var frames: [(id: UInt32, frame: WindowFrame)] { lock.withLock { sent } }
    func fail(with error: CoreError?) { lock.withLock { self.error = error } }
    /// Runs after core shared the window and before the app hears its ID.
    func beforeReturning(_ work: @escaping @Sendable (UInt32) async -> Void) {
        lock.withLock { beforeReturning = work }
    }

    func windowDragStarted() { lock.withLock { recorded.append(.dragStarted) } }
    func windowDragStopped() { lock.withLock { recorded.append(.dragStopped) } }
    func shareWindow(
        _ look: WindowLook, appName: String, grab: Int?, with device: DeviceID
    ) async throws(CoreError) -> UInt32 {
        let (id, error, work) = lock.withLock {
            recorded.append(.share(look, appName: appName, grab: grab, device))
            lastID += 1
            return (lastID, self.error, beforeReturning)
        }
        if let error { throw error }
        await work?(id)
        return id
    }
    func updateWindow(_ id: UInt32, _ look: WindowLook) async throws(CoreError) {
        lock.withLock { recorded.append(.update(id, look)) }
    }
    func setWindowIcon(_ id: UInt32, png: Data) async throws(CoreError) {
        lock.withLock { recorded.append(.icon(id, png)) }
    }
    func sendWindowFrame(_ id: UInt32, _ frame: WindowFrame) { lock.withLock { sent.append((id, frame)) } }
    func closeWindow(_ id: UInt32, _ reason: WindowCloseReason) async throws(CoreError) {
        lock.withLock { recorded.append(.close(id, reason)) }
    }
}

@MainActor
final class FakeLocalInput: LocalInputWatching {
    private(set) var used: (@MainActor () -> Void)?
    func start(_ used: @escaping @MainActor () -> Void) { self.used = used }
    func stop() { used = nil }
}

@MainActor
final class FakeCursorKinds: CursorKindReading {
    var kind: WindowCursorKind? = .arrow
    func current() -> WindowCursorKind? { kind }
}

/// What a shared window's input does to this Mac, in memory.
@MainActor
final class WindowInputFixture {
    static let home = CGPoint(x: 300, y: 200)
    let injector = FakeInjector()
    let capsLock = FakeCapsLock()
    let localInput = FakeLocalInput()
    let cursorKinds = FakeCursorKinds()
    var now = ContinuousClock.now
    /// Where this Mac's cursor is.
    var cursor = WindowInputFixture.home
    private(set) lazy var input = WindowInput(
        injector: injector, capsLock: capsLock, localInput: localInput, cursorLocation: { [unowned self] in cursor },
        now: { [unowned self] in now })
}

/// Moves of windows that tests make up.
@MainActor
final class FakeDragWatcher: WindowDragWatching {
    static let moved = MovedWindow(id: 7, process: 1, original: FakeWindow.original, grab: 0.25)
    var onChange: ((Bool) -> Void)?
    private(set) var current: MovedWindow?
    private(set) var isRunning = false
    var window: FakeWindow? = FakeWindow()
    func start() { isRunning = true }
    func stop() { isRunning = false }
    func window(of moved: MovedWindow) -> (any AppWindow)? { window }
    func move(_ moved: MovedWindow?) {
        current = moved
        onChange?(moved != nil)
    }
}

extension WindowServices {
    @MainActor
    static func fake(
        finder: FakeWindowFinder = FakeWindowFinder(), staging: FakeStaging = FakeStaging(),
        permission: FakeRecordingPermission = FakeRecordingPermission(), trusted: Bool = true,
        captures: FakeCaptures = FakeCaptures(), input: WindowInputFixture = WindowInputFixture(),
        drags: FakeDragWatcher = FakeDragWatcher()
    ) -> WindowServices {
        WindowServices(
            makeFinder: { finder }, makeStaging: { staging }, makePermission: { permission }, isTrusted: { trusted },
            displays: { [CGRect(x: 0, y: 0, width: 1470, height: 956)] }, captures: captures,
            encoders: FakeEncoders(), makeInput: { input.input }, makeCursorKinds: { input.cursorKinds },
            drags: WindowDragServices(
                makeWatcher: { drags }, cursorLocation: { input.cursor }, settle: .zero))
    }
}
