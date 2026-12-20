// Engine commands for the macOS build only; the iOS app does not contain them.
//
// "cmd <text>" in the input script (input_script.cpp) queues a line here. The game's main thread runs
// it at the start of its next main loop pass:
//
//   .peek <hex> [words]           print guest memory; each leading * follows one pointer
//   .poke <hex> <hex>             store a word
//   .stall <seconds>              hold the main loop (looks for a hang watchdog)
//   map <name> <id> <start> <zone set>
//                                 start a campaign map at one of its start points, with the options of
//                                 the last campaign start (local/tools/map.py fills in the numbers)
//
// Every start of a map also writes its options to mac-run/options-<n>.bin.
//
// Addresses belong to default.xex 0.0.0.15 (title 4D530919, media 1C9D20BC).

#include "halo4_pch.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

REX_EXTERN(__imp__sub_823BA4E0);  // main_game_change(options)
REX_EXTERN(__imp__sub_8230D5A8);  // the main loop's check for a pending map change

// The lobby still says "main menu" when a map was started by command, and its state machine would go back there.
static std::atomic<bool> g_map_by_command{false};
REX_EXTERN(__imp__sub_821FB3F0);
REX_HOOK_RAW(sub_821FB3F0) {
  if (!g_map_by_command) __imp__sub_821FB3F0(ctx, base);
}

namespace {

constexpr uint32_t kMainGlobals = 0x842662A8;   // +271 change wanted, +272 end the game instead, +288 options
constexpr uint32_t kOptionsSize = 0x2D0C0;
constexpr uint32_t kScenarioPath = 0x1C834;     // 260 characters
constexpr uint32_t kMapId = 0x1C830;
constexpr uint32_t kZoneSetName = 0x1C938;      // 128 characters
constexpr uint32_t kStartPoint = 0x1C9D4;       // halfword, counted from 0 in maps/info/<map>.mapinfo

std::mutex g_lock;
std::vector<std::string> g_commands;
std::vector<uint8_t> g_campaign;  // the options of the last campaign start

bool Readable(uint32_t address) {
  return address % 4 == 0 && address >= 0x40000000 && address < 0xFFFF0000;
}

uint32_t Resolve(uint8_t* base, const std::string& text) {
  const size_t stars = text.find_first_not_of('*');
  if (stars == std::string::npos) return 0;
  std::istringstream parts(text.substr(stars));
  std::string part;
  uint32_t at = 0;
  for (size_t i = 0; std::getline(parts, part, '+'); ++i) {
    if (i > 0 && i <= stars) {
      if (!Readable(at)) return 0;
      at = REX_LOAD_U32(at);
    }
    at += static_cast<uint32_t>(std::strtoul(part.c_str(), nullptr, 16));
  }
  return Readable(at) ? at : 0;
}

void Run(uint8_t* base, const std::string& line) {
  std::istringstream in(line);
  std::string verb, first;
  in >> verb >> first;
  if (verb == ".peek") {
    int words = 4;
    in >> words;
    const uint32_t at = Resolve(base, first);
    std::printf("peek %08X:", at);
    for (int i = 0; at && i < words; ++i) std::printf(" %08X", REX_LOAD_U32(at + 4 * i));
    std::printf("\n");
  } else if (verb == ".poke") {
    std::string value;
    in >> value;
    if (const uint32_t at = Resolve(base, first)) {
      REX_STORE_U32(at, static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 16)));
    }
  } else if (verb == ".stall") {
    std::printf("stall %s s\n", first.c_str());
    std::fflush(stdout);
    sleep(static_cast<unsigned>(std::atoi(first.c_str())));
  } else if (verb == ".options") {
    // Options kept from a start out of the menus (../mac-run/options-N.bin), for other modes than the campaign.
    if (FILE* file = std::fopen(first.c_str(), "rb")) {
      g_campaign.resize(kOptionsSize);
      if (std::fread(g_campaign.data(), 1, kOptionsSize, file) != kOptionsSize) g_campaign.clear();
      std::fclose(file);
    }
    std::printf("options %s: %zu bytes\n", first.c_str(), g_campaign.size());
  } else if (verb == "map") {
    if (g_campaign.empty()) {
      // Options kept from an earlier campaign start.
      if (FILE* file = std::fopen("../mac-run/campaign-options.bin", "rb")) {
        g_campaign.resize(kOptionsSize);
        if (std::fread(g_campaign.data(), 1, kOptionsSize, file) != kOptionsSize) g_campaign.clear();
        std::fclose(file);
      }
    }
    if (g_campaign.empty()) {
      std::printf("map: no campaign start seen yet\n");
    } else {
      unsigned id = 0, point = 0;
      std::string zone_set;
      in >> id >> point >> zone_set;
      const uint32_t options = kMainGlobals + 288;
      uint8_t* to = REX_RAW_ADDR(options);
      const std::string path = first.find(':') == std::string::npos ? "d:\\maps\\" + first : first;
      std::memcpy(to, g_campaign.data(), g_campaign.size());
      std::memset(to + kScenarioPath, 0, 260);
      std::memcpy(to + kScenarioPath, path.data(), path.size());
      std::memset(to + kZoneSetName, 0, 128);
      std::memcpy(to + kZoneSetName, zone_set.data(), zone_set.size());
      REX_STORE_U32(options + kMapId, id);
      REX_STORE_U16(options + kStartPoint, static_cast<uint16_t>(point));
      REX_STORE_U8(kMainGlobals + 272, 0);
      REX_STORE_U8(kMainGlobals + 271, 1);
      g_map_by_command = true;
      std::printf("map: %s start point %u %s\n", path.c_str(), point, zone_set.c_str());
    }
  } else {
    std::printf("unknown command: %s\n", line.c_str());
  }
  std::fflush(stdout);
}

}  // namespace

