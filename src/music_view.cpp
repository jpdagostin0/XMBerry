// Port of music_view.lua. Same display sleep behavior, lock combo, options popup.
#include "music_view.h"
#include "assets.h"
#include "background.h"
#include "common.h"
#include "gamepad.h"
#include "music_player.h"
#include "render.h"
#include "settings.h"
#include "theme.h"
#include "ui.h"
#include "utils.h"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace music_view {

bool buttons_locked = false;
static float idle_seconds = 0;
static float display_sleep_alpha = 0;
static bool  display_sleeping = false;

struct ContextMenu {
    bool active = false;
    float alpha = 0;
    int selected_idx = 1;
    std::vector<std::string> items = {"repeat_one", "display_sleep", "auto_sleep", "visualizer"};
};
static ContextMenu cm;

static const std::unordered_set<std::string>& hold_wake_blocked_keys() {
    static const std::unordered_set<std::string> s = {"pageup", "pagedown", "l", "e"};
    return s;
}

static std::string repeat_label() { return music_player::s.repeat_one ? "On" : "Off"; }

static std::string auto_sleep_label() {
    if (music_player::s.auto_sleep_minutes <= 0) return "Off";
    char buf[16]; std::snprintf(buf, sizeof(buf), "%dm", music_player::s.auto_sleep_minutes);
    return buf;
}

static std::string display_sleep_label() {
    auto* opt = settings::get_option("display_sleep");
    if (!opt || opt->choices.empty()) return "Off";
    int idx = std::max(1, std::min((int)opt->choices.size(), opt->value)) - 1;
    return opt->choices[idx];
}

static std::string visualizer_label() {
    if (music_player::s.visualizer_mode == "off")  return "Off";
    if (music_player::s.visualizer_mode == "bars") return "Bars";
    return "Wave";
}

static void cycle_current_option(int direction) {
    if (cm.selected_idx < 1 || cm.selected_idx > (int)cm.items.size()) return;
    const std::string& selected = cm.items[cm.selected_idx - 1];
    if (selected == "repeat_one") {
        music_player::set_repeat_one(!music_player::s.repeat_one);
    } else if (selected == "display_sleep") {
        if (auto* opt = settings::get_option("display_sleep")) {
            int n = (int)opt->choices.size();
            if (n > 0) {
                int v = opt->value + direction;
                if (v > n) v = 1;
                if (v < 1) v = n;
                opt->value = v;
                settings::apply();
                settings::save();
            }
        }
    } else if (selected == "auto_sleep") {
        int v = music_player::s.auto_sleep_minutes + direction;
        if (v > 30) v = 0;
        if (v < 0)  v = 30;
        music_player::set_auto_sleep_minutes(v);
    } else if (selected == "visualizer") {
        static const char* modes[] = {"off", "wave", "bars"};
        int idx = 1;
        for (int i = 0; i < 3; ++i) if (music_player::s.visualizer_mode == modes[i]) { idx = i + 1; break; }
        idx += direction;
        if (idx > 3) idx = 1;
        if (idx < 1) idx = 3;
        music_player::set_visualizer_mode(modes[idx - 1]);
    }
}

struct Transport {
    float y, prev_x, play_x, next_x, options_x, repeat_x;
    float bar_x, bar_y, bar_w;
};

static Transport transport(int w, int h) {
    Transport t;
    t.y = h - 42.0f;
    t.prev_x = 40; t.play_x = 100; t.next_x = 160; t.options_x = 220; t.repeat_x = 272;
    t.bar_w = w * 0.4f;
    t.bar_x = w - t.bar_w - 30;
    t.bar_y = h - 30.0f;
    return t;
}

struct MenuBox { float x, y, w, h, row_h; };

static MenuBox menu_box(int w, int h) {
    MenuBox m;
    m.w = 300; m.row_h = 44;
    m.h = (float)cm.items.size() * m.row_h + 28;
    m.x = w - m.w - 20;
    m.y = transport(w, h).bar_y - m.h - 48;
    return m;
}

// Two triangles and a bar: |<< for dir -1, >>| for dir 1.
static void draw_skip_button(float cx, float cy, int dir, const Color& c) {
    SDL_FColor fc{c.r, c.g, c.b, c.a};
    float s = 11;
    SDL_Vertex v[6];
    for (int k = 0; k < 2; ++k) {
        float base = cx + dir * (k * s - s);
        v[k * 3 + 0] = {{base, cy - s}, fc, {0, 0}};
        v[k * 3 + 1] = {{base, cy + s}, fc, {0, 0}};
        v[k * 3 + 2] = {{base + dir * s, cy}, fc, {0, 0}};
    }
    SDL_RenderGeometry(g_app.renderer, nullptr, v, 6, nullptr, 0);
    render::set_color(c);
    render::rect_fill(dir > 0 ? cx + s : cx - s - 3, cy - s, 3, 2 * s);
}

