#pragma once

// Windows moved between members (DEVPLAN, Phase 24; docs/PROTOCOL.md, "Shared windows"). The owner
// is the computer an app runs on, the viewer the one that shows its window; every computer is both.
// The platforms capture and encode on one side, decode and show on the other; this layer numbers
// the windows, carries their pictures, repairs losses and ends every window whose member goes away.
//
// The layer is the last in the mesh's observer chain: it keeps the window messages and the video to
// itself and passes everything else on to `next`.

#include "control/control.hpp"
#include "control/held_inputs.hpp"
#include "media/packetizer.hpp"
#include "media/rate_limiter.hpp"
#include "media/reassembler.hpp"
#include "media/retransmit_cache.hpp"
#include "mesh/mesh.hpp"
#include "protocol/control_messages.hpp"
#include "util/error.hpp"
#include "util/expected.hpp"
#include "util/time.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace osdrop::window {

using mesh::DeviceId;

struct WindowTunables {
    /// Windows this computer shares at once, and windows it shows at once. Each shown window can
    /// hold several unfinished frames, so the second also bounds memory.
    std::size_t max_shared = 4;
    /// 0 on a platform that shows none: every window goes back to its owner.
    std::size_t max_shown = 8;
    /// Viewer: minimum spacing of KeyframeRequests per window.
    Microseconds keyframe_request_interval{250'000};
    /// Owner: requests closer together than this produce one keyframe.
    Microseconds keyframe_coalesce_interval{100'000};
    /// Owner: a window's last fragment is sent again at these delays unless a newer frame went
    /// out. A still window sends no frames, so without this a lost last frame would go unnoticed.
    std::array<Microseconds, 3> tail_repeat_delays{Microseconds{50'000}, Microseconds{200'000},
                                                   Microseconds{700'000}};
    std::size_t retransmit_frames = 16;
    std::size_t retransmit_bytes = std::size_t{8} * 1024 * 1024;
    /// Owner: this many fragments of a frame leave at once, the rest no faster than the rate
    /// below, so a large keyframe neither overflows Wi-Fi queues nor delays the pointer.
    std::uint16_t pacing_burst_fragments = 8;
    std::uint32_t pacing_bits_per_second = 100'000'000;
    /// How often paced frames and unfinished frames are looked after.
    Microseconds pacing_interval{1'000};
    Microseconds repair_interval{2'000};
    media::ReassemblerConfig reassembly;
};

/// A window another member shares with this computer.
struct ShownWindowId {
    DeviceId owner{};
    std::uint32_t window_id = 0;
    auto operator<=>(const ShownWindowId&) const = default;
};

/// Callbacks on the mesh's thread. They must not call back into the layer.
class SharedWindowsObserver {
public:
    virtual ~SharedWindowsObserver() = default;

    // --- Owner ---
    /// The window is no longer shared: bring it back to this computer's own screen. `reason` is
    /// empty when the viewer's session ended. Not called for close(). `grab`, for a window dragged
    /// back: where the user holds it, in thousandths of its width.
    virtual void on_window_returned(std::uint32_t window_id,
                                    std::optional<protocol::WindowReturnReason> reason,
                                    std::uint16_t grab) = 0;
    /// Encode the window's current picture as a keyframe, also when it did not change.
    virtual void on_keyframe_needed(std::uint32_t window_id) = 0;
    /// The viewer's cursor came over the picture or left it, or its window got or lost the
    /// keyboard. Everything held is released before either is reported lost.
    virtual void on_window_presence(std::uint32_t window_id, bool hovered, bool keyboard) = 0;
    /// Input for the window; positions are in 1/16 pixel of its picture. Every key and button
    /// that goes down comes up again, however the window ends.
    virtual void on_window_input(std::uint32_t window_id, const control::Injection& input) = 0;
    /// The viewer's user gave the window another size, in points of the whole picture. Resize it as
    /// far as its app allows and tell the viewer with update(), also when the size stays as it is.
    virtual void on_window_resize(std::uint32_t window_id, std::uint16_t width,
                                  std::uint16_t height) = 0;

    // --- Viewer ---
    /// `grab`: the window was dragged here and is held there, in thousandths of its width.
    virtual void on_window_opened(const ShownWindowId& id, const protocol::WindowLook& look,
                                  const std::string& app_name,
                                  std::optional<std::uint16_t> grab) = 0;
    virtual void on_window_updated(const ShownWindowId& id, const protocol::WindowLook& look) = 0;
    /// `reason` is empty when the owner's session ended or this computer no longer shows the
    /// owner's windows. Not called for return_window().
    virtual void on_window_closed(const ShownWindowId& id,
                                  std::optional<protocol::WindowCloseReason> reason) = 0;
    /// The cursor to show over the window.
    virtual void on_window_cursor(const ShownWindowId& id, protocol::CursorKind kind) = 0;
    /// The icon of the window's app, a PNG image; valid only during the call.
    virtual void on_window_icon(const ShownWindowId& id, std::span<const std::uint8_t> png) = 0;
    /// The next frame, in order; its data is valid only during the call.
    virtual void on_window_frame(const ShownWindowId& id, const media::CompletedFrame& frame) = 0;
};

class SharedWindows final : public mesh::MeshObserver, public mesh::TimedLayer {
public:
    SharedWindows(protocol::Platform platform, const WindowTunables& tunables,
                  SharedWindowsObserver& observer, mesh::MeshObserver& next);
    ~SharedWindows() override;
    SharedWindows(const SharedWindows&) = delete;
    SharedWindows& operator=(const SharedWindows&) = delete;
    SharedWindows(SharedWindows&&) = delete;
    SharedWindows& operator=(SharedWindows&&) = delete;

    /// The mesh to send through; set once, before the mesh delivers anything.
    void attach(mesh::Mesh& mesh);

    // --- Commands, on the mesh's thread; flush the mesh afterwards ---
    /// The members whose windows this computer shows. Windows of others go back to them.
    void set_window_sources(std::set<DeviceId> devices);
    /// The members that may control this computer, and with it the windows it shares with them.
    void set_controllers(const std::set<DeviceId>& devices);
    /// How keys pressed in shown windows travel, as for Control.
    void set_modifier_mapping(control::ModifierMapping mapping) { mapping_ = mapping; }

    /// Shares a window with the connected member `device`: its new ID. INVALID_STATE when the
    /// member is not connected, UNSUPPORTED_VERSION when it does not know shared windows,
    /// NOT_PERMITTED when it does not take this computer's, PEER_BUSY when this computer shares
    /// as many as it can; otherwise as the encoder for a look or name that is not valid. `grab`:
    /// where the user holds a window dragged there, in thousandths of its width.
    [[nodiscard]] Expected<std::uint32_t, Error>
    share(const DeviceId& device, const protocol::WindowLook& look, const std::string& app_name,
          std::optional<std::uint16_t> grab = std::nullopt);
    /// The window's size, scale or title changed. NOT_FOUND for a window that is not shared.
    [[nodiscard]] Status<Error> update(std::uint32_t window_id, const protocol::WindowLook& look);
    /// Sends the window's next frame; `unit`'s window ID is not read. NOT_FOUND as above.
    [[nodiscard]] Status<Error> send_frame(std::uint32_t window_id, media::AccessUnit unit,
                                           TimePoint now);
    [[nodiscard]] Status<Error> close(std::uint32_t window_id, protocol::WindowCloseReason reason);

    /// The cursor the app shows over a shared window; sent when it changes.
    [[nodiscard]] Status<Error> set_cursor(std::uint32_t window_id, protocol::CursorKind kind);
    /// The icon of a shared window's app, a PNG image; VALUE_OUT_OF_RANGE when it is none or too
    /// large (kMaxIconBytes, kMaxIconSide).
    [[nodiscard]] Status<Error> set_icon(std::uint32_t window_id, std::vector<std::uint8_t> png);

    /// The cursor came over a shown window's picture or left it, or the window got or lost the
    /// keyboard; also when Caps Lock changes. `presence`'s window ID is not read.
    [[nodiscard]] Status<Error> set_presence(const ShownWindowId& id,
                                             protocol::WindowPresence presence);
    /// The user gave a shown window this size, in points of the owner (1 to 8192 a side).
    [[nodiscard]] Status<Error> resize(const ShownWindowId& id, std::uint16_t width,
                                       std::uint16_t height);
    /// Input in a shown window, in 1/16 pixel of its picture. Caps Lock goes with set_presence;
    /// its key is ignored here.
    [[nodiscard]] Status<Error> input(const ShownWindowId& id, const control::Injection& input,
                                      TimePoint captured);
    /// Gives a shown window back to its owner. NOT_FOUND for a window that is not shown. `grab`:
    /// for Dragged, where the user holds it, in thousandths of its width.
    [[nodiscard]] Status<Error> return_window(const ShownWindowId& id,
                                              protocol::WindowReturnReason reason,
                                              std::uint16_t grab = 0);
    /// The decoder lost its place: nothing more is delivered until the next keyframe.
    [[nodiscard]] Status<Error> request_keyframe(const ShownWindowId& id);

    // --- mesh::TimedLayer ---
    [[nodiscard]] TimePoint next_wakeup() const override;
    void on_timer(TimePoint now) override;

    // --- mesh::MeshObserver ---
    mesh::TrustVerdict on_trust_query(const crypto::Key& peer_key,
                                      const protocol::Hello& hello) override;
    void on_pairing_code(mesh::ConnectionId connection, std::uint32_t code,
                         const crypto::Key& peer_key, const protocol::Hello& hello) override;
    void on_paired(const crypto::Key& peer_key, const protocol::Hello& hello) override;
    void on_pairing_failed(mesh::ConnectionId connection, Error reason) override;
    void on_peer_connected(const DeviceId& device, const crypto::Key& peer_key,
                           const protocol::Hello& hello,
                           const protocol::Capabilities& capabilities) override;
    void on_peer_disconnected(const DeviceId& device, std::optional<Error> reason,
                              std::optional<protocol::ByeReason> bye) override;
    void on_peer_capabilities(const DeviceId& device,
                              const protocol::Capabilities& capabilities) override;
    void on_peer_responsive(const DeviceId& device, bool responsive) override;
    void on_message(const DeviceId& device, const protocol::ControlMessage& message) override;
    void on_motion(const DeviceId& device, const protocol::PointerMotion& motion) override;
    void on_window_motion(const DeviceId& device, const protocol::WindowMotion& motion) override;
    void on_video(const DeviceId& device, const protocol::VideoFragment& fragment) override;
    void on_transfer_opened(const DeviceId& device, std::uint32_t stream_id) override;
    void on_transfer_message(const DeviceId& device, std::uint32_t stream_id,
                             const protocol::TransferMessage& message) override;
    void on_transfer_writable(const DeviceId& device, std::uint32_t stream_id) override;
    void on_transfer_closed(const DeviceId& device, std::uint32_t stream_id,
                            std::optional<Error> reason) override;
    void on_stats(const DeviceId& device, const mesh::SessionStats& stats) override;
    void on_log(mesh::LogLevel level, std::string_view message) override;

private:
    struct Peer {
        std::uint8_t minor = 0;
        protocol::Platform platform = protocol::Platform::MacOS;
        bool shows_windows = false;
        Microseconds rtt{0};
    };
    struct Shared;
    class Shown;
    /// A frame on its way out: its fragments leave evenly over `duration`, from `start`.
    struct PacedFrame {
        std::uint32_t window_id = 0;
        std::uint32_t frame_id = 0;
        std::uint16_t next = 0;
        std::uint16_t count = 0;
        TimePoint start;
        Microseconds duration{0};
    };

    /// Handles a window message; false for any other.
    bool handle(const DeviceId& device, const protocol::ControlMessage& message);
    void receive_open(const DeviceId& device, const protocol::WindowOpen& open);
    void receive_update(const DeviceId& device, const protocol::WindowUpdate& update);
    void receive_close(const DeviceId& device, const protocol::WindowClose& close);
    void receive_return(const DeviceId& device, const protocol::WindowReturn& returned);
    void receive_keyframe_request(const DeviceId& device, std::uint32_t window_id);
    void receive_nack(const DeviceId& device, const protocol::VideoNack& nack);
    void receive_presence(const DeviceId& device, const protocol::WindowPresence& presence);
    void receive_key(const DeviceId& device, const protocol::WindowKey& key);
    void receive_button(const DeviceId& device, const protocol::WindowButton& button);
    void receive_scroll(const DeviceId& device, const protocol::WindowScroll& scroll);
    void receive_cursor(const DeviceId& device, const protocol::WindowCursor& cursor);
    void receive_icon(const DeviceId& device, const protocol::WindowIcon& icon);
    /// Releases what the viewer holds in the window: its keys, or its buttons as well.
    void release_held(std::uint32_t window_id, Shared& window, bool buttons);
    /// Releases everything and reports the viewer's cursor and keyboard gone.
    void end_presence(std::uint32_t window_id, Shared& window);
    /// Whether keys to `device` swap Control and Command.
    [[nodiscard]] bool swaps_modifiers(const DeviceId& device) const;
    /// The window `window_id` if it is shared with `device`, otherwise nullptr.
    [[nodiscard]] Shared* shared_with(const DeviceId& device, std::uint32_t window_id);
    /// Ends every window shared with `device`, or shown for it.
    void end_shared(const DeviceId& device, std::optional<protocol::WindowReturnReason> reason);
    void end_shown(const DeviceId& device);
    /// Video is sent only from deferred work: sending settles the mesh, which may end sessions
    /// and with them windows, but not while it already runs deferred work.
    void defer_sending();
    void send_paced(TimePoint now);
    void repeat_tails(TimePoint now);
    void send_fragments(const DeviceId& device, std::uint32_t frame_id,
                        const media::AccessUnit& unit, std::uint16_t first, std::uint16_t count,
                        TimePoint now);
    void send_message(const DeviceId& device, protocol::ControlMessage message);

    protocol::Platform platform_;
    WindowTunables tunables_;
    control::ModifierMapping mapping_ = control::ModifierMapping::Shortcuts;
    SharedWindowsObserver& observer_;
    mesh::MeshObserver& next_;
    mesh::Mesh* mesh_ = nullptr; // set by attach(); outlives this layer

    std::map<DeviceId, Peer> peers_; ///< connected members
    std::set<DeviceId> window_sources_;
    std::uint32_t last_window_id_ = 0;
    std::map<std::uint32_t, Shared> shared_;
    std::map<ShownWindowId, std::unique_ptr<Shown>> shown_;
    std::deque<PacedFrame> paced_;
    TimePoint paced_until_;
    TimePoint last_timer_;
    std::vector<protocol::VideoFragment> fragments_; ///< reused, so sending does not allocate
};

} // namespace osdrop::window
