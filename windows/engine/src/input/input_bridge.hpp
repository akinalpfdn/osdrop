#pragma once

// The engine's link to OsdropInput (DEVPLAN Phases 3 and 11). While a member is connected, this
// PC's own input is watched and handed to core, which decides crossings; while the cursor is on
// another computer, the input is captured here and still goes to core, confirmed by a heartbeat so
// a hung engine never keeps it. Input another computer sends is injected through the same pipe.
// Requests go out from a thread of the bridge's own, so core's thread never waits on the pipe;
// reports come in on the pipe's reader thread and go straight to core. While OsdropInput cannot be
// reached (the service is not installed, or not running yet) or turns this Osdrop away (it serves
// a copy in another folder), this PC tells the others it cannot be controlled, and tries again:
// every few seconds, and after a refusal from 2 s up to 30 s. Someone using this PC's own mouse
// or keyboard during control takes it back, and a cursor moved by something else here is
// reported, so the controller's cursor follows.

#include <osdrop/osdrop.h>
#include <osdrop/sys/input_client.hpp>
#include <osdrop/win/cursor_reload.hpp>
#include <osdrop/win/forwarder.hpp>
#include <osdrop/win/group_engine.hpp>
#include <osdrop/win/injection.hpp>
#include <osdrop/win/screens.hpp>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <variant>
#include <vector>

namespace osdrop::engine {

class InputBridge {
public:
    /// What the shell shows; called on the bridge's threads, so they must return quickly.
    struct Listener {
        /// Whether OsdropInput took this Osdrop; while not, `turned_away` is
        /// osdrop_engine_input_state.turned_away.
        std::function<void(bool reachable, std::uint8_t turned_away)> reachable;
        std::function<void(bool locked)> locked;      ///< "lock input here"
        std::function<void(const char* message)> log; ///< a line for the shell's log
        /// Before the cursor is parked at `park` for a capture; returns once ready for it.
        std::function<void(POINT park)> parking;
        /// Someone uses this PC's own mouse or keyboard here, and it is not captured.
        std::function<void()> used_locally;
        /// A drag that came home could not be pressed here: the hand let go first, or
        /// OsdropInput cannot be reached.
        std::function<void()> drag_unpressed;
    };

    InputBridge(win::GroupEngine& group, Listener listener);
    ~InputBridge();
    InputBridge(const InputBridge&) = delete;
    InputBridge& operator=(const InputBridge&) = delete;
    InputBridge(InputBridge&&) = delete;
    InputBridge& operator=(InputBridge&&) = delete;

    // From core's thread; they only queue.
    /// When control ends, core's releases go out first; a left button core left down (a drag
    /// of this PC parked at the edge) stays down until release_drag().
    void controlled(bool controlled);
    void inject(const osdrop_input& input);
    void capture_began(const std::vector<osdrop_input>& release_here);
    void capture_ended(const win::CaptureEnd& end);

    /// Whether a member is connected: this PC's input is watched only then. Any thread.
    void set_watching(bool watching);
    /// This PC's monitors, which a watched cursor stays on. Any thread.
    void set_monitors(std::vector<win::PhysicalMonitor> monitors);
    /// "Lock input here", from the shell or the lock hotkey. Any thread.
    void set_locked(bool locked);
    /// Whether a rectangle an application holds the cursor in (a game) keeps it from crossing.
    /// Any thread.
    void set_respects_clip(bool respects);
    /// The user's chords (a valid pair), sent to OsdropInput now and after every reconnect. Any
    /// thread.
    void set_chords(const win::input::Chord& return_home, const win::input::Chord& lock_input);

    /// Releases the left button where the cursor is, in any state: this PC's drag that waits at
    /// the edge for its outcome ends there (DEVPLAN Phase 14). Any thread.
    void release_drag();
    /// The press that starts a drag arriving here (DEVPLAN Phase 14). While another computer
    /// controls this PC it is injected like the controller's input; otherwise the drag came home
    /// with this PC's own hand, and OsdropInput presses it only while that hand holds the button.
    /// Any thread.
    void press_for_drag(const osdrop_input& press);
    /// Input another computer sends for a window this PC shares with it (DEVPLAN Phase 26), also
    /// while this PC's own input is captured: its user may use the window from there. False while
    /// another computer controls this PC or OsdropInput cannot be reached. Any thread.
    [[nodiscard]] bool borrow();
    void inject_borrowed(const osdrop_input& input);
    /// Releases what it holds down where the cursor is, then moves the cursor to `cursor`, unless
    /// this PC's own cursor came home meanwhile.
    void give_back(std::optional<win::Pixel> cursor);

