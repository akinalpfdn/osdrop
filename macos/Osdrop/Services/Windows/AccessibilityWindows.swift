import AppKit
import ApplicationServices

/// Finds windows of other apps through the Accessibility API, whose access Osdrop has for input.
@MainActor
final class AccessibilityWindowFinder: AppWindowFinding {
    /// The last app in front that is not Osdrop: opening Osdrop's menu may bring Osdrop itself up.
    private var lastActive: NSRunningApplication?
    nonisolated(unsafe) private var observer: NSObjectProtocol?

    init() {
        lastActive = Self.other(NSWorkspace.shared.frontmostApplication)
        observer = NSWorkspace.shared.notificationCenter.addObserver(
            forName: NSWorkspace.didActivateApplicationNotification, object: nil, queue: .main
        ) { [weak self] notification in
            let app = notification.userInfo?[NSWorkspace.applicationUserInfoKey] as? NSRunningApplication
            MainActor.assumeIsolated {
                if let app = Self.other(app) {
                    self?.lastActive = app
                }
            }
        }
    }

    deinit {
        if let observer {
            NSWorkspace.shared.notificationCenter.removeObserver(observer)
        }
    }

    func frontWindow() -> (any AppWindow)? {
        guard let app = Self.other(NSWorkspace.shared.frontmostApplication) ?? lastActive, !app.isTerminated else {
            return nil
        }
        return AccessibilityWindow(focusedWindowOf: app)
    }

    private static func other(_ app: NSRunningApplication?) -> NSRunningApplication? {
        app?.processIdentifier == ProcessInfo.processInfo.processIdentifier ? nil : app
    }
}

/// One window of another app, as an Accessibility element.
@MainActor
final class AccessibilityWindow: AppWindow {
    private static let fullScreenAttribute = "AXFullScreen"

    let appName: String
    private let app: NSRunningApplication
    private let element: AXUIElement
    private var changed: (@MainActor (AppWindowChange) -> Void)?
    nonisolated(unsafe) private var observer: AXObserver?
    nonisolated(unsafe) private var termination: NSObjectProtocol?

    /// Nil when the app has no focused window or does not answer.
    init?(focusedWindowOf app: NSRunningApplication) {
        let application = AXUIElementCreateApplication(app.processIdentifier)
        AXUIElementSetMessagingTimeout(application, Tunables.Windows.accessibilityTimeout)
        guard let window = Self.elementValue(of: application, kAXFocusedWindowAttribute) else { return nil }
        AXUIElementSetMessagingTimeout(window, Tunables.Windows.accessibilityTimeout)
        self.app = app
        element = window
        appName = app.localizedName ?? ""
    }

    deinit {
        Self.remove(observer, termination)
    }

    var title: String { Self.value(of: element, kAXTitleAttribute) as? String ?? "" }

    var isFullScreen: Bool { Self.value(of: element, Self.fullScreenAttribute) as? Bool ?? false }

    var frame: CGRect? {
        var origin = CGPoint.zero
        var size = CGSize.zero
        guard let position = Self.axValue(of: element, kAXPositionAttribute),
            AXValueGetValue(position, .cgPoint, &origin),
            let extent = Self.axValue(of: element, kAXSizeAttribute), AXValueGetValue(extent, .cgSize, &size)
        else { return nil }
        return CGRect(origin: origin, size: size)
    }

    func setFrame(_ frame: CGRect) -> Bool {
        // The size first makes the window fit the display it goes to; again afterwards, because
        // macOS limits it to the display it was still on.
        _ = set(size: frame.size)
        let moved = set(position: frame.origin)
        _ = set(size: frame.size)
        return moved
    }

    func raise() {
        AXUIElementPerformAction(element, kAXRaiseAction as CFString)
        app.activate()
    }

    func follow(_ changed: @escaping @MainActor (AppWindowChange) -> Void) {
        stopFollowing()
        self.changed = changed
        termination = NSWorkspace.shared.notificationCenter.addObserver(
            forName: NSWorkspace.didTerminateApplicationNotification, object: nil, queue: .main
        ) { [weak self] notification in
            let ended = notification.userInfo?[NSWorkspace.applicationUserInfoKey] as? NSRunningApplication
            let pid = ended?.processIdentifier
            MainActor.assumeIsolated {
                guard let self, pid == self.app.processIdentifier else { return }
                self.changed?(.closed)
            }
        }
        var created: AXObserver?
        let callback: AXObserverCallback = { _, _, notification, context in
            guard let context else { return }
            let isClosed = notification as String == kAXUIElementDestroyedNotification
            // The observer's source runs on the main run loop.
            MainActor.assumeIsolated {
                let window = Unmanaged<AccessibilityWindow>.fromOpaque(context).takeUnretainedValue()
                window.changed?(isClosed ? .closed : .title)
            }
        }
        guard AXObserverCreate(app.processIdentifier, callback, &created) == .success, let created else {
            Log.windows.error("Following a window failed; its title stays as it is")
            return
        }
        let context = Unmanaged.passUnretained(self).toOpaque()
        for notification in [kAXTitleChangedNotification, kAXUIElementDestroyedNotification] {
            let result = AXObserverAddNotification(created, element, notification as CFString, context)
            if result != .success {
                Log.windows.error("Following \(notification, privacy: .public) failed: \(result.rawValue)")
            }
        }
        CFRunLoopAddSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(created), .commonModes)
        observer = created
    }

    func stopFollowing() {
        changed = nil
        Self.remove(observer, termination)
        observer = nil
        termination = nil
    }

    private nonisolated static func remove(_ observer: AXObserver?, _ termination: NSObjectProtocol?) {
        if let observer {
            CFRunLoopRemoveSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(observer), .commonModes)
        }
        if let termination {
            NSWorkspace.shared.notificationCenter.removeObserver(termination)
        }
    }

    // MARK: - Attributes

    private func set(position: CGPoint) -> Bool {
        var position = position
        guard let value = AXValueCreate(.cgPoint, &position) else { return false }
        return AXUIElementSetAttributeValue(element, kAXPositionAttribute as CFString, value) == .success
    }

    private func set(size: CGSize) -> Bool {
        var size = size
        guard let value = AXValueCreate(.cgSize, &size) else { return false }
        return AXUIElementSetAttributeValue(element, kAXSizeAttribute as CFString, value) == .success
    }

    private static func value(of element: AXUIElement, _ attribute: String) -> CFTypeRef? {
        var value: CFTypeRef?
        guard AXUIElementCopyAttributeValue(element, attribute as CFString, &value) == .success else { return nil }
        return value
    }

    // Accessibility returns untyped values; the type IDs are checked before each cast.

    private static func elementValue(of element: AXUIElement, _ attribute: String) -> AXUIElement? {
        guard let value = value(of: element, attribute), CFGetTypeID(value) == AXUIElementGetTypeID() else {
            return nil
        }
        return unsafeDowncast(value, to: AXUIElement.self)
    }

    private static func axValue(of element: AXUIElement, _ attribute: String) -> AXValue? {
        guard let value = value(of: element, attribute), CFGetTypeID(value) == AXValueGetTypeID() else { return nil }
        return unsafeDowncast(value, to: AXValue.self)
    }
}
