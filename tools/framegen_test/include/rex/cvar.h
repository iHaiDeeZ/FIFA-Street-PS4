// Stand-ins for the SDK's headers: just what frame_interpolation.cpp uses.
#pragma once
#include <cstdint>
struct TestCvar { TestCvar& range(int, int) { return *this; } };
#define REXCVAR_DEFINE_BOOL(name, value, ...) bool FLAG_##name = value; static TestCvar cvar_##name = TestCvar()
#define REXCVAR_DEFINE_INT32(name, value, ...) int32_t FLAG_##name = value; static TestCvar cvar_##name = TestCvar()
#define REXCVAR_GET(name) FLAG_##name