    /// Connects to OsdropInput again now, without waiting out a refusal's delay: the shell
    /// repaired the service. Any thread.
    void reconnect();

    /// Ends the bridge's thread; what arrives later is dropped. Before the group engine goes.
    void stop();

private:
    using Clock = std::chrono::steady_clock;
    struct Began {
        std::vector<osdrop_input> release_here;
    };
    using CaptureChange = std::variant<Began, win::CaptureEnd>;
    using Chords = win::input::SetChords;
    struct Borrow {};
    struct GiveBack {
        std::optional<win::Pixel> cursor;
    };
    using Borrowed = std::variant<Borrow, osdrop_input, GiveBack>;

    struct Work {
        std::vector<osdrop_input> inputs;
        std::optional<bool> control;
        std::vector<CaptureChange> captures;
        std::vector<Borrowed> borrowed;
        bool watching = false;
        Chords chords;
        bool release_drag = false;
        bool drag_press = false; ///< also among `inputs`
        bool reconnect = false;
        bool stopping = false;
    };

    void run();
    [[nodiscard]] Work take_work();
    void connect();
    void apply(const Work& work);
    void send_all(const std::vector<osdrop_input>& inputs);
    void apply_borrowed(const std::vector<Borrowed>& steps);
    void end_borrow();
    void begin_capture(const Began& began);
    void end_capture(const win::CaptureEnd& end);
    void request_cursor_reload();
    void reload_cursor_scheme();
    void watch(bool watching);
    void send_chords(const Chords& chords);
    void tick();
    void watch_cursor();
    void check_clip();
    void report_caps_lock();

    // The pipe's reader thread.
    void received(const win::input::Report& report);
    void local_input();
    void hotkey(win::input::Hotkey hotkey);
    [[nodiscard]] std::uint64_t age_us(std::uint64_t ticks) const;

    win::GroupEngine& group_;
    const Listener listener_;
    const LARGE_INTEGER frequency_;
    std::mutex mutex_;
    std::condition_variable wake_;
    win::CursorReload cursor_reload_;
    std::deque<osdrop_input> pending_;
    std::optional<bool> control_change_; // the newest control state not passed on yet
    std::vector<CaptureChange> capture_changes_;
    std::vector<Borrowed> borrowed_;
    bool watching_wanted_ = false;
    bool watching_changed_ = false;
    Chords chords_wanted_;
    bool chords_changed_ = false;
    bool release_drag_ = false;
    bool drag_press_ = false;
    bool reconnect_ = false;
    bool stopping_ = false;

    // The forwarder turns reports into core's input on the reader thread; captures move it.
    std::mutex forwarder_mutex_;
    win::InputForwarder forwarder_;

    // Read on the reader thread.
    std::atomic<bool> capturing_{false};
    std::atomic<bool> closed_{false};
    std::atomic<bool> locked_{false};          // "lock input here"
    std::atomic<bool> controlled_soon_{false}; // core's newest word, before the bridge acts on it
    std::atomic<bool> connected_{false};
    std::atomic<bool> respects_clip_{true};

    // The bridge's thread only.
    std::unique_ptr<sys::InputClient> client_;
    std::optional<bool> reachable_; // as last told to core
    std::uint8_t turned_away_ = 0;  // as last told to the shell
    Clock::duration refused_delay_{};
    Clock::time_point retry_at_; // no connection is tried before it, after a refusal
    bool controlled_ = false;
    bool watching_ = false;             // as last told to OsdropInput
    std::optional<Chords> chords_sent_; // as last told to OsdropInput
    win::Injection injection_;
    win::Injection borrowed_injection_;
    bool borrowing_ = false;           // as OsdropInput was told, for a shared window
    bool borrow_keeps_cursor_ = false; // this PC's own cursor came home meanwhile
    bool left_down_ = false;           // injected and not released yet
    POINT expected_{};                 // where the last injected move put the cursor
    std::optional<POINT> moved_here_;  // a different position seen once, waiting for a second look
    Clock::time_point last_heartbeat_;
    Clock::time_point last_cursor_check_;
    Clock::time_point last_caps_check_;
    Clock::time_point last_clip_check_;
    std::optional<win::PixelRect> clip_; // as last given to the forwarder
    Clock::time_point caps_settled_;     // Caps Lock set by Osdrop is read again only after this
    std::optional<bool> caps_reported_;

    std::thread thread_; // declared last: starts once everything above exists
};

} // namespace osdrop::engine
