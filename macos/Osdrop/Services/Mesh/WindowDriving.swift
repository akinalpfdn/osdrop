import CoreBridge

/// Sharing this Mac's windows, as the app drives it (docs/PROTOCOL.md "Shared windows").
protocol WindowDriving: Sendable {
    var windowEvents: AsyncStream<WindowEvent> { get }
    func shareWindow(_ look: WindowLook, appName: String, with device: DeviceID) async throws(CoreError) -> UInt32
    func updateWindow(_ id: UInt32, _ look: WindowLook) async throws(CoreError)
    /// Returns at once, from any thread, so an encoder never waits.
    func sendWindowFrame(_ id: UInt32, _ frame: WindowFrame)
    /// The cursor the app shows over the window; core sends it only when it changed.
    func setWindowCursor(_ id: UInt32, _ kind: WindowCursorKind) async throws(CoreError)
    func closeWindow(_ id: UInt32, _ reason: WindowCloseReason) async throws(CoreError)
}
