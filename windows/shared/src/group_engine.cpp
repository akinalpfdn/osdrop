#include <osdrop/win/group_engine.hpp>
#include <osdrop/win/screens.hpp>

#include <algorithm>
#include <iterator>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

namespace osdrop::win {
namespace {

constexpr std::uint8_t kTransferStreams = 4;
/// osdrop_mesh_set_unavailable: its screen is locked.
constexpr std::uint8_t kScreenLocked = 1;
/// This PC's drags whose item names are kept for the members that fetch them.
constexpr std::size_t kRememberedDrags = 32;
/// What a shared window's title and its app's name may take on the wire.
constexpr std::size_t kMaxAppNameBytes = 64;

template <std::size_t Size>
std::array<std::uint8_t, Size> bytes_of(const std::uint8_t* bytes) {
    std::array<std::uint8_t, Size> out{};
    std::copy_n(bytes, Size, out.begin());
    return out;
}

std::vector<std::uint8_t> port_bytes(std::uint16_t port) {
    return {static_cast<std::uint8_t>(port & 0xFFU), static_cast<std::uint8_t>(port >> 8U)};
}

std::uint16_t port_of(const std::vector<std::uint8_t>& bytes) {
    return bytes.size() == 2 ? static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8U)) : 0;
}

std::filesystem::path path_of(const char* utf8) {
    const std::string_view text(utf8);
    return {std::u8string(text.begin(), text.end())};
}

std::string utf8_of(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

/// Core's mesh for SentFiles, read when called: it exists only once the engine started.
class CoreSentMesh final : public SentMesh {
public:
    explicit CoreSentMesh(osdrop_mesh* const* mesh) : mesh_(mesh) {}

    std::optional<std::uint64_t> receive(const SenderId& device, std::uint64_t send_id,
                                         std::uint32_t index,
                                         const std::filesystem::path& folder) override {
        const osdrop_object_ref item{
            .kind = OSDROP_OBJECT_SENT, .object_id = send_id, .item_index = index};
        const std::string destination = utf8_of(folder);
        std::uint64_t id = 0;
        if (*mesh_ == nullptr ||
            osdrop_mesh_receive(*mesh_, device.data(), &item, destination.c_str(), UINT64_MAX,
                                &id) != OSDROP_OK) {
            return std::nullopt;
        }
        return id;
    }

    void answer(const SenderId& device, std::uint64_t send_id,
                osdrop_send_outcome outcome) override {
        if (*mesh_ != nullptr) {
            static_cast<void>(osdrop_mesh_answer_send(*mesh_, device.data(), send_id, outcome));
        }
    }

private:
    osdrop_mesh* const* mesh_;
};

constexpr int kListAttempts = 8;

/// One of core's lists, counted and then read; read again when it grew in between, because core
/// keeps working on its own thread and a computer can join after the count.
template <typename Item, typename Read>
Expected<std::vector<Item>, osdrop_result> read_list(const Read& read) {
    using Result = Expected<std::vector<Item>, osdrop_result>;
    for (int attempt = 0; attempt < kListAttempts; ++attempt) {
        std::size_t count = 0;
        const osdrop_result counted = read(nullptr, 0, &count);
        if (counted != OSDROP_OK && counted != OSDROP_ERROR_BUFFER_TOO_SMALL) {
            return Result::failure(counted);
        }
        std::vector<Item> list(count);
        const osdrop_result listed = read(list.data(), list.size(), &count);
        if (listed == OSDROP_ERROR_BUFFER_TOO_SMALL) {
            continue;
        }
        if (listed != OSDROP_OK) {
            return Result::failure(listed);
        }
        list.resize(count);
        return list;
    }
    return Result::failure(OSDROP_ERROR_BUFFER_TOO_SMALL);
}

ShownWindow window_of(const std::uint8_t* device, std::uint32_t id) {
    return {.owner = bytes_of<OSDROP_DEVICE_ID_SIZE>(device), .id = id};
}

ShownLook look_of(const osdrop_window_look& look) {
    return {.pixel_width = look.pixel_width,
            .pixel_height = look.pixel_height,
            .scale_percent = look.scale_percent,
            .title = look.title};
}

/// `title` outlives the result.
osdrop_window_look raw_look(const SharedLook& look, const std::string& title) {
    return {.pixel_width = look.pixel_width,
            .pixel_height = look.pixel_height,
            .scale_percent = look.scale_percent,
            .title = title.c_str()};
}

} // namespace

Expected<std::unique_ptr<GroupEngine>, osdrop_result>
GroupEngine::create(Config config, StateStore& store, Discovery& discovery, EngineEvents& events) {
    using Result = Expected<std::unique_ptr<GroupEngine>, osdrop_result>;
    if (config.random.fill == nullptr) {
        return Result::failure(OSDROP_ERROR_INVALID_ARGUMENT);
    }
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): private constructor, owned at once
    std::unique_ptr<GroupEngine> engine(
        new GroupEngine(std::move(config), store, discovery, events));
    if (const osdrop_result started = engine->start(); started != OSDROP_OK) {
        return Result::failure(started);
    }
    return engine;
}

GroupEngine::GroupEngine(Config config, StateStore& store, Discovery& discovery,
                         EngineEvents& events)
    : config_(std::move(config)), store_(store), discovery_(discovery), events_(events) {
    if (config_.clipboard != nullptr) {
        clipboard_ = std::make_unique<ClipboardSync>(
            *config_.clipboard,
            [this](ClipboardNotice notice, const ClipDevice& device, const std::string& name,
                   std::uint64_t links_left_out) {
                events_.clipboard_notice(notice, device, name, links_left_out);
            },
            [this](const std::optional<ClipboardFetch>& fetch) { events_.clipboard_fetch(fetch); },
            config_.clipboard_limits);
        if (!config_.shares_clipboard) {
            clipboard_->set_sharing(false, config_.clipboard_limits.files);
        }
    }
    sent_mesh_ = std::make_unique<CoreSentMesh>(&mesh_);
    sent_ = std::make_unique<SentFiles>(
        *sent_mesh_,
        [this](std::uint64_t transfer_id, const SenderId& source, const std::string& name,
               std::uint64_t size) { events_.sent_receiving(transfer_id, source, name, size); },
        config_.downloads);
}

