#include "window/shared_windows.hpp"

#include "protocol/constants.hpp"

#include <algorithm>
#include <ranges>
#include <utility>
#include <variant>

namespace osdrop::window {
namespace {

using control::HeldKey;
using control::MoveCursor;
using control::SetCapsLock;
using protocol::WindowCloseReason;
using protocol::WindowReturnReason;

constexpr std::uint8_t kFirstMinorWithWindows = 2;
constexpr std::int64_t kBitsPerFragment = std::int64_t{protocol::kMaxDatagramSize} * 8;

// The standard visitor idiom: one call operator per lambda.
template <typename... Visitors>
struct Overloaded : Visitors... { // NOLINT(misc-multiple-inheritance)
    using Visitors::operator()...;
};

} // namespace

/// A window of this computer, shown on another.
struct SharedWindows::Shared {
    Shared(const DeviceId& viewer, protocol::WindowLook first_look, const WindowTunables& tunables)
        : device(viewer), look(std::move(first_look)),
          cache(tunables.retransmit_frames, tunables.retransmit_bytes),
          keyframe_limiter(tunables.keyframe_coalesce_interval) {}

    DeviceId device;
    protocol::WindowLook look;
    media::Packetizer packetizer;
    media::RetransmitCache cache;
    media::RateLimiter keyframe_limiter;
    std::optional<std::uint32_t> last_frame_id;
    TimePoint last_frame_at;
    std::size_t tail_repeats = 0;
    std::optional<protocol::CursorKind> cursor; ///< as last sent

    // What the viewer does in the window.
    bool hovered = false;
    bool keyboard = false;
    bool owes_look = false; ///< the viewer asked for a size: it hears the look, changed or not
    std::optional<bool> caps_lock; ///< as last applied while it has the keyboard
    control::HeldInputs held;
    layout::Point position; ///< its cursor, for releasing buttons
    /// What it last said, while it is silent: it may not have noticed the silence, so it is taken
    /// up again when the viewer answers.
    std::optional<protocol::WindowPresence> paused;
    std::optional<protocol::WindowPresence> presence; ///< as last said
};

/// A window of another computer, shown on this one.
class SharedWindows::Shown final : public media::ReassemblySink {
public:
    Shown(SharedWindows& layer, ShownWindowId id)
        : id_(id), layer_(&layer), reassembler_(id.window_id, layer.tunables_.reassembly, *this),
          keyframe_limiter_(layer.tunables_.keyframe_request_interval) {}

    void add(const protocol::VideoFragment& fragment, TimePoint now) {
        now_ = now;
        reassembler_.add(fragment, now);
    }
    void tick(TimePoint now) {
        now_ = now;
        reassembler_.tick(now);
    }
    void set_rtt(Microseconds rtt) { reassembler_.set_rtt(rtt); }
    void restart() { reassembler_.reset(); }
    [[nodiscard]] TimePoint next_wakeup(TimePoint last_timer) const {
        if (reassembler_.has_unfinished_frames()) {
            return last_timer + layer_->tunables_.repair_interval;
        }
        return reassembler_.waiting_for_keyframe() ? keyframe_limiter_.next_allowed()
                                                   : TimePoint::max();
    }

