// The Windows engine's group logic with fake DNS-SD and storage and real meshes on loopback: two
// computers find each other, pair into a group, store it and advertise it, and a restart keeps
// both the identity and the group.
#include <osdrop/win/group_engine.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using osdrop::win::DeviceIdBytes;
using osdrop::win::DiscoveredComputer;
using osdrop::win::GroupEngine;
using osdrop::win::StoredItem;
using Bytes = std::vector<std::uint8_t>;

osdrop_result fill(void* context, std::uint8_t* buffer, std::size_t length) {
    auto* state = static_cast<std::uint64_t*>(context);
    for (std::size_t i = 0; i < length; ++i) {
        *state = (*state * 6364136223846793005ULL) + 1442695040888963407ULL;
        buffer[i] = static_cast<std::uint8_t>(*state >> 33U); // NOLINT(*-pointer-arithmetic)
    }
    return OSDROP_OK;
}

class MemoryStore final : public osdrop::win::StateStore {
public:
    osdrop::win::Expected<std::optional<Bytes>, osdrop_result> load(StoredItem item) override {
        const std::scoped_lock lock(mutex_);
        if (const auto it = items_.find(item); it != items_.end()) {
            return std::optional<Bytes>(it->second);
        }
        return std::optional<Bytes>();
    }
    bool save(StoredItem item, std::span<const std::uint8_t> bytes) override {
        const std::scoped_lock lock(mutex_);
        items_[item] = Bytes(bytes.begin(), bytes.end());
        return true;
    }
    std::optional<Bytes> get(StoredItem item) {
        const std::scoped_lock lock(mutex_);
        const auto it = items_.find(item);
        return it == items_.end() ? std::nullopt : std::optional(it->second);
    }
    void put(StoredItem item, Bytes bytes) {
        const std::scoped_lock lock(mutex_);
        items_[item] = std::move(bytes);
    }

private:
    std::mutex mutex_;
    std::map<StoredItem, Bytes> items_;
};

class FakeDiscovery final : public osdrop::win::Discovery {
public:
    bool advertise(const osdrop_advertisement& advertisement, std::uint16_t port) override {
        const std::scoped_lock lock(mutex_);
        advertisements_.push_back(advertisement);
        port_ = port;
        return true;
    }
    void withdraw() override {
        const std::scoped_lock lock(mutex_);
        ++withdrawals_;
    }
    bool browse(Callbacks callbacks) override {
        const std::scoped_lock lock(mutex_);
        callbacks_ = std::move(callbacks);
        return true;
    }
    void stop() override {
        const std::scoped_lock lock(mutex_);
        callbacks_ = {};
    }

    /// What DNS-SD would report for this computer, as another computer resolves it.
    std::optional<DiscoveredComputer> resolved() {
        const std::scoped_lock lock(mutex_);
        if (advertisements_.empty()) {
            return std::nullopt;
        }
        return DiscoveredComputer{.label = "computer",
                                  .advertisement = advertisements_.back(),
                                  .address = "127.0.0.1",
                                  .port = port_};
    }
    void report(const DiscoveredComputer& computer) {
        Callbacks callbacks;
        {
            const std::scoped_lock lock(mutex_);
            callbacks = callbacks_;
        }
        if (callbacks.found) {
            callbacks.found(computer);
        }
    }
    std::size_t advertisement_count() {
        const std::scoped_lock lock(mutex_);
        return advertisements_.size();
    }
    std::size_t withdrawals() {
        const std::scoped_lock lock(mutex_);
        return withdrawals_;
    }
    std::optional<osdrop_advertisement> last() {
        const std::scoped_lock lock(mutex_);
        return advertisements_.empty() ? std::nullopt : std::optional(advertisements_.back());
    }

private:
    std::mutex mutex_;
    std::vector<osdrop_advertisement> advertisements_;
    std::size_t withdrawals_ = 0;
    std::uint16_t port_ = 0;
    Callbacks callbacks_;
};

