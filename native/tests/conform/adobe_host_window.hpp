#pragma once
// What the Adobe tests need of the system (25 Dec 2026): the plug-in loaded, and its windows found, read and pressed, from
// the test's own thread or another. adobe_host_window_win.cpp and adobe_host_window_mac.mm. Texts are UTF-8.
#include <string>
#include <thread>

namespace host_window {

using Window = void*;
enum class Part { note, edit, ok, cancel };

void start();   // the windowing, before a window (load does it)
void* load(const std::string& plugin, const char* symbol);   // the symbol's address; null when either is missing
void unload();
void environment(const std::string& name, const std::string& value);   // "" takes it out

Window find(const std::string& name);                     // a visible window by its name (FXTD.RUDRA.Prompt, ...), or null
bool visible(Window w);
std::string text(Window w, Part part);
void type(Window w, const std::string& text);             // the prompt's text, replaced
void click(Window w, Part button);                        // and what it did is done, unless the window is modal
void escape(Window w);                                    // the Escape key, in the prompt's text

// Waiting on the test's thread: on a Mac that is the thread the windows live on, so it has to go on serving them.
void pause(int ms);
void join(std::thread t);

}  // namespace host_window
