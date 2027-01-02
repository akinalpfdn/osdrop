import CoreBridge
import CoreGraphics
import Testing

@testable import Osdrop

/// The mouse and keyboard of a shown window as input for its picture.
@MainActor
@Suite("Shown window input")
struct PictureInputTests {
    @MainActor
    private final class Log {
        var presences: [WindowPresence] = []
        var inputs: [ControlInput] = []
    }

    private let log = Log()
    private let input: PictureInput
    private static let a = HIDKey.keyboard(4)
    private static let still = CoordPoint(x: 0, y: 0)

    /// A picture at two pixels per point, in a view 100 points wider than it.
    init() {
        let log = log
        input = PictureInput(
            picture: CGSize(width: 1600, height: 1200), presence: { log.presences.append($0) },
            send: { log.inputs.append($0) })
        input.view = CGSize(width: 900, height: 600)
    }

    private func at(_ x: Int32, _ y: Int32) -> CoordPoint { CoordPoint(x: x * 16, y: y * 16) }

    @Test("Positions are pixels of the picture, and the space around it is not part of it")
    func placesTheCursor() {
        input.moved(to: CGPoint(x: 20, y: 300))
        #expect(log.inputs.isEmpty)
        input.moved(to: CGPoint(x: 50, y: 0))
        input.moved(to: CGPoint(x: 450, y: 300.25))
        #expect(
            log.inputs == [
                .pointer(position: at(0, 0), delta: Self.still),
                .pointer(position: CoordPoint(x: 800 * 16, y: 600 * 16 + 8), delta: Self.still),
            ])
        input.left()
        #expect(log.presences.map(\.hovered) == [false, true, false])
    }

    @Test("A button pressed in the picture keeps it hovered until it comes up, wherever that is")
    func holdsAButton() {
        input.button(0, isDown: true, clickCount: 2, at: CGPoint(x: 50, y: 10))
        input.moved(to: CGPoint(x: 10, y: 10))
        input.left()
        #expect(input.isHovered)
        input.button(0, isDown: false, clickCount: 2, at: CGPoint(x: 10, y: 10))
        #expect(!input.isHovered)
        #expect(
            log.inputs == [
                .button(0, isDown: true, clickCount: 2, position: at(0, 20)),
                .pointer(position: at(-80, 20), delta: Self.still),
                .button(0, isDown: false, clickCount: 2, position: at(-80, 20)),
            ])
        #expect(log.presences.map(\.hovered) == [true, false])
    }

    @Test("A press beside the picture and its release stay here")
    func ignoresPressesBeside() {
        input.button(0, isDown: true, clickCount: 1, at: CGPoint(x: 10, y: 10))
        input.button(0, isDown: false, clickCount: 1, at: CGPoint(x: 60, y: 10))
        input.button(40, isDown: true, clickCount: 1, at: CGPoint(x: 60, y: 10))
        #expect(log.inputs.isEmpty)
    }

    @Test("Scrolling goes to the picture under the cursor")
    func scrolls() {
        let delta = ScrollDelta(x: 0, y: -2, unit: .pixel, phase: .changed)
        input.scrolled(delta, at: CGPoint(x: 10, y: 10))
        input.scrolled(delta, at: CGPoint(x: 50, y: 10))
        #expect(log.inputs == [.scroll(ControlScroll.stroke(delta), position: at(0, 20))])
    }

    @Test("Keys go to the window that has the keyboard, and what was held before counts as pressed")
    func sendsKeys() {
        input.key(Self.a, .down)
        #expect(log.inputs.isEmpty)
        input.focused([.leftShift], isCapsLockOn: true)
        #expect(
            log.presences == [WindowPresence(hovered: false, keyboard: true, modifiers: 2, capsLock: true)])
        input.key(Self.a, .repeated)
        input.key(Self.a, .repeated)
        input.key(Self.a, .up)
        #expect(
            log.inputs == [
                .key(page: 7, usage: 4, action: 1), .key(page: 7, usage: 4, action: 3),
                .key(page: 7, usage: 4, action: 2),
            ])
        input.capsLock(false)
        input.capsLock(false)
        input.unfocused()
        #expect(log.presences.count == 3)
        #expect(log.presences.last == WindowPresence(hovered: false, keyboard: false))
    }
}

@Suite("Shown window size")
struct PictureSizingTests {
    private static let look = WindowLook(pixelWidth: 1972, pixelHeight: 1386, scalePercent: 200, title: "")
    private static let screen = CGSize(width: 1470, height: 900)

    @Test("A window is as many points as on its own computer, and fits the screen in its shape")
    func startsAsLargeAsThere() {
        let sizing = PictureSizing(Self.look)
        #expect(sizing.content(in: Self.screen) == CGSize(width: 986, height: 693))
        #expect(sizing.content(in: CGSize(width: 493, height: 900)) == CGSize(width: 493, height: 346))
    }

    @Test("The owner is asked for a size the user chose, not for the one it gave")
    func asksForAnotherSize() {
        var sizing = PictureSizing(Self.look)
        sizing.settled(CGSize(width: 986, height: 693))
        let asked = [
            CGSize(width: 987, height: 693),  // rounding
            CGSize(width: 1100.4, height: 693), CGSize(width: 1100, height: 693),  // asked for already
            .zero,
        ].map { sizing.resized($0) }
        #expect(asked == [nil, CGSize(width: 1100, height: 693), nil, nil])
    }

    @Test("The window follows another picture, and every answer to a size it asked for")
    func followsTheOwner() {
        var sizing = PictureSizing(Self.look)
        var renamed = Self.look
        renamed.title = "new"
        var larger = renamed
        larger.pixelWidth = 2200
        var follows = [sizing.follows(renamed)]
        _ = sizing.resized(CGSize(width: 1100, height: 693))
        follows += [sizing.follows(renamed), sizing.follows(renamed), sizing.follows(larger)]
        #expect(follows == [false, true, false, true], "the second answers, though the app kept its size")
        #expect(sizing.content(in: Self.screen).width == 1100)
    }
}
