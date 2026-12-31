import CoreGraphics

/// Where the display of a shared window goes: diagonally off a corner of the desktop. It touches the
/// other displays in one point only, so the user's cursor does not wander onto a screen nobody
/// sees, and the desktop's edges stay free for crossing to other computers.
enum DisplayCorner: Int, CaseIterable, Sendable {
    case bottomRight, bottomLeft, topRight, topLeft

    /// The origin of a display of `size` off this corner of `displays` (global coordinates, y down).
    func origin(for size: CGSize, around displays: [CGRect]) -> CGPoint? {
        let isRight = self == .bottomRight || self == .topRight
        let isBottom = self == .bottomRight || self == .bottomLeft
        // The outermost display on that side: nothing lies beyond its edge, so nothing overlaps.
        // Of several with the same edge, the one furthest towards the corner.
        let outermost = displays.max { lhs, rhs in
            let (left, right) = isRight ? (lhs.maxX, rhs.maxX) : (-lhs.minX, -rhs.minX)
            if left != right { return left < right }
            return isBottom ? lhs.maxY < rhs.maxY : -lhs.minY < -rhs.minY
        }
        guard let outermost else { return nil }
        return CGPoint(
            x: isRight ? outermost.maxX : outermost.minX - size.width,
            y: isBottom ? outermost.maxY : outermost.minY - size.height)
    }

    /// Moves `display` until it goes; macOS may still adjust the place.
    @MainActor
    static func place(_ display: CGDirectDisplayID, at origin: CGPoint) throws(VirtualDisplayError) {
        var config: CGDisplayConfigRef?
        let begin = CGBeginDisplayConfiguration(&config)
        guard begin == .success, let config else { throw .reconfigurationFailed(begin.rawValue) }
        let configure = CGConfigureDisplayOrigin(
            config, display, Int32(origin.x.rounded()), Int32(origin.y.rounded()))
        guard configure == .success else {
            CGCancelDisplayConfiguration(config)
            throw .reconfigurationFailed(configure.rawValue)
        }
        let complete = CGCompleteDisplayConfiguration(config, .forSession)
        guard complete == .success else { throw .reconfigurationFailed(complete.rawValue) }
    }
}
