import AppKit
import CoreBridge
import Testing

@testable import Osdrop

/// Windows of other computers dragged here and back by their title bar, with a mesh, windows and
/// moves in memory.
@MainActor
@Suite("Shown window drags")
struct ShownWindowDragTests {
    @MainActor
    private final class Hand {
        var cursor = CGPoint(x: 2, y: 400)
        var releases: [CGPoint] = []
    }

    private static let id = ShownWindowID(owner: GroupFixture.pc, id: 1)
    private static let look = WindowLook(pixelWidth: 1600, pixelHeight: 1280, scalePercent: 200, title: "notes.txt")

    private let mesh = FakeShownMesh()
    private let windows = FakePictureWindows()
    private let watcher = FakeDragWatcher()
    private let hand = Hand()
    private let controller: ShownWindowsController

    init() {
        let hand = hand
        controller = ShownWindowsController(
            mesh: mesh, services: .fake(windows: windows, drags: watcher, cursor: { hand.cursor })
        ) { hand.releases.append($0) }
    }

    private func open(grab: Int?) throws -> FakePictureWindow {
        mesh.windowFrames.opened(Self.id)
        controller.handle(.opened(Self.id, Self.look, appName: "Notepad", grab: grab))
        return try #require(windows.all.last)
    }

    private func waitUntil(_ condition: @MainActor () -> Bool) async throws {
        for _ in 0..<200 where !condition() {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(condition())
    }

    /// The left button moves this window of Osdrop.
    private func move(_ number: CGWindowID, grab: CGFloat = 0.25) {
        watcher.move(MovedWindow(id: number, process: 1, original: FakeWindow.original, grab: grab))
    }

    @Test("A window dragged here opens under the cursor and follows it until it is let go")
    func comesHere() async throws {
        controller.handle(.held(true))
        let window = try open(grab: 400)
        #expect(window.holds.first == CGPoint(x: 2, y: 400))
        #expect(window.grab == 0.4)
        #expect(window.isShown)
        #expect(window.activations == 1)
        #expect(mesh.calls == [.dragStarted(Self.id)])

        hand.cursor = CGPoint(x: 300, y: 200)
        try await waitUntil { window.holds.last == CGPoint(x: 300, y: 200) }
        controller.handle(.held(false))
        #expect(mesh.calls.last == .dragStopped)
        hand.cursor = CGPoint(x: 900, y: 600)
        try await Task.sleep(for: .milliseconds(60))
        #expect(window.holds.last == CGPoint(x: 300, y: 200), "it stays where it was dropped")
        #expect(hand.releases.isEmpty, "nothing was pressed here")
    }

    @Test("A window let go before it was here opens under the cursor and stays")
    func comesLetGo() async throws {
        controller.handle(.held(true))
        controller.handle(.held(false))
        let window = try open(grab: 400)
        hand.cursor = CGPoint(x: 900, y: 600)
        try await Task.sleep(for: .milliseconds(60))
        #expect(window.holds == [CGPoint(x: 2, y: 400)])
        #expect(mesh.calls.isEmpty)
    }

    @Test("A window sent without dragging does not go under the cursor")
    func opensWithoutDragging() throws {
        let window = try open(grab: nil)
        #expect(window.holds.isEmpty)
        #expect(window.activations == 0)
        #expect(watcher.isRunning, "it can be dragged back")
        controller.handle(.closed(Self.id))
        #expect(!watcher.isRunning)
    }

    @Test("A window the user moves over the edge goes back held where it was, and is let go away from the edge")
    func goesBack() async throws {
        let window = try open(grab: nil)
        move(window.number)
        #expect(mesh.calls == [.dragStarted(Self.id)])
        hand.cursor = CGPoint(x: 0, y: 500)
        controller.handle(.taken(Self.id))
        #expect(mesh.calls.last == .giveBack(Self.id, .dragged(grab: 250)))
        #expect(window.isVanished)
        try await waitUntil { !window.isShown }
        #expect(hand.releases == [CGPoint(x: 60, y: 500)])
        watcher.move(nil)
        #expect(mesh.calls.count == 2, "core knows that the move ended")
    }

    @Test("A window that only passes through goes on without a press that never was")
    func passesThrough() async throws {
        controller.handle(.held(true))
        let window = try open(grab: 400)
        controller.handle(.taken(Self.id))
        controller.handle(.held(false))
        try await waitUntil { !window.isShown }
        #expect(mesh.calls == [.dragStarted(Self.id), .giveBack(Self.id, .dragged(grab: 400))])
        #expect(hand.releases.isEmpty)
    }

    @Test("Moving a window within this Mac is told and ends; Osdrop's other windows are no business of it")
    func movesHere() throws {
        let window = try open(grab: nil)
        move(window.number + 1)
        watcher.move(nil)
        #expect(mesh.calls.isEmpty)
        move(window.number)
        watcher.move(nil)
        #expect(mesh.calls == [.dragStarted(Self.id), .dragStopped])
        controller.handle(.taken(Self.id))
        #expect(window.isShown, "too late: the user let it go here")
    }

    @Test("A window its owner ends while it is moved ends the move")
    func endsWhileMoved() async throws {
        controller.handle(.held(true))
        let window = try open(grab: 400)
        controller.handle(.closed(Self.id))
        #expect(mesh.calls == [.dragStarted(Self.id), .dragStopped])
        let holds = window.holds.count
        hand.cursor = CGPoint(x: 900, y: 600)
        try await Task.sleep(for: .milliseconds(60))
        #expect(window.holds.count == holds)
    }
}
