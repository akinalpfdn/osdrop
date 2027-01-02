#include "sharing/sharing_host.hpp"

#include "screens/monitors.hpp"
#include "sharing/stage_display.hpp"
#include "video/stage_capture.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <future>
#include <vector>

namespace osdrop::engine::sharing {
namespace {

constexpr const wchar_t* kWindowClass = L"OsdropWindowSharing";
constexpr UINT kRunPosted = WM_APP + 1;

constexpr UINT_PTR kCursorTimer = 1;
/// A shared window is put back on its stage once it stood still this long.
constexpr UINT_PTR kMovedTimer = 2;
constexpr UINT kMovedMilliseconds = 300;
/// Windows rearranges monitors, and its taskbars, over about a second.
constexpr UINT_PTR kScreensTimer = 3;
constexpr UINT kScreensMilliseconds = 1000;

/// The host whose thread this is: event callbacks carry no pointer of ours.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): set by its own thread only
thread_local SharingHost* t_host = nullptr;

} // namespace

SharingHost::SharingHost(Listener listener)
    : listener_(std::move(listener)), staging_(listener_.log) {}

SharingHost::~SharingHost() {
    try {
        stop();
    } catch (...) {
        std::terminate(); // only joining can throw: unrecoverable
    }
}

void SharingHost::start(win::WindowViewerLink& link, win::BorrowableInput& input) {
    link_ = &link;
    input_ = &input;
    thread_ = std::thread([this] { run(); });
}

void SharingHost::stop() {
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

bool SharingHost::post(Work work) {
    const std::scoped_lock lock(mutex_);
    if (stopping_) {
        return false;
    }
    posted_.push_back(std::move(work));
    if (messages_ != nullptr) {
        PostMessageW(messages_, kRunPosted, 0, 0);
    }
    return true;
}

// --- From other threads --------------------------------------------------------------------------

bool SharingHost::send(const win::ViewerId& viewer) {
    if (sending_.exchange(true)) {
        return false;
    }
    return post([this, viewer](win::WindowSharing& sharing) {
        sharing.send(viewer);
        sending_ = false;
    });
}

void SharingHost::bring_back(std::uint32_t id) {
    post([id](win::WindowSharing& sharing) { sharing.bring_back(id); });
}

void SharingHost::bring_all_back() {
    const auto done = std::make_shared<std::promise<void>>();
    const auto back = done->get_future();
    if (post([done](win::WindowSharing& sharing) {
            sharing.bring_all_back();
            done->set_value();
        })) {
        // Work dropped by stop() breaks the promise, which ends the wait too.
        back.wait();
    }
}

void SharingHost::dismiss_notice() {
    post([](win::WindowSharing& sharing) { sharing.dismiss_notice(); });
}

void SharingHost::screens_changed() {
    post([this](win::WindowSharing& sharing) {
        if (!sharing.state().windows.empty()) {
            SetTimer(messages_, kScreensTimer, kScreensMilliseconds, nullptr);
        }
    });
}

void SharingHost::used_locally() {
    if (!in_use_ || local_known_.exchange(true)) {
        return;
    }
    post([this](win::WindowSharing& sharing) {
        local_known_ = false;
        sharing.used_locally();
    });
}

void SharingHost::returned(std::uint32_t id, std::uint8_t reason, std::uint16_t /*grab*/) {
    post([id, reason](win::WindowSharing& sharing) { sharing.returned(id, reason); });
}

void SharingHost::keyframe_needed(std::uint32_t id) {
    post([id](win::WindowSharing& sharing) { sharing.keyframe_needed(id); });
}

void SharingHost::presence(std::uint32_t id, bool hovered, bool keyboard) {
    post([this, id, hovered, keyboard](win::WindowSharing& sharing) {
        sharing.presence(id, hovered, keyboard);
        in_use_ = sharing.in_use();
        if (in_use_) {
            SetTimer(messages_, kCursorTimer,
                     static_cast<UINT>(win::WindowSharing::kCursorCheck.count()), nullptr);
        }
    });
}

void SharingHost::input(std::uint32_t id, const osdrop_input& input) {
    post([id, input](win::WindowSharing& sharing) { sharing.input(id, input); });
}

void SharingHost::resize(std::uint32_t id, std::uint16_t width, std::uint16_t height) {
    {
        const std::scoped_lock lock(mutex_);
        sizes_[id] = {width, height};
    }
    // Of the sizes that came while a window was given one, the last counts.
    post([this, id](win::WindowSharing& sharing) {
        std::pair<std::uint16_t, std::uint16_t> size;
        {
            const std::scoped_lock lock(mutex_);
            const auto wanted = sizes_.extract(id);
            if (!wanted) {
                return;
            }
            size = wanted.mapped();
        }
        sharing.resize(id, size.first, size.second);
    });
}

// --- The host's thread ---------------------------------------------------------------------------

LRESULT CALLBACK SharingHost::window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (t_host != nullptr && message == kRunPosted) {
        t_host->run_posted();
        return 0;
    }
    if (t_host != nullptr && message == WM_TIMER) {
        t_host->timer(wparam);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

void SharingHost::run() {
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
        listener_.log("Windows of this PC cannot be shared: Windows refused the message window");
        const std::scoped_lock lock(mutex_);
        stopping_ = true;
        posted_.clear();
        return;
    }
    t_host = this;
    const win::WindowServices services = this->services();
    win::WindowBorrow borrow(*input_, [] { return win::WindowBorrow::Clock::now(); });
    {
        win::WindowSharing sharing(
            *link_, services, borrow,
            [this](const win::SharingState& state) { state_changed(state); });
        sharing_ = &sharing;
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
        sharing.bring_all_back();
        sharing_ = nullptr;
    }
    {
        const std::scoped_lock lock(mutex_);
        messages_ = nullptr;
        posted_.clear();
    }
    DestroyWindow(messages);
    t_host = nullptr;
}

void SharingHost::run_posted() {
    while (true) {
        Work work;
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
        work(*sharing_);
    }
}

win::WindowServices SharingHost::services() {
    return {.front_window = front_window,
            .make_stage = [this](const win::StageSize& size) { return staging_.make(size); },
            .start_picture =
                [this](std::uint32_t id, const win::WindowStage& stage) {
                    return video::StageCapture::start(
                        stage.display_name(), stage.size().picture,
                        {.frame =
                             [this, id](std::span<const std::uint8_t> annexb, bool keyframe,
                                        std::uint64_t capture_time_us) {
                                 link_->send_window_frame(id, annexb, keyframe, capture_time_us);
                             },
                         .failed =
                             [this, id] {
                                 post([id](win::WindowSharing& sharing) {
                                     sharing.picture_failed(id);
                                 });
                             },
                         .log = listener_.log});
                },
            .monitors =
                [] {
                    std::vector<win::PixelRect> rects;
                    for (const win::PhysicalMonitor& monitor : physical_monitors()) {
                        const win::PixelRect rect{.left = monitor.left,
                                                  .top = monitor.top,
                                                  .right = monitor.right,
                                                  .bottom = monitor.bottom};
                        rects.insert(monitor.primary ? rects.begin() : rects.end(), rect);
                    }
                    return rects;
                },
            .cursor_kind = cursor_kind};
}

void SharingHost::timer(UINT_PTR id) {
    switch (id) {
    case kCursorTimer:
        sharing_->check_cursor();
        in_use_ = sharing_->in_use();
        if (!in_use_) {
            KillTimer(messages_, kCursorTimer);
        }
        break;
    case kMovedTimer:
        KillTimer(messages_, kMovedTimer);
        for (const std::uint32_t moved : std::exchange(moved_, {})) {
            sharing_->window_moved(moved);
        }
        break;
    case kScreensTimer:
        KillTimer(messages_, kScreensTimer);
        sharing_->screens_changed();
        break;
    default:
        break;
    }
}

// --- Following the windows -----------------------------------------------------------------------

void SharingHost::state_changed(const win::SharingState& state) {
    follow(state);
    listener_.changed(state);
}

void SharingHost::follow(const win::SharingState& state) {
    std::erase_if(follows_, [&](const auto& entry) {
        const bool gone = std::ranges::find(state.windows, entry.first, &win::SharedWindow::id) ==
                          state.windows.end();
        if (gone) {
            unfollow(entry.second);
        }
        return gone;
    });
    for (const win::SharedWindow& shared : state.windows) {
        const auto* window = dynamic_cast<const NativeWindow*>(
            sharing_ == nullptr ? nullptr : sharing_->window(shared.id));
        if (window == nullptr || follows_.contains(shared.id)) {
            continue;
        }
        DWORD process = 0;
        const DWORD thread = GetWindowThreadProcessId(window->handle(), &process);
        const auto hook = [&](DWORD first, DWORD last) {
            return SetWinEventHook(first, last, nullptr, window_event, process, thread,
                                   WINEVENT_OUTOFCONTEXT);
        };
        follows_[shared.id] = {.window = window->handle(),
                               .shown = hook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE),
                               .changed =
                                   hook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_NAMECHANGE)};
    }
}

