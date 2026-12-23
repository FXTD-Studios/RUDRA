// Plain Win32: no resources and no toolkit, as the plug-in lives in the host's process. Every text is UTF-8 outside and
// UTF-16 here. The prompt's window is modal to the host; the progress window has a thread and a message loop of its own,
// so it keeps moving while the host is busy, and it never calls the host.
#include "adobe_ui_win.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <string>
#include <thread>

namespace rudra_adobe {

namespace {

constexpr int kEdit = 101, kNote = 102, kBar = 103;
constexpr UINT_PTR kTimer = 1;
constexpr UINT kShow = WM_APP + 1;   // the progress window: another poll was given; come to the front
constexpr UINT kQuit = WM_APP + 2;

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(std::size_t(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}
std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(std::size_t(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring text_of(HWND h) {
    std::wstring w(std::size_t(std::max(GetWindowTextLengthW(h), 0)) + 1, L'\0');
    w.resize(std::size_t(std::max(GetWindowTextW(h, w.data(), int(w.size())), 0)));
    return w;
}

// This plug-in's own module: its window classes belong to it, not to the host.
HINSTANCE module() {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&module), &m);
    return m;
}

// The screen's scale at `at`, 96 = 100 %. GetDpiForWindow is Windows 10's; the hosts need that anyway.
int dpi_at(HWND at) {
    const UINT d = at ? GetDpiForWindow(at) : 0;
    return d ? int(d) : int(GetDpiForSystem());
}

struct Font {
    HFONT h = nullptr;
    explicit Font(int dpi) {
        h = CreateFontW(-MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    }
    ~Font() { DeleteObject(h); }
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;
};

HWND child(HWND parent, const wchar_t* cls, const std::wstring& text, DWORD style, int id, HFONT font, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent,
                             reinterpret_cast<HMENU>(INT_PTR(id)), module(), nullptr);
    if (h) SendMessageW(h, WM_SETFONT, WPARAM(font), TRUE);
    return h;
}

void centre(HWND h, HWND over, int width, int height) {
    RECT r{};
    if (!over || !GetWindowRect(over, &r) || IsIconic(over)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &r, 0);
    SetWindowPos(h, nullptr, r.left + (r.right - r.left - width) / 2, r.top + (r.bottom - r.top - height) / 2, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

bool register_class(const wchar_t* name, WNDPROC proc) {
    WNDCLASSEXW c{};
    c.cbSize = sizeof c;
    c.lpfnWndProc = proc;
    c.hInstance = module();
    c.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));   // IDC_ARROW
    c.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    c.lpszClassName = name;
    return RegisterClassExW(&c) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

// ---- the prompt's window ----

constexpr const wchar_t* kPromptClass = L"FXTD.RUDRA.Prompt";

struct PromptBox {
    std::wstring text, note;
    Font* font = nullptr;
    int dpi = 96;
    bool ok = false, open = true;
};

LRESULT CALLBACK prompt_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* box = reinterpret_cast<PromptBox*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    switch (m) {
        case WM_CREATE: {
            box = static_cast<PromptBox*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(box));
            child(h, L"STATIC", box->note, SS_NOPREFIX, kNote, box->font->h);
            HWND e = child(h, L"EDIT", box->text, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL, kEdit, box->font->h, WS_EX_CLIENTEDGE);
            SendMessageW(e, EM_SETLIMITTEXT, kMaxPrompt, 0);
            child(h, L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, box->font->h);
            child(h, L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, box->font->h);
            return 0;
        }
        case WM_SIZE: {
            const auto px = [&](int v) { return MulDiv(v, box->dpi, 96); };
            const int cw = LOWORD(l), ch = HIWORD(l), pad = px(12), bw = px(88), bh = px(26), nh = px(64);
            MoveWindow(GetDlgItem(h, kNote), pad, pad, cw - 2 * pad, nh, TRUE);
            MoveWindow(GetDlgItem(h, kEdit), pad, pad + nh, cw - 2 * pad, ch - 3 * pad - nh - bh, TRUE);
            MoveWindow(GetDlgItem(h, IDOK), cw - pad - 2 * bw - px(8), ch - pad - bh, bw, bh, TRUE);
            MoveWindow(GetDlgItem(h, IDCANCEL), cw - pad - bw, ch - pad - bh, bw, bh, TRUE);
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL) {
                box->ok = LOWORD(w) == IDOK;
                if (box->ok) box->text = text_of(GetDlgItem(h, kEdit));
                box->open = false;
            }
            return 0;
        case WM_CLOSE: box->open = false; return 0;
        default: return DefWindowProcW(h, m, w, l);
    }
}

bool edit_prompt(HWND owner, std::string& text, const std::string& note) {
    if (!register_class(kPromptClass, prompt_proc)) return false;
    const int dpi = dpi_at(owner);
    Font font(dpi);
    PromptBox box{wide(text), wide(note), &font, dpi};
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, kPromptClass, L"RUDRA AI fill: Prompt", WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, 10, 10, owner,
                             nullptr, module(), &box);
    if (!h) return false;
    centre(h, owner, MulDiv(520, dpi, 96), MulDiv(290, dpi, 96));
    const bool enabled = owner && IsWindowEnabled(owner);
    if (enabled) EnableWindow(owner, FALSE);
    ShowWindow(h, SW_SHOW);
    HWND e = GetDlgItem(h, kEdit);
    SetFocus(e);
    SendMessageW(e, EM_SETSEL, 0, -1);
    MSG msg;
    while (box.open) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0) PostQuitMessage(int(msg.wParam));   // the host is closing: its own loop must see it too
            break;
        }
        // Enter is OK, in the text as well: a prompt is one line. IsDialogMessage does Tab and Escape.
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && msg.hwnd == e) {
            SendMessageW(h, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (IsDialogMessageW(h, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (enabled) EnableWindow(owner, TRUE);   // before the window goes, or Windows brings another program forward
    DestroyWindow(h);
    if (box.ok) text = narrow(box.text);
    return box.ok;
}

// ---- the progress window ----

constexpr const wchar_t* kProgressClass = L"FXTD.RUDRA.Progress";

struct Bar {
    std::mutex m;
    std::function<Ui::Progress()> poll;
    std::function<std::string()> cancel;
    std::condition_variable up;
    HWND window = nullptr;
    HWND over = nullptr;
    bool started = false;
    std::thread thread;
    // The window's own thread only:
    Font* font = nullptr;
    int dpi = 96;
    bool ended = false;
    std::string said;    // why Cancel could not
};
Bar& bar() {
    static auto* b = new Bar();   // never destroyed: the host may unload in any order
    return *b;
}

void refresh_bar(HWND h) {
    Bar& b = bar();
    std::function<Ui::Progress()> poll;
    {
        std::lock_guard<std::mutex> lock(b.m);
        poll = b.poll;
    }
    if (!poll) return;
    Ui::Progress p;
    try {
        p = poll();   // reads files: outside the lock
    } catch (const std::exception& e) {
        p.text = e.what(), p.ended = true;
    }
    b.ended = p.ended;
    const std::wstring t = wide(b.said.empty() ? p.text : b.said + "\r\n" + p.text);
    HWND note = GetDlgItem(h, kNote);
    if (text_of(note) != t) SetWindowTextW(note, t.c_str());
    SendMessageW(GetDlgItem(h, kBar), PBM_SETPOS, WPARAM(int(std::clamp(p.fraction, 0.0, 1.0) * 1000.0)), 0);
    const wchar_t* label = p.ended ? L"Close" : L"Cancel";
    HWND button = GetDlgItem(h, IDCANCEL);
    if (text_of(button) != label) SetWindowTextW(button, label);
}

LRESULT CALLBACK progress_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Bar& b = bar();
    const auto px = [&](int v) { return MulDiv(v, b.dpi, 96); };
    switch (m) {
        case WM_CREATE:
            child(h, L"STATIC", L"", SS_NOPREFIX, kNote, b.font->h);
            child(h, PROGRESS_CLASSW, L"", 0, kBar, b.font->h);
            child(h, L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, b.font->h);
            SendMessageW(GetDlgItem(h, kBar), PBM_SETRANGE32, 0, 1000);
            SetTimer(h, kTimer, 500, nullptr);
            return 0;
        case WM_SIZE: {
            const int cw = LOWORD(l), ch = HIWORD(l), pad = px(12), bw = px(88), bh = px(26);
            MoveWindow(GetDlgItem(h, kNote), pad, pad, cw - 2 * pad, ch - 4 * pad - bh - px(14), TRUE);
            MoveWindow(GetDlgItem(h, kBar), pad, ch - 2 * pad - bh - px(14), cw - 2 * pad, px(14), TRUE);
            MoveWindow(GetDlgItem(h, IDCANCEL), cw - pad - bw, ch - pad - bh, bw, bh, TRUE);
            return 0;
        }
        case WM_TIMER:
            if (IsWindowVisible(h)) refresh_bar(h);
            return 0;
        case kShow:
            b.said.clear();
            refresh_bar(h);
            ShowWindow(h, SW_SHOWNOACTIVATE);
            SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            return 0;
        case WM_COMMAND:
            if (LOWORD(w) != IDCANCEL) return 0;
            if (b.ended) {
                ShowWindow(h, SW_HIDE);
            } else {
                std::function<std::string()> cancel;
                {
                    std::lock_guard<std::mutex> lock(b.m);
                    cancel = b.cancel;
                }
                try {
                    b.said = cancel ? cancel() : std::string();
                } catch (const std::exception& e) {
                    b.said = e.what();
                }
                refresh_bar(h);
            }
            return 0;
        case WM_CLOSE: ShowWindow(h, SW_HIDE); return 0;   // the fill goes on; Refresh status shows this again
        case kQuit: DestroyWindow(h); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: return DefWindowProcW(h, m, w, l);
    }
}

void progress_thread() {
    Bar& b = bar();
    b.dpi = dpi_at(b.over);
    Font font(b.dpi);
    b.font = &font;
    INITCOMMONCONTROLSEX cc{sizeof cc, ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&cc);
    HWND h = nullptr;
    if (register_class(kProgressClass, progress_proc)) {
        // Above the host's windows but not owned by them: an owner in another thread would tie the two message queues.
        h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kProgressClass, L"RUDRA AI fill", WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, 10, 10,
                            nullptr, nullptr, module(), nullptr);
        if (h) centre(h, b.over, MulDiv(460, b.dpi, 96), MulDiv(190, b.dpi, 96));
    }
    {
        std::lock_guard<std::mutex> lock(b.m);
        b.window = h;
        b.started = true;
    }
    b.up.notify_all();
    MSG msg;
    while (h && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(h, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    std::lock_guard<std::mutex> lock(b.m);
    b.window = nullptr;
    b.font = nullptr;
}

void show_progress(HWND over, std::function<Ui::Progress()> poll, std::function<std::string()> cancel) {
    Bar& b = bar();
    std::unique_lock<std::mutex> lock(b.m);
    b.poll = std::move(poll), b.cancel = std::move(cancel);
    if (!b.thread.joinable()) {
        b.over = over;
        b.started = false;
        b.thread = std::thread(progress_thread);
        b.up.wait(lock, [&] { return b.started; });
    }
    if (b.window) PostMessageW(b.window, kShow, 0, 0);
}

void hide_progress() {
    Bar& b = bar();
    std::lock_guard<std::mutex> lock(b.m);
    b.poll = nullptr, b.cancel = nullptr;
    if (b.window) PostMessageW(b.window, WM_CLOSE, 0, 0);
}

}  // namespace

Ui windows_ui(void* owner_handle) {
    HWND owner = static_cast<HWND>(owner_handle);
    if (!owner || !IsWindow(owner)) owner = GetActiveWindow();
    if (owner) owner = GetAncestor(owner, GA_ROOT);
    Ui ui;
    ui.edit_prompt = [owner](std::string& text, const std::string& note) { return edit_prompt(owner, text, note); };
    ui.message = [owner](const std::string& t) { MessageBoxW(owner, wide(t).c_str(), L"RUDRA AI fill", MB_OK | MB_ICONINFORMATION); };
    ui.confirm = [owner](const std::string& t) {
        return MessageBoxW(owner, wide(t).c_str(), L"RUDRA AI fill", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) == IDOK;
    };
    ui.progress = [owner](std::function<Ui::Progress()> poll, std::function<std::string()> cancel) {
        show_progress(owner, std::move(poll), std::move(cancel));
    };
    ui.close_progress = hide_progress;
    return ui;
}

void close_windows() {
    Bar& b = bar();
    std::thread t;
    {
        std::lock_guard<std::mutex> lock(b.m);
        if (!b.thread.joinable()) return;
        b.poll = nullptr, b.cancel = nullptr;
        if (b.window) PostMessageW(b.window, kQuit, 0, 0);
        t = std::move(b.thread);
    }
    t.join();
    UnregisterClassW(kPromptClass, module());
    UnregisterClassW(kProgressClass, module());
}

}  // namespace rudra_adobe
