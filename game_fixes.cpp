// Halo 4: game-specific host code.
//
// Every address belongs to default.xex 0.0.0.15 of Disc 1 (title 4D530919, media 1C9D20BC). Disc 2 holds
// the same program under another header.

#include "halo4_pch.h"

#include <sched.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <unordered_set>

#include <rex/kernel/heap.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>

namespace halo4 {
void ResetGameFixes();
}

namespace {

using Clock = std::chrono::steady_clock;

void SleepMicroseconds(long microseconds) {
  const timespec pause = {0, microseconds * 1000};
  nanosleep(&pause, nullptr);
}

}  // namespace

// The game numbers its frames and keeps the last eight in a ring. Before it starts a frame, sub_825FC3B0
// waits until the one before has been shown, but at most 1000 ms; then it goes on anyway. A console frame
// never takes that long. Here one does while many new shaders are built, or while the app is in the
// background, and the game then reuses ring entries still in use and retires a frame twice. The second time
// completes ticket 0 of Direct3D's queue of asynchronous command buffers, which clears a bit of its ticket
// counter, and the GPU waits for a ticket that never comes: the picture stands still for good. The wait now
// lasts until the frame is done. The game counts its failed checks at 0x8407F5A0.
constexpr uint32_t kFrameWaitReturn = 0x825FC424;
REX_EXTERN(__imp__sub_82B267D0);  // WaitForSingleObject(handle, milliseconds)
REX_HOOK_RAW(sub_82B267D0) {
  if (ctx.lr == kFrameWaitReturn) ctx.r4.s64 = -1;
  __imp__sub_82B267D0(ctx, base);
}

// DbgBreakPoint. The game's BLOCK_DETECT thread (sub_82333948) calls it when the main loop or another thread it
// watches has not moved for a few seconds. The runtime answers with a real trap, which would end the app while
// a first launch builds its shaders or after a stay in the background, so the call only leaves a line.
REX_HOOK_RAW(sub_8308E5D8) {
  REXLOG_WARN("Break point in the game's code passed over, called from {:08X}", static_cast<uint32_t>(ctx.lr));
}

// The graphics interrupt handler the game's Direct3D registers. The console raises the vertical blank and the
// swap interrupt on one core, so one always finishes before the other starts, and both retire frames in the
// ring above (sub_825FBCE8, sub_825FBEE8). The runtime raises them from two host threads, so they take turns
// here. A precaution: they were never caught overlapping.
REX_EXTERN(__imp__sub_830992F8);
REX_HOOK_RAW(sub_830992F8) {
  static std::recursive_mutex interrupt;
  const std::lock_guard<std::recursive_mutex> lock(interrupt);
  __imp__sub_830992F8(ctx, base);
}

// The XDK Direct3D library waits for the GPU (ring buffer space, fences) in loops that call
// sub_8309B788 with a wait record its callers keep on their stack. It pauses with 32 db16cyc
// instructions, checks for a GPU hang, and returns 1 to keep waiting. The pause translates to
// nothing, so a waiting thread would spin a whole core. A check that says "keep waiting" yields
// during the first millisecond of a wait, so short waits end as soon as the GPU catches up, and
// sleeps 0.1 ms at a time after that. Checks more than 1 ms apart belong to different waits.
REX_EXTERN(__imp__sub_8309B788);
REX_HOOK_RAW(sub_8309B788) {
  thread_local u32 wait_record = 0;
  thread_local Clock::time_point wait_started;
  thread_local Clock::time_point last_check;
  const u32 record = ctx.r3.u32;
  __imp__sub_8309B788(ctx, base);
  if (ctx.r3.u32 == 0) {
    wait_record = 0;
    return;
  }
  const auto now = Clock::now();
  if (record != wait_record || now - last_check > std::chrono::milliseconds(1)) {
    wait_record = record;
    wait_started = now;
  }
  if (now - wait_started < std::chrono::milliseconds(1)) {
    sched_yield();
  } else {
    SleepMicroseconds(100);
  }
  last_check = Clock::now();
}

// Thread names. The game names its threads from outside (the SetThreadName exception through
// RaiseException, sub_8308E450). In the runtime a new thread stores its own first name before it
// enters guest code; when both happen at the same moment, the same string is freed twice and the
// app aborts. Names only serve debuggers, so one that arrives before the thread has reached its
// XAPI entry (sub_82B302D8) is dropped.
namespace {
std::mutex g_thread_lock;
std::unordered_set<u32> g_started_threads;
}  // namespace

// Called by the hosts before the title starts: Xenith runs it more than once in one process.
void halo4::ResetGameFixes() {
  std::lock_guard guard(g_thread_lock);
  g_started_threads.clear();
}

