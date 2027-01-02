import AppKit
import SwiftUI

/// The single source of visual values. Views use these tokens and never literal values.
enum Theme {
    enum Spacing {
        static let small: CGFloat = 4
        static let medium: CGFloat = 8
        static let large: CGFloat = 12
        static let section: CGFloat = 16
        static let extraLarge: CGFloat = 20
    }

    enum Typography {
        static let title = Font.headline
        static let body = Font.body
        static let caption = Font.caption
        static let monospaced = Font.system(.caption, design: .monospaced)
        static let rowTitle = Font.body
        static let windowTitle = Font.title2.weight(.semibold)
        static let symbol = Font.title3
        /// The six-digit pairing code, large enough to compare across the desk.
        static let pairingCode = Font.system(size: 34, weight: .semibold, design: .monospaced)
    }

    enum Colors {
        static let secondary = Color.secondary
        static let warning = Color.orange
        static let positive = Color.green
        static let inactive = Color.secondary
        static let error = Color(nsColor: .systemRed)
    }

    enum Size {
        static let menuWidth: CGFloat = 320
        static let developerWindowWidth: CGFloat = 520
        static let pairingWindowWidth: CGFloat = 340
        /// The window showing copied files on their way from another computer.
        static let fetchWindowWidth: CGFloat = 300
        static let transfersWindowWidth: CGFloat = 380
        static let transfersWindowHeight: CGFloat = 440
        static let settingsWidth: CGFloat = 560
        static let settingsHeight: CGFloat = 520
        static let onboardingWidth: CGFloat = 420
        static let symbolColumn: CGFloat = 24
        static let hotkeyField: CGFloat = 120
        static let nameField: CGFloat = 200
        /// The dot that shows whether a member is connected.
        static let statusDot: CGFloat = 8
    }

    /// Drag windows are drawn with AppKit, so their values are AppKit types.
    enum Drag {
        /// Width of the strip along an edge that receives drags.
        static let edgeWidth: CGFloat = 6
        /// Nearly transparent: a window with no alpha at all is not a drop target.
        static let edgeFill = NSColor(white: 0, alpha: 0.01)
        /// The edge as the developer tools show it, so it can be found.
        static let highlightedEdgeFill = NSColor.systemGreen.withAlphaComponent(0.35)
        /// Size of the window a drag starts from.
        static let originSize: CGFloat = 48
        static let iconSize: CGFloat = 64
        /// How far each further item is shifted in a drag image.
        static let stackOffset: CGFloat = 6
        /// The drop target that ends this Mac's drag where it waited at the edge.
        static let releaseSize: CGFloat = 64
    }

    /// A window of another computer, drawn with AppKit.
    enum PictureWindow {
        /// Around a picture of another shape, and before the first one.
        static let background = NSColor.black
        static let smallestContent = CGSize(width: 240, height: 120)
    }

    /// The arrangement editor: every member's monitors to scale.
    enum Arrangement {
        static let canvasHeight: CGFloat = 260
        /// Room around the arrangement, as a share of its larger side, to drag a computer into.
        static let marginFraction: CGFloat = 0.15
        static let cornerRadius: CGFloat = 4
        static let thisMacFill = Color.accentColor.opacity(0.35)
        static let memberFill = Color.secondary.opacity(0.25)
        static let offlineFill = Color.secondary.opacity(0.1)
        static let border = Color.primary.opacity(0.35)
        static let selectedBorder = Color.accentColor
        static let borderWidth: CGFloat = 1
        static let selectedBorderWidth: CGFloat = 2
        /// A dropped computer snaps to an edge within this many points on screen.
        static let snapDistance: CGFloat = 12
    }

    enum Artwork {
        /// A screen edge with a half arrow crossing it each way; a template image, so macOS tints it.
        static let menuBar = "MenuBarIcon"
    }

    /// A phone's box in a screen corner (DEVPLAN Phase 21).
    enum Corner {
        /// The square in the corner that a drag has to reach before the box shows.
        static let hotZone: CGFloat = 64
        static let boxWidth: CGFloat = 300
        /// The list scrolls beyond this height.
        static let maxListHeight: CGFloat = 320
        /// Space between the box and the screen's sides.
        static let inset: CGFloat = 8
        static let cornerRadius: CGFloat = 12
        static let rowIcon: CGFloat = 28
    }

    enum Symbol {
        static let warning = "exclamationmark.triangle.fill"
        static let granted = "checkmark.circle.fill"
        static let mac = "laptopcomputer"
        static let pc = "pc"
        static let phone = "smartphone"
        static let sendFiles = "square.and.arrow.up"
        static let remove = "minus.circle"
        static let pair = "link.badge.plus"
        static let failed = "xmark.octagon.fill"
        /// Another computer controls this Mac (also the menu bar icon then).
        static let controlled = "cursorarrow.motionlines"
        static let locked = "lock.fill"
        static let accessibility = "accessibility"
        static let localNetwork = "network"
        static let settings = "gearshape"
        static let general = "gearshape"
        static let arrangement = "rectangle.3.group"
        static let devices = "laptopcomputer.and.iphone"
        static let input = "keyboard"
        static let clipboard = "doc.on.clipboard"
        static let advanced = "wrench.and.screwdriver"
        static let quit = "power"
        /// A window of this Mac on another computer.
        static let window = "macwindow"
        static let sending = "arrow.up.circle"
        static let receiving = "arrow.down.circle"
        static let cancel = "xmark.circle.fill"
        static let close = "xmark"
        static let showInFinder = "magnifyingglass"
    }
}
