#include "clipboard/win_clipboard.hpp"
#include "discovery/dns_sd_discovery.hpp"
#include "drag/drag_bridge.hpp"
#include "drag/loopback.hpp"
#include "input/input_bridge.hpp"
#include "screens/monitors.hpp"
#include "sharing/sharing_host.hpp"
#include "shown/window_host.hpp"
#include "store/dpapi_store.hpp"

#include <osdrop/engine.h>
#include <osdrop/win/chords.hpp>
#include <osdrop/win/group_engine.hpp>
#include <osdrop/win/screens.hpp>

#include <windows.h>

#include <bcrypt.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

namespace win = osdrop::win;
using osdrop::engine::drag::DragBridge;

/// osdrop_random_source.fill backed by the system's preferred CSPRNG.
osdrop_result system_random(void* /*context*/, std::uint8_t* buffer, std::size_t length) {
    if (buffer == nullptr || length > ULONG_MAX) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return BCryptGenRandom(nullptr, buffer, static_cast<ULONG>(length),
                           BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0
               ? OSDROP_OK
               : OSDROP_ERROR_RANDOM_UNAVAILABLE;
}

/// This PC's name as other computers show it.
std::string computer_name() {
    std::array<wchar_t, MAX_COMPUTERNAME_LENGTH + 64> name{};
    auto length = static_cast<DWORD>(name.size());
    if (GetComputerNameExW(ComputerNamePhysicalDnsHostname, name.data(), &length) == FALSE) {
        return win::device_name({});
    }
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, name.data(), static_cast<int>(length),
                                          nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<std::size_t>(std::max(bytes, 0)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name.data(), static_cast<int>(length), utf8.data(), bytes,
                        nullptr, nullptr);
    return win::device_name(utf8);
}

/// The name the user chose, cleaned as core takes it; this PC's own name when there is none.
std::string chosen_name(const char* name) {
    if (name == nullptr || *name == '\0') {
        return computer_name();
    }
    return win::device_name(name);
}

void copy_name(std::string_view name, std::span<char, OSDROP_TXT_VALUE_SIZE> out) {
    std::size_t length = std::min(name.size(), out.size() - 1);
    while (length < name.size() && length > 0 &&
           (static_cast<unsigned char>(name[length]) & 0xC0U) == 0x80U) {
        --length; // not within a character
    }
    std::copy_n(name.begin(), length, out.begin());
    out[length] = '\0';
}

/// A count in the event's 32-bit code.
std::uint32_t clamped_count(std::uint64_t count) {
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(count, std::numeric_limits<std::uint32_t>::max()));
}

/// The user's Downloads folder, where files phones send arrive; empty when Windows has none.
std::filesystem::path downloads_folder() {
    PWSTR path = nullptr;
    std::filesystem::path folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, &path))) {
        folder = path;
    }
    CoTaskMemFree(path);
    return folder;
}

osdrop_engine_event blank_event(osdrop_engine_event_kind kind) {
    return {.kind = kind,
            .reason = OSDROP_OK,
            .level = OSDROP_LOG_INFO,
            .code = 0,
            .connection = 0,
            .device_id = {},
            .responsive = 0,
            .name = {},
            .stats = {},
            .message = nullptr,
            .bytes_done = 0,
            .bytes_total = 0};
}

/// Turns engine events into the shell's C callback.
class CallbackEvents final : public win::EngineEvents {
public:
    CallbackEvents(osdrop_engine_callback callback, void* context)
        : callback_(callback), context_(context) {}

