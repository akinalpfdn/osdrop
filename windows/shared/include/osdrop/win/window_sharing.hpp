#pragma once

// Windows of this PC shown on other computers (DEVPLAN Phase 26): moves a window to a monitor
// nobody sees, sends its picture, and puts the window back on every way out. Portable and unit
// tested with fakes. Everything here runs on one thread, in the order things happened: what core
// or the shell say while a window is on its way waits until it is there.

#include <osdrop/osdrop.h>
#include <osdrop/win/expected.hpp>
#include <osdrop/win/screens.hpp>
#include <osdrop/win/shared_windows.hpp>
#include <osdrop/win/window_borrow.hpp>
#include <osdrop/win/window_stage.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace osdrop::win {

/// Why a window was not sent, or came back by itself; the shell explains it.
enum class WindowNotice : std::uint8_t {
    None = 0,
    NoWindow = 1,
    FullScreen = 2,
    Elevated = 3,       ///< its app runs as administrator, which Osdrop does not
    CannotMove = 4,     ///< the app did not let Osdrop move its window
    TooMany = 5,        ///< kMaxSharedWindows are away
    Refused = 6,        ///< the other computer does not take windows from this PC
    NeedsUpdate = 7,    ///< the other computer's Osdrop is too old
    Disconnected = 8,   ///< the other computer went away
    NoMonitor = 9,      ///< Windows gave no monitor for it
    PictureFailed = 10, ///< its picture could not be captured, encoded or shown
};

/// Where a window was, so it can go back there.
struct WindowPlace {
    PixelRect frame; ///< what the user sees of it, without the invisible borders
    std::uint32_t dpi = 96;
    bool maximised = false;
    bool operator==(const WindowPlace&) const = default;
};

/// A top-level window of another app. Once its app closed it, nothing here has an effect.
class AppWindow {
public:
    virtual ~AppWindow() = default;
    [[nodiscard]] virtual std::string title() const = 0;
    [[nodiscard]] virtual std::string app_name() const = 0; ///< never empty
    [[nodiscard]] virtual WindowPlace place() const = 0;
    /// Puts the visible frame there, no longer maximised; false when the window does not go. Its
    /// app may keep a size of its own: place() says what it took.
    [[nodiscard]] virtual bool move(const PixelRect& frame) = 0;
    /// Back to where it was, maximised if it was.
    virtual void restore(const WindowPlace& place) = 0;
    /// To the front, with the keyboard.
    virtual void raise() = 0;
};

/// A monitor made for one window; its destructor removes it.
class WindowStage {
public:
    virtual ~WindowStage() = default;
    [[nodiscard]] virtual StageSize size() const = 0;
    /// What Windows calls its display; another one after resize().
    [[nodiscard]] virtual std::wstring display_name() const = 0;
    /// Where the window goes and what the picture shows, in virtual screen coordinates.
    [[nodiscard]] virtual PixelRect picture() const = 0;
    /// Sets the monitor right again after Windows or the user changed the displays; false when it
    /// is gone. picture() may be elsewhere afterwards.
    [[nodiscard]] virtual bool refresh() = 0;
    /// Gives the monitor another size, or the nearest Windows offers: size() says which. After a
    /// failure it has the size it had. The window's old monitor may stay until occupied().
    [[nodiscard]] virtual bool resize(const StageSize& size) = 0;
    /// The window is at picture() now.
    virtual void occupied() = 0;
};

/// A running capture; its destructor ends it and waits, so nothing is sent afterwards.
class WindowPicture {
public:
    virtual ~WindowPicture() = default;
    virtual void request_keyframe() = 0;
};

struct WindowServices {
    /// The window the user worked in last, or why it cannot be sent.
    std::function<Expected<std::unique_ptr<AppWindow>, WindowNotice>()> front_window;
    std::function<std::unique_ptr<WindowStage>(const StageSize& size)> make_stage; ///< or null
    /// Sends the stage's picture as window `id`, beginning with a keyframe; null without a
    /// capture or an encoder. WindowSharing::picture_failed hears when it ends by itself.
    std::function<std::unique_ptr<WindowPicture>(std::uint32_t id, const WindowStage& stage)>
        start_picture;
    /// The monitors the user sees, the main one first.
    std::function<std::vector<PixelRect>()> monitors;
    /// The cursor the app under it shows; nothing when it is none Osdrop knows.
    std::function<std::optional<osdrop_cursor_kind>()> cursor_kind;
};

