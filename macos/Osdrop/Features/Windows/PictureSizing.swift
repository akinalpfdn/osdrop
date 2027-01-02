import CoreBridge
import CoreGraphics

/// Where a picture goes in a view.
enum PictureFit {
    /// The largest rectangle with the picture's shape centred in the view, as the layer places it;
    /// empty for an empty picture or view.
    static func rect(of picture: CGSize, in view: CGSize) -> CGRect {
        guard picture.width > 0, picture.height > 0, view.width > 0, view.height > 0 else { return .zero }
        let scale = min(view.width / picture.width, view.height / picture.height)
        let size = CGSize(width: picture.width * scale, height: picture.height * scale)
        return CGRect(
            x: (view.width - size.width) / 2, y: (view.height - size.height) / 2, width: size.width, height: size.height
        )
    }
}

/// Keeps the window of another computer's window as large as that window is there, point for point.
/// The user's new size goes to the owner; the owner's app may take another one, which the window
/// here then follows.
struct PictureSizing {
    /// Sizes this close are the same: owners round to even points, and scaled pixels to whole ones.
    private static let tolerance: CGFloat = 1
    private static let sides: ClosedRange<CGFloat> = 1...8192  // the protocol's limits

    private var look: WindowLook
    private var isAsked = false
    /// The content's size as last settled or asked for.
    private var points = CGSize.zero

    init(_ look: WindowLook) { self.look = look }

    /// The size that shows the picture as large as on its own computer, made smaller, keeping its
    /// shape, to fit in `available`.
    func content(in available: CGSize) -> CGSize {
        let scale = CGFloat(max(look.scalePercent, 1)) / 100
        let size = CGSize(
            width: (CGFloat(look.pixelWidth) / scale).rounded(), height: (CGFloat(look.pixelHeight) / scale).rounded())
        guard size.width > available.width || size.height > available.height else { return size }
        let fitted = PictureFit.rect(of: size, in: available).size
        return CGSize(width: max(fitted.width.rounded(.down), 1), height: max(fitted.height.rounded(.down), 1))
    }

    /// The window has this content size on purpose of Osdrop: as opened, or as the owner said.
    mutating func settled(_ content: CGSize) {
        points = content
    }

    /// The user gave the window this content size: the size to ask the owner for, or nil when it is
    /// no other one.
    mutating func resized(_ content: CGSize) -> CGSize? {
        guard content.width > 0, content.height > 0 else { return nil }
        let wanted = CGSize(width: Self.side(content.width), height: Self.side(content.height))
        guard abs(wanted.width - points.width) > Self.tolerance || abs(wanted.height - points.height) > Self.tolerance
        else { return nil }
        points = wanted
        isAsked = true
        return wanted
    }

    /// The owner told the window's look: whether the window should take its size, because the
    /// picture has another one or this answers a size asked for.
    mutating func follows(_ new: WindowLook) -> Bool {
        let isNew =
            new.pixelWidth != look.pixelWidth || new.pixelHeight != look.pixelHeight
            || new.scalePercent != look.scalePercent
        defer {
            look = new
            isAsked = false
        }
        return isAsked || isNew
    }

    private static func side(_ length: CGFloat) -> CGFloat {
        min(max(length.rounded(), sides.lowerBound), sides.upperBound)
    }
}
