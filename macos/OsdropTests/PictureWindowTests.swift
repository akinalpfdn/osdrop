import AppKit
import CoreBridge
import Testing

@testable import Osdrop

/// The real window of another computer's picture, never put on the screen.
@MainActor
@Suite("Picture window", .serialized)
struct PictureWindowTests {
    @MainActor
    private final class Log {
        var inputs: [ControlInput] = []
        var presences: [WindowPresence] = []
        var sizes: [CGSize] = []
        var closes = 0
    }

    private let log = Log()
    private let picture: PictureWindow
    private static let look = WindowLook(pixelWidth: 1000, pixelHeight: 800, scalePercent: 200, title: "notes.txt")

    init() {
        let log = log
        picture = PictureWindow(
            Self.look, appName: "Notepad",
            link: PictureWindowLink(
                presence: { log.presences.append($0) }, input: { input, _ in log.inputs.append(input) },
                resize: { log.sizes.append($0) }, close: { log.closes += 1 }, used: {}))
    }

    private var contentSize: CGSize { picture.window.contentView?.bounds.size ?? .zero }

    private func mouse(_ type: NSEvent.EventType, at point: CGPoint) throws -> NSEvent {
        // Window coordinates count from the bottom.
        try #require(
            NSEvent.mouseEvent(
                with: type, location: CGPoint(x: point.x, y: contentSize.height - point.y), modifierFlags: [],
                timestamp: 0, windowNumber: picture.window.windowNumber, context: nil, eventNumber: 0, clickCount: 1,
                pressure: 1))
    }

    @Test("It opens as large as on its own computer, with its title or its app's name")
    func opens() {
        #expect(contentSize == CGSize(width: 500, height: 400))
        #expect(picture.window.title == "notes.txt")
        var unnamed = Self.look
        unnamed.title = ""
        picture.setLook(unnamed)
        #expect(picture.window.title == "Notepad")
        #expect(log.sizes.isEmpty)
    }

    @Test("It takes the size its owner gives it without asking for it, its top left corner staying")
    func followsItsOwner() async throws {
        let corner = CGPoint(x: picture.window.frame.minX, y: picture.window.frame.maxY)
        var larger = Self.look
        larger.pixelWidth = 1200
        larger.pixelHeight = 1000
        picture.setLook(larger)
        #expect(contentSize == CGSize(width: 600, height: 500))
        #expect(CGPoint(x: picture.window.frame.minX, y: picture.window.frame.maxY) == corner)
        try await Task.sleep(for: Tunables.ShownWindows.resizeSettle * 2)
        #expect(log.sizes.isEmpty)
    }

    @Test("A size that changes in steps is asked for once, and the answer is taken")
    func asksForItsSize() async throws {
        for width in [520, 560, 640] {
            picture.window.setContentSize(CGSize(width: width, height: 480))
        }
        for _ in 0..<200 where log.sizes.isEmpty {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(log.sizes == [CGSize(width: 640, height: 480)])
        picture.setLook(Self.look)
        #expect(contentSize == CGSize(width: 500, height: 400), "the app kept its size")
    }

    @Test("Mouse events of the window are input in pixels of the picture")
    func passesTheMouse() throws {
        let view = try #require(picture.window.contentView)
        view.mouseMoved(with: try mouse(.mouseMoved, at: CGPoint(x: 10, y: 20)))
        view.mouseDown(with: try mouse(.leftMouseDown, at: CGPoint(x: 10, y: 20)))
        view.mouseUp(with: try mouse(.leftMouseUp, at: CGPoint(x: 11, y: 20)))
        let place = CoordPoint(x: 320, y: 640)
        #expect(
            log.inputs == [
                .pointer(position: place, delta: CoordPoint(x: 0, y: 0)),
                .button(0, isDown: true, clickCount: 1, position: place),
                .button(0, isDown: false, clickCount: 1, position: CoordPoint(x: 352, y: 640)),
            ])
        #expect(log.presences == [WindowPresence(hovered: true, keyboard: false)])
    }

    @Test("Its title bar goes under the cursor, held where the other computer's window was")
    func isHeld() throws {
        let height = try #require(NSScreen.screens.first).frame.height
        picture.hold(at: CGPoint(x: 400, y: 300), grab: 0.5)
        let frame = picture.window.frame
        #expect(frame.midX == 400)
        let top: CGFloat = height - 300 + Tunables.Windows.titleBarGrab
        #expect(frame.maxY == top)
        #expect(contentSize == CGSize(width: 500, height: 400))
        #expect(log.sizes.isEmpty)
    }

    @Test("The close button asks, and leaves closing to the controller")
    func asksToClose() {
        #expect(!picture.windowShouldClose(picture.window))
        #expect(log.closes == 1)
    }

    @Test("Every kind of cursor has one on this Mac")
    func hasCursors() {
        for kind in WindowCursorKind.allCases {
            #expect(kind.cursor.image.isValid)
        }
    }
}