GroupEngine::~GroupEngine() {
    discovery_.stop();
    sent_->stop(); // its queued calls into the mesh run first
    osdrop_mesh_destroy(mesh_);
}

osdrop_result GroupEngine::start() {
    auto secret = load_identity();
    if (!secret) {
        return secret.error();
    }
    auto group = store_.load(StoredItem::GroupState);
    if (!group) {
        return group.error();
    }
    // An arrangement that cannot be read is rebuilt; it is not a secret.
    auto layout = store_.load(StoredItem::LayoutState);
    const std::optional<std::vector<std::uint8_t>> arrangement =
        layout ? layout.value() : std::nullopt;
    std::uint16_t port = 0;
    if (const auto stored_port = store_.load(StoredItem::ListenPort)) {
        const std::optional<std::vector<std::uint8_t>>& bytes = stored_port.value();
        if (bytes) {
            port = port_of(*bytes);
        }
    }

    osdrop_result created = create_mesh(secret.value(), group.value(), arrangement, port);
    if (created != OSDROP_OK && created != OSDROP_ERROR_UNSUPPORTED_VERSION && arrangement) {
        events_.log(OSDROP_LOG_WARNING, "The stored arrangement could not be read; it starts over");
        created = create_mesh(secret.value(), group.value(), std::nullopt, port);
    }
    if (created != OSDROP_OK) {
        return created;
    }
    if (clipboard_) {
        clipboard_mesh_ = std::make_unique<CoreClipboardMesh>(mesh_);
        clipboard_->attach(*clipboard_mesh_);
    }
    std::uint16_t listening = 0;
    static_cast<void>(osdrop_mesh_device_id(mesh_, self_.data()));
    static_cast<void>(osdrop_mesh_listen_port(mesh_, &listening));
    GroupIdBytes id{};
    std::uint8_t has_group = 0;
    static_cast<void>(osdrop_mesh_group_id(mesh_, id.data(), &has_group));
    std::optional<GroupIdBytes> current;
    if (has_group == 1) {
        current = id;
    }
    {
        const std::scoped_lock lock(mutex_);
        port_ = listening;
        group_ = current;
    }
    if (!store_.save(StoredItem::ListenPort, port_bytes(listening))) {
        events_.log(OSDROP_LOG_WARNING, "Storing the listening port failed");
    }
    advertise(current);
    browse();
    return OSDROP_OK;
}

Expected<std::vector<std::uint8_t>, osdrop_result> GroupEngine::load_identity() {
    using Result = Expected<std::vector<std::uint8_t>, osdrop_result>;
    auto stored = store_.load(StoredItem::Identity);
    if (!stored) {
        return Result::failure(stored.error());
    }
    std::array<std::uint8_t, OSDROP_KEY_SIZE> public_key{};
    const std::optional<std::vector<std::uint8_t>>& existing = stored.value();
    if (existing) {
        std::vector<std::uint8_t> secret = *existing;
        if (secret.size() != OSDROP_KEY_SIZE ||
            osdrop_identity_public_key(secret.data(), public_key.data()) != OSDROP_OK) {
            return Result::failure(OSDROP_ERROR_INVALID_KEY);
        }
        return secret;
    }
    std::vector<std::uint8_t> secret(OSDROP_KEY_SIZE);
    if (const osdrop_result generated =
            osdrop_identity_generate(&config_.random, secret.data(), public_key.data());
        generated != OSDROP_OK) {
        return Result::failure(generated);
    }
    if (!store_.save(StoredItem::Identity, secret)) {
        return Result::failure(OSDROP_ERROR_INTERNAL);
    }
    return secret;
}

osdrop_result GroupEngine::create_mesh(const std::vector<std::uint8_t>& secret,
                                       const std::optional<std::vector<std::uint8_t>>& group,
                                       const std::optional<std::vector<std::uint8_t>>& layout,
                                       std::uint16_t port) {
    const osdrop_mesh_config config{
        .secret_key = secret.data(),
        .device_name = config_.device_name.c_str(),
        .platform = OSDROP_PLATFORM_WINDOWS,
        .group_state = group ? group->data() : nullptr,
        .group_state_size = group ? group->size() : 0,
        .layout_state = layout ? layout->data() : nullptr,
        .layout_state_size = layout ? layout->size() : 0,
        .features = config_.features | (config_.windows != nullptr ? OSDROP_FEATURE_WINDOWS : 0U),
        .max_transfer_streams = kTransferStreams,
        .listen_port = port};
    const osdrop_mesh_callbacks mesh_callbacks = callbacks();
    osdrop_mesh* created = nullptr;
    const osdrop_result result =
        osdrop_mesh_create(&config, &config_.random, &mesh_callbacks, &created);
    if (result == OSDROP_OK) {
        mesh_ = created;
    }
    return result;
}

// --- Core's callbacks: on core's thread; they never call the mesh --------------------------------

