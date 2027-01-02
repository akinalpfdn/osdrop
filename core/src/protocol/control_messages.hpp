#pragma once

// Control channel messages (docs/PROTOCOL.md, "Control channel"). One struct per message type;
// field names and ranges follow the document. Coordinates are in 1/16 point.

#include "protocol/constants.hpp"
#include "protocol/error.hpp"
#include "protocol/wire.hpp"
#include "util/expected.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace osdrop::protocol {

enum class ControlType : std::uint8_t {
    Hello = 0x01,
    HandshakeMessage = 0x02,
    PairingConfirm = 0x03,
    Capabilities = 0x04,
    SessionSetup = 0x05,
    Ping = 0x06,
    Pong = 0x07,
    Heartbeat = 0x08,
    Error = 0x09,
    Bye = 0x0A,
    RosterState = 0x10,
    ScreenReport = 0x11,
    LayoutState = 0x12,
    Enter = 0x20,
    Leave = 0x21,
    Refuse = 0x22,
    KeyEvent = 0x23,
    ButtonEvent = 0x24,
    ScrollEvent = 0x25,
    ReleaseAll = 0x26,
    CursorReport = 0x27,
    LocalTakeover = 0x28,
    DragProbe = 0x30,
    DragOffer = 0x31,
    DragResult = 0x32,
    WindowDragOffer = 0x33,
    WindowDragTaken = 0x34,
    WindowDragHeld = 0x35,
    ClipboardAnnounce = 0x40,
    SendOffer = 0x50,
    SendResult = 0x51,
    WindowOpen = 0x60,
    WindowUpdate = 0x61,
    WindowClose = 0x62,
    WindowReturn = 0x63,
    KeyframeRequest = 0x64,
    VideoNack = 0x65,
    WindowPresence = 0x66,
    WindowKey = 0x67,
    WindowButton = 0x68,
    WindowScroll = 0x69,
    WindowCursor = 0x6A,
    WindowResize = 0x6B,
    WindowIcon = 0x6C,
};

enum class Platform : std::uint8_t { MacOS = 1, Windows = 2, Android = 3, IOS = 4 };
/// Platforms 1 to this are known; new ones are appended. Peers before protocol minor 1 know only
/// macOS and Windows; minor 1 adds Android and iOS (PROTOCOL.md "Versioning").
inline constexpr std::uint8_t kLastPlatform = 4;

/// Whether a peer speaking protocol minor `minor` knows `platform`: one that does not refuses any
/// Hello or RosterState that names it.
constexpr bool knows_platform(std::uint8_t minor, Platform platform) {
    return platform == Platform::MacOS || platform == Platform::Windows || minor >= 1;
}
enum class PairingDecision : std::uint8_t { Accepted = 1, Rejected = 2 };
enum class ByeReason : std::uint8_t {
    UserDisconnected = 1,
    ApplicationQuit = 2,
    Sleeping = 3,
    Error = 4,
    LeavingGroup = 5,
    Revoked = 6,
    Duplicate = 7,
};
enum class LeaveReason : std::uint8_t {
    CrossedOn = 1,
    Returned = 2,
    ReleasedByHotkey = 3,
    ControllerLost = 4,
};
enum class RefuseReason : std::uint8_t { Locked = 1, Asleep = 2, NotPermitted = 3, Busy = 4 };
enum class KeyAction : std::uint8_t { Down = 1, Up = 2, Repeat = 3 };
enum class ButtonAction : std::uint8_t { Down = 1, Up = 2 };
enum class ScrollUnit : std::uint8_t { Lines = 1, Points = 2 };
enum class ScrollPhase : std::uint8_t {
    None = 0,
    MayBegin = 1,
    Began = 2,
    Changed = 3,
    Ended = 4,
    Cancelled = 5,
};
enum class MomentumPhase : std::uint8_t { None = 0, Began = 1, Changed = 2, Ended = 3 };
enum class ItemKind : std::uint8_t { File = 1, Folder = 2 };
enum class DragOutcome : std::uint8_t { Dropped = 1, Cancelled = 2, Failed = 3 };
enum class SendOutcome : std::uint8_t { Received = 1, Declined = 2, Failed = 3 };
/// Why the computer a shared window belongs to ended it.
enum class WindowCloseReason : std::uint8_t {
    BroughtBack = 1, ///< its user took it back
    AppClosed = 2,   ///< the app closed the window or quit
    Failed = 3,      ///< its picture could not be captured or encoded
};
/// Why the computer that shows a shared window gives it back.
enum class WindowReturnReason : std::uint8_t {
    ClosedByUser = 1,
    NotPermitted = 2,
    Failed = 3,  ///< it cannot show the picture
    Busy = 4,    ///< it shows as many windows as it can
    Dragged = 5, ///< dragged back to its owner
};
/// The cursor an app shows, as a kind each computer draws with its own cursors.
enum class CursorKind : std::uint8_t {
    Hidden = 0,
    Arrow = 1,
    Text = 2,
    Link = 3,
    Crosshair = 4,
    NotAllowed = 5,
    ResizeHorizontal = 6,
    ResizeVertical = 7,
    ResizeDiagonalDown = 8, ///< between top left and bottom right
    ResizeDiagonalUp = 9,   ///< between bottom left and top right
    Move = 10,
    Grab = 11,
    Grabbing = 12,
    Wait = 13,
};
enum class ClipboardFormat : std::uint8_t {
    PlainText = 1,
    RichText = 2,
    Html = 3,
    Image = 4,
    Files = 5,
};

