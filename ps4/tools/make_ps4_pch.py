#!/usr/bin/env python3
"""Make the PS4 PCH for Vigilante 8's generated code (project/ps4/CMakeLists.txt, through prepare_tree.py).

generated/default/fs_pch.h is rendered by the host code generator (ReXGlue v0.10.0). The PS4 build compiles it
against MP3's PS4 SDK, and needs, as MP3's port does (mp3-nx tools/make_nx_pch.py + make_ps4_pch.py, merged here):

  1. The interrupt locks per thread (make_nx_pch.py point 3). Guest code brackets its lwarx/stwcx. sequences with
     mtmsrd (interrupts off); the codegen makes each region one process-wide recursive mutex. The atomic inside is
     already a host compare-and-swap, so the "interrupts off" state is per thread (what mfmsr reads back);
     ppc_msr_cerrojo_global_() brings the old global mutex back (off here).
  2. REX_RAW_ADDR_W, in case a pass writes it.
  3. Guest stack accesses without volatile: REX_SLOAD_* / REX_SSTORE_* (tools/patch_stack_access.py).
  4. REX_PHYS_HOST_OFFSET for the PS4: the 0xE0000000 heap sits 4 KiB further in host memory there (64 KiB
     allocation granularity, as on Windows; sdk/src/core/memory_ps4.cpp). v0.10.0's template gives the offset only to
     Windows and arm64 macOS: without it every access to that heap reads the wrong page (the MGR port's v00.03 crash).
  5. REX_VMADDFP / REX_VNMSUBFP (tools/patch_vmx_exact.py) and REX_FMA (tools/ps4_unfused_fma.py) as a multiply and
     an add: the Jaguar has no FMA unit, so a fused form would be libm's software fma.
  6. REX_LOAD_U32_B(base_register, displacement) ..., for MP3's patch_phys_base.py, should it be used.
  8. With TABLE_BASE: the module's dispatch table at that address (the launcher's, which would cover the game DLL's
     image; Memory::SetFunctionTableBase gives the runtime the same address, main.cpp).
  7. An include guard around everything (cmake_pch.hxx includes the header again after the PCH).

Usage: make_ps4_pch.py <generated/default/fs_pch.h> <out.h> [TABLE_BASE]
"""
import sys

src, dst = sys.argv[1], sys.argv[2]
text = open(src, encoding="utf-8").read()
GUARD = "FS_PS4_PCH_H"

# 1. The interrupt locks.
OLD_LOCKS_START = "#define REX_CHECK_GLOBAL_LOCK()"
OLD_LOCKS_END = "rex::thread::global_critical_region::mutex().unlock();                                \\\n  } while (0)\n"
i = text.find(OLD_LOCKS_START)
j = text.find(OLD_LOCKS_END, i)
if i < 0 or j < 0 or text.count(OLD_LOCKS_START) != 1:
    sys.exit("interrupt lock macros not found exactly once")
j += len(OLD_LOCKS_END)
NEW_LOCKS = """// PS4 (make_ps4_pch.py, 1): the interrupt locks per thread unless ppc_msr_cerrojo_global_().
inline bool& ppc_msr_cerrojo_global_() {
  static bool global = false;
  return global;
}

inline i32& ppc_msr_profundidad_() {
  static thread_local i32 profundidad = 0;
  return profundidad;
}

#define REX_CHECK_GLOBAL_LOCK()                                          \\
  (ppc_msr_cerrojo_global_() ? ([&]() -> u64 {                           \\
    auto lock_ = rex::thread::global_critical_region::AcquireDirect();   \\
    return ppc_global_lock_count_().load() ? 0 : 0x8000;                 \\
  }())                                                                   \\
                             : (ppc_msr_profundidad_() ? u64(0) : u64(0x8000)))

#define REX_ENTER_GLOBAL_LOCK()                              \\
  do {                                                       \\
    if (ppc_msr_cerrojo_global_()) {                         \\
      rex::thread::global_critical_region::mutex().lock();   \\
      ppc_global_lock_count_().fetch_add(1);                 \\
    } else {                                                 \\
      ++ppc_msr_profundidad_();                              \\
    }                                                        \\
  } while (0)

#define REX_LEAVE_GLOBAL_LOCK()                              \\
  do {                                                       \\
    if (ppc_msr_cerrojo_global_()) {                         \\
      ppc_global_lock_count_().fetch_sub(1);                 \\
      rex::thread::global_critical_region::mutex().unlock(); \\
    } else {                                                 \\
      --ppc_msr_profundidad_();                              \\
    }                                                        \\
  } while (0)
"""
text = text[:i] + NEW_LOCKS + text[j:]

# 2. REX_RAW_ADDR_W.
if "REX_RAW_ADDR_W" not in text:
    text = text.rstrip() + """

// PS4 (make_ps4_pch.py, 2): stores written as REX_RAW_ADDR_W by some passes.
#ifndef REX_RAW_ADDR_W
#define REX_RAW_ADDR_W(x, n) REX_RAW_ADDR(x)
#endif
"""

