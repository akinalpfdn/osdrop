import AppKit
import CoreBridge
import Observation

/// What sharing windows needs. The app passes the real services; tests pass fakes.
struct WindowServices: Sendable {
    let makeFinder: @MainActor @Sendable () -> any AppWindowFinding
    let makeStaging: @MainActor @Sendable () -> any WindowStaging
    let makePermission: @MainActor @Sendable () -> any ScreenRecordingPermissionChecking
    let isTrusted: @MainActor @Sendable () -> Bool
    /// The frames of the displays the user sees, the main one first.
    let displays: @MainActor @Sendable () -> [CGRect]
    let captures: any ScreenCaptureMaking
    let encoders: any VideoEncoderMaking
    let makeInput: @MainActor @Sendable () -> WindowInput
    let makeCursorKinds: @MainActor @Sendable () -> any CursorKindReading
    let drags: WindowDragServices
}

/// Why a window was not sent, or came back by itself, as the menu explains it.
enum WindowNotice: Equatable {
    case needsAccessibility
    case needsScreenRecording
    case noWindow
    case fullScreen
    /// The app did not let Osdrop move its window.
    case cannotMove
    case tooMany
    /// The other computer does not take windows from this Mac.
    case refused(name: String)
    case needsUpdate(name: String)
    case disconnected(name: String)
    /// The window's display, picture or the other computer failed.
    case failed
}

/// Windows of this Mac shown on other computers (DEVPLAN Phase 24): moves a window to a display
/// nobody sees, sends that display's picture, and puts the window back on every way out.
@MainActor
@Observable
final class WindowSharingController {
    /// A window on another computer.
    struct SharedWindow: Identifiable, Equatable {
        let id: UInt32
        let device: DeviceID
        let appName: String
        fileprivate(set) var title: String
    }

    /// What it takes to put a window back.
    private struct Active {
        let window: any AppWindow
        let original: CGRect
        let stage: any WindowStage
        let slot: Int
        var pipeline: WindowPipeline
        var look: WindowLook

        @MainActor var target: WindowInput.Target {
            WindowInput.Target(window: window, frame: stage.frame, scale: stage.size.scale)
        }
    }

    private(set) var windows: [SharedWindow] = []
    private(set) var notice: WindowNotice?
    /// A window is on its way; one at a time.
    private(set) var isSending = false

    private let mesh: any WindowDriving
    private let services: WindowServices
    private let nameOf: (DeviceID) -> String
    private let finder: any AppWindowFinding
    private let permission: any ScreenRecordingPermissionChecking
    private let input: WindowInput
    private let cursorKinds: any CursorKindReading
    /// The window the other computer's cursor or keyboard is in, and the task reading its cursor.
    private var used: UInt32?
    private var cursorWatch: Task<Void, Never>?
    private var events: Task<Void, Never>?
    @ObservationIgnored private lazy var staging = services.makeStaging()
    private var active: [UInt32: Active] = [:]
    /// The size each window is to get next, and the windows whose picture is being made or changed.
    private var wantedSizes: [UInt32: CGSize] = [:]
    private var changing: Set<UInt32> = []
    /// Windows core gave back before `send` heard their ID.
    private var returnedEarly: [UInt32: WindowReturnReason] = [:]
    /// What the other computer said about a window on its way, before its picture was there.
    private var earlyPresence: [UInt32: (hovered: Bool, keyboard: Bool)] = [:]
    @ObservationIgnored private let drags: WindowDragController
    /// The last window dragged away, and whether its computer refused the cursor that carried it.
    private var lastDragged: UInt32?
    private var isDragRefused = false
    /// Counts up when everything is brought back, so a window on its way then does not go on.
    private var generation = 0

    /// `releaseMove` lets go of the window the left button moves, at a point.
    init(
        mesh: any WindowDriving, services: WindowServices,
        releaseMove: @escaping @MainActor (CGPoint) async -> Void, nameOf: @escaping (DeviceID) -> String
    ) {
        self.mesh = mesh
        self.services = services
        self.nameOf = nameOf
        finder = services.makeFinder()
        permission = services.makePermission()
        input = services.makeInput()
        cursorKinds = services.makeCursorKinds()
        drags = WindowDragController(
            mesh: mesh, services: services.drags, displays: services.displays, releaseMove: releaseMove)
        drags.send = { [weak self] carried, device in await self?.send(carried, to: device) }
    }

