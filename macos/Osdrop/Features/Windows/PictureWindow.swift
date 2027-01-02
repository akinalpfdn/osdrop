import AVFoundation
import AppKit
import CoreBridge

/// What a shown window reports to whoever opened it.
struct PictureWindowLink {
    let presence: @MainActor (WindowPresence) -> Void
    /// Input in the window, and how old it is in microseconds.
    let input: @MainActor (ControlInput, UInt64) -> Void
    /// The user gave it this size, in points.
    let resize: @MainActor (CGSize) -> Void
    /// The user wants to close it.
    let close: @MainActor () -> Void
    /// It became the window the user works in.
    let used: @MainActor () -> Void
}

/// A window of another computer as its controller drives it.
@MainActor
protocol PictureWindowing: AnyObject {
    nonisolated var sink: any FrameSink { get }
    /// The window server's number for it.
    var number: CGWindowID { get }
    /// Shows it in front, without taking the keyboard from the app the user works in.
    func show()
    /// Brings it up and gives it the keyboard.
    func activate()
    func setLook(_ look: WindowLook)
    func setCursor(_ kind: WindowCursorKind)
    /// Puts its title bar under the cursor, in global display points, held at `grab` of its width.
    func hold(at cursor: CGPoint, grab: CGFloat)
    /// Nothing of it is seen any more, though macOS may still move it.
    func vanish()
    func close()
}

/// An ordinary window of this Mac with another computer's picture. The cursor stays the Mac's, a
/// click gives the window the keyboard, and the close button or ⌘Q gives it back.
@MainActor
final class PictureWindow: NSObject, PictureWindowing, NSWindowDelegate {
    nonisolated let sink: any FrameSink
    let window: NSWindow
    private let content: PictureView
    private let renderer: RendererSink
    private let appName: String
    private let link: PictureWindowLink
    private let input: PictureInput
    private var sizing: PictureSizing
    /// The size changes because the picture's did.
    private var isFollowing = false
    /// The picture's size changed while the user drags an edge.
    private var followsLater = false
    private var asking: Task<Void, Never>?
    nonisolated(unsafe) private var keyMonitor: Any?  // set on the main actor; read there or in deinit
    private var translator = EventTranslator(layout: .current())

    init(_ look: WindowLook, appName: String, link: PictureWindowLink) {
        self.appName = appName
        self.link = link
        sizing = PictureSizing(look)
        input = PictureInput(picture: look.pixelSize, presence: link.presence) { event in
            link.input(event, Self.age(of: NSApp.currentEvent))
        }
        content = PictureView(input: input)
        renderer = RendererSink(renderer: content.displayLayer.sampleBufferRenderer)
        sink = renderer
        window = NSWindow(
            contentRect: .zero, styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered,
            defer: false)
        super.init()
        window.contentView = content
        window.delegate = self
        window.backgroundColor = Theme.PictureWindow.background
        window.contentMinSize = Theme.PictureWindow.smallestContent
        window.isReleasedWhenClosed = false
        window.isRestorable = false
        window.tabbingMode = .disallowed
        setTitle(look.title)
        place()
    }

    deinit {
        if let keyMonitor { NSEvent.removeMonitor(keyMonitor) }
    }

    // MARK: - PictureWindowing

    func show() {
        window.orderFrontRegardless()
    }

    func activate() {
        NSApp.activate()
        window.makeKeyAndOrderFront(nil)
    }

    func setLook(_ look: WindowLook) {
        setTitle(look.title)
        input.picture = look.pixelSize
        guard sizing.follows(look) else { return }
        if window.inLiveResize {
            followsLater = true
        } else {
            followPicture()
        }
    }

    func setCursor(_ kind: WindowCursorKind) {
        content.cursor = kind.cursor
    }

    var number: CGWindowID { CGWindowID(clamping: window.windowNumber) }

    func hold(at cursor: CGPoint, grab: CGFloat) {
        guard let primary = NSScreen.screens.first else { return }
        let corner = HeldWindow.origin(under: cursor, width: window.frame.width, grab: grab)
        window.setFrameTopLeftPoint(CGPoint(x: corner.x, y: primary.frame.height - corner.y))
    }

