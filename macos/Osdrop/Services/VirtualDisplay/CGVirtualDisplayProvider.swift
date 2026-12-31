import CoreGraphics
import OSLog

/// `VirtualDisplayProviding` over CoreGraphics' private `CGVirtualDisplay`. The only file that uses
/// the declarations in `CGVirtualDisplayPrivate.h`.
@MainActor
final class CGVirtualDisplayProvider: VirtualDisplayProviding {
    private var handles: [CGVirtualDisplayHandle] = []

    var displays: [any VirtualDisplayHandle] { handles }

    func createDisplay(
        _ configuration: VirtualDisplayConfiguration, spacerCount: Int
    ) throws(VirtualDisplayError)
        -> any VirtualDisplayHandle
    {
        guard handles.count < Tunables.Windows.maximumShared else { throw .tooManyDisplays }
        guard !handles.contains(where: { $0.configuration.identity == configuration.identity }) else {
            throw .duplicateIdentity
        }

        let display = try Self.withSpacers(spacerCount) { () throws(VirtualDisplayError) in
            try Self.makeDisplay(configuration)
        }
        let handle = CGVirtualDisplayHandle(display: display, configuration: configuration) { [weak self] handle in
            self?.handles.removeAll { $0 === handle }
        }
        handles.append(handle)
        Log.virtualDisplay.info(
            "Created display \(display.displayID) \(configuration.pixelSize.description, privacy: .public) hiDPI=\(configuration.isHiDPI) spacers=\(spacerCount)"
        )
        return handle
    }

    /// Runs `create` while `count` spacer displays are online; they go when it returns.
    private static func withSpacers(
        _ count: Int, _ create: () throws(VirtualDisplayError) -> CGVirtualDisplay
    ) throws(VirtualDisplayError) -> CGVirtualDisplay {
        let spacers = (0..<count).compactMap(makeSpacer)
        return try withExtendedLifetime(spacers) { () throws(VirtualDisplayError) in try create() }
    }

    /// The smallest display the window server accepts; it exists only while another is made.
    private static func makeSpacer(_ index: Int) -> CGVirtualDisplay? {
        let size = Tunables.VirtualDisplay.spacerPixelSize
        let descriptor = CGVirtualDisplayDescriptor()
        descriptor.queue = DispatchQueue.main
        descriptor.name = "Osdrop spacer"
        descriptor.maxPixelsWide = UInt32(size.width)
        descriptor.maxPixelsHigh = UInt32(size.height)
        descriptor.sizeInMillimeters = Tunables.VirtualDisplay.spacerSizeMillimeters
        descriptor.vendorID = VirtualDisplayIdentity.osdropVendorID
        descriptor.productID = VirtualDisplayIdentity.spacerProductID
        descriptor.serialNum = UInt32(index + 1)
        let settings = CGVirtualDisplaySettings()
        settings.modes = [
            CGVirtualDisplayMode(
                width: UInt32(size.width), height: UInt32(size.height),
                refreshRate: Tunables.VirtualDisplay.spacerRefreshRate)
        ]
        guard let display = CGVirtualDisplay(descriptor: descriptor), display.displayID != kCGNullDirectDisplay,
            display.apply(settings)
        else {
            Log.virtualDisplay.error("Spacer display creation failed")
            return nil
        }
        return display
    }

    func destroyAll() {
        for handle in handles {
            handle.destroy()
        }
    }

    private static func makeDisplay(
        _ configuration: VirtualDisplayConfiguration
    ) throws(VirtualDisplayError)
        -> CGVirtualDisplay
    {
        let descriptor = CGVirtualDisplayDescriptor()
        descriptor.queue = DispatchQueue.main
        descriptor.name = configuration.name
        descriptor.maxPixelsWide = UInt32(configuration.maximumPixelSize.width)
        descriptor.maxPixelsHigh = UInt32(configuration.maximumPixelSize.height)
        descriptor.sizeInMillimeters = configuration.physicalSizeMillimeters
        descriptor.vendorID = configuration.identity.vendorID
        descriptor.productID = configuration.identity.productID
        descriptor.serialNum = configuration.identity.serialNumber

        guard let display = CGVirtualDisplay(descriptor: descriptor), display.displayID != kCGNullDirectDisplay else {
            Log.virtualDisplay.error("CGVirtualDisplay creation failed")
            throw .creationFailed
        }
        guard display.apply(configuration.settings) else {
            Log.virtualDisplay.error("CGVirtualDisplay rejected settings for \(display.displayID)")
            throw .settingsRejected
        }
        return display
    }

}

private extension VirtualDisplayConfiguration {
    var settings: CGVirtualDisplaySettings {
        let settings = CGVirtualDisplaySettings()
        settings.hiDPI = isHiDPI ? 1 : 0
        settings.modes = modes.map {
            CGVirtualDisplayMode(width: UInt32($0.width), height: UInt32($0.height), refreshRate: refreshRate)
        }
        return settings
    }
}

@MainActor
private final class CGVirtualDisplayHandle: VirtualDisplayHandle {
    private(set) var configuration: VirtualDisplayConfiguration
    let displayID: CGDirectDisplayID
    // Releasing this object is what removes the display from the system.
    private var display: CGVirtualDisplay?
    private let onDestroy: (CGVirtualDisplayHandle) -> Void

    init(
        display: CGVirtualDisplay,
        configuration: VirtualDisplayConfiguration,
        onDestroy: @escaping (CGVirtualDisplayHandle) -> Void
    ) {
        self.display = display
        self.displayID = display.displayID
        self.configuration = configuration
        self.onDestroy = onDestroy
    }

    var isActive: Bool { display != nil }

    func waitUntilReady() async throws(VirtualDisplayError) {
        let tunables = Tunables.VirtualDisplay.self
        let clock = ContinuousClock()
        let deadline = clock.now + tunables.readinessTimeout
        while !isReady {
            guard isActive else { throw .displayDestroyed }
            guard clock.now < deadline else {
                Log.virtualDisplay.error("Display \(self.displayID) modes not visible after timeout")
                throw .notReady
            }
            // Sleeping on the main actor lets the run loop deliver the window server notifications
            // that make the modes visible. Cancellation ends the wait like a timeout.
            do {
                try await Task.sleep(for: tunables.readinessPollInterval)
            } catch {
                throw .notReady
            }
        }
    }

    /// The native 1× mode is always generated, so its presence means this configuration's modes are visible.
    private var isReady: Bool {
        availableResolutions().contains { !$0.isHiDPI && $0.pixels == configuration.pixelSize }
    }

    func availableResolutions() -> [DisplayResolution] {
        guard isActive else { return [] }
        return DisplayModes.available(for: displayID).map(\.resolution)
    }

    func currentResolution() -> DisplayResolution? {
        guard isActive else { return nil }
        return DisplayModes.current(for: displayID)?.resolution
    }

    func activate(_ resolution: DisplayResolution) throws(VirtualDisplayError) {
        guard isActive else { throw .displayDestroyed }
        try DisplayModes.activate(resolution, on: displayID)
    }

    func reconfigure(_ configuration: VirtualDisplayConfiguration) throws(VirtualDisplayError) {
        guard let display else { throw .displayDestroyed }
        guard display.apply(configuration.settings) else {
            Log.virtualDisplay.error("CGVirtualDisplay rejected a new size for \(self.displayID)")
            throw .settingsRejected
        }
        self.configuration = configuration
    }

    func destroy() {
        guard display != nil else { return }
        display = nil
        Log.virtualDisplay.info("Destroyed display \(self.displayID)")
        onDestroy(self)
    }
}