/// Enter's `locks` bits.
inline constexpr std::uint8_t kCapsLock = 1U << 0U;
inline constexpr std::uint8_t kKnownLocks = kCapsLock;
inline constexpr std::uint16_t kKeyboardPage = 7;
inline constexpr std::uint16_t kConsumerPage = 12;

inline constexpr std::uint32_t kFeatureTakesControl = 1U << 0U;
inline constexpr std::uint32_t kFeatureDragSource = 1U << 1U;
inline constexpr std::uint32_t kFeatureDragTarget = 1U << 2U;
inline constexpr std::uint32_t kFeatureClipboard = 1U << 3U;
inline constexpr std::uint32_t kFeatureFiles = 1U << 4U;
/// Shows windows of the peer. From protocol minor 2: an older peer refuses a Capabilities with it.
inline constexpr std::uint32_t kFeatureWindows = 1U << 5U;

/// The features a peer speaking protocol minor `minor` may be told about.
constexpr std::uint32_t features_known_to(std::uint8_t minor) {
    return minor >= 2 ? kKnownFeatures : kKnownFeatures & ~kFeatureWindows;
}

struct Hello {
    static constexpr ControlType kType = ControlType::Hello;
    Platform platform = Platform::MacOS;
    std::uint8_t protocol_minor = kMinorVersion;
    Id group_id{};
    std::string device_name;
    bool operator==(const Hello&) const = default;
};

struct HandshakeMessage {
    static constexpr ControlType kType = ControlType::HandshakeMessage;
    std::uint8_t step = 1;
    std::vector<std::uint8_t> payload;
    bool operator==(const HandshakeMessage&) const = default;
};

struct PairingConfirm {
    static constexpr ControlType kType = ControlType::PairingConfirm;
    PairingDecision decision = PairingDecision::Accepted;
    bool operator==(const PairingConfirm&) const = default;
};

struct Capabilities {
    static constexpr ControlType kType = ControlType::Capabilities;
    std::uint32_t features = 0;
    std::uint8_t max_transfer_streams = 1;
    bool operator==(const Capabilities&) const = default;
};

struct SessionSetup {
    static constexpr ControlType kType = ControlType::SessionSetup;
    std::uint16_t udp_port = 0;
    std::uint16_t listen_port = 0;
    Id input_token{};
    Id transfer_token{};
    bool operator==(const SessionSetup&) const = default;
};

struct Ping {
    static constexpr ControlType kType = ControlType::Ping;
    std::uint32_t ping_id = 0;
    std::uint64_t send_time_us = 0;
    bool operator==(const Ping&) const = default;
};

struct Pong {
    static constexpr ControlType kType = ControlType::Pong;
    std::uint32_t ping_id = 0;
    std::uint64_t ping_send_time_us = 0;
    std::uint64_t receive_time_us = 0;
    std::uint64_t reply_time_us = 0;
    bool operator==(const Pong&) const = default;
};

struct Heartbeat {
    static constexpr ControlType kType = ControlType::Heartbeat;
    bool operator==(const Heartbeat&) const = default;
};

/// The Error message (type 0x09); named PeerError to keep it apart from protocol::Error.
struct PeerError {
    static constexpr ControlType kType = ControlType::Error;
    std::uint16_t code = 0;
    bool operator==(const PeerError&) const = default;
};

struct Bye {
    static constexpr ControlType kType = ControlType::Bye;
    ByeReason reason = ByeReason::UserDisconnected;
    bool operator==(const Bye&) const = default;
};

struct RosterMember {
    Id device_id{};
    PublicKey public_key{};
    std::uint32_t epoch = 1;
    Platform platform = Platform::MacOS;
    std::string name;
    bool operator==(const RosterMember&) const = default;
};

