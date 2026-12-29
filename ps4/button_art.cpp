// PlayStation button symbols in the game's menus, tips and tutorials (v00.04), as hooks on the recompiled functions:
//
// * The game makes every small menu picture from an unpacked "XPR2" texture (sub_832C64D8). tools/ps4_buttons/make.py
//   draws PlayStation versions of the ones with Xbox buttons or an Xbox controller, in the same size and format, and
//   build.sh puts them into the program (buttons.bin). Here a picture is recognized by the hash of its pixels and
//   overwritten before the game copies it to the GPU's memory.
// * The disc also holds the PlayStation 3 version of the trick pictures. The game finds a file by the hash of its path
//   (sub_826A3E70), so asking for the Xbox folder gets the hash of the PlayStation folder.
// * Most texts name a button with a code (^LT^), which the game shows as a picture. The ones that spell it out ("Press
//   START", "the right trigger") are changed where every text from the game's language database passes, just before it is
//   handed out (sub_832C54B8).
// * The game manual and two loading screens have a controller with lines to its buttons for each console, and pick one by
//   the console's name. They are changed when they have been read (sub_83A78A78) to show the PlayStation one.
//
// fifa_ps4_buttons switches all of them (quick menu > Button symbols); pictures that are already loaded stay until the game loads
// them again.
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>

REXCVAR_DEFINE_BOOL(fifa_ps4_buttons, true, "FIFA Street", "PlayStation button symbols instead of the Xbox 360 ones");

REX_EXTERN(__imp__sub_832C64D8);
REX_EXTERN(__imp__sub_826A3E70);
REX_EXTERN(__imp__sub_832C54B8);
REX_EXTERN(__imp__sub_83A78A78);
REX_EXTERN(__imp__sub_82647E08);

namespace {
alignas(16) constexpr unsigned char kPictures[] = {
#embed "buttons.bin"
};

// buttons.bin: the header, the entries sorted by hash, the pixels.
struct Header {
  char magic[4];  // "FSB1"
  uint32_t count;
};
struct Entry {
  uint64_t hash;
  uint32_t size, offset;
  char name[24];
};
static_assert(sizeof(Entry) == 40);

uint32_t GuestU32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

void PutGuestU32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

uint64_t Hash(const uint8_t* p, size_t size) {  // the same as in make.py
  uint64_t h = 0xCBF29CE484222325ull;
  for (size_t i = 0; i + 8 <= size; i += 8) {
    uint64_t w;
    std::memcpy(&w, p + i, 8);
    h = (h ^ w) * 0x100000001B3ull;
    h ^= h >> 29;
  }
  return h;
}

const Entry* Find(uint64_t hash, uint32_t size) {
  Header header;
  std::memcpy(&header, kPictures, sizeof(header));
  const Entry* first = reinterpret_cast<const Entry*>(kPictures + 16);
  const Entry* last = first + header.count;
  const Entry* e = std::lower_bound(first, last, hash, [](const Entry& a, uint64_t h) { return a.hash < h; });
  return e != last && e->hash == hash && e->size == size ? e : nullptr;
}

char PathChar(char c) {  // as the game's hash sees it
  if (c == '\\') return '/';
  return c >= 'A' && c <= 'Z' ? char(c + 32) : c;
}

constexpr std::string_view kXboxTricks = "imgassets/tricks/xenon/";
constexpr std::string_view kPs3Tricks = "imgassets/tricks/ps3/";

// A menu file's constants: the signature, then at 24 the number of entries and at 28 where they start; an entry is a type
// (1: text) and a value (where the text is). The game manual: exchanges the names of the two controllers.
bool PlayStationNames(uint8_t* p, uint32_t size) {
  const uint32_t count = GuestU32(p + 24), first = GuestU32(p + 28);
  if (first > size || count > (size - first) / 8) return false;
  static constexpr const char* kNames[4] = {"PS3Def", "XenonDef", "PS3Off", "XenonOff"};
  uint8_t* found[4] = {};
  for (uint32_t i = 0; i < count; ++i) {
    uint8_t* entry = p + first + 8 * i;
    const uint32_t at = GuestU32(entry + 4);
    if (GuestU32(entry) != 1 || at >= size) continue;
    for (int k = 0; k < 4; ++k) {
      const size_t length = std::strlen(kNames[k]) + 1;
      if (length <= size - at && std::memcmp(p + at, kNames[k], length) == 0) found[k] = entry + 4;
    }
  }
  if (!found[0] || !found[1] || !found[2] || !found[3]) return false;
  std::swap_ranges(found[0], found[0] + 4, found[1]);
  std::swap_ranges(found[2], found[2] + 4, found[3]);
  return true;
}

// A menu file's script. The loading screens (overlays 79 and 87): if (!(extern.gPlatform == "PS3")) skip 9 bytes, which
// are ++frame (register 5). Skips nothing instead. No other file has this sequence.
bool PlayStationFrame(uint8_t* p, uint32_t size) {
  static constexpr int kCode[] = {0xAF, -1, 0xAF, -1, 0xA2, -1, 0x49, 0x12, 0x9D, 0, 0, 0, 9, 0xB9, 5, 0x50, 0x87, 0, 0, 0, 5, 0x17};
  const auto end = p + size;
  const auto at = std::search(p, end, std::begin(kCode), std::end(kCode), [](uint8_t a, int b) { return b < 0 || a == b; });
  if (at == end) return false;
  at[12] = 0;
  return true;
}

bool IsLetter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || uint8_t(c) >= 0x80; }