/// A window on another computer.
struct SharedWindow {
    std::uint32_t id = 0;
    ViewerId viewer{};
    std::string app_name;
    std::string title;
    bool operator==(const SharedWindow&) const = default;
};

struct SharingState {
    std::vector<SharedWindow> windows; ///< in the order they were sent
    WindowNotice notice = WindowNotice::None;
    ViewerId notice_viewer{}; ///< the computer it is about
    bool sending = false;
    bool operator==(const SharingState&) const = default;
};

class WindowSharing {
public:
    /// Core shares at most this many.
    static constexpr std::size_t kMaxSharedWindows = 4;

    /// `link`, `services` and `borrow` outlive this object. `changed` hears every new state.
    WindowSharing(WindowViewerLink& link, const WindowServices& services, WindowBorrow& borrow,
                  std::function<void(const SharingState&)> changed);
    /// Brings every window back.
    ~WindowSharing();
    WindowSharing(const WindowSharing&) = delete;
    WindowSharing& operator=(const WindowSharing&) = delete;
    WindowSharing(WindowSharing&&) = delete;
    WindowSharing& operator=(WindowSharing&&) = delete;

    // From the shell
    /// Shows the front window on `viewer`.
    void send(const ViewerId& viewer);
    void bring_back(std::uint32_t id);
    /// The PC goes to sleep, Osdrop quits or the group restarts.
    void bring_all_back();
    void dismiss_notice();

    // From core, as WindowSharer hears it
    void returned(std::uint32_t id, std::uint8_t reason);
    void keyframe_needed(std::uint32_t id);
    void presence(std::uint32_t id, bool hovered, bool keyboard);
    void input(std::uint32_t id, const osdrop_input& input);
    void resize(std::uint32_t id, std::uint16_t width, std::uint16_t height);

    // From this PC
    /// Its app closed the window, or hid it (an app that goes to the tray).
    void app_closed(std::uint32_t id);
    /// The window may be elsewhere, minimised or maximised: it goes back on its stage.
    void window_moved(std::uint32_t id);
    /// Monitors came, went, moved or changed.
    void screens_changed();
    void title_changed(std::uint32_t id);
    void picture_failed(std::uint32_t id);
    /// Someone uses this PC's own mouse or keyboard: the other computer waits.
    void used_locally() { borrow_.used_locally(); }
    /// The cursor may look different now; asked for every kCursorCheck while in_use().
    void check_cursor();
    [[nodiscard]] bool in_use() const { return used_.has_value(); }
    static constexpr std::chrono::milliseconds kCursorCheck{50};

    /// The shared window `id`, to follow it; null when it is not away.
    [[nodiscard]] const AppWindow* window(std::uint32_t id) const;
    [[nodiscard]] const SharingState& state() const { return state_; }

private:
    /// What it takes to put a window back. Members go in reverse: the picture before its stage.
    struct Active {
        std::unique_ptr<AppWindow> window;
        WindowPlace original;
        std::unique_ptr<WindowStage> stage;
        std::unique_ptr<WindowPicture> picture;
        StageSize asked; ///< what the stage was last sized for
        PixelRect held;  ///< where the window then was: an app may keep a size of its own
        SharedLook look;
    };

    [[nodiscard]] WindowNotice try_send(const ViewerId& viewer);
    [[nodiscard]] static bool fit(Active& entry, const StageSize& size);
    [[nodiscard]] static bool change_stage(const Active& entry, const StageSize& size);
    /// Moves the window where the stage is; false when it does not go.
    static bool occupy(const Active& entry);
    /// Puts the window back, ends its picture and removes its monitor; `reason` tells the other
    /// computer, which already knows without one. Returns the window.
    std::unique_ptr<AppWindow> end(std::uint32_t id,
                                   std::optional<osdrop_window_close_reason> reason);
    void put_back(AppWindow& window, const WindowPlace& original);
    /// On the stage and filling it, as far as its app lets it.
    static void hold(Active& entry);
    void leave();
    void say(WindowNotice notice, const ViewerId& viewer);
    [[nodiscard]] SharedWindow* listed(std::uint32_t id);
    void tell_shell() const;

    WindowViewerLink& link_;
    const WindowServices& services_;
    WindowBorrow& borrow_;
    std::function<void(const SharingState&)> changed_;
    std::map<std::uint32_t, Active> active_;
    SharingState state_;
    std::optional<std::uint32_t>
        used_;              ///< the window the other computer's cursor or keyboard is in
    bool keyboard_ = false; ///< and whether its keyboard is
    std::optional<osdrop_cursor_kind> cursor_; ///< as last sent
};

} // namespace osdrop::win