struct Revocation {
    Id device_id{};
    std::uint32_t epoch = 1;
    bool operator==(const Revocation&) const = default;
};

/// RosterBlock flags.
inline constexpr std::uint8_t kBlockBlocked = 1U << 0U;

/// A device blocked or unblocked; the entry with the higher version holds.
struct RosterBlock {
    Id device_id{};
    std::uint32_t version = 1;
    bool blocked = true;
    Platform platform = Platform::MacOS;
    std::string name;
    bool operator==(const RosterBlock&) const = default;
};

struct RosterState {
    static constexpr ControlType kType = ControlType::RosterState;
    Id group_id{};
    std::vector<RosterMember> members;
    std::vector<Revocation> revocations;
    std::vector<RosterBlock> blocks;
    bool operator==(const RosterState&) const = default;
};

struct Monitor {
    Id key{};
    // The frame in the computer's logical desktop space (points, device-independent pixels).
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    // The same monitor in native cursor units (macOS points, Windows physical pixels).
    std::int32_t native_x = 0;
    std::int32_t native_y = 0;
    std::int32_t native_width = 0;
    std::int32_t native_height = 0;
    std::uint16_t pixel_width = 0;
    std::uint16_t pixel_height = 0;
    bool primary = false;
    bool operator==(const Monitor&) const = default;
};

struct ScreenReport {
    static constexpr ControlType kType = ControlType::ScreenReport;
    std::vector<Monitor> monitors;
    bool operator==(const ScreenReport&) const = default;
};

struct Placement {
    Id device_id{};
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool detached = false;
    bool operator==(const Placement&) const = default;
};

struct LayoutState {
    static constexpr ControlType kType = ControlType::LayoutState;
    std::uint64_t revision = 0;
    Id author{};
    std::vector<Placement> placements;
    bool operator==(const LayoutState&) const = default;
};

struct Enter {
    static constexpr ControlType kType = ControlType::Enter;
    std::uint32_t control_id = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint8_t modifiers = 0;
    std::uint8_t locks = 0; ///< kCapsLock when Caps Lock is on at the controller
    std::uint32_t drag_id = 0;
    bool operator==(const Enter&) const = default;
};

struct Leave {
    static constexpr ControlType kType = ControlType::Leave;
    std::uint32_t control_id = 0;
    LeaveReason reason = LeaveReason::CrossedOn;
    bool operator==(const Leave&) const = default;
};

struct Refuse {
    static constexpr ControlType kType = ControlType::Refuse;
    std::uint32_t control_id = 0;
    RefuseReason reason = RefuseReason::Locked;
    bool operator==(const Refuse&) const = default;
};

struct KeyEvent {
    static constexpr ControlType kType = ControlType::KeyEvent;
    std::uint32_t control_id = 0;
    std::uint16_t page = kKeyboardPage;
    std::uint16_t usage = 0;
    KeyAction action = KeyAction::Down;
    bool operator==(const KeyEvent&) const = default;
};

struct ButtonEvent {
    static constexpr ControlType kType = ControlType::ButtonEvent;
    std::uint32_t control_id = 0;
    std::uint8_t button = 0;
    ButtonAction action = ButtonAction::Down;
    std::uint8_t click_count = 1;
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool operator==(const ButtonEvent&) const = default;
};

struct ScrollEvent {
    static constexpr ControlType kType = ControlType::ScrollEvent;
    std::uint32_t control_id = 0;
    ScrollUnit unit = ScrollUnit::Lines;
    ScrollPhase phase = ScrollPhase::None;
    MomentumPhase momentum = MomentumPhase::None;
    std::int32_t dx = 0; ///< 1/256 of a unit
    std::int32_t dy = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool operator==(const ScrollEvent&) const = default;
};

struct ReleaseAll {
    static constexpr ControlType kType = ControlType::ReleaseAll;
    std::uint32_t control_id = 0;
    bool operator==(const ReleaseAll&) const = default;
};

struct CursorReport {
    static constexpr ControlType kType = ControlType::CursorReport;
    std::uint32_t control_id = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool operator==(const CursorReport&) const = default;
};

struct LocalTakeover {
    static constexpr ControlType kType = ControlType::LocalTakeover;
    std::uint32_t control_id = 0;
    bool operator==(const LocalTakeover&) const = default;
};

struct DragProbe {
    static constexpr ControlType kType = ControlType::DragProbe;
    std::uint32_t probe_id = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool operator==(const DragProbe&) const = default;
};