osdrop_mesh_callbacks GroupEngine::callbacks() {
    osdrop_mesh_callbacks result{};
    result.context = this;
    result.group_changed = [](void* context, const std::uint8_t* state, std::size_t size,
                              const std::uint8_t* group_id) {
        auto* engine = static_cast<GroupEngine*>(context);
        if (!engine->store_.save(StoredItem::GroupState, std::span(state, size))) {
            engine->events_.log(OSDROP_LOG_ERROR, "Storing the group failed");
        }
        std::optional<GroupIdBytes> group;
        if (group_id != nullptr) {
            group = bytes_of<OSDROP_GROUP_ID_SIZE>(group_id);
        }
        {
            const std::scoped_lock lock(engine->mutex_);
            engine->group_ = group;
        }
        engine->advertise(group);
        engine->events_.group_changed();
        engine->events_.nearby_changed();
    };
    result.left_group = [](void* context, osdrop_result reason) {
        static_cast<GroupEngine*>(context)->events_.left_group(reason);
    };
    result.layout_changed = [](void* context, const std::uint8_t* state, std::size_t size) {
        auto* engine = static_cast<GroupEngine*>(context);
        if (!engine->store_.save(StoredItem::LayoutState, std::span(state, size))) {
            engine->events_.log(OSDROP_LOG_ERROR, "Storing the arrangement failed");
        }
        engine->events_.layout_changed();
    };
    result.pairing_code = [](void* context, std::uint64_t connection, std::uint32_t code,
                             const osdrop_peer* peer) {
        static_cast<GroupEngine*>(context)->events_.pairing_code(connection, code, *peer);
    };
    result.pairing_failed = [](void* context, std::uint64_t connection, osdrop_result reason) {
        static_cast<GroupEngine*>(context)->events_.pairing_failed(connection, reason);
    };
    result.peer_connected = [](void* context, const osdrop_peer* peer, std::uint32_t features) {
        auto* engine = static_cast<GroupEngine*>(context);
        if (engine->clipboard_) {
            engine->clipboard_->peer_connected(
                bytes_of<OSDROP_DEVICE_ID_SIZE>(std::data(peer->device_id)),
                std::string(std::data(peer->name)));
        }
        engine->events_.peer_connected(*peer, features);
        engine->events_.group_changed();
        engine->events_.nearby_changed();
    };
    result.peer_disconnected = [](void* context, const std::uint8_t* device, osdrop_result reason) {
        auto* engine = static_cast<GroupEngine*>(context);
        if (engine->clipboard_) {
            engine->clipboard_->peer_disconnected(bytes_of<OSDROP_DEVICE_ID_SIZE>(device));
        }
        engine->events_.peer_disconnected(bytes_of<OSDROP_DEVICE_ID_SIZE>(device), reason);
        engine->events_.group_changed();
    };
    result.peer_responsive = [](void* context, const std::uint8_t* device,
                                std::uint8_t responsive) {
        static_cast<GroupEngine*>(context)->events_.peer_responsive(
            bytes_of<OSDROP_DEVICE_ID_SIZE>(device), responsive == 1);
    };
    result.stats = [](void* context, const std::uint8_t* device,
                      const osdrop_session_stats* stats) {
        static_cast<GroupEngine*>(context)->events_.stats(bytes_of<OSDROP_DEVICE_ID_SIZE>(device),
                                                          *stats);
    };
    result.log = [](void* context, osdrop_log_level level, const char* message) {
        static_cast<GroupEngine*>(context)->events_.log(level, message);
    };
    result.clipboard_changed = [](void* context, const std::uint8_t* device, std::uint64_t clip_id,
                                  const osdrop_announced_format* formats, std::size_t count) {
        auto* engine = static_cast<GroupEngine*>(context);
        if (engine->clipboard_) {
            const auto announced = std::span(formats, count);
            engine->clipboard_->clipboard_changed(
                bytes_of<OSDROP_DEVICE_ID_SIZE>(device), clip_id,
                std::vector<osdrop_announced_format>(announced.begin(), announced.end()));
        }
    };
    result.content_received = [](void* context, std::uint64_t id, osdrop_result outcome,
                                 const std::uint8_t* data, std::size_t size) {
        auto* engine = static_cast<GroupEngine*>(context);
        if (engine->clipboard_) {
            const auto content = std::span(data, size);
            engine->clipboard_->content_received(
                id, outcome, std::vector<std::uint8_t>(content.begin(), content.end()));
        }
    };
    result.transfer_finished = [](void* context, std::uint64_t id, osdrop_result outcome,
                                  const char* const* items, std::size_t count,
                                  std::uint64_t skipped_links) {
        auto* engine = static_cast<GroupEngine*>(context);
        std::vector<std::filesystem::path> created;
        for (const char* item : std::span(items, count)) {
            created.push_back(path_of(item));
        }
        engine->transfers_.finished(id, outcome, created); // a drag's, or nobody's
        engine->sent_->finished(id, outcome);              // a sent item's, or nobody's
        // Only a drag's transfers are listed, and a drop on this PC leaves every link out.
        engine->events_.transfer_finished(id, outcome, engine->take_planned_links(id), created);
        if (engine->clipboard_) {
            std::vector<std::string> paths;
            for (const char* item : std::span(items, count)) {
                paths.emplace_back(item);
            }
            engine->clipboard_->transfer_finished(id, outcome, std::move(paths), skipped_links);
        }
    };
    control_callbacks(result);
    drag_callbacks(result);
    send_callbacks(result);
    window_callbacks(result);
    sharer_callbacks(result);
    result.transfer_progress = [](void* context, const osdrop_transfer_progress* progress) {
        auto* engine = static_cast<GroupEngine*>(context);
        if (progress == nullptr) {
            return;
        }
        if (engine->clipboard_) {
            engine->clipboard_->transfer_progress(progress->transfer_id, progress->bytes_done);
        }
        engine->events_.transfer_progress(progress->transfer_id, progress->bytes_done,
                                          progress->bytes_total);
    };
    return result;
}

