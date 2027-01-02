import CoreBridge
import CoreGraphics

/// What dragging shown windows needs from the system.
struct ShownWindowDragServices: Sendable {
    /// Watches Osdrop's own windows.
    let makeWatcher: @MainActor @Sendable () -> any WindowDragWatching
    /// Where the system cursor is, in global display points.
    let cursorLocation: @MainActor @Sendable () -> CGPoint
    /// The frames of the displays the user sees.
    let displays: @MainActor @Sendable () -> [CGRect]
}

/// Windows of other computers that the user drags here, and back to their owner, by their title bar
/// (docs/PROTOCOL.md, "Window drags"). One that comes follows the cursor until its button goes up;
/// one that the user moves is reported, and core says when the cursor carried it home.
@MainActor
final class ShownWindowDrags {
    /// The shown window with a number of the window server; set once by the owner.
    var find: (@MainActor (CGWindowID) -> ShownWindowID?)?

    private let mesh: any ShownWindowDriving
    private let services: ShownWindowDragServices
    /// Releases the left button that moves a window at a point, whoever holds it.
    private let releaseMove: @MainActor (CGPoint) async -> Void
    private let watcher: any WindowDragWatching
    private let follower: CursorFollower
    /// The button that brought a window here is still down.
    private var isHeld = false
    /// The window that is moved, and where the button holds it, as a share of its width.
    private var moved: (id: ShownWindowID, grab: CGFloat)?
    private var isFollowing = false

    init(
        mesh: any ShownWindowDriving, services: ShownWindowDragServices,
        releaseMove: @escaping @MainActor (CGPoint) async -> Void
    ) {
        self.mesh = mesh
        self.services = services
        self.releaseMove = releaseMove
        watcher = services.makeWatcher()
        follower = CursorFollower(cursor: services.cursorLocation)
        watcher.onChange = { [weak self] moving in self?.moveChanged(moving) }
    }

    /// Whether windows are shown: moves are watched only then.
    func setActive(_ active: Bool) {
        if active {
            watcher.start()
        } else {
            watcher.stop()
        }
    }

    private func moveChanged(_ moving: Bool) {
        guard !isFollowing else { return }  // Osdrop moves it
        if moving, let window = watcher.current, let id = find?(window.id) {
            moved = (id, window.grab)
            mesh.windowDragStarted(id)
        } else {
            stopMove()
        }
    }

    private func stopMove() {
        guard moved != nil else { return }
        follower.stop()
        isFollowing = false
        moved = nil
        mesh.windowDragStopped()
    }

    // MARK: - Here

    func held(_ held: Bool) {
        isHeld = held
        if !held, isFollowing {
            stopMove()
        }
    }

    /// A window that was dragged here is open: its title bar goes under the cursor, and stays there
    /// while it is held.
    func landed(_ id: ShownWindowID, _ window: any PictureWindowing, grab: CGFloat) {
        window.hold(at: services.cursorLocation(), grab: grab)
        guard isHeld else { return }
        moved = (id, grab)
        isFollowing = true
        mesh.windowDragStarted(id)  // it may leave again
        follower.start { [weak window] cursor in window?.hold(at: cursor, grab: grab) }
    }

    // MARK: - Away

    /// The cursor carried the window home: where it was held, in thousandths of its width, and what
    /// ends its move here; nil when it is not moved any more.
    func take(_ id: ShownWindowID) -> (grab: Int, endMove: @MainActor () async -> Void)? {
        guard let moved, moved.id == id else { return nil }
        let wasFollowing = isFollowing
        follower.stop()
        isFollowing = false
        self.moved = nil
        let point = EdgeRelease.point(near: services.cursorLocation(), on: services.displays())
        return (
            Int((moved.grab * 1_000).rounded()),
            { [releaseMove] in
                if !wasFollowing {  // otherwise nothing is pressed here
                    await releaseMove(point)
                }
            }
        )
    }

    /// The window closed, perhaps while it was moved.
    func closed(_ id: ShownWindowID) {
        if moved?.id == id {
            stopMove()
        }
    }
}
