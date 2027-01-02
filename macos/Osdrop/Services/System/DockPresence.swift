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

/// App icons as other computers send them.
enum ReceivedIcon {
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
