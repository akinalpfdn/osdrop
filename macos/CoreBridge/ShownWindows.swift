import Foundation
import OsdropCore

/// A window another member shows on this computer. `id` is its owner's own number for it.
public struct ShownWindowID: Hashable, Sendable {
    public let owner: DeviceID
    public let id: UInt32

    public init(owner: DeviceID, id: UInt32) {
        self.owner = owner
        self.id = id
    }
}

/// What happens to the windows other members show here. Their frames come through
/// `Mesh.windowFrames`.
public enum ShownWindowEvent: Sendable, Equatable {
    /// `grab`: the user dragged it here and holds it, in thousandths of its width from the left.
    case opened(ShownWindowID, WindowLook, appName: String, grab: Int?)
    /// Its size, scale or title changed, or this answers a size asked for and nothing did.
    case updated(ShownWindowID, WindowLook)
    /// Its owner ended it, or is gone. Not sent for `returnWindow`.
    case closed(ShownWindowID)
    case cursor(ShownWindowID, WindowCursorKind)
    /// The app's icon: a PNG image from another computer, of at most 256 pixels a side by its own
    /// account.
    case icon(ShownWindowID, Data)
    /// The cursor carried the window that `windowDragStarted` reported back to its owner: end its
    /// move, which includes releasing the left button, and return it as dragged.
    case taken(ShownWindowID)
    /// The cursor came here with a window that is on its way, its button still down (true); the
    /// button went up or the cursor left again (false).
    case held(Bool)
}

/// Why this computer gives a shown window back.
public enum ShownWindowReturn: Sendable, Equatable {
    case closedByUser
    /// It cannot show the picture.
    case failed
    /// The user dragged it back, holding it at `grab` thousandths of its width from the left.
    case dragged(grab: Int)

    var raw: osdrop_window_return_reason {
        switch self {
        case .closedByUser: OSDROP_WINDOW_CLOSED_BY_USER
        case .failed: OSDROP_WINDOW_RETURN_FAILED
        case .dragged: OSDROP_WINDOW_DRAGGED
        }
    }

    var grab: UInt16 {
        if case .dragged(let grab) = self { UInt16(clamping: min(grab, 1_000)) } else { 0 }
    }
}

/// What a shown window has of this computer's input.
public struct WindowPresence: Sendable, Equatable {
    /// The cursor is over the picture, or a button pressed there is held.
    public var hovered: Bool
    public var keyboard: Bool
    /// Held as the window got the keyboard: bits 0 to 7 for HID usages 0xE0 to 0xE7.
    public var modifiers: UInt8
    public var capsLock: Bool

    public init(hovered: Bool, keyboard: Bool, modifiers: UInt8 = 0, capsLock: Bool = false) {
        self.hovered = hovered
        self.keyboard = keyboard
        self.modifiers = modifiers
        self.capsLock = capsLock
    }
}

/// Hands the frames of shown windows on from core's own thread, so that a busy main thread does
/// not hold the picture up.
public final class WindowFrameFeed: @unchecked Sendable {  // its state is guarded by `lock`
    private enum Outlet {
        /// Nobody takes the frames yet, and whether some came already.
        case waiting(missed: Bool)
        case connected(@Sendable (WindowFrame) -> Void)
    }

    private let lock = NSLock()
    private var outlets: [ShownWindowID: Outlet] = [:]

    public init() {}

    /// Calls `sink` with each following frame, on core's thread; it must return quickly. True when
    /// frames were missed, and with them perhaps the keyframe: ask for one then.
    public func connect(_ window: ShownWindowID, _ sink: @escaping @Sendable (WindowFrame) -> Void) -> Bool {
        lock.withLock {
            guard case .waiting(let missed) = outlets[window] else { return false }  // it ended meanwhile
            outlets[window] = .connected(sink)
            return missed
        }
    }

    public func opened(_ window: ShownWindowID) {
        lock.withLock { outlets[window] = .waiting(missed: false) }
    }

    public func ended(_ window: ShownWindowID) {
        lock.withLock { outlets[window] = nil }
    }

    public func deliver(_ frame: WindowFrame, of window: ShownWindowID) {
        let sink: (@Sendable (WindowFrame) -> Void)? = lock.withLock {
            switch outlets[window] {
            case .connected(let sink): return sink
            case .waiting:
                outlets[window] = .waiting(missed: true)
                return nil
            case nil: return nil
            }
        }
        sink?(frame)
    }
}

extension WindowLook {
    init(_ raw: osdrop_window_look) {
        self.init(
            pixelWidth: raw.pixel_width, pixelHeight: raw.pixel_height, scalePercent: raw.scale_percent,
            title: raw.title.map { String(cString: $0) } ?? "")
    }
}

extension WindowFrame {
    init(_ raw: osdrop_video_frame) {
        self.init(
            data: raw.data.map { Data(bytes: $0, count: raw.size) } ?? Data(), isKeyframe: raw.keyframe == 1,
            captureTimeMicroseconds: raw.capture_time_us)
    }
}

extension Mesh {
    /// Gives a shown window back to its owner; `.notFound` when it ended already.
    public func returnWindow(_ window: ShownWindowID, _ reason: ShownWindowReturn) throws(CoreError) {
        windowFrames.ended(window)
        try check(withHandle { osdrop_mesh_return_window($0, window.owner.bytes, window.id, reason.raw, reason.grab) })
    }

    /// The held left button moves a shown window: `.taken` says when the cursor carried it back to
    /// its owner. `windowDragStopped` ends this as for a window of this computer.
    public func windowDragStarted(_ window: ShownWindowID) throws(CoreError) {
        try check(withHandle { osdrop_mesh_window_drag_started($0, window.owner.bytes, window.id) })
    }

    /// The decoder lost its place: no frame is delivered until the keyframe this asks for.
    public func requestWindowKeyframe(_ window: ShownWindowID) throws(CoreError) {
        try check(withHandle { osdrop_mesh_request_window_keyframe($0, window.owner.bytes, window.id) })
    }

    /// The window got or lost the cursor or the keyboard, or Caps Lock changed. This and the next
    /// two return at once, from any thread, and do nothing for a window that ended.
    public func setWindowPresence(_ window: ShownWindowID, _ presence: WindowPresence) throws(CoreError) {
        var raw = osdrop_window_presence(
            hovered: presence.hovered ? 1 : 0, keyboard: presence.keyboard ? 1 : 0, modifiers: presence.modifiers,
            caps_lock: presence.capsLock ? 1 : 0)
        try check(withHandle { osdrop_mesh_set_window_presence($0, window.owner.bytes, window.id, &raw) })
    }

    /// Input in the window, `age` microseconds old. Positions are in 1/16 pixel of its picture.
    public func windowInput(
        _ window: ShownWindowID, _ input: ControlInput, ageMicroseconds age: UInt64
    ) throws(CoreError) {
        var raw = input.raw
        try check(withHandle { osdrop_mesh_window_input($0, window.owner.bytes, window.id, &raw, age) })
    }

    /// The user gave the window this size, in points of its owner, 1 to 8192 a side. `.updated`
    /// answers with the size it gets.
    public func resizeWindow(_ window: ShownWindowID, width: Int, height: Int) throws(CoreError) {
        let size = (UInt16(clamping: width), UInt16(clamping: height))
        try check(withHandle { osdrop_mesh_resize_window($0, window.owner.bytes, window.id, size.0, size.1) })
    }
}
