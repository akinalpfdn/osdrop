import CoreGraphics

/// Creates OS-level virtual displays. Implemented over the private CGVirtualDisplay API; everything
/// else in the app depends only on this protocol.
///
/// Displays live exactly as long as the provider keeps them: `destroy()` on a handle, `destroyAll()`
/// or releasing the provider removes them, and macOS moves their windows to the remaining screens.
@MainActor
protocol VirtualDisplayProviding: AnyObject {
    var displays: [any VirtualDisplayHandle] { get }

    /// Makes the display while `spacerCount` short-lived spacer displays are online, which gives
    /// it a unit number that many higher (see `DisplayUnits`); they go before this returns.
    func createDisplay(
        _ configuration: VirtualDisplayConfiguration, spacerCount: Int
    ) throws(VirtualDisplayError)
        -> any VirtualDisplayHandle

    func destroyAll()
}

/// One live virtual display.
@MainActor
protocol VirtualDisplayHandle: AnyObject {
    var configuration: VirtualDisplayConfiguration { get }
    /// Window server ID; valid until the display is destroyed.
    var displayID: CGDirectDisplayID { get }
    var isActive: Bool { get }

    /// Waits until this process can see the display's resolutions. A new display exists for the
    /// window server immediately, but an app learns its modes only after processing window server
    /// notifications; until then resolution queries return nothing. Call before `activate`.
    func waitUntilReady() async throws(VirtualDisplayError)
    /// Resolutions the display offers, largest first.
    func availableResolutions() -> [DisplayResolution]
    func currentResolution() -> DisplayResolution?
    /// Switches resolution until the display goes.
    func activate(_ resolution: DisplayResolution) throws(VirtualDisplayError)
    /// Gives the display the size of `configuration`, within the `largestPixelSize` it was made
    /// with; its identity stays. Wait until it is ready and activate the resolution afterwards.
    func reconfigure(_ configuration: VirtualDisplayConfiguration) throws(VirtualDisplayError)
    func destroy()
}

enum VirtualDisplayError: Error, Equatable, Sendable {
    enum ConfigurationProblem: Equatable, Sendable {
        case pixelSizeOutOfRange
        case refreshRateOutOfRange
        case physicalSizeInvalid
        case nameEmpty
    }

    case invalidConfiguration(ConfigurationProblem)
    case duplicateIdentity
    case tooManyDisplays
    /// macOS did not give the display a place AppKit knows in time.
    case notPlaced
    case creationFailed
    case settingsRejected
    case resolutionUnavailable
    case notReady
    case displayDestroyed
    case reconfigurationFailed(CGError.RawValue)
}