    func start() {
        guard events == nil else { return }
        events = Task { [weak self, stream = mesh.windowEvents] in
            for await event in stream {
                self?.handle(event)
            }
        }
    }

    func stop() {
        drags.stop()
        bringAllBack()
        events?.cancel()
        events = nil
    }

    // MARK: - Commands

    /// The name of the window `send` would take, for the menu; nil without one.
    func candidateTitle() -> String? {
        guard services.isTrusted(), let window = finder.frontWindow() else { return nil }
        return window.title.isEmpty ? window.appName : window.title
    }

    /// Shows the front window on `device`.
    func send(to device: DeviceID) async {
        await sendOne { () async throws(WindowNoticeError) in
            guard self.services.isTrusted() else { throw WindowNoticeError(.needsAccessibility) }
            guard let window = self.finder.frontWindow(), let original = window.frame else {
                throw WindowNoticeError(.noWindow)
            }
            _ = try await self.move(window, from: original, grab: nil, to: device)
        }
    }

    /// Shows a window on `device` that the user dragged there and may still hold.
    private func send(_ carried: WindowDragController.Carried, to device: DeviceID) async {
        await sendOne { () async throws(WindowNoticeError) in
            let grab = Int((carried.grab * 1_000).rounded())
            self.lastDragged = try await self.move(carried.window, from: carried.original, grab: grab, to: device)
        }
        if isDragRefused {
            cursorRefused()
        }
    }

    private func sendOne(_ work: () async throws(WindowNoticeError) -> Void) async {
        guard !isSending else {
            Log.windows.info("A window was not sent: another one is on its way")
            return
        }
        isSending = true
        notice = nil
        defer {
            isSending = false
            returnedEarly.removeAll()
            earlyPresence.removeAll()
            wantedSizes = wantedSizes.filter { active[$0.key] != nil }
        }
        do throws(WindowNoticeError) {
            try await work()
        } catch {
            Log.windows.error("Sending a window failed: \(String(describing: error.notice), privacy: .public)")
            notice = error.notice
        }
    }

    /// Whether a connected computer shows this Mac's windows.
    func setViewers(_ any: Bool) {
        drags.setActive(any)
    }

    /// A computer refused the cursor (its screen is locked, say): the window it carried comes back.
    func cursorRefused() {
        guard let id = lastDragged else {
            isDragRefused = true  // it is on its way
            return
        }
        isDragRefused = false
        lastDragged = nil
        bringBack(id)
    }

    func bringBack(_ id: UInt32) {
        let window = active[id]?.window
        end(id, telling: .broughtBack)
        window?.raise()
    }

    /// Puts every window back at once: the Mac goes to sleep, Osdrop quits or the group restarts.
    func bringAllBack() {
        generation += 1
        for id in active.keys {
            end(id, telling: .broughtBack)
        }
    }

    func dismissNotice() {
        notice = nil
    }

    // MARK: - From core

    func handle(_ event: WindowEvent) {
        switch event {
        case .returned(let id, let reason):
            returned(id, reason)
        case .keyframeNeeded(let id):
            active[id]?.pipeline.requestKeyframe()
        case .presence(let id, let hovered, let keyboard):
            if active[id] == nil, isSending {
                earlyPresence[id] = (hovered, keyboard)
            }
            presence(id, hovered: hovered, keyboard: keyboard)
        case .resize(let id, let width, let height):
            guard active[id] != nil || isSending else { return }
            wantedSizes[id] = CGSize(width: width, height: height)
            Task { await self.resizeAsWanted(id) }
        case .input(let id, let event):
            if used == id, let entry = active[id] {
                input.apply(event, to: entry.target)
            }
        case .taken(let device):
            lastDragged = nil
            isDragRefused = false
            drags.taken(to: device)
        case .held(let held):
            drags.held(held)
        }
    }

    private func presence(_ id: UInt32, hovered: Bool, keyboard: Bool) {
        guard let entry = active[id] else { return }
        if hovered || keyboard {
            if used != id {
                input.end()  // the Mac has one cursor and one keyboard focus
                used = id
                watchCursor(over: id)
            }
            input.presence(hovered: hovered, keyboard: keyboard, on: entry.target)
        } else if used == id {
            leave()
        }
    }

