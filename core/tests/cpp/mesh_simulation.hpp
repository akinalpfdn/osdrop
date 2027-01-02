#pragma once

// A deterministic network of meshes for tests: a simulated clock, TCP connections that are
// reliable and ordered (delayed by `latency`, optionally limited in bandwidth each), input
// datagrams that can be lost and reordered, nodes that can freeze (power loss), and a capture of
// every byte on the wire. File work of the transfer engine runs between steps, on the test's
// thread, unless a node holds it back (a slow disk).

#include "clipboard/clipboard.hpp"
#include "control/control.hpp"
#include "crypto_test_support.hpp"
#include "group/group.hpp"
#include "layout/layout.hpp"
#include "mesh/mesh.hpp"
#include "transfer/service.hpp"
#include "window/shared_windows.hpp"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace osdrop::test {

using mesh::ConnectionId;
using mesh::DeviceId;
using std::chrono::milliseconds;

class SimulatedMeshNetwork;

/// Records everything a mesh reports.
class RecordingMeshObserver final : public mesh::MeshObserver {
public:
    mesh::TrustDecision trust = mesh::TrustDecision::Trusted;
    std::set<DeviceId> connected;
    std::vector<std::pair<DeviceId, std::optional<Error>>> disconnects;
    std::vector<std::pair<DeviceId, bool>> responsiveness;
    std::vector<std::pair<ConnectionId, std::uint32_t>> pairing_codes;
    std::vector<crypto::Key> paired;
    std::vector<std::pair<ConnectionId, Error>> pairing_failures;
    std::vector<std::pair<DeviceId, protocol::ControlMessage>> messages;
    std::vector<std::pair<DeviceId, protocol::PointerMotion>> motions;
    /// A fragment with its own copy of the payload, which a VideoFragment only refers to.
    struct Video {
        DeviceId device{};
        protocol::VideoFragment header;
        std::vector<std::uint8_t> payload;

        [[nodiscard]] protocol::VideoFragment fragment() const {
            protocol::VideoFragment whole = header;
            whole.payload = payload;
            return whole;
        }
    };
    std::vector<Video> videos;
    std::vector<std::pair<DeviceId, std::uint32_t>> transfers_opened;
    std::vector<std::pair<std::uint32_t, protocol::TransferMessage>> transfer_messages;
    std::vector<std::uint32_t> writable;
    std::vector<std::pair<std::uint32_t, std::optional<Error>>> transfers_closed;
    std::vector<std::string> logs;
    std::size_t connects = 0;

    mesh::TrustVerdict on_trust_query(const crypto::Key& /*key*/,
                                      const protocol::Hello& /*hello*/) override {
        return {.decision = trust};
    }
    void on_pairing_code(ConnectionId connection, std::uint32_t code, const crypto::Key& /*key*/,
                         const protocol::Hello& /*hello*/) override {
        pairing_codes.emplace_back(connection, code);
    }
    void on_paired(const crypto::Key& key, const protocol::Hello& /*hello*/) override {
        paired.push_back(key);
    }
    void on_pairing_failed(ConnectionId connection, Error reason) override {
        pairing_failures.emplace_back(connection, reason);
    }
    void on_peer_connected(const DeviceId& device, const crypto::Key& /*key*/,
                           const protocol::Hello& /*hello*/,
                           const protocol::Capabilities& /*capabilities*/) override {
        connected.insert(device);
        ++connects;
    }
    void on_peer_disconnected(const DeviceId& device, std::optional<Error> reason,
                              std::optional<protocol::ByeReason> /*bye*/) override {
        connected.erase(device);
        disconnects.emplace_back(device, reason);
    }
    void on_peer_capabilities(const DeviceId& /*device*/,
                              const protocol::Capabilities& /*capabilities*/) override {}
    void on_peer_responsive(const DeviceId& device, bool responsive) override {
        responsiveness.emplace_back(device, responsive);
    }
    void on_message(const DeviceId& device, const protocol::ControlMessage& message) override {
        messages.emplace_back(device, message);
    }
    void on_motion(const DeviceId& device, const protocol::PointerMotion& motion) override {
        motions.emplace_back(device, motion);
    }
    void on_window_motion(const DeviceId& /*device*/,
                          const protocol::WindowMotion& /*motion*/) override {}
    void on_video(const DeviceId& device, const protocol::VideoFragment& fragment) override {
        videos.push_back({.device = device,
                          .header = fragment,
                          .payload = {fragment.payload.begin(), fragment.payload.end()}});
    }
    void on_transfer_opened(const DeviceId& device, std::uint32_t stream_id) override {
        transfers_opened.emplace_back(device, stream_id);
    }
    void on_transfer_message(const DeviceId& /*device*/, std::uint32_t stream_id,
                             const protocol::TransferMessage& message) override {
        transfer_messages.emplace_back(stream_id, message);
    }
    void on_transfer_writable(const DeviceId& /*device*/, std::uint32_t stream_id) override {
        writable.push_back(stream_id);
    }
    void on_transfer_closed(const DeviceId& /*device*/, std::uint32_t stream_id,
                            std::optional<Error> reason) override {
        transfers_closed.emplace_back(stream_id, reason);
    }
    void on_stats(const DeviceId& /*device*/, const session::SessionStats& /*stats*/) override {}
    void on_log(mesh::LogLevel /*level*/, std::string_view message) override {
        logs.emplace_back(message);
    }
};