REX_EXTERN(__imp__sub_82B302D8);
REX_HOOK_RAW(sub_82B302D8) {
  const u32 thread = REX_LOAD_U32(ctx.r13.u32 + 256);
  {
    std::lock_guard guard(g_thread_lock);
    g_started_threads.insert(REX_LOAD_U32(thread + 332));
  }
  __imp__sub_82B302D8(ctx, base);
}

REX_EXTERN(__imp__sub_8308E450);
REX_HOOK_RAW(sub_8308E450) {
  constexpr u32 kSetThreadName = 0x406D1388;
  if (ctx.r3.u32 == kSetThreadName && ctx.r6.u32 != 0 && REX_LOAD_U32(ctx.r6.u32) == 0x1000) {
    const u32 target = REX_LOAD_U32(ctx.r6.u32 + 8);
    if (target != ~u32{0}) {
      std::lock_guard guard(g_thread_lock);
      if (!g_started_threads.contains(target)) {
        return;
      }
    }
  }
  __imp__sub_8308E450(ctx, base);
}

// The console's utility drives, which are two folders here (utility_drives.h). These are the XDK's
// XMountUtilityDriveEx, XFlushUtilityDrive and XUnmountUtilityDrive; all answer "done".
REX_HOOK_RAW(sub_82B27E60) {
  if (ctx.r3.u32 & 15) REXLOG_INFO("Utility drives: the game asked for a format, its files are kept");
  ctx.r3.u64 = 0;
}
REX_HOOK_RAW(sub_82B27688) { ctx.r3.u64 = 0; }
REX_HOOK_RAW(sub_82B27EB0) { ctx.r3.u64 = 0; }

// The game replaces objects (broken scenery, for example) while frames that still draw the old ones are on
// their way through the renderer, and keeps each replaced object in a ring until those frames are done:
// sub_82567F30 adds one, sub_825675B8 empties the ring once per pass of the main loop. When the ring runs
// full, the game stops itself by writing to address 0. A console never had that many frames' worth waiting.
// Here the renderer can be held up for seconds by shaders it sees for the first time, while the main loop
// goes on; the opening film of the fifth mission then ended the game. The ring now gets twice the room
// before it is full. Entries keep their places, and the part that had wrapped around goes behind the old end.
// Both functions run on the main thread and read the ring's size from its structure.
namespace {
constexpr uint32_t kRingSize = 24, kRingEntries = 28, kRingRead = 32, kRingWrite = 36;
constexpr uint32_t kMostRingEntries = 0x10000;
bool g_emptying_ring = false;

void KeepRoomInRing(uint8_t* base, uint32_t ring) {
  const uint32_t size = REX_LOAD_U32(ring + kRingSize), from = REX_LOAD_U32(ring + kRingEntries);
  const uint32_t read = REX_LOAD_U32(ring + kRingRead), write = REX_LOAD_U32(ring + kRingWrite);
  if (!size || size >= kMostRingEntries || read >= size || write >= size) return;
  const uint32_t used = (write + size - read) % size;
  if (used < size - size / 4) return;
  auto* title = REX_RUNTIME();
  const uint32_t to = title ? title->GetGuestHeap().SystemHeapAlloc(size * 2 * 4) : 0;
  if (!to) {
    REXLOG_WARN("Replaced objects: no memory for a larger ring ({} of {} used)", used, size);
    return;
  }
  for (uint32_t i = 0; i < size * 2; ++i) REX_STORE_U32(to + 4 * i, 0xFFFFFFFFu);
  const bool wrapped = write < read;
  for (uint32_t n = 0; n < used; ++n) {
    const uint32_t i = (read + n) % size;
    REX_STORE_U32(to + 4 * (wrapped && i < read ? size + i : i), REX_LOAD_U32(from + 4 * i));
  }
  if (wrapped) REX_STORE_U32(ring + kRingWrite, size + write);
  REX_STORE_U32(ring + kRingEntries, to);
  REX_STORE_U32(ring + kRingSize, size * 2);
  REXLOG_INFO("Replaced objects: ring enlarged from {} to {} entries, {} in use", size, size * 2, used);
}
}  // namespace

REX_EXTERN(__imp__sub_82567F30);
REX_HOOK_RAW(sub_82567F30) {
  // Not while the ring is being emptied: that loop holds a position in it.
  if (!g_emptying_ring) KeepRoomInRing(base, ctx.r3.u32);
  __imp__sub_82567F30(ctx, base);
}

REX_EXTERN(__imp__sub_825675B8);
REX_HOOK_RAW(sub_825675B8) {
  KeepRoomInRing(base, ctx.r3.u32);
  g_emptying_ring = true;
  __imp__sub_825675B8(ctx, base);
  g_emptying_ring = false;
}
