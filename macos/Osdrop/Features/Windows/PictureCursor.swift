import AppKit
import CoreBridge

extension WindowCursorKind {
    /// This Mac's cursor of the kind. macOS has none for moving and, for apps, none for waiting.
    @MainActor var cursor: NSCursor {
        switch self {
        case .hidden: Self.clear
        case .arrow, .wait: .arrow
        case .text: .iBeam
        case .link: .pointingHand
        case .crosshair: .crosshair
        case .notAllowed: .operationNotAllowed
        case .resizeHorizontal: .resizeLeftRight
        case .resizeVertical: .resizeUpDown
        case .resizeDiagonalDown: Self.diagonal(.topLeft)
        case .resizeDiagonalUp: Self.diagonal(.topRight)
        case .move, .grab: .openHand
        case .grabbing: .closedHand
        }
    }

    /// Hiding the cursor instead would have to be undone in step on every way out.
    @MainActor private static let clear = NSCursor(
        image: NSImage(size: CGSize(width: 1, height: 1), flipped: false) { _ in true }, hotSpot: .zero)

    private enum Corner {
        case topLeft, topRight
    }

    /// macOS 15 was the first to offer them.
    @MainActor private static func diagonal(_ corner: Corner) -> NSCursor {
        guard #available(macOS 15, *) else { return .crosshair }
        return .frameResize(position: corner == .topLeft ? .topLeft : .topRight, directions: .all)
    }
}
