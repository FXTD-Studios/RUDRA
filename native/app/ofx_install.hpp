#pragma once
// Help > Install the OFX plug-in for Resolve and Nuke (26 Nov 2026).
//
// Every RUDRA package carries the plug-in beside the app (ofx/RUDRA.ofx.bundle, and ofx/nuke for Nuke's toolbar;
// on a Mac in RUDRA.app/Contents/PlugIns/ofx, where codesign signs it with the app). Installing it is three steps, the first needing an administrator:
//   1. the bundle into the system's OFX folder, where Resolve and Nuke look (C:\Program Files\Common Files\OFX\Plugins,
//      /Library/OFX/Plugins, /usr/OFX/Plugins);
//   2. ofx_engine.json, the per-user file that tells the plug-in where this RUDRA's engine, learned model and AI fill
//      are (ofx/engine_client.cpp engine_config_path, read the same way);
//   3. Nuke's toolbar icon: ofx/nuke into ~/.nuke/RUDRA and one line in ~/.nuke/init.py.
// This file has no Qt: what to copy, what to write and the command that copies, each testable alone. The window
// (main_window.cpp install_ofx) asks, runs the command and says what happened.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace rudra::app {

// The plug-in this RUDRA carries: <app>/ofx/RUDRA.ofx.bundle, or <app>/../PlugIns/ofx/RUDRA.ofx.bundle (a Mac
// app's Contents/MacOS). Empty when the package has none (a development build: tmp\BUILD_OFX.ps1).
std::filesystem::path shipped_ofx_bundle(const std::filesystem::path& app_dir);
// Nuke's toolbar files beside it (ofx/nuke: menu.py and the RUDRA mark); empty when there are none.
std::filesystem::path shipped_nuke_menu(const std::filesystem::path& app_dir);

// Where OFX hosts look for plug-ins on this system (RUDRA_OFX_PLUGIN_DIR first, for tests).
std::filesystem::path system_ofx_dir();

// The version written into a bundle at build time (Contents/Resources/version.txt); "" when it has none.
std::string ofx_bundle_version(const std::filesystem::path& bundle);

enum class OfxInstalled { None, Older, Same, Newer };
// The installed bundle against the shipped one, by their version.txt ("1.3.10" > "1.3.9"). 25 Dec 2026: Same only with the
// same bytes too: a package built again under one version (a fix tried before its release) is Older, and is replaced.
OfxInstalled ofx_installed(const std::filesystem::path& shipped, const std::filesystem::path& installed);

// What the plug-in needs from this RUDRA. Empty paths are left out; the plug-in then says what is missing.
struct OfxEngineSettings {
    std::filesystem::path cli, package;   // rudra-native and the learned ACES 2.0 package (aces_engine_config)
    std::string runtime = "onnxruntime", device = "cpu";
    struct GenFill {
        std::filesystem::path python, repo, base, lora;   // genfill_setup(), AI fill v5 only
        std::filesystem::path florence;                    // 1.3.2: Florence-2 for Suggest prompt; empty when not set up
    };
    std::optional<GenFill> genfill;
};
// The file's text, as ofx/engine_client.cpp reads it (cli, package, runtime, device, path_prepend, genfill).
std::string ofx_engine_json(const OfxEngineSettings& s);

// Does macOS's mark of a downloaded file (com.apple.quarantine) sit on the installed plug-in? A host may then refuse to load
// it, so it is copied again, which clears the mark, also when nothing else differs. False on other systems.
bool quarantined(const std::filesystem::path& installed);

// The command that copies `bundle` into `dest_dir` as an administrator, replacing an older RUDRA.ofx.bundle there:
// Windows, the arguments of an elevated powershell.exe (ShellExecute "runas"); a Mac, osascript's "with
// administrator privileges"; Linux, pkexec. `error_file`: where the command writes why it failed (Windows).
std::vector<std::string> elevated_copy_command(const std::filesystem::path& bundle, const std::filesystem::path& dest_dir,
                                               const std::filesystem::path& error_file);

// The OFX hosts among running processes' names (Nuke13.2.exe, Resolve, ...): they lock a loaded plug-in.
std::vector<std::string> ofx_hosts_running(const std::vector<std::string>& process_names);

// Nuke: the line ~/.nuke/init.py needs to load ~/.nuke/RUDRA, and whether `init_text` has it.
std::string nuke_init_line();
bool nuke_init_has_rudra(const std::string& init_text);

// ---- Help > Install the After Effects and Premiere Pro plug-in (20 Dec 2026) ----------------------------------------
// A Windows package built with Adobe's SDK (scripts/PACKAGE_WINDOWS.ps1 -AdobeSdk) carries RUDRA.aex beside the app, in
// adobe/. Both apps read it from Adobe's shared MediaCore folder, which needs an administrator, as the OFX folder does:
// <Program Files>\Adobe\Common\Plug-ins\7.0\MediaCore\FXTD\RUDRA.aex. 23 Dec 2026: the same settings
// file as the OFX plug-in's is written too (ofx_engine.json), for the learned route and AI fill.
// 25 Dec 2026: on a Mac it is a bundle, RUDRA.app/Contents/PlugIns/adobe/RUDRA.plugin (package_mac.sh with the SDK), for
// /Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/FXTD.

// The plug-in this RUDRA carries: <app>/adobe/RUDRA.aex, on a Mac <app>/../PlugIns/adobe/RUDRA.plugin; empty when the package has none (no SDK at build time).
std::filesystem::path shipped_adobe_plugin(const std::filesystem::path& app_dir);
// Where After Effects and Premiere Pro read plug-ins on this system (RUDRA_ADOBE_PLUGIN_DIR first, for tests); empty on
// systems Adobe's apps do not run on (Linux).
std::filesystem::path system_adobe_dir();
// The installed plug-in against the shipped one: Same when the bytes match, of every file of a Mac's bundle; Older otherwise
// (a different one is replaced, whatever its version), None when there is none.
OfxInstalled adobe_installed(const std::filesystem::path& shipped, const std::filesystem::path& installed);
// The command that copies `plugin` (a file, or a Mac's bundle) into `dest_dir` as an administrator, replacing the one there (Windows: an
// elevated powershell.exe's arguments, as elevated_copy_command). `error_file`: where it writes why it failed.
std::vector<std::string> elevated_file_copy_command(const std::filesystem::path& plugin, const std::filesystem::path& dest_dir,
                                                    const std::filesystem::path& error_file);
// After Effects, Premiere Pro and Media Encoder among running processes' names: they hold a loaded plug-in open.
std::vector<std::string> adobe_hosts_running(const std::vector<std::string>& process_names);

}  // namespace rudra::app
