#!/usr/bin/env python3
"""patch_sound_math.py GENERATED_GAME_DIR: the mixer's effects in single precision, in a file of their own.

EA's mixer runs the effects of a match's voices in one job for every 5.33 ms of sound. Recompiled as usual that took
about 5.2 ms on the PS4 (v00.06: 10 % of the blocks came too late, the crackle), for three reasons that the Xbox 360
does not have:

  * vlogefp, a rough logarithm of 4 values in one instruction, was 4 calls of log2f (64 of them in the compressor
    sub_8327DD30, which runs for some 20 voices);
  * each single-precision step was: convert to double, calculate, convert back;
  * the floating point mode (denormals: scalar code keeps them, vector code drops them) was switched several times for
    every few samples, which stops a small core each time.

This moves the functions below from the fs_recomp files to fs_sound.cpp (compiled without -ffp-model=strict, see
CMakeLists.txt) and there: calculates single steps in single precision (a multiply-add rounds twice instead of once),
takes 4 logarithms at once, and leaves the mode at "drop denormals". fs_sound_reference.inc keeps the functions as they
were; only the PC test compiles it, to compare the two (guest_threads.cpp, HOST_MIX_COMPARE).
"""
import os
import re
import sys

FUNCTIONS = """
8326A738 8326B1E8 8326B6E0 8326B750 8326BCD0 8326BFA0 8326C640 8326C738 8326C798 8326C8C8 8326CC18 8326CFC0 8326DAA0
8326DF70 8326E0A0 8326E7D0 8326EA88 8326EC68 8326ED98 8326F9B8 8326FAC0 83270910 832709D0 83270B58 832711E0 83272560
83272600 832727C0 83272890 83272948 83272A60 83272B78 83272C30 83272F30 83272FF0 83273378 832734D0 83273798 83273800
83273B10 83273D00 832740A0 832741E8 832744F8 83274598 832746D0 832749D0 83274AE8 83275D08 832762C0 83276438 83276F30
832770A0 832772B8 832778C0 832779F0 83277A98 83277D00 83277FC0 83278080 83278188 83278200 832782B8 83278420 83278690
83278860 83278910 832789F0 83279578 832795E0 832796D8 8327A428 8327A4B0 8327A5B8 8327DD30 83280520 83280EF0 83281000
832810A0 832814D8 83281558 832818B8 83282318 83282D50 83282F58 83283FC8 832840B0 83284498 83284670 83284D20 83285588
832856D8 83286078 832863D8 83286528 83286EB8 83287388 83287410 83287A30 83287E38 83288158 83288858 83288AA8 83288B28
8328A880 8328B138 8328BAE0 8328BD98 8328E818 8328ED38 8328FF20 832907A0 83290A50 832920A0 83293400 832939F8 83293BB0
832A3080
""".split()

src = sys.argv[1]
names = set(FUNCTIONS)
files = sorted((n for n in os.listdir(src) if re.fullmatch(r"fs_recomp\.\d+\.cpp", n)), key=lambda n: int(n.split(".")[1]))
start = re.compile(r'^(?:extern "C" void __fast__sub_|DEFINE_REX_FUNC\(sub_)([0-9A-F]{8})\b[^\n]*\{\n', re.M)

bodies = {}  # name -> its definitions, in order
for n in files:
    path = os.path.join(src, n)
    text = open(path, encoding="utf-8").read()
    cut = []
    for m in start.finditer(text):
        if m[1] in names:
            end = text.index("\n}\n", m.start()) + 3
            cut.append((m.start(), end))
            bodies.setdefault(m[1], []).append(text[m.start():end])
    if cut:
        for a, b in reversed(cut):
            text = text[:a] + text[b:]
        open(path, "w", encoding="utf-8", newline="").write(text)
out = os.path.join(src, "fs_sound.cpp")
if not bodies and os.path.exists(out):
    print("patch_sound_math: patched 0 (was there already)")
    sys.exit(0)
if missing := names - set(bodies):
    sys.exit(f"patch_sound_math: not found: {' '.join(sorted(missing))}")

R = r"((?:L_|ctx\.)f\d+\.f64)"
counts = {}


def sub(what, pattern, new, text):
    text, n = re.subn(pattern, new, text)
    counts[what] = counts.get(what, 0) + n
    return text


def single(text):
    text = sub("multiply-adds", rf"double\(float\(REX_FMA\({R}, {R}, (-?){R}\)\)\)",
               r"double(float(\1) * float(\2) + \3float(\4))", text)
    text = sub("multiply-adds", rf"double\(float\(-REX_FMA\({R}, {R}, (-?){R}\)\)\)",
               r"double(-(float(\1) * float(\2) + \3float(\4)))", text)
    text = sub("other steps", rf"double\(float\({R} ([-+*/]) {R}\)\)", r"double(float(\1) \2 float(\3))", text)
    text = sub("logarithms", r"(L_v\d+|ctx\.v\d+)\.f32\[0\] = log2f\(((?:L_|ctx\.)v\d+)\.f32\[0\]\);\n"
                             r"(?:\s*\1\.f32\[[123]\] = log2f\(\2\.f32\[[123]\]\);\n){3}",
               r"simde_mm_store_ps(\1.f32, fs_log2(simde_mm_load_ps(\2.f32)));\n", text)
    text = sub("mode switches", r"\bctx\.fpscr\.disableFlushMode(?:Unconditional)?\(\);", ";", text)
    text = sub("mode switches", r"\bctx\.fpscr\.enableFlushMode(?:Unconditional)?\(\);", ";", text)
    return text


