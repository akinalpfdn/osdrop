#pragma once

// A plain black window behind a shared one (DEVPLAN Phase 26). The desktop would show at the
// window's round corners and edge: an animated wallpaper there makes 30 pictures a second of a
// window that stands still, and what is on the user's desktop is not for the other computer.

#include <osdrop/win/screens.hpp>

#include <windows.h>

namespace osdrop::engine::sharing {

/// For one thread that sees physical pixels and has a message loop.
class Backdrop {
public:
    Backdrop() = default;
    ~Backdrop();
    Backdrop(const Backdrop&) = delete;
    Backdrop& operator=(const Backdrop&) = delete;
    Backdrop(Backdrop&&) = delete;
    Backdrop& operator=(Backdrop&&) = delete;

    /// Covers this monitor, below every other window. Without it a picture only costs more.
    void cover(const win::PixelRect& monitor);

private:
    HWND window_ = nullptr;
};

} // namespace osdrop::engine::sharing