    func vanish() {
        window.alphaValue = 0
    }

    func close() {
        asking?.cancel()
        window.delegate = nil
        stopKeys()
        window.close()
    }

    // MARK: - Size and place

    private func setTitle(_ title: String) {
        window.title = title.isEmpty ? appName : title
    }

    /// In the middle of the screen the cursor is on, as large as on its own computer.
    private func place() {
        let cursor = NSEvent.mouseLocation
        let screen = NSScreen.screens.first { NSMouseInRect(cursor, $0.frame, false) } ?? NSScreen.main
        let area = screen?.visibleFrame ?? .zero
        let size = sizing.content(in: window.contentRect(forFrameRect: area).size)
        var frame = window.frameRect(forContentRect: CGRect(origin: .zero, size: size))
        frame.origin = CGPoint(x: (area.midX - frame.width / 2).rounded(), y: (area.midY - frame.height / 2).rounded())
        setFrame(frame)
    }

    /// Takes the size of the picture, its top left corner staying where it is. A full-screen window
    /// keeps its place, with the picture in its middle.
    private func followPicture() {
        guard !window.styleMask.contains(.fullScreen), let area = (window.screen ?? NSScreen.main)?.visibleFrame
        else { return }
        let size = sizing.content(in: window.contentRect(forFrameRect: area).size)
        var frame = window.frameRect(forContentRect: CGRect(origin: .zero, size: size))
        frame.origin = CGPoint(x: window.frame.minX, y: window.frame.maxY - frame.height)
        setFrame(frame)
    }

    private func setFrame(_ frame: CGRect) {
        isFollowing = true
        window.setFrame(frame, display: true)
        isFollowing = false
        input.view = content.bounds.size
        sizing.settled(content.bounds.size)  // macOS has smallest sizes of its own
    }

    func windowDidResize(_ notification: Notification) {
        input.view = content.bounds.size
        guard !isFollowing, !window.inLiveResize else { return }
        // Zoomed, tiled or on its way to or from full screen, which takes many steps.
        asking?.cancel()
        asking = Task { [weak self] in
            do {
                try await Task.sleep(for: Tunables.ShownWindows.resizeSettle)
            } catch {
                return  // another step followed
            }
            self?.askForSize()
        }
    }

    func windowDidEndLiveResize(_ notification: Notification) {
        asking?.cancel()
        askForSize()
    }

    private func askForSize() {
        if let wanted = sizing.resized(content.bounds.size) {
            followsLater = false  // the answer to this one counts
            link.resize(wanted)
        } else if followsLater {
            followsLater = false
            followPicture()
        }
    }

    // MARK: - Window

    func windowShouldClose(_ sender: NSWindow) -> Bool {
        link.close()
        return false  // the controller closes it
    }

    func windowDidChangeOcclusionState(_ notification: Notification) {
        if window.occlusionState.contains(.visible) {
            renderer.restore()
        }
    }

    func windowDidBecomeKey(_ notification: Notification) {
        let flags = CGEventSource.flagsState(.combinedSessionState)
        let held = ModifierKeys.state(from: flags)
        translator = EventTranslator(layout: .current(), modifiers: held)
        startKeys()
        input.focused(held, isCapsLockOn: flags.contains(.maskAlphaShift))
        link.used()
    }

    func windowDidResignKey(_ notification: Notification) {
        stopKeys()
        input.unfocused()
    }

    // MARK: - Keyboard

    /// Takes keys before the app does: its menu would act on ⌘ shortcuts meant for the other
    /// computer, and no window hears of a key that comes up while ⌘ is held.
    private func startKeys() {
        guard keyMonitor == nil else { return }
        keyMonitor = NSEvent.addLocalMonitorForEvents(matching: [.keyDown, .keyUp, .flagsChanged]) {
            [weak self] event in
            let isTaken = MainActor.assumeIsolated { self?.take(event) ?? false }
            return isTaken ? nil : event
        }
    }

    private func stopKeys() {
        if let keyMonitor { NSEvent.removeMonitor(keyMonitor) }
        keyMonitor = nil
    }

