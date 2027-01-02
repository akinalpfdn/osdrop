import AppKit
import CoreBridge

/// What showing windows of other computers needs. The app passes the real services; tests pass fakes.
struct ShownWindowServices: Sendable {
    let makeWindow:
        @MainActor @Sendable (_ look: WindowLook, _ appName: String, _ link: PictureWindowLink)
            -> any PictureWindowing
    let decoders: any VideoDecoderMaking
    let makeDock: @MainActor @Sendable () -> any DockPresenting
    let drags: ShownWindowDragServices
}

/// Windows of other computers shown on this Mac (DEVPLAN Phase 26): opens one for each, gives it
/// its pictures and passes its input on, until its owner or the user ends it.
@MainActor
final class ShownWindowsController {
    private struct Entry {
        let window: any PictureWindowing
        let picture: ShownPicture
        var icon: NSImage?
    }

    private let mesh: any ShownWindowDriving
    private let services: ShownWindowServices
    private let dock: any DockPresenting
    private let drags: ShownWindowDrags
    private var entries: [ShownWindowID: Entry] = [:]
    /// The windows by their last use, the latest last.
    private var order: [ShownWindowID] = []
    private var events: Task<Void, Never>?

    /// `releaseMove` lets go of the window the left button moves, at a point.
    init(
        mesh: any ShownWindowDriving, services: ShownWindowServices,
        releaseMove: @escaping @MainActor (CGPoint) async -> Void
    ) {
        self.mesh = mesh
        self.services = services
        dock = services.makeDock()
        drags = ShownWindowDrags(mesh: mesh, services: services.drags, releaseMove: releaseMove)
        drags.find = { [weak self] number in
            self?.entries.first { $0.value.window.number == number }?.key
        }
    }

    func start() {
        guard events == nil else { return }
        events = Task { [weak self, stream = mesh.shownWindowEvents] in
            for await event in stream {
                self?.handle(event)
            }
        }
    }

    /// Closes every window; their owners get them back as the sessions end.
    func stop() {
        events?.cancel()
        events = nil
        order.forEach(close)
    }

    /// Brings the window used last up; false without one.
    func activate() -> Bool {
        guard let last = order.last, let entry = entries[last] else { return false }
        entry.window.activate()
        return true
    }

    func handle(_ event: ShownWindowEvent) {
        switch event {
        case .opened(let id, let look, let appName, let grab):
            open(id, look, appName: appName, grab: grab)
        case .updated(let id, let look):
            entries[id]?.window.setLook(look)
        case .closed(let id):
            close(id)
        case .cursor(let id, let kind):
            entries[id]?.window.setCursor(kind)
        case .icon(let id, let data):
            guard entries[id] != nil else { return }
            guard let icon = AppIconImage.image(data) else {
                Log.windows.notice("An app's icon from another computer is no image")
                return
            }
            entries[id]?.icon = icon
            updateDock()
        case .taken(let id):
            taken(id)
        case .held(let held):
            drags.held(held)
        }
    }

    private func open(_ id: ShownWindowID, _ look: WindowLook, appName: String, grab: Int?) {
        let mesh = mesh
        let window = services.makeWindow(
            look, appName,
            PictureWindowLink(
                presence: { mesh.setWindowPresence(id, $0) },
                input: { mesh.windowInput(id, $0, ageMicroseconds: $1) },
                resize: { mesh.resizeWindow(id, width: Int($0.width), height: Int($0.height)) },
                close: { [weak self] in self?.giveBack(id, .closedByUser) },
                used: { [weak self] in self?.used(id) }))
        let picture = ShownPicture(
            decoders: services.decoders, sink: window.sink,
            keyframeNeeded: { mesh.requestWindowKeyframe(id) },
            failed: { [weak self] in
                Task { @MainActor in
                    Log.windows.error("A window went back: this Mac cannot decode its picture")
                    self?.giveBack(id, .failed)
                }
            })
        entries[id] = Entry(window: window, picture: picture)
        order.append(id)
        updateDock()
        drags.setActive(true)
        if let grab {
            drags.landed(id, window, grab: CGFloat(grab) / 1_000)
            window.show()
            window.activate()  // the user's hand brought it
        } else {
            window.show()
        }
        if mesh.windowFrames.connect(id, { picture.decode($0) }) {
            mesh.requestWindowKeyframe(id)  // the first one came before the window was there
        }
    }

    /// The user closed the window, or its picture cannot be shown.
    private func giveBack(_ id: ShownWindowID, _ reason: ShownWindowReturn) {
        guard entries[id] != nil else { return }  // its owner ended it meanwhile
        mesh.returnWindow(id, reason)
        close(id)
    }

    /// The cursor carried the window back to its owner. It goes at once, and closes here once its
    /// move ended: macOS moves it until then.
    private func taken(_ id: ShownWindowID) {
        guard let entry = entries[id], let move = drags.take(id) else { return }
        mesh.returnWindow(id, .dragged(grab: move.grab))
        entry.window.vanish()
        forget(id)
        Task {
            await move.endMove()
            entry.window.close()
        }
    }

    private func close(_ id: ShownWindowID) {
        guard let entry = entries[id] else { return }
        drags.closed(id)
        forget(id)
        entry.window.close()
    }

    private func forget(_ id: ShownWindowID) {
        entries.removeValue(forKey: id)?.picture.stop()
        order.removeAll { $0 == id }
        drags.setActive(!entries.isEmpty)
        updateDock()
    }

    private func used(_ id: ShownWindowID) {
        guard entries[id] != nil, order.last != id else { return }
        order.removeAll { $0 == id }
        order.append(id)
        updateDock()
    }

    private func updateDock() {
        if let last = order.last {
            dock.show(entries[last]?.icon)
        } else {
            dock.hide()
        }
    }
}