    void group_changed() override { send(blank_event(OSDROP_ENGINE_GROUP_CHANGED)); }
    void nearby_changed() override { send(blank_event(OSDROP_ENGINE_NEARBY_CHANGED)); }
    void left_group(osdrop_result reason) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_LEFT_GROUP);
        event.reason = reason;
        send(event);
    }
    void pairing_code(std::uint64_t connection, std::uint32_t code,
                      const osdrop_peer& peer) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_PAIRING_CODE);
        event.connection = connection;
        event.code = code;
        std::ranges::copy(peer.device_id, std::begin(event.device_id));
        copy_name(std::data(peer.name), event.name);
        send(event);
    }
    void pairing_failed(std::uint64_t connection, osdrop_result reason) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_PAIRING_FAILED);
        event.connection = connection;
        event.reason = reason;
        send(event);
    }
    void peer_connected(const osdrop_peer& peer, std::uint32_t features) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_PEER_CONNECTED);
        std::ranges::copy(peer.device_id, std::begin(event.device_id));
        copy_name(std::data(peer.name), event.name);
        {
            const std::scoped_lock lock(input_mutex_);
            connected_.insert_or_assign(event_id(event), features);
            watch();
        }
        send(event);
    }
    void peer_disconnected(const win::DeviceIdBytes& device, osdrop_result reason) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_PEER_DISCONNECTED);
        std::ranges::copy(device, std::begin(event.device_id));
        event.reason = reason;
        {
            const std::scoped_lock lock(input_mutex_);
            connected_.erase(device);
            watch();
        }
        send(event);
    }
    void peer_responsive(const win::DeviceIdBytes& device, bool responsive) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_PEER_RESPONSIVE);
        std::ranges::copy(device, std::begin(event.device_id));
        event.responsive = responsive ? 1 : 0;
        send(event);
    }
    void stats(const win::DeviceIdBytes& device, const osdrop_session_stats& stats) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_STATS);
        std::ranges::copy(device, std::begin(event.device_id));
        event.stats = stats;
        send(event);
    }
    void log(osdrop_log_level level, const char* message) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_LOG);
        event.level = level;
        event.message = message;
        send(event);
    }
    void clipboard_notice(win::ClipboardNotice notice, const win::DeviceIdBytes& device,
                          const std::string& name, std::uint64_t links_left_out) override {
        osdrop_engine_event event = blank_event(kind_of(notice));
        std::ranges::copy(device, std::begin(event.device_id));
        copy_name(name, event.name);
        event.code = clamped_count(links_left_out);
        send(event);
    }
    void layout_changed() override { send(blank_event(OSDROP_ENGINE_LAYOUT_CHANGED)); }
    void controlled(const std::optional<win::DeviceIdBytes>& controller) override {
        if (osdrop::engine::InputBridge* bridge = input_.load()) {
            bridge->controlled(controller.has_value());
        }
        change_input([&](osdrop_engine_input_state& state) {
            state.controlled = controller ? 1 : 0;
            std::ranges::copy(controller.value_or(win::DeviceIdBytes{}),
                              std::begin(state.controller_id));
        });
    }
    void inject(const osdrop_input& input) override {
        if (osdrop::engine::InputBridge* bridge = input_.load()) {
            bridge->inject(input);
        }
    }
    void capture_began(const win::DeviceIdBytes& device,
                       const std::vector<osdrop_input>& release_here) override {
        if (osdrop::engine::InputBridge* bridge = input_.load()) {
            bridge->capture_began(release_here);
        }
        change_input([&](osdrop_engine_input_state& state) {
            state.capturing = 1;
            std::ranges::copy(device, std::begin(state.target_id));
            clear_notice(state);
        });
    }
    void capture_ended(const win::CaptureEnd& end) override {
        if (osdrop::engine::InputBridge* bridge = input_.load()) {
            bridge->capture_ended(end);
        }
        if (DragBridge* drag = drag_.load()) {
            drag->capture_ended();
        }
        change_input([&](osdrop_engine_input_state& state) {
            state.capturing = 0;
            std::ranges::fill(state.target_id, std::uint8_t{0});
            if (end.reason == kRefused || end.reason == kPeerLost) {
                state.notice_reason = end.reason;
                state.notice_refused = end.refused;
                std::ranges::copy(end.device, std::begin(state.notice_device_id));
            } else {
                clear_notice(state);
            }
        });
    }
    void drag_arrived(const win::DragArrival& arrival) override {
        if (DragBridge* drag = drag_.load()) {
            drag->arrived(arrival);
        }
    }
    void drag_withdrawn(std::uint32_t drag_id) override {
        if (DragBridge* drag = drag_.load()) {
            drag->withdrawn(drag_id);
        }
    }
    void drag_ended(std::uint32_t drag_id, osdrop_drag_outcome outcome) override {
        if (DragBridge* drag = drag_.load()) {
            drag->ended(drag_id, outcome);
        }
    }
    void drag_wanted() override {
        if (DragBridge* drag = drag_.load()) {
            drag->wanted();
        }
    }
    void transfer_progress(std::uint64_t transfer_id, std::uint64_t done,
                           std::uint64_t total) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_TRANSFER_PROGRESS);
        event.connection = transfer_id;
        event.bytes_done = done;
        event.bytes_total = total;
        send(event);
    }
    void transfer_finished(std::uint64_t transfer_id, osdrop_result result,
                           std::uint64_t links_left_out,
                           std::span<const std::filesystem::path> items) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_TRANSFER_FINISHED);
        event.connection = transfer_id;
        event.reason = result;
        event.code = clamped_count(links_left_out);
        std::string first;
        if (result == OSDROP_OK && !items.empty()) {
            const std::u8string text = items.front().u8string();
            first.assign(text.begin(), text.end());
            event.message = first.c_str();
        }
        send(event);
    }
    /// From the drag bridge's thread: a drag reached a phone's corner, or left it.
    void corner(osdrop_engine_event_kind kind, const win::DeviceIdBytes& phone) const {
        osdrop_engine_event event = blank_event(kind);
        std::ranges::copy(phone, std::begin(event.device_id));
        send(event);
    }
    /// From the drag bridge's thread: a drop in a phone's corner.
    void corner_dropped(const win::DeviceIdBytes& phone, std::uint64_t send_id,
                        osdrop_result result) const {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_CORNER_DROPPED);
        std::ranges::copy(phone, std::begin(event.device_id));
        event.connection = send_id;
        event.reason = result;
        send(event);
    }
    void send_progress(const win::SendUpdate& update) override {
        osdrop_engine_event event =
            blank_event(update.sent ? OSDROP_ENGINE_SENT_PROGRESS : OSDROP_ENGINE_SEND_PROGRESS);
        event.connection = (std::uint64_t{update.drag_id} << 32U) | update.index;
        std::ranges::copy(update.device, std::begin(event.device_id));
        copy_name(update.name, event.name);
        event.bytes_done = update.sent_bytes;
        event.bytes_total = update.total;
        event.code = update.state;
        send(event);
    }
    void sent_receiving(std::uint64_t transfer_id, const win::DeviceIdBytes& source,
                        const std::string& name, std::uint64_t size) override {
        receiving(transfer_id, source, name, size);
    }
    void send_finished(const win::DeviceIdBytes& device, std::uint64_t send_id,
                       osdrop_send_outcome outcome) override {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_SEND_FINISHED);
        event.connection = send_id;
        std::ranges::copy(device, std::begin(event.device_id));
        event.code = static_cast<std::uint32_t>(outcome);
        send(event);
    }
    /// From the drag bridge's thread: a transfer receiving an item of a drag started.
    void receiving(std::uint64_t transfer_id, const win::DeviceIdBytes& source,
                   const std::string& name, std::uint64_t size) {
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_TRANSFER_RECEIVING);
        event.connection = transfer_id;
        std::ranges::copy(source, std::begin(event.device_id));
        copy_name(name, event.name);
        event.bytes_total = size;
        send(event);
    }
    /// From the input bridge's thread, before it parks the cursor for a capture.
    void parking(POINT park) {
        if (DragBridge* drag = drag_.load()) {
            drag->parking(park);
        }
    }
    /// From the window host's thread: the button that holds a window dragged across.
    void press_window(const osdrop_input& press) {
        if (osdrop::engine::InputBridge* bridge = input_.load()) {
            bridge->press_for_drag(press);
        }
    }
    void release_window() {
        if (osdrop::engine::InputBridge* bridge = input_.load()) {
            bridge->release_drag();
        }
    }
    /// From the input bridge's threads: a drag that came home could not be pressed here.
    void drag_unpressed() {
        if (DragBridge* drag = drag_.load()) {
            drag->unpressed();
        }
    }
    /// From the input bridge's threads.
    void input_reachable(bool reachable, std::uint8_t turned_away) {
        change_input([&](osdrop_engine_input_state& state) {
            state.reachable = reachable ? 1 : 0;
            state.turned_away = turned_away;
        });
    }
    void input_locked(bool locked) {
        change_input([&](osdrop_engine_input_state& state) { state.locked = locked ? 1 : 0; });
    }
    /// From the window sharing's thread.
    void windows_changed(const win::SharingState& state) {
        {
            const std::scoped_lock lock(state_mutex_);
            windows_ = state;
        }
        send(blank_event(OSDROP_ENGINE_WINDOWS_CHANGED));
    }
    /// Connected members that show this PC's windows.
    [[nodiscard]] std::vector<win::DeviceIdBytes> window_viewers() {
        const std::scoped_lock lock(input_mutex_);
        std::vector<win::DeviceIdBytes> viewers;
        for (const auto& [device, features] : connected_) {
            if ((features & OSDROP_FEATURE_WINDOWS) != 0) {
                viewers.push_back(device);
            }
        }
        return viewers;
    }
    [[nodiscard]] win::SharingState windows() const {
        const std::scoped_lock lock(state_mutex_);
        return windows_;
    }
    [[nodiscard]] osdrop_engine_input_state input_state() const {
        const std::scoped_lock lock(state_mutex_);
        return state_;
    }
    void dismiss_input_notice() {
        change_input([](osdrop_engine_input_state& state) { clear_notice(state); });
    }
    /// Where control events go once the bridge exists; it hears of the members connected so far.
    void set_input(osdrop::engine::InputBridge* bridge) {
        const std::scoped_lock lock(input_mutex_);
        input_ = bridge;
        watch();
    }
    /// Where drag events go once the drag bridge exists.
    void set_drag(DragBridge* bridge) {
        const std::scoped_lock lock(input_mutex_);
        drag_ = bridge;
        watch();
    }

    void clipboard_fetch(const std::optional<win::ClipboardFetch>& fetch) override {
        if (!fetch) {
            send(blank_event(OSDROP_ENGINE_CLIPBOARD_FETCH_ENDED));
            return;
        }
        osdrop_engine_event event = blank_event(OSDROP_ENGINE_CLIPBOARD_FETCHING);
        std::ranges::copy(fetch->device, std::begin(event.device_id));
        copy_name(fetch->name, event.name);
        event.bytes_done = fetch->bytes_done;
        event.bytes_total = fetch->bytes_total;
        send(event);
    }