// Up Next list under the track info. queue_focus is the highlighted row while
// the list has keyboard focus (Down enters it), -1 otherwise.
static int queue_focus = -1;
static const float kQueueRowH = 36;
static const float kQueueHeaderH = 40;

static size_t queue_rows(int h, float top) {
    float bottom = h - 110.0f; // keep clear of the transport row
    return (size_t)std::max(0.0f, std::floor((bottom - top - kQueueHeaderH) / kQueueRowH));
}

static float queue_top() { return 60 + 120; }

static void draw_up_next(float x, float y, float w, int h, float a) {
    auto queue = music_player::up_next(queue_rows(h, y));
    if (queue_focus >= (int)queue.size()) queue_focus = (int)queue.size() - 1;
    if (queue.empty()) return;
    Color hc{theme::text.r, theme::text.g, theme::text.b, 0.5f * a};
    ui::draw_text(queue_focus >= 0 ? "Up Next  (A: play, B: back)" : "Up Next", x, y, assets::fonts.xs, hc);
    for (size_t i = 0; i < queue.size(); ++i) {
        float ry = y + kQueueHeaderH + i * kQueueRowH;
        bool focused = (int)i == queue_focus;
        if (focused) {
            render::set_color(Color{theme::accent.r, theme::accent.g, theme::accent.b, 0.28f * a});
            render::rect_fill_rounded(x - 10, ry - 4, w, kQueueRowH - 2, 8);
        }
        std::string line = queue[i].title + (queue[i].artist.empty() ? "" : "  -  " + queue[i].artist);
        line = utils::truncate_text(line, assets::fonts.small, (int)(w - 20));
        float alpha = (focused ? 1.0f : 0.6f - 0.04f * std::min<size_t>(i, 8)) * a;
        ui::draw_text(line, x, ry, assets::fonts.small, Color{theme::text.r, theme::text.g, theme::text.b, alpha});
    }
}

static bool queue_keypressed(const std::string& key) {
    int h = g_app.screen_h;
    auto queue = music_player::up_next(queue_rows(h, queue_top()));
    if (queue_focus < 0) {
        if (key == "down" && !queue.empty()) { queue_focus = 0; return true; }
        return false;
    }
    if (queue.empty()) { queue_focus = -1; return false; }
    if (key == "down") { queue_focus = std::min((int)queue.size() - 1, queue_focus + 1); return true; }
    if (key == "up")   { queue_focus = queue_focus == 0 ? -1 : queue_focus - 1; return true; }
    if (key == "a" || key == "return") {
        music_player::play_up_next(queue[queue_focus]);
        queue_focus = -1;
        return true;
    }
    if (key == "b" || key == "backspace") { queue_focus = -1; return true; }
    return false;
}

void init() {
    int info_w = (int)(g_app.screen_w * 0.65f);
    music_player::s.marquees["title"]  = ui::new_marquee(info_w);
    music_player::s.marquees["artist"] = ui::new_marquee(info_w);
    music_player::s.marquees["album"]  = ui::new_marquee(info_w);
    buttons_locked = false;
}

void on_music_opened() {
    idle_seconds = 0;
    display_sleep_alpha = 0;
    display_sleeping = false;
}
void on_music_closed() {
    idle_seconds = 0;
    display_sleep_alpha = 0;
    display_sleeping = false;
}
void register_user_input() {
    idle_seconds = 0;
    display_sleeping = false;
}
bool is_display_sleeping() { return display_sleep_alpha > 0.01f; }

void update(float dt) {
    if (!music_player::s.active) return;
    int sleep_seconds = settings::display_sleep_seconds;
    if (sleep_seconds <= 0) {
        idle_seconds = 0;
        display_sleeping = false;
        display_sleep_alpha = std::max(0.0f, display_sleep_alpha - dt * 6);
        return;
    }
    idle_seconds += dt;
    if (idle_seconds >= sleep_seconds) {
        display_sleep_alpha = std::min(1.0f, display_sleep_alpha + dt * 2);
    } else {
        display_sleep_alpha = std::max(0.0f, display_sleep_alpha - dt * 6);
    }
    display_sleeping = (display_sleep_alpha >= 0.99f);
}