class RecordingEvents final : public osdrop::win::EngineEvents {
public:
    void group_changed() override {
        change([&] { ++group_changes_; });
    }
    void nearby_changed() override {
        change([&] { ++nearby_changes_; });
    }
    void left_group(osdrop_result reason) override {
        change([&] { left_.push_back(reason); });
    }
    void pairing_code(std::uint64_t connection, std::uint32_t code,
                      const osdrop_peer& /*peer*/) override {
        change([&] { codes_.emplace_back(connection, code); });
    }
    void pairing_failed(std::uint64_t /*connection*/, osdrop_result /*reason*/) override {}
    void peer_connected(const osdrop_peer& /*peer*/, std::uint32_t features) override {
        change([&] {
            ++connected_;
            features_ = features;
        });
    }
    void peer_disconnected(const DeviceIdBytes& /*device*/, osdrop_result /*reason*/) override {}
    void peer_responsive(const DeviceIdBytes& /*device*/, bool /*responsive*/) override {}
    void stats(const DeviceIdBytes& /*device*/, const osdrop_session_stats& /*stats*/) override {}
    void log(osdrop_log_level /*level*/, const char* /*message*/) override {}
    void clipboard_notice(osdrop::win::ClipboardNotice /*notice*/, const DeviceIdBytes& /*device*/,
                          const std::string& /*name*/, std::uint64_t /*links_left_out*/) override {}
    void clipboard_fetch(const std::optional<osdrop::win::ClipboardFetch>& /*fetch*/) override {}
    void layout_changed() override {
        change([&] { ++layout_changes_; });
    }
    void controlled(const std::optional<DeviceIdBytes>& /*controller*/) override {}
    void inject(const osdrop_input& /*input*/) override {}
    void capture_began(const DeviceIdBytes& /*device*/,
                       const std::vector<osdrop_input>& /*release_here*/) override {}
    void capture_ended(const osdrop::win::CaptureEnd& /*end*/) override {}
    void drag_arrived(const osdrop::win::DragArrival& /*arrival*/) override {}
    void drag_withdrawn(std::uint32_t /*drag_id*/) override {}
    void drag_ended(std::uint32_t /*drag_id*/, osdrop_drag_outcome /*outcome*/) override {}
    void drag_wanted() override {}
    void transfer_progress(std::uint64_t /*transfer_id*/, std::uint64_t /*done*/,
                           std::uint64_t /*total*/) override {}
    void transfer_finished(std::uint64_t /*transfer_id*/, osdrop_result /*result*/,
                           std::uint64_t /*links_left_out*/,
                           std::span<const std::filesystem::path> /*items*/) override {}
    void send_progress(const osdrop::win::SendUpdate& /*update*/) override {}
    void sent_receiving(std::uint64_t /*transfer_id*/, const DeviceIdBytes& /*source*/,
                        const std::string& /*name*/, std::uint64_t /*size*/) override {}
    void send_finished(const DeviceIdBytes& /*device*/, std::uint64_t /*send_id*/,
                       osdrop_send_outcome /*outcome*/) override {}

    bool wait_for(const std::function<bool()>& condition) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(5), condition);
    }
    std::optional<std::pair<std::uint64_t, std::uint32_t>> code() {
        const std::scoped_lock lock(mutex_);
        return codes_.empty() ? std::nullopt : std::optional(codes_.back());
    }
    int connected() {
        const std::scoped_lock lock(mutex_);
        return connected_;
    }
    int connected_unlocked() const { return connected_; }
    std::uint32_t features() {
        const std::scoped_lock lock(mutex_);
        return features_;
    }
    std::size_t codes_unlocked() const { return codes_.size(); }
    int layout_changes_unlocked() const { return layout_changes_; }

private:
    template <typename Change>
    void change(Change&& apply) {
        {
            const std::scoped_lock lock(mutex_);
            apply();
        }
        changed_.notify_all();
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    int group_changes_ = 0;
    int nearby_changes_ = 0;
    int connected_ = 0;
    int layout_changes_ = 0;
    std::uint32_t features_ = 0;
    std::vector<osdrop_result> left_;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> codes_;
};

/// A clipboard thread that records what is written to the clipboard.
class ThreadHost final : public osdrop::win::ClipboardHost {
public:
    ThreadHost() : thread_([this] { run(); }) {}
    ~ThreadHost() override { stop(); }
    ThreadHost(const ThreadHost&) = delete;
    ThreadHost& operator=(const ThreadHost&) = delete;
    ThreadHost(ThreadHost&&) = delete;
    ThreadHost& operator=(ThreadHost&&) = delete;

    void post(std::function<void()> work) override {
        {
            const std::scoped_lock lock(mutex_);
            if (stopping_) {
                return;
            }
            queue_.push_back(std::move(work));
        }
        changed_.notify_all();
    }
    void write(const osdrop::win::ClipData& data) override {
        {
            const std::scoped_lock lock(mutex_);
            written_.push_back(data);
        }
        changed_.notify_all();
    }
    std::optional<std::string> make_staging_folder() override { return std::nullopt; }
    void clear_staging(const std::optional<std::string>& /*kept*/) override {}

    /// Ends the thread; work posted later is dropped. Before the engine goes.
    void stop() {
        {
            const std::scoped_lock lock(mutex_);
            stopping_ = true;
        }
        changed_.notify_all();
        if (thread_.joinable()) {
            thread_.join();
        }
    }
    std::optional<osdrop::win::ClipData> wait_for_write() {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, std::chrono::seconds(5), [&] { return !written_.empty(); });
        return written_.empty() ? std::nullopt : std::optional(written_.front());
    }

