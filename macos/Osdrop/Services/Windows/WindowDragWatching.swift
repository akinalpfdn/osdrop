import AppKit

/// Notices windows that the user moves on this Mac.
@MainActor
protocol WindowDragWatching: AnyObject {
    /// Called when the left button begins to move a window, and when that ends.
    var onChange: ((Bool) -> Void)? { get set }
    var current: MovedWindow? { get }
    func start()
    func stop()
    /// The window as one that can be moved; nil when its app does not answer. Its frame is known
    /// for sure only once the button is up.
    func window(of moved: MovedWindow) -> (any AppWindow)?
}

/// Looks at the left button and at the window server's list on a timer. The list gives places and
/// owners without the Screen Recording permission.
@MainActor
final class WindowServerDragWatcher: WindowDragWatching {
    var onChange: ((Bool) -> Void)?
    private(set) var current: MovedWindow?
    private var detector = WindowMoveDetector()
    private var timer: Timer?
    private let watched: Watched

    enum Watched {
        /// Windows of this Mac's other apps, which can be sent to another computer.
        case otherApps
        /// Osdrop's own, among them those that show other computers' windows.
        case own
    }

    init(_ watched: Watched) {
        self.watched = watched
    }

    func start() {
        guard timer == nil else { return }
        let timer = Timer(timeInterval: Tunables.Drag.monitorInterval.timeInterval, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.check() }
        }
        RunLoop.main.add(timer, forMode: .common)
        self.timer = timer
    }

    func stop() {
        timer?.invalidate()
        timer = nil
        detector = WindowMoveDetector()
        update(nil)
    }

    func window(of moved: MovedWindow) -> (any AppWindow)? {
        guard let app = NSRunningApplication(processIdentifier: moved.process), let frame = Self.frame(of: moved.id)
        else { return nil }
        return AccessibilityWindow(of: app, at: frame)
    }

    private func check() {
        update(
            detector.check(
                isLeftDown: NSEvent.pressedMouseButtons & 1 != 0, cursor: CGEventInjector.currentCursorLocation(),
                windowAt: window(at:), frameOf: Self.frame(of:)))
    }

    private func update(_ moved: MovedWindow?) {
        guard moved != current else { return }
        let was = current != nil
        current = moved
        if was != (moved != nil) {
            onChange?(moved != nil)
        }
    }

    private func window(at point: CGPoint) -> ListedWindow? {
        let front = Self.listedWindows().first { $0.frame.contains(point) }
        let isOwn = front?.process == ProcessInfo.processInfo.processIdentifier
        return isOwn == (watched == .own) ? front : nil
    }

    private static func frame(of id: CGWindowID) -> CGRect? {
        // The array holds the IDs themselves, not objects.
        var values: [UnsafeRawPointer?] = [UnsafeRawPointer(bitPattern: UInt(id))]
        let ids = CFArrayCreate(nil, &values, values.count, nil)
        let list = CGWindowListCreateDescriptionFromArray(ids) as? [[CFString: Any]]
        return list?.first.flatMap(listed)?.frame
    }

    /// The windows on screen, front to back.
    static func listedWindows() -> [ListedWindow] {
        let options: CGWindowListOption = [.optionOnScreenOnly, .excludeDesktopElements]
        let list = CGWindowListCopyWindowInfo(options, kCGNullWindowID) as? [[CFString: Any]] ?? []
        // Layer 0 holds the apps' ordinary windows; menus and overlays are above.
        return list.compactMap(listed)
    }

    private static func listed(_ info: [CFString: Any]) -> ListedWindow? {
        guard info[kCGWindowLayer] as? Int == 0, let id = info[kCGWindowNumber] as? CGWindowID,
            let process = info[kCGWindowOwnerPID] as? pid_t, let bounds = info[kCGWindowBounds] as? NSDictionary,
            let frame = CGRect(dictionaryRepresentation: bounds)
        else { return nil }
        return ListedWindow(id: id, process: process, frame: frame)
    }
}
