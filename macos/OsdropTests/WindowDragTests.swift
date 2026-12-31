import CoreBridge
import CoreGraphics
import Foundation
import Testing

@testable import Osdrop

/// Windows dragged across the edge by their title bar, with a window, display and mesh in memory.
@MainActor
@Suite("Window drags")
struct WindowDragTests {
    private let watcher = FakeDragWatcher()
    private let staging = FakeStaging()
    private let mesh = FakeWindowMesh()
    private let input = WindowInputFixture()
    private let pc = GroupFixture.pc
    private let released = Released()

    @MainActor
    private final class Released {
        var points: [CGPoint] = []
    }

    private func makeController() -> WindowSharingController {
        WindowSharingController(
            mesh: mesh, services: .fake(staging: staging, input: input, drags: watcher),
            releaseMove: { [released] point in released.points.append(point) }, nameOf: { _ in "PC" })
    }

    private func waitUntil(_ condition: @MainActor () -> Bool) async throws {
        for _ in 0..<200 where !condition() {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(condition())
    }

    /// Moves the window over the right edge of the Mac's 1470 points and lets it go to the PC.
    private func dragAway(_ controller: WindowSharingController) async throws {
        watcher.move(FakeDragWatcher.moved)
        watcher.window?.frame?.origin = CGPoint(x: 1_200, y: 300)
        input.cursor = CGPoint(x: 1_469, y: 310)
        controller.handle(.taken(by: pc))
        try await waitUntil { controller.windows.count == 1 }
        watcher.move(nil)
    }

    @Test("Moves are watched and told only while a connected computer shows windows")
    func watchesForViewers() {
        let controller = makeController()
        #expect(!watcher.isRunning)
        controller.setViewers(true)
        #expect(watcher.isRunning)
        watcher.move(FakeDragWatcher.moved)
        watcher.move(nil)
        #expect(mesh.calls == [.dragStarted, .dragStopped])
        controller.setViewers(false)
        #expect(!watcher.isRunning)
    }

    @Test("A carried window is let go away from the edge and opens there before its display is ready")
    func goesAway() async throws {
        let controller = makeController()
        let window = try #require(watcher.window)
        staging.whileMaking = { [mesh] in
            guard case .share(let look, _, let grab, _) = mesh.calls.last else {
                Issue.record("the other computer does not know the window yet")
                return
            }
            #expect(grab == 250)
            #expect(look.pixelWidth == 1_800, "its size before the drag, whatever macOS made of it at the edge")
        }
        try await dragAway(controller)
        #expect(released.points == [CGPoint(x: 1_410, y: 310)])
        #expect(window.frame?.origin == CGPoint(x: 1_470, y: 981), "on its own display")
        #expect(controller.notice == nil)

        controller.bringBack(1)
        #expect(window.frame == FakeWindow.original, "where it was before the drag")
    }

    @Test("A window dragged back lands under the cursor and follows it until it is let go")
    func comesBack() async throws {
        let controller = makeController()
        let window = try #require(watcher.window)
        try await dragAway(controller)
        controller.handle(.presence(1, hovered: false, keyboard: true))
        controller.handle(.held(true))
        input.cursor = CGPoint(x: 1_469, y: 400)
        controller.handle(.returned(1, .dragged(grab: 500)))
        #expect(window.frame == CGRect(x: 1_019, y: 386, width: 900, height: 600))
        #expect(staging.open.isEmpty)
        #expect(controller.windows.isEmpty)
        #expect(controller.notice == nil)
        #expect(!input.injector.calls.contains { if case .place = $0 { true } else { false } }, "the cursor stays")

        input.cursor = CGPoint(x: 800, y: 300)
        try await waitUntil { window.frame?.origin == CGPoint(x: 350, y: 286) }
        controller.handle(.held(false))
        #expect(mesh.calls.last == .dragStopped)
        input.cursor = CGPoint(x: 100, y: 100)
        try await Task.sleep(for: .milliseconds(60))
        #expect(window.frame?.origin == CGPoint(x: 350, y: 286), "it stays where it was dropped")
    }

    @Test("A window let go before it came back lands under the cursor and stays")
    func comesBackLetGo() async throws {
        let controller = makeController()
        let window = try #require(watcher.window)
        try await dragAway(controller)
        controller.handle(.held(true))
        controller.handle(.held(false))
        input.cursor = CGPoint(x: 700, y: 400)
        controller.handle(.returned(1, .dragged(grab: 0)))
        #expect(window.frame?.origin == CGPoint(x: 700, y: 386))
        input.cursor = CGPoint(x: 100, y: 100)
        try await Task.sleep(for: .milliseconds(60))
        #expect(window.frame?.origin == CGPoint(x: 700, y: 386))
    }

    @Test("A window that follows the cursor leaves again, and still knows its first place")
    func leavesAgain() async throws {
        let controller = makeController()
        let window = try #require(watcher.window)
        try await dragAway(controller)
        controller.handle(.held(true))
        controller.handle(.returned(1, .dragged(grab: 100)))
        controller.handle(.taken(by: pc))
        controller.handle(.held(false))
        try await waitUntil { controller.windows.map(\.id) == [2] }
        #expect(released.points.count == 1, "nothing was pressed here")
        controller.bringBack(2)
        #expect(window.frame == FakeWindow.original)
    }

    @Test("What the other computer says before the picture is there is not lost")
    func remembersEarlyPresence() async throws {
        let controller = makeController()
        staging.whileMaking = {
            controller.handle(.presence(1, hovered: false, keyboard: true))
            controller.handle(.resize(1, width: 1_000, height: 700))
        }
        try await dragAway(controller)
        try await waitUntil { staging.stages.first?.resizes == 1 }
        controller.handle(.input(1, .key(page: 7, usage: 4, action: 1)))
        #expect(input.injector.calls.contains(.key(.keyboard(4), .down)))
    }

    @Test("A computer that refuses the cursor does not keep the window it carried")
    func refusedCursor() async throws {
        let controller = makeController()
        let window = try #require(watcher.window)
        staging.whileMaking = { controller.cursorRefused() }
        watcher.move(FakeDragWatcher.moved)
        controller.handle(.taken(by: pc))
        try await waitUntil { mesh.calls.contains(.close(1, .broughtBack)) }
        #expect(window.frame == FakeWindow.original)
        #expect(controller.windows.isEmpty)
    }

    @Test("A dragged window without a display is closed on the other computer")
    func noDisplay() async throws {
        let controller = makeController()
        staging.error = .notReady
        watcher.move(FakeDragWatcher.moved)
        controller.handle(.taken(by: pc))
        try await waitUntil { mesh.calls.contains(.close(1, .failed)) }
        #expect(controller.notice == .failed)
    }
}

@Suite("Telling a moved window apart")
struct WindowMoveDetectorTests {
    private static let window = ListedWindow(id: 7, process: 1, frame: CGRect(x: 100, y: 80, width: 800, height: 600))
    private var detector = WindowMoveDetector()