std::uint64_t GroupEngine::take_planned_links(std::uint64_t transfer_id) {
    const std::scoped_lock lock(mutex_);
    const auto it = planned_links_.find(transfer_id);
    if (it == planned_links_.end()) {
        return 0;
    }
    const std::uint64_t links = it->second;
    planned_links_.erase(it);
    return links;
}

void GroupEngine::control_callbacks(osdrop_mesh_callbacks& result) {
    result.controlled = [](void* context, const std::uint8_t* controller) {
        std::optional<DeviceIdBytes> by;
        if (controller != nullptr) {
            by = bytes_of<OSDROP_DEVICE_ID_SIZE>(controller);
        }
        static_cast<GroupEngine*>(context)->events_.controlled(by);
    };
    result.inject = [](void* context, const osdrop_input* input) {
        if (input != nullptr) {
            static_cast<GroupEngine*>(context)->events_.inject(*input);
        }
    };
    result.capture_began = [](void* context, const std::uint8_t* device,
                              const osdrop_input* release_here, std::size_t count) {
        const auto keys = std::span(release_here, release_here == nullptr ? 0 : count);
        static_cast<GroupEngine*>(context)->events_.capture_began(
            bytes_of<OSDROP_DEVICE_ID_SIZE>(device),
            std::vector<osdrop_input>(keys.begin(), keys.end()));
    };
    result.capture_ended = [](void* context, const std::uint8_t* device, std::int32_t x,
                              std::int32_t y, std::uint8_t reason, std::uint8_t refused,
                              std::uint8_t caps_lock) {
        static_cast<GroupEngine*>(context)->events_.capture_ended(
            {.device = bytes_of<OSDROP_DEVICE_ID_SIZE>(device),
             .x = x,
             .y = y,
             .reason = reason,
             .refused = refused,
             .caps_lock = caps_lock == 1});
    };
}

WindowPresenter& GroupEngine::presenter(void* context) {
    return *static_cast<GroupEngine*>(context)->config_.windows;
}

void GroupEngine::window_callbacks(osdrop_mesh_callbacks& result) const {
    if (config_.windows == nullptr) {
        return;
    }
    result.window_opened = [](void* context, const std::uint8_t* device, std::uint32_t id,
                              const osdrop_window_look* look, const char* app_name,
                              std::uint8_t dragged, std::uint16_t grab) {
        presenter(context).opened(window_of(device, id), look_of(*look), app_name,
                                  dragged == 1 ? std::optional(grab) : std::nullopt);
    };
    result.window_taken = [](void* context, const std::uint8_t* owner, std::uint32_t id,
                             const std::uint8_t* /*target: always the owner*/) {
        presenter(context).taken(window_of(owner, id));
    };
    result.window_updated = [](void* context, const std::uint8_t* device, std::uint32_t id,
                               const osdrop_window_look* look) {
        presenter(context).updated(window_of(device, id), look_of(*look));
    };
    result.window_closed = [](void* context, const std::uint8_t* device, std::uint32_t id,
                              std::uint8_t /*reason*/) {
        presenter(context).closed(window_of(device, id));
    };
    result.window_cursor = [](void* context, const std::uint8_t* device, std::uint32_t id,
                              std::uint8_t kind) {
        presenter(context).cursor(window_of(device, id), static_cast<osdrop_cursor_kind>(kind));
    };
    result.window_frame = [](void* context, const std::uint8_t* device, std::uint32_t id,
                             const osdrop_video_frame* frame) {
        presenter(context).frame(window_of(device, id), std::span(frame->data, frame->size),
                                 frame->keyframe == 1);
    };
}

WindowSharer& GroupEngine::sharer(void* context) {
    return *static_cast<GroupEngine*>(context)->config_.sharer;
}

void GroupEngine::sharer_callbacks(osdrop_mesh_callbacks& result) const {
    if (config_.sharer == nullptr) {
        return;
    }
    result.window_returned = [](void* context, std::uint32_t id, std::uint8_t reason,
                                std::uint16_t grab) { sharer(context).returned(id, reason, grab); };
    result.window_keyframe_needed = [](void* context, std::uint32_t id) {
        sharer(context).keyframe_needed(id);
    };
    result.window_presence = [](void* context, std::uint32_t id, std::uint8_t hovered,
                                std::uint8_t keyboard) {
        sharer(context).presence(id, hovered == 1, keyboard == 1);
    };
    result.window_input = [](void* context, std::uint32_t id, const osdrop_input* input) {
        if (input != nullptr) {
            sharer(context).input(id, *input);
        }
    };
    result.window_resize = [](void* context, std::uint32_t id, std::uint16_t width,
                              std::uint16_t height) { sharer(context).resize(id, width, height); };
}

Expected<std::uint32_t, osdrop_result>
GroupEngine::share_window(const ViewerId& viewer, const SharedLook& look,
                          const std::string& app_name, std::optional<std::uint16_t> grab) {
    using Result = Expected<std::uint32_t, osdrop_result>;
    const std::string title = wire_text(look.title, kMaxTitleBytes);
    const std::string app = wire_text(app_name, kMaxAppNameBytes);
    const osdrop_window_look raw = raw_look(look, title);
    std::uint32_t id = 0;
    const osdrop_result result = osdrop_mesh_share_window(mesh_, viewer.data(), &raw, app.c_str(),
                                                          grab ? &*grab : nullptr, &id);
    return result == OSDROP_OK ? Result(id) : Result::failure(result);
}

// Each fails only for a window that went away meanwhile.

void GroupEngine::update_window(std::uint32_t id, const SharedLook& look) {
    const std::string title = wire_text(look.title, kMaxTitleBytes);
    const osdrop_window_look raw = raw_look(look, title);
    static_cast<void>(osdrop_mesh_update_window(mesh_, id, &raw));
}