void RunEngineCommand(const std::string& text) {
  std::lock_guard lock(g_lock);
  g_commands.push_back(text);
}

REX_HOOK_RAW(sub_8230D5A8) {
  std::vector<std::string> commands;
  {
    std::lock_guard lock(g_lock);
    commands.swap(g_commands);
  }
  for (const std::string& command : commands) Run(base, command);
  __imp__sub_8230D5A8(ctx, base);
}

REX_HOOK_RAW(sub_823BA4E0) {
  static int count = 0;
  if (const uint32_t options = ctx.r3.u32) {
    const uint8_t* from = REX_RAW_ADDR(options);
    char path[64];
    std::snprintf(path, sizeof path, "../mac-run/options-%d.bin", count++);
    if (FILE* file = std::fopen(path, "wb")) {
      std::fwrite(from, 1, kOptionsSize, file);
      std::fclose(file);
    }
    std::printf("map start %s: mode %u, %.200s, start point %d %.100s\n", path, REX_LOAD_U32(options),
                reinterpret_cast<const char*>(from + kScenarioPath),
                static_cast<int16_t>(REX_LOAD_U16(options + kStartPoint)),
                reinterpret_cast<const char*>(from + kZoneSetName));
    std::fflush(stdout);
    if (REX_LOAD_U32(options) == 1) g_campaign.assign(from, from + kOptionsSize);
  } else {
    std::printf("map start: none\n");
    std::fflush(stdout);
  }
  __imp__sub_823BA4E0(ctx, base);
}

// The game's own consistency check in its frame pacing: counts a failure at 0x8407F5A0. Says which one.
REX_EXTERN(__imp__sub_825FB340);
REX_HOOK_RAW(sub_825FB340) {
  static std::atomic<int> shown{0};
  if ((ctx.r3.u32 & 0xFF) == 0 && shown < 200) {
    ++shown;
    std::printf("failed check, called from %08X\n", static_cast<unsigned>(ctx.lr));
    std::fflush(stdout);
  }
  __imp__sub_825FB340(ctx, base);
}

// What each step of loading a map answered.
#define TRACE_LOAD(address, text)                                                          \
  REX_EXTERN(__imp__sub_##address);                                                        \
  REX_HOOK_RAW(sub_##address) {                                                            \
    __imp__sub_##address(ctx, base);                                                       \
    if (g_loading) {                                                                       \
      std::printf("load: %s answered %u\n", text, static_cast<unsigned>(ctx.r3.u32));      \
      std::fflush(stdout);                                                                 \
    }                                                                                      \
  }
namespace { thread_local bool g_loading = false; }
REX_EXTERN(__imp__sub_823BABA0);
REX_HOOK_RAW(sub_823BABA0) {
  g_loading = true;
  __imp__sub_823BABA0(ctx, base);
  g_loading = false;
  std::printf("load: done, answered %u\n", static_cast<unsigned>(ctx.r3.u32 & 0xFF));
  std::fflush(stdout);
}
TRACE_LOAD(823462F8, "copy state")
TRACE_LOAD(82346100, "copy")
TRACE_LOAD(82326DB8, "tags")
TRACE_LOAD(82327380, "zone set")

// Asks for the end of the running game; the reason says why.
REX_EXTERN(__imp__sub_827E50D0);
REX_HOOK_RAW(sub_827E50D0) {
  std::printf("game aborted: reason %u, from %08X\n", static_cast<unsigned>(ctx.r3.u32), static_cast<unsigned>(ctx.lr));
  std::fflush(stdout);
  __imp__sub_827E50D0(ctx, base);
}

// Who asks for a map (or for the main menu): the callers, from the guest stack.
namespace {
void PrintCallers(const char* what, PPCContext& ctx, uint8_t* base) {
  std::printf("%s %08X, from %08X", what, ctx.r3.u32, static_cast<unsigned>(ctx.lr));
  uint32_t frame = ctx.r1.u32;
  for (int i = 0; i < 8 && frame; ++i) {
    frame = REX_LOAD_U32(frame);
    if (frame < 0x10000) break;
    std::printf(" %08X", REX_LOAD_U32(frame - 8));
  }
  std::printf("\n");
  std::fflush(stdout);
}
}  // namespace
#define TRACE_CALLERS(address)                   \
  REX_EXTERN(__imp__sub_##address);              \
  REX_HOOK_RAW(sub_##address) {                  \
    PrintCallers("request " #address, ctx, base); \
    __imp__sub_##address(ctx, base);             \
  }
TRACE_CALLERS(823BA418)
TRACE_CALLERS(823BBB28)
