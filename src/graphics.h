#pragma once
// Graphics settings that act on the renderer and the frame loop: renderer
// choice, GPU preference, vsync, frame cap, idle frame rate, effect quality.
#include <SDL3/SDL.h>

namespace graphics {

enum class Effects { Full, Light, Off };

struct Config {
    bool use_gpu_renderer = true;  // SDL GPU (Vulkan) instead of OpenGL ES 2
    bool prefer_low_power = true;  // integrated GPU on hybrid laptops
    int vsync = 1;                 // 1 on, SDL_RENDERER_VSYNC_ADAPTIVE, 0 off
    int frame_cap = 60;            // 0 = unlimited
    int idle_fps = 10;             // 0 = don't slow down when idle
    bool shader_effects = true;
    Effects effects = Effects::Full;
    bool show_fps = false;
};

extern Config config;

// Before the renderer is created: picks the driver and GPU preference.
void apply_creation_hints();
// Name of the renderer actually in use ("gpu", "opengles2", ...).
const char* renderer_name();
// Re-applies vsync and anything else that can change live.
void apply_live();

// Frame loop hooks.
void note_input();                 // key, button, mouse or wheel input
void on_window_event(const SDL_Event& e);
bool should_draw();                // false while the window is hidden
// Sleeps until the next frame is due. `animating` keeps the full frame rate
// (e.g. visualizer running) even when there's been no input.
void pace_frame(Uint64 frame_start_ns, bool animating);
void draw_fps_overlay();

} // namespace graphics