void GroupEngine::send_window_frame(std::uint32_t id, std::span<const std::uint8_t> annexb,
                                    bool keyframe, std::uint64_t capture_time_us) {
    const std::uint8_t whole = keyframe ? 1 : 0;
    const osdrop_video_frame frame{.data = annexb.data(),
                                   .size = annexb.size(),
                                   .capture_time_us = capture_time_us,
                                   .keyframe = whole,
                                   .codec_config = whole};
    static_cast<void>(osdrop_mesh_send_window_frame(mesh_, id, &frame));
}

void GroupEngine::close_window(std::uint32_t id, osdrop_window_close_reason reason) {
    static_cast<void>(osdrop_mesh_close_window(mesh_, id, reason));
}

void GroupEngine::set_window_cursor(std::uint32_t id, osdrop_cursor_kind kind) {
    static_cast<void>(osdrop_mesh_set_window_cursor(mesh_, id, kind));
}

void GroupEngine::return_window(const ShownWindow& window, osdrop_window_return_reason reason,
                                std::uint16_t grab) {
    static_cast<void>(
        osdrop_mesh_return_window(mesh_, window.owner.data(), window.id, reason, grab));
}

void GroupEngine::window_drag_started(const ShownWindow& window) {
    static_cast<void>(osdrop_mesh_window_drag_started(mesh_, window.owner.data(), window.id));
}

void GroupEngine::window_drag_stopped() {
    static_cast<void>(osdrop_mesh_window_drag_stopped(mesh_));
}

bool GroupEngine::window_placed(std::int32_t x, std::int32_t y) {
    std::uint8_t press = 0;
    return osdrop_mesh_window_placed(mesh_, x, y, &press) == OSDROP_OK && press == 1;
}

void GroupEngine::request_window_keyframe(const ShownWindow& window) {
    static_cast<void>(osdrop_mesh_request_window_keyframe(mesh_, window.owner.data(), window.id));
}

void GroupEngine::set_window_presence(const ShownWindow& window,
                                      const osdrop_window_presence& presence) {
    static_cast<void>(
        osdrop_mesh_set_window_presence(mesh_, window.owner.data(), window.id, &presence));
}

void GroupEngine::resize_window(const ShownWindow& window, std::uint16_t width,
                                std::uint16_t height) {
    static_cast<void>(
        osdrop_mesh_resize_window(mesh_, window.owner.data(), window.id, width, height));
}

void GroupEngine::window_input(const ShownWindow& window, const osdrop_input& input) {
    static_cast<void>(osdrop_mesh_window_input(mesh_, window.owner.data(), window.id, &input, 0));
}

void GroupEngine::drag_callbacks(osdrop_mesh_callbacks& result) {
    result.drag_arrived = [](void* context, const std::uint8_t* source, std::uint32_t drag_id,
                             std::int32_t x, std::int32_t y, const osdrop_drag_item* items,
                             std::size_t count) {
        DragArrival arrival{.source = bytes_of<OSDROP_DEVICE_ID_SIZE>(source),
                            .drag_id = drag_id,
                            .x = x,
                            .y = y,
                            .items = {}};
        for (const osdrop_drag_item& item : std::span(items, items == nullptr ? 0 : count)) {
            arrival.items.push_back({.name = item.name != nullptr ? item.name : "",
                                     .folder = item.is_folder == 1,
                                     .size = item.byte_count});
        }
        static_cast<GroupEngine*>(context)->events_.drag_arrived(arrival);
    };
    result.drag_withdrawn = [](void* context, std::uint32_t drag_id) {
        static_cast<GroupEngine*>(context)->events_.drag_withdrawn(drag_id);
    };
    result.drag_ended = [](void* context, std::uint32_t drag_id, osdrop_drag_outcome outcome) {
        static_cast<GroupEngine*>(context)->events_.drag_ended(drag_id, outcome);
    };
    result.drag_wanted = [](void* context) {
        static_cast<GroupEngine*>(context)->events_.drag_wanted();
    };
    result.transfer_planned = [](void* context, std::uint64_t id,
                                 const osdrop_received_entry* entries, std::size_t count) {
        constexpr std::uint8_t kLink = 3;
        auto* engine = static_cast<GroupEngine*>(context);
        std::vector<drag::PlannedEntry> planned;
        std::uint64_t links = 0;
        for (const osdrop_received_entry& entry :
             std::span(entries, entries == nullptr ? 0 : count)) {
            planned.push_back({.path = entry.path,
                               .kind = entry.kind,
                               .size = entry.byte_count,
                               .modified_us = entry.modified_us});
            links += entry.kind == kLink ? 1 : 0;
        }
        if (links > 0) {
            const std::scoped_lock lock(engine->mutex_);
            engine->planned_links_[id] = links;
        }
        engine->transfers_.planned(id, planned);
    };
    result.send_progress = [](void* context, const std::uint8_t* device,
                              const osdrop_object_ref* item, std::uint64_t sent,
                              std::uint64_t total, std::uint8_t state) {
        if (item == nullptr || item->kind == OSDROP_OBJECT_CLIPBOARD) {
            return; // the clipboard's copies show no transfers
        }
        auto* engine = static_cast<GroupEngine*>(context);
        SendUpdate update{.device = bytes_of<OSDROP_DEVICE_ID_SIZE>(device),
                          .sent = item->kind == OSDROP_OBJECT_SENT,
                          .drag_id = static_cast<std::uint32_t>(item->object_id),
                          .index = item->item_index,
                          .name = {},
                          .sent_bytes = sent,
                          .total = total,
                          .state = state};
        update.name = engine->item_name(*item);
        engine->events_.send_progress(update);
    };
    result.entry_written = [](void* context, std::uint64_t id, std::uint32_t entry,
                              const char* path, std::uint64_t bytes, std::uint8_t complete) {
        static_cast<GroupEngine*>(context)->transfers_.written(id, entry, path_of(path), bytes,
                                                               complete == 1);
    };
}

