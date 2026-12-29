// Six places where the game's threads need help on a PS4 (v00.03, v00.05 to v00.07), as hooks on the recompiled functions:
//
// * The frame limiter (sub_82613E70) and Direct3D's wait for the GPU (sub_826FCC30) count time in a tight loop. On the
//   Xbox 360 that kept one of six hardware threads busy. Here it keeps a whole core busy, and the PS4 does not share a
//   core between threads of equal priority, so whatever else is on that core stands still. Now they sleep for most of
//   the wait. fifa_wait_sleep switches it (quick menu > Diagnostics).
// * XAudio's hand-over of a finished block of sound (sub_8359B5F8) says whether the block is empty. In a match an empty
//   block means that the game's mixer came too late, which is heard as a crackle. They are counted.
// * The launcher's thread (sub_82050728) uses two objects that its creator (sub_820509A8) stores only after starting it.
//   On the Xbox 360 the new thread had to wait for its creator's hardware thread. Here it has its own core, and v00.04
//   crashed when it was the faster one ("read of guest 0x00000004", 3 seconds after the start). Now it waits for them.
//   (The SDK's kernel_thread_start_hold_ms does the same for every thread, but only for a limited time.)
//
// * EA's mixer (thread "EAAudioCore Dac", sub_8329C7D8) starts one job for each 5.33 ms of sound (sub_8328EFD8, on one of
//   the game's job threads) and waits for it before the next. With a match's 60 or so voices that job took about 5.2 ms on
//   the PS4, so 10 % of the blocks came too late whatever the mixer kept in reserve: the crackle up to v00.06.
//   tools/patch_sound_math.py makes the job cheap (v00.07). Here its thread gets a priority above the game's other
//   threads, as on the Xbox 360, and the log says how long the job takes.
// * The mixer keeps fifa_sound_blocks_ahead finished blocks, not the game's 3 (tools/patch_sound_ring.py puts the call
//   into sub_8329CF70), against single delays.
//
// Every 10 seconds one line in the log says how long the threads waited and whether sound was missing
// (fifa_wait_log).
#include <rex/chrono/clock.h>
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xthread.h>
#include <rex/thread.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <string>

REXCVAR_DEFINE_BOOL(fifa_wait_sleep, true, "FIFA Street",
                    "The game's frame limiter and its wait for the GPU sleep instead of keeping a core busy");
REXCVAR_DEFINE_BOOL(fifa_wait_log, true, "FIFA Street",
                    "Diagnostic: a log line every 10 seconds with the time the game waited and the sound that was missing");

REXCVAR_DEFINE_INT32(fifa_sound_blocks_ahead, 12, "FIFA Street",
                     "Blocks of sound (5.33 ms each) that the game's mixer keeps ready ahead of the output; the game's own "
                     "number is 3; read when the game starts")
    .range(3, 16);

REX_EXTERN(__imp__sub_82050728);
REX_EXTERN(__imp__sub_8329C7D8);
REX_EXTERN(__imp__sub_82613E70);
REX_EXTERN(__imp__sub_826FCC30);
REX_EXTERN(__imp__sub_8359B5F8);
REX_EXTERN(__imp__sub_8328EFD8);

#if defined(__PS4__)
namespace rex::system {
void AddPacedSleep(uint64_t ns);  // xthread.cpp
}  // namespace rex::system
#endif
namespace rex::kernel::xboxkrnl {
struct CriticalSectionWaits {
  uint32_t longest_us, owner, total_us, over_5ms;
};
void WatchCriticalSectionWaits();                 // xboxkrnl_rtl.cpp: the calling thread's from now on
CriticalSectionWaits TakeCriticalSectionWaits();  // since the last call
}  // namespace rex::kernel::xboxkrnl
namespace rex::audio {
struct OutputStats {
  uint32_t blocks, missing, lowest_queue;
};
#if defined(__PS4__)
OutputStats TakeOutputStats();  // audio/ps4/ps4_audio_system.cpp; counts since the last call
#endif
}  // namespace rex::audio

namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::microseconds;

// The timer is one of the game's variables (below 0xE0000000: no offset to add).
uint64_t GuestU64(const uint8_t* base, uint32_t address) {
  uint64_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap64(v);
}

uint32_t GuestU32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap32(v);
}

int64_t Us(Clock::duration d) { return std::chrono::duration_cast<microseconds>(d).count(); }

struct Counters {
  std::atomic<uint32_t> frames{0}, limiter_us{0}, gpu_us{0}, gpu_sleeps{0}, late{0}, sound_blocks{0}, silent_blocks{0};
} g_count;

