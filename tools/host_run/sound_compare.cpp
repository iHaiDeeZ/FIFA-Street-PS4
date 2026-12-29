// PC test only (HOST_MIX_COMPARE=N): in N of the match's mixing jobs, the effects as recompiled against those of
// fs_sound.cpp (ps4/tools/patch_sound_math.py). A child process gets a copy of the guest's memory, so nothing else
// changes it; it runs the job both ways from the same state and compares every word they wrote, and their time.
#include <rex/hook.h>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

bool fs_sound_reference = false;  // read by fs_sound.cpp

namespace {
constexpr size_t kPage = 4096;
struct View {
  uint8_t* start;
  size_t size;
  int prot;
  uint64_t offset, inode;
};

std::vector<View> SharedViews(uint8_t* base) {
  std::vector<View> views;
  std::FILE* f = std::fopen("/proc/self/maps", "r");
  char line[600];
  while (f && std::fgets(line, sizeof(line), f)) {
    unsigned long a, b, off, inode;
    char perm[8];
    unsigned major, minor;
    if (std::sscanf(line, "%lx-%lx %7s %lx %x:%x %lu", &a, &b, perm, &off, &major, &minor, &inode) != 7) continue;
    if (perm[3] != 's' || a < uintptr_t(base) || a >= uintptr_t(base) + 0x120000000ull) continue;
    views.push_back({reinterpret_cast<uint8_t*>(a), b - a,
                     (perm[0] == 'r' ? PROT_READ : 0) | (perm[1] == 'w' ? PROT_WRITE : 0), off, inode});
  }
  if (f) std::fclose(f);
  return views;
}

double CpuUs() {
  timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}
}  // namespace

