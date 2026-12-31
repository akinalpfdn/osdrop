import AppKit

/// The size of the display made for a window: the window, a menu bar, and as many pixels per point
/// as the encoder takes.
struct StageSize: Equatable {
    let points: DisplaySize
    /// Pixels per point: 2, or 1 for a window too large for the encoder at 2.
    let scale: Int

    var pixels: DisplaySize { DisplaySize(width: points.width * scale, height: points.height * scale) }

    /// For a picture of these points, menu bar included.
    init(picture: CGSize) {
        self.init(
            window: CGSize(width: picture.width, height: picture.height - CGFloat(Tunables.Windows.menuBarHeight)))
    }

    init(window: CGSize) {
        let largest = Tunables.Windows.largestPicture
        let smallest = Tunables.Windows.smallestDisplay
        // Encoders need even sides.
        func fit(_ length: CGFloat, _ range: ClosedRange<Int>) -> Int {
            let even = Int((length / 2).rounded(.up)) * 2
            return min(max(even, range.lowerBound), range.upperBound)
        }
        let height = fit(window.height + CGFloat(Tunables.Windows.menuBarHeight), smallest.height...largest.height)
        let narrowest = Tunables.Windows.narrowestDisplay
        let leastWidth = height >= narrowest.height ? narrowest.width : smallest.width
        let points = DisplaySize(width: fit(window.width, leastWidth...largest.width), height: height)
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
    /// Gives the display another size; `size` and the frames are the new ones afterwards. After an
    /// error the stage is of no use but to close it.
    func resize(to size: StageSize) async throws(VirtualDisplayError)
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
        let configuration = try VirtualDisplayConfiguration.stage(size, slot: slot)
        let display = try await separateDisplay(configuration)
        do {
            let frames = try await DisplayStage.settle(display, at: size, slot: slot)
            return DisplayStage(display: display, slot: slot, size: size, frames: frames)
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
            if await poll({ DisplayUnits.collides(id, units: DisplayUnits.current()) }) == false {
                return display
            }
            Log.virtualDisplay.info("Display \(id) shares its unit number, or has none; making it again")
            display.destroy()
        }
        throw .notReady
    }
}

@MainActor
private final class DisplayStage: WindowStage {
    /// Where the display is, and where its window goes.
    struct Frames {
        let display: CGRect
        let window: CGRect
    }

    let displayID: CGDirectDisplayID
    private(set) var size: StageSize
    var frame: CGRect { frames.display }
    var windowFrame: CGRect { frames.window }
    private var frames: Frames
    private let display: any VirtualDisplayHandle
    private let slot: Int

    init(display: any VirtualDisplayHandle, slot: Int, size: StageSize, frames: Frames) {
        self.display = display
        self.slot = slot
        self.size = size
        self.frames = frames
        displayID = display.displayID
    }

    func resize(to size: StageSize) async throws(VirtualDisplayError) {
        try display.reconfigure(.stage(size, slot: slot))
        try await display.waitUntilReady()
        frames = try await Self.settle(display, at: size, slot: slot)
        self.size = size
    }

    func close() { display.destroy() }

    /// Sets a ready display to `size` and puts it off its corner.
    static func settle(
        _ display: any VirtualDisplayHandle, at size: StageSize, slot: Int
    ) async throws(VirtualDisplayError) -> Frames {
        try display.activate(display.configuration.resolution)
        let corner = DisplayCorner(rawValue: slot) ?? .bottomRight
        let points = CGSize(width: size.points.width, height: size.points.height)
        let others = CGScreenDescriber.userDisplays().map { CGDisplayBounds($0) }
        if let origin = corner.origin(for: points, around: others) {
            try DisplayCorner.place(display.displayID, at: origin)
        }
        let window = try await visibleFrame(of: display.displayID, size: points)
        return Frames(display: CGDisplayBounds(display.displayID), window: window)
    }

    /// The display's area below its menu bar, once AppKit knows the display at its new size.
    private static func visibleFrame(
        of display: CGDirectDisplayID, size: CGSize
    ) async throws(VirtualDisplayError) -> CGRect {
        let frame = await poll { () -> CGRect? in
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
}

/// Reads until there is a value; nil when the time is up or the task is cancelled. Sleeping on the
/// main actor lets the run loop deliver the window server's notifications.
@MainActor
private func poll<Value>(_ read: @MainActor () -> Value?) async -> Value? {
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

extension VirtualDisplayConfiguration {
    /// The display of the window in `slot`, which may later get any size the encoder takes.
    static func stage(_ size: StageSize, slot: Int) throws(VirtualDisplayError) -> VirtualDisplayConfiguration {
        let millimeters = 25.4 / Tunables.VirtualDisplay.pixelsPerInch
        return try VirtualDisplayConfiguration(
            name: "Osdrop", identity: .window(slot: slot), pixelSize: size.pixels,
            refreshRate: Tunables.Windows.frameRate,
            physicalSizeMillimeters: CGSize(
                width: Double(size.pixels.width) * millimeters, height: Double(size.pixels.height) * millimeters),
            isHiDPI: size.scale == 2, largestPixelSize: Tunables.Windows.largestPicture)
    }
}

private extension NSScreen {
    var displayID: CGDirectDisplayID? {
        deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? CGDirectDisplayID
    }
}