std::atomic<uint32_t> g_dac{0};                  // the mixer's object: +8 its system, +220 blocks in the ring, +232 their states
std::atomic<uint32_t> g_ahead[17]{};              // how often so many blocks were handed to XAudio and not played yet

// The jobs that mix the blocks of sound: one for a block; all of a block's are done before the next block's start.
struct MixJobs {
  std::mutex mutex;
  uint64_t block = 0;         // the time stamp of the block being mixed
  Clock::time_point first{};  // its first job's start
  Clock::time_point end{};    // its last job's end so far
  uint32_t blocks = 0, over = 0;  // over: blocks that took longer than they last
  uint64_t block_us = 0;
  uint32_t longest_us = 0;

  void CloseBlock() {
    if (!block) return;
    const uint32_t us = uint32_t(std::max<int64_t>(Us(end - first), 0));
    ++blocks;
    block_us += us;
    longest_us = std::max(longest_us, us);
    over += us > 5333;
    block = 0;
  }
} g_mix;

// How much longer than asked a sleep takes here: the longest seen, slowly forgotten. The limiter wakes that much early.
std::atomic<int32_t> g_oversleep_us{500};

int64_t SleepFor(int64_t us) {
  const auto start = Clock::now();
  rex::thread::Sleep(microseconds(us));
  const int64_t took = Us(Clock::now() - start);
  const int32_t over = int32_t(std::clamp<int64_t>(took - us, 0, 4000));
  const int32_t known = g_oversleep_us.load(std::memory_order_relaxed);
  g_oversleep_us.store(over > known ? over : known - (known - over) / 64, std::memory_order_relaxed);
  // The balancer goes on counting the wait as load, so that it puts no busy thread on this one's core.
#if defined(__PS4__)
  rex::system::AddPacedSleep(uint64_t(took) * 1000);
#endif
  return took;
}

void LogEvery10s() {
  static Clock::time_point last = Clock::now();  // (the limiter's thread only)
  const auto now = Clock::now();
  if (now - last < std::chrono::seconds(10)) return;
  const double s = double(Us(now - last)) / 1e6;
  last = now;
  const auto take = [](std::atomic<uint32_t>& c) { return c.exchange(0, std::memory_order_relaxed); };
  const uint32_t frames = std::max(1u, take(g_count.frames)), limiter = take(g_count.limiter_us),
                 gpu = take(g_count.gpu_us), sleeps = take(g_count.gpu_sleeps), late = take(g_count.late),
                 blocks = take(g_count.sound_blocks), silent = take(g_count.silent_blocks);
#if defined(__PS4__)
  const rex::audio::OutputStats out = rex::audio::TakeOutputStats();
#else
  const rex::audio::OutputStats out{};
#endif
  if (!REXCVAR_GET(fifa_wait_log)) return;
  // (The game's main loop turns 200 times a second and waits in the limiter each time.)
  REXLOG_INFO("[pace] {:.0f} s, {:.0f} turns of the main loop a second, {} of them late; of each second it waits {:.0f} ms, "
              "the render thread waits {:.0f} ms for the GPU ({:.0f} sleeps); sleeps run up to {} us long ({})",
              s, frames / s, late, limiter / 1000.0 / s, gpu / 1000.0 / s, sleeps / s,
              g_oversleep_us.load(std::memory_order_relaxed), REXCVAR_GET(fifa_wait_sleep) ? "sleeping" : "spinning");
  REXLOG_INFO("[sound] {:.0f} s: the game mixed {} blocks, {} of them empty; the output played {}, {} missing, queue "
              "down to {}",
              s, blocks, silent, out.blocks, out.missing, out.lowest_queue);
  std::string ahead;
  for (uint32_t i = 0; i < 17; ++i) {
    if (const uint32_t n = g_ahead[i].exchange(0, std::memory_order_relaxed)) ahead += fmt::format(" {}:{}", i, n);
  }
  const auto lock = rex::kernel::xboxkrnl::TakeCriticalSectionWaits();
  std::string owner = "nobody";
  if (lock.owner) {
    auto thread = rex::system::kernel_state()->GetThreadByID(lock.owner);
    owner = fmt::format("{} ({:08X})", !thread ? "a thread that ended" : thread->name().empty() ? "an unnamed thread" : thread->name(), lock.owner);
  }
  REXLOG_INFO("[sound] of {} blocks the mixer had ready (blocks:times){}; it waited {:.1f} ms at the longest for a lock, which {} "
              "held, {} times more than 5 ms, {:.1f} ms a second",
              REXCVAR_GET(fifa_sound_blocks_ahead), ahead, lock.longest_us / 1000.0, owner,
              lock.over_5ms, lock.total_us / 1000.0 / s);
  std::lock_guard<std::mutex> guard(g_mix.mutex);
  if (g_mix.blocks) {
    REXLOG_INFO("[sound] mixing a block of 5.33 ms took {:.2f} ms, {:.2f} ms at the longest, {} of {} too long",
                g_mix.block_us / 1000.0 / g_mix.blocks, g_mix.longest_us / 1000.0, g_mix.over, g_mix.blocks);
  }
  g_mix.blocks = g_mix.over = g_mix.longest_us = 0;
  g_mix.block_us = 0;
}
}  // namespace

