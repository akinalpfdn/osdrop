import CoreGraphics
import Foundation

/// A width and height in whole pixels or points.
struct DisplaySize: Hashable, Sendable, CustomStringConvertible {
    let width: Int
    let height: Int

    var description: String { "\(width)×\(height)" }

    func scaled(by factor: Double) -> DisplaySize {
        DisplaySize(width: Self.evenRounded(Double(width) * factor), height: Self.evenRounded(Double(height) * factor))
    }

    // Video encoders and the window server both prefer even dimensions.
    private static func evenRounded(_ value: Double) -> Int {
        Int((value / 2).rounded()) * 2
    }
}

/// The identity macOS uses for a display. One per place a shared window can take, so macOS does not
/// collect a new set of display settings for every window.
struct VirtualDisplayIdentity: Hashable, Sendable {
    let vendorID: UInt32
    let productID: UInt32
    let serialNumber: UInt32

    /// "OSD" packed as an EDID manufacturer ID (three 5-bit letters). Not a registered PNP ID.
    static let osdropVendorID: UInt32 = 0x3E64
    static let windowProductID: UInt32 = 0x0001
    /// Spacer displays, which exist only while a display is made (`CGVirtualDisplayProvider`).
    static let spacerProductID: UInt32 = 0x0002

    /// `slot` counts from 0. Serial 0 means "no serial number" to the window server.
    static func window(slot: Int) -> VirtualDisplayIdentity {
        VirtualDisplayIdentity(
            vendorID: osdropVendorID, productID: windowProductID, serialNumber: UInt32(slot + 1))
    }
}

/// A resolution of a display: what it "looks like" in points, and the
/// pixel backing the window server renders (twice the points for HiDPI modes).
struct DisplayResolution: Hashable, Sendable {
    let points: DisplaySize
    let pixels: DisplaySize
    let refreshRate: Double

    var isHiDPI: Bool { pixels.width > points.width }
}

/// Everything needed to create one virtual display.
struct VirtualDisplayConfiguration: Hashable, Sendable {
    let name: String
    let identity: VirtualDisplayIdentity
    /// Pixels the display renders and the picture is captured at.
    let pixelSize: DisplaySize
    let refreshRate: Double
    let physicalSizeMillimeters: CGSize
    let isHiDPI: Bool
    /// The largest `pixelSize` the display may be given later; fixed when it is made.
    let largestPixelSize: DisplaySize

    init(
        name: String,
        identity: VirtualDisplayIdentity,
        pixelSize: DisplaySize,
        refreshRate: Double,
        physicalSizeMillimeters: CGSize,
        isHiDPI: Bool,
        largestPixelSize: DisplaySize? = nil
    ) throws(VirtualDisplayError) {
        let limits = Tunables.VirtualDisplay.self
        guard limits.pixelWidthRange.contains(pixelSize.width), limits.pixelHeightRange.contains(pixelSize.height)
        else { throw .invalidConfiguration(.pixelSizeOutOfRange) }
        guard limits.refreshRateRange.contains(refreshRate) else {
            throw .invalidConfiguration(.refreshRateOutOfRange)
        }
        guard physicalSizeMillimeters.width > 0, physicalSizeMillimeters.height > 0 else {
            throw .invalidConfiguration(.physicalSizeInvalid)
        }
        guard !name.isEmpty else { throw .invalidConfiguration(.nameEmpty) }

        self.name = name
        self.identity = identity
        self.pixelSize = pixelSize
        self.refreshRate = refreshRate
        self.physicalSizeMillimeters = physicalSizeMillimeters
        self.isHiDPI = isHiDPI
        self.largestPixelSize = largestPixelSize ?? pixelSize
    }

    /// Largest backing the display may render. HiDPI needs room for a 2× backing of the native size.
    var maximumPixelSize: DisplaySize {
        isHiDPI || largestPixelSize != pixelSize ? largestPixelSize.scaled(by: 2) : pixelSize
    }

    /// Modes handed to the window server: one point per pixel, and with HiDPI also half as many
    /// points, whose 2× backing equals `pixelSize`.
    var modes: [DisplaySize] {
        guard isHiDPI else { return [pixelSize] }
        return [pixelSize, DisplaySize(width: pixelSize.width / 2, height: pixelSize.height / 2)]
    }

    /// What the display is set to: every pixel rendered once, nothing scaled during capture. The
    /// window server's own default is the largest 2× mode, with four times as many pixels.
    var resolution: DisplayResolution {
        let points = isHiDPI ? DisplaySize(width: pixelSize.width / 2, height: pixelSize.height / 2) : pixelSize
        return DisplayResolution(points: points, pixels: pixelSize, refreshRate: refreshRate)
    }
}
