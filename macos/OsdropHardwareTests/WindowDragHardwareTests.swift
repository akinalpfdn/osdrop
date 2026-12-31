import AppKit
import ApplicationServices
import Testing

@testable import Osdrop

/// What dragging a window across needs from macOS, on the real window server (DEVPLAN Phase 25):
/// telling which window the left button moves, letting it go at the edge without tiling it, while
/// this Mac's input is captured, and finding windows through Accessibility. Runs only through the
/// `OsdropHardware` scheme; nobody may touch the mouse meanwhile.
///
/// Every test prints what it measured on lines starting with "MEASURED".
@MainActor
@Suite(
    "A dragged window on real hardware", .serialized,
    .enabled(if: AXIsProcessTrusted(), "Osdrop needs Accessibility access"))
struct WindowDragHardwareTests {
    private let injector = CGEventInjector()

    private func measured(_ text: String) {
        print("MEASURED \(text)")
    }

    /// A resizable window in the middle of the main display, as macOS tiles them.
    private func makeWindow() -> NSWindow {
        let screen = NSScreen.screens.first?.visibleFrame ?? NSRect(x: 0, y: 0, width: 800, height: 600)
        let window = NSWindow(
            contentRect: NSRect(x: screen.midX - 250, y: screen.midY - 150, width: 500, height: 300),
            styleMask: [.titled, .closable, .resizable], backing: .buffered, defer: false)
        window.title = "Osdrop hardware test"
        window.isReleasedWhenClosed = false
        NSApp.activate()
        window.makeKeyAndOrderFront(nil)
        window.orderFrontRegardless()  // macOS may refuse to activate the test app
        return window
    }

    /// The middle of the window's title bar, in global display coordinates.
    private func titleBar(of window: NSWindow) -> CGPoint {
        let primaryHeight = NSScreen.screens.first?.frame.height ?? 0
        return CGPoint(x: window.frame.midX, y: primaryHeight - window.frame.maxY + 14)
    }

    /// The side of the main display that no other display touches at the window's height.
    private func freeEdge(at height: CGFloat) -> CGFloat? {
        let main = CGDisplayBounds(CGMainDisplayID())
        let others = CGScreenDescriber.userDisplays().map { CGDisplayBounds($0) }
        return [(main.maxX - 1, main.maxX + 5), (main.minX, main.minX - 5)].first { _, beyond in
            !others.contains { $0.contains(CGPoint(x: beyond, y: height)) }
        }?.0
    }

    /// Drags the window by its title bar to the free edge and holds it there; where the cursor is.
    private func dragToEdge(_ window: NSWindow) async throws -> CGPoint {
        let start = titleBar(of: window)
        let edge = CGPoint(x: try #require(freeEdge(at: start.y)), y: start.y)
        // Never a press into a window of the user's that covers this one.
        let front = WindowServerDragWatcher.listedWindows().first { $0.frame.contains(start) }
        try #require(front?.id == CGWindowID(window.windowNumber), "the test's window is not in front")
        injector.moveCursor(to: start)
        try await Task.sleep(for: .milliseconds(100))
        injector.button(.left, isDown: true, at: start)
        try await Task.sleep(for: .milliseconds(100))
        for step in 1...30 {
            injector.moveCursor(to: CGPoint(x: start.x + (edge.x - start.x) * CGFloat(step) / 30, y: start.y))
            try await Task.sleep(for: .milliseconds(12))
        }
        try await Task.sleep(for: .milliseconds(700))  // macOS offers to tile it by now
        try #require(abs(titleBar(of: window).x - edge.x) < 20, "the window did not follow the cursor")
        return edge
    }

    @Test("A window held at the edge is known and let go there at its own size, also while captured")
    func leavesTheEdge() async throws {
        let home = CGEventInjector.currentCursorLocation()
        let window = makeWindow()
        let watcher = WindowServerDragWatcher(watchesOwnWindows: true)
        let capture = EventTapCapture()
        watcher.start()
        try capture.start(layout: .current())
        defer {
            injector.releaseAll()
            capture.stop()
            watcher.stop()
            window.orderOut(nil)
            injector.placeCursor(at: home)
        }
        try await Task.sleep(for: .milliseconds(300))
        let size = window.frame.size
        let edge = try await dragToEdge(window)
        let moved = watcher.current
        measured("at the edge \(edge): \(String(describing: moved)), window \(window.frame)")
        #expect(moved?.id == CGWindowID(window.windowNumber))
        #expect(moved?.original.size == size)

        capture.setMode(.capture)
        let main = CGDisplayBounds(CGMainDisplayID())
        let inside = CGPoint(x: edge.x < main.midX ? main.minX + 60 : main.maxX - 60, y: edge.y)
        await injector.endWindowMove(at: inside, returningTo: edge)
        for _ in 0..<4 {
            capture.heartbeat()
            try await Task.sleep(for: .milliseconds(250))
        }
        measured(
            "let go while captured: window \(window.frame), cursor \(CGEventInjector.currentCursorLocation()), "
                + "buttons \(NSEvent.pressedMouseButtons), mode \(capture.mode)")
        #expect(window.frame.size == size, "macOS did not tile it")
        #expect(NSEvent.pressedMouseButtons == 0)
        #expect(watcher.current == nil)
        #expect(capture.mode == .capture, "the capture went on")
        capture.setMode(.observe)
    }

    /// Says whether moving away from the edge first is needed at all; the user may have turned
    /// tiling off.
    @Test("What macOS does with a window let go right at the edge")
    func letGoAtTheEdge() async throws {
        let home = CGEventInjector.currentCursorLocation()
        let window = makeWindow()
        defer {
            injector.releaseAll()
            window.orderOut(nil)
            injector.placeCursor(at: home)
        }
        try await Task.sleep(for: .milliseconds(300))
        let size = window.frame.size
        let edge = try await dragToEdge(window)
        injector.button(.left, isDown: false, at: edge)
        try await Task.sleep(for: .seconds(1))
        measured("let go at the edge: \(size) became \(window.frame.size), tiled \(window.frame.size != size)")
    }

    @Test("Windows of other apps are found through Accessibility where the window server says they are")
    func findsWindows() {
        let own = ProcessInfo.processInfo.processIdentifier
        let started = ContinuousClock.now
        let listed = WindowServerDragWatcher.listedWindows().filter { $0.process != own && $0.frame.height > 100 }
        let took = ContinuousClock.now - started
        let found = listed.filter { window in
            NSRunningApplication(processIdentifier: window.process).flatMap {
                AccessibilityWindow(of: $0, at: window.frame)
            } != nil
        }
        measured("\(found.count) of \(listed.count) windows found; listing them took \(took)")
        #expect(listed.isEmpty || !found.isEmpty)
    }
}
