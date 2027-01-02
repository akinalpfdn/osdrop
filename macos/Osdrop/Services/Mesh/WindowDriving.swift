import CoreBridge
import Foundation

/// Sharing this Mac's windows, as the app drives it (docs/PROTOCOL.md "Shared windows").
protocol WindowDriving: Sendable {
    var windowEvents: AsyncStream<WindowEvent> { get }
    /// `grab`: where the user holds a window dragged there, in thousandths of its width.
    func shareWindow(
        _ look: WindowLook, appName: String, grab: Int?, with device: DeviceID
    ) async throws(CoreError)
        -> UInt32
    /// The held left button moves a window of this Mac, or no longer does. Both return at once.
    func windowDragStarted()
    func windowDragStopped()
    func updateWindow(_ id: UInt32, _ look: WindowLook) async throws(CoreError)
    /// Returns at once, from any thread, so an encoder never waits.
    func sendWindowFrame(_ id: UInt32, _ frame: WindowFrame)
    /// The cursor the app shows over the window; core sends it only when it changed.
    func setWindowCursor(_ id: UInt32, _ kind: WindowCursorKind) async throws(CoreError)
    /// The icon of the window's app, a PNG image (`AppIconImage`).
    func setWindowIcon(_ id: UInt32, png: Data) async throws(CoreError)
    func closeWindow(_ id: UInt32, _ reason: WindowCloseReason) async throws(CoreError)
}

/// Windows of other computers on this Mac, as the app drives them. The commands return at once and
/// do nothing for a window that ended.
protocol ShownWindowDriving: Sendable {
    var shownWindowEvents: AsyncStream<ShownWindowEvent> { get }
    var windowFrames: WindowFrameFeed { get }
    /// The held left button moves the window, or no longer does.
    func windowDragStarted(_ window: ShownWindowID)
    func windowDragStopped()
    func returnWindow(_ window: ShownWindowID, _ reason: ShownWindowReturn)
    func requestWindowKeyframe(_ window: ShownWindowID)
    func setWindowPresence(_ window: ShownWindowID, _ presence: WindowPresence)
    /// `age`: how long ago it happened.
    func windowInput(_ window: ShownWindowID, _ input: ControlInput, ageMicroseconds age: UInt64)
    /// In points of the window's owner.
    func resizeWindow(_ window: ShownWindowID, width: Int, height: Int)
}