bool ReplaceWord(std::string& text, std::string_view from, std::string_view to) {
  bool changed = false;
  for (size_t i = text.find(from); i != std::string::npos; i = text.find(from, i)) {
    const size_t end = i + from.size();
    if ((i && IsLetter(text[i - 1])) || (end < text.size() && IsLetter(text[end]))) {
      i = end;
      continue;
    }
    text.replace(i, from.size(), to);
    i += to.size();
    changed = true;
  }
  return changed;
}

bool PlayStationWords(std::string& text) {
  bool changed = false;
  if (text != "START FILM") changed |= ReplaceWord(text, "START", "OPTIONS");  // the button, in all five languages
  for (size_t i = 0; i + 8 <= text.size(); ++i) {  // "Xbox 360", also with a no-break space
    if ((text[i] | 32) != 'x' || (text[i + 1] | 32) != 'b' || (text[i + 2] | 32) != 'o' || (text[i + 3] | 32) != 'x') continue;
    const size_t space = text[i + 4] == ' ' ? 1 : text.compare(i + 4, 2, "\xC2\xA0") == 0 ? 2 : 0;
    if (!space || text.compare(i + 4 + space, 3, "360") != 0) continue;
    text.replace(i, 7 + space, "PS4");
    if (i >= 3 && text.compare(i - 3, 3, "an ") == 0) text.erase(i - 2, 1);
    changed = true;
  }
  static constexpr std::string_view kEnglish[][2] = {
      {"left and right triggers", "L2 and R2 buttons"}, {"the left trigger", "L2"},        {"the right trigger", "R2"},
      {"left trigger", "L2"},                           {"right trigger", "R2"},           {"the right bumper", "R1"},
      {"right bumper", "R1"},                           {"right stick button", "R3 button"}, {"LB button", "L1 button"},
      {"X or A button", "Square or Cross button"},      {"X button", "Square button"},     {"Y button", "Triangle button"},
  };
  for (const auto& [from, to] : kEnglish) changed |= ReplaceWord(text, from, to);
  return changed;
}
}  // namespace

// Texture* MakeTexture(XPR2* r3, r4, index r5, r6). The file: "XPR2", header size, data size, the number of textures;
// the data begins 12 bytes after the header.
REX_HOOK_RAW(sub_832C64D8) {
  uint8_t* file = base + ctx.r3.u32;
  if (ctx.r3.u32 && std::memcmp(file, "XPR2", 4) == 0) {
    const uint32_t header = GuestU32(file + 4), size = GuestU32(file + 8);
    if (header < 0x1000 && size >= 0x1000 && size <= 0x40000) {
      uint8_t* pixels = file + 12 + header;
      const uint64_t hash = Hash(pixels, size);
      const Entry* e = Find(hash, size);
      if (e && REXCVAR_GET(fifa_ps4_buttons)) {
        std::memcpy(pixels, kPictures + e->offset, size);
        static std::atomic<bool> told{false};
        if (!told.exchange(true)) REXLOG_INFO("[buttons] PlayStation symbols on (first picture: {})", e->name);
      }
#if defined(REX_HOST_TEST)
      REXLOG_INFO("[buttons] {:016x} {} {}", hash, size, e ? e->name : "-");
#endif
    }
  }
  __imp__sub_832C64D8(ctx, base);
}

