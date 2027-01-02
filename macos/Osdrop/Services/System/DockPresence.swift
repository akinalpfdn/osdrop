import AppKit
import ImageIO
import UniformTypeIdentifiers

/// Osdrop lives in the menu bar; while it shows windows of other computers it is in the Dock and in
/// ⌘Tab as well, so the user finds them as they find any app's.
@MainActor
protocol DockPresenting: AnyObject {
    /// `icon`: the app's that the user works in; nil for Osdrop's own.
    func show(_ icon: NSImage?)
    func hide()
}

@MainActor
final class AppDock: DockPresenting {
    func show(_ icon: NSImage?) {
        if NSApp.activationPolicy() != .regular {
            NSApp.setActivationPolicy(.regular)
        }
        NSApp.applicationIconImage = icon
    }

    func hide() {
        NSApp.applicationIconImage = nil
        NSApp.setActivationPolicy(.accessory)
    }
}

/// App icons as they travel between computers.
enum AppIconImage {
    /// The icon as a PNG image no larger than core takes; nil when it cannot be drawn.
    static func png(_ icon: NSImage) -> Data? {
        Tunables.Windows.iconSides.lazy.compactMap { png(icon, side: $0) }
            .first { $0.count <= Tunables.Windows.iconBytes }
    }

    private static func png(_ icon: NSImage, side: Int) -> Data? {
        let bitmap = NSBitmapImageRep(
            bitmapDataPlanes: nil, pixelsWide: side, pixelsHigh: side, bitsPerSample: 8, samplesPerPixel: 4,
            hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)
        guard let bitmap, let context = NSGraphicsContext(bitmapImageRep: bitmap) else { return nil }
        NSGraphicsContext.saveGraphicsState()
        defer { NSGraphicsContext.restoreGraphicsState() }
        NSGraphicsContext.current = context
        context.imageInterpolation = .high
        icon.draw(in: CGRect(x: 0, y: 0, width: side, height: side))
        return bitmap.representation(using: .png, properties: [:])
    }

    /// Nil for anything but a PNG image of an icon's size: the bytes come from another computer.
    static func image(_ data: Data) -> NSImage? {
        let options = [kCGImageSourceTypeIdentifierHint: UTType.png.identifier] as CFDictionary
        guard let source = CGImageSourceCreateWithData(data as CFData, options),
            CGImageSourceGetType(source) as String? == UTType.png.identifier,
            let properties = CGImageSourceCopyPropertiesAtIndex(source, 0, nil) as? [CFString: Any],
            let width = properties[kCGImagePropertyPixelWidth] as? Int,
            let height = properties[kCGImagePropertyPixelHeight] as? Int,
            max(width, height) <= Tunables.ShownWindows.largestIconSide,
            let image = CGImageSourceCreateImageAtIndex(source, 0, nil)
        else { return nil }
        return NSImage(cgImage: image, size: CGSize(width: width, height: height))
    }
}