    /// The other computer's cursor and keyboard are in no window any more.
    private func leave(keepingCursor: Bool = false) {
        input.end(keepingCursor: keepingCursor)
        used = nil
        cursorWatch?.cancel()
        cursorWatch = nil
    }

    private func watchCursor(over id: UInt32) {
        cursorWatch?.cancel()
        cursorWatch = Task { [weak self] in
            var last: WindowCursorKind?
            while !Task.isCancelled {
                guard let self else { return }
                if let kind = cursorKinds.current(), kind != last {
                    last = kind
                    do throws(CoreError) {
                        try await mesh.setWindowCursor(id, kind)
                    } catch {
                        Log.windows.info("A cursor was not sent: \(String(describing: error), privacy: .public)")
                    }
                }
                try? await Task.sleep(for: Tunables.Windows.cursorCheckInterval)  // cancelled when it leaves
            }
        }
    }

    private func returned(_ id: UInt32, _ reason: WindowReturnReason) {
        guard let window = windows.first(where: { $0.id == id }) else {
            if isSending {
                returnedEarly[id] = reason
            }
            return
        }
        if case .dragged(let grab) = reason, let entry = active[id] {
            land(id, entry, grab: CGFloat(grab) / 1_000)
            return
        }
        end(id, telling: nil)
        notice = Self.notice(for: reason, name: nameOf(window.device))
    }

    /// The user dragged the window back: it goes under the cursor, at the size it had here.
    private func land(_ id: UInt32, _ entry: Active, grab: CGFloat) {
        end(id, telling: nil, to: drags.landing(entry.original.size, grab: grab))
        entry.window.raise()
        drags.landed(.init(window: entry.window, original: entry.original, grab: grab))
    }

    // MARK: - Sending

    private struct WindowNoticeError: Error {
        /// Nil when nothing went wrong: the user took the window back meanwhile.
        let notice: WindowNotice?
        init(_ notice: WindowNotice?) { self.notice = notice }
    }

    /// Moves `window` to a stage and shows it on `device`: its ID. `original` is where it goes when
    /// it is brought back, and gives its size; `grab` where the user holds a window they dragged.
    private func move(
        _ window: any AppWindow, from original: CGRect, grab: Int?, to device: DeviceID
    ) async throws(WindowNoticeError) -> UInt32 {
        let started = generation
        guard permission.isGranted else {
            permission.request()
            throw WindowNoticeError(.needsScreenRecording)
        }
        guard !window.isFullScreen else { throw WindowNoticeError(.fullScreen) }
        let taken = Set(active.values.map(\.slot))
        guard let slot = (0..<Tunables.Windows.maximumShared).first(where: { !taken.contains($0) }) else {
            throw WindowNoticeError(.tooMany)
        }

        // A dragged window opens on the other computer at once, under the cursor that carried it;
        // its picture follows. Another one opens with its picture ready to go.
        var opened: Opened?
        if let grab {
            opened = try await open(window, StageSize(window: original.size), grab: grab, on: device)
        }
        do throws(WindowNoticeError) {
            let stage = try await makeStage(for: original.size, slot: slot)
            // From here on every failure puts the window back before the display goes.
            do throws(WindowNoticeError) {
                guard generation == started else { throw WindowNoticeError(.failed) }
                guard window.setFrame(stage.windowFrame) else { throw WindowNoticeError(.cannotMove) }
                window.raise()
                if opened == nil {
                    opened = try await open(window, stage.size, grab: nil, on: device)
                }
                guard let opened else { throw WindowNoticeError(.failed) }
                if let reason = returnedEarly[opened.id] {
                    throw WindowNoticeError(Self.notice(for: reason, name: nameOf(device)))
                }
                guard generation == started else { throw WindowNoticeError(.failed) }
                await show(window, original: original, on: stage, slot: slot, at: device, as: opened)
                return opened.id
            } catch {
                putBack(window, to: original)
                stage.close()
                throw error
            }
        } catch {
            if let opened, returnedEarly[opened.id] == nil {
                close(opened.id, generation == started ? .failed : .broughtBack)
            }
            throw error
        }
    }

    private func makeStage(for size: CGSize, slot: Int) async throws(WindowNoticeError) -> any WindowStage {
        do {
            return try await staging.makeStage(for: size, slot: slot)
        } catch {
            Log.windows.error("No display for a window: \(String(describing: error), privacy: .public)")
            throw WindowNoticeError(.failed)
        }
    }

