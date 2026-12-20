// Disc 2 of Halo 4 holds two content packages (3.6 GB together) that a console copies to its storage:
// War Games (the multiplayer maps and Forge) and Spartan Ops Season 1. Disc 1, the one this port
// runs, holds the executable, the campaign and the menus.
//
// The packages are used where they are, in the app's own folder, and not unpacked: an unpacked copy
// would need another 3.6 GB. "Installing" one only writes its header and a note of where it is, so
// it is done again at every start. That also keeps the note right when iOS moves the app's folder,
// as it does with each new build. Without them the game starts and offers the campaign only.

#pragma once

#include <chrono>
#include <filesystem>
#include <system_error>

#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/xam/content_manager.h>

namespace halo4 {

inline constexpr const char* kInstallPackages[] = {
    "6EA75209998E503CD58BDF9618ED283156A2D8EE4D",  // War Games
    "E25A9996DBF25D25C7C6235FFD30BAF4E5D543044D",  // Spartan Ops Season 1.0
};

// Registers the packages found in the app root. Runs before the guest starts.
inline void InstallDiscContent(rex::kernel::TitleRuntime& title,
                               const std::filesystem::path& app_root) {
  const auto start = std::chrono::steady_clock::now();
  int installed = 0;
  for (const char* name : kInstallPackages) {
    const std::filesystem::path source = app_root / name;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(source, ec)) {
      REXLOG_WARN("Disc 2's package '{}' is not there", source.string());
      continue;
    }
    rex::xam::InstallOptions options;
    options.require_running_title = false;
    options.extract = false;
    if (auto result = title.GetContentManager().InstallContent(source, options); !result) {
      REXLOG_ERROR("Package '{}' failed: {}", name, result.error().GetDescription());
      continue;
    }
    ++installed;
  }
  REXLOG_INFO("Disc 2: {} of {} packages ready in {} ms", installed,
              std::size(kInstallPackages),
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now() - start)
                  .count());
}

}  // namespace halo4