private:
    /// capture_ended reasons the shell tells the user about: refused, and the other computer gone.
    static constexpr std::uint8_t kRefused = 4;
    static constexpr std::uint8_t kPeerLost = 6;

    void send(const osdrop_engine_event& event) const { callback_(context_, &event); }

    template <typename Change>
    void change_input(Change&& change) {
        {
            const std::scoped_lock lock(state_mutex_);
            std::forward<Change>(change)(state_);
        }
        send(blank_event(OSDROP_ENGINE_INPUT_CHANGED));
    }

    static void clear_notice(osdrop_engine_input_state& state) {
        state.notice_reason = 0;
        state.notice_refused = 0;
        std::ranges::fill(state.notice_device_id, std::uint8_t{0});
    }

    static win::DeviceIdBytes event_id(const osdrop_engine_event& event) {
        win::DeviceIdBytes id{};
        std::ranges::copy(event.device_id, id.begin());
        return id;
    }

    /// This PC's input is watched, and its edges take drags, while a member is connected; under
    /// input_mutex_.
    void watch() const {
        if (osdrop::engine::InputBridge* bridge = input_.load()) {
            bridge->set_watching(!connected_.empty());
        }
        if (DragBridge* drag = drag_.load()) {
            drag->set_active(!connected_.empty());
        }
    }

    static osdrop_engine_event_kind kind_of(win::ClipboardNotice notice) {
        switch (notice) {
        case win::ClipboardNotice::TooLarge:
            return OSDROP_ENGINE_CLIPBOARD_TOO_LARGE;
        case win::ClipboardNotice::Ready:
            return OSDROP_ENGINE_CLIPBOARD_READY;
        case win::ClipboardNotice::Unavailable:
            break;
        }
        return OSDROP_ENGINE_CLIPBOARD_UNAVAILABLE;
    }

    osdrop_engine_callback callback_;
    void* context_;
    std::atomic<osdrop::engine::InputBridge*> input_{nullptr};
    std::atomic<DragBridge*> drag_{nullptr};
    std::mutex input_mutex_;
    /// Members with a session, and what they announced (OSDROP_FEATURE_*); under input_mutex_.
    std::map<win::DeviceIdBytes, std::uint32_t> connected_;
    mutable std::mutex state_mutex_;
    osdrop_engine_input_state state_{}; ///< under state_mutex_
    win::SharingState windows_;         ///< under state_mutex_
};