void SharingHost::unfollow(const Follow& follow) {
    for (HWINEVENTHOOK hook : {follow.shown, follow.changed}) {
        if (hook != nullptr) {
            UnhookWinEvent(hook);
        }
    }
}

void CALLBACK SharingHost::window_event(HWINEVENTHOOK /*hook*/, DWORD event, HWND window,
                                        LONG object, LONG child, DWORD /*thread*/, DWORD /*time*/) {
    if (t_host != nullptr && object == OBJID_WINDOW && child == CHILDID_SELF) {
        t_host->happened(event, window);
    }
}

void SharingHost::happened(DWORD event, HWND window) {
    const auto found = std::ranges::find_if(
        follows_, [window](const auto& entry) { return entry.second.window == window; });
    if (found == follows_.end()) {
        return;
    }
    const std::uint32_t id = found->first;
    switch (event) {
    case EVENT_OBJECT_DESTROY:
    case EVENT_OBJECT_HIDE:
        sharing_->app_closed(id);
        break;
    case EVENT_OBJECT_NAMECHANGE:
        sharing_->title_changed(id);
        break;
    case EVENT_OBJECT_LOCATIONCHANGE:
        moved_.insert(id);
        SetTimer(messages_, kMovedTimer, kMovedMilliseconds, nullptr);
        break;
    default:
        break;
    }
}

} // namespace osdrop::engine::sharing
