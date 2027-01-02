import AppKit
import CoreBridge

/// What showing windows of other computers needs. The app passes the real services; tests pass fakes.
struct ShownWindowServices: Sendable {
    let makeWindow:
        @MainActor @Sendable (_ look: WindowLook, _ appName: String, _ link: PictureWindowLink)
            -> any PictureWindowing
    let decoders: any VideoDecoderMaking
    let makeDock: @MainActor @Sendable () -> any DockPresenting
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
    private var entries: [ShownWindowID: Entry] = [:]
    /// The windows by their last use, the latest last.
    private var order: [ShownWindowID] = []
    private var events: Task<Void, Never>?

    init(mesh: any ShownWindowDriving, services: ShownWindowServices) {
        self.mesh = mesh
        self.services = services
        dock = services.makeDock()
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
        case .opened(let id, let look, let appName):
            open(id, look, appName: appName)
        case .updated(let id, let look):
            entries[id]?.window.setLook(look)
        case .closed(let id):
            close(id)
        case .cursor(let id, let kind):
            entries[id]?.window.setCursor(kind)
        case .icon(let id, let data):
            guard entries[id] != nil else { return }
            guard let icon = ReceivedIcon.image(data) else {
                Log.windows.notice("An app's icon from another computer is no image")
                return
            }
            entries[id]?.icon = icon
            updateDock()
        }
    }

    private func open(_ id: ShownWindowID, _ look: WindowLook, appName: String) {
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
        window.show()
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

    private func close(_ id: ShownWindowID) {
        guard let entry = entries.removeValue(forKey: id) else { return }
        order.removeAll { $0 == id }
        entry.picture.stop()
        entry.window.close()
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