private:
    void run() {
        for (;;) {
            std::function<void()> work;
            {
                std::unique_lock lock(mutex_);
                changed_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
                if (stopping_) {
                    return;
                }
                work = std::move(queue_.front());
                queue_.pop_front();
            }
            work();
        }
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::function<void()>> queue_;
    std::vector<osdrop::win::ClipData> written_;
    bool stopping_ = false;
    std::thread thread_; // declared last: starts once the rest exists
};

/// One Windows computer with its own fakes.
struct Computer {
    explicit Computer(std::uint64_t seed, std::string name,
                      osdrop::win::ClipboardHost* clipboard_host = nullptr,
                      osdrop::win::WindowPresenter* window_presenter = nullptr,
                      osdrop::win::WindowSharer* window_sharer = nullptr)
        : random_state(seed), clipboard(clipboard_host), windows(window_presenter),
          sharer(window_sharer) {
        engine = start(std::move(name));
    }
    std::unique_ptr<GroupEngine> start(std::string name) {
        auto created = GroupEngine::create(
            {.device_name = std::move(name),
             .random = osdrop_random_source{.fill = fill, .context = &random_state},
             .clipboard = clipboard,
             .windows = windows,
             .sharer = sharer},
            store, discovery, events);
        EXPECT_TRUE(created.has_value());
        return created ? std::move(created.value()) : nullptr;
    }

    std::uint64_t random_state;
    osdrop::win::ClipboardHost* clipboard;
    osdrop::win::WindowPresenter* windows;
    osdrop::win::WindowSharer* sharer;
    MemoryStore store;
    FakeDiscovery discovery;
    RecordingEvents events;
    std::unique_ptr<GroupEngine> engine;
};

