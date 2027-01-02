import CoreGraphics

/// Keeps a window under the cursor while the button that brought it from another computer is held.
/// Nothing is pressed here: no app hears of it.
@MainActor
final class CursorFollower {
    private let cursor: @MainActor () -> CGPoint
    private var task: Task<Void, Never>?

    init(cursor: @escaping @MainActor () -> CGPoint) {
        self.cursor = cursor
    }

    deinit { task?.cancel() }

    /// Calls `move` with the cursor's place, in global display points, now and when it changes.
    func start(_ move: @escaping @MainActor (CGPoint) -> Void) {
        stop()
        task = Task { [weak self] in
            var last: CGPoint?
            while !Task.isCancelled, let now = self?.cursor() {
                if now != last {
                    last = now
                    move(now)
                }
                try? await Task.sleep(for: Tunables.Windows.followInterval)  // cancelled when it is let go
            }
        }
    }

    func stop() {
        task?.cancel()
        task = nil
    }
}

enum HeldWindow {
    /// The top left corner of a window whose title bar is under the cursor, held at `grab` of its
    /// width from the left; in global display points, y down.
    static func origin(under cursor: CGPoint, width: CGFloat, grab: CGFloat) -> CGPoint {
        CGPoint(
            x: (cursor.x - grab * width).rounded(), y: (cursor.y - Tunables.Windows.titleBarGrab).rounded())
    }
}

enum EdgeRelease {
    /// Where a window held at an edge is let go: away from it, or macOS would tile the window.
    static func point(near cursor: CGPoint, on displays: [CGRect]) -> CGPoint {
        guard let display = displays.first(where: { $0.insetBy(dx: -1, dy: -1).contains(cursor) }) else {
            return cursor
        }
        let distance = Tunables.Windows.tilingDistance
        let area = display.insetBy(dx: min(distance, display.width / 2), dy: min(distance, display.height / 2))
        return CGPoint(
            x: min(max(cursor.x, area.minX), area.maxX), y: min(max(cursor.y, area.minY), area.maxY))
    }
}