void draw() {
    if (!music_player::s.active) return;
    int w = g_app.screen_w, h = g_app.screen_h;
    float a = music_player::s.fade_alpha;

    if (!music_player::s.playlist.empty()) {
        Color hc{theme::text.r, theme::text.g, theme::text.b, 0.7f * a};
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%d of %zu", music_player::s.current_index + 1, music_player::s.playlist.size());
        ui::draw_text_aligned(buf, 0, 10, w - 16, assets::fonts.small, hc, "right");
    }

    // Album art panel
    float art_size = std::min((float)w, (float)h) * 0.3f;
    float art_x = w * 0.05f, art_y = 60;

    if (background::has_custom_wallpaper()) {
        float panel_x = w * 0.03f;
        float panel_y = art_y - 14;
        float panel_w = w * 0.94f;
        float panel_h = art_size + 24;
        render::set_color(Color{0.04f, 0.05f, 0.07f, 0.42f * a});
        render::rect_fill_rounded(panel_x, panel_y, panel_w, panel_h, 14);
        render::set_color(Color{theme::text.r, theme::text.g, theme::text.b, 0.08f * a});
        render::rect_line_rounded(panel_x, panel_y, panel_w, panel_h, 14, 2);
    }

    SDL_Texture* cover = (SDL_Texture*)music_player::s.cover_art;
    if (cover) {
        float iw, ih;
        SDL_GetTextureSize(cover, &iw, &ih);
        float scale = art_size / std::max(iw, ih);
        float draw_w = iw * scale, draw_h = ih * scale;
        float ox = (art_size - draw_w) * 0.5f;
        float oy = (art_size - draw_h) * 0.5f;
        render::set_color(Color{theme::text.r, theme::text.g, theme::text.b, 0.1f * a});
        render::rect_fill_rounded(art_x - 4, art_y - 4, art_size + 8, art_size + 8, 6);
        SDL_SetTextureColorModFloat(cover, 1, 1, 1);
        SDL_SetTextureAlphaModFloat(cover, a);
        render::draw_texture(cover, art_x + ox, art_y + oy, draw_w, draw_h);
    } else {
        render::set_color(Color{theme::text.r, theme::text.g, theme::text.b, 0.1f * a});
        render::rect_fill_rounded(art_x - 4, art_y - 4, art_size + 8, art_size + 8, 6);
        ui::draw_icon(assets::get_image("music"),
            art_x + art_size * 0.5f, art_y + art_size * 0.5f,
            art_size * 0.4f, theme::text, 0.2f * a);
    }

    // Track info
    float info_x = w * 0.3f;
    float info_y = 60;
    float info_w = w * 0.65f;
    float extra_y = info_y + 120;

    // Title / artist / album
    auto& mq = music_player::s.marquees;
    std::string track_name = !music_player::s.tags.title.empty()
        ? music_player::s.tags.title : utils::get_track_name(music_player::s.current_track.name);
    Color tc{theme::text.r, theme::text.g, theme::text.b, a};
    if (mq.count("title")) {
        ui::draw_marquee(mq["title"], track_name, info_x, info_y, assets::fonts.title, tc, info_x, info_y);
    }
    render::set_color(Color{theme::text.r, theme::text.g, theme::text.b, 0.1f * a});
    render::rect_fill(info_x, info_y + 40, info_w, 1);

    Color ac{theme::text.r, theme::text.g, theme::text.b, 0.7f * a};
    std::string artist = !music_player::s.tags.artist.empty() ? music_player::s.tags.artist : "Unknown Artist";
    if (mq.count("artist")) ui::draw_marquee(mq["artist"], artist, info_x, info_y + 46, assets::fonts.artist, ac, info_x, info_y + 46);

    Color alc{theme::text.r, theme::text.g, theme::text.b, 0.4f * a};
    std::string album = !music_player::s.tags.album.empty() ? music_player::s.tags.album : "Unknown Album";
    if (mq.count("album")) ui::draw_marquee(mq["album"], album, info_x, info_y + 74, assets::fonts.album, alc, info_x, info_y + 74);

    draw_up_next(info_x, extra_y, info_w, h, a);

    std::string ext = utils::get_extension(music_player::s.current_track.path);
    if (!ext.empty()) {
        std::string up = ext.substr(1);
        for (auto& c : up) c = std::toupper((unsigned char)c);
        ui::draw_text_aligned(up, info_x, extra_y, (int)info_w, assets::fonts.small,
            Color{theme::text.r, theme::text.g, theme::text.b, 0.3f * a}, "right");
    }

    const Transport tp = transport(w, h);
    Color bc{theme::text.r, theme::text.g, theme::text.b, 0.8f * a};
    draw_skip_button(tp.prev_x, tp.y, -1, bc);
    SDL_Texture* status_icon = music_player::s.paused ? assets::get_image("pause") : assets::get_image("play");
    ui::draw_icon(status_icon, tp.play_x, tp.y, 48, theme::text, 0.8f * a);
    draw_skip_button(tp.next_x, tp.y, 1, bc);
    ui::draw_icon(assets::get_image("option"), tp.options_x, tp.y, 32, theme::text, 0.6f * a);

    if (buttons_locked && assets::get_image("lock")) {
        ui::draw_icon(assets::get_image("lock"), 48, h - 100, 48, theme::text, 0.95f * a);
    }
    if (music_player::s.repeat_one && assets::get_image("repeat_one")) {
        ui::draw_icon(assets::get_image("repeat_one"), tp.repeat_x, tp.y, 36, theme::text, 0.8f * a);
    }

    // Progress bar
    float bar_w = tp.bar_w, bar_h = 4;
    float bar_x = tp.bar_x, bar_y = tp.bar_y;
    float progress = (music_player::s.duration > 0) ? (float)(music_player::s.elapsed / music_player::s.duration) : 0.0f;

    // Right-aligned "elapsed / duration", measured so long times can't overlap.
    std::string elapsed_text = utils::format_time(music_player::s.elapsed);
    std::string dur_text = "/ " + utils::format_time(music_player::s.duration);
    float right = bar_x + bar_w;
    float dur_w = (float)ui::text_width(assets::fonts.time_dur, dur_text);
    float el_w = (float)ui::text_width(assets::fonts.time_elapsed, elapsed_text);
    Color time_c{theme::text.r, theme::text.g, theme::text.b, 0.9f * a};
    ui::draw_text(dur_text, right - dur_w, bar_y - 30, assets::fonts.time_dur, time_c);
    ui::draw_text(elapsed_text, right - dur_w - 10 - el_w, bar_y - 34, assets::fonts.time_elapsed, time_c);

    ui::draw_progress_bar(bar_x, bar_y, bar_w, bar_h, progress,
        Color{0.55f, 0.65f, 1.0f, 0.9f * a},
        Color{theme::text.r, theme::text.g, theme::text.b, 0.1f * a});

    // Options menu
    if (cm.active) cm.alpha = std::min(1.0f, cm.alpha + 0.2f);
    else           cm.alpha = std::max(0.0f, cm.alpha - 0.2f);

    if (cm.alpha > 0) {
        const MenuBox mb = menu_box(w, h);
        float menu_w = mb.w, row_h = mb.row_h;
        float menu_h = mb.h;
        float menu_x = mb.x;
        float menu_y = mb.y;

        render::set_color(Color{0.05f, 0.05f, 0.08f, 0.92f * cm.alpha});
        render::rect_fill_rounded(menu_x, menu_y, menu_w, menu_h, 14);

        render::set_color(Color{theme::accent.r, theme::accent.g, theme::accent.b, 0.3f * cm.alpha});
        render::rect_line_rounded(menu_x, menu_y, menu_w, menu_h, 14, 2);

        for (size_t i = 0; i < cm.items.size(); ++i) {
            float yy = menu_y + 14 + (float)i * row_h;
            bool focused = ((int)i + 1 == cm.selected_idx);
            std::string label, value;
            const std::string& id = cm.items[i];
            if      (id == "repeat_one")    { label = "Repeat One";    value = repeat_label(); }
            else if (id == "display_sleep") { label = "Display Sleep"; value = display_sleep_label(); }
            else if (id == "auto_sleep")    { label = "Auto Sleep";    value = auto_sleep_label(); }
            else if (id == "visualizer")    { label = "Visualizer";    value = visualizer_label(); }

            if (focused) {
                render::set_color(Color{theme::accent.r, theme::accent.g, theme::accent.b, 0.25f * cm.alpha});
                render::rect_fill_rounded(menu_x + 10, yy - 4, menu_w - 20, row_h - 4, 9);
                ui::draw_glow_text(label, menu_x + 24, yy + 2, assets::fonts.small,
                    Color{theme::text.r, theme::text.g, theme::text.b, cm.alpha}, nullptr);
            } else {
                ui::draw_text(label, menu_x + 24, yy + 2, assets::fonts.small,
                    Color{theme::text.r, theme::text.g, theme::text.b, 0.75f * cm.alpha});
            }
            ui::draw_text_aligned(value, menu_x + 20, yy + 2, (int)(menu_w - 44), assets::fonts.small,
                Color{theme::text.r, theme::text.g, theme::text.b, 0.85f * cm.alpha}, "right");
        }
    }

    if (display_sleep_alpha > 0) {
        render::set_color(Color{0, 0, 0, display_sleep_alpha});
        render::rect_fill(0, 0, w, h);
    }
}