struct OfferedItem {
    ItemKind kind = ItemKind::File;
    std::uint64_t byte_count = 0;
    std::string content_type;
    std::string name;
    bool operator==(const OfferedItem&) const = default;
};

struct DragOffer {
    static constexpr ControlType kType = ControlType::DragOffer;
    std::uint32_t probe_id = 0;
    std::uint32_t drag_id = 0; ///< 0: no drag in progress, and no items
    Id source{};               ///< the computer the drag started on; zero without a drag
    std::vector<OfferedItem> items;
    bool operator==(const DragOffer&) const = default;
};

struct DragResult {
    static constexpr ControlType kType = ControlType::DragResult;
    std::uint32_t drag_id = 0;
    DragOutcome outcome = DragOutcome::Dropped;
    bool operator==(const DragResult&) const = default;
};

/// The answer to a DragProbe where a window is being moved by its title bar (protocol minor 2).
struct WindowDragOffer {
    static constexpr ControlType kType = ControlType::WindowDragOffer;
    std::uint32_t probe_id = 0;
    std::uint32_t drag_id = 0;
    Id owner{};                  ///< the computer the window's app runs on
    std::uint32_t window_id = 0; ///< the owner's ID of a shared window; 0: it is on its owner
    bool operator==(const WindowDragOffer&) const = default;
};

/// The controller carried the window of an offer away: it goes to `target`.
struct WindowDragTaken {
    static constexpr ControlType kType = ControlType::WindowDragTaken;
    std::uint32_t drag_id = 0;
    Id target{};
    bool operator==(const WindowDragTaken&) const = default;
};

/// After an Enter: the controller's left button holds a window that is on its way there.
struct WindowDragHeld {
    static constexpr ControlType kType = ControlType::WindowDragHeld;
    std::uint32_t control_id = 0;
    bool operator==(const WindowDragHeld&) const = default;
};

/// Files sent to one member without a drag (protocol minor 1).
struct SendOffer {
    static constexpr ControlType kType = ControlType::SendOffer;
    std::uint64_t send_id = 0;
    std::vector<OfferedItem> items;
    bool operator==(const SendOffer&) const = default;
};

struct SendResult {
    static constexpr ControlType kType = ControlType::SendResult;
    std::uint64_t send_id = 0;
    SendOutcome outcome = SendOutcome::Received;
    bool operator==(const SendResult&) const = default;
};

/// How a shared window looks (protocol minor 2). The size is the encoded picture's, so even.
struct WindowLook {
    std::uint16_t pixel_width = 0;
    std::uint16_t pixel_height = 0;
    std::uint16_t scale_percent = 100; ///< pixels per point, times 100
    std::string title;                 ///< may be empty
    bool operator==(const WindowLook&) const = default;
};

/// A window of the sender moves to the receiver. The sender numbers its windows.
struct WindowOpen {
    static constexpr ControlType kType = ControlType::WindowOpen;
    std::uint32_t window_id = 0;
    /// Of a window dragged there: where it is held, in thousandths of its width from the left.
    std::optional<std::uint16_t> grab;
    WindowLook look;
    std::string app_name;
    bool operator==(const WindowOpen&) const = default;
};

/// The window's size, scale or title changed; frames of the new size begin with a keyframe.
struct WindowUpdate {
    static constexpr ControlType kType = ControlType::WindowUpdate;
    std::uint32_t window_id = 0;
    WindowLook look;
    bool operator==(const WindowUpdate&) const = default;
};

struct WindowClose {
    static constexpr ControlType kType = ControlType::WindowClose;
    std::uint32_t window_id = 0;
    WindowCloseReason reason = WindowCloseReason::BroughtBack;
    bool operator==(const WindowClose&) const = default;
};

struct WindowReturn {
    static constexpr ControlType kType = ControlType::WindowReturn;
    std::uint32_t window_id = 0;
    WindowReturnReason reason = WindowReturnReason::ClosedByUser;
    std::uint16_t grab = 0; ///< Dragged: as in WindowOpen; otherwise 0
    bool operator==(const WindowReturn&) const = default;
};

struct KeyframeRequest {
    static constexpr ControlType kType = ControlType::KeyframeRequest;
    std::uint32_t window_id = 0;
    bool operator==(const KeyframeRequest&) const = default;
};

struct NackRange {
    std::uint16_t first_fragment = 0;
    std::uint16_t count = 0;
    bool operator==(const NackRange&) const = default;
};

/// Fragments of a frame that did not arrive, to be sent again.
struct VideoNack {
    static constexpr ControlType kType = ControlType::VideoNack;
    std::uint32_t window_id = 0;
    std::uint32_t frame_id = 0;
    std::vector<NackRange> ranges;
    bool operator==(const VideoNack&) const = default;
};