# 3. Guest stack accesses (r1), without volatile.
if "REX_SLOAD_U32" not in text:
    text = text.rstrip() + """

// PS4 (make_ps4_pch.py, 3): guest stack accesses (r1), without volatile.
#define REX_SLOAD_U8(x) ({ u8 rex_sv_; __builtin_memcpy(&rex_sv_, base + (u32)(x), 1); rex_sv_; })
#define REX_SLOAD_U16(x) ({ u16 rex_sv_; __builtin_memcpy(&rex_sv_, base + (u32)(x), 2); __builtin_bswap16(rex_sv_); })
#define REX_SLOAD_U32(x) ({ u32 rex_sv_; __builtin_memcpy(&rex_sv_, base + (u32)(x), 4); __builtin_bswap32(rex_sv_); })
#define REX_SLOAD_U64(x) ({ u64 rex_sv_; __builtin_memcpy(&rex_sv_, base + (u32)(x), 8); __builtin_bswap64(rex_sv_); })
#define REX_SSTORE_U8(x, y) ({ u8 rex_sv_ = (u8)(y); __builtin_memcpy(base + (u32)(x), &rex_sv_, 1); })
#define REX_SSTORE_U16(x, y) ({ u16 rex_sv_ = __builtin_bswap16(y); __builtin_memcpy(base + (u32)(x), &rex_sv_, 2); })
#define REX_SSTORE_U32(x, y) ({ u32 rex_sv_ = __builtin_bswap32(y); __builtin_memcpy(base + (u32)(x), &rex_sv_, 4); })
#define REX_SSTORE_U64(x, y) ({ u64 rex_sv_ = __builtin_bswap64(y); __builtin_memcpy(base + (u32)(x), &rex_sv_, 8); })
"""

# 4. The physical heap's host offset.
OFFSET = "#if REX_PLATFORM_WIN32 || (REX_PLATFORM_MAC && REX_ARCH_ARM64)\n#define REX_PHYS_HOST_OFFSET"
if text.count(OFFSET) != 1:
    sys.exit("REX_PHYS_HOST_OFFSET condition not found exactly once")
text = text.replace(OFFSET, "#if REX_PLATFORM_WIN32 || REX_PLATFORM_PS4 || (REX_PLATFORM_MAC && REX_ARCH_ARM64)\n"
                            "#define REX_PHYS_HOST_OFFSET")

# 5. vmaddfp / vnmsubfp and the fmadd family unfused.
if "REX_VMADDFP" not in text:
    text = text.rstrip() + """

// PS4 (make_ps4_pch.py, 5): the Jaguar has no FMA unit, so a multiply and an add (one rounding more than the console).
#include <simde/x86/sse.h>
#define REX_VMADDFP(a, b, c) simde_mm_add_ps(simde_mm_mul_ps((a), (b)), (c))
#define REX_VNMSUBFP(a, b, c) simde_mm_sub_ps((c), simde_mm_mul_ps((a), (b)))
#if defined(__FMA__)
#define REX_FMA(a, b, c) std::fma((a), (b), (c))
#else
#define REX_FMA(a, b, c) ((a) * (b) + (c))
#endif
"""

# 6. Register + displacement accesses with the heap offset from the base register.
if "REX_LOAD_U32_B" not in text:
    text = text.rstrip() + """

// PS4 (make_ps4_pch.py, 6): a register + displacement access takes the 0xE0000000 heap's host offset from its base
// register (MP3's tools/patch_phys_base.py), so the compiler checks a pointer once for all its accesses.
#define REX_LOAD_U8_B(b, d) (*(volatile u8*)(base + (u32)((b) + (d)) + REX_PHYS_HOST_OFFSET(b)))
#define REX_LOAD_U16_B(b, d) __builtin_bswap16(*(volatile u16*)(base + (u32)((b) + (d)) + REX_PHYS_HOST_OFFSET(b)))
#define REX_LOAD_U32_B(b, d) __builtin_bswap32(*(volatile u32*)(base + (u32)((b) + (d)) + REX_PHYS_HOST_OFFSET(b)))
#define REX_LOAD_U64_B(b, d) __builtin_bswap64(*(volatile u64*)(base + (u32)((b) + (d)) + REX_PHYS_HOST_OFFSET(b)))
#define REX_STORE_U8_B(b, d, y) (*(volatile u8*)(base + (u32)((b) + (d)) + REX_PHYS_HOST_OFFSET(b)) = (y))
#define REX_STORE_U16_B(b, d, y) \\
  (*(volatile u16*)(base + (u32)((b) + (d)) + REX_PHYS_HOST_OFFSET(b)) = __builtin_bswap16(y))
#define REX_STORE_U32_B(b, d, y) \\
  (*(volatile u32*)(base + (u32)((b) + (d)) + REX_PHYS_HOST_OFFSET(b)) = __builtin_bswap32(y))
#define REX_STORE_U64_B(b, d, y) \\
  (*(volatile u64*)(base + (u32)((b) + (d)) + REX_PHYS_HOST_OFFSET(b)) = __builtin_bswap64(y))
"""

# 8. The dispatch table's address.
if len(sys.argv) > 3:
    TABLE = "(*(PPCFunc**)(x + REX_IMAGE_BASE + REX_IMAGE_SIZE + (u64(u32(y) - REX_CODE_BASE) * 2)))"
    if text.count(TABLE) != 1:
        sys.exit("REX_LOOKUP_FUNC's table not found exactly once")
    text = text.replace(TABLE, f"(*(PPCFunc**)(x + {int(sys.argv[3], 16):#x}ull + (u64(u32(y) - REX_CODE_BASE) * 2)))")

# 7. An include guard around the whole header.
if GUARD not in text:
    text = f"#ifndef {GUARD}\n#define {GUARD}\n" + text.rstrip() + f"\n\n#endif  // {GUARD}\n"

# Only when it changes: every recompiled unit depends on this header through the PCH.
try:
    previous = open(dst, encoding="utf-8").read()
except OSError:
    previous = None
if previous == text:
    print("unchanged", dst)
else:
    open(dst, "w", encoding="utf-8", newline="\n").write(text)
    print("wrote", dst)