win::input::Chord chord_of(const osdrop_engine_hotkey& hotkey) {
    return {.key = {.code = hotkey.scan_code, .extended = hotkey.extended == 1},
            .modifiers = hotkey.modifiers};
}

/// The chords, or nullopt when the pair is not one the hook can match.
std::optional<std::pair<win::input::Chord, win::input::Chord>>
chords_of(const osdrop_engine_hotkey& return_hotkey, const osdrop_engine_hotkey& lock_hotkey) {
    const win::input::Chord home = chord_of(return_hotkey);
    const win::input::Chord lock = chord_of(lock_hotkey);
    if (return_hotkey.extended > 1 || lock_hotkey.extended > 1 ||
        !win::input::valid_pair(home, lock)) {
        return std::nullopt;
    }
    return std::pair(home, lock);
}

/// This PC's cursor and injection, as a shared window borrows them.
class BridgeInput final : public win::BorrowableInput {
public:
    /// Before the window sharing's thread starts.
    void set(osdrop::engine::InputBridge& bridge) { bridge_ = &bridge; }

    win::Pixel cursor() override {
        POINT at{}; // the sharing's thread sees physical pixels
        GetCursorPos(&at);
        return {.x = at.x, .y = at.y};
    }
    bool take() override { return bridge_->borrow(); }
    void inject(const osdrop_input& input) override { bridge_->inject_borrowed(input); }
    void give_back(std::optional<win::Pixel> cursor) override { bridge_->give_back(cursor); }

private:
    osdrop::engine::InputBridge* bridge_ = nullptr;
};

win::DeviceIdBytes read_id(const std::uint8_t* bytes) {
    win::DeviceIdBytes id{};
    std::copy_n(bytes, id.size(), id.begin());
    return id;
}

} // namespace

/// The C handle: storage, DNS-SD, the clipboard, shared windows and the shell's callback outlive
/// the group engine that uses them, so they are declared first.
struct osdrop_engine {
    osdrop_engine(osdrop_engine_callback callback, void* context)
        : events(callback, context),
          windows([this](const char* message) { events.log(OSDROP_LOG_INFO, message); }),
          sharing(
              {.changed = [this](const win::SharingState& state) { events.windows_changed(state); },
               .log = [this](const char* message) { events.log(OSDROP_LOG_INFO, message); }}) {}
    ~osdrop_engine() {
        try {
            sharing.stop(); // its windows come back while core and the input bridge still run
            if (drag) {
                drag->stop(); // its thread calls the group engine and the input bridge
            }
            if (input) {
                input->stop(); // its thread calls the group engine: it stops before it goes
            }
            windows.stop();   // its threads call the group engine
            clipboard.stop(); // its thread runs the group's clipboard work: it stops first
        } catch (...) {
            std::terminate(); // only joining can throw: unrecoverable
        }
    }
    osdrop_engine(const osdrop_engine&) = delete;
    osdrop_engine& operator=(const osdrop_engine&) = delete;
    osdrop_engine(osdrop_engine&&) = delete;
    osdrop_engine& operator=(osdrop_engine&&) = delete;

    osdrop::engine::DpapiStore store;
    osdrop::engine::DnsSdDiscovery discovery;
    osdrop::engine::WinClipboard clipboard;
    CallbackEvents events;
    osdrop::engine::shown::WindowHost windows;
    BridgeInput shared_input;
    osdrop::engine::sharing::SharingHost sharing;
    std::unique_ptr<osdrop::engine::InputBridge> input;
    std::unique_ptr<osdrop::engine::drag::Loopback> loopback;
    std::unique_ptr<DragBridge> drag;
    std::unique_ptr<win::GroupEngine> group; // declared last: stopped first
    mutable std::mutex monitors_mutex;
    mutable std::vector<win::PhysicalMonitor> monitors; ///< as last read; under monitors_mutex

