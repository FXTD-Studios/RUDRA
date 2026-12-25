#pragma once
// The windows AI fill's buttons open in After Effects and Premiere Pro (23 Dec 2026), as adobe_fill.hpp's Ui: Win32 in
// adobe_ui_win.cpp, AppKit in adobe_ui_mac.mm (25 Dec 2026). `owner`: on Windows the host's main window (an HWND), null for
// the window in front; not used on a Mac.
#include "adobe_fill.hpp"

namespace rudra_adobe {
Ui windows_ui(void* owner);
// Closes the progress window and waits for its thread (the plug-in is unloaded).
void close_windows();
}  // namespace rudra_adobe