    // media::ReassemblySink
    void on_frame(const media::CompletedFrame& frame) override {
        layer_->observer_.on_window_frame(id_, frame);
    }
    void on_nack(const protocol::VideoNack& nack) override {
        layer_->send_message(id_.owner, nack);
    }
    void on_keyframe_needed() override {
        if (keyframe_limiter_.allow(now_)) {
            layer_->send_message(id_.owner, protocol::KeyframeRequest{.window_id = id_.window_id});
        }
    }

private:
    ShownWindowId id_;
    SharedWindows* layer_; // never null; owns this
    media::Reassembler reassembler_;
    media::RateLimiter keyframe_limiter_;
    TimePoint now_;
};

SharedWindows::SharedWindows(protocol::Platform platform, const WindowTunables& tunables,
                             SharedWindowsObserver& observer, mesh::MeshObserver& next)
    : platform_(platform), tunables_(tunables), observer_(observer), next_(next) {}

SharedWindows::~SharedWindows() = default;

void SharedWindows::attach(mesh::Mesh& mesh) {
    mesh_ = &mesh;
    mesh.set_timed_layer(*this);
}

void SharedWindows::send_message(const DeviceId& device, protocol::ControlMessage message) {
    if (mesh_ == nullptr) {
        return;
    }
    mesh_->defer([device, message = std::move(message)](mesh::Mesh& mesh, TimePoint now) {
        static_cast<void>(mesh.send_message(device, message, now)); // gone: its session ended
    });
}

// --- Owner ---------------------------------------------------------------------------------------

Expected<std::uint32_t, Error> SharedWindows::share(const DeviceId& device,
                                                    const protocol::WindowLook& look,
                                                    const std::string& app_name,
                                                    std::optional<std::uint16_t> grab) {
    using Result = Expected<std::uint32_t, Error>;
    const auto peer = peers_.find(device);
    if (mesh_ == nullptr || peer == peers_.end()) {
        return Result::failure(Error::InvalidState);
    }
    if (peer->second.minor < kFirstMinorWithWindows) {
        return Result::failure(Error::UnsupportedVersion);
    }
    if (!peer->second.shows_windows) {
        return Result::failure(Error::NotPermitted);
    }
    if (shared_.size() >= tunables_.max_shared) {
        return Result::failure(Error::PeerBusy);
    }
    protocol::WindowOpen open{
        .window_id = last_window_id_ + 1, .grab = grab, .look = look, .app_name = app_name};
    if (const auto encoded = protocol::encode_control(open); !encoded) {
        return Result::failure(encoded.error());
    }
    ++last_window_id_;
    shared_.try_emplace(last_window_id_, device, look, tunables_);
    send_message(device, std::move(open));
    return last_window_id_;
}

Status<Error> SharedWindows::update(std::uint32_t window_id, const protocol::WindowLook& look) {
    const auto window = shared_.find(window_id);
    if (window == shared_.end()) {
        return Status<Error>::failure(Error::NotFound);
    }
    if (window->second.look == look && !window->second.owes_look) {
        return Status<Error>::ok();
    }
    protocol::WindowUpdate update{.window_id = window_id, .look = look};
    if (const auto encoded = protocol::encode_control(update); !encoded) {
        return Status<Error>::failure(encoded.error());
    }
    window->second.look = look;
    window->second.owes_look = false;
    send_message(window->second.device, std::move(update));
    return Status<Error>::ok();
}

Status<Error> SharedWindows::send_frame(std::uint32_t window_id, media::AccessUnit unit,
                                        TimePoint now) {
    const auto found = shared_.find(window_id);
    if (found == shared_.end()) {
        return Status<Error>::failure(Error::NotFound);
    }
    Shared& window = found->second;
    unit.window_id = window_id;
    const auto frame_id = window.packetizer.packetize(unit, fragments_);
    if (!frame_id) {
        return Status<Error>::failure(frame_id.error());
    }
    window.cache.store(frame_id.value(), unit);
    const auto count = static_cast<std::uint16_t>(fragments_.size());
    const Microseconds duration{std::int64_t{count} * kBitsPerFragment * 1'000'000 /
                                std::int64_t{tunables_.pacing_bits_per_second}};
    const TimePoint start = std::max(now, paced_until_);
    paced_until_ = start + duration;
    paced_.push_back({.window_id = window_id,
                      .frame_id = frame_id.value(),
                      .next = 0,
                      .count = count,
                      .start = start,
                      .duration = duration});
    window.last_frame_id = frame_id.value();
    window.last_frame_at = paced_until_;
    window.tail_repeats = 0;
    defer_sending();
    return Status<Error>::ok();
}

Status<Error> SharedWindows::close(std::uint32_t window_id, WindowCloseReason reason) {
    const auto window = shared_.find(window_id);
    if (window == shared_.end()) {
        return Status<Error>::failure(Error::NotFound);
    }
    const DeviceId device = window->second.device;
    end_presence(window_id, window->second);
    shared_.erase(window);
    send_message(device, protocol::WindowClose{.window_id = window_id, .reason = reason});
    return Status<Error>::ok();
}

void SharedWindows::send_fragments(const DeviceId& device, std::uint32_t frame_id,
                                   const media::AccessUnit& unit, std::uint16_t first,
                                   std::uint16_t count, TimePoint now) {
    media::Packetizer::fragments(frame_id, unit, first, count, fragments_);
    for (const protocol::VideoFragment& fragment : fragments_) {
        static_cast<void>(mesh_->send_video(device, fragment, now)); // lost like any datagram
    }
}

void SharedWindows::defer_sending() {
    mesh_->defer([this](mesh::Mesh& /*mesh*/, TimePoint now) {
        send_paced(now);
        repeat_tails(now);
    });
}

void SharedWindows::send_paced(TimePoint now) {
    while (!paced_.empty() && now >= paced_.front().start) {
        PacedFrame& frame = paced_.front();
        const auto window = shared_.find(frame.window_id);
        const media::AccessUnit* unit =
            window == shared_.end() ? nullptr : window->second.cache.find(frame.frame_id);
        if (unit == nullptr) {
            paced_.pop_front(); // the window closed, or newer frames took the frame's place
            continue;
        }
        // What is due follows the clock, so a timer that fires late catches up.
        const auto elapsed = std::chrono::duration_cast<Microseconds>(now - frame.start);
        const std::int64_t due =
            elapsed >= frame.duration
                ? frame.count
                : tunables_.pacing_burst_fragments +
                      (std::int64_t{frame.count} * elapsed.count() / frame.duration.count());
        const auto end = static_cast<std::uint16_t>(std::min<std::int64_t>(due, frame.count));
        if (end > frame.next) {
            send_fragments(window->second.device, frame.frame_id, *unit, frame.next,
                           static_cast<std::uint16_t>(end - frame.next), now);
            frame.next = end;
        }
        if (frame.next < frame.count) {
            return;
        }
        paced_.pop_front();
    }
}

void SharedWindows::repeat_tails(TimePoint now) {
    for (auto& [window_id, window] : shared_) {
        if (!window.last_frame_id || window.tail_repeats >= tunables_.tail_repeat_delays.size() ||
            now - window.last_frame_at < tunables_.tail_repeat_delays.at(window.tail_repeats)) {
            continue;
        }
        ++window.tail_repeats;
        if (const media::AccessUnit* unit = window.cache.find(*window.last_frame_id)) {
            const std::uint16_t count = media::Packetizer::fragment_count(unit->data.size());
            send_fragments(window.device, *window.last_frame_id, *unit,
                           static_cast<std::uint16_t>(count - 1), 1, now);
        }
    }
}

SharedWindows::Shared* SharedWindows::shared_with(const DeviceId& device, std::uint32_t window_id) {
    const auto window = shared_.find(window_id);
    return window != shared_.end() && window->second.device == device ? &window->second : nullptr;
}

void SharedWindows::receive_return(const DeviceId& device, const protocol::WindowReturn& returned) {
    Shared* window = shared_with(device, returned.window_id);
    if (window == nullptr) {
        return; // it crossed this computer's own WindowClose
    }
    end_presence(returned.window_id, *window);
    shared_.erase(returned.window_id);
    observer_.on_window_returned(returned.window_id, returned.reason, returned.grab);
}

void SharedWindows::receive_keyframe_request(const DeviceId& device, std::uint32_t window_id) {
    Shared* window = shared_with(device, window_id);
    if (window != nullptr && window->keyframe_limiter.allow(mesh_->now())) {
        observer_.on_keyframe_needed(window_id);
    }
}

void SharedWindows::receive_nack(const DeviceId& device, const protocol::VideoNack& nack) {
    if (shared_with(device, nack.window_id) == nullptr) {
        return;
    }
    mesh_->defer([this, device, nack = nack](mesh::Mesh& /*mesh*/, TimePoint now) {
        const Shared* window = shared_with(device, nack.window_id);
        const media::AccessUnit* unit =
            window == nullptr ? nullptr : window->cache.find(nack.frame_id);
        if (unit == nullptr) {
            return; // too old: the viewer gives the frame up and asks for a keyframe
        }
        for (const protocol::NackRange& range : nack.ranges) {
            send_fragments(device, nack.frame_id, *unit, range.first_fragment, range.count, now);
        }
    });
}

void SharedWindows::end_shared(const DeviceId& device, std::optional<WindowReturnReason> reason) {
    std::vector<std::uint32_t> ended;
    for (auto& [window_id, window] : shared_) {
        if (window.device == device) {
            end_presence(window_id, window);
            ended.push_back(window_id);
        }
    }
    for (const std::uint32_t window_id : ended) {
        shared_.erase(window_id);
        observer_.on_window_returned(window_id, reason, 0);
    }
}

Status<Error> SharedWindows::set_cursor(std::uint32_t window_id, protocol::CursorKind kind) {
    const auto window = shared_.find(window_id);
    if (window == shared_.end()) {
        return Status<Error>::failure(Error::NotFound);
    }
    if (window->second.cursor != kind) {
        window->second.cursor = kind;
        send_message(window->second.device,
                     protocol::WindowCursor{.window_id = window_id, .kind = kind});
    }
    return Status<Error>::ok();
}

Status<Error> SharedWindows::set_icon(std::uint32_t window_id, std::vector<std::uint8_t> png) {
    const auto window = shared_.find(window_id);
    if (window == shared_.end()) {
        return Status<Error>::failure(Error::NotFound);
    }
    protocol::WindowIcon icon{.window_id = window_id, .png = std::move(png)};
    if (const auto encoded = protocol::encode_control(icon); !encoded) {
        return Status<Error>::failure(encoded.error());
    }
    send_message(window->second.device, std::move(icon));
    return Status<Error>::ok();
}

// Input into a shared window. What goes down is recorded, and every way out releases it.

void SharedWindows::set_controllers(const std::set<DeviceId>& devices) {
    for (auto& [window_id, window] : shared_) {
        if (!devices.contains(window.device)) {
            end_presence(window_id, window);
        }
    }
}

void SharedWindows::release_held(std::uint32_t window_id, Shared& window, bool buttons) {
    // A copy: each release changes the ledger.
    const control::HeldInputs held = window.held;
    for (const HeldKey& key : std::views::reverse(held.keys())) {
        window.held.key(key, protocol::KeyAction::Up);
        observer_.on_window_input(window_id, protocol::KeyEvent{.page = key.page,
                                                                .usage = key.usage,
                                                                .action = protocol::KeyAction::Up});
    }
    if (!buttons) {
        return;
    }
    for (const std::uint8_t button : std::views::reverse(held.buttons())) {
        window.held.button(button, protocol::ButtonAction::Up);
        observer_.on_window_input(
            window_id, protocol::ButtonEvent{.button = button,
                                             .action = protocol::ButtonAction::Up,
                                             .click_count = 1,
                                             .x = static_cast<std::int32_t>(window.position.x),
                                             .y = static_cast<std::int32_t>(window.position.y)});
    }
}

void SharedWindows::end_presence(std::uint32_t window_id, Shared& window) {
    release_held(window_id, window, true);
    window.paused.reset();
    if (window.hovered || window.keyboard) {
        window.hovered = false;
        window.keyboard = false;
        window.caps_lock.reset();
        observer_.on_window_presence(window_id, false, false);
    }
}

void SharedWindows::receive_presence(const DeviceId& device,
                                     const protocol::WindowPresence& presence) {
    Shared* window = shared_with(device, presence.window_id);
    if (window == nullptr) {
        return;
    }
    window->presence = presence;
    window->paused.reset();
    if (!presence.hovered && !presence.keyboard) {
        end_presence(presence.window_id, *window);
        return;
    }
    if (!presence.keyboard) {
        release_held(presence.window_id, *window, false);
        window->caps_lock.reset();
    }
    const bool gained_keyboard = presence.keyboard && !window->keyboard;
    if (presence.hovered != window->hovered || presence.keyboard != window->keyboard) {
        window->hovered = presence.hovered;
        window->keyboard = presence.keyboard;
        observer_.on_window_presence(presence.window_id, presence.hovered, presence.keyboard);
    }
    if (!presence.keyboard) {
        return;
    }
    const bool caps_lock = (presence.locks & protocol::kCapsLock) != 0;
    if (window->caps_lock != caps_lock) {
        window->caps_lock = caps_lock;
        observer_.on_window_input(presence.window_id, SetCapsLock{.on = caps_lock});
    }
    if (gained_keyboard) {
        for (const HeldKey& key : control::modifier_keys(presence.modifiers)) {
            receive_key(device, {.window_id = presence.window_id,
                                 .page = key.page,
                                 .usage = key.usage,
                                 .action = protocol::KeyAction::Down});
        }
    }
}

void SharedWindows::receive_key(const DeviceId& device, const protocol::WindowKey& key) {
    Shared* window = shared_with(device, key.window_id);
    const bool is_caps_lock =
        key.page == protocol::kKeyboardPage && key.usage == control::kCapsLockUsage;
    if (window == nullptr || !window->keyboard || is_caps_lock) {
        return; // Caps Lock is a state, which presence carries
    }
    if (window->held.key({.page = key.page, .usage = key.usage}, key.action)) {
        observer_.on_window_input(
            key.window_id,
            protocol::KeyEvent{.page = key.page, .usage = key.usage, .action = key.action});
    }
}

void SharedWindows::receive_button(const DeviceId& device, const protocol::WindowButton& button) {
    Shared* window = shared_with(device, button.window_id);
    if (window == nullptr || (!window->hovered && window->held.buttons().empty())) {
        return;
    }
    window->position = {.x = button.x, .y = button.y};
    if (window->held.button(button.button, button.action)) {
        observer_.on_window_input(button.window_id,
                                  protocol::ButtonEvent{.button = button.button,
                                                        .action = button.action,
                                                        .click_count = button.click_count,
                                                        .x = button.x,
                                                        .y = button.y});
    }
}

void SharedWindows::receive_scroll(const DeviceId& device, const protocol::WindowScroll& scroll) {
    Shared* window = shared_with(device, scroll.window_id);
    if (window == nullptr || !window->hovered) {
        return;
    }
    window->position = {.x = scroll.x, .y = scroll.y};
    observer_.on_window_input(scroll.window_id, protocol::ScrollEvent{.unit = scroll.unit,
                                                                      .phase = scroll.phase,
                                                                      .momentum = scroll.momentum,
                                                                      .dx = scroll.dx,
                                                                      .dy = scroll.dy,
                                                                      .x = scroll.x,
                                                                      .y = scroll.y});
}

void SharedWindows::on_window_motion(const DeviceId& device, const protocol::WindowMotion& motion) {
    Shared* window = shared_with(device, motion.window_id);
    if (window == nullptr || (!window->hovered && window->held.buttons().empty())) {
        return; // it was sent before the cursor left, and arrived after
    }
    window->position = {.x = motion.x, .y = motion.y};
    observer_.on_window_input(motion.window_id, MoveCursor{.position = window->position});
}

// --- Viewer --------------------------------------------------------------------------------------

void SharedWindows::set_window_sources(std::set<DeviceId> devices) {
    window_sources_ = std::move(devices);
    std::vector<ShownWindowId> refused;
    for (const auto& [id, window] : shown_) {
        if (!window_sources_.contains(id.owner)) {
            refused.push_back(id);
        }
    }
    for (const ShownWindowId& id : refused) {
        static_cast<void>(return_window(id, WindowReturnReason::NotPermitted));
        observer_.on_window_closed(id, std::nullopt);
    }
}

bool SharedWindows::swaps_modifiers(const DeviceId& device) const {
    const auto peer = peers_.find(device);
    return mapping_ == control::ModifierMapping::Shortcuts && peer != peers_.end() &&
           peer->second.platform != platform_;
}

Status<Error> SharedWindows::set_presence(const ShownWindowId& id,
                                          protocol::WindowPresence presence) {
    const auto window = shown_.find(id);
    if (window == shown_.end()) {
        return Status<Error>::failure(Error::NotFound);
    }
    presence.window_id = id.window_id;
    if (!presence.keyboard) {
        presence.modifiers = 0;
    } else if (swaps_modifiers(id.owner)) {
        presence.modifiers = control::swap_control_and_command(presence.modifiers);
    }
    if (const auto encoded = protocol::encode_control(presence); !encoded) {
        return Status<Error>::failure(encoded.error());
    }
    send_message(id.owner, presence);
    return Status<Error>::ok();
}

Status<Error> SharedWindows::input(const ShownWindowId& id, const control::Injection& input,
                                   TimePoint captured) {
    if (!shown_.contains(id)) {
        return Status<Error>::failure(Error::NotFound);
    }
    std::optional<protocol::ControlMessage> message;
    std::visit(Overloaded{
                   [&](const MoveCursor& m) {
                       const protocol::WindowMotion motion{
                           .window_id = id.window_id,
                           .x = static_cast<std::int32_t>(m.position.x),
                           .y = static_cast<std::int32_t>(m.position.y),
                           .capture_time_us = static_cast<std::uint64_t>(
                               std::chrono::duration_cast<Microseconds>(captured.time_since_epoch())
                                   .count())};
                       mesh_->defer([owner = id.owner, motion](mesh::Mesh& mesh, TimePoint now) {
                           static_cast<void>(mesh.send_window_motion(owner, motion, now));
                       });
                   },
                   [&](const protocol::KeyEvent& m) {
                       const HeldKey pressed{.page = m.page, .usage = m.usage};
                       const HeldKey key = swaps_modifiers(id.owner)
                                               ? control::swap_control_and_command(pressed)
                                               : pressed;
                       message = protocol::WindowKey{.window_id = id.window_id,
                                                     .page = key.page,
                                                     .usage = key.usage,
                                                     .action = m.action};
                   },
                   [&](const protocol::ButtonEvent& m) {
                       message = protocol::WindowButton{.window_id = id.window_id,
                                                        .button = m.button,
                                                        .action = m.action,
                                                        .click_count = m.click_count,
                                                        .x = m.x,
                                                        .y = m.y};
                   },
                   [&](const protocol::ScrollEvent& m) {
                       message = protocol::WindowScroll{.window_id = id.window_id,
                                                        .unit = m.unit,
                                                        .phase = m.phase,
                                                        .momentum = m.momentum,
                                                        .dx = m.dx,
                                                        .dy = m.dy,
                                                        .x = m.x,
                                                        .y = m.y};
                   },
                   [](const SetCapsLock& /*presence carries it*/) {},
               },
               input);
    if (message) {
        if (const auto encoded = protocol::encode_control(*message); !encoded) {
            return Status<Error>::failure(encoded.error());
        }
        send_message(id.owner, std::move(*message));
    }
    return Status<Error>::ok();
}

Status<Error> SharedWindows::resize(const ShownWindowId& id, std::uint16_t width,
                                    std::uint16_t height) {
    if (!shown_.contains(id)) {
        return Status<Error>::failure(Error::NotFound);
    }
    const protocol::WindowResize message{
        .window_id = id.window_id, .width = width, .height = height};
    if (const auto encoded = protocol::encode_control(message); !encoded) {
        return Status<Error>::failure(encoded.error());
    }
    send_message(id.owner, message);
    return Status<Error>::ok();
}

Status<Error> SharedWindows::return_window(const ShownWindowId& id, WindowReturnReason reason,
                                           std::uint16_t grab) {
    if (!shown_.contains(id)) {
        return Status<Error>::failure(Error::NotFound);
    }
    const protocol::WindowReturn message{.window_id = id.window_id, .reason = reason, .grab = grab};
    if (const auto encoded = protocol::encode_control(message); !encoded) {
        return Status<Error>::failure(encoded.error());
    }
    shown_.erase(id);
    send_message(id.owner, message);
    return Status<Error>::ok();
}

Status<Error> SharedWindows::request_keyframe(const ShownWindowId& id) {
    const auto window = shown_.find(id);
    if (window == shown_.end()) {
        return Status<Error>::failure(Error::NotFound);
    }
    window->second->restart(); // the timer sends the request
    return Status<Error>::ok();
}

void SharedWindows::receive_open(const DeviceId& device, const protocol::WindowOpen& open) {
    const ShownWindowId id{.owner = device, .window_id = open.window_id};
    if (shown_.contains(id)) {
        return; // an owner never opens an ID twice
    }
    const auto refuse = [&](WindowReturnReason reason) {
        send_message(device, protocol::WindowReturn{
                                 .window_id = open.window_id, .reason = reason, .grab = 0});
    };
    if (!window_sources_.contains(device)) {
        refuse(WindowReturnReason::NotPermitted);
        return;
    }
    if (shown_.size() >= tunables_.max_shown) {
        refuse(WindowReturnReason::Busy);
        return;
    }
    const auto window = shown_.emplace(id, std::make_unique<Shown>(*this, id)).first;
    if (const auto peer = peers_.find(device); peer != peers_.end()) {
        window->second->set_rtt(peer->second.rtt);
    }
    observer_.on_window_opened(id, open.look, open.app_name, open.grab);
}

void SharedWindows::receive_update(const DeviceId& device, const protocol::WindowUpdate& update) {
    const ShownWindowId id{.owner = device, .window_id = update.window_id};
    if (shown_.contains(id)) {
        observer_.on_window_updated(id, update.look);
    }
}

void SharedWindows::receive_cursor(const DeviceId& device, const protocol::WindowCursor& cursor) {
    const ShownWindowId id{.owner = device, .window_id = cursor.window_id};
    if (shown_.contains(id)) {
        observer_.on_window_cursor(id, cursor.kind);
    }
}

void SharedWindows::receive_icon(const DeviceId& device, const protocol::WindowIcon& icon) {
    const ShownWindowId id{.owner = device, .window_id = icon.window_id};
    if (shown_.contains(id)) {
        observer_.on_window_icon(id, icon.png);
    }
}

void SharedWindows::receive_close(const DeviceId& device, const protocol::WindowClose& close) {
    const ShownWindowId id{.owner = device, .window_id = close.window_id};
    if (shown_.erase(id) != 0) {
        observer_.on_window_closed(id, close.reason);
    }
}

void SharedWindows::end_shown(const DeviceId& device) {
    std::vector<ShownWindowId> ended;
    for (const auto& [id, window] : shown_) {
        if (id.owner == device) {
            ended.push_back(id);
        }
    }
    for (const ShownWindowId& id : ended) {
        shown_.erase(id);
        observer_.on_window_closed(id, std::nullopt);
    }
}

// --- mesh::TimedLayer ----------------------------------------------------------------------------

TimePoint SharedWindows::next_wakeup() const {
    TimePoint next = TimePoint::max();
    if (!paced_.empty()) {
        next = std::max(paced_.front().start, last_timer_ + tunables_.pacing_interval);
    }
    for (const auto& [window_id, window] : shared_) {
        if (window.last_frame_id && window.tail_repeats < tunables_.tail_repeat_delays.size()) {
            next = std::min(next, window.last_frame_at +
                                      tunables_.tail_repeat_delays.at(window.tail_repeats));
        }
    }
    for (const auto& [id, window] : shown_) {
        next = std::min(next, window->next_wakeup(last_timer_));
    }
    return next;
}

void SharedWindows::on_timer(TimePoint now) {
    last_timer_ = now;
    if (!shared_.empty() || !paced_.empty()) {
        defer_sending();
    }
    for (const auto& [id, window] : shown_) {
        window->tick(now);
    }
}

// --- mesh::MeshObserver: window messages and video stay here, the rest goes on -------------------

bool SharedWindows::handle(const DeviceId& device, const protocol::ControlMessage& message) {
    return std::visit(Overloaded{
                          [&](const protocol::WindowOpen& m) {
                              receive_open(device, m);
                              return true;
                          },
                          [&](const protocol::WindowUpdate& m) {
                              receive_update(device, m);
                              return true;
                          },
                          [&](const protocol::WindowClose& m) {
                              receive_close(device, m);
                              return true;
                          },
                          [&](const protocol::WindowReturn& m) {
                              receive_return(device, m);
                              return true;
                          },
                          [&](const protocol::KeyframeRequest& m) {
                              receive_keyframe_request(device, m.window_id);
                              return true;
                          },
                          [&](const protocol::VideoNack& m) {
                              receive_nack(device, m);
                              return true;
                          },
                          [&](const protocol::WindowPresence& m) {
                              receive_presence(device, m);
                              return true;
                          },
                          [&](const protocol::WindowKey& m) {
                              receive_key(device, m);
                              return true;
                          },
                          [&](const protocol::WindowButton& m) {
                              receive_button(device, m);
                              return true;
                          },
                          [&](const protocol::WindowScroll& m) {
                              receive_scroll(device, m);
                              return true;
                          },
                          [&](const protocol::WindowResize& m) {
                              if (Shared* window = shared_with(device, m.window_id)) {
                                  window->owes_look = true;
                                  observer_.on_window_resize(m.window_id, m.width, m.height);
                              }
                              return true;
                          },
                          [&](const protocol::WindowCursor& m) {
                              receive_cursor(device, m);
                              return true;
                          },
                          [&](const protocol::WindowIcon& m) {
                              receive_icon(device, m);
                              return true;
                          },
                          [](const auto& /*other*/) { return false; },
                      },
                      message);
}

void SharedWindows::on_message(const DeviceId& device, const protocol::ControlMessage& message) {
    if (!handle(device, message)) {
        next_.on_message(device, message);
    }
}

void SharedWindows::on_video(const DeviceId& device, const protocol::VideoFragment& fragment) {
    // A fragment can arrive before its WindowOpen or after its WindowClose; the keyframe the new
    // window asks for makes up for the first.
    const auto window = shown_.find({.owner = device, .window_id = fragment.window_id});
    if (window != shown_.end()) {
        window->second->add(fragment, mesh_->now());
    }
}

void SharedWindows::on_peer_connected(const DeviceId& device, const crypto::Key& peer_key,
                                      const protocol::Hello& hello,
                                      const protocol::Capabilities& capabilities) {
    peers_[device] = {.minor = hello.protocol_minor,
                      .platform = hello.platform,
                      .shows_windows = (capabilities.features & protocol::kFeatureWindows) != 0};
    next_.on_peer_connected(device, peer_key, hello, capabilities);
}

void SharedWindows::on_peer_disconnected(const DeviceId& device, std::optional<Error> reason,
                                         std::optional<protocol::ByeReason> bye) {
    peers_.erase(device);
    end_shared(device, std::nullopt);
    end_shown(device);
    next_.on_peer_disconnected(device, reason, bye);
}

void SharedWindows::on_peer_capabilities(const DeviceId& device,
                                         const protocol::Capabilities& capabilities) {
    if (const auto peer = peers_.find(device); peer != peers_.end()) {
        peer->second.shows_windows = (capabilities.features & protocol::kFeatureWindows) != 0;
        if (!peer->second.shows_windows) {
            end_shared(device, WindowReturnReason::NotPermitted);
        }
    }
    next_.on_peer_capabilities(device, capabilities);
}

void SharedWindows::on_stats(const DeviceId& device, const mesh::SessionStats& stats) {
    if (const auto peer = peers_.find(device); peer != peers_.end()) {
        peer->second.rtt = Microseconds{stats.rtt_us};
        for (const auto& [id, window] : shown_) {
            if (id.owner == device) {
                window->set_rtt(peer->second.rtt);
            }
        }
    }
    next_.on_stats(device, stats);
}

mesh::TrustVerdict SharedWindows::on_trust_query(const crypto::Key& peer_key,
                                                 const protocol::Hello& hello) {
    return next_.on_trust_query(peer_key, hello);
}

void SharedWindows::on_pairing_code(mesh::ConnectionId connection, std::uint32_t code,
                                    const crypto::Key& peer_key, const protocol::Hello& hello) {
    next_.on_pairing_code(connection, code, peer_key, hello);
}

void SharedWindows::on_paired(const crypto::Key& peer_key, const protocol::Hello& hello) {
    next_.on_paired(peer_key, hello);
}

void SharedWindows::on_pairing_failed(mesh::ConnectionId connection, Error reason) {
    next_.on_pairing_failed(connection, reason);
}

void SharedWindows::on_peer_responsive(const DeviceId& device, bool responsive) {
    for (auto& [window_id, window] : shared_) {
        if (window.device != device) {
            continue;
        }
        if (!responsive) {
            // Nothing may stay pressed while nobody can release it.
            end_presence(window_id, window);
            window.paused = std::exchange(window.presence, std::nullopt);
        } else if (window.paused) {
            protocol::WindowPresence presence = *window.paused;
            presence.modifiers = 0; // whether they are still held is not known
            receive_presence(device, presence);
        }
    }
    next_.on_peer_responsive(device, responsive);
}

void SharedWindows::on_motion(const DeviceId& device, const protocol::PointerMotion& motion) {
    next_.on_motion(device, motion);
}

void SharedWindows::on_transfer_opened(const DeviceId& device, std::uint32_t stream_id) {
    next_.on_transfer_opened(device, stream_id);
}

void SharedWindows::on_transfer_message(const DeviceId& device, std::uint32_t stream_id,
                                        const protocol::TransferMessage& message) {
    next_.on_transfer_message(device, stream_id, message);
}

void SharedWindows::on_transfer_writable(const DeviceId& device, std::uint32_t stream_id) {
    next_.on_transfer_writable(device, stream_id);
}

void SharedWindows::on_transfer_closed(const DeviceId& device, std::uint32_t stream_id,
                                       std::optional<Error> reason) {
    next_.on_transfer_closed(device, stream_id, reason);
}

void SharedWindows::on_log(mesh::LogLevel level, std::string_view message) {
    next_.on_log(level, message);
}

} // namespace osdrop::window
