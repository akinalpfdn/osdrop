import Foundation
import OsdropCore

/// How a window shared with another computer looks (docs/PROTOCOL.md "Shared windows").
public struct WindowLook: Sendable, Equatable {
    /// The encoded picture: even, 2 to 8192.
    public var pixelWidth: UInt16
    public var pixelHeight: UInt16
    /// Pixels per point, times 100.
    public var scalePercent: UInt16
    /// Up to 255 bytes of UTF-8 without control characters.
    public var title: String

    public init(pixelWidth: UInt16, pixelHeight: UInt16, scalePercent: UInt16, title: String) {
        self.pixelWidth = pixelWidth
        self.pixelHeight = pixelHeight
        self.scalePercent = scalePercent
        self.title = title
    }

    func withRaw<Result>(_ body: (UnsafePointer<osdrop_window_look>) -> Result) -> Result {
        title.withCString { title in
            var raw = osdrop_window_look(
                pixel_width: pixelWidth, pixel_height: pixelHeight, scale_percent: scalePercent, title: title)
            return body(&raw)
        }
    }
}

/// One encoded frame of a shared window: an H.264 access unit in Annex B form.
public struct WindowFrame: Sendable, Equatable {
    /// Keyframes carry SPS and PPS.
    public let data: Data
    public let isKeyframe: Bool
    /// On core's clock (`std::chrono::steady_clock`).
    public let captureTimeMicroseconds: UInt64

    public init(data: Data, isKeyframe: Bool, captureTimeMicroseconds: UInt64) {
        self.data = data
        self.isKeyframe = isKeyframe
        self.captureTimeMicroseconds = captureTimeMicroseconds
    }
}

/// Why this computer ends a window it shares.
public enum WindowCloseReason: Sendable, Equatable {
    case broughtBack
    case appClosed
    /// Its picture could not be captured or encoded.
    case failed

    var raw: osdrop_window_close_reason {
        switch self {
        case .broughtBack: OSDROP_WINDOW_BROUGHT_BACK
        case .appClosed: OSDROP_WINDOW_APP_CLOSED
        case .failed: OSDROP_WINDOW_CLOSE_FAILED
        }
    }
}

/// Why the other computer gave a shared window back.
public enum WindowReturnReason: Sendable, Equatable {
    case closedByUser
    case notPermitted
    /// It cannot show the picture.
    case failed
    /// It shows as many windows as it can.
    case busy
    /// Its user dragged it back, holding it at `grab` thousandths of its width from the left.
    case dragged(grab: Int)
    /// Its session ended.
    case disconnected

    init(_ raw: UInt8, grab: UInt16) {
        switch UInt32(raw) {
        case OSDROP_WINDOW_CLOSED_BY_USER.rawValue: self = .closedByUser
        case OSDROP_WINDOW_NOT_PERMITTED.rawValue: self = .notPermitted
        case OSDROP_WINDOW_BUSY.rawValue: self = .busy
        case OSDROP_WINDOW_DRAGGED.rawValue: self = .dragged(grab: Int(grab))
        case 0: self = .disconnected
        default: self = .failed
        }
    }
}

/// The cursor an app shows over a shared window; each computer draws its own.
public enum WindowCursorKind: UInt8, Sendable, CaseIterable {
    case hidden = 0
    case arrow, text, link, crosshair, notAllowed
    case resizeHorizontal, resizeVertical
    /// Between top left and bottom right, and between bottom left and top right.
    case resizeDiagonalDown, resizeDiagonalUp
    case move, grab, grabbing, wait
}

