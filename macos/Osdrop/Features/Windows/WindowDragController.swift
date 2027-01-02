import CoreBridge
import CoreGraphics

/// What dragging windows across needs from the system.
struct WindowDragServices: Sendable {
    let makeWatcher: @MainActor @Sendable () -> any WindowDragWatching
    /// Where the system cursor is, in global display points.
    let cursorLocation: @MainActor @Sendable () -> CGPoint
    /// After the button is released: how long until a window's place is final.
    var settle = Tunables.Windows.moveSettle
}

/// Windows of this Mac that the user drags across an edge by their title bar, and that come back
/// the same way (docs/PROTOCOL.md, "Window drags"). Core says when the cursor carried a window
/// away: its move ends here and it is sent. A window dragged back is put under the cursor and
/// follows it until the button is released; no app sees a press for that, since the place under the
/// cursor may be a tab or a button.
@MainActor
final class WindowDragController {
    /// A window on its way to another computer.
    struct Carried {
        let window: any AppWindow
        /// Where it goes when it is brought back.
        let original: CGRect
        /// Where the button holds it, as a share of its width from the left.
        let grab: CGFloat
    }

    /// Sends a window to a computer; set once by the owner.
    var send: (@MainActor (Carried, DeviceID) async -> Void)?

    private let mesh: any WindowDriving
    private let services: WindowDragServices
    private let displays: @MainActor () -> [CGRect]
    /// Releases the left button that moves a window at a point, whoever holds it.
    private let releaseMove: @MainActor (CGPoint) async -> Void
    private let watcher: any WindowDragWatching
    /// The button that brought a window here is still down.
    private var isHeld = false
    private var following: Carried?
    private let follower: CursorFollower

    init(
        mesh: any WindowDriving, services: WindowDragServices, displays: @escaping @MainActor () -> [CGRect],
        releaseMove: @escaping @MainActor (CGPoint) async -> Void
    ) {
        self.mesh = mesh
        self.services = services
        self.displays = displays
        self.releaseMove = releaseMove
        follower = CursorFollower(cursor: services.cursorLocation)
        watcher = services.makeWatcher()
        watcher.onChange = { [weak self] moving in self?.moveChanged(moving) }
    }

    /// Whether a connected computer shows this Mac's windows: moves are watched only then.
    func setActive(_ active: Bool) {
        if active {
            watcher.start()
        } else {
            watcher.stop()
        }
    }

    func stop() {
        watcher.stop()
        held(false)
    }

    private func moveChanged(_ moving: Bool) {
        guard following == nil else { return }  // Osdrop moves it
        if moving {
            mesh.windowDragStarted()
        } else {
            mesh.windowDragStopped()
        }
    }

    // MARK: - Away

    /// The cursor carried the moved window to `device`. Which window that is is settled at once:
    /// what ends its move may be the next event.
    func taken(to device: DeviceID) {
        if let carried = following {
            endFollowing()
            Task { await self.send?(carried, device) }
            return
        }
        let moved = watcher.current
        Task { await self.release(moved, for: device) }
    }

    private func release(_ moved: MovedWindow?, for device: DeviceID) async {
        await releaseMove(EdgeRelease.point(near: services.cursorLocation(), on: displays()))
        try? await Task.sleep(for: services.settle)  // not cancelled: the window must not stay behind
        guard let moved, let window = watcher.window(of: moved) else {
            Log.windows.error("A dragged window was not found; it stays")
            return
        }
        await send?(Carried(window: window, original: moved.original, grab: moved.grab), device)
    }

    // MARK: - Back

    func held(_ held: Bool) {
        isHeld = held
        if !held, following != nil {
            endFollowing()
            mesh.windowDragStopped()
        }
    }

    /// Where a window of this size goes that was dragged back, held at `grab`.
    func landing(_ size: CGSize, grab: CGFloat) -> CGRect {
        CGRect(origin: HeldWindow.origin(under: services.cursorLocation(), width: size.width, grab: grab), size: size)
    }

    /// A window dragged back is in its landing place: it follows the cursor while it is held.
    func landed(_ carried: Carried) {
        guard isHeld else { return }
        endFollowing()
        following = carried
        mesh.windowDragStarted()  // it may leave again
        follower.start { cursor in
            let width = carried.original.width
            _ = carried.window.move(to: HeldWindow.origin(under: cursor, width: width, grab: carried.grab))
        }
    }

    private func endFollowing() {
        follower.stop()
        following = nil
    }
}
