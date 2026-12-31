#include "shown/window_host.hpp"

#include <exception>
#include <utility>

namespace osdrop::engine::shown {
namespace {

constexpr const wchar_t* kWindowClass = L"OsdropSharedWindows";
constexpr UINT kRunPosted = WM_APP + 1;
constexpr std::uint8_t kButtonDown = 1;
constexpr std::int32_t kCoordScale = 16; // the protocol's 1/16 pixel

} // namespace

WindowHost::WindowHost(Log log) : log_(std::move(log)) {}

WindowHost::~WindowHost() {
    try {
        stop();
    } catch (...) {
        std::terminate(); // only joining can throw: unrecoverable
    }
}

void WindowHost::start(win::WindowOwnerLink& link, Button button) {
    link_ = &link;
    button_ = std::move(button);
    thread_ = std::thread([this] { run(); });
}

void WindowHost::stop() {
    {
        const std::scoped_lock lock(mutex_);
        stopping_ = true;
        if (messages_ != nullptr) {
            PostMessageW(messages_, kRunPosted, 0, 0);
        }
    }
    if (thread_.joinable()) {
        thread_.join();
    }
}

// --- Core's thread -------------------------------------------------------------------------------

void WindowHost::opened(const win::ShownWindow& window, const win::ShownLook& look,
                        const std::string& app_name, std::optional<std::uint16_t> grab) {
    const auto feed = std::make_shared<Feed>();
    {
        const std::scoped_lock lock(mutex_);
        feeds_[window] = feed;
    }
    post([this, window, look, app_name, grab, feed] { open(window, look, app_name, grab, feed); });
}

void WindowHost::updated(const win::ShownWindow& window, const win::ShownLook& look) {
    post([this, window, look] {
        if (const auto entry = windows_.find(window); entry != windows_.end()) {
            entry->second.window->set_look(look);
        }
    });
}

void WindowHost::closed(const win::ShownWindow& window) {
    post([this, window] { close(window); });
}

void WindowHost::taken(const win::ShownWindow& window) {
    post([this, window] {
        if (const auto entry = windows_.find(window); entry != windows_.end()) {
            // Closing the window ends its move, so the release cannot snap it to the edge.
            give_back(window, OSDROP_WINDOW_DRAGGED, entry->second.window->grab());
        }
        button_.release();
    });
}

void WindowHost::cursor(const win::ShownWindow& window, osdrop_cursor_kind kind) {
    post([this, window, kind] {
        if (const auto entry = windows_.find(window); entry != windows_.end()) {
            entry->second.window->set_cursor(kind);
        }
    });
}

void WindowHost::frame(const win::ShownWindow& window, std::span<const std::uint8_t> annexb,
                       bool keyframe) {
    std::shared_ptr<Feed> feed;
    {
        const std::scoped_lock lock(mutex_);
        const auto found = feeds_.find(window);
        if (found == feeds_.end()) {
            return;
        }
        feed = found->second;
    }
    const std::scoped_lock lock(feed->mutex);
    if (feed->picture != nullptr) {
        feed->picture->submit(annexb, keyframe);
    } else {
        feed->missed = true;
    }
}

void WindowHost::post(std::function<void()> work) {
    const std::scoped_lock lock(mutex_);
    if (stopping_) {
        return;
    }
    posted_.push_back(std::move(work));
    if (messages_ != nullptr) {
        PostMessageW(messages_, kRunPosted, 0, 0);
    }
}

// --- The host's thread ---------------------------------------------------------------------------

LRESULT CALLBACK WindowHost::window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == kRunPosted) {
        // A window rather than thread messages: those get lost while a window is moved or resized.
        reinterpret_cast<WindowHost*>(GetWindowLongPtrW(window, GWLP_USERDATA))->run_posted();
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

void WindowHost::run() {
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSEXW description{};
    description.cbSize = sizeof(description);
    description.lpfnWndProc = window_proc;
    description.hInstance = GetModuleHandleW(nullptr);
    description.lpszClassName = kWindowClass;
    RegisterClassExW(&description); // fails when an earlier engine did it: the class is there
    HWND messages = CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                    description.hInstance, nullptr);
    if (messages == nullptr) {
        log_("Shared windows cannot be shown: Windows refused the message window");
        const std::scoped_lock lock(mutex_);
        stopping_ = true;
        return;
    }
    SetWindowLongPtrW(messages, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    {
        const std::scoped_lock lock(mutex_);
        messages_ = messages;
    }
    run_posted(); // what came before
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    while (!windows_.empty()) {
        close(windows_.begin()->first);
    }
    {
        const std::scoped_lock lock(mutex_);
        messages_ = nullptr;
    }
    DestroyWindow(messages);
}

void WindowHost::run_posted() {
    while (true) {
        std::function<void()> work;
        {
            const std::scoped_lock lock(mutex_);
            if (stopping_) {
                PostQuitMessage(0);
                return;
            }
            if (posted_.empty()) {
                return;
            }
            work = std::move(posted_.front());
            posted_.pop_front();
        }
        work();
    }
}

void WindowHost::open(const win::ShownWindow& window, const win::ShownLook& look,
                      const std::string& app_name, std::optional<std::uint16_t> grab,
                      const std::shared_ptr<Feed>& feed) {
    // Both leave work instead of closing at once: the window or its picture is still in the call.
    PictureWindow::Listener listener{
        .closed =
            [this, window] {
                post([this, window] { give_back(window, OSDROP_WINDOW_CLOSED_BY_USER); });
            },
        .failed =
            [this, window] {
                post([this, window] {
                    log_("A shared window went back: this PC cannot decode or draw its picture");
                    give_back(window, OSDROP_WINDOW_RETURN_FAILED);
                });
            },
        .moving =
            [this, window](bool moving) {
                if (moving) {
                    link_->window_drag_started(window);
                } else {
                    link_->window_drag_stopped();
                }
            }};
    Entry& entry = windows_[window];
    entry.feed = feed;
    entry.window =
        std::make_unique<PictureWindow>(window, look, app_name, grab, *link_, std::move(listener));
    if (entry.window->picture() == nullptr) {
        log_("A shared window went back: Windows refused its window");
        give_back(window, OSDROP_WINDOW_RETURN_FAILED);
        return;
    }
    bool missed = false;
    {
        const std::scoped_lock lock(feed->mutex);
        feed->picture = entry.window->picture();
        missed = feed->missed;
    }
    if (missed) {
        link_->request_window_keyframe(window);
    }
    if (const auto at = entry.window->held_at()) {
        hold(*at);
    }
}

void WindowHost::hold(POINT at) {
    osdrop_input press{};
    press.kind = OSDROP_INPUT_BUTTON;
    press.x = at.x * kCoordScale;
    press.y = at.y * kCoordScale;
    press.action = kButtonDown;
    press.click_count = 1;
    if (link_->window_placed(press.x, press.y)) {
        button_.press(press);
    }
}

void WindowHost::close(const win::ShownWindow& window) {
    const auto entry = windows_.find(window);
    if (entry == windows_.end()) {
        return;
    }
    {
        const std::scoped_lock lock(mutex_);
        feeds_.erase(window);
    }
    {
        const std::scoped_lock lock(entry->second.feed->mutex);
        entry->second.feed->picture = nullptr;
    }
    // Out of the map first: closing a window sends messages.
    const Entry closing = std::move(entry->second);
    windows_.erase(entry);
}

void WindowHost::give_back(const win::ShownWindow& window, osdrop_window_return_reason reason,
                           std::uint16_t grab) {
    if (!windows_.contains(window)) {
        return; // its owner closed it meanwhile
    }
    link_->return_window(window, reason, grab);
    close(window);
}

} // namespace osdrop::engine::shown