    /// Reads this PC's monitors and reports them, to core and to the input bridge.
    [[nodiscard]] osdrop_result report_screens() const {
        const auto found = osdrop::engine::physical_monitors();
        {
            const std::scoped_lock lock(monitors_mutex);
            monitors = found;
        }
        input->set_monitors(found);
        loopback->set_monitors(found);
        drag->set_monitors(found);
        const auto report = win::screen_report(found);
        if (!report) {
            return report.error();
        }
        return group->set_screens(report.value());
    }
};

extern "C" {

osdrop_version osdrop_engine_core_version() {
    return osdrop_core_version();
}

osdrop_result osdrop_engine_create(const osdrop_engine_config* config,
                                   osdrop_engine_callback callback, void* context,
                                   osdrop_engine** out_engine) {
    if (config == nullptr || callback == nullptr || out_engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    *out_engine = nullptr;
    auto engine =
        std::unique_ptr<osdrop_engine>(new (std::nothrow) osdrop_engine(callback, context));
    if (!engine) {
        return OSDROP_ERROR_INTERNAL;
    }
    win::ClipboardLimits limits;
    if (config->clipboard_files_limit != 0) {
        limits.files = config->clipboard_files_limit;
    }
    auto group = win::GroupEngine::create(
        {.device_name = chosen_name(config->device_name),
         .random = osdrop_random_source{.fill = system_random, .context = nullptr},
         .clipboard = &engine->clipboard,
         .shares_clipboard = config->shares_clipboard == 1,
         .clipboard_limits = limits,
         .windows = &engine->windows,
         .sharer = &engine->sharing,
         .downloads = downloads_folder()},
        engine->store, engine->discovery, engine->events);
    if (!group) {
        return group.error();
    }
    engine->group = std::move(group.value());
    CallbackEvents* events = &engine->events;
    engine->windows.start(
        *engine->group,
        {.press = [events](const osdrop_input& press) { events->press_window(press); },
         .release = [events] { events->release_window(); }});
    if (engine->group->set_input_settings(config->input) != OSDROP_OK) {
        engine->events.log(OSDROP_LOG_WARNING, "The stored input settings were refused");
    }
    engine->loopback = std::make_unique<osdrop::engine::drag::Loopback>(
        [events](const char* message) { events->log(OSDROP_LOG_INFO, message); });
    engine->input = std::make_unique<osdrop::engine::InputBridge>(
        *engine->group,
        osdrop::engine::InputBridge::Listener{
            .reachable =
                [events](bool reachable, std::uint8_t turned_away) {
                    events->input_reachable(reachable, turned_away);
                },
            .locked = [events](bool locked) { events->input_locked(locked); },
            .log = [events](const char* message) { events->log(OSDROP_LOG_INFO, message); },
            .parking = [events](POINT park) { events->parking(park); },
            .used_locally = [sharing = &engine->sharing] { sharing->used_locally(); },
            .drag_unpressed = [events] { events->drag_unpressed(); }});
    engine->input->set_respects_clip(config->respects_cursor_clip == 1);
    if (const auto chords = chords_of(config->return_hotkey, config->lock_hotkey)) {
        engine->input->set_chords(chords->first, chords->second);
    } else {
        engine->events.log(OSDROP_LOG_WARNING,
                           "The stored chords were refused; the defaults apply");
    }
    engine->events.set_input(engine->input.get());
    engine->shared_input.set(*engine->input);
    engine->sharing.start(*engine->group, engine->shared_input);
    std::error_code no_temp;
    engine->drag = std::make_unique<DragBridge>(
        *engine->group, *engine->input,
        std::filesystem::temp_directory_path(no_temp) / L"Osdrop" / L"arriving",
        DragBridge::Listener{
            .log = [events](const char* message) { events->log(OSDROP_LOG_INFO, message); },
            .receiving =
                [events](std::uint64_t transfer_id, const win::DeviceIdBytes& source,
                         const std::string& name, std::uint64_t size) {
                    events->receiving(transfer_id, source, name, size);
                },
            .corner_entered =
                [events](const win::DeviceIdBytes& phone) {
                    events->corner(OSDROP_ENGINE_CORNER_ENTERED, phone);
                },
            .corner_left =
                [events](const win::DeviceIdBytes& phone) {
                    events->corner(OSDROP_ENGINE_CORNER_LEFT, phone);
                },
            .corner_dropped =
                [events](const win::DeviceIdBytes& phone, std::uint64_t send_id,
                         osdrop_result result) {
                    events->corner_dropped(phone, send_id, result);
                }});
    engine->events.set_drag(engine->drag.get());
    engine->clipboard.listen(
        [sync = engine->group->clipboard()](win::ClipData data) { sync->copied(std::move(data)); });
    if (engine->report_screens() != OSDROP_OK) {
        engine->events.log(OSDROP_LOG_WARNING, "Reporting the monitors failed");
    }
    *out_engine = engine.release();
    return OSDROP_OK;
}

void osdrop_engine_destroy(osdrop_engine* engine) {
    delete engine; // NOLINT(cppcoreguidelines-owning-memory): the C API owns the handle
}

osdrop_result osdrop_engine_get_info(osdrop_engine* engine, osdrop_engine_info* out_info) {
    if (engine == nullptr || out_info == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    const win::EngineInfo info = engine->group->info();
    *out_info = osdrop_engine_info{.device_id = {},
                                   .group_id = {},
                                   .has_group = static_cast<std::uint8_t>(info.has_group),
                                   .listen_port = info.listen_port};
    std::ranges::copy(info.device_id, std::begin(out_info->device_id));
    std::ranges::copy(info.group_id, std::begin(out_info->group_id));
    return OSDROP_OK;
}

osdrop_result osdrop_engine_members(osdrop_engine* engine, osdrop_member* out, size_t capacity,
                                    size_t* out_count) {
    if (engine == nullptr || (out == nullptr && capacity != 0) || out_count == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    const auto members = engine->group->members();
    if (!members) {
        return members.error();
    }
    *out_count = members.value().size();
    if (members.value().size() > capacity) {
        return OSDROP_ERROR_BUFFER_TOO_SMALL;
    }
    std::ranges::copy(members.value(), out);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_nearby(osdrop_engine* engine, osdrop_nearby_computer* out,
                                   size_t capacity, size_t* out_count) {
    if (engine == nullptr || (out == nullptr && capacity != 0) || out_count == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    const auto nearby = engine->group->nearby();
    *out_count = nearby.size();
    if (nearby.size() > capacity) {
        return OSDROP_ERROR_BUFFER_TOO_SMALL;
    }
    const std::span<osdrop_nearby_computer> output(out, capacity);
    for (std::size_t i = 0; i < nearby.size(); ++i) {
        osdrop_nearby_computer& entry = output[i];
        entry = osdrop_nearby_computer{
            .device_id = {},
            .platform = nearby[i].platform,
            .in_another_group = static_cast<std::uint8_t>(nearby[i].in_another_group),
            .needs_update = static_cast<std::uint8_t>(nearby[i].needs_update),
            .name = {}};
        std::ranges::copy(nearby[i].device_id, std::begin(entry.device_id));
        copy_name(nearby[i].name, entry.name);
    }
    return OSDROP_OK;
}

osdrop_result osdrop_engine_pair(osdrop_engine* engine, const uint8_t* device_id,
                                 uint64_t* out_connection) {
    if (engine == nullptr || device_id == nullptr || out_connection == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    const auto connection = engine->group->pair(read_id(device_id));
    if (!connection) {
        return connection.error();
    }
    *out_connection = connection.value();
    return OSDROP_OK;
}

osdrop_result osdrop_engine_confirm_pairing(osdrop_engine* engine, uint64_t connection,
                                            uint8_t accepted) {
    if (engine == nullptr || accepted > 1) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->group->confirm_pairing(connection, accepted == 1);
}

osdrop_result osdrop_engine_revoke(osdrop_engine* engine, const uint8_t* device_id) {
    if (engine == nullptr || device_id == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->group->revoke(read_id(device_id));
}

osdrop_result osdrop_engine_block(osdrop_engine* engine, const uint8_t* device_id) {
    if (engine == nullptr || device_id == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->group->block(read_id(device_id));
}

osdrop_result osdrop_engine_unblock(osdrop_engine* engine, const uint8_t* device_id) {
    if (engine == nullptr || device_id == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->group->unblock(read_id(device_id));
}

osdrop_result osdrop_engine_blocked(osdrop_engine* engine, osdrop_blocked_device* out,
                                    size_t capacity, size_t* out_count) {
    if (engine == nullptr || (out == nullptr && capacity != 0) || out_count == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    const auto blocked = engine->group->blocked();
    if (!blocked) {
        return blocked.error();
    }
    *out_count = blocked.value().size();
    if (blocked.value().size() > capacity) {
        return OSDROP_ERROR_BUFFER_TOO_SMALL;
    }
    std::ranges::copy(blocked.value(), out);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_leave_group(osdrop_engine* engine) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->group->leave_group();
}

osdrop_result osdrop_engine_screens_changed(osdrop_engine* engine) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->sharing.screens_changed();
    return engine->report_screens();
}

osdrop_result osdrop_engine_screens(osdrop_engine* engine, osdrop_engine_screen* out,
                                    size_t capacity, size_t* out_count) {
    if (engine == nullptr || (out == nullptr && capacity != 0) || out_count == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    std::vector<win::PhysicalMonitor> monitors;
    {
        const std::scoped_lock lock(engine->monitors_mutex);
        monitors = engine->monitors;
    }
    *out_count = monitors.size();
    if (monitors.size() > capacity) {
        return OSDROP_ERROR_BUFFER_TOO_SMALL;
    }
    for (std::size_t i = 0; i < monitors.size(); ++i) {
        const win::PhysicalMonitor& monitor = monitors[i];
        osdrop_engine_screen& screen = std::span(out, capacity)[i];
        screen = osdrop_engine_screen{.key = {},
                                      .primary = static_cast<std::uint8_t>(monitor.primary),
                                      .left = monitor.left,
                                      .top = monitor.top,
                                      .name = {}};
        std::ranges::copy(monitor.key, std::begin(screen.key));
        copy_name(monitor.name, screen.name);
    }
    return OSDROP_OK;
}

osdrop_result osdrop_engine_set_corners(osdrop_engine* engine, const osdrop_engine_corner* corners,
                                        size_t count) {
    if (engine == nullptr || (corners == nullptr && count != 0)) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    std::vector<osdrop::engine::drag::PhoneCorner> chosen;
    for (const osdrop_engine_corner& corner : std::span(corners, count)) {
        if (corner.corner > static_cast<std::uint8_t>(win::ScreenCorner::BottomRight)) {
            return OSDROP_ERROR_INVALID_ARGUMENT;
        }
        osdrop::engine::drag::PhoneCorner phone{
            .device = read_id(std::data(corner.device_id)),
            .screen = {},
            .corner = static_cast<win::ScreenCorner>(corner.corner),
            .zone = corner.zone,
            .inset = corner.inset,
            // NOLINTNEXTLINE(performance-no-int-to-ptr): the shell passes its window's handle
            .box = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(corner.box_window))};
        std::copy_n(std::data(corner.screen_key), phone.screen.size(), phone.screen.begin());
        chosen.push_back(phone);
    }
    engine->drag->set_corners(std::move(chosen));
    return OSDROP_OK;
}

osdrop_result osdrop_engine_close_all(osdrop_engine* engine, uint8_t sleeping) {
    if (engine == nullptr || sleeping > 1) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->sharing.bring_all_back();
    engine->group->close_all(sleeping == 1);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_resume(osdrop_engine* engine) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->group->resume();
    return OSDROP_OK;
}

osdrop_result osdrop_engine_set_locked(osdrop_engine* engine, uint8_t locked) {
    if (engine == nullptr || locked > 1) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->group->set_locked(locked == 1);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_cancel_transfer(osdrop_engine* engine, uint64_t transfer_id) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->group->cancel(transfer_id);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_withdraw_drag(osdrop_engine* engine, uint32_t drag_id) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->group->withdraw_drag(drag_id);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_send_files(osdrop_engine* engine, const uint8_t* device_id,
                                       const char* const* paths, size_t count,
                                       uint64_t* out_send_id) {
    if (engine == nullptr || device_id == nullptr || paths == nullptr || count == 0 ||
        out_send_id == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    std::vector<std::filesystem::path> items;
    for (const char* path : std::span(paths, count)) {
        if (path == nullptr) {
            return OSDROP_ERROR_INVALID_ARGUMENT;
        }
        const std::string_view text(path);
        items.emplace_back(std::u8string(text.begin(), text.end()));
    }
    win::DeviceIdBytes device{};
    std::copy_n(device_id, device.size(), device.begin());
    const auto sent = engine->group->send_files(device, items);
    if (!sent) {
        return sent.error();
    }
    *out_send_id = sent.value();
    return OSDROP_OK;
}

osdrop_result osdrop_engine_withdraw_send(osdrop_engine* engine, uint64_t send_id) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->group->withdraw_send(send_id);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_cancel_clipboard_fetch(osdrop_engine* engine) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    if (win::ClipboardSync* sync = engine->group->clipboard()) {
        sync->cancel_fetch();
    }
    return OSDROP_OK;
}

osdrop_result osdrop_engine_set_clipboard(osdrop_engine* engine, uint8_t shared,
                                          uint64_t files_limit) {
    if (engine == nullptr || shared > 1 || files_limit == 0) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->group->set_clipboard_sharing(shared == 1, files_limit);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_set_permissions(osdrop_engine* engine, const uint8_t* device_id,
                                            const osdrop_permissions* permissions) {
    if (engine == nullptr || device_id == nullptr || permissions == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->group->set_permissions(read_id(device_id), *permissions);
}

osdrop_result osdrop_engine_layout(osdrop_engine* engine, osdrop_layout_computer* out,
                                   size_t capacity, size_t* out_count) {
    if (engine == nullptr || (out == nullptr && capacity != 0) || out_count == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    const auto layout = engine->group->layout();
    if (!layout) {
        return layout.error();
    }
    *out_count = layout.value().size();
    if (layout.value().size() > capacity) {
        return OSDROP_ERROR_BUFFER_TOO_SMALL;
    }
    std::ranges::copy(layout.value(), out);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_set_layout(osdrop_engine* engine, const osdrop_placement* placements,
                                       size_t count) {
    if (engine == nullptr || (placements == nullptr && count != 0)) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->group->set_layout(std::span(placements, count));
}

osdrop_result osdrop_engine_set_input_settings(osdrop_engine* engine,
                                               const osdrop_input_settings* settings) {
    if (engine == nullptr || settings == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->group->set_input_settings(*settings);
}

osdrop_result osdrop_engine_set_pointer_speed(osdrop_engine* engine, const uint8_t* device_id,
                                              uint32_t permille) {
    if (engine == nullptr || device_id == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->group->set_pointer_speed(read_id(device_id), permille);
}

osdrop_result osdrop_engine_set_hotkeys(osdrop_engine* engine,
                                        const osdrop_engine_hotkey* return_hotkey,
                                        const osdrop_engine_hotkey* lock_hotkey) {
    if (engine == nullptr || return_hotkey == nullptr || lock_hotkey == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    const auto chords = chords_of(*return_hotkey, *lock_hotkey);
    if (!chords) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->input->set_chords(chords->first, chords->second);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_set_respects_cursor_clip(osdrop_engine* engine, uint8_t respects) {
    if (engine == nullptr || respects > 1) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->input->set_respects_clip(respects == 1);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_set_drag_loopback(osdrop_engine* engine, uint8_t enabled) {
    if (engine == nullptr || enabled > 1) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->drag->set_paused(enabled == 1); // the loopback has the edges meanwhile
    engine->loopback->set_enabled(enabled == 1);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_lock_input(osdrop_engine* engine, uint8_t locked) {
    if (engine == nullptr || locked > 1) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->input->set_locked(locked == 1);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_get_input_state(osdrop_engine* engine,
                                            osdrop_engine_input_state* out_state) {
    if (engine == nullptr || out_state == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    *out_state = engine->events.input_state();
    return OSDROP_OK;
}

osdrop_result osdrop_engine_dismiss_input_notice(osdrop_engine* engine) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->events.dismiss_input_notice();
    return OSDROP_OK;
}

osdrop_result osdrop_engine_reconnect_input(osdrop_engine* engine) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->input->reconnect();
    return OSDROP_OK;
}

osdrop_result osdrop_engine_send_window(osdrop_engine* engine, const uint8_t* device_id) {
    if (engine == nullptr || device_id == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    return engine->sharing.send(read_id(device_id)) ? OSDROP_OK : OSDROP_ERROR_INVALID_STATE;
}

osdrop_result osdrop_engine_bring_window_back(osdrop_engine* engine, uint32_t id) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->sharing.bring_back(id);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_shared_windows(osdrop_engine* engine, osdrop_engine_shared_window* out,
                                           size_t capacity, size_t* out_count,
                                           osdrop_engine_window_state* out_state) {
    if (engine == nullptr || (out == nullptr && capacity != 0) || out_count == nullptr ||
        out_state == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    const win::SharingState state = engine->events.windows();
    *out_count = state.windows.size();
    *out_state = {.sending = static_cast<std::uint8_t>(state.sending),
                  .notice = static_cast<osdrop_engine_window_notice>(state.notice),
                  .notice_device_id = {}};
    std::ranges::copy(state.notice_viewer, std::begin(out_state->notice_device_id));
    if (state.windows.size() > capacity) {
        return OSDROP_ERROR_BUFFER_TOO_SMALL;
    }
    for (std::size_t i = 0; i < state.windows.size(); ++i) {
        const win::SharedWindow& window = state.windows[i];
        osdrop_engine_shared_window& entry = std::span(out, capacity)[i];
        entry = {.id = window.id, .device_id = {}, .app_name = {}, .title = {}};
        std::ranges::copy(window.viewer, std::begin(entry.device_id));
        copy_name(window.app_name, entry.app_name);
        copy_name(window.title, entry.title);
    }
    return OSDROP_OK;
}

osdrop_result osdrop_engine_window_viewers(osdrop_engine* engine, uint8_t* out_device_ids,
                                           size_t capacity, size_t* out_count) {
    if (engine == nullptr || (out_device_ids == nullptr && capacity != 0) || out_count == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    const std::vector<win::DeviceIdBytes> viewers = engine->events.window_viewers();
    *out_count = viewers.size();
    if (viewers.size() > capacity) {
        return OSDROP_ERROR_BUFFER_TOO_SMALL;
    }
    const std::span out(out_device_ids, capacity * OSDROP_DEVICE_ID_SIZE);
    for (std::size_t i = 0; i < viewers.size(); ++i) {
        std::ranges::copy(viewers[i], out.subspan(i * OSDROP_DEVICE_ID_SIZE).begin());
    }
    return OSDROP_OK;
}

osdrop_result osdrop_engine_front_window(osdrop_engine* engine,
                                         osdrop_engine_shared_window* out_window,
                                         osdrop_engine_window_notice* out_notice) {
    if (engine == nullptr || out_window == nullptr || out_notice == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    *out_window = {.id = 0, .device_id = {}, .app_name = {}, .title = {}};
    const auto window = osdrop::engine::sharing::front_window();
    if (!window) {
        *out_notice = static_cast<osdrop_engine_window_notice>(window.error());
        return OSDROP_OK;
    }
    *out_notice = OSDROP_ENGINE_WINDOW_OK;
    copy_name(window.value()->app_name(), out_window->app_name);
    copy_name(window.value()->title(), out_window->title);
    return OSDROP_OK;
}

osdrop_result osdrop_engine_dismiss_window_notice(osdrop_engine* engine) {
    if (engine == nullptr) {
        return OSDROP_ERROR_INVALID_ARGUMENT;
    }
    engine->sharing.dismiss_notice();
    return OSDROP_OK;
}

} // extern "C"
