// Runs the SDK's own BalanceGameCores() (cut out of xthread.cpp by run.sh) with made-up threads whose CPU use is known.
// The main thread is in the list twice, as in FIFA Street, which holds two handles to it.
#include <array>
#include <atomic>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <spdlog/fmt/fmt.h>

static int g_moves, g_main_moves;
static std::string g_last;
#define REX_PLATFORM_PS4 1
#define REXCVAR_GET(name) name
#define REXLOG_INFO(...) (g_last = fmt::format(__VA_ARGS__))
static int ps4_core_balance_ms = 4, ps4_game_cores = 7, ps4_float_threads_below = 0;
static bool ignore_thread_affinities = false;
using Clock = std::chrono::steady_clock;
static const Clock::time_point g_start = Clock::now();

namespace rex::thread {
struct Thread {
  double load; int id; uint64_t mask = 0;
  void set_affinity_mask(uint64_t m) { if (mask && m != mask) { ++g_moves; g_main_moves += id == 6; } mask = m; }
};
uint64_t ThreadCpuTimeNs(Thread* t) {
  return 1 + uint64_t(t->load * std::chrono::duration<double, std::nano>(Clock::now() - g_start).count());
}
}  // namespace rex::thread
struct XThread {
  rex::thread::Thread host; uint8_t cpu;
  rex::thread::Thread* thread() { return &host; }
  uint32_t thread_id() const { return host.id; }
  bool is_running() const { return true; }
  uint8_t active_cpu() const { return cpu; }
};
template <typename T> using object_ref = std::shared_ptr<T>;
static std::vector<object_ref<XThread>> g_handles;
struct Objects { template <typename T> std::vector<object_ref<T>> GetObjectsByType() { return g_handles; } };
static Objects* REX_KERNEL_OBJECTS() { static Objects o; return &o; }
static std::atomic<rex::thread::Thread*> pinned_host_thread{nullptr};
static std::atomic<uint64_t> reserved_host_cores{0};
#include "cut.inc"

int main() {
  // id, load, the 360's hardware thread; about what a match has.
  const struct { int id; double load; int cpu; } threads[] = {
      {5, .62, 5}, {6, .93, 0}, {0x1F, .47, 1}, {0x20, .45, 1}, {0x0D, .45, 2}, {0x0E, .41, 2}, {0x21, .40, 3},
      {0x22, .30, 3}, {9, .20, 4}, {0x0A, .20, 4}, {8, .15, 5}, {0x1A, .10, 5}};
  for (auto& t : threads) {
    g_handles.push_back(std::make_shared<XThread>(XThread{{t.load, t.id}, uint8_t(t.cpu)}));
  }
  g_handles.push_back(g_handles[1]);  // the second handle
  pinned_host_thread = g_handles[0]->thread();
  reserved_host_cores = 1 << 6;
  const int passes = 200, settle = 20;
  for (int i = 0; i < passes; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (i == settle) g_moves = g_main_moves = 0;
    BalanceGameCores();
  }
  double real[7] = {};
  for (size_t i = 0; i + 1 < g_handles.size(); ++i) {
    auto& t = *g_handles[i];
    real[i == 0 ? 6 : t.host.mask ? __builtin_ctzll(t.host.mask) : t.cpu] += t.host.load;
  }
  std::printf("last log line: %s\nreal load of the cores:", g_last.c_str());
  int empty = 0; double most = 0;
  for (double r : real) { std::printf(" %.0f", r * 100); empty += r < .02; most = std::max(most, r); }
  std::printf(" %%\nmoves after settling: %d, %d of them the main thread's; empty cores: %d; busiest core %.0f %%\n", g_moves,
              g_main_moves, empty, most * 100);
  return g_main_moves > 2 || empty ? 1 : 0;
}