// int LauncherThread(Launcher* r3): +76 and +80 = the two events that its creator stores after starting it.
REX_HOOK_RAW(sub_82050728) {
  const auto stored = [&](uint32_t offset) {
    return std::atomic_ref(*reinterpret_cast<uint32_t*>(base + ctx.r3.u32 + offset)).load(std::memory_order_acquire) != 0;
  };
  const auto start = Clock::now();
  while (!(stored(76) && stored(80)) && Clock::now() - start < std::chrono::seconds(10)) {
    rex::thread::Sleep(microseconds(200));
  }
  if (const int64_t us = Us(Clock::now() - start); us >= 100) {
    REXLOG_INFO("[start] the launcher's thread waited {} us for its creator", us);
  }
  __imp__sub_82050728(ctx, base);
}

#if defined(REX_HOST_TEST)
// PC test only: HOST_AUDIO_HOLD_MS = every 33 ms the game's main thread keeps the audio system's lock that long, which is
// what the PS4's slower cores do to the mixer.
REX_EXTERN(__imp__RtlEnterCriticalSection);
REX_EXTERN(__imp__RtlLeaveCriticalSection);
static void HoldAudioLock(PPCContext& ctx, uint8_t* base) {
  static const int ms = std::getenv("HOST_AUDIO_HOLD_MS") ? std::atoi(std::getenv("HOST_AUDIO_HOLD_MS")) : 0;
  static Clock::time_point last;
  const uint32_t dac = g_dac.load(std::memory_order_acquire);
  if (!ms || !dac || Clock::now() - last < std::chrono::milliseconds(33)) return;
  last = Clock::now();
  constexpr uint32_t lock = 0x83E33368;  // what sub_83264A60 enters: the game gives EA's audio code this lock
  const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64;
  ctx.r3.u64 = lock;
  __imp__RtlEnterCriticalSection(ctx, base);
  rex::thread::Sleep(std::chrono::milliseconds(ms));
  ctx.r3.u64 = lock;
  __imp__RtlLeaveCriticalSection(ctx, base);
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
}
#endif

// void Wait(Timer* r3, int divisor r4): until (the timer's rate, +24) / divisor ticks after its last time (+0).
REX_HOOK_RAW(sub_82613E70) {
#if defined(REX_HOST_TEST)
  HoldAudioLock(ctx, base);
#endif
  const auto start = Clock::now();
  const int32_t divisor = ctx.r4.s32;
  if (divisor > 0) {
    const int64_t target = int64_t(GuestU64(base, ctx.r3.u32 + 24)) / divisor + int64_t(GuestU64(base, ctx.r3.u32));
    const int64_t left_us = (target - int64_t(rex::chrono::Clock::QueryGuestTickCount())) / 50;  // 50 MHz
    if (left_us <= 0) g_count.late.fetch_add(1, std::memory_order_relaxed);
    const int64_t margin = 300 + g_oversleep_us.load(std::memory_order_relaxed);
    if (REXCVAR_GET(fifa_wait_sleep) && left_us > margin + 200 && left_us < 200000) SleepFor(left_us - margin);
  }
  __imp__sub_82613E70(ctx, base);  // the exact rest, and the timer's own bookkeeping
  g_count.frames.fetch_add(1, std::memory_order_relaxed);
  g_count.limiter_us.fetch_add(uint32_t(Us(Clock::now() - start)), std::memory_order_relaxed);
  LogEvery10s();
}

// bool KeepWaiting(Wait* r3): one turn of Direct3D's wait for the GPU.
REX_HOOK_RAW(sub_826FCC30) {
  const auto start = Clock::now();
  __imp__sub_826FCC30(ctx, base);
  // Not where a sleep takes milliseconds: the GPU is done long before.
  if (ctx.r3.u32 && REXCVAR_GET(fifa_wait_sleep) && g_oversleep_us.load(std::memory_order_relaxed) < 1500) {
    SleepFor(50);
    g_count.gpu_sleeps.fetch_add(1, std::memory_order_relaxed);
  }
  g_count.gpu_us.fetch_add(uint32_t(Us(Clock::now() - start)), std::memory_order_relaxed);
}

