import CoreBridge
import CoreGraphics

/// Applies the other computer's input to a shared window on its stage. The Mac has one cursor, so
/// it is borrowed: it goes to the stage while the other computer's cursor is over the picture, and
/// back to where it was afterwards. Someone who uses this Mac's own mouse meanwhile gets it back at
/// once, and the other computer waits until they stop.
@MainActor
final class WindowInput {
    /// Where a window's picture is on this Mac.
    struct Target {
        let window: any AppWindow
        /// The stage's display, in global display coordinates.
        let frame: CGRect
        /// Pixels of the picture per point.
        let scale: Int
    }

    private let injector: any InputInjecting
    private let capsLock: any CapsLockControlling
    private let localInput: any LocalInputWatching
    private let cursorLocation: () -> CGPoint
    private let now: () -> ContinuousClock.Instant
    /// Where the cursor goes back to, while it is borrowed.
    private var home: CGPoint?
    /// The display of the window in use.
    private var stage = CGRect.null
    private var localUntil: ContinuousClock.Instant?

    init(
        injector: any InputInjecting, capsLock: any CapsLockControlling, localInput: any LocalInputWatching,
        cursorLocation: @escaping () -> CGPoint, now: @escaping () -> ContinuousClock.Instant = { .now }
    ) {
        self.injector = injector
        self.capsLock = capsLock
        self.localInput = localInput
        self.cursorLocation = cursorLocation
        self.now = now
    }

    /// Whether the cursor is over a shared window now.
    var isBorrowed: Bool { home != nil }

    func presence(hovered: Bool, keyboard: Bool, on target: Target) {
        guard hovered || keyboard else {
            end()
            return
        }
        stage = target.frame
        if home == nil {
            home = cursorLocation()
            localInput.start { [weak self] in self?.usedLocally() }
        }
        if keyboard, !isPaused {
            target.window.raise()  // the Mac's keyboard focus goes where the other computer's is
        }
    }

    func apply(_ input: ControlInput, to target: Target) {
        guard home != nil, !isPaused else { return }
        switch input {
        case .capsLock(let on):
            if capsLock.isOn != on {
                capsLock.set(on)
            }
        case .key:
            Injection.apply(input, to: injector)
        case .pointer(let position, _):
            injector.moveCursor(to: Self.point(position, on: target))
        case .button(let button, let isDown, let clickCount, let position):
            injector.button(
                MouseButton(number: Int(button)), isDown: isDown, at: Self.point(position, on: target),
                clickCount: Int(clickCount))
        case .scroll(let stroke, let position):
            let point = Self.point(position, on: target)
            if point != injector.cursorLocation {
                injector.moveCursor(to: point)
            }
            injector.scroll(ControlScroll.delta(stroke))
        }
    }

    /// Releases everything and gives the cursor back; also when the window goes. `keepingCursor`
    /// after the cursor came to this Mac by itself, with the window it dragged back.
    func end(keepingCursor: Bool = false) {
        guard let home else { return }
        localInput.stop()
        injector.releaseAll()
        if !isPaused, !keepingCursor {
            injector.placeCursor(at: home)
        }
        self.home = nil
        localUntil = nil
    }

    private var isPaused: Bool { localUntil.map { now() < $0 } ?? false }

    private func usedLocally() {
        guard let home else { return }
        if !isPaused {
            Log.windows.info("This Mac's own input took over from a shared window")
            injector.releaseAll()
        }
        let cursor = cursorLocation()
        if stage.contains(cursor) {
            injector.placeCursor(at: home)
        } else {
            self.home = cursor  // the user has it: it comes back to where they left it
        }
        localUntil = now() + Tunables.Windows.localInputPause
    }

    /// A position in the picture as a point on the stage. The display's last point stays on it:
    /// beyond the edge macOS would put the cursor on another display.
    static func point(_ position: CoordPoint, on target: Target) -> CGPoint {
        let units = ControlCoordinates.scale * Double(target.scale)
        let frame = target.frame
        return CGPoint(
            x: min(max(frame.minX + Double(position.x) / units, frame.minX), frame.maxX - 1),
            y: min(max(frame.minY + Double(position.y) / units, frame.minY), frame.maxY - 1))
    }
}