bool mouse_click(float x, float y, int button) {
    if (!music_player::s.active) return false;
    if (button == SDL_BUTTON_RIGHT) return keypressed("b");
    if (button == SDL_BUTTON_MIDDLE) return keypressed("x");
    if (button != SDL_BUTTON_LEFT) return true;

    bool was_sleeping = display_sleeping;
    register_user_input();
    if (was_sleeping || buttons_locked) return true;

    int w = g_app.screen_w, h = g_app.screen_h;
    if (cm.active) {
        const MenuBox mb = menu_box(w, h);
        if (x < mb.x || x > mb.x + mb.w || y < mb.y || y > mb.y + mb.h) { cm.active = false; return true; }
        int i = (int)std::floor((y - mb.y - 10) / mb.row_h);
        if (i >= 0 && i < (int)cm.items.size()) {
            cm.selected_idx = i + 1;
            cycle_current_option(1);
        }
        return true;
    }

    {
        float info_x = w * 0.3f, top = queue_top();
        auto queue = music_player::up_next(queue_rows(h, top));
        if (x >= info_x - 10 && x <= info_x + w * 0.65f && y >= top + kQueueHeaderH - 4) {
            int i = (int)std::floor((y - top - kQueueHeaderH + 4) / kQueueRowH);
            if (i >= 0 && i < (int)queue.size()) { music_player::play_up_next(queue[i]); queue_focus = -1; return true; }
        }
    }
    const Transport tp = transport(w, h);
    auto near = [&](float bx) { return std::hypot(x - bx, y - tp.y) <= 28; };
    if (near(tp.prev_x))    { music_player::prev_track(); return true; }
    if (near(tp.play_x))    { music_player::toggle_pause(); return true; }
    if (near(tp.next_x))    { music_player::next_track(); return true; }
    if (near(tp.options_x)) { cm.active = true; return true; }
    if (x >= tp.bar_x && x <= tp.bar_x + tp.bar_w && std::fabs(y - tp.bar_y) <= 14 && music_player::s.duration > 0) {
        music_player::seek((x - tp.bar_x) / tp.bar_w * music_player::s.duration);
        return true;
    }
    return true;
}

