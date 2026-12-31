import AppKit

/// Tells when someone uses this Mac's own mouse or keyboard, so that they get it back from another
/// computer at once (DEVPLAN, local input always wins).
@MainActor
protocol LocalInputWatching: AnyObject {
    /// Calls `used` for every physical event until `stop`. Input swallowed for another computer
    /// does not count, nor does what Osdrop injects.
    func start(_ used: @escaping @MainActor () -> Void)
    func stop()
}

@MainActor
final class GlobalInputWatcher: LocalInputWatching {
    private static let events: NSEvent.EventTypeMask = [
        .mouseMoved, .leftMouseDown, .rightMouseDown, .otherMouseDown, .leftMouseDragged, .rightMouseDragged,
        .scrollWheel, .keyDown,
    ]
    nonisolated(unsafe) private var monitor: Any?

    deinit {
        if let monitor { NSEvent.removeMonitor(monitor) }
    }

    func start(_ used: @escaping @MainActor () -> Void) {
        stop()
        monitor = NSEvent.addGlobalMonitorForEvents(matching: Self.events) { event in
            let tag = event.cgEvent?.getIntegerValueField(.eventSourceUserData)
            guard tag != Tunables.Input.injectedEventTag else { return }
            MainActor.assumeIsolated { used() }
        }
    }

    func stop() {
        if let monitor { NSEvent.removeMonitor(monitor) }
        monitor = nil
    }
}