bool wait_until(const std::function<bool()>& condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!condition()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

TEST(GroupEngine, StartsWithANewIdentityAndAdvertisesIt) {
    Computer pc(1, "PC");
    ASSERT_NE(pc.engine, nullptr);
    const auto identity = pc.store.get(StoredItem::Identity);
    ASSERT_TRUE(identity.has_value());
    EXPECT_EQ(identity->size(), OSDROP_KEY_SIZE);
    const auto info = pc.engine->info();
    EXPECT_NE(info.listen_port, 0);
    EXPECT_FALSE(info.has_group);
    const auto advertised = pc.discovery.last();
    ASSERT_TRUE(advertised.has_value());
    EXPECT_EQ(advertised->platform, OSDROP_PLATFORM_WINDOWS);
    EXPECT_EQ(advertised->has_group, 0);
    EXPECT_EQ(std::string(advertised->name), "PC");
    EXPECT_EQ(pc.store.get(StoredItem::ListenPort)->size(), 2U);
}

TEST(GroupEngine, ASleepingPcWithdrawsItsAdvertisementAndAdvertisesAgainOnWaking) {
    Computer pc(1, "PC");
    ASSERT_NE(pc.engine, nullptr);
    const std::size_t advertised = pc.discovery.advertisement_count();

    pc.engine->close_all(false);
    EXPECT_EQ(pc.discovery.withdrawals(), 0U) << "quitting withdraws nothing itself";
    pc.engine->close_all(true);
    EXPECT_EQ(pc.discovery.withdrawals(), 1U);

    pc.engine->resume();
    EXPECT_EQ(pc.discovery.advertisement_count(), advertised + 1);
}

TEST(GroupEngine, TwoComputersFindEachOtherPairAndKeepTheGroup) {
    auto pc = std::make_unique<Computer>(2, "PC");
    Computer laptop(3, "Laptop");
    // Each one's DNS-SD reports the other.
    pc->discovery.report(*laptop.discovery.resolved());
    laptop.discovery.report(*pc->discovery.resolved());
    ASSERT_EQ(pc->engine->nearby().size(), 1U);
    EXPECT_EQ(pc->engine->nearby().front().name, "Laptop");

    const auto connection = pc->engine->pair(laptop.engine->info().device_id);
    ASSERT_TRUE(connection.has_value());
    ASSERT_TRUE(pc->events.wait_for([&] { return pc->events.codes_unlocked() > 0; }));
    ASSERT_TRUE(laptop.events.wait_for([&] { return laptop.events.codes_unlocked() > 0; }));
    EXPECT_EQ(pc->events.code()->second, laptop.events.code()->second);
    EXPECT_EQ(pc->engine->confirm_pairing(connection.value(), true), OSDROP_OK);
    EXPECT_EQ(laptop.engine->confirm_pairing(laptop.events.code()->first, true), OSDROP_OK);
    ASSERT_TRUE(pc->events.wait_for([&] { return pc->events.connected_unlocked() == 1; }));
    EXPECT_EQ(pc->events.features(), OSDROP_FEATURE_TAKES_CONTROL | OSDROP_FEATURE_CLIPBOARD |
                                         OSDROP_FEATURE_FILES | OSDROP_FEATURE_DRAG_SOURCE |
                                         OSDROP_FEATURE_DRAG_TARGET);
    ASSERT_TRUE(wait_until([&] {
        return pc->engine->info().has_group && laptop.engine->info().has_group &&
               pc->engine->members().value().size() == 2;
    }));
    EXPECT_EQ(pc->engine->info().group_id, laptop.engine->info().group_id);
    EXPECT_TRUE(pc->engine->nearby().empty()) << "members are not offered for pairing";
    EXPECT_EQ(pc->discovery.last()->has_group, 1) << "the group is advertised";
    ASSERT_TRUE(pc->store.get(StoredItem::GroupState).has_value());

    // A restart keeps the identity and the group.
    const auto device = pc->engine->info().device_id;
    const auto group = pc->engine->info().group_id;
    pc->engine.reset();
    pc->engine = pc->start("PC");
    ASSERT_NE(pc->engine, nullptr);
    EXPECT_EQ(pc->engine->info().device_id, device);
    EXPECT_TRUE(pc->engine->info().has_group);
    EXPECT_EQ(pc->engine->info().group_id, group);
}

TEST(GroupEngine, AComputerBlockedAtItsCodeIsListedAndNotOfferedUntilUnblocked) {
    Computer pc(6, "PC");
    Computer laptop(7, "Laptop");
    pc.discovery.report(*laptop.discovery.resolved());
    laptop.discovery.report(*pc.discovery.resolved());
    ASSERT_EQ(pc.engine->nearby().size(), 1U);

    const auto laptop_id = laptop.engine->info().device_id;
    ASSERT_TRUE(laptop.engine->pair(pc.engine->info().device_id).has_value());
    ASSERT_TRUE(pc.events.wait_for([&] { return pc.events.codes_unlocked() > 0; }));
    EXPECT_EQ(pc.engine->block(laptop_id), OSDROP_OK);
    const auto blocked = pc.engine->blocked();
    ASSERT_TRUE(blocked.has_value());
    ASSERT_EQ(blocked.value().size(), 1U);
    EXPECT_EQ(std::string(blocked.value().front().name), "Laptop");
    EXPECT_TRUE(pc.engine->nearby().empty()) << "a blocked computer is not offered";

    EXPECT_EQ(pc.engine->unblock(laptop_id), OSDROP_OK);
    EXPECT_TRUE(pc.engine->blocked().value().empty());
    EXPECT_EQ(pc.engine->nearby().size(), 1U);
    EXPECT_EQ(pc.engine->unblock(laptop_id), OSDROP_ERROR_INVALID_ARGUMENT);
}

TEST(GroupEngine, StoredStatesAreCheckedBeforeStarting) {
    {
        Computer damaged_layout(4, "PC");
        damaged_layout.engine.reset();
        damaged_layout.store.put(StoredItem::LayoutState, {0xFF, 0xFF});
        damaged_layout.engine = damaged_layout.start("PC");
        EXPECT_NE(damaged_layout.engine, nullptr) << "a damaged arrangement starts over";
    }
    MemoryStore store;
    FakeDiscovery discovery;
    RecordingEvents events;
    std::uint64_t random = 5;
    store.put(StoredItem::GroupState, {'O', 'D', 'G', 'S', 4});
    const auto newer = GroupEngine::create(
        {.device_name = "PC", .random = osdrop_random_source{.fill = fill, .context = &random}},
        store, discovery, events);
    ASSERT_FALSE(newer.has_value());
    EXPECT_EQ(newer.error(), OSDROP_ERROR_UNSUPPORTED_VERSION);
    EXPECT_EQ(store.get(StoredItem::GroupState)->size(), 5U) << "kept, not overwritten";

    store.put(StoredItem::GroupState, {});
    store.put(StoredItem::Identity, {1, 2, 3});
    const auto damaged = GroupEngine::create(
        {.device_name = "PC", .random = osdrop_random_source{.fill = fill, .context = &random}},
        store, discovery, events);
    ASSERT_FALSE(damaged.has_value());
    EXPECT_EQ(damaged.error(), OSDROP_ERROR_INVALID_KEY);
}

TEST(GroupEngine, ACopyOnOnePcIsWrittenToAnothersClipboard) {
    ThreadHost pc_clipboard;
    ThreadHost laptop_clipboard;
    {
        Computer pc(4, "PC", &pc_clipboard);
        Computer laptop(5, "Laptop", &laptop_clipboard);
        pc.discovery.report(*laptop.discovery.resolved());
        laptop.discovery.report(*pc.discovery.resolved());
        const auto connection = pc.engine->pair(laptop.engine->info().device_id);
        ASSERT_TRUE(connection.has_value());
        ASSERT_TRUE(laptop.events.wait_for([&] { return laptop.events.codes_unlocked() > 0; }));
        ASSERT_TRUE(pc.events.wait_for([&] { return pc.events.codes_unlocked() > 0; }));
        EXPECT_EQ(pc.engine->confirm_pairing(connection.value(), true), OSDROP_OK);
        EXPECT_EQ(laptop.engine->confirm_pairing(laptop.events.code()->first, true), OSDROP_OK);
        ASSERT_TRUE(pc.events.wait_for([&] { return pc.events.connected_unlocked() == 1; }));
        ASSERT_TRUE(
            laptop.events.wait_for([&] { return laptop.events.connected_unlocked() == 1; }));

        const std::string text = "copied on the PC";
        pc_clipboard.post([&] {
            pc.engine->clipboard()->copied({.contents = {{.format = OSDROP_CLIPBOARD_TEXT,
                                                          .bytes = {text.begin(), text.end()}}},
                                            .files = {}});
        });
        const auto written = laptop_clipboard.wait_for_write();
        ASSERT_TRUE(written.has_value());
        ASSERT_EQ(written->contents.size(), 1U);
        EXPECT_EQ(written->contents[0].format, OSDROP_CLIPBOARD_TEXT);
        EXPECT_EQ(std::string(written->contents[0].bytes.begin(), written->contents[0].bytes.end()),
                  text);
        // The clipboard threads stop before the engines go.
        pc_clipboard.stop();
        laptop_clipboard.stop();
    }
}

/// Notes what it is told, as text.
class Notes {
public:
    void add(std::string note) {
        {
            const std::scoped_lock lock(mutex_);
            notes_.push_back(std::move(note));
        }
        changed_.notify_all();
    }
    /// Waits until `note` came; the test names what is missing otherwise.
    ::testing::AssertionResult has(const std::string& note) {
        std::unique_lock lock(mutex_);
        if (changed_.wait_for(lock, std::chrono::seconds(5),
                              [&] { return std::ranges::count(notes_, note) > 0; })) {
            return ::testing::AssertionSuccess();
        }
        auto result = ::testing::AssertionFailure() << "no \"" << note << "\" among:";
        for (const std::string& other : notes_) {
            result << "\n  " << other;
        }
        return result;
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::string> notes_;
};

DeviceIdBytes owner_id(const osdrop_mesh* mesh) {
    DeviceIdBytes id{};
    EXPECT_EQ(osdrop_mesh_device_id(mesh, id.data()), OSDROP_OK);
    return id;
}

class NotingPresenter final : public osdrop::win::WindowPresenter {
public:
    Notes notes;
    std::atomic<std::uint32_t> last_id{0};

    void opened(const osdrop::win::ShownWindow& window, const osdrop::win::ShownLook& look,
                const std::string& app_name, std::optional<std::uint16_t> grab) override {
        last_id = window.id;
        notes.add("opened " + app_name + ": " + text_of(look) +
                  (grab ? " held at " + std::to_string(*grab) : ""));
    }
    void taken(const osdrop::win::ShownWindow& window) override {
        notes.add("taken " + std::to_string(window.id));
    }
    void updated(const osdrop::win::ShownWindow& /*window*/,
                 const osdrop::win::ShownLook& look) override {
        notes.add("updated " + text_of(look));
    }
    void closed(const osdrop::win::ShownWindow& /*window*/) override { notes.add("closed"); }
    void cursor(const osdrop::win::ShownWindow& /*window*/, osdrop_cursor_kind kind) override {
        notes.add("cursor " + std::to_string(kind));
    }
    void frame(const osdrop::win::ShownWindow& /*window*/, std::span<const std::uint8_t> annexb,
               bool keyframe) override {
        notes.add((keyframe ? "keyframe " : "frame ") + std::to_string(annexb.size()));
    }

private:
    static std::string text_of(const osdrop::win::ShownLook& look) {
        return look.title + " " + std::to_string(look.pixel_width) + "x" +
               std::to_string(look.pixel_height) + " " + std::to_string(look.scale_percent) + "%";
    }
};

/// Another computer, as its own app uses core: it shares windows.
class WindowOwner {
public:
    explicit WindowOwner(std::uint64_t seed) : random_state_(seed) {
        const osdrop_random_source random{.fill = fill, .context = &random_state_};
        std::array<std::uint8_t, OSDROP_KEY_SIZE> secret{};
        std::array<std::uint8_t, OSDROP_KEY_SIZE> key{};
        EXPECT_EQ(osdrop_identity_generate(&random, secret.data(), key.data()), OSDROP_OK);
        osdrop_mesh_config config{};
        config.secret_key = secret.data();
        config.device_name = "Mac";
        config.platform = OSDROP_PLATFORM_MACOS;
        config.max_transfer_streams = 1;
        osdrop_mesh_callbacks callbacks{};
        callbacks.context = this;
        callbacks.pairing_code = [](void* context, std::uint64_t connection, std::uint32_t,
                                    const osdrop_peer*) {
            self(context).connection_ = connection;
            self(context).notes.add("code");
        };
        callbacks.peer_connected = [](void* context, const osdrop_peer*, std::uint32_t features) {
            self(context).notes.add((features & OSDROP_FEATURE_WINDOWS) != 0
                                        ? "connected, shows windows"
                                        : "connected");
        };
        callbacks.window_returned = [](void* context, std::uint32_t, std::uint8_t reason,
                                       std::uint16_t grab) {
            self(context).notes.add("returned " + std::to_string(reason) + " held at " +
                                    std::to_string(grab));
        };
        callbacks.window_keyframe_needed = [](void* context, std::uint32_t) {
            self(context).notes.add("keyframe needed");
        };
        callbacks.window_presence = [](void* context, std::uint32_t, std::uint8_t hovered,
                                       std::uint8_t keyboard) {
            self(context).notes.add("presence " + std::to_string(hovered) +
                                    std::to_string(keyboard));
        };
        callbacks.window_resize = [](void* context, std::uint32_t, std::uint16_t width,
                                     std::uint16_t height) {
            self(context).notes.add("resize " + std::to_string(width) + "x" +
                                    std::to_string(height));
        };
        callbacks.window_input = [](void* context, std::uint32_t, const osdrop_input* input) {
            self(context).notes.add("input " + std::to_string(input->kind) + " at " +
                                    std::to_string(input->x) + "," + std::to_string(input->y));
        };
        EXPECT_EQ(osdrop_mesh_create(&config, &random, &callbacks, &mesh_), OSDROP_OK);
    }
    ~WindowOwner() { osdrop_mesh_destroy(mesh_); }
    WindowOwner(const WindowOwner&) = delete;
    WindowOwner& operator=(const WindowOwner&) = delete;
    WindowOwner(WindowOwner&&) = delete;
    WindowOwner& operator=(WindowOwner&&) = delete;

    void pair_with(Computer& pc) {
        std::uint64_t connection = 0;
        ASSERT_EQ(osdrop_mesh_pair(mesh_, "127.0.0.1", pc.engine->info().listen_port, &connection),
                  OSDROP_OK);
        ASSERT_TRUE(notes.has("code"));
        ASSERT_TRUE(pc.events.wait_for([&] { return pc.events.codes_unlocked() > 0; }));
        ASSERT_EQ(osdrop_mesh_confirm_pairing(mesh_, connection_, 1), OSDROP_OK);
        ASSERT_EQ(pc.engine->confirm_pairing(pc.events.code()->first, true), OSDROP_OK);
        ASSERT_TRUE(notes.has("connected, shows windows"));
    }
    [[nodiscard]] osdrop_mesh* mesh() const { return mesh_; }

    Notes notes;

private:
    static WindowOwner& self(void* context) { return *static_cast<WindowOwner*>(context); }

    std::uint64_t random_state_;
    std::atomic<std::uint64_t> connection_{0};
    osdrop_mesh* mesh_ = nullptr;
};

TEST(GroupEngine, ShowsAWindowOfAnotherComputerAndSendsItsInputBack) {
    NotingPresenter presenter;
    Computer pc(8, "PC", nullptr, &presenter);
    WindowOwner mac(9);
    ASSERT_NO_FATAL_FAILURE(mac.pair_with(pc));

    osdrop_window_look look{
        .pixel_width = 1800, .pixel_height = 1200, .scale_percent = 200, .title = "notes.txt"};
    std::uint32_t id = 0;
    const std::uint16_t grab = 300;
    const auto device = pc.engine->info().device_id;
    ASSERT_TRUE(wait_until([&] {
        return osdrop_mesh_share_window(mac.mesh(), device.data(), &look, "TextEdit", &grab, &id) ==
               OSDROP_OK;
    }));
    EXPECT_TRUE(presenter.notes.has("opened TextEdit: notes.txt 1800x1200 200% held at 300"));
    look.title = "";
    look.pixel_width = 1000;
    EXPECT_EQ(osdrop_mesh_update_window(mac.mesh(), id, &look), OSDROP_OK);
    EXPECT_TRUE(presenter.notes.has("updated  1000x1200 200%"));
    EXPECT_EQ(osdrop_mesh_set_window_cursor(mac.mesh(), id, OSDROP_CURSOR_TEXT), OSDROP_OK);
    EXPECT_TRUE(presenter.notes.has("cursor 2"));

    const Bytes picture(5000, 0x5A);
    osdrop_video_frame frame{};
    frame.data = picture.data();
    frame.size = picture.size();
    frame.keyframe = 1;
    EXPECT_EQ(osdrop_mesh_send_window_frame(mac.mesh(), id, &frame), OSDROP_OK);
    EXPECT_TRUE(presenter.notes.has("keyframe 5000"));

    const osdrop::win::ShownWindow window{.owner = owner_id(mac.mesh()), .id = presenter.last_id};
    pc.engine->set_window_presence(window,
                                   {.hovered = 1, .keyboard = 1, .modifiers = 0, .caps_lock = 0});
    EXPECT_TRUE(mac.notes.has("presence 11"));
    osdrop_input press{};
    press.kind = OSDROP_INPUT_BUTTON;
    press.action = 1;
    press.click_count = 1;
    press.x = 160;
    press.y = 320;
    pc.engine->window_input(window, press);
    EXPECT_TRUE(mac.notes.has("input " + std::to_string(OSDROP_INPUT_BUTTON) + " at 160,320"));
    pc.engine->resize_window(window, 960, 1009);
    EXPECT_TRUE(mac.notes.has("resize 960x1009"));
    pc.engine->request_window_keyframe(window);
    EXPECT_TRUE(mac.notes.has("keyframe needed"));
    pc.engine->window_drag_started(window);
    pc.engine->window_drag_stopped();
    EXPECT_FALSE(pc.engine->window_placed(0, 0)) << "no cursor brought it here";
    pc.engine->return_window(window, OSDROP_WINDOW_DRAGGED, 450);
    EXPECT_TRUE(
        mac.notes.has("returned " + std::to_string(OSDROP_WINDOW_DRAGGED) + " held at 450"));
}

class NotingSharer final : public osdrop::win::WindowSharer {
public:
    Notes notes;

    void returned(std::uint32_t id, std::uint8_t reason, std::uint16_t grab) override {
        add(id, "returned " + std::to_string(reason) + " held at " + std::to_string(grab));
    }
    void keyframe_needed(std::uint32_t id) override { add(id, "keyframe needed"); }
    void presence(std::uint32_t id, bool hovered, bool keyboard) override {
        add(id, std::string("presence ") + (hovered ? "1" : "0") + (keyboard ? "1" : "0"));
    }
    void input(std::uint32_t id, const osdrop_input& input) override {
        add(id, "input " + std::to_string(input.kind) + " at " + std::to_string(input.x) + "," +
                    std::to_string(input.y));
    }
    void resize(std::uint32_t id, std::uint16_t width, std::uint16_t height) override {
        add(id, "resize " + std::to_string(width) + "x" + std::to_string(height));
    }

private:
    void add(std::uint32_t id, const std::string& what) {
        notes.add(std::to_string(id) + ": " + what);
    }
};

/// Two computers of one group, connected.
void pair(Computer& one, Computer& other) {
    one.discovery.report(*other.discovery.resolved());
    other.discovery.report(*one.discovery.resolved());
    const auto connection = one.engine->pair(other.engine->info().device_id);
    ASSERT_TRUE(connection.has_value());
    ASSERT_TRUE(other.events.wait_for([&] { return other.events.codes_unlocked() > 0; }));
    ASSERT_TRUE(one.events.wait_for([&] { return one.events.codes_unlocked() > 0; }));
    EXPECT_EQ(one.engine->confirm_pairing(connection.value(), true), OSDROP_OK);
    EXPECT_EQ(other.engine->confirm_pairing(other.events.code()->first, true), OSDROP_OK);
    ASSERT_TRUE(one.events.wait_for([&] { return one.events.connected_unlocked() == 1; }));
}

TEST(GroupEngine, SharesAWindowOfThisPcAndHearsWhatTheOtherComputerDoesWithIt) {
    NotingSharer sharer;
    NotingPresenter presenter;
    Computer pc(8, "PC", nullptr, nullptr, &sharer);
    Computer viewer(9, "Viewer", nullptr, &presenter);
    ASSERT_NO_FATAL_FAILURE(pair(pc, viewer));

    osdrop::win::SharedLook look{.pixel_width = 1800,
                                 .pixel_height = 1200,
                                 .scale_percent = 200,
                                 .title = "notes\x07.txt " + std::string(300, 'x')};
    const auto device = viewer.engine->info().device_id;
    std::uint32_t id = 0;
    ASSERT_TRUE(wait_until([&] {
        const auto shared = pc.engine->share_window(device, look, "Notepad\n", 300);
        id = shared ? shared.value() : 0;
        return shared.has_value();
    }));
    EXPECT_TRUE(presenter.notes.has("opened Notepad: notes.txt " + std::string(245, 'x') +
                                    " 1800x1200 200% held at 300"))
        << "cleaned and cut, so core takes them";
    look.title = "other";
    look.pixel_height = 1000;
    pc.engine->update_window(id, look);
    EXPECT_TRUE(presenter.notes.has("updated other 1800x1000 200%"));
    pc.engine->set_window_cursor(id, OSDROP_CURSOR_TEXT);
    EXPECT_TRUE(presenter.notes.has("cursor 2"));
    pc.engine->send_window_frame(id, Bytes(5000, 0x5A), true, 1);
    EXPECT_TRUE(presenter.notes.has("keyframe 5000"));

    const std::string shared = std::to_string(id) + ": ";
    const osdrop::win::ShownWindow window{.owner = pc.engine->info().device_id,
                                          .id = presenter.last_id};
    viewer.engine->request_window_keyframe(window);
    EXPECT_TRUE(sharer.notes.has(shared + "keyframe needed"));
    viewer.engine->set_window_presence(
        window, {.hovered = 1, .keyboard = 0, .modifiers = 0, .caps_lock = 0});
    EXPECT_TRUE(sharer.notes.has(shared + "presence 10"));
    osdrop_input press{};
    press.kind = OSDROP_INPUT_BUTTON;
    press.action = 1;
    press.click_count = 1;
    press.x = 160;
    press.y = 320;
    viewer.engine->window_input(window, press);
    EXPECT_TRUE(
        sharer.notes.has(shared + "input " + std::to_string(OSDROP_INPUT_BUTTON) + " at 160,320"));
    viewer.engine->resize_window(window, 960, 1009);
    EXPECT_TRUE(sharer.notes.has(shared + "resize 960x1009"));
    viewer.engine->return_window(window, OSDROP_WINDOW_CLOSED_BY_USER, 0);
    EXPECT_TRUE(sharer.notes.has(shared + "returned 1 held at 0"));

    const auto again = pc.engine->share_window(device, look, "Notepad", std::nullopt);
    ASSERT_TRUE(again.has_value());
    EXPECT_TRUE(presenter.notes.has("opened Notepad: other 1800x1000 200%"));
    pc.engine->close_window(again.value(), OSDROP_WINDOW_BROUGHT_BACK);
    EXPECT_TRUE(presenter.notes.has("closed"));
}

TEST(GroupEngine, SharesNoWindowWithAComputerThatShowsNone) {
    NotingSharer sharer;
    Computer pc(8, "PC", nullptr, nullptr, &sharer);
    Computer viewer(9, "Viewer");
    const osdrop::win::SharedLook look{
        .pixel_width = 800, .pixel_height = 600, .scale_percent = 100, .title = "a"};
    const auto device = viewer.engine->info().device_id;
    EXPECT_EQ(pc.engine->share_window(device, look, "a", std::nullopt).error(),
              OSDROP_ERROR_INVALID_STATE)
        << "not connected";
    ASSERT_NO_FATAL_FAILURE(pair(pc, viewer));
    EXPECT_EQ(pc.engine->share_window(device, look, "a", std::nullopt).error(),
              OSDROP_ERROR_NOT_PERMITTED);
}

osdrop_monitor one_monitor(std::uint8_t key) {
    constexpr std::int32_t kSixteenths = 16;
    osdrop_monitor monitor{};
    monitor.key[0] = key;
    monitor.frame = {.x = 0, .y = 0, .width = 1920 * kSixteenths, .height = 1080 * kSixteenths};
    monitor.native = monitor.frame;
    monitor.pixel_width = 1920;
    monitor.pixel_height = 1080;
    monitor.primary = 1;
    return monitor;
}

TEST(GroupEngine, MembersShareTheArrangementAndTakePermissionsAndInputSettings) {
    Computer pc(8, "PC");
    Computer laptop(9, "Laptop");
    ASSERT_NO_FATAL_FAILURE(pair(pc, laptop));

    const osdrop_monitor pc_monitor = one_monitor(1);
    const osdrop_monitor laptop_monitor = one_monitor(2);
    EXPECT_EQ(pc.engine->set_screens(std::span(&pc_monitor, 1)), OSDROP_OK);
    EXPECT_EQ(laptop.engine->set_screens(std::span(&laptop_monitor, 1)), OSDROP_OK);
    ASSERT_TRUE(wait_until([&] {
        const auto layout = pc.engine->layout();
        return layout && layout.value().size() == 2;
    }));
    EXPECT_TRUE(pc.events.wait_for([&] { return pc.events.layout_changes_unlocked() > 0; }));

    const auto laptop_id = laptop.engine->info().device_id;
    EXPECT_EQ(pc.engine->set_permissions(laptop_id, {.control = 1, .files = 0, .clipboard = 1}),
              OSDROP_OK);
    const auto members = pc.engine->members();
    ASSERT_TRUE(members.has_value());
    const auto member = std::ranges::find_if(members.value(), [&](const osdrop_member& entry) {
        return std::ranges::equal(entry.device_id, laptop_id);
    });
    ASSERT_NE(member, members.value().end());
    EXPECT_EQ(member->permissions.files, 0);
    EXPECT_EQ(member->permissions.control, 1);

    EXPECT_EQ(pc.engine->set_input_settings(
                  {.modifier_mapping = 1, .immediate = 1, .crossing_modifiers = 0, .push_ms = 0}),
              OSDROP_OK);
    EXPECT_EQ(pc.engine->set_pointer_speed(laptop_id, 2000), OSDROP_OK);
    EXPECT_NE(pc.engine->set_pointer_speed(laptop_id, 100), OSDROP_OK) << "below 250";
}

} // namespace