bool mouse_wheel(float dy) {
    if (!music_player::s.active) return false;
    if (cm.active || queue_focus >= 0) {
        if (dy > 0) keypressed("up");
        else if (dy < 0) keypressed("down");
    }
    return true;
}

bool keypressed(const std::string& key) {
    if (!music_player::s.active) return false;

    bool was_sleeping = display_sleeping;
    bool should_ignore_wake = buttons_locked && hold_wake_blocked_keys().count(key) > 0;

    bool lock_combo = (key == "y" && gamepad::is_logical_down("right"))
                   || (key == "right" && gamepad::is_logical_down("y"));

    if (!should_ignore_wake) register_user_input();
    if (lock_combo) {
        buttons_locked = !buttons_locked;
        if (buttons_locked) cm.active = false;
        return true;
    }
    if (was_sleeping) return true;
    if (buttons_locked) return true;

    if (cm.active) {
        if (key == "up")    { cm.selected_idx = std::max(1, cm.selected_idx - 1); return true; }
        if (key == "down")  { cm.selected_idx = std::min((int)cm.items.size(), cm.selected_idx + 1); return true; }
        if (key == "left")  { cycle_current_option(-1); return true; }
        if (key == "right" || key == "a" || key == "return") { cycle_current_option(1); return true; }
        if (key == "b" || key == "backspace" || key == "x") { cm.active = false; return true; }
    }

    if (queue_keypressed(key)) return true;
    if (key == "a" || key == "return") { music_player::toggle_pause(); return true; }
    if (key == "x") { cm.active = true; return true; }
    if (key == "right") { music_player::next_track(); return true; }
    if (key == "left")  { music_player::prev_track(); return true; }
    if (key == "b" || key == "backspace") { music_player::close(); return true; }
    return false;
}

} // namespace music_view
