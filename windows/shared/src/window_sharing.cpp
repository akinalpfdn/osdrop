#include <osdrop/win/window_sharing.hpp>

#include <algorithm>
#include <utility>

namespace osdrop::win {
namespace {

PixelSize size_of(const PixelRect& rect) {
    return {.width = rect.right - rect.left, .height = rect.bottom - rect.top};
}

void put_size(SharedLook& look, const StageSize& size) {
    look.pixel_width = static_cast<std::uint16_t>(size.picture.width);
    look.pixel_height = static_cast<std::uint16_t>(size.picture.height);
    look.scale_percent = static_cast<std::uint16_t>(size.scale_percent);
}

WindowNotice notice_for(osdrop_result error) {
    switch (error) {
    case OSDROP_ERROR_UNSUPPORTED_VERSION:
        return WindowNotice::NeedsUpdate;
    case OSDROP_ERROR_NOT_PERMITTED:
        return WindowNotice::Refused;
    case OSDROP_ERROR_INVALID_STATE:
        return WindowNotice::Disconnected;
    case OSDROP_ERROR_PEER_BUSY:
        return WindowNotice::TooMany;
    default:
        return WindowNotice::PictureFailed;
    }
}

WindowNotice notice_for_return(std::uint8_t reason) {
    switch (reason) {
    case 0:
        return WindowNotice::Disconnected;
    case OSDROP_WINDOW_CLOSED_BY_USER:
    case OSDROP_WINDOW_DRAGGED:
        return WindowNotice::None;
    case OSDROP_WINDOW_NOT_PERMITTED:
    case OSDROP_WINDOW_BUSY:
        return WindowNotice::Refused;
    default:
        return WindowNotice::PictureFailed;
    }
}

} // namespace

WindowSharing::WindowSharing(WindowViewerLink& link, const WindowServices& services,
                             WindowBorrow& borrow, std::function<void(const SharingState&)> changed)
    : link_(link), services_(services), borrow_(borrow), changed_(std::move(changed)) {}

WindowSharing::~WindowSharing() {
    bring_all_back();
}

// --- From the shell ------------------------------------------------------------------------------

void WindowSharing::send(const ViewerId& viewer) {
    state_.sending = true;
    state_.notice = WindowNotice::None;
    tell_shell();
    const WindowNotice notice = try_send(viewer);
    state_.sending = false;
    say(notice, viewer);
}

WindowNotice WindowSharing::try_send(const ViewerId& viewer) {
    if (active_.size() >= kMaxSharedWindows) {
        return WindowNotice::TooMany;
    }
    auto found = services_.front_window();
    if (!found) {
        return found.error();
    }
    Active entry;
    entry.window = std::move(found.value());
    entry.original = entry.window->place();
    const StageSize size = stage_for_window(size_of(entry.original.frame), entry.original.dpi);
    entry.stage = services_.make_stage(size);
    if (entry.stage == nullptr) {
        return WindowNotice::NoMonitor;
    }
    // From here on every failure puts the window back before its monitor goes.
    if (!occupy(entry)) {
        put_back(*entry.window, entry.original);
        return WindowNotice::CannotMove;
    }
    if (!fit(entry, size)) {
        put_back(*entry.window, entry.original);
        return WindowNotice::NoMonitor;
    }
    entry.held = entry.window->place().frame;
    entry.window->raise();
    put_size(entry.look, entry.stage->size());
    entry.look.title = wire_text(entry.window->title(), kMaxTitleBytes);
    const std::string app_name = entry.window->app_name();
    const auto id = link_.share_window(viewer, entry.look, app_name, std::nullopt);
    if (!id) {
        put_back(*entry.window, entry.original);
        return notice_for(id.error());
    }
    entry.picture = services_.start_picture(id.value(), *entry.stage);
    if (entry.picture == nullptr) {
        put_back(*entry.window, entry.original);
        link_.close_window(id.value(), OSDROP_WINDOW_CLOSE_FAILED);
        return WindowNotice::PictureFailed;
    }
    state_.windows.push_back(
        {.id = id.value(), .viewer = viewer, .app_name = app_name, .title = entry.look.title});
    active_.emplace(id.value(), std::move(entry));
    return WindowNotice::None;
}

/// The window is on the stage and has the stage's size, unless its app keeps one of its own, such
/// as its smallest; the stage then takes that one, so nothing is cut off or empty around it.
bool WindowSharing::fit(Active& entry, const StageSize& size) {
    entry.asked = size;
    const WindowPlace taken = entry.window->place();
    if (size_of(taken.frame) == size_of(entry.stage->picture())) {
        return true;
    }
    const StageSize own = stage_for_window(size_of(taken.frame), taken.dpi);
    if (own == entry.stage->size()) {
        return true; // smaller than any stage
    }
    entry.asked = own;
    return change_stage(entry, own);
}

/// Another size for the stage, with the window on it. The stage's old monitor goes once the window
/// has left it, and Windows may then give the new one another mode and place, and the window with
/// it, so both are looked at again.
bool WindowSharing::change_stage(const Active& entry, const StageSize& size) {
    if (!entry.stage->resize(size)) {
        return false;
    }
    static_cast<void>(occupy(entry)); // it went there before
    if (!entry.stage->refresh()) {
        return false;
    }
    static_cast<void>(occupy(entry));
    return true;
}

bool WindowSharing::occupy(const Active& entry) {
    const bool moved = entry.window->move(entry.stage->picture());
    entry.stage->occupied();
    return moved;
}

void WindowSharing::bring_back(std::uint32_t id) {
    if (const auto window = end(id, OSDROP_WINDOW_BROUGHT_BACK)) {
        window->raise();
    }
}

void WindowSharing::bring_all_back() {
    while (!active_.empty()) {
        end(active_.begin()->first, OSDROP_WINDOW_BROUGHT_BACK);
    }
}

void WindowSharing::dismiss_notice() {
    say(WindowNotice::None, {});
}

// --- From core -----------------------------------------------------------------------------------

void WindowSharing::returned(std::uint32_t id, std::uint8_t reason) {
    const SharedWindow* window = listed(id);
    if (window == nullptr) {
        return;
    }
    const ViewerId viewer = window->viewer;
    end(id, std::nullopt);
    say(notice_for_return(reason), viewer);
}

void WindowSharing::keyframe_needed(std::uint32_t id) {
    if (const auto entry = active_.find(id); entry != active_.end()) {
        entry->second.picture->request_keyframe();
    }
}

void WindowSharing::presence(std::uint32_t id, bool hovered, bool keyboard) {
    const auto entry = active_.find(id);
    if (entry == active_.end()) {
        return;
    }
    if (!hovered && !keyboard) {
        if (used_ == id) {
            leave();
        }
        return;
    }
    if (used_ != id) {
        leave(); // this PC has one cursor and one keyboard focus
        used_ = id;
    }
    borrow_.begin(entry->second.stage->picture());
    if (keyboard && !keyboard_ && !borrow_.paused()) {
        entry->second.window->raise(); // the keyboard goes where the other computer's is
    }
    keyboard_ = keyboard;
}

void WindowSharing::input(std::uint32_t id, const osdrop_input& input) {
    if (used_ == id) {
        borrow_.apply(input);
    }
}

void WindowSharing::resize(std::uint32_t id, std::uint16_t width, std::uint16_t height) {
    const auto found = active_.find(id);
    if (found == active_.end()) {
        return;
    }
    Active& entry = found->second;
    const StageSize size = stage_for_points({.width = width, .height = height});
    if (size == entry.asked || size == entry.stage->size()) {
        link_.update_window(id, entry.look); // the other computer waits for an answer
        return;
    }
    entry.picture.reset(); // the other computer keeps the last picture meanwhile
    bool usable = false;
    if (change_stage(entry, size)) {
        usable = fit(entry, size);
        entry.held = entry.window->place().frame;
    } else if (entry.stage->refresh()) {
        usable = true; // it stays as large as it was
        hold(entry);
    }
    if (!usable) {
        const ViewerId viewer = listed(id)->viewer;
        end(id, OSDROP_WINDOW_CLOSE_FAILED);
        say(WindowNotice::NoMonitor, viewer);
        return;
    }
    put_size(entry.look, entry.stage->size());
    link_.update_window(id, entry.look);
    entry.picture = services_.start_picture(id, *entry.stage);
    if (entry.picture == nullptr) {
        const ViewerId viewer = listed(id)->viewer;
        end(id, OSDROP_WINDOW_CLOSE_FAILED);
        say(WindowNotice::PictureFailed, viewer);
        return;
    }
    if (used_ == id) {
        borrow_.begin(entry.stage->picture());
    }
}

// --- From this PC --------------------------------------------------------------------------------

void WindowSharing::app_closed(std::uint32_t id) {
    end(id, OSDROP_WINDOW_APP_CLOSED);
}

void WindowSharing::window_moved(std::uint32_t id) {
    if (const auto entry = active_.find(id); entry != active_.end()) {
        hold(entry->second);
    }
}

void WindowSharing::screens_changed() {
    std::vector<std::uint32_t> gone;
    for (auto& [id, entry] : active_) {
        if (!entry.stage->refresh()) {
            gone.push_back(id);
            continue;
        }
        hold(entry);
        if (used_ == id) {
            borrow_.begin(entry.stage->picture());
        }
    }
    for (const std::uint32_t id : gone) {
        const ViewerId viewer = listed(id)->viewer;
        end(id, OSDROP_WINDOW_CLOSE_FAILED);
        say(WindowNotice::NoMonitor, viewer);
    }
}

void WindowSharing::hold(Active& entry) {
    const WindowPlace now = entry.window->place();
    const PixelRect stage = entry.stage->picture();
    if (now.maximised || now.frame != entry.held || entry.held.left != stage.left ||
        entry.held.top != stage.top) {
        static_cast<void>(occupy(entry)); // it went there before
        entry.held = entry.window->place().frame;
    }
}

void WindowSharing::title_changed(std::uint32_t id) {
    const auto entry = active_.find(id);
    if (entry == active_.end()) {
        return;
    }
    std::string title = wire_text(entry->second.window->title(), kMaxTitleBytes);
    if (title == entry->second.look.title) {
        return;
    }
    listed(id)->title = title;
    entry->second.look.title = std::move(title);
    link_.update_window(id, entry->second.look);
    tell_shell();
}

void WindowSharing::picture_failed(std::uint32_t id) {
    const SharedWindow* window = listed(id);
    if (window == nullptr) {
        return; // its monitor went with it
    }
    const ViewerId viewer = window->viewer;
    end(id, OSDROP_WINDOW_CLOSE_FAILED);
    say(WindowNotice::PictureFailed, viewer);
}

void WindowSharing::check_cursor() {
    if (!used_) {
        return;
    }
    const auto kind = services_.cursor_kind();
    if (kind && kind != cursor_) {
        cursor_ = kind;
        link_.set_window_cursor(*used_, *kind);
    }
}

const AppWindow* WindowSharing::window(std::uint32_t id) const {
    const auto entry = active_.find(id);
    return entry == active_.end() ? nullptr : entry->second.window.get();
}

// --- Ending --------------------------------------------------------------------------------------

std::unique_ptr<AppWindow> WindowSharing::end(std::uint32_t id,
                                              std::optional<osdrop_window_close_reason> reason) {
    const auto found = active_.find(id);
    if (found == active_.end()) {
        return nullptr;
    }
    Active entry = std::move(found->second);
    active_.erase(found);
    if (used_ == id) {
        leave();
    }
    put_back(*entry.window, entry.original);
    entry.picture.reset();
    entry.stage.reset();
    if (reason) {
        link_.close_window(id, *reason);
    }
    std::erase_if(state_.windows, [id](const SharedWindow& window) { return window.id == id; });
    tell_shell();
    return std::move(entry.window);
}

void WindowSharing::put_back(AppWindow& window, const WindowPlace& original) {
    WindowPlace place = original;
    place.frame = place_back(original.frame, services_.monitors());
    window.restore(place);
}

void WindowSharing::leave() {
    borrow_.end();
    used_.reset();
    keyboard_ = false;
    cursor_.reset();
}

void WindowSharing::say(WindowNotice notice, const ViewerId& viewer) {
    state_.notice = notice;
    state_.notice_viewer = notice == WindowNotice::None ? ViewerId{} : viewer;
    tell_shell();
}

SharedWindow* WindowSharing::listed(std::uint32_t id) {
    const auto found = std::ranges::find(state_.windows, id, &SharedWindow::id);
    return found == state_.windows.end() ? nullptr : &*found;
}

void WindowSharing::tell_shell() const {
    if (changed_) {
        changed_(state_);
    }
}

} // namespace osdrop::win
