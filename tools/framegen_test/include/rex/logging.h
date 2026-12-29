#pragma once
#include <cstdio>
#include <format>
#define REXLOG_INFO(...) (void)std::printf("  log: %s\n", std::format(__VA_ARGS__).c_str())
#define REXLOG_ERROR(...) (void)std::printf("  ERROR: %s\n", std::format(__VA_ARGS__).c_str())