/// Records what the group layer reports to the platform.
/// The members of a group state, by device ID.
inline std::set<DeviceId> members_of(const group::GroupState& state) {
    std::set<DeviceId> members;
    for (const group::Member& member : state.roster.members()) {
        members.insert(member.device_id);
    }
    return members;
}

class RecordingGroupObserver final : public group::GroupObserver {
public:
    std::optional<group::GroupState> stored; ///< what the platform would have saved last
    std::vector<std::pair<ConnectionId, std::uint32_t>> codes;
    std::vector<std::pair<ConnectionId, Error>> failures;
    std::vector<std::optional<Error>> left;
    layout::Layout* layout = nullptr; ///< told about every change, as the platform glue does
    transfer::TransferService* transfers = nullptr; ///< as well
    clipboard::Clipboard* clipboard = nullptr;      ///< as well
    control::Control* control = nullptr;            ///< as well
    window::SharedWindows* windows = nullptr;       ///< as well

    void on_state_changed(const group::GroupState& state) override {
        stored = state;
        if (layout != nullptr) {
            layout->group_changed(state.group_id, members_of(state));
        }
        if (transfers != nullptr) {
            transfers->set_files_permitted(state.file_senders());
        }
        if (clipboard != nullptr) {
            clipboard->set_members(state.clipboard_members());
        }
        if (control != nullptr) {
            control->set_controllers(state.controllers());
            control->set_file_senders(state.file_senders());
        }
        if (windows != nullptr) {
            windows->set_window_sources(state.window_sources());
            windows->set_controllers(state.controllers());
        }
    }
    void on_pairing_code(ConnectionId connection, std::uint32_t code, const crypto::Key& /*key*/,
                         const protocol::Hello& /*hello*/) override {
        codes.emplace_back(connection, code);
    }
    void on_pairing_failed(ConnectionId connection, Error reason) override {
        failures.emplace_back(connection, reason);
    }
    void on_left_group(std::optional<Error> reason) override { left.push_back(reason); }
};

class RecordingWindowsObserver final : public window::SharedWindowsObserver {
public:
    struct Shown {
        protocol::WindowLook look;
        std::string app_name;
        std::map<std::uint32_t, std::vector<std::uint8_t>> frames;
    };
    std::map<window::ShownWindowId, Shown> shown;
    std::vector<std::pair<window::ShownWindowId, std::optional<protocol::WindowCloseReason>>>
        closed;
    std::vector<std::pair<std::uint32_t, std::optional<protocol::WindowReturnReason>>> returned;
    std::uint16_t returned_grab = 0;          ///< of the last one
    std::optional<std::uint16_t> opened_grab; ///< likewise
    std::vector<std::uint32_t> keyframes_needed;
    std::vector<control::Injection> inputs;
    std::vector<std::pair<bool, bool>> presences; ///< hovered, keyboard
    std::vector<protocol::CursorKind> cursors;