/// What happens to the windows this computer shares, by their ID.
public enum WindowEvent: Sendable, Equatable {
    /// The window came back: put it on this computer's own screen again.
    case returned(UInt32, WindowReturnReason)
    /// Encode the window's current picture as a keyframe, also when it did not change.
    case keyframeNeeded(UInt32)
    /// The other computer's cursor is over the picture; the window has its keyboard.
    case presence(UInt32, hovered: Bool, keyboard: Bool)
    /// Input to inject into the window. Positions are in 1/16 pixel of its picture, and every key
    /// and button that goes down comes up again, however the window ends.
    case input(UInt32, ControlInput)
    /// The other computer's user gave the window this size, in points of its whole picture.
    case resize(UInt32, width: Int, height: Int)
    /// The cursor carried the window that `windowDragStarted` reported to `device`: end its move,
    /// which includes releasing the left button, and share it with `device`.
    case taken(by: DeviceID)
    /// The cursor came here with a window that is on its way, its button still down (true); the
    /// button went up or the cursor left again (false).
    case held(Bool)
}

extension Mesh {
    /// The cursor the app shows over a shared window; core sends it when it changes.
    public func setWindowCursor(_ id: UInt32, _ kind: WindowCursorKind) throws(CoreError) {
        try check(withHandle { osdrop_mesh_set_window_cursor($0, id, osdrop_cursor_kind(UInt32(kind.rawValue))) })
    }

    /// The icon of a shared window's app, once after sharing it: a PNG image of at most 32768 bytes
    /// and 256 pixels a side, otherwise `.valueOutOfRange`.
    public func setWindowIcon(_ id: UInt32, png: Data) throws(CoreError) {
        try check(
            png.withUnsafeBytes { bytes in
                withHandle {
                    osdrop_mesh_set_window_icon($0, id, bytes.bindMemory(to: UInt8.self).baseAddress, bytes.count)
                }
            })
    }

    /// Shows a window of this computer on the connected member `device`: the window's ID.
    /// `.unsupportedVersion` when its Osdrop is too old, `.notPermitted` when it does not take this
    /// computer's windows, `.peerBusy` when this computer shares as many as it can. `grab`: where
    /// the user holds a window dragged there, in thousandths of its width from the left.
    public func shareWindow(
        _ look: WindowLook, appName: String, grab: Int?, with device: DeviceID
    ) throws(CoreError) -> UInt32 {
        var id: UInt32 = 0
        let permille = grab.map { [UInt16(clamping: $0)] }  // C takes a pointer, or none
        try check(
            look.withRaw { look in
                withHandle { osdrop_mesh_share_window($0, device.bytes, look, appName, permille, &id) }
            })
        return id
    }

    /// The held left button moves a window of this computer: `.taken` says when the cursor carried
    /// it to another one.
    public func windowDragStarted() throws(CoreError) {
        try check(withHandle { osdrop_mesh_window_drag_started($0, nil, 0) })
    }

    public func windowDragStopped() throws(CoreError) {
        try check(withHandle { osdrop_mesh_window_drag_stopped($0) })
    }

    /// The window's size, scale or title changed; `.notFound` once it is not shared any more.
    public func updateWindow(_ id: UInt32, _ look: WindowLook) throws(CoreError) {
        try check(look.withRaw { look in withHandle { osdrop_mesh_update_window($0, id, look) } })
    }

    /// Sends the window's next frame. Returns at once, from any thread; a frame of a window that is
    /// not shared any more is dropped.
    public func sendWindowFrame(_ id: UInt32, _ frame: WindowFrame) throws(CoreError) {
        try check(
            frame.data.withUnsafeBytes { bytes in
                var raw = osdrop_video_frame(
                    data: bytes.bindMemory(to: UInt8.self).baseAddress, size: bytes.count,
                    capture_time_us: frame.captureTimeMicroseconds, keyframe: frame.isKeyframe ? 1 : 0,
                    codec_config: frame.isKeyframe ? 1 : 0)
                return withHandle { osdrop_mesh_send_window_frame($0, id, &raw) }
            })
    }

    public func closeWindow(_ id: UInt32, _ reason: WindowCloseReason) throws(CoreError) {
        try check(withHandle { osdrop_mesh_close_window($0, id, reason.raw) })
    }
}
