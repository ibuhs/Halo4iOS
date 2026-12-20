// Halo 4 keeps its preferences, checkpoints and saved games on the console's two utility drives,
// "cache0:" and "cache1:". On a console they are raw disk partitions that the game formats and mounts
// through the disk driver, which the runtime does not have: every file on them failed to open.
//
// Here they are two ordinary folders in the app's own folder, linked before the game starts. The
// game's own mount, flush and unmount calls then only answer that all is well (game_fixes.cpp).

#pragma once

#include <filesystem>
#include <string>
#include <system_error>

#include <rex/filesystem/file_system.h>
#include <rex/filesystem/mount.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>

namespace halo4 {

inline void MountUtilityDrives(rex::kernel::TitleRuntime& title,
                               const std::filesystem::path& app_root) {
  for (const char* name : {"cache0", "cache1"}) {
    const std::filesystem::path folder = app_root / "utility" / name;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const std::string device = std::string("\\Device\\Halo4\\") + name;
    auto& files = title.GetFileSystem();
    if (auto mounted = files.Mount({device, rex::filesystem::ProviderType::kHostDirectory, folder,
                                    rex::filesystem::MountFlags::kWritable, {}});
        !mounted) {
      REXLOG_ERROR("Utility drive {}: {}", name, mounted.error().GetDescription());
      continue;
    }
    if (auto linked = files.Link(std::string(name) + ":", device); !linked) {
      REXLOG_ERROR("Utility drive {}: {}", name, linked.error().GetDescription());
      continue;
    }
    REXLOG_INFO("Utility drive {}: ready", name);
  }
}

}  // namespace halo4
