import AppKit
import CoreBridge

/// Which cursor macOS shows now, whichever app chose it.
@MainActor
protocol CursorKindReading: AnyObject {
    /// Nil when it cannot be told.
    func current() -> WindowCursorKind?
}

/// Compares the system's cursor with the standard ones. An app's own cursor counts as an arrow.
@MainActor
final class SystemCursorKinds: CursorKindReading {
    private struct Look: Hashable {
        let hotSpot: CGPoint
        let image: Data
    }

    private static let standard: [(NSCursor, WindowCursorKind)] = [
        (.arrow, .arrow), (.iBeam, .text), (.pointingHand, .link), (.crosshair, .crosshair),
        (.operationNotAllowed, .notAllowed), (.resizeLeftRight, .resizeHorizontal), (.resizeLeft, .resizeHorizontal),
        (.resizeRight, .resizeHorizontal), (.resizeUpDown, .resizeVertical), (.resizeUp, .resizeVertical),
        (.resizeDown, .resizeVertical), (.openHand, .grab), (.closedHand, .grabbing),
    ]

    private lazy var kinds: [Look: WindowCursorKind] = {
        var kinds: [Look: WindowCursorKind] = [:]
        for (cursor, kind) in Self.standard {
            if let look = Self.look(of: cursor), kinds[look] == nil {
                kinds[look] = kind
            }
        }
        return kinds
    }()

    func current() -> WindowCursorKind? {
        guard let cursor = NSCursor.currentSystem, let look = Self.look(of: cursor) else { return nil }
        return kinds[look] ?? .arrow
    }

    private static func look(of cursor: NSCursor) -> Look? {
        cursor.image.tiffRepresentation.map { Look(hotSpot: cursor.hotSpot, image: $0) }
    }
}