HEAD = '#include "fs_pch.h"\n#include "fs_funcs.h"\n#include "fs_fast.h"\n#include "fs_inline_helpers.h"\n'
new = ["// The mixer's effects (written by ps4/tools/patch_sound_math.py).\n" + HEAD + '''
// log2 of 4 values (Cephes' logf); 0 and denormals give -infinity, values below 0 NaN.
static inline simde__m128 fs_log2(simde__m128 x) {
	const simde__m128 smallest = simde_mm_set1_ps(1.17549435e-38f), one = simde_mm_set1_ps(1.0f);
	const simde__m128 zero = simde_mm_cmplt_ps(x, smallest);
	const simde__m128 wrong = simde_mm_or_ps(simde_mm_cmplt_ps(x, simde_mm_setzero_ps()), simde_mm_cmpunord_ps(x, x));
	const simde__m128 infinite = simde_mm_cmpeq_ps(x, simde_mm_set1_ps(__builtin_inff()));
	const simde__m128i bits = simde_mm_castps_si128(x);
	// x = 2^e * m with m from sqrt(1/2) to sqrt(2)
	const simde__m128i e = simde_mm_srai_epi32(simde_mm_sub_epi32(bits, simde_mm_set1_epi32(0x3F3504F3)), 23);
	const simde__m128 m = simde_mm_sub_ps(simde_mm_castsi128_ps(simde_mm_sub_epi32(bits, simde_mm_slli_epi32(e, 23))), one);
	simde__m128 p = simde_mm_set1_ps(7.0376836292e-2f);
	for (const float c : {-1.1514610310e-1f, 1.1676998740e-1f, -1.2420140846e-1f, 1.4249322787e-1f, -1.6668057665e-1f,
	                      2.0000714765e-1f, -2.4999993993e-1f, 3.3333331174e-1f}) {
		p = simde_mm_add_ps(simde_mm_mul_ps(p, m), simde_mm_set1_ps(c));
	}
	const simde__m128 square = simde_mm_mul_ps(m, m);
	simde__m128 ln = simde_mm_mul_ps(simde_mm_mul_ps(p, square), m);
	ln = simde_mm_add_ps(simde_mm_sub_ps(ln, simde_mm_mul_ps(square, simde_mm_set1_ps(0.5f))), m);
	simde__m128 r = simde_mm_add_ps(simde_mm_mul_ps(ln, simde_mm_set1_ps(1.44269504f)), simde_mm_cvtepi32_ps(e));
	r = simde_mm_blendv_ps(r, simde_mm_set1_ps(-__builtin_inff()), zero);
	r = simde_mm_blendv_ps(r, x, infinite);
	return simde_mm_blendv_ps(r, simde_mm_set1_ps(__builtin_nanf("")), wrong);
}

#if defined(FS_SOUND_COMPARE)
extern bool fs_sound_reference;  // the PC test: the functions as they were
#define FS_REFERENCE(...) if (fs_sound_reference) { __VA_ARGS__; return; }
#else
#define FS_REFERENCE(...)
#endif

''']
reference = ["// The mixer's effects as recompiled, for the PC test (written by ps4/tools/patch_sound_math.py).\n" + HEAD + "\n"]
for name in FUNCTIONS:
    for text in bodies[name]:
        line, rest = text.split("\n", 1)
        if line.startswith("DEFINE_REX_FUNC"):
            if f"__fast__sub_{name}(" in rest:
                new.append(text + "\n")  # only calls the other one
                continue
            call = f"reference_sub_{name}(ctx, base)"
            decl = f'extern "C" void reference_sub_{name}(PPCContext& __restrict ctx, uint8_t* base)'
        else:
            args = ", ".join(["ctx", "base", *re.findall(r"\b(a_[rfv]\d+)\b", line)])
            call = f"reference_fast_{name}({args})"
            decl = line.replace(f"__fast__sub_{name}", f"reference_fast_{name}").rstrip(" {")
        reference.append(f"{decl} {{\n{rest}\n")
        new.append(f"#if defined(FS_SOUND_COMPARE)\n{decl};\n#endif\n{line}\n\tFS_REFERENCE({call})\n"
                   f"\tctx.fpscr.enableFlushMode();\n{single(rest)}\n")
open(out, "w", encoding="utf-8", newline="").write("".join(new))
open(os.path.join(src, "fs_sound_reference.inc"), "w", encoding="utf-8", newline="").write("".join(reference))
cmake = os.path.join(src, "sources.cmake")
text = open(cmake, encoding="utf-8").read()
if "fs_sound.cpp" not in text:
    open(cmake, "a", encoding="utf-8", newline="").write(
        '\nlist(APPEND GENERATED_SOURCES "${CMAKE_CURRENT_LIST_DIR}/fs_sound.cpp")  # ps4/tools/patch_sound_math.py\n')
if not counts.get("logarithms") or "log2f" in "".join(new):
    sys.exit("patch_sound_math: a logarithm was not recognized")
print(f"patch_sound_math: patched {len(FUNCTIONS)} functions: " + ", ".join(f"{v} {k}" for k, v in counts.items()))