std::string GroupEngine::item_name(const osdrop_object_ref& item) const {
    const std::scoped_lock lock(mutex_);
    const std::vector<std::string>* names = nullptr;
    if (item.kind == OSDROP_OBJECT_SENT) {
        const auto found = std::ranges::find(send_names_, item.object_id,
                                             &decltype(send_names_)::value_type::first);
        names = found != send_names_.end() ? &found->second : nullptr;
    } else {
        const auto found =
            std::ranges::find(drag_names_, static_cast<std::uint32_t>(item.object_id),
                              &decltype(drag_names_)::value_type::first);
        names = found != drag_names_.end() ? &found->second : nullptr;
    }
    return names != nullptr && item.item_index < names->size() ? (*names)[item.item_index] : "";
}

void GroupEngine::send_callbacks(osdrop_mesh_callbacks& result) {
    result.send_arrived = [](void* context, const std::uint8_t* device, std::uint64_t send_id,
                             const osdrop_drag_item* items, std::size_t count) {
        std::vector<SentItem> sent;
        for (const osdrop_drag_item& item : std::span(items, count)) {
            sent.push_back({.name = item.name, .size = item.byte_count});
        }
        static_cast<GroupEngine*>(context)->sent_->arrived(bytes_of<OSDROP_DEVICE_ID_SIZE>(device),
                                                           send_id, std::move(sent));
    };
    result.send_finished = [](void* context, const std::uint8_t* device, std::uint64_t send_id,
                              osdrop_send_outcome outcome) {
        static_cast<GroupEngine*>(context)->events_.send_finished(
            bytes_of<OSDROP_DEVICE_ID_SIZE>(device), send_id, outcome);
    };
}

// --- Discovery -----------------------------------------------------------------------------------

void GroupEngine::advertise(const std::optional<GroupIdBytes>& group) {
    std::uint16_t port = 0;
    {
        const std::scoped_lock lock(mutex_);
        port = port_;
    }
    if (port == 0) {
        return; // still starting: start() advertises once the port is known
    }
    osdrop_advertisement advertisement = blank_advertisement();
    advertisement.protocol_version = OSDROP_PROTOCOL_VERSION;
    advertisement.protocol_minor = OSDROP_PROTOCOL_MINOR;
    std::ranges::copy(self_, std::begin(advertisement.device_id));
    if (group) {
        advertisement.has_group = 1;
        std::ranges::copy(*group, std::begin(advertisement.group_id));
    }
    const std::size_t length = std::min(config_.device_name.size(), sizeof(advertisement.name) - 1);
    std::copy_n(config_.device_name.begin(), length, std::begin(advertisement.name));
    if (!discovery_.advertise(advertisement, port)) {
        events_.log(OSDROP_LOG_WARNING, "Advertising this computer failed");
    }
}

void GroupEngine::browse() {
    const bool started =
        discovery_.browse({.found = [this](const DiscoveredComputer& computer) { found(computer); },
                           .lost = [this](const std::string& label) { lost(label); }});
    if (!started) {
        events_.log(OSDROP_LOG_ERROR, "Browsing for other computers failed");
    }
}

void GroupEngine::found(const DiscoveredComputer& computer) {
    const auto device =
        bytes_of<OSDROP_DEVICE_ID_SIZE>(std::data(computer.advertisement.device_id));
    if (device == self_) {
        return;
    }
    {
        const std::scoped_lock lock(mutex_);
        discovered_[computer.label] = computer;
    }
    if (computer.advertisement.protocol_version == OSDROP_PROTOCOL_VERSION) {
        const std::uint8_t* group = computer.advertisement.has_group == 1
                                        ? std::data(computer.advertisement.group_id)
                                        : nullptr;
        static_cast<void>(osdrop_mesh_peer_discovered(mesh_, device.data(), group,
                                                      computer.address.c_str(), computer.port));
    }
    events_.nearby_changed();
}

void GroupEngine::lost(const std::string& label) {
    std::optional<DeviceIdBytes> device;
    {
        const std::scoped_lock lock(mutex_);
        if (const auto it = discovered_.find(label); it != discovered_.end()) {
            device = bytes_of<OSDROP_DEVICE_ID_SIZE>(std::data(it->second.advertisement.device_id));
            discovered_.erase(it);
        }
    }
    if (device) {
        static_cast<void>(osdrop_mesh_peer_lost(mesh_, device->data()));
        events_.nearby_changed();
    }
}

// --- Commands ------------------------------------------------------------------------------------

EngineInfo GroupEngine::info() const {
    EngineInfo info{.device_id = self_, .group_id = {}, .has_group = false, .listen_port = 0};
    const std::scoped_lock lock(mutex_);
    info.listen_port = port_;
    if (group_) {
        info.group_id = *group_;
        info.has_group = true;
    }
    return info;
}

Expected<std::vector<osdrop_member>, osdrop_result> GroupEngine::members() const {
    return read_list<osdrop_member>(
        [this](osdrop_member* out, std::size_t capacity, std::size_t* count) {
            return osdrop_mesh_members(mesh_, out, capacity, count);
        });
}

Expected<std::vector<osdrop_blocked_device>, osdrop_result> GroupEngine::blocked() const {
    return read_list<osdrop_blocked_device>(
        [this](osdrop_blocked_device* out, std::size_t capacity, std::size_t* count) {
            return osdrop_mesh_blocked(mesh_, out, capacity, count);
        });
}