// Asked by the recompiled sub_8329CF70 when the game sets its sound output up.
extern "C" uint32_t fs_sound_blocks_ahead() { return uint32_t(REXCVAR_GET(fifa_sound_blocks_ahead)); }

// int MixerThread(Dac* r3)
REX_HOOK_RAW(sub_8329C7D8) {
  REXLOG_INFO("[sound] the mixer keeps {} blocks of 5.33 ms ahead", GuestU32(base, ctx.r3.u32 + 220));
  rex::kernel::xboxkrnl::WatchCriticalSectionWaits();
  g_dac.store(ctx.r3.u32, std::memory_order_release);
  __imp__sub_8329C7D8(ctx, base);
  g_dac.store(0, std::memory_order_release);
}

#if defined(REX_HOST_TEST)
// PC test only: HOST_MIX_DETAIL = where the time of the mix goes, by stage (the voices of one stage may be mixed side by
// side) and by effect.
static void NoteMixDetail(const uint8_t* base, uint32_t job) {
  static const bool on = std::getenv("HOST_MIX_DETAIL") != nullptr;
  if (!on) return;
  struct Sum {
    uint64_t n = 0, ticks = 0, longest = 0;
  };
  static std::mutex mutex;
  static std::map<uint32_t, Sum> stages, effects;
  static uint32_t jobs = 0;
  std::lock_guard<std::mutex> guard(mutex);
  const uint32_t list = GuestU32(base, job + 8), range = GuestU32(base, job + 40);
  for (uint32_t i = range & 0xFFFF, end = i + (range >> 16); i < end; ++i) {
    const uint32_t voice = GuestU32(base, list + i * 8), type = GuestU32(base, voice + 24);
    const auto add = [&](Sum& sum, uint32_t ticks) {
      ++sum.n;
      sum.ticks += ticks;
      sum.longest = std::max<uint64_t>(sum.longest, ticks);
    };
    add(stages[base[voice + 73]], GuestU32(base, voice + 60));
    for (uint32_t e = 0; e < base[voice + 68]; ++e) {
      add(effects[GuestU32(base, type + e * 8 + 0) ? GuestU32(base, GuestU32(base, type + e * 8) + 8) : 0],
          GuestU32(base, GuestU32(base, voice + 84 + e * 4) + 40));
    }
  }
  if (++jobs < 6000) return;
  const double us = 1e6 / double(rex::chrono::Clock::guest_tick_frequency());
  std::string text;
  for (const auto& [stage, sum] : stages) {
    text += fmt::format(" stage {}: {:.1f} voices, {:.0f} us (one voice up to {:.0f});", stage, double(sum.n) / jobs,
                        sum.ticks * us / jobs, sum.longest * us);
  }
  for (const auto& [effect, sum] : effects) {
    if (sum.ticks * us / jobs >= 5) {
      text += fmt::format(" {:08X}: {:.1f} times, {:.0f} us;", effect, double(sum.n) / jobs, sum.ticks * us / jobs);
    }
  }
  REXLOG_INFO("[mix detail] a job:{}", text);
  stages.clear();
  effects.clear();
  jobs = 0;
}
#endif

#if defined(REX_HOST_TEST)
void CompareMixJob(PPCContext& ctx, uint8_t* base, void (*job)(PPCContext&, uint8_t*), uint32_t voices,
                   double usual_us);  // sound_compare.cpp
static double g_usual_us = 0;
extern bool fs_sound_reference;  // sound_compare.cpp: the effects as recompiled

// HOST_MIX_SLOW=5: the job takes 5 times as long as it does here, as on the PS4's cores. HOST_SOUND_OLD: with the old code.
static void MixJobAtPs4Speed(PPCContext& ctx, uint8_t* base) {
  static const double slow = std::getenv("HOST_MIX_SLOW") ? std::atof(std::getenv("HOST_MIX_SLOW")) : 1;
  static const bool old = fs_sound_reference = std::getenv("HOST_SOUND_OLD") != nullptr;
  (void)old;
  const auto cpu_us = [] {
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) * 1e6 + double(t.tv_nsec) / 1e3;
  };
  const double start = cpu_us();
  __imp__sub_8328EFD8(ctx, base);
  const double until = start + (cpu_us() - start) * slow;
  while (cpu_us() < until) {
  }
}
#endif