void CompareMixJob(PPCContext& ctx, uint8_t* base, void (*job)(PPCContext&, uint8_t*), uint32_t voices, double usual_us) {
  static int left = std::getenv("HOST_MIX_COMPARE") ? std::atoi(std::getenv("HOST_MIX_COMPARE")) : 0;
  static uint32_t jobs = 0;
  if (left <= 0 || usual_us < 200 || ++jobs % 500) return;  // (a match's jobs; those of the menus are shorter)
  --left;
  while (waitpid(-1, nullptr, WNOHANG) > 0) {
  }
  int ready[2];
  if (pipe(ready)) return;
  const pid_t child = fork();
  if (child) {
    close(ready[1]);
    char c;
    (void)!read(ready[0], &c, 1);  // until the child has its copy
    close(ready[0]);
    return;
  }
  alarm(25);
  close(ready[0]);
  struct Copy {
    int fd = -1, original = -1;
    uint8_t *now = nullptr, *was = nullptr;
    size_t size = 0;
    std::vector<bool> have;
  };
  std::map<uint64_t, Copy> copies;
  const std::vector<View> views = SharedViews(base);
  for (const View& v : views) copies[v.inode].size = std::max(copies[v.inode].size, size_t(v.offset + v.size));
  for (auto& [inode, c] : copies) {
    c.fd = memfd_create("now", 0);
    c.original = memfd_create("was", 0);
    if (ftruncate(c.fd, off_t(c.size)) || ftruncate(c.original, off_t(c.size))) _exit(2);
    c.now = static_cast<uint8_t*>(mmap(nullptr, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, c.fd, 0));
    c.was = static_cast<uint8_t*>(mmap(nullptr, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, c.original, 0));
    c.have.resize(c.size / kPage + 1);
  }
  for (const View& v : views) {
    if (!(v.prot & PROT_READ)) continue;
    Copy& c = copies[v.inode];
    std::vector<unsigned char> resident(v.size / kPage);
    if (mincore(v.start, v.size, resident.data())) continue;
    for (size_t i = 0; i < resident.size(); ++i) {
      const size_t page = v.offset / kPage + i;
      if (!(resident[i] & 1) || c.have[page]) continue;
      c.have[page] = true;
      std::memcpy(c.now + page * kPage, v.start + i * kPage, kPage);
    }
  }
  for (const View& v : views) {
    if (mmap(v.start, v.size, v.prot, MAP_SHARED | MAP_FIXED, copies[v.inode].fd, off_t(v.offset)) == MAP_FAILED) _exit(3);
  }
  (void)!write(ready[1], "x", 1);
  close(ready[1]);
  for (auto& [inode, c] : copies) {
    for (size_t p = 0; p < c.size / kPage; ++p) {
      if (c.have[p]) std::memcpy(c.was + p * kPage, c.now + p * kPage, kPage);
    }
  }

  using Pages = std::map<std::pair<uint64_t, size_t>, std::vector<uint8_t>>;
  const auto run = [&](bool reference) {
    fs_sound_reference = reference;
    PPCContext c = ctx;
    c.fpscr.setcsr(c.fpscr.csr);
    const double start = CpuUs();
    job(c, base);
    return CpuUs() - start;
  };
  const auto changed = [&] {
    Pages pages;
    for (auto& [inode, c] : copies) {
      for (size_t p = 0; p < c.size / kPage; ++p) {
        if (c.have[p] && std::memcmp(c.now + p * kPage, c.was + p * kPage, kPage)) {
          pages[{inode, p}].assign(c.now + p * kPage, c.now + (p + 1) * kPage);
        }
      }
    }
    return pages;
  };
  const auto restore = [&](const Pages& pages) {
    for (const auto& [key, data] : pages) {
      Copy& c = copies[key.first];
      std::memcpy(c.now + key.second * kPage, c.was + key.second * kPage, kPage);
    }
  };
  // Twice as recompiled: what differs then is the engine's own time keeping.
  run(true);
  const Pages again = changed();
  restore(again);
  run(true);
  const Pages before = changed();
  restore(before);
  run(false);
  const Pages after = changed();
  Pages all = before;
  all.insert(again.begin(), again.end());
  all.insert(after.begin(), after.end());
  restore(all);
  // Every word as a number: how far apart, against the largest of the 64 words around it (one stretch of sound).
  size_t words = 0, same = 0, close_by = 0, apart = 0;
  double worst = 0, energy = 0, error = 0;
  std::string where, odd_values;
  size_t odd = 0;
  for (const auto& [key, unused] : all) {
    Copy& c = copies[key.first];
    const auto a = before.find(key), b = after.find(key);
    const uint8_t* pa = a != before.end() ? a->second.data() : c.was + key.second * kPage;
    const uint8_t* pb = b != after.end() ? b->second.data() : c.was + key.second * kPage;
    const uint8_t* pw = c.was + key.second * kPage;
    const auto t = again.find(key);
    const uint8_t* pt = t != again.end() ? t->second.data() : pw;
    const auto word = [](const uint8_t* p, size_t i) {
      uint32_t v;
      std::memcpy(&v, p + i * 4, 4);
      return __builtin_bswap32(v);
    };
    for (size_t block = 0; block < kPage / 4; block += 64) {
      float top = 0;
      for (size_t i = block; i < block + 64; ++i) {
        const float f = std::bit_cast<float>(word(pa, i));
        if (std::isfinite(f) && std::fabs(f) < 1e6f) top = std::max(top, std::fabs(f));
      }
      for (size_t i = block; i < block + 64; ++i) {
        const uint32_t x = word(pa, i), y = word(pb, i);
        if ((x == word(pw, i) && y == x) || word(pt, i) != x) continue;
        ++words;
        const float fx = std::bit_cast<float>(x), fy = std::bit_cast<float>(y);
        if (x == y) {
          ++same;
          continue;
        }
        const double off = std::fabs(double(fx) - fy);
        if (std::isfinite(fx) && std::isfinite(fy) && std::fabs(fx) < 1e6f && off <= std::max(1e-3 * top, 1e-7)) {
          ++close_by;
          const double apart_by = top > 1e-6f ? off / top : 0.0;
          if (apart_by > 1e-5) {  // the engine's time keeping again, or a fault: shown
            if (++odd <= 6) {
              char t[90];
              std::snprintf(t, sizeof(t), " (%g %g)", fx, fy);
              odd_values += t;
            }
            continue;
          }
          worst = std::max(worst, apart_by);
          energy += double(fx) * fx;
          error += off * off;
        } else if (++apart <= 6) {
          char t[90];
          std::snprintf(t, sizeof(t), " %zx+%zx: %08X %08X (%g %g)", key.second * kPage, i * 4, x, y, fx, fy);
          where += t;
        }
      }
    }
  }
  double old_us = 1e9, new_us = 1e9, old_sum = 0, new_sum = 0;
  constexpr int kRuns = 24;
  for (int i = 0; i < kRuns; ++i) {
    const double o = run(true);
    restore(all);
    const double n = run(false);
    restore(all);
    old_us = std::min(old_us, o), new_us = std::min(new_us, n), old_sum += o, new_sum += n;
  }
  char text[1200];
  const int n = std::snprintf(
      text, sizeof(text),
      "%u voices: %zu words written, %zu the same, %zu close (worst %.2g of the level, error %.1f dB), %zu more than 1e-5 of it:%s, %zu APART;%s old %.0f us "
      "(best %.0f), new %.0f us (best %.0f)\n",
      voices, words, same, close_by, worst, energy > 0 && error > 0 ? 10 * std::log10(error / energy) : -999.0, odd, odd_values.c_str(), apart,
      where.c_str(), old_sum / kRuns, old_us, new_sum / kRuns, new_us);
  const int fd = open(std::getenv("HOST_MIX_COMPARE_FILE"), O_WRONLY | O_CREAT | O_APPEND, 0644);
  (void)!write(fd, text, size_t(std::min<int>(n, sizeof(text) - 1)));
  _exit(0);
}