std::vector<NearbyComputer> GroupEngine::nearby() const {
    std::set<DeviceIdBytes> member_ids; // members and blocked computers are not offered
    if (const auto list = members()) {
        for (const osdrop_member& member : list.value()) {
            member_ids.insert(bytes_of<OSDROP_DEVICE_ID_SIZE>(std::data(member.device_id)));
        }
    }
    if (const auto list = blocked()) {
        for (const osdrop_blocked_device& device : list.value()) {
            member_ids.insert(bytes_of<OSDROP_DEVICE_ID_SIZE>(std::data(device.device_id)));
        }
    }
    std::vector<NearbyComputer> result;
    const std::scoped_lock lock(mutex_);
    for (const auto& [label, computer] : discovered_) {
        const osdrop_advertisement& advertisement = computer.advertisement;
        const auto device = bytes_of<OSDROP_DEVICE_ID_SIZE>(std::data(advertisement.device_id));
        if (member_ids.contains(device)) {
            continue;
        }
        const bool other_group =
            advertisement.has_group == 1 && group_ &&
            bytes_of<OSDROP_GROUP_ID_SIZE>(std::data(advertisement.group_id)) != *group_;
        result.push_back(
            {.device_id = device,
             .name = std::string(std::data(advertisement.name)),
             .platform = advertisement.platform,
             .in_another_group = other_group,
             .needs_update = advertisement.protocol_version != OSDROP_PROTOCOL_VERSION});
    }
    std::ranges::sort(result, {}, &NearbyComputer::name);
    return result;
}

Expected<std::uint64_t, osdrop_result> GroupEngine::pair(const DeviceIdBytes& device) {
    using Result = Expected<std::uint64_t, osdrop_result>;
    std::string address;
    std::uint16_t port = 0;
    {
        const std::scoped_lock lock(mutex_);
        const auto it = std::ranges::find_if(discovered_, [&](const auto& entry) {
            return bytes_of<OSDROP_DEVICE_ID_SIZE>(
                       std::data(entry.second.advertisement.device_id)) == device;
        });
        if (it == discovered_.end()) {
            return Result::failure(OSDROP_ERROR_INVALID_ARGUMENT);
        }
        address = it->second.address;
        port = it->second.port;
    }
    std::uint64_t connection = 0;
    if (const osdrop_result paired = osdrop_mesh_pair(mesh_, address.c_str(), port, &connection);
        paired != OSDROP_OK) {
        return Result::failure(paired);
    }
    return connection;
}

osdrop_result GroupEngine::confirm_pairing(std::uint64_t connection, bool accepted) {
    return osdrop_mesh_confirm_pairing(mesh_, connection, accepted ? 1 : 0);
}

osdrop_result GroupEngine::revoke(const DeviceIdBytes& device) {
    return osdrop_mesh_revoke(mesh_, device.data());
}

osdrop_result GroupEngine::block(const DeviceIdBytes& device) {
    return osdrop_mesh_block(mesh_, device.data()); // group_changed and nearby_changed follow
}

osdrop_result GroupEngine::unblock(const DeviceIdBytes& device) {
    return osdrop_mesh_unblock(mesh_, device.data());
}

osdrop_result GroupEngine::leave_group() {
    return osdrop_mesh_leave_group(mesh_);
}

void GroupEngine::physical_input(const osdrop_input& input, std::uint64_t age_us) {
    static_cast<void>(osdrop_mesh_input(mesh_, &input, age_us)); // fails only for invalid input
}

void GroupEngine::return_home(bool input_lost) {
    static_cast<void>(osdrop_mesh_return_home(mesh_, input_lost ? 1 : 0));
}

void GroupEngine::lock_input(bool locked) {
    static_cast<void>(osdrop_mesh_lock_input(mesh_, locked ? 1 : 0));
}

void GroupEngine::set_caps_lock(bool on) {
    static_cast<void>(osdrop_mesh_set_caps_lock(mesh_, on ? 1 : 0));
}

void GroupEngine::set_unavailable(std::uint8_t reason) {
    const std::scoped_lock lock(availability_mutex_);
    input_unavailable_ = reason;
    static_cast<void>(osdrop_mesh_set_unavailable(mesh_, locked_ ? kScreenLocked : reason));
}

void GroupEngine::set_locked(bool locked) {
    const std::scoped_lock lock(availability_mutex_);
    locked_ = locked;
    static_cast<void>(
        osdrop_mesh_set_unavailable(mesh_, locked ? kScreenLocked : input_unavailable_));
}

void GroupEngine::cursor_moved(std::int32_t x, std::int32_t y) {
    static_cast<void>(osdrop_mesh_cursor_moved(mesh_, x, y));
}

osdrop_result GroupEngine::set_screens(std::span<const osdrop_monitor> monitors) {
    return osdrop_mesh_set_screens(mesh_, monitors.data(), monitors.size());
}

Expected<std::vector<osdrop_layout_computer>, osdrop_result> GroupEngine::layout() const {
    return read_list<osdrop_layout_computer>(
        [this](osdrop_layout_computer* out, std::size_t capacity, std::size_t* count) {
            return osdrop_mesh_layout(mesh_, out, capacity, count);
        });
}

osdrop_result GroupEngine::set_layout(std::span<const osdrop_placement> placements) {
    return osdrop_mesh_set_layout(mesh_, placements.data(), placements.size());
}

osdrop_result GroupEngine::set_permissions(const DeviceIdBytes& device,
                                           const osdrop_permissions& permissions) {
    const osdrop_result result = osdrop_mesh_set_permissions(mesh_, device.data(), &permissions);
    if (result == OSDROP_OK) {
        events_.group_changed(); // members() carries the permissions
    }
    return result;
}

