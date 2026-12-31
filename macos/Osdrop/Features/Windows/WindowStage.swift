import AppKit

/// The size of the display made for a window: the window, a menu bar, and as many pixels per point
/// as the encoder takes.
struct StageSize: Equatable {
    let points: DisplaySize
    /// Pixels per point: 2, or 1 for a window too large for the encoder at 2.
    let scale: Int

    var pixels: DisplaySize { DisplaySize(width: points.width * scale, height: points.height * scale) }

    init(window: CGSize) {
        let largest = Tunables.Windows.largestPicture
        let smallest = Tunables.Windows.smallestDisplay
        // Encoders need even sides.
        func fit(_ length: CGFloat, _ range: ClosedRange<Int>) -> Int {
            let even = Int((length / 2).rounded(.up)) * 2
            return min(max(even, range.lowerBound), range.upperBound)
        }
        let points = DisplaySize(
            width: fit(window.width, smallest.width...largest.width),
            height: fit(window.height + CGFloat(Tunables.Windows.menuBarHeight), smallest.height...largest.height))
        self.points = points
        scale = points.width * 2 <= largest.width && points.height * 2 <= largest.height ? 2 : 1
    }
}

/// A display nobody sees, made for one shared window.
@MainActor
protocol WindowStage: AnyObject {
    var displayID: CGDirectDisplayID { get }
    var size: StageSize { get }
    /// The whole display, which the picture shows, in global display coordinates.
    var frame: CGRect { get }
    /// Where the window goes: the display without its menu bar, in global display coordinates.
    var windowFrame: CGRect { get }
    /// Removes the display. macOS moves windows still on it to another display.
    func close()
}

/// Makes stages; injected so sharing can be tested without the window server.
@MainActor
protocol WindowStaging: AnyObject {
    /// `slot` picks the corner of the desktop and the identity of the display: 0 to 3, one each.
    func makeStage(for window: CGSize, slot: Int) async throws(VirtualDisplayError) -> any WindowStage
}

/// Stages on virtual displays.
@MainActor
final class VirtualDisplayStaging: WindowStaging {
    private let provider: any VirtualDisplayProviding

    init(provider: any VirtualDisplayProviding = CGVirtualDisplayProvider()) {
        self.provider = provider
    }

    func makeStage(for window: CGSize, slot: Int) async throws(VirtualDisplayError) -> any WindowStage {
        let size = StageSize(window: window)
        let millimeters = 25.4 / Tunables.VirtualDisplay.pixelsPerInch
        let configuration = try VirtualDisplayConfiguration(
            name: "Osdrop", identity: .window(slot: slot), pixelSize: size.pixels,
            refreshRate: Tunables.Windows.frameRate,
            physicalSizeMillimeters: CGSize(
                width: Double(size.pixels.width) * millimeters, height: Double(size.pixels.height) * millimeters),
            isHiDPI: size.scale == 2)
        let display = try await separateDisplay(configuration)
        do {
            try display.activate(configuration.resolution)
            let corner = DisplayCorner(rawValue: slot) ?? .bottomRight
            let points = CGSize(width: size.points.width, height: size.points.height)
            let others = CGScreenDescriber.userDisplays().map { CGDisplayBounds($0) }
            if let origin = corner.origin(for: points, around: others) {
                try DisplayCorner.place(display.displayID, at: origin)
            }
            let frame = try await visibleFrame(of: display.displayID, size: points)
            return DisplayStage(
                display: display, size: size, frame: CGDisplayBounds(display.displayID), windowFrame: frame)
        } catch {
            display.destroy()
            throw error
        }
    }

    /// A ready display with a unit number of its own: made again with one more spacer each time
    /// until it is. Never one that shares its number, whose capture could show another display.
    private func separateDisplay(
        _ configuration: VirtualDisplayConfiguration
    ) async throws(VirtualDisplayError) -> any VirtualDisplayHandle {
        for spacers in 0...Tunables.VirtualDisplay.maximumSpacerCount {
            let display = try provider.createDisplay(configuration, spacerCount: spacers)
            do {
                try await display.waitUntilReady()
            } catch {
                display.destroy()
                throw error
            }
            let id = display.displayID
            if await Self.poll({ DisplayUnits.collides(id, units: DisplayUnits.current()) }) == false {
                return display
            }
            Log.virtualDisplay.info("Display \(id) shares its unit number, or has none; making it again")
            display.destroy()
        }
        throw .notReady
    }

    /// The display's area below its menu bar, once AppKit knows the display at its new size.
    private func visibleFrame(of display: CGDirectDisplayID, size: CGSize) async throws(VirtualDisplayError) -> CGRect {
        let frame = await Self.poll { () -> CGRect? in
            guard CGDisplayBounds(display).size == size, let primary = NSScreen.screens.first else { return nil }
            let screen = NSScreen.screens.first { $0.displayID == display && $0.frame.size == size }
            return screen.map { screen in
                // AppKit counts from the bottom of the primary display.
                let visible = screen.visibleFrame
                return CGRect(
                    x: visible.minX, y: primary.frame.height - visible.maxY, width: visible.width,
                    height: visible.height)
            }
        }
        guard let frame else { throw .notPlaced }
        return frame
    }

    /// Sleeping on the main actor lets the run loop deliver the window server's notifications.
    /// Nil when the time is up or the task is cancelled.
    private static func poll<Value>(_ read: @MainActor () -> Value?) async -> Value? {
        let clock = ContinuousClock()
        let deadline = clock.now + Tunables.VirtualDisplay.readinessTimeout
        while true {
            if let value = read() { return value }
            guard clock.now < deadline else { return nil }
            do {
                try await Task.sleep(for: Tunables.VirtualDisplay.readinessPollInterval)
            } catch {
                return nil
            }
        }
    }
}

@MainActor
private final class DisplayStage: WindowStage {
    let size: StageSize
    let frame: CGRect
    let windowFrame: CGRect
    let displayID: CGDirectDisplayID
    private let display: any VirtualDisplayHandle

    init(display: any VirtualDisplayHandle, size: StageSize, frame: CGRect, windowFrame: CGRect) {
        self.display = display
        self.size = size
        self.frame = frame
        self.windowFrame = windowFrame
        displayID = display.displayID
    }

    func close() { display.destroy() }
}

private extension NSScreen {
    var displayID: CGDirectDisplayID? {
        deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? CGDirectDisplayID
    }
}