    /// A window the other computer knows.
    private struct Opened {
        let id: UInt32
        let look: WindowLook
        let appName: String
    }

    private func open(
        _ window: any AppWindow, _ size: StageSize, grab: Int?, on device: DeviceID
    ) async throws(WindowNoticeError) -> Opened {
        let appName = DeviceName.clean(window.appName)
        let look = WindowLook(
            pixelWidth: UInt16(clamping: size.pixels.width), pixelHeight: UInt16(clamping: size.pixels.height),
            scalePercent: UInt16(size.scale * 100), title: WireText.cut(window.title, toBytes: 255))
        do throws(CoreError) {
            let id = try await mesh.shareWindow(look, appName: appName, grab: grab, with: device)
            sendIcon(window.appIcon, of: id)
            return Opened(id: id, look: look, appName: appName)
        } catch {
            throw WindowNoticeError(Self.notice(for: error, name: nameOf(device)))
        }
    }

    /// For the other computer's task switcher. Without one it shows Osdrop's.
    private func sendIcon(_ icon: NSImage?, of id: UInt32) {
        guard let png = icon.flatMap(AppIconImage.png) else { return }
        Task { [mesh] in
            do throws(CoreError) {
                try await mesh.setWindowIcon(id, png: png)
            } catch {
                Log.windows.info("An app's icon was not sent: \(String(describing: error), privacy: .public)")
            }
        }
    }

    private func show(
        _ window: any AppWindow, original: CGRect, on stage: any WindowStage, slot: Int, at device: DeviceID,
        as opened: Opened
    ) async {
        let id = opened.id
        let pipeline = makePipeline(id, on: stage)
        active[id] = Active(
            window: window, original: original, stage: stage, slot: slot, pipeline: pipeline, look: opened.look)
        windows.append(SharedWindow(id: id, device: device, appName: opened.appName, title: opened.look.title))
        window.follow { [weak self] change in self?.changed(id, change) }
        if let said = earlyPresence.removeValue(forKey: id) {
            presence(id, hovered: said.hovered, keyboard: said.keyboard)
        }
        changing.insert(id)  // another size waits until the picture is there
        do {
            try await pipeline.start()
        } catch {
            pictureFailed(id, error)
        }
        changing.remove(id)
        await resizeAsWanted(id)
    }

    private func makePipeline(_ id: UInt32, on stage: any WindowStage) -> WindowPipeline {
        WindowPipeline(
            displayID: stage.displayID, size: stage.size.pixels, captures: services.captures,
            encoders: services.encoders, sink: { [mesh] frame in mesh.sendWindowFrame(id, frame) },
            onFailure: { [weak self] failure in
                Task { @MainActor in self?.pictureFailed(id, failure) }
            })
    }

    // MARK: - Resizing

    /// Gives a window the last size the other computer asked for, one change at a time.
    private func resizeAsWanted(_ id: UInt32) async {
        guard active[id] != nil, !changing.contains(id) else { return }
        changing.insert(id)
        defer { changing.remove(id) }
        while let picture = wantedSizes.removeValue(forKey: id), active[id] != nil {
            await resize(id, to: StageSize(picture: picture))
        }
    }

    private func resize(_ id: UInt32, to size: StageSize) async {
        guard let entry = active[id] else { return }
        guard entry.stage.size != size else {
            tellLook(entry.look, of: id)  // the other computer waits for an answer
            return
        }
        await entry.pipeline.stop()  // the other computer keeps the last picture meanwhile
        guard active[id] != nil else { return }
        do throws(VirtualDisplayError) {
            try await Self.fit(entry.window, on: entry.stage, at: size)
        } catch {
            guard active[id] != nil else { return }  // its display went with it
            Log.windows.error("A window got no other size: \(String(describing: error), privacy: .public)")
            end(id, telling: .failed)
            notice = .failed
            return
        }
        guard var changed = active[id] else { return }
        let stage = entry.stage
        changed.look.pixelWidth = UInt16(clamping: stage.size.pixels.width)
        changed.look.pixelHeight = UInt16(clamping: stage.size.pixels.height)
        changed.look.scalePercent = UInt16(stage.size.scale * 100)
        changed.pipeline = makePipeline(id, on: stage)
        active[id] = changed
        tellLook(changed.look, of: id)
        do {
            try await changed.pipeline.start()
        } catch {
            pictureFailed(id, error)
        }
    }