// uint64_t PathHash(const char* r3)
REX_HOOK_RAW(sub_826A3E70) {
  const char* path = reinterpret_cast<const char*>(base + ctx.r3.u32);
#if defined(REX_HOST_TEST)
  if (std::strstr(path, "ontroller") || std::strstr(path, "ricks/")) REXLOG_INFO("[buttons] path {}", path);
#endif
  if (REXCVAR_GET(fifa_ps4_buttons)) {
    const size_t length = strnlen(path, 256);
    for (size_t i = 0; i + kXboxTricks.size() <= length; ++i) {
      size_t n = 0;
      while (n < kXboxTricks.size() && PathChar(path[i + n]) == kXboxTricks[n]) ++n;
      if (n < kXboxTricks.size()) continue;
      uint64_t hash = 5381;
      const auto add = [&](char c) { hash = hash * 33 + uint64_t(int64_t(PathChar(c))); };
      for (size_t k = 0; k < i; ++k) add(path[k]);
      for (char c : kPs3Tricks) add(c);
      for (size_t k = i + n; k < length; ++k) add(path[k]);
      ctx.r3.u64 = hash;
      return;
    }
  }
  __imp__sub_826A3E70(ctx, base);
}

// void Finish(Database* r3, String* r4, int case r5): the last step of reading a language text. String: begin, end, ...
REX_HOOK_RAW(sub_832C54B8) {
  constexpr uint32_t kLongest = 4096;
  const uint32_t begin = GuestU32(base + ctx.r4.u32), end = GuestU32(base + ctx.r4.u32 + 4);
  if (REXCVAR_GET(fifa_ps4_buttons) && begin && end > begin && end - begin <= kLongest) {
    std::string text(reinterpret_cast<const char*>(base + begin), end - begin);
    if (PlayStationWords(text) && text.size() <= 2 * kLongest) {
      // void Assign(const char* r3, String* r4), with the new text in a stack frame of its own
      const auto r1 = ctx.r1, r3 = ctx.r3, r4 = ctx.r4, r5 = ctx.r5;
      const auto lr = ctx.lr;
      ctx.r1.u64 = (r1.u32 - 128 - uint32_t(text.size()) - 1) & ~15u;
      PutGuestU32(base + ctx.r1.u32, r1.u32);
      ctx.r3.u64 = ctx.r1.u32 + 112;
      std::memcpy(base + ctx.r3.u32, text.c_str(), text.size() + 1);
      __imp__sub_82647E08(ctx, base);
      ctx.r1 = r1, ctx.r3 = r3, ctx.r4 = r4, ctx.r5 = r5;
      ctx.lr = lr;
#if defined(REX_HOST_TEST)
      REXLOG_INFO("[buttons] text {}", text);
#endif
    }
  }
  __imp__sub_832C54B8(ctx, base);
}

// void ReadScripts(MenuFile* r3): unpacks a menu file's script and constants. +548: the array of what it read (address,
// size at 8, number at 16; 24 bytes each), +552: how many.
REX_HOOK_RAW(sub_83A78A78) {
  const uint32_t file = ctx.r3.u32;
  __imp__sub_83A78A78(ctx, base);
  if (!REXCVAR_GET(fifa_ps4_buttons)) return;
  const uint32_t list = GuestU32(base + file + 548), count = GuestU32(base + file + 552);
  for (uint32_t i = 0; list && i < count && i < 16; ++i) {
    const uint32_t at = GuestU32(base + list + 24 * i), size = GuestU32(base + list + 24 * i + 12);
    if (!at || size < 32) continue;
    uint8_t* p = base + at;
    if ((std::memcmp(p, "Apt constant file", 17) == 0 && PlayStationNames(p, size)) ||
        (std::memcmp(p, "Apt Data", 8) == 0 && PlayStationFrame(p, size)))
      REXLOG_INFO("[buttons] a screen shows the PlayStation controller");
  }
}