osdrop_result GroupEngine::set_input_settings(const osdrop_input_settings& settings) {
    return osdrop_mesh_set_input_settings(mesh_, &settings);
}

osdrop_result GroupEngine::set_pointer_speed(const DeviceIdBytes& device, std::uint32_t permille) {
    return osdrop_mesh_set_pointer_speed(mesh_, device.data(), permille);
}

void GroupEngine::set_clipboard_sharing(bool shared, std::uint64_t files_limit) {
    if (clipboard_) {
        clipboard_->set_sharing(shared, files_limit);
    }
}

std::optional<std::uint32_t>
GroupEngine::drag_started(std::span<const std::filesystem::path> items) {
    std::vector<std::string> paths;
    std::vector<std::string> types;
    for (const std::filesystem::path& item : items) {
        paths.push_back(utf8_of(item));
        std::error_code error;
        types.push_back(drag::content_type(utf8_of(item.filename()),
                                           std::filesystem::is_directory(item, error)));
    }
    std::vector<osdrop_dragged_item> dragged;
    dragged.reserve(paths.size());
    for (std::size_t i = 0; i < paths.size(); ++i) {
        dragged.push_back({.path = paths[i].c_str(), .content_type = types[i].c_str()});
    }
    std::uint32_t drag_id = 0;
    if (osdrop_mesh_drag_started(mesh_, dragged.data(), dragged.size(), &drag_id) != OSDROP_OK) {
        return std::nullopt;
    }
    std::vector<std::string> names;
    names.reserve(items.size());
    for (const std::filesystem::path& item : items) {
        names.push_back(utf8_of(item.filename()));
    }
    const std::scoped_lock lock(mutex_);
    drag_names_.emplace_back(drag_id, std::move(names));
    while (drag_names_.size() > kRememberedDrags) {
        drag_names_.pop_front();
    }
    return drag_id;
}

void GroupEngine::drag_promised() {
    static_cast<void>(osdrop_mesh_drag_promised(mesh_));
}

void GroupEngine::drag_stopped() {
    static_cast<void>(osdrop_mesh_drag_stopped(mesh_));
}

void GroupEngine::drop_finished(std::uint32_t drag_id, osdrop_drag_outcome outcome) {
    static_cast<void>(osdrop_mesh_drop_finished(mesh_, drag_id, outcome));
}

void GroupEngine::withdraw_drag(std::uint32_t drag_id) {
    static_cast<void>(osdrop_mesh_withdraw(mesh_, OSDROP_OBJECT_DRAG, drag_id));
}

Expected<std::uint64_t, osdrop_result>
GroupEngine::send_files(const DeviceIdBytes& device, std::span<const std::filesystem::path> items) {
    using Result = Expected<std::uint64_t, osdrop_result>;
    std::vector<std::string> paths;
    std::vector<std::string> types;
    std::vector<std::string> names;
    for (const std::filesystem::path& item : items) {
        paths.push_back(utf8_of(item));
        names.push_back(utf8_of(item.filename()));
        std::error_code error;
        types.push_back(
            drag::content_type(names.back(), std::filesystem::is_directory(item, error)));
    }
    std::vector<osdrop_dragged_item> sent;
    sent.reserve(paths.size());
    for (std::size_t i = 0; i < paths.size(); ++i) {
        sent.push_back({.path = paths[i].c_str(), .content_type = types[i].c_str()});
    }
    std::uint64_t send_id = 0;
    if (const osdrop_result result =
            osdrop_mesh_send(mesh_, device.data(), sent.data(), sent.size(), &send_id);
        result != OSDROP_OK) {
        return Result::failure(result);
    }
    const std::scoped_lock lock(mutex_);
    send_names_.emplace_back(send_id, std::move(names));
    while (send_names_.size() > kRememberedDrags) {
        send_names_.pop_front();
    }
    return send_id;
}

void GroupEngine::withdraw_send(std::uint64_t send_id) {
    static_cast<void>(osdrop_mesh_withdraw(mesh_, OSDROP_OBJECT_SENT, send_id));
}

std::optional<std::uint64_t> GroupEngine::receive(const drag::SourceId& source,
                                                  std::uint32_t drag_id, std::uint32_t index,
                                                  const std::filesystem::path& folder,
                                                  const std::weak_ptr<drag::TransferSink>& sink) {
    const osdrop_object_ref item{
        .kind = OSDROP_OBJECT_DRAG, .object_id = drag_id, .item_index = index};
    const std::string destination = utf8_of(folder);
    std::uint64_t id = 0;
    transfers_.starting();
    const bool started = osdrop_mesh_receive(mesh_, source.data(), &item, destination.c_str(),
                                             UINT64_MAX, &id) == OSDROP_OK;
    const std::optional<std::uint64_t> transfer =
        started ? std::optional<std::uint64_t>(id) : std::nullopt;
    transfers_.started(transfer, sink);
    return transfer;
}

void GroupEngine::cancel(std::uint64_t transfer_id) {
    static_cast<void>(osdrop_mesh_cancel_transfer(mesh_, transfer_id));
}

void GroupEngine::close_all(bool sleeping) {
    static_cast<void>(osdrop_mesh_close_all(mesh_, sleeping ? 1 : 0));
    if (sleeping) {
        discovery_.withdraw();
    }
}

void GroupEngine::resume() {
    static_cast<void>(osdrop_mesh_resume(mesh_));
    std::optional<GroupIdBytes> group;
    {
        const std::scoped_lock lock(mutex_);
        group = group_;
        discovered_.clear();
    }
    advertise(group);
    events_.nearby_changed();
    browse();
}

} // namespace osdrop::win
