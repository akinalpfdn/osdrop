import Foundation
import Testing

@testable import CoreBridge

@Suite("Frames of shown windows")
struct WindowFrameFeedTests {
    private let window = ShownWindowID(owner: DeviceID(validated: [UInt8](repeating: 1, count: 16)), id: 3)
    private let frame = WindowFrame(data: Data([1]), isKeyframe: true, captureTimeMicroseconds: 1)

    private final class Taken: @unchecked Sendable {
        private let lock = NSLock()
        private var count = 0
        func add() { lock.withLock { count += 1 } }
        var value: Int { lock.withLock { count } }
    }

    @Test("Frames reach the window that takes them; it hears of the ones before")
    func deliversFrames() {
        let feed = WindowFrameFeed()
        let taken = Taken()
        feed.opened(window)
        feed.deliver(frame, of: window)
        #expect(feed.connect(window) { _ in taken.add() }, "one came too early")
        feed.deliver(frame, of: window)
        #expect(taken.value == 1)
        feed.ended(window)
        feed.deliver(frame, of: window)
        #expect(taken.value == 1)
    }

    @Test("A window that ended, or had no frame yet, needs no keyframe")
    func connectsWithoutFrames() {
        let feed = WindowFrameFeed()
        let taken = Taken()
        feed.opened(window)
        #expect(!feed.connect(window) { _ in taken.add() })
        feed.ended(window)
        #expect(!feed.connect(window) { _ in taken.add() })
        feed.deliver(frame, of: window)
        #expect(taken.value == 0)
    }
}