    /// Resizes the display and the window on it. An app may keep a size of its own, such as its
    /// smallest; the display then takes that one, so nothing is cut off or empty around it.
    private static func fit(
        _ window: any AppWindow, on stage: any WindowStage, at size: StageSize
    ) async throws(VirtualDisplayError) {
        try await stage.resize(to: size)
        _ = window.setFrame(stage.windowFrame)
        guard let taken = window.frame?.size else { return }
        let own = StageSize(window: taken)
        guard own != size else { return }
        try await stage.resize(to: own)
        _ = window.setFrame(stage.windowFrame)
    }

    // MARK: - While shared

    private func changed(_ id: UInt32, _ change: AppWindowChange) {
        guard var entry = active[id] else { return }
        switch change {
        case .closed:
            end(id, telling: .appClosed)
        case .title:
            let title = WireText.cut(entry.window.title, toBytes: 255)
            guard title != entry.look.title else { return }
            entry.look.title = title
            active[id] = entry
            if let index = windows.firstIndex(where: { $0.id == id }) {
                windows[index].title = title
            }
            tellLook(entry.look, of: id)
        }
    }

    private func tellLook(_ look: WindowLook, of id: UInt32) {
        Task { [mesh] in
            do throws(CoreError) {
                try await mesh.updateWindow(id, look)
            } catch {
                Log.windows.info("A window's look was not sent: \(String(describing: error), privacy: .public)")
            }
        }
    }

    private func pictureFailed(_ id: UInt32, _ failure: WindowPipelineFailure) {
        guard active[id] != nil else { return }  // its display went with it
        Log.windows.error("A window's picture failed: \(String(describing: failure), privacy: .public)")
        end(id, telling: .failed)
        notice = failure == .capture(.permissionDenied) ? .needsScreenRecording : .failed
    }

    // MARK: - Ending

    /// Puts the window back and removes its display, at once; `reason` tells the other computer.
    /// `place`: where the cursor brought it, instead of where it was.
    private func end(_ id: UInt32, telling reason: WindowCloseReason?, to place: CGRect? = nil) {
        guard let entry = active.removeValue(forKey: id) else { return }
        windows.removeAll { $0.id == id }
        wantedSizes[id] = nil
        if used == id {
            leave(keepingCursor: place != nil)
        }
        entry.window.stopFollowing()
        if reason != .appClosed {
            putBack(entry.window, to: place ?? entry.original)
        }
        entry.stage.close()
        let pipeline = entry.pipeline
        Task { await pipeline.stop() }
        if let reason {
            close(id, reason)
        }
    }

    private func close(_ id: UInt32, _ reason: WindowCloseReason) {
        Task { [mesh] in
            do throws(CoreError) {
                try await mesh.closeWindow(id, reason)
            } catch {
                // It ended on the other side at the same moment, or its session did.
                Log.windows.info("Closing a window: \(String(describing: error), privacy: .public)")
            }
        }
    }

    private func putBack(_ window: any AppWindow, to original: CGRect) {
        let frame = Self.reachable(original, on: services.displays())
        if !window.setFrame(frame) {
            // Its display goes next, and macOS moves the window to another one.
            Log.windows.error("A window did not go back to its place")
        }
    }

    /// `frame`, or the same size on the main display when its own display went away meanwhile.
    static func reachable(_ frame: CGRect, on displays: [CGRect]) -> CGRect {
        guard let main = displays.first, !displays.contains(where: { $0.intersects(frame) }) else { return frame }
        let size = CGSize(width: min(frame.width, main.width), height: min(frame.height, main.height))
        return CGRect(
            x: main.midX - size.width / 2, y: main.midY - size.height / 2, width: size.width, height: size.height)
    }

    // MARK: - Notices

    private static func notice(for error: CoreError, name: String) -> WindowNotice {
        switch error {
        case .unsupportedVersion: .needsUpdate(name: name)
        case .notPermitted: .refused(name: name)
        case .invalidState: .disconnected(name: name)
        case .peerBusy: .tooMany
        default: .failed
        }
    }

    private static func notice(for reason: WindowReturnReason, name: String) -> WindowNotice? {
        switch reason {
        case .closedByUser, .dragged: nil
        case .notPermitted, .busy: .refused(name: name)
        case .disconnected: .disconnected(name: name)
        case .failed: .failed
        }
    }
}
