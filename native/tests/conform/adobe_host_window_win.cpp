#include "adobe_host_window.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <cstdlib>

namespace host_window {

namespace {
HMODULE g_module = nullptr;
int id(Part p) { return p == Part::note ? 102 : p == Part::edit ? 101 : p == Part::ok ? IDOK : IDCANCEL; }   // adobe_ui_win.cpp
std::wstring wide(const std::string& s) {
    std::wstring w(std::size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
}  // namespace

void start() {}

void* load(const std::string& plugin, const char* symbol) {
    g_module = LoadLibraryW(wide(plugin).c_str());
    return g_module ? reinterpret_cast<void*>(GetProcAddress(g_module, symbol)) : nullptr;
}
void unload() {
    if (g_module) FreeLibrary(g_module);
    g_module = nullptr;
}
void environment(const std::string& name, const std::string& value) {
    // Both: the plug-in may have another C runtime than the test's, with an environment of its own.
    SetEnvironmentVariableA(name.c_str(), value.empty() ? nullptr : value.c_str());
    _putenv_s(name.c_str(), value.c_str());
}

Window find(const std::string& name) {
    HWND h = FindWindowW(wide(name).c_str(), nullptr);
    return h && IsWindowVisible(h) ? h : nullptr;
}
bool visible(Window w) { return IsWindowVisible(static_cast<HWND>(w)) != 0; }
std::string text(Window w, Part part) {
    wchar_t b[1024] = {};
    SendMessageW(GetDlgItem(static_cast<HWND>(w), id(part)), WM_GETTEXT, 1024, reinterpret_cast<LPARAM>(b));
    std::string s(4096, '\0');
    s.resize(std::size_t(WideCharToMultiByte(CP_UTF8, 0, b, lstrlenW(b), s.data(), int(s.size()), nullptr, nullptr)));
    return s;
}
void type(Window w, const std::string& t) {
    SendMessageW(GetDlgItem(static_cast<HWND>(w), id(Part::edit)), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(wide(t).c_str()));
}
void click(Window w, Part button) { SendMessageW(static_cast<HWND>(w), WM_COMMAND, WPARAM(id(button)), 0); }
void escape(Window w) { PostMessageW(GetDlgItem(static_cast<HWND>(w), id(Part::edit)), WM_KEYDOWN, VK_ESCAPE, 1); }

void pause(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
void join(std::thread t) { t.join(); }

}  // namespace host_window