    void on_window_returned(std::uint32_t window_id,
                            std::optional<protocol::WindowReturnReason> reason,
                            std::uint16_t grab) override {
        returned.emplace_back(window_id, reason);
        returned_grab = grab;
    }
    void on_keyframe_needed(std::uint32_t window_id) override {
        keyframes_needed.push_back(window_id);
    }
    void on_window_presence(std::uint32_t /*window_id*/, bool hovered, bool keyboard) override {
        presences.emplace_back(hovered, keyboard);
    }
    void on_window_input(std::uint32_t /*window_id*/, const control::Injection& input) override {
        inputs.push_back(input);
    }
    void on_window_resize(std::uint32_t window_id, std::uint16_t width,
                          std::uint16_t height) override {
        resizes.push_back({.window_id = window_id, .width = width, .height = height});
    }
    std::vector<protocol::WindowResize> resizes;
    int updates = 0;
    void on_window_cursor(const window::ShownWindowId& /*id*/, protocol::CursorKind kind) override {
        cursors.push_back(kind);
    }
    std::vector<std::vector<std::uint8_t>> icons;
    void on_window_icon(const window::ShownWindowId& /*id*/,
                        std::span<const std::uint8_t> png) override {
        icons.emplace_back(png.begin(), png.end());
    }
    void on_window_opened(const window::ShownWindowId& id, const protocol::WindowLook& look,
                          const std::string& app_name, std::optional<std::uint16_t> grab) override {
        opened_grab = grab;
        shown[id] = {.look = look, .app_name = app_name, .frames = {}};
    }
    void on_window_updated(const window::ShownWindowId& id,
                           const protocol::WindowLook& look) override {
        ++updates;
        shown.at(id).look = look;
    }
    void on_window_closed(const window::ShownWindowId& id,
                          std::optional<protocol::WindowCloseReason> reason) override {
        shown.erase(id);
        closed.emplace_back(id, reason);
    }
    void on_window_frame(const window::ShownWindowId& id,
                         const media::CompletedFrame& frame) override {
        shown.at(id).frames[frame.frame_id].assign(frame.data.begin(), frame.data.end());
    }
};

/// Runs the transfer engine's file work when the network says so.
class ManualExecutor final : public transfer::TransferExecutor {
public:
    bool hold_files = false; ///< a disk that does not keep up

    void run_file_work(std::function<void()> work) override { files_.push_back(std::move(work)); }
    void run_on_mesh(std::function<void(TimePoint)> work) override {
        mesh_.push_back(std::move(work));
    }

    /// Runs what is queued, and what that queues, until nothing is left.
    void drain(mesh::Mesh& mesh, TimePoint now) {
        while ((!hold_files && !files_.empty()) || !mesh_.empty()) {
            while (!hold_files && !files_.empty()) {
                auto work = std::move(files_.front());
                files_.pop_front();
                work();
            }
            while (!mesh_.empty()) {
                auto work = std::move(mesh_.front());
                mesh_.pop_front();
                work(now);
                mesh.flush(now);
            }
        }
    }

    [[nodiscard]] std::size_t queued_files() const { return files_.size(); }

private:
    std::deque<std::function<void()>> files_;
    std::deque<std::function<void(TimePoint)>> mesh_;
};

class RecordingTransferObserver final : public transfer::TransferObserver {
public:
    std::vector<transfer::OfferReady> offers;
    std::vector<transfer::TransferProgress> progress;
    std::vector<transfer::TransferOutcome> finished;
    std::vector<transfer::ContentOutcome> contents;
    std::vector<transfer::SendProgress> sends;
    std::vector<transfer::TransferPlan> plans;
    std::vector<transfer::EntryWritten> written;

    void on_offer_ready(const transfer::OfferReady& ready) override { offers.push_back(ready); }
    void on_send_progress(const transfer::SendProgress& update) override {
        sends.push_back(update);
    }
    void on_transfer_progress(const transfer::TransferProgress& update) override {
        progress.push_back(update);
    }
    void on_transfer_finished(const transfer::TransferOutcome& outcome) override {
        finished.push_back(outcome);
    }
    void on_content_received(const transfer::ContentOutcome& outcome) override {
        contents.push_back(outcome);
    }
    void on_transfer_planned(const transfer::TransferPlan& plan) override { plans.push_back(plan); }
    void on_entry_written(const transfer::EntryWritten& update) override {
        written.push_back(update);
    }
};

class RecordingClipboardObserver final : public clipboard::ClipboardObserver {
public:
    std::vector<clipboard::RemoteClip> clips;

    void on_remote_clip(const clipboard::RemoteClip& clip) override { clips.push_back(clip); }
};

class RecordingControlObserver final : public control::ControlObserver {
public:
    struct Began {
        DeviceId device{};
        std::vector<control::HeldKey> release_here;
    };
    std::vector<Began> began;
    std::vector<control::CaptureEnded> ended;
    std::vector<std::optional<DeviceId>> controlled;
    std::vector<control::Injection> injected;
    std::vector<std::pair<DeviceId, control::LatencyStats>> latencies;
    std::vector<control::DragArrival> arrivals;
    std::vector<std::uint32_t> withdrawn;
    std::vector<std::pair<std::uint32_t, protocol::DragOutcome>> drag_ends;
    int wanted = 0;

