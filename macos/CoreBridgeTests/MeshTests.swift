import CoreBridge
import Foundation
import Testing

/// Two meshes on loopback, as the app drives them: they pair with a code, form a group, share
/// their screens and an arrangement, and report it all through the event stream.
@Suite("Mesh through CoreBridge")
struct MeshTests {
    /// Collects events until `condition` holds or 5 s pass.
    private actor Recorder<Event: Sendable> {
        private(set) var events: [Event] = []

        func record(_ event: Event) { events.append(event) }

        func wait(for condition: @Sendable ([Event]) -> Bool) async -> Bool {
            for _ in 0..<500 {
                if condition(events) { return true }
                // A cancelled sleep only ends the wait early; the test checks the condition anyway.
                try? await Task.sleep(for: .milliseconds(10))
            }
            return condition(events)
        }
    }

    private static func listen(to mesh: Mesh) -> Recorder<MeshEvent> {
        record(mesh.events)
    }

    private static func record<Event: Sendable>(_ stream: AsyncStream<Event>) -> Recorder<Event> {
        let recorder = Recorder<Event>()
        Task {
            for await event in stream {
                await recorder.record(event)
            }
        }
        return recorder
    }

    private static func code(in events: [MeshEvent]) -> (connection: UInt64, code: UInt32)? {
        for event in events {
            if case .pairingCode(let connection, let code, _) = event { return (connection, code) }
        }
        return nil
    }

    private static func monitor(width: Int32, height: Int32) -> ScreenMonitor {
        let frame = CoordRect(x: 0, y: 0, width: width * 16, height: height * 16)
        return ScreenMonitor(
            key: [UInt8](repeating: 7, count: 16), frame: frame, native: frame, pixelWidth: UInt16(width * 2),
            pixelHeight: UInt16(height * 2), isPrimary: true)
    }