// void MixJob(System* r3, Job* r4): mixes the voices of one job; +0 the time stamp of the block.
REX_HOOK_RAW(sub_8328EFD8) {
  const uint32_t job = ctx.r4.u32;
#if defined(__PS4__)
  // The game gives its job threads priority 2 and its main thread less; the SDK runs both at the ordinary level (700), and
  // the PS4 lets no thread interrupt another of the same level. 670 is above that and below the mixer and XAudio (640).
  static thread_local bool raised = false;
  if (!raised) {
    raised = true;
    if (rex::system::XThread* thread = rex::system::XThread::GetCurrentThread()) {
      thread->SetHostPriorityOverride(670);
      REXLOG_INFO("[sound] thread {:08X} mixes the sound, above the game's other threads", thread->thread_id());
    }
  }
#endif
#if defined(REX_HOST_TEST)
  // HOST_SOUND_FILE = the blocks as the game hands them over (6 channels in turn, 48000 Hz, big-endian floats): at the
  // next block's job the one before is in the ring.
  static std::FILE* const file = std::getenv("HOST_SOUND_FILE") ? std::fopen(std::getenv("HOST_SOUND_FILE"), "wb") : nullptr;
  if (const uint32_t dac = g_dac.load(std::memory_order_acquire); file && dac && GuestU64(base, job) != g_mix.block) {
    const uint32_t blocks = GuestU32(base, dac + 220), last = (GuestU32(base, dac + 212) + blocks - 1) % blocks;
    std::fwrite(base + GuestU32(base, GuestU32(base, dac + 228) + last * 36 + 8), 1, 6144, file);
  }
  CompareMixJob(ctx, base, [](PPCContext& c, uint8_t* b) { __imp__sub_8328EFD8(c, b); }, GuestU32(base, job + 40) >> 16,
                g_usual_us);
#endif
  const auto start = Clock::now();
  if (const uint64_t block = GuestU64(base, job)) {
    std::lock_guard<std::mutex> guard(g_mix.mutex);
    if (g_mix.block != block) {
      g_mix.CloseBlock();
      g_mix.block = block;
      g_mix.first = g_mix.end = start;
    }
  }
#if defined(REX_HOST_TEST)
  MixJobAtPs4Speed(ctx, base);
#else
  __imp__sub_8328EFD8(ctx, base);
#endif
  const auto end = Clock::now();
  {
    std::lock_guard<std::mutex> guard(g_mix.mutex);
    g_mix.end = std::max(g_mix.end, end);
  }
#if defined(REX_HOST_TEST)
  g_usual_us += (double(Us(end - start)) - g_usual_us) / 100;
  NoteMixDetail(base, job);
#endif
}

// void BlockDone(Device* r3, r4, flags r5): 1 = the block is empty.
REX_HOOK_RAW(sub_8359B5F8) {
  g_count.sound_blocks.fetch_add(1, std::memory_order_relaxed);
  if (ctx.r5.s32 == 1) g_count.silent_blocks.fetch_add(1, std::memory_order_relaxed);
  if (const uint32_t dac = g_dac.load(std::memory_order_acquire)) {
    const uint32_t states = GuestU32(base, dac + 232), blocks = std::min(GuestU32(base, dac + 220), 64u);
    uint32_t ahead = 0;
    for (uint32_t i = 0; i < blocks; ++i) ahead += GuestU32(base, states + i * 4) == 2;
    g_ahead[std::min(ahead, 16u)].fetch_add(1, std::memory_order_relaxed);
  }
  __imp__sub_8359B5F8(ctx, base);
}

#if defined(REX_HOST_TEST)
// PC test only: which of the game's threads hands sound to XAudio (IXAudio2SourceVoice::SubmitSourceBuffer), and how
// much at a time.
REX_EXTERN(__imp__sub_83599C18);
REX_HOOK_RAW(sub_83599C18) {
  static std::atomic<uint64_t> seen[64];
  static std::atomic<uint32_t> n{0};
  uint32_t bytes;
  std::memcpy(&bytes, base + ctx.r4.u32 + 4, sizeof(bytes));
  bytes = __builtin_bswap32(bytes);
  const uint64_t key = uint64_t(rex::system::XThread::GetCurrentThreadId()) << 32 | (bytes & 0xFFFFFF);
  const uint32_t have = n.load();
  bool known = false;
  for (uint32_t i = 0; i < std::min(have, 64u); ++i) known |= seen[i] == key;
  if (!known && have < 64) {
    seen[n++] = key;
    REXLOG_INFO("[sound test] thread {:08X} hands voice {:08X} {} bytes, called at {:08X}", uint32_t(key >> 32),
                ctx.r3.u32, bytes, uint32_t(ctx.lr));
  }
  __imp__sub_83599C18(ctx, base);
}
#endif