    void on_capture_began(const DeviceId& device,
                          std::span<const control::HeldKey> release_here) override {
        began.push_back(
            {.device = device, .release_here = {release_here.begin(), release_here.end()}});
    }
    void on_capture_ended(const control::CaptureEnded& capture) override {
        ended.push_back(capture);
    }
    void on_controlled(const std::optional<DeviceId>& controller) override {
        controlled.push_back(controller);
    }
    void on_inject(const control::Injection& injection) override { injected.push_back(injection); }
    void on_input_latency(const DeviceId& controller, const control::LatencyStats& stats) override {
        latencies.emplace_back(controller, stats);
    }
    void on_drag_arrived(const control::DragArrival& arrival) override {
        arrivals.push_back(arrival);
    }
    void on_drag_withdrawn(std::uint32_t drag_id) override { withdrawn.push_back(drag_id); }
    void on_drag_ended(std::uint32_t drag_id, protocol::DragOutcome outcome) override {
        drag_ends.emplace_back(drag_id, outcome);
    }
    void on_drag_wanted() override { ++wanted; }
    std::vector<std::pair<control::DraggedWindow, DeviceId>> windows_taken;
    std::vector<bool> windows_held;
    void on_window_taken(const control::DraggedWindow& window, const DeviceId& target) override {
        windows_taken.emplace_back(window, target);
    }
    void on_window_held(bool held) override { windows_held.push_back(held); }
};

class RecordingLayoutObserver final : public layout::LayoutObserver {
public:
    std::optional<layout::LayoutState> stored; ///< what the platform would have saved last
    std::size_t changes = 0;

    void on_layout_changed(const layout::LayoutState& state) override {
        stored = state;
        ++changes;
    }
};

class SimulatedNode;

/// One end of a simulated TCP connection.
struct Endpoint {
    std::size_t node = 0;
    ConnectionId id = 0;
    bool operator<(const Endpoint& other) const {
        return std::pair(node, id) < std::pair(other.node, other.id);
    }
    bool operator==(const Endpoint&) const = default;
};

class SimulatedTransport final : public mesh::MeshTransport {
public:
    SimulatedTransport(SimulatedMeshNetwork& network, std::size_t node)
        : network_(&network), node_(node) {}

