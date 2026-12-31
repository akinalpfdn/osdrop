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
    private var follower: Task<Void, Never>?

    init(
        mesh: any WindowDriving, services: WindowDragServices, displays: @escaping @MainActor () -> [CGRect],
        releaseMove: @escaping @MainActor (CGPoint) async -> Void
    ) {
        self.mesh = mesh
        self.services = services
        self.displays = displays
        self.releaseMove = releaseMove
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
        await releaseMove(insideOfEdge(services.cursorLocation()))
        try? await Task.sleep(for: services.settle)  // not cancelled: the window must not stay behind
        guard let moved, let window = watcher.window(of: moved) else {
            Log.windows.error("A dragged window was not found; it stays")
            return
        }
        await send?(Carried(window: window, original: moved.original, grab: moved.grab), device)
    }

    /// Away from the edge the cursor left through: released there, macOS would tile the window.
    private func insideOfEdge(_ point: CGPoint) -> CGPoint {
        let display = displays().first { $0.insetBy(dx: -1, dy: -1).contains(point) }
        guard let display else { return point }
        let distance = Tunables.Windows.tilingDistance
        let area = display.insetBy(dx: min(distance, display.width / 2), dy: min(distance, display.height / 2))
        return CGPoint(
            x: min(max(point.x, area.minX), area.maxX), y: min(max(point.y, area.minY), area.maxY))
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
        let cursor = services.cursorLocation()
        return CGRect(
            x: (cursor.x - grab * size.width).rounded(), y: (cursor.y - Tunables.Windows.titleBarGrab).rounded(),
            width: size.width, height: size.height)
    }

    /// A window dragged back is in its landing place: it follows the cursor while it is held.
    func landed(_ carried: Carried) {
        guard isHeld else { return }
        endFollowing()
        following = carried
        mesh.windowDragStarted()  // it may leave again
        follower = Task { [weak self] in
            var last: CGPoint?
            while !Task.isCancelled, let self {
                let size = carried.original.size
                let origin = landing(size, grab: carried.grab).origin
                if origin != last {
                    last = origin
                    _ = carried.window.move(to: origin)
                }
                try? await Task.sleep(for: Tunables.Windows.followInterval)  // cancelled when it is let go
            }
        }
    }

    private func endFollowing() {
        follower?.cancel()
        follower = nil
        following = nil
    }
}