    private mutating func look(
        _ cursor: CGPoint, _ frame: CGRect, down: Bool = true, over window: ListedWindow? = window
    ) -> MovedWindow? {
        detector.check(isLeftDown: down, cursor: cursor, windowAt: { _ in window }, frameOf: { _ in frame })
    }

    @Test("A window that changes its place and keeps its size is moved, until the button is up")
    mutating func moved() {
        let start = Self.window.frame
        #expect(look(CGPoint(x: 300, y: 90), start) == nil)
        #expect(look(CGPoint(x: 310, y: 95), start) == nil, "the app has not followed yet")
        let moved = look(CGPoint(x: 320, y: 100), start.offsetBy(dx: 20, dy: 10))
        #expect(moved == MovedWindow(id: 7, process: 1, original: start, grab: 0.25))
        #expect(look(CGPoint(x: 330, y: 100), start.offsetBy(dx: 30, dy: 10)) == moved)
        #expect(look(CGPoint(x: 330, y: 100), start, down: false) == nil)
        #expect(look(CGPoint(x: 340, y: 100), start.offsetBy(dx: 30, dy: 10)) == nil, "a new press")
    }

    @Test("Resizing from any side is no move")
    mutating func resized() {
        var frame = Self.window.frame
        #expect(look(CGPoint(x: 100, y: 300), frame) == nil)
        for step in 1...4 {
            frame.origin.x -= 10
            frame.size.width += 10
            #expect(look(CGPoint(x: 100 - step * 10, y: 300), frame) == nil)
        }
    }

    @Test("A tiled window that takes its own size back as it is pulled away is moved")
    mutating func untiled() {
        #expect(look(CGPoint(x: 300, y: 90), Self.window.frame) == nil)
        let own = CGRect(x: 250, y: 100, width: 500, height: 400)
        #expect(look(CGPoint(x: 320, y: 110), own) == nil)
        #expect(look(CGPoint(x: 330, y: 110), own.offsetBy(dx: 10, dy: 0))?.original == Self.window.frame)
    }

    @Test("Neither a still window nor a press over none is a move")
    mutating func still() {
        #expect(look(CGPoint(x: 300, y: 300), Self.window.frame) == nil)
        #expect(look(CGPoint(x: 900, y: 300), Self.window.frame) == nil)
        #expect(look(.zero, .zero, down: false) == nil)
        #expect(look(.zero, .zero, over: nil) == nil)
        #expect(look(CGPoint(x: 5, y: 5), CGRect(x: 1, y: 1, width: 9, height: 9), over: nil) == nil)
    }
}