/// Whether the viewer's cursor is over the picture and whether its window has the keyboard. Keys
/// count only while it has.
struct WindowPresence {
    static constexpr ControlType kType = ControlType::WindowPresence;
    std::uint32_t window_id = 0;
    bool hovered = false;
    bool keyboard = false;
    std::uint8_t modifiers = 0; ///< held when the window got the keyboard, as in Enter
    std::uint8_t locks = 0;     ///< kCapsLock when Caps Lock is on at the viewer
    bool operator==(const WindowPresence&) const = default;
};

struct WindowKey {
    static constexpr ControlType kType = ControlType::WindowKey;
    std::uint32_t window_id = 0;
    std::uint16_t page = kKeyboardPage;
    std::uint16_t usage = 0;
    KeyAction action = KeyAction::Down;
    bool operator==(const WindowKey&) const = default;
};

/// Positions in a window's picture are in 1/16 pixel from its top left corner; while a button is
/// held they may lie outside.
struct WindowButton {
    static constexpr ControlType kType = ControlType::WindowButton;
    std::uint32_t window_id = 0;
    std::uint8_t button = 0;
    ButtonAction action = ButtonAction::Down;
    std::uint8_t click_count = 1;
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool operator==(const WindowButton&) const = default;
};

struct WindowScroll {
    static constexpr ControlType kType = ControlType::WindowScroll;
    std::uint32_t window_id = 0;
    ScrollUnit unit = ScrollUnit::Lines;
    ScrollPhase phase = ScrollPhase::None;
    MomentumPhase momentum = MomentumPhase::None;
    std::int32_t dx = 0; ///< 1/256 of a unit
    std::int32_t dy = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool operator==(const WindowScroll&) const = default;
};

/// The cursor the app shows over the window.
struct WindowCursor {
    static constexpr ControlType kType = ControlType::WindowCursor;
    std::uint32_t window_id = 0;
    CursorKind kind = CursorKind::Arrow;
    bool operator==(const WindowCursor&) const = default;
};

/// Viewer to owner: the user gave the window this size, in points of the whole picture. The owner
/// answers with a WindowUpdate when its size changes, which may be another one.
struct WindowResize {
    static constexpr ControlType kType = ControlType::WindowResize;
    std::uint32_t window_id = 0;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    bool operator==(const WindowResize&) const = default;
};

/// The icon of the window's app, for the viewer's task switcher: a PNG image.
struct WindowIcon {
    static constexpr ControlType kType = ControlType::WindowIcon;
    std::uint32_t window_id = 0;
    std::vector<std::uint8_t> png;
    bool operator==(const WindowIcon&) const = default;
};

struct AnnouncedFormat {
    ClipboardFormat format = ClipboardFormat::PlainText;
    std::uint64_t byte_count = 0;
    bool operator==(const AnnouncedFormat&) const = default;
};

struct ClipboardAnnounce {
    static constexpr ControlType kType = ControlType::ClipboardAnnounce;
    std::uint64_t clip_id = 0;
    std::vector<AnnouncedFormat> formats;
    bool operator==(const ClipboardAnnounce&) const = default;
};

using ControlMessage =
    std::variant<Hello, HandshakeMessage, PairingConfirm, Capabilities, SessionSetup, Ping, Pong,
                 Heartbeat, PeerError, Bye, RosterState, ScreenReport, LayoutState, Enter, Leave,
                 Refuse, KeyEvent, ButtonEvent, ScrollEvent, ReleaseAll, CursorReport,
                 LocalTakeover, DragProbe, DragOffer, DragResult, WindowDragOffer, WindowDragTaken,
                 WindowDragHeld, ClipboardAnnounce, SendOffer, SendResult, WindowOpen, WindowUpdate,
                 WindowClose, WindowReturn, KeyframeRequest, VideoNack, WindowPresence, WindowKey,
                 WindowButton, WindowScroll, WindowCursor, WindowResize, WindowIcon>;

[[nodiscard]] ControlType type_of(const ControlMessage& message);

/// Decodes one control message (the frame payload, without the length prefix).
[[nodiscard]] Expected<ControlMessage, Error> decode_control(std::span<const std::uint8_t> bytes);

/// Encodes one control message; fails with the error a decoder would report for invalid values,
/// or TooLarge when it does not fit in kMaxControlMessageSize.
[[nodiscard]] Expected<std::vector<std::uint8_t>, Error>
encode_control(const ControlMessage& message);

} // namespace osdrop::protocol
