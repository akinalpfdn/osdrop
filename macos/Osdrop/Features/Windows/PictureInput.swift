import CoreBridge
import CoreGraphics

/// The mouse and keyboard of a shown window as input for its picture (docs/PROTOCOL.md,
/// 0x66-0x69): points of the view, y down, in; 1/16 pixel of the picture out.
@MainActor
final class PictureInput {
    private static let coordScale: CGFloat = 16

    /// In pixels.
    var picture: CGSize
    /// In points.
    var view = CGSize.zero

    private let presence: (WindowPresence) -> Void
    private let send: (ControlInput) -> Void
    private var isOverPicture = false
    private var hasKeyboard = false
    private var isCapsLockOn = false
    private var reported: WindowPresence?
    /// Held, pressed in the picture.
    private var buttons: Set<UInt8> = []
    /// Held, pressed while the window had the keyboard.
    private var keys: Set<HIDKey> = []

    init(
        picture: CGSize, presence: @escaping (WindowPresence) -> Void, send: @escaping (ControlInput) -> Void
    ) {
        self.picture = picture
        self.presence = presence
        self.send = send
    }

    /// Whether the cursor is over the picture, and shows as the other computer says. It stays while
    /// a button pressed there is held.
    var isHovered: Bool { isOverPicture || !buttons.isEmpty }

    // MARK: - Mouse

    func moved(to point: CGPoint) {
        locate(point)
        if isHovered {
            send(.pointer(position: position(point), delta: CoordPoint(x: 0, y: 0)))
        }
    }

    func left() {
        isOverPicture = false
        report()
    }

    func button(_ button: Int, isDown: Bool, clickCount: Int, at point: CGPoint) {
        guard let number = UInt8(exactly: button), number <= InputForwarder.maxButton else { return }
        locate(point)  // the button carries the position
        // Not a press beside the picture, nor the release of one that was.
        guard isDown ? isHovered : buttons.contains(number) else { return }
        if isDown {
            buttons.insert(number)
        } else {
            buttons.remove(number)
        }
        send(
            .button(
                number, isDown: isDown, clickCount: UInt8(clamping: max(clickCount, 1)), position: position(point)))
        report()  // the last button may have been held outside the picture
    }

    func scrolled(_ delta: ScrollDelta, at point: CGPoint) {
        locate(point)
        if isHovered {
            send(.scroll(ControlScroll.stroke(delta), position: position(point)))
        }
    }

    // MARK: - Keyboard

    /// The window got the keyboard, with these modifiers held.
    func focused(_ modifiers: ModifierState, isCapsLockOn: Bool) {
        hasKeyboard = true
        self.isCapsLockOn = isCapsLockOn
        report(modifiers)
    }

    func unfocused() {
        hasKeyboard = false
        keys.removeAll()  // the owner releases them
        report()
    }

    func key(_ key: HIDKey, _ action: KeyAction) {
        guard hasKeyboard else { return }
        var action = action
        if action == .up {
            keys.remove(key)
        } else if keys.insert(key).inserted {
            action = .down  // also the repeats of one that was held as the window got the keyboard
        }
        send(.key(page: key.page, usage: key.usage, action: InputForwarder.code(action)))
    }

    func capsLock(_ isOn: Bool) {
        isCapsLockOn = isOn
        if hasKeyboard {
            report()
        }
    }

    // MARK: - Helpers

    private func locate(_ point: CGPoint) {
        isOverPicture = PictureFit.rect(of: picture, in: view).contains(point)
        report()
    }

    private func position(_ point: CGPoint) -> CoordPoint {
        let shown = PictureFit.rect(of: picture, in: view)
        func scaled(_ offset: CGFloat, _ pixels: CGFloat, _ points: CGFloat) -> Int32 {
            points > 0 ? Int32(clamping: Int64((offset * Self.coordScale * pixels / points).rounded(.down))) : 0
        }
        return CoordPoint(
            x: scaled(point.x - shown.minX, picture.width, shown.width),
            y: scaled(point.y - shown.minY, picture.height, shown.height))
    }

    /// Tells the owner when something changed. Modifiers count only as the keyboard comes.
    private func report(_ modifiers: ModifierState = []) {
        let now = WindowPresence(
            hovered: isHovered, keyboard: hasKeyboard, modifiers: modifiers.rawValue, capsLock: isCapsLockOn)
        var last = reported
        last?.modifiers = now.modifiers
        guard now != last else { return }
        reported = now
        presence(now)
    }
}
