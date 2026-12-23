#pragma once
// What RUDRA does before and around QApplication so that it starts the same
// on every machine and leaves a record when it does not.

#include <filesystem>
#include <string>
#include <vector>

#include <QString>

#include <functional>

namespace rudra::app {

// The folder the running executable is in (before QApplication exists).
std::filesystem::path executable_dir();

// The names the settings, queue, autosaves and model folders are kept under. A build with
// RUDRA_STUDIO_PREVIEW=ON has its own, with its settings beside the program; every other build is RUDRA.
void apply_app_identity();

// The platform plugins this build ships: <exe>/platforms on Windows and Linux
// packages, <bundle>/Contents/PlugIns/platforms on macOS. Empty when there is
// none beside the executable (a development build on the system's Qt).
std::filesystem::path shipped_platforms_dir(const std::filesystem::path& exe_dir);

// A packaged RUDRA carries its own Qt plugins, so Qt settings left in the
// environment by other software (a conda env with PyQt, a Qt SDK, an earlier
// test run's QT_QPA_PLATFORM=offscreen) must not steer it: on 9 Oct 2026 one
// stopped beta 3 with "no Qt platform plugin could be initialized". Call
// before QApplication. QT_PLUGIN_PATH and QT_QPA_PLATFORM_PLUGIN_PATH are
// dropped, and QT_QPA_PLATFORM too unless it names a plugin in
// `platforms_dir`. Nothing changes when `platforms_dir` is empty. Returns one
// line per variable ignored, for the log.
std::vector<std::string> ignore_foreign_qt_environment(const std::filesystem::path& platforms_dir);

// The app's log file: <dir>/rudra.log, rotated at startup to rudra.1.log ...
// rudra.<keep>.log once it passes `max_bytes`. Qt's own messages and every
// line of the window's log go to it with a time stamp. Returns the file's
// path, or empty if it could not be opened (the app runs on without one).
QString install_app_log(const QString& dir, qint64 max_bytes = 5 << 20, int keep = 3);

// One line to the log file, if one is installed; a no-op otherwise.
void app_log_line(const QString& line);

// The installed log file, or empty.
QString app_log_path();

// 1.5 (4 Dec 2026): Qt's own warnings and errors also go to this, from whichever thread they come on (the Log
// panel queues them to its own). Empty clears it. Debug and info messages are only in the file.
void set_app_log_sink(std::function<void(bool error, const QString& message)> sink);

// RC1 (19 Dec 2026): on macOS and Linux, QApplication sets the C locale from the user's (Qt calls setlocale(LC_ALL,
// "")), and with a comma-decimal locale std::strtod read "23.976" as 23 and std::to_string(0.5) wrote "0,500000", in
// the frame rates, filter arguments and JSON the app passes on. Call right after constructing QApplication: numbers
// in C and C++ go back to the "C" locale, as Qt's documentation advises. QLocale (what the interface shows) is not
// affected. Windows never changes it; the call is harmless there.
void keep_c_numbers();

}  // namespace rudra::app
