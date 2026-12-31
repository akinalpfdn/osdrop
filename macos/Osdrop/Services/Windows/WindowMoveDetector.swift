import CoreGraphics

/// A window of another app as the window server lists it.
struct ListedWindow: Equatable {
    let id: CGWindowID
    let process: pid_t
    /// In global display coordinates, y down.
    let frame: CGRect
}

/// A window the held left button moves by its title bar.
struct MovedWindow: Equatable {
    let id: CGWindowID
    let process: pid_t
    /// Where it was as the button went down.
    let original: CGRect
    /// Where the button holds it, as a share of its width from the left.
    let grab: CGFloat
}

/// Tells a window being moved from every other use of the left button: the window under the press
/// changes its place and keeps its size. Resizing changes both, a drag of files neither, and a tab
/// torn off becomes a window of its own that was not under the press.
struct WindowMoveDetector {
    private enum State {
        case idle
        /// The button is down over a window that has not moved; nil over none.
        case pressed(ListedWindow?, cursor: CGPoint, last: CGRect)
        case moving(MovedWindow)
    }

    private var state = State.idle

    /// One look at the mouse. `windowAt` finds the window in front under a point and `frameOf`
    /// reads where a window is now; both ask the window server, so they are called only when needed.
    mutating func check(
        isLeftDown: Bool, cursor: CGPoint, windowAt: (CGPoint) -> ListedWindow?, frameOf: (CGWindowID) -> CGRect?
    ) -> MovedWindow? {
        guard isLeftDown else {
            state = .idle
            return nil
        }
        switch state {
        case .idle:
            let window = windowAt(cursor)
            state = .pressed(window, cursor: cursor, last: window?.frame ?? .zero)
            return nil
        case .moving(let moved):
            return moved
        case .pressed(let window, let pressedAt, let last):
            guard let window, cursor != pressedAt, let frame = frameOf(window.id), frame != last else { return nil }
            guard frame.origin != last.origin, frame.size == last.size, window.frame.width > 0 else {
                state = .pressed(window, cursor: pressedAt, last: frame)
                return nil
            }
            let grab = (pressedAt.x - window.frame.minX) / window.frame.width
            let moved = MovedWindow(
                id: window.id, process: window.process, original: window.frame, grab: min(max(grab, 0), 1))
            state = .moving(moved)
            return moved
        }
    }
}
