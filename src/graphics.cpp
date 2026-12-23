#include "graphics.h"
#include "assets.h"
#include "common.h"
#include "render.h"
#include "ui.h"
#include <cstdio>
#include <string>

namespace graphics {

Config config;

static Uint64 g_last_input_ns = 0;
static bool g_hidden = false;
static bool g_focused = true;
static const Uint64 kIdleAfterNs = 10ull * 1000000000ull;

static Uint64 g_fps_window_start = 0;
static int g_fps_frames = 0;
static float g_fps = 0;

void apply_creation_hints() {
    // Environment variables (SDL_RENDER_DRIVER etc.) still take precedence.
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, config.use_gpu_renderer ? "gpu,opengles2" : "opengles2");
    SDL_SetHint(SDL_HINT_RENDER_GPU_LOW_POWER, config.prefer_low_power ? "1" : "0");
}

const char* renderer_name() {
    const char* n = g_app.renderer ? SDL_GetRendererName(g_app.renderer) : nullptr;
    return n ? n : "none";
}

void apply_live() {
    if (!g_app.renderer) return;
    if (!SDL_SetRenderVSync(g_app.renderer, config.vsync) && config.vsync == SDL_RENDERER_VSYNC_ADAPTIVE)
        SDL_SetRenderVSync(g_app.renderer, 1); // adaptive isn't supported everywhere
}

void note_input() { g_last_input_ns = SDL_GetTicksNS(); }

void on_window_event(const SDL_Event& e) {
    switch (e.type) {
        case SDL_EVENT_WINDOW_HIDDEN:
        case SDL_EVENT_WINDOW_MINIMIZED:
        case SDL_EVENT_WINDOW_OCCLUDED:
            g_hidden = true;
            break;
        case SDL_EVENT_WINDOW_SHOWN:
        case SDL_EVENT_WINDOW_RESTORED:
        case SDL_EVENT_WINDOW_EXPOSED:
            g_hidden = false;
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED: g_focused = true; note_input(); break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:   g_focused = false; break;
        default: break;
    }
}

bool should_draw() { return !g_hidden; }

void pace_frame(Uint64 frame_start_ns, bool animating) {
    Uint64 now = SDL_GetTicksNS();
    bool idle = !animating && (!g_focused || now - g_last_input_ns > kIdleAfterNs);

    if (g_hidden) {
        // Nothing is drawn; wake for events or to keep playback state moving.
        SDL_WaitEventTimeout(nullptr, 250);
        return;
    }

    int fps = config.frame_cap;
    if (idle && config.idle_fps > 0 && (fps == 0 || config.idle_fps < fps)) fps = config.idle_fps;
    if (fps <= 0) return;

    Uint64 period = 1000000000ull / (Uint64)fps;
    Uint64 spent = now - frame_start_ns;
    if (spent >= period) return;
    Uint64 remaining = period - spent;
    if (idle) {
        // Long waits end early on input so the UI never feels slow to respond.
        SDL_WaitEventTimeout(nullptr, (Sint32)(remaining / 1000000ull));
    } else {
        SDL_DelayPrecise(remaining);
    }
}

void draw_fps_overlay() {
    Uint64 now = SDL_GetTicksNS();
    if (g_fps_window_start == 0) g_fps_window_start = now;
    ++g_fps_frames;
    if (now - g_fps_window_start >= 500000000ull) {
        g_fps = g_fps_frames * 1e9f / (float)(now - g_fps_window_start);
        g_fps_frames = 0;
        g_fps_window_start = now;
    }
    if (!config.show_fps) return;
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.0f fps  %s", g_fps, renderer_name());
    TTF_Font* f = assets::fonts.xs ? assets::fonts.xs : assets::fonts.small;
    float w = (float)ui::text_width(f, buf), h = (float)ui::text_height(f);
    // Top centre: the corners hold the clock, track counter and transport buttons.
    float x = (g_app.screen_w - w) * 0.5f;
    render::set_color(Color{0, 0, 0, 0.55f});
    render::rect_fill(x - 8, 6, w + 16, h + 8);
    ui::draw_text(buf, x, 10, f, Color{1, 1, 1, 0.9f});
}

} // namespace graphics
