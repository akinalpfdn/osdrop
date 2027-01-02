import AppKit
import CoreBridge
import Testing

@testable import Osdrop

/// Windows of other computers from their opening to every way they end, with a mesh, windows and a
/// decoder in memory.
@MainActor
@Suite("Shown windows")
struct ShownWindowsControllerTests {
    private static let first = ShownWindowID(owner: GroupFixture.pc, id: 1)
    private static let second = ShownWindowID(owner: GroupFixture.pc, id: 2)
    private static let look = WindowLook(pixelWidth: 1600, pixelHeight: 1280, scalePercent: 200, title: "notes.txt")

    private let mesh = FakeShownMesh()
    private let windows = FakePictureWindows()
    private let dock = FakeDock()
    private let controller: ShownWindowsController

    init() {
        controller = ShownWindowsController(mesh: mesh, services: .fake(windows: windows, dock: dock)) { _ in }
    }

    /// As core does it: the feed knows the window before the app hears of it.
    private func open(_ id: ShownWindowID) throws -> FakePictureWindow {
        mesh.windowFrames.opened(id)
        controller.handle(.opened(id, Self.look, appName: "Notepad", grab: nil))
        return try #require(windows.all.last)
    }

    private func frame(_ time: UInt64, data: Data = Data([1])) -> WindowFrame {
        WindowFrame(data: data, isKeyframe: true, captureTimeMicroseconds: time)
    }

    private func waitUntil(_ condition: @MainActor () -> Bool) async throws {
        for _ in 0..<200 where !condition() {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(condition())
    }

    private static func png(side: Int) throws -> Data {
        let bitmap = NSBitmapImageRep(
            bitmapDataPlanes: nil, pixelsWide: side, pixelsHigh: side, bitsPerSample: 8, samplesPerPixel: 4,
            hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)
        return try #require(bitmap?.representation(using: .png, properties: [:]))
    }

    @Test("A window opens with its app's name and shows its frames, and its look and cursor follow")
    func showsAWindow() async throws {
        let window = try open(Self.first)
        #expect(window.isShown)
        #expect(window.appName == "Notepad")
        #expect(window.look == Self.look)
        #expect(mesh.calls.isEmpty, "nothing was missed")
        mesh.windowFrames.deliver(frame(5), of: Self.first)
        try await waitUntil { window.shownTimes == [5] }

        var changed = Self.look
        changed.title = "other.txt"
        controller.handle(.updated(Self.first, changed))
        controller.handle(.cursor(Self.first, .text))
        #expect(window.look == changed)
        #expect(window.cursor == .text)
    }

    @Test("Frames that came before the window are asked for again")
    func asksForAMissedKeyframe() throws {
        mesh.windowFrames.opened(Self.first)
        mesh.windowFrames.deliver(frame(1), of: Self.first)
        controller.handle(.opened(Self.first, Self.look, appName: "Notepad", grab: nil))
        #expect(mesh.calls == [.keyframe(Self.first)])
    }

    @Test("What happens in the window goes to its owner")
    func passesInputOn() throws {
        let window = try open(Self.first)
        let presence = WindowPresence(hovered: true, keyboard: false)
        window.link.presence(presence)
        window.link.input(.key(page: 7, usage: 4, action: 1), 0)
        window.link.resize(CGSize(width: 900, height: 700))
        #expect(
            mesh.calls == [
                .presence(Self.first, presence), .input(Self.first, .key(page: 7, usage: 4, action: 1)),
                .resize(Self.first, width: 900, height: 700),
            ])
    }

    @Test("Closing a window gives it back, once")
    func givesBack() throws {
        let window = try open(Self.first)
        window.link.close()
        window.link.close()
        #expect(!window.isShown)
        #expect(mesh.calls == [.giveBack(Self.first, .closedByUser)])
    }

    @Test("A window its owner ended closes, and is not given back")
    func closesWithItsOwner() throws {
        let window = try open(Self.first)
        controller.handle(.closed(Self.first))
        #expect(!window.isShown)
        window.link.close()
        controller.handle(.cursor(Self.first, .text))
        #expect(mesh.calls.isEmpty)
    }

    @Test("A frame that cannot be decoded asks for a keyframe; several in a row give the window back")
    func givesUpOnAPicture() async throws {
        let window = try open(Self.first)
        mesh.windowFrames.deliver(frame(1, data: Data()), of: Self.first)
        mesh.windowFrames.deliver(frame(2), of: Self.first)
        try await waitUntil { window.shownTimes == [2] }
        #expect(mesh.calls == [.keyframe(Self.first)])

        for time in 0..<UInt64(Tunables.ShownWindows.decodeFailures) {
            mesh.windowFrames.deliver(frame(time, data: Data()), of: Self.first)
        }
        try await waitUntil { mesh.calls.last == .giveBack(Self.first, .failed) }
        #expect(!window.isShown)
    }

    @Test("Osdrop is in the Dock while it shows windows, with the icon of the one used last")
    func followsTheDock() throws {
        let first = try open(Self.first)
        #expect(dock.isShown)
        #expect(dock.icon == nil, "Osdrop's own until the app's comes")
        controller.handle(.icon(Self.first, try Self.png(side: 32)))
        #expect(dock.icon?.size.width == 32)

        let second = try open(Self.second)
        controller.handle(.icon(Self.second, try Self.png(side: 64)))
        #expect(dock.icon?.size.width == 64)
        first.link.used()
        #expect(dock.icon?.size.width == 32)
        #expect(controller.activate())
        #expect(first.activations == 1)

        first.link.close()
        #expect(dock.icon?.size.width == 64)
        second.link.close()
        #expect(!dock.isShown)
        #expect(!controller.activate())
    }

    @Test("An icon that is no small PNG image is not shown")
    func refusesOtherIcons() throws {
        _ = try open(Self.first)
        controller.handle(.icon(Self.first, Data([0x89, 0x50, 0x4E, 0x47])))
        controller.handle(.icon(Self.first, try Self.png(side: 300)))
        #expect(dock.icon == nil)
    }

    @Test("Stopping closes every window")
    func stops() throws {
        let first = try open(Self.first)
        let second = try open(Self.second)
        controller.stop()
        #expect(!first.isShown && !second.isShown && !dock.isShown)
    }
}
