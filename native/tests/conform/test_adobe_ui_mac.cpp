// AI fill's windows on a Mac (25 Dec 2026), without Adobe's SDK: adobe/adobe_ui_mac.mm opened, read and pressed.
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>

#include "adobe_host_window.hpp"
#include "adobe_ui_win.hpp"

using host_window::click;
using host_window::Part;
using host_window::text;
using host_window::Window;

namespace {

std::thread when_window(const char* name, std::function<void(Window)> act) {
    return std::thread([=] {
        for (int i = 0; i < 400; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(25)))
            if (Window w = host_window::find(name)) return act(w);
        ADD_FAILURE() << "no window " << name;
    });
}

class AdobeUiMac : public ::testing::Test {
protected:
    void SetUp() override { host_window::start(); }
    void TearDown() override { rudra_adobe::close_windows(); }
    rudra_adobe::Ui ui = rudra_adobe::windows_ui(nullptr);
};

}  // namespace

TEST_F(AdobeUiMac, ThePromptIsReadAndEscapeLeavesIt) {
    std::string prompt = "ciel cl\xC3\xA9ment", opened, note;
    auto t = when_window("FXTD.RUDRA.Prompt", [&](Window w) {
        opened = text(w, Part::edit), note = text(w, Part::note);
        host_window::type(w, "\xD8\xB3\xD9\x85\xD8\xA7\xD8\xA1");
        click(w, Part::ok);
    });
    EXPECT_TRUE(ui.edit_prompt(prompt, "What the clipped areas show."));
    host_window::join(std::move(t));
    EXPECT_EQ(opened, "ciel cl\xC3\xA9ment");
    EXPECT_EQ(note, "What the clipped areas show.");
    EXPECT_EQ(prompt, "\xD8\xB3\xD9\x85\xD8\xA7\xD8\xA1");
    t = when_window("FXTD.RUDRA.Prompt", [](Window w) {
        host_window::type(w, "other");
        host_window::escape(w);
    });
    EXPECT_FALSE(ui.edit_prompt(prompt, ""));
    host_window::join(std::move(t));
    EXPECT_EQ(prompt, "\xD8\xB3\xD9\x85\xD8\xA7\xD8\xA1");
}

// Suggest prompt waits on the thread the windows live on: the window still moves, and Cancel still ends the wait.
TEST_F(AdobeUiMac, TheProgressWindowIsServedWhileItsThreadWaits) {
    std::atomic<int> asked{0};
    std::atomic<bool> stop{false};
    ui.progress([&] { return ++asked, rudra_adobe::Ui::Progress{"reading", 0.1, false}; }, [&] { return stop = true, std::string(); });
    std::thread t = when_window("FXTD.RUDRA.Progress", [&](Window w) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        click(w, Part::cancel);
    });
    int turns = 0;
    for (; turns < 100 && !stop; ++turns, std::this_thread::sleep_for(std::chrono::milliseconds(100))) ui.serve();   // no pause()
    EXPECT_TRUE(stop) << "Cancel was not heard";
    EXPECT_GE(asked, 2);
    ui.close_progress();
    host_window::join(std::move(t));
    EXPECT_EQ(host_window::find("FXTD.RUDRA.Progress"), nullptr);
    std::string prompt = "a";   // the session is over: another window can be modal
    t = when_window("FXTD.RUDRA.Prompt", [](Window w) { click(w, Part::ok); });
    EXPECT_TRUE(ui.edit_prompt(prompt, ""));
    host_window::join(std::move(t));
}

TEST_F(AdobeUiMac, TheProgressWindowFollowsCancelsAndCloses) {
    std::atomic<int> asked{0}, cancelled{0};
    ui.progress(
        [&] {
            ++asked;
            return cancelled ? rudra_adobe::Ui::Progress{"Cancelled.", 0.5, true} : rudra_adobe::Ui::Progress{"collecting", 0.5, false};
        },
        [&] { return ++cancelled, std::string(); });
    host_window::pause(1300);
    Window w = host_window::find("FXTD.RUDRA.Progress");
    ASSERT_NE(w, nullptr);
    EXPECT_GE(asked, 2);
    EXPECT_EQ(text(w, Part::note), "collecting");
    EXPECT_EQ(text(w, Part::cancel), "Cancel");
    click(w, Part::cancel);
    EXPECT_EQ(cancelled, 1);
    EXPECT_EQ(text(w, Part::note), "Cancelled.");
    EXPECT_EQ(text(w, Part::cancel), "Close");
    click(w, Part::cancel);
    EXPECT_FALSE(host_window::visible(w));
    const int before = asked;
    host_window::pause(1200);
    EXPECT_EQ(asked, before) << "a hidden window asks nothing";
    // A state that cannot be read is said, and ends it.
    ui.progress([]() -> rudra_adobe::Ui::Progress { throw std::runtime_error("no folder"); }, nullptr);
    host_window::pause(300);
    EXPECT_EQ(text(w, Part::note), "no folder");
    EXPECT_EQ(text(w, Part::cancel), "Close");
    ui.close_progress();
    EXPECT_FALSE(host_window::visible(w));
}
