#pragma once

// The windows of this PC on other computers: a thread with a message loop that owns WindowSharing
// and everything it uses, and follows the shared windows through Windows' events. Core's threads,
// the shell and the input bridge only leave work for it.

#include "sharing/app_windows.hpp"
#include "sharing/monitor_staging.hpp"

#include <osdrop/win/shared_windows.hpp>
#include <osdrop/win/window_borrow.hpp>
#include <osdrop/win/window_sharing.hpp>

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <utility>

namespace osdrop::engine::sharing {

class SharingHost final : public win::WindowSharer {
public:
    /// Called on the host's thread.
    struct Listener {
        std::function<void(const win::SharingState& state)> changed;
        std::function<void(const char* message)> log;
    };

    explicit SharingHost(Listener listener);
    ~SharingHost() override;
    SharingHost(const SharingHost&) = delete;
    SharingHost& operator=(const SharingHost&) = delete;
    SharingHost(SharingHost&&) = delete;
    SharingHost& operator=(SharingHost&&) = delete;

    /// `link` and `input` are used until stop().
    void start(win::WindowViewerLink& link, win::BorrowableInput& input);
    /// Brings every window back and waits for the thread; what comes later is ignored.
    void stop();

    // From the shell
    /// Shows the front window on `viewer`; false when another one is on its way.
    [[nodiscard]] bool send(const win::ViewerId& viewer);
    void bring_back(std::uint32_t id);
    /// Returns once every window is back: the PC goes to sleep after it.
    void bring_all_back();
    void dismiss_notice();
    void screens_changed();

    /// From the input bridge: someone uses this PC's own mouse or keyboard.
    void used_locally();

    // WindowSharer, on core's thread
    void returned(std::uint32_t id, std::uint8_t reason, std::uint16_t grab) override;
    void keyframe_needed(std::uint32_t id) override;
    void presence(std::uint32_t id, bool hovered, bool keyboard) override;
    void input(std::uint32_t id, const osdrop_input& input) override;
    void resize(std::uint32_t id, std::uint16_t width, std::uint16_t height) override;

private:
    /// Windows' events of one shared window.
    struct Follow {
        HWND window = nullptr;
        HWINEVENTHOOK shown = nullptr;   ///< destroyed, hidden
        HWINEVENTHOOK changed = nullptr; ///< moved, renamed
    };
    using Work = std::function<void(win::WindowSharing& sharing)>;

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    static void CALLBACK window_event(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object,
                                      LONG child, DWORD thread, DWORD time);
    void run();
    bool post(Work work);
    void run_posted();
    [[nodiscard]] win::WindowServices services();

    // The host's thread only.
    void happened(DWORD event, HWND window);
    void state_changed(const win::SharingState& state);
    void follow(const win::SharingState& state);
    static void unfollow(const Follow& follow);
    void timer(UINT_PTR id);

    Listener listener_;
    win::WindowViewerLink* link_ = nullptr; ///< set before the thread starts
    win::BorrowableInput* input_ = nullptr; ///< likewise
    MonitorStaging staging_;
    win::WindowSharing* sharing_ = nullptr;
    std::map<std::uint32_t, Follow> follows_;
    std::set<std::uint32_t> moved_; ///< looked at once they stand still

    std::atomic<bool> sending_{false};
    std::atomic<bool> in_use_{false};      ///< another computer's cursor or keyboard is in a window
    std::atomic<bool> local_known_{false}; ///< used_locally() waits to be heard

    std::mutex mutex_;
    std::deque<Work> posted_;                                                ///< under mutex_
    std::map<std::uint32_t, std::pair<std::uint16_t, std::uint16_t>> sizes_; ///< under mutex_
    HWND messages_ = nullptr;                                                ///< under mutex_
    bool stopping_ = false;                                                  ///< under mutex_
    std::thread thread_;
};

} // namespace osdrop::engine::sharing