    @Test("Two computers pair into a group and share an arrangement")
    func pairsAndArranges() async throws {
        let mac = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Mac"))
        let other = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Other Mac"))
        let macEvents = Self.listen(to: mac)
        let otherEvents = Self.listen(to: other)
        #expect(mac.listenPort != 0)
        #expect(try mac.groupID() == nil)

        let connection = try other.pair(host: "127.0.0.1", port: mac.listenPort)
        #expect(await macEvents.wait { Self.code(in: $0) != nil })
        #expect(await otherEvents.wait { Self.code(in: $0) != nil })
        let macCode = try #require(Self.code(in: await macEvents.events))
        let otherCode = try #require(Self.code(in: await otherEvents.events))
        #expect(macCode.code == otherCode.code)
        #expect(otherCode.connection == connection)
        try other.confirmPairing(connection, accepted: true)
        try mac.confirmPairing(macCode.connection, accepted: true)

        #expect(
            await macEvents.wait { events in
                events.contains { if case .peerConnected = $0 { true } else { false } }
            })
        #expect(
            await macEvents.wait { events in
                events.contains { if case .groupChanged(_, let id) = $0 { id != nil } else { false } }
            })
        let group = try mac.groupID()
        #expect(group != nil)
        let members = try mac.members()
        #expect(members.count == 2)
        #expect(members.contains { $0.isSelf && $0.deviceID == mac.deviceID })
        #expect(members.contains { !$0.isSelf && $0.isConnected && $0.name == "Other Mac" })

        try mac.setScreens([Self.monitor(width: 1470, height: 956)])
        try other.setScreens([Self.monitor(width: 1512, height: 982)])
        #expect(
            await macEvents.wait { events in
                events.contains { if case .layoutChanged = $0 { true } else { false } }
            })
        var placed = false
        for _ in 0..<200 where !placed {
            placed = try mac.layout().count == 2 && mac.layout().allSatisfy { $0.placement != nil }
            if !placed { try await Task.sleep(for: .milliseconds(10)) }
        }
        #expect(placed)
        #expect(throws: CoreError.invalidArgument) { try mac.setLayout([]) }
    }

    @Test("A member fetches a folder another member offers")
    func movesFiles() async throws {
        let source = FileManager.default.temporaryDirectory.appending(path: "osdrop-source-\(UUID())")
        let destination = FileManager.default.temporaryDirectory.appending(path: "osdrop-destination-\(UUID())")
        defer {
            try? FileManager.default.removeItem(at: source)
            try? FileManager.default.removeItem(at: destination)
        }
        let folder = source.appending(path: "Photos")
        try FileManager.default.createDirectory(at: folder.appending(path: "2024"), withIntermediateDirectories: true)
        try FileManager.default.createDirectory(at: destination, withIntermediateDirectories: true)
        let content = Data((0..<200_000).map { UInt8(truncatingIfNeeded: $0) })
        try content.write(to: folder.appending(path: "2024/beach.raw"))

        let mac = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Mac"))
        let other = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Other Mac"))
        let macEvents = Self.listen(to: mac)
        let otherEvents = Self.listen(to: other)
        let connection = try other.pair(host: "127.0.0.1", port: mac.listenPort)
        #expect(await macEvents.wait { Self.code(in: $0) != nil })
        let macCode = try #require(Self.code(in: await macEvents.events))
        try other.confirmPairing(connection, accepted: true)
        try mac.confirmPairing(macCode.connection, accepted: true)
        #expect(
            await otherEvents.wait { events in
                events.contains { if case .peerConnected = $0 { true } else { false } }
            })

        let item = TransferItem(kind: .drag, objectID: 1, index: 0)
        try mac.offer(item, files: [folder], to: [other.deviceID])
        #expect(
            await macEvents.wait { events in
                events.contains {
                    if case .offerReady(item, .success(let summary)) = $0 {
                        summary.totalBytes == 200_000
                    } else {
                        false
                    }
                }
            })
        let id = try other.receive(item, from: mac.deviceID, into: destination)
        #expect(
            await otherEvents.wait { events in
                events.contains { if case .transferFinished(id, .success) = $0 { true } else { false } }
            })
        let finished = await otherEvents.events.compactMap { event -> ReceivedItem? in
            if case .transferFinished(_, .success(let received)) = event { received } else { nil }
        }
        #expect(finished.first?.items.map(\.lastPathComponent) == ["Photos"])
        #expect(try Data(contentsOf: destination.appending(path: "Photos/2024/beach.raw")) == content)
    }

    @Test("A copy on one member is fetched on another")
    func sharesTheClipboard() async throws {
        let mac = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Mac"))
        let other = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Other Mac"))
        let macEvents = Self.listen(to: mac)
        let otherEvents = Self.listen(to: other)
        let connection = try other.pair(host: "127.0.0.1", port: mac.listenPort)
        #expect(await macEvents.wait { Self.code(in: $0) != nil })
        let macCode = try #require(Self.code(in: await macEvents.events))
        try other.confirmPairing(connection, accepted: true)
        try mac.confirmPairing(macCode.connection, accepted: true)
        #expect(
            await otherEvents.wait { events in
                events.contains { if case .peerConnected = $0 { true } else { false } }
            })

        let text = Data("copied on the Mac".utf8)
        let clip = try mac.clipboardCopied([ClipboardContent(format: .text, data: text)], files: [])
        #expect(
            await otherEvents.wait { events in
                events.contains {
                    if case .clipboardChanged(let device, clip, let formats) = $0 {
                        device == mac.deviceID && formats == [AnnouncedFormat(format: .text, byteCount: 17)]
                    } else {
                        false
                    }
                }
            })
        let item = TransferItem(kind: .clipboard, objectID: clip, index: ClipboardFormat.text.code)
        let id = try other.fetchContent(item, from: mac.deviceID, maxBytes: 1024)
        #expect(
            await otherEvents.wait { events in
                events.contains { if case .contentReceived(id, .success(text)) = $0 { true } else { false } }
            })
    }

    @Test("Pushing through an edge moves the input to another member")
    func movesInput() async throws {
        let mac = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Mac"))
        let other = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Other Mac"))
        let macEvents = Self.listen(to: mac)
        let macControl = Self.record(mac.control)
        let otherControl = Self.record(other.control)
        let connection = try other.pair(host: "127.0.0.1", port: mac.listenPort)
        #expect(await macEvents.wait { Self.code(in: $0) != nil })
        let macCode = try #require(Self.code(in: await macEvents.events))
        try other.confirmPairing(connection, accepted: true)
        try mac.confirmPairing(macCode.connection, accepted: true)
        #expect(
            await macEvents.wait { events in
                events.contains { if case .peerConnected = $0 { true } else { false } }
            })
        try mac.setScreens([Self.monitor(width: 1000, height: 800)])
        try other.setScreens([Self.monitor(width: 1000, height: 800)])
        var placed = false
        for _ in 0..<300 where !placed {
            placed = try mac.layout().count == 2 && mac.layout().allSatisfy { $0.placement != nil }
            if !placed { try await Task.sleep(for: .milliseconds(10)) }
        }
        #expect(placed)
        try mac.setLayout([
            Placement(deviceID: mac.deviceID, x: 0, y: 0, isDetached: false),
            Placement(deviceID: other.deviceID, x: 16_000, y: 0, isDetached: false),
        ])

        // A push against the Mac's right edge for over a second.
        for _ in 0..<70 where await macControl.events.isEmpty {
            try mac.input(
                .pointer(position: CoordPoint(x: 999 * 16, y: 400 * 16), delta: CoordPoint(x: 64, y: 0)),
                ageMicroseconds: 0)
            try await Task.sleep(for: .milliseconds(20))
        }
        #expect(
            await macControl.wait { events in
                events.contains { if case .captureBegan(other.deviceID, []) = $0 { true } else { false } }
            })
        #expect(
            await otherControl.wait { events in
                events.contains(.controlled(by: mac.deviceID))
                    && events.contains(
                        .inject(.pointer(position: CoordPoint(x: 0, y: 400 * 16), delta: CoordPoint(x: 0, y: 0))))
            })
        try mac.input(.key(page: 7, usage: 4, action: 1), ageMicroseconds: 0)
        #expect(await otherControl.wait { $0.contains(.inject(.key(page: 7, usage: 4, action: 1))) })

        try mac.returnHome(inputLost: false)
        #expect(
            await macControl.wait { events in
                events.contains {
                    if case .captureEnded(other.deviceID, let cursor, .hotkey, false) = $0 {
                        cursor.x == 999 * 16
                    } else {
                        false
                    }
                }
            })
        #expect(
            await otherControl.wait { events in
                events.contains(.inject(.key(page: 7, usage: 4, action: 2))) && events.last == .controlled(by: nil)
            })
        #expect(throws: CoreError.invalidArgument) {
            try mac.input(.key(page: 7, usage: 0, action: 1), ageMicroseconds: 0)
        }
        #expect(await otherControl.events.contains(.inject(.capsLock(false))), "Caps Lock as on the Mac")
        try mac.setInputSettings(InputSettings(modifierMapping: .positions, pushMilliseconds: 300))
        try mac.setPointerSpeed(1_500, for: other.deviceID)
        try mac.setCapsLock(true)
        #expect(throws: CoreError.invalidArgument) {
            try mac.setInputSettings(InputSettings(pushMilliseconds: InputSettings.maxPushMilliseconds + 1))
        }
        #expect(throws: CoreError.invalidArgument) { try mac.setPointerSpeed(100, for: other.deviceID) }
    }

    @Test("A window is shared with a member that shows windows, and comes back when that member goes")
    func sharesAWindow() async throws {
        let mac = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Mac"))
        let other = try Mesh(
            Mesh.Configuration(
                identity: try DeviceIdentity.generate(), name: "Other"))
        let macEvents = Self.listen(to: mac)
        let otherEvents = Self.listen(to: other)
        let windowEvents = Self.record(mac.windows)
        let shownEvents = Self.record(other.shownWindows)
        let look = WindowLook(pixelWidth: 640, pixelHeight: 480, scalePercent: 200, title: "main.swift")
        #expect(throws: CoreError.invalidState) {
            try mac.shareWindow(look, appName: "Xcode", grab: nil, with: other.deviceID)
        }

        let connection = try other.pair(host: "127.0.0.1", port: mac.listenPort)
        #expect(await macEvents.wait { Self.code(in: $0) != nil })
        #expect(await otherEvents.wait { Self.code(in: $0) != nil })
        let macCode = try #require(Self.code(in: await macEvents.events))
        try other.confirmPairing(connection, accepted: true)
        try mac.confirmPairing(macCode.connection, accepted: true)
        #expect(
            await macEvents.wait { events in
                events.contains {
                    if case .peerConnected(_, let features) = $0 { features.contains(.windows) } else { false }
                }
            })

        let id = try mac.shareWindow(look, appName: "Xcode", grab: 250, with: other.deviceID)
        #expect(await windowEvents.wait { $0.contains(.keyframeNeeded(id)) }, "the other computer opened it")
        try mac.sendWindowFrame(
            id, WindowFrame(data: Data(repeating: 1, count: 5_000), isKeyframe: true, captureTimeMicroseconds: 1))
        try mac.updateWindow(id, WindowLook(pixelWidth: 640, pixelHeight: 480, scalePercent: 200, title: ""))
        try mac.setWindowCursor(id, .text)
        #expect(throws: CoreError.invalidArgument) {
            try mac.sendWindowFrame(id, WindowFrame(data: Data(), isKeyframe: true, captureTimeMicroseconds: 1))
        }

        // The other computer's side of the same window.
        let shown = ShownWindowID(owner: mac.deviceID, id: id)
        #expect(await shownEvents.wait { $0.contains(.cursor(shown, .text)) })
        #expect(await shownEvents.events.first == .opened(shown, look, appName: "Xcode", grab: 250))
        let (frames, sink) = AsyncStream.makeStream(of: WindowFrame.self)
        _ = other.windowFrames.connect(shown) { sink.yield($0) }
        // Core repairs the last frame or asks for another; a keyframe follows either way.
        try other.requestWindowKeyframe(shown)
        #expect(await frames.first { _ in true }?.isKeyframe == true)
        let picture = WindowFrame(data: Data(repeating: 2, count: 4_000), isKeyframe: true, captureTimeMicroseconds: 2)
        try mac.sendWindowFrame(id, picture)
        #expect(await frames.first { $0.data == picture.data } == picture)

        try other.setWindowPresence(shown, WindowPresence(hovered: true, keyboard: true))
        try other.windowInput(shown, .key(page: 7, usage: 4, action: 1), ageMicroseconds: 0)
        try other.resizeWindow(shown, width: 800, height: 600)
        #expect(await windowEvents.wait { $0.contains(.resize(id, width: 800, height: 600)) })
        let arrived = await windowEvents.events
        #expect(arrived.contains(.presence(id, hovered: true, keyboard: true)))
        #expect(arrived.contains(.input(id, .key(page: 7, usage: 4, action: 1))))
        let icon =
            Data([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 0x49, 0x48, 0x44, 0x52])
            + Data([0, 0, 0, 32, 0, 0, 0, 32])
        try mac.setWindowIcon(id, png: icon)
        #expect(await shownEvents.wait { $0.contains(.icon(shown, icon)) })
        #expect(throws: CoreError.valueOutOfRange) { try mac.setWindowIcon(id, png: Data([1, 2])) }
        try other.windowDragStarted(shown)
        try other.windowDragStopped()

        let second = try mac.shareWindow(look, appName: "Xcode", grab: nil, with: other.deviceID)
        let shownSecond = ShownWindowID(owner: mac.deviceID, id: second)
        #expect(await shownEvents.wait { $0.contains(.opened(shownSecond, look, appName: "Xcode", grab: nil)) })
        try other.returnWindow(shownSecond, .dragged(grab: 400))
        #expect(await windowEvents.wait { $0.contains(.returned(second, .dragged(grab: 400))) })
        #expect(throws: CoreError.notFound) {
            try other.returnWindow(ShownWindowID(owner: mac.deviceID, id: id + 1), .closedByUser)
        }

        other.closeAll(sleeping: false)
        #expect(await windowEvents.wait { $0.contains(.returned(id, .disconnected)) })
        #expect(throws: CoreError.notFound) { try mac.closeWindow(id, .broughtBack) }
    }

    @Test("Commands and stored states are checked")
    func checksArguments() throws {
        #expect(throws: CoreError.badMagic) {
            try Mesh(
                Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Mac", groupState: [1, 2, 3, 4, 5]))
        }
        #expect(throws: CoreError.invalidString) {
            try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: ""))
        }
        let mesh = try Mesh(Mesh.Configuration(identity: try DeviceIdentity.generate(), name: "Mac"))
        #expect(throws: CoreError.invalidState) { try mesh.leaveGroup() }
        #expect(throws: CoreError.invalidArgument) { try mesh.setScreens([]) }
        #expect(try mesh.members().isEmpty)
        #expect(throws: CoreError.invalidArgument) { try mesh.block(mesh.deviceID) }
        #expect(throws: CoreError.invalidArgument) { try mesh.unblock(mesh.deviceID) }
        #expect(try mesh.blocked().isEmpty)
        let item = TransferItem(kind: .drag, objectID: 1, index: 0)
        #expect(throws: CoreError.invalidArgument) { try mesh.offer(item, files: [], to: []) }
        #expect(throws: CoreError.notPermitted) {
            try mesh.receive(item, from: mesh.deviceID, into: FileManager.default.temporaryDirectory)
        }
        #expect(throws: CoreError.valueOutOfRange) { try mesh.withdraw(.clipboard, objectID: 0) }
    }
}
