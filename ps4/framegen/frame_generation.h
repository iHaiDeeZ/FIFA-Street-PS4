/**
 * @file        ui/frame_generation.h
 * @brief       What the presenter's frame generation is doing, for a menu or a frame counter
 *
 * The settings are the cvars frame_generation (off by default), frame_generation_flow, frame_generation_hud and
 * frame_generation_debug, all live (src/ui/vulkan/frame_interpolation.cpp).
 */
#pragma once

namespace rex::ui {

struct FrameGenerationStatus {
  bool available = true;    // false: this GPU or its memory could not run it (the log says why)
  bool generating = false;  // false while the game is too fast or too slow for it
  float game_fps = 0.0f;    // the last report's averages
  float shown_fps = 0.0f;
  float gpu_ms = 0.0f;      // for each generated frame
};
// Any thread.
FrameGenerationStatus GetFrameGenerationStatus();

}  // namespace rex::ui
