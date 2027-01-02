import AppKit

/// What happened to a window of another app while Osdrop follows it.
enum AppWindowChange: Sendable, Equatable {
    case title
    /// The app closed the window or quit.
    case closed
}

/// A window of another app. Frames are in global display coordinates, in points, y down.
@MainActor
protocol AppWindow: AnyObject {
    var title: String { get }
    var appName: String { get }
    var appIcon: NSImage? { get }
    /// Nil once the window is gone or its app does not answer.
    var frame: CGRect? { get }
    var isFullScreen: Bool { get }
    /// Moves and resizes the window; false when the app refused to move it. An app may keep another
    /// size (its own minimum, or steps of a character).
    func setFrame(_ frame: CGRect) -> Bool
    /// Moves the window without resizing it, quickly enough to follow the cursor.
    func move(to origin: CGPoint) -> Bool
    /// Brings the window in front, with its app.
    func raise()
    /// Calls `changed` until `stopFollowing`.
    func follow(_ changed: @escaping @MainActor (AppWindowChange) -> Void)
    func stopFollowing()
}

@MainActor
protocol AppWindowFinding: AnyObject {
    /// The window the user works in: the focused window of the app in front, or of the last one
    /// before Osdrop's own menu.
    func frontWindow() -> (any AppWindow)?
}