    void dial(ConnectionId id, const mesh::PeerAddress& address) override;
    void dial_peer_of(ConnectionId id, ConnectionId via, std::uint16_t port) override;
    void send(ConnectionId id, std::span<const std::uint8_t> bytes) override;
    void send_datagram(ConnectionId id, std::span<const std::uint8_t> datagram) override;
    std::uint16_t input_port(ConnectionId id) override {
        return static_cast<std::uint16_t>(40'000 + id);
    }
    void set_input_destination(ConnectionId /*id*/, std::uint16_t /*port*/) override {}
    void accept_input_source(ConnectionId /*id*/) override {}
    std::size_t queued_bytes(ConnectionId id) const override;
    void pause_reading(ConnectionId id, bool paused) override;
    void close(ConnectionId id) override;
    std::uint16_t listen_port() const override { return 49'152; }

private:
    SimulatedMeshNetwork* network_;
    std::size_t node_;
};

class SimulatedNode {
public:
    /// With a group state, a Group answers trust, a Layout keeps the arrangement, a
    /// TransferService moves files, a Clipboard shares copies and a Control moves the input,
    /// between the mesh and `observer`: mesh → group → layout → transfers → clipboard → control →
    /// windows → observer, as in the apps.
    SimulatedNode(SimulatedMeshNetwork& network, std::size_t index, mesh::MeshConfig config,
                  std::uint64_t seed, std::optional<group::GroupState> group_state = std::nullopt,
                  layout::LayoutState layout_state = {},
                  const transfer::TransferTunables& transfer_tunables = {},
                  const control::ControlTunables& control_tunables = {}, bool with_control = true)
        : random(seed), identity(key_pair(random)), transport(network, index),
          windows(group_state ? std::make_unique<window::SharedWindows>(config.platform,
                                                                        window::WindowTunables{},
                                                                        windows_observer, observer)
                              : nullptr),
          control(group_state && with_control
                      ? std::make_unique<control::Control>(crypto::device_id(identity.public_key()),
                                                           config.platform, control_tunables,
                                                           control_observer, layout_observer,
                                                           transfer_observer, *windows)
                      : nullptr),
          clipboard(group_state ? std::make_unique<clipboard::Clipboard>(
                                      crypto::device_id(identity.public_key()), clipboard_observer,
                                      transfers_after_clipboard(), after_clipboard())
                                : nullptr),
          transfers(group_state ? std::make_unique<transfer::TransferService>(
                                      transfer_tunables, executor, *clipboard, *clipboard)
                                : nullptr),
          layout(group_state ? std::make_unique<layout::Layout>(
                                   crypto::device_id(identity.public_key()),
                                   std::move(layout_state), layout_listener(), *transfers)
                             : nullptr),
          group(group_state ? std::make_unique<group::Group>(
                                  group::GroupConfig{.platform = config.platform,
                                                     .device_name = config.device_name},
                                  identity, *group_state, random, group_observer, *layout)
                            : nullptr),
          mesh(with_group(std::move(config), group_state), identity, random,
               group ? static_cast<mesh::MeshObserver&>(*group) : observer, transport),
          address{"node" + std::to_string(index), 49'152} {
        if (group) {
            group_observer.layout = layout.get();
            group_observer.transfers = transfers.get();
            group_observer.clipboard = clipboard.get();
            group_observer.control = control.get();
            group_observer.windows = windows.get();
            layout->group_changed(group_state->group_id, members_of(*group_state));
            transfers->set_files_permitted(group_state->file_senders());
            clipboard->set_members(group_state->clipboard_members());
            if (control) {
                control->set_controllers(group_state->controllers());
                control->set_file_senders(group_state->file_senders());
            }
            windows->set_window_sources(group_state->window_sources());
            windows->attach(mesh);
            transfers->attach(mesh);
            clipboard->attach(mesh, *transfers);
            layout->attach(mesh);
            if (control) {
                control->attach(mesh, *layout, *transfers);
            }
            group->attach(mesh);
        }
    }

    SeededRandom random;
    crypto::KeyPair identity;
    RecordingMeshObserver observer;
    RecordingGroupObserver group_observer;
    RecordingLayoutObserver layout_observer;
    ManualExecutor executor;
    RecordingTransferObserver transfer_observer;
    RecordingClipboardObserver clipboard_observer;
    RecordingControlObserver control_observer;
    RecordingWindowsObserver windows_observer;
    SimulatedTransport transport;
    std::unique_ptr<window::SharedWindows> windows;
    std::unique_ptr<control::Control> control;
    std::unique_ptr<clipboard::Clipboard> clipboard;
    std::unique_ptr<transfer::TransferService> transfers;
    std::unique_ptr<layout::Layout> layout;
    std::unique_ptr<group::Group> group;
    mesh::Mesh mesh;
    mesh::PeerAddress address;
    bool frozen = false; ///< power loss: processes and sends nothing
    std::size_t dials = 0;

private:
    mesh::MeshObserver& after_clipboard() {
        return control ? static_cast<mesh::MeshObserver&>(*control) : *windows;
    }
    transfer::TransferObserver& transfers_after_clipboard() {
        return control ? static_cast<transfer::TransferObserver&>(*control) : transfer_observer;
    }
    layout::LayoutObserver& layout_listener() {
        return control ? static_cast<layout::LayoutObserver&>(*control) : layout_observer;
    }
    static mesh::MeshConfig with_group(mesh::MeshConfig config,
                                       const std::optional<group::GroupState>& state) {
        if (state) {
            config.group_id = state->group_id;
        }
        return config;
    }
};

class SimulatedMeshNetwork {
public:
    Microseconds latency{500};
    double datagram_loss = 0.0;
    Microseconds datagram_jitter{0}; ///< extra random delay, which reorders datagrams
    /// When set, each direction of each TCP connection moves this many bytes per millisecond, and
    /// what has not been delivered yet counts as queued for writing.
    std::optional<double> bandwidth_bytes_per_ms;
    TimePoint now{std::chrono::seconds(1000)};
    std::vector<std::vector<std::uint8_t>> wire;  ///< every TCP write and datagram, in order
    transfer::TransferTunables transfer_tunables; ///< for nodes added from now on
    control::ControlTunables control_tunables;    ///< as well
    bool control_layer = true; ///< off: input messages reach `observer` like any other
    bool capture_wire = true;  ///< off for bulk transfers
    /// Sees every TCP write before it travels and may change it (tampering on the path).
    std::function<void(std::vector<std::uint8_t>&)> tamper;

    static mesh::MeshConfig config(const protocol::Id& group, std::string name) {
        mesh::MeshConfig config;
        config.device_name = std::move(name);
        config.group_id = group;
        config.capabilities =
            protocol::Capabilities{.features = protocol::kKnownFeatures, .max_transfer_streams = 4};
        return config;
    }

    SimulatedNode& add(const mesh::MeshConfig& node_config,
                       std::optional<group::GroupState> group_state = std::nullopt,
                       std::optional<std::uint64_t> seed = std::nullopt,
                       layout::LayoutState layout_state = {}) {
        const std::size_t index = nodes_.size();
        nodes_.push_back(std::make_unique<SimulatedNode>(
            *this, index, node_config, seed.value_or(7 + index), group_state,
            std::move(layout_state), transfer_tunables, control_tunables, control_layer));
        return *nodes_.back();
    }
    SimulatedNode& node(std::size_t index) { return *nodes_.at(index); }
    [[nodiscard]] std::size_t size() const { return nodes_.size(); }

    /// Every node discovers every other one with its group.
    void discover_all(const protocol::Id& group) {
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            for (std::size_t j = 0; j < nodes_.size(); ++j) {
                if (i != j) {
                    node(i).mesh.peer_discovered(node(j).mesh.device_id(), group, node(j).address,
                                                 now);
                }
            }
        }
    }

    void run_for(Microseconds duration) {
        const TimePoint end = now + duration;
        while (now < end) {
            step();
        }
    }

    /// Advances the clock by one millisecond: delivers what is due, then runs the timers of the
    /// nodes whose next wakeup has come (which also checks next_wakeup).
    void step() {
        now += milliseconds(1);
        std::stable_sort(queue_.begin(), queue_.end(),
                         [](const auto& a, const auto& b) { return a.at < b.at; });
        std::vector<Event> held;
        while (!queue_.empty() && queue_.front().at <= now) {
            Event event = std::move(queue_.front());
            queue_.pop_front();
            if (holds(event)) {
                held.push_back(std::move(event)); // TCP keeps retrying until the node is back
            } else {
                deliver(event);
            }
        }
        // Held events stay ahead of everything not yet due, so TCP data keeps its order.
        for (Event& event : held) {
            event.at = now;
        }
        queue_.insert(queue_.begin(), std::make_move_iterator(held.begin()),
                      std::make_move_iterator(held.end()));
        for (auto& simulated : nodes_) {
            if (!simulated->frozen && now >= simulated->mesh.next_wakeup()) {
                simulated->mesh.on_timer(now);
            }
        }
        for (auto& simulated : nodes_) {
            if (!simulated->frozen) {
                simulated->executor.drain(simulated->mesh, now);
            }
        }
    }

    /// Breaks one TCP connection: both ends see a network error.
    void break_connection(Endpoint end) {
        const auto it = links_.find(end);
        if (it == links_.end()) {
            return;
        }
        const Endpoint other = it->second;
        links_.erase(end);
        links_.erase(other);
        node(end.node).mesh.on_closed(end.id, Error::NetworkError, now);
        node(other.node).mesh.on_closed(other.id, Error::NetworkError, now);
    }

    /// The open TCP connections, as (lower end, higher end) pairs.
    [[nodiscard]] std::set<std::pair<Endpoint, Endpoint>> open_links() const {
        std::set<std::pair<Endpoint, Endpoint>> links;
        for (const auto& [from, to] : links_) {
            links.insert(std::min(from, to) == from ? std::pair(from, to) : std::pair(to, from));
        }
        return links;
    }

    /// Opens a raw TCP connection to `target` from outside any mesh (a forged client). Returns
    /// the client's handle; bytes the node sends back are discarded.
    std::size_t raw_connect(std::size_t target) {
        const auto id = node(target).mesh.on_accepted(now);
        if (!id) {
            return 0;
        }
        const std::size_t handle = next_raw_++;
        raw_[handle] = Endpoint{.node = target, .id = *id};
        raw_open_[handle] = true;
        links_[Endpoint{.node = kRaw, .id = handle}] = raw_[handle];
        links_[raw_[handle]] = Endpoint{.node = kRaw, .id = handle};
        return handle;
    }
    void raw_send(std::size_t handle, std::span<const std::uint8_t> bytes) {
        node(raw_.at(handle).node).mesh.on_bytes(raw_.at(handle).id, bytes, now);
    }
    [[nodiscard]] bool raw_open(std::size_t handle) const { return raw_open_.at(handle); }

    // --- From the transports ---

    void dial(std::size_t from, ConnectionId id, std::size_t to) {
        schedule({.at = now + latency,
                  .kind = Event::Kind::Accept,
                  .from = {from, id},
                  .target = {},
                  .to = to,
                  .bytes = {}});
    }

    /// Nothing listens there: the dial fails after a round trip (never inside the mesh's call).
    void dial_nowhere(std::size_t from, ConnectionId id) {
        schedule({.at = now + latency,
                  .kind = Event::Kind::DialFailed,
                  .from = {from, id},
                  .target = {},
                  .to = 0,
                  .bytes = {}});
    }

    [[nodiscard]] std::optional<std::size_t> node_at(const std::string& host) const {
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            if (nodes_[i]->address.host == host) {
                return i;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::size_t> remote_node(std::size_t node_index,
                                                         ConnectionId id) const {
        const auto it = links_.find(Endpoint{.node = node_index, .id = id});
        return it == links_.end() ? std::nullopt : std::optional(it->second.node);
    }

    void send(std::size_t from, ConnectionId id, std::span<const std::uint8_t> bytes) {
        if (node(from).frozen) {
            return;
        }
        const auto it = links_.find(Endpoint{.node = from, .id = id});
        if (it == links_.end()) {
            return;
        }
        if (capture_wire) {
            wire.emplace_back(bytes.begin(), bytes.end());
        }
        Event event{.at = {},
                    .kind = Event::Kind::Bytes,
                    .from = {from, id},
                    .target = it->second,
                    .bytes = {bytes.begin(), bytes.end()}};
        if (tamper) {
            tamper(event.bytes);
        }
        if (bandwidth_bytes_per_ms) {
            // Bytes leave one after another at the link's rate; until then they are queued.
            TimePoint& free = link_free_[event.from];
            const auto transmit = Microseconds{static_cast<std::int64_t>(
                static_cast<double>(bytes.size()) * 1000.0 / *bandwidth_bytes_per_ms)};
            free = std::max(free, now) + transmit;
            event.at = free;
            event.queued_size = bytes.size();
            queued_[event.from] += bytes.size();
        }
        enqueue_ordered(std::move(event));
    }

    /// A paused end receives nothing; what is sent to it waits (and counts as queued).
    void pause(std::size_t node_index, ConnectionId id, bool paused) {
        if (paused) {
            paused_.insert(Endpoint{.node = node_index, .id = id});
        } else {
            paused_.erase(Endpoint{.node = node_index, .id = id});
        }
    }

    [[nodiscard]] std::size_t queued(std::size_t node_index, ConnectionId id) const {
        const auto it = queued_.find(Endpoint{.node = node_index, .id = id});
        return it == queued_.end() ? 0 : it->second;
    }

    void send_datagram(std::size_t from, ConnectionId id, std::span<const std::uint8_t> bytes) {
        if (node(from).frozen) {
            return;
        }
        const auto it = links_.find(Endpoint{.node = from, .id = id});
        if (it == links_.end()) {
            return;
        }
        wire.emplace_back(bytes.begin(), bytes.end());
        if (draw() < datagram_loss) {
            return;
        }
        const auto jitter = Microseconds{
            static_cast<std::int64_t>(draw() * static_cast<double>(datagram_jitter.count()))};
        schedule({.at = now + latency + jitter,
                  .kind = Event::Kind::Datagram,
                  .from = {from, id},
                  .target = it->second,
                  .bytes = {bytes.begin(), bytes.end()}});
    }

    void close(std::size_t from, ConnectionId id) {
        const auto it = links_.find(Endpoint{.node = from, .id = id});
        if (it == links_.end()) {
            return;
        }
        const Endpoint target = it->second;
        links_.erase(it);
        enqueue_ordered({.at = {},
                         .kind = Event::Kind::Close,
                         .from = {from, id},
                         .target = target,
                         .to = 0,
                         .bytes = {}});
    }

private:
    static constexpr std::size_t kRaw = static_cast<std::size_t>(-1);

    struct Event {
        enum class Kind : std::uint8_t { Accept, DialFailed, Bytes, Datagram, Close };
        TimePoint at;
        Kind kind = Kind::Bytes;
        Endpoint from;
        Endpoint target;
        std::size_t to = 0; ///< Accept: the node dialled
        std::vector<std::uint8_t> bytes;
        std::size_t queued_size = 0; ///< counted in queued_ until delivered
    };

    double draw() {
        rng_ = rng_ * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>(rng_ >> 11U) / static_cast<double>(1ULL << 53U);
    }

    void schedule(Event event) { queue_.push_back(std::move(event)); }

    /// TCP data and closes for a frozen node or a paused end wait; datagrams for a frozen node
    /// are lost.
    [[nodiscard]] bool holds(const Event& event) const {
        return (event.kind == Event::Kind::Bytes || event.kind == Event::Kind::Close) &&
               event.target.node != kRaw &&
               (nodes_.at(event.target.node)->frozen || paused_.contains(event.target));
    }

    /// TCP: in order per direction of a connection.
    void enqueue_ordered(Event event) {
        TimePoint at = std::max(event.at, now) + latency;
        TimePoint& last = last_ordered_[event.from];
        at = std::max(at, last);
        last = at;
        event.at = at;
        queue_.push_back(std::move(event));
    }

    void deliver(const Event& event) {
        if (event.kind == Event::Kind::DialFailed) {
            node(event.from.node).mesh.on_closed(event.from.id, Error::NetworkError, now);
            return;
        }
        if (event.kind == Event::Kind::Accept) {
            SimulatedNode& dialler = node(event.from.node);
            SimulatedNode& target = node(event.to);
            if (target.frozen) {
                dialler.mesh.on_closed(event.from.id, Error::NetworkError, now);
                return;
            }
            const auto accepted = target.mesh.on_accepted(now);
            if (!accepted) {
                dialler.mesh.on_closed(event.from.id, Error::NetworkError, now);
                return;
            }
            const Endpoint server{.node = event.to, .id = *accepted};
            links_[event.from] = server;
            links_[server] = event.from;
            dialler.mesh.on_connected(event.from.id, now);
            return;
        }
        if (event.target.node == kRaw) {
            if (event.kind == Event::Kind::Close) {
                raw_open_[event.target.id] = false;
            }
            return;
        }
        SimulatedNode& target = node(event.target.node);
        if (target.frozen) {
            return;
        }
        switch (event.kind) {
        case Event::Kind::Bytes:
            target.mesh.on_bytes(event.target.id, event.bytes, now);
            if (event.queued_size > 0) {
                queued_[event.from] -= event.queued_size;
                if (!node(event.from.node).frozen) {
                    node(event.from.node).mesh.on_sent(event.from.id);
                }
            }
            break;
        case Event::Kind::Datagram: {
            std::vector<std::uint8_t> datagram = event.bytes;
            target.mesh.on_datagram(event.target.id, datagram, now);
            break;
        }
        case Event::Kind::Close:
            if (links_.erase(event.target) > 0) {
                target.mesh.on_closed(event.target.id, Error::ConnectionClosed, now);
            }
            break;
        case Event::Kind::Accept:
        case Event::Kind::DialFailed:
            break;
        }
    }

    std::vector<std::unique_ptr<SimulatedNode>> nodes_;
    std::deque<Event> queue_;
    std::map<Endpoint, Endpoint> links_;
    std::map<Endpoint, TimePoint> last_ordered_;
    std::map<Endpoint, TimePoint> link_free_;
    std::map<Endpoint, std::size_t> queued_;
    std::set<Endpoint> paused_;
    std::map<std::size_t, Endpoint> raw_;
    std::map<std::size_t, bool> raw_open_;
    std::size_t next_raw_ = 1;
    std::uint64_t rng_ = 0x5EED;
};

inline void SimulatedTransport::dial(ConnectionId id, const mesh::PeerAddress& address) {
    ++network_->node(node_).dials;
    const auto target = network_->node_at(address.host);
    if (!target) {
        network_->dial_nowhere(node_, id);
        return;
    }
    network_->dial(node_, id, *target);
}

inline void SimulatedTransport::dial_peer_of(ConnectionId id, ConnectionId via,
                                             std::uint16_t /*port*/) {
    const auto target = network_->remote_node(node_, via);
    if (!target) {
        network_->dial_nowhere(node_, id);
        return;
    }
    network_->dial(node_, id, *target);
}

inline void SimulatedTransport::send(ConnectionId id, std::span<const std::uint8_t> bytes) {
    network_->send(node_, id, bytes);
}

inline void SimulatedTransport::send_datagram(ConnectionId id,
                                              std::span<const std::uint8_t> datagram) {
    network_->send_datagram(node_, id, datagram);
}

inline void SimulatedTransport::pause_reading(ConnectionId id, bool paused) {
    network_->pause(node_, id, paused);
}

inline void SimulatedTransport::close(ConnectionId id) {
    network_->close(node_, id);
}

inline std::size_t SimulatedTransport::queued_bytes(ConnectionId id) const {
    return network_->queued(node_, id);
}

} // namespace osdrop::test
