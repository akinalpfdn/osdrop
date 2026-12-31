#pragma once

// The windows of other computers open on this PC: a thread with a message loop that owns their
// PictureWindows. Core's thread only leaves work for it, and hands frames straight to a window's
// picture thread.

#include "shown/picture_window.hpp"

#include <osdrop/win/shown_windows.hpp>

#include <windows.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>

namespace osdrop::engine::shown {

class WindowHost final : public win::WindowPresenter {
public:
    using Log = std::function<void(const char* message)>;

    explicit WindowHost(Log log);
    ~WindowHost() override;
    WindowHost(const WindowHost&) = delete;
    WindowHost& operator=(const WindowHost&) = delete;
    WindowHost(WindowHost&&) = delete;
    WindowHost& operator=(WindowHost&&) = delete;

    /// Opens the windows that came so far and those that follow; `link` is used until stop().
    void start(win::WindowOwnerLink& link);
    /// Closes every window and waits for the thread; what comes later is ignored.
    void stop();

    // WindowPresenter, on core's thread
    void opened(const win::ShownWindow& window, const win::ShownLook& look,
                const std::string& app_name) override;
    void updated(const win::ShownWindow& window, const win::ShownLook& look) override;
    void closed(const win::ShownWindow& window) override;
    void cursor(const win::ShownWindow& window, osdrop_cursor_kind kind) override;
    void frame(const win::ShownWindow& window, std::span<const std::uint8_t> annexb,
               bool keyframe) override;

private:
    /// Where core's thread leaves a window's frames.
    struct Feed {
        std::mutex mutex;
        video::PictureThread* picture = nullptr; ///< under mutex
        bool missed = false;                     ///< frames came before the picture; under mutex
    };
    struct Entry {
        std::unique_ptr<PictureWindow> window;
        std::shared_ptr<Feed> feed;
    };

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    void run();
    void post(std::function<void()> work);
    void run_posted();

    // The host's thread only.
    void open(const win::ShownWindow& window, const win::ShownLook& look,
              const std::string& app_name, const std::shared_ptr<Feed>& feed);
    void close(const win::ShownWindow& window);
    /// Closes a window from this side, and tells its owner why.
    void give_back(const win::ShownWindow& window, osdrop_window_return_reason reason);

    Log log_;
    win::WindowOwnerLink* link_ = nullptr; ///< set before the thread starts
    std::map<win::ShownWindow, Entry> windows_;

    std::mutex mutex_;
    std::map<win::ShownWindow, std::shared_ptr<Feed>> feeds_; ///< under mutex_
    std::deque<std::function<void()>> posted_;                ///< under mutex_
    HWND messages_ = nullptr;                                 ///< under mutex_
    bool stopping_ = false;                                   ///< under mutex_
    std::thread thread_;
};

} // namespace osdrop::engine::shown