    private func take(_ event: NSEvent) -> Bool {
        guard window.isKeyWindow, let source = event.cgEvent else { return false }
        if event.type == .flagsChanged {
            input.capsLock(event.modifierFlags.contains(.capsLock))
        } else if event.type == .keyDown, Self.isQuit(event) {
            link.close()
            return true
        }
        for case .key(let key, let action) in translator.translate(source)
        where key != .keyboard(ModifierKeys.capsLockUsage) {  // it travels as a state
            input.key(key, action)
        }
        return true
    }

    /// ⌘Q, which quits an app: here the app is on the other computer and only the window goes.
    private static func isQuit(_ event: NSEvent) -> Bool {
        event.modifierFlags.intersection([.command, .shift, .option, .control]) == .command
            && event.charactersIgnoringModifiers?.lowercased() == "q"
    }

    private static func age(of event: NSEvent?) -> UInt64 {
        guard let event, event.timestamp > 0 else { return 0 }
        return UInt64(max(ProcessInfo.processInfo.systemUptime - event.timestamp, 0) * 1_000_000)
    }
}

extension WindowLook {
    fileprivate var pixelSize: CGSize { CGSize(width: Int(pixelWidth), height: Int(pixelHeight)) }
}

/// The picture, and the mouse over it.
final class PictureView: NSView {
    let displayLayer = AVSampleBufferDisplayLayer()
    /// Shown while the cursor is over the picture.
    var cursor = NSCursor.arrow {
        didSet {
            if input.isHovered {
                cursor.set()  // it may rest there
            }
        }
    }
    private let input: PictureInput

    init(input: PictureInput) {
        self.input = input
        super.init(frame: .zero)
        wantsLayer = true
        layer?.backgroundColor = Theme.PictureWindow.background.cgColor
        displayLayer.videoGravity = .resizeAspect
        layer?.addSublayer(displayLayer)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { nil }

    override var isFlipped: Bool { true }
    override var acceptsFirstResponder: Bool { true }
    /// The app on the other computer decides what a click does, also the one that brings it up.
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func layout() {
        super.layout()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        displayLayer.frame = bounds
        CATransaction.commit()
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(
            NSTrackingArea(
                rect: .zero, options: [.mouseMoved, .mouseEnteredAndExited, .activeAlways, .inVisibleRect],
                owner: self))
        // Cursor updates come only to the key window's areas.
        addTrackingArea(
            NSTrackingArea(rect: .zero, options: [.cursorUpdate, .activeInKeyWindow, .inVisibleRect], owner: self))
    }

    override func cursorUpdate(with event: NSEvent) { showCursor() }
    override func mouseEntered(with event: NSEvent) { moved(event) }
    override func mouseMoved(with event: NSEvent) { moved(event) }
    override func mouseDragged(with event: NSEvent) { moved(event) }
    override func rightMouseDragged(with event: NSEvent) { moved(event) }
    override func otherMouseDragged(with event: NSEvent) { moved(event) }

    override func mouseExited(with event: NSEvent) {
        input.left()
        showCursor()
    }

    override func mouseDown(with event: NSEvent) { button(event, isDown: true) }
    override func mouseUp(with event: NSEvent) { button(event, isDown: false) }
    override func rightMouseDown(with event: NSEvent) { button(event, isDown: true) }
    override func rightMouseUp(with event: NSEvent) { button(event, isDown: false) }
    override func otherMouseDown(with event: NSEvent) { button(event, isDown: true) }
    override func otherMouseUp(with event: NSEvent) { button(event, isDown: false) }

    override func scrollWheel(with event: NSEvent) {
        guard let source = event.cgEvent, let delta = EventTranslator.scroll(source) else { return }
        input.scrolled(delta, at: point(of: event))
    }

    private func moved(_ event: NSEvent) {
        input.moved(to: point(of: event))
        showCursor()
    }

    private func button(_ event: NSEvent, isDown: Bool) {
        input.button(event.buttonNumber, isDown: isDown, clickCount: event.clickCount, at: point(of: event))
    }

    private func showCursor() {
        (input.isHovered ? cursor : .arrow).set()
    }

    private func point(of event: NSEvent) -> CGPoint {
        convert(event.locationInWindow, from: nil)
    }
}
