// Mouse input for the cross-bar: click to pick categories, items and popup
// rows; wheel to scroll; right click goes back, middle click is X (options).
#include "xmb.h"
#include "assets.h"
#include "browser.h"
#include "categories.h"
#include "common.h"
#include "settings.h"
#include "settings_view.h"
#include "theme.h"
#include <algorithm>
#include <cmath>

namespace xmb {

Layout layout() {
    Layout L;
    float sw = (float)g_app.screen_w, sh = (float)g_app.screen_h;
    L.cat_base_x = sw * 0.25f;
    L.cat_y = sh * 0.25f;
    L.cat_step = (float)(theme::icon_size + theme::icon_spacing);
    L.list_x = L.cat_base_x + 32;
    L.list_base_y = L.cat_y + theme::icon_size + 75;
    L.fade_top = L.cat_y + theme::icon_size / 2.0f + 50;
    L.item_h = 75;
    return L;
}

static bool inside(float x, float y, float rx, float ry, float rw, float rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

// Row index (0-based) for y in a list whose first row's top is `top`.
static int row_at(float y, float top, float row_h, int count) {
    if (y < top) return -1;
    int i = (int)std::floor((y - top) / row_h);
    return (i >= 0 && i < count) ? i : -1;
}

static bool click_settings_popup(float x, float y) {
    if (current_item_idx < 1 || current_item_idx > (int)browser::files.size()) return false;
    int sidx = browser::files[current_item_idx - 1].setting_idx;
    if (sidx < 0 || sidx >= (int)settings::options.size()) return false;
    const auto& opt = settings::options[sidx];
    float sw = (float)g_app.screen_w, sh = (float)g_app.screen_h;
    float panel_w = sw * 0.35f;
    if (x < sw - panel_w) { keypressed("b"); return true; }
    float content_y = sh * 0.3f;
    if (y < content_y || y > content_y + sh * 0.6f) return true;
    int i = row_at(y, content_y + settings_view::scroll_y - 5, 50, (int)opt.choices.size());
    if (i >= 0) {
        settings_view::selected_option_idx = i + 1;
        keypressed("a");
    }
    return true;
}

static bool click_folder_picker(float x, float y) {
    float sw = (float)g_app.screen_w, sh = (float)g_app.screen_h;
    float panel_w = sw * 0.70f;
    float panel_h = std::min(sh * 0.8f, 420.0f);
    float px = std::floor(sw * 0.5f) - std::floor(panel_w * 0.5f);
    float py = std::floor(sh * 0.5f) - std::floor(panel_h * 0.5f);
    if (!inside(x, y, px, py, panel_w, panel_h)) { settings_view::close_folder_picker(); return true; }
    float list_y = py + 92, list_h = panel_h - 140;
    if (y < list_y || y > list_y + list_h) return true;
    int i = row_at(y, list_y + settings_view::picker_scroll_y - 6, 36, (int)settings_view::picker_items.size());
    if (i >= 0) {
        settings_view::picker_selected_idx = i + 1;
        settings_view::keypressed("a");
    }
    return true;
}

static bool click_context_menu(float x, float y) {
    float sw = (float)g_app.screen_w, sh = (float)g_app.screen_h;
    float panel_w = 300;
    float panel_h = 140 + (float)context_menu.items.size() * 50;
    float panel_x = sw - panel_w - 40, panel_y = sh * 0.22f;
    if (!inside(x, y, panel_x, panel_y, panel_w, panel_h)) { keypressed("b"); return true; }
    int i = row_at(y, panel_y + 76, 50, (int)context_menu.items.size());
    if (i >= 0) {
        context_menu.selected_idx = i + 1;
        keypressed("a");
    }
    return true;
}

static void jump_to_category(int idx) {
    if (idx == current_category_idx) return;
    if (categories::list()[current_category_idx - 1].id == "settings") settings::go_back();
    std::string dir = idx < current_category_idx ? "left" : "right";
    current_category_idx = idx;
    refresh_browser(dir);
    if (settings::keytone_enabled) assets::play_sfx("nav");
}

static bool click_categories(float x, float y) {
    const Layout L = layout();
    float half = theme::icon_size * 0.6f;
    if (y < L.cat_y - half || y > L.cat_y + half + 40) return false;
    auto& cats = categories::list();
    for (int i = 0; i < (int)cats.size(); ++i) {
        float cx = L.cat_base_x + category_scroll_x + i * L.cat_step;
        if (std::fabs(x - cx) <= L.cat_step * 0.5f) { jump_to_category(i + 1); return true; }
    }
    return false;
}

static bool click_items(float x, float y) {
    const Layout L = layout();
    if (y < L.fade_top - 20 || x < L.list_x - 70) return false;
    // Rows are drawn from their top; the icon sits a bit above the text line.
    int i = row_at(y, L.list_base_y + item_scroll_y - 22, (float)L.item_h, (int)browser::files.size());
    if (i < 0) return false;
    if (current_item_idx != i + 1) {
        current_item_idx = i + 1;
        item_marquee.offset = 0; item_marquee.timer = 0; item_marquee.phase = "pause_start";
    }
    keypressed("a");
    return true;
}

void mouse_click(float x, float y, int button) {
    if (button == SDL_BUTTON_RIGHT) { keypressed("b"); return; }
    if (button == SDL_BUTTON_MIDDLE) { keypressed("x"); return; }
    if (button != SDL_BUTTON_LEFT) return;

    if (help_overlay_active) { keypressed("b"); return; }
    if (settings_view::picker_active) { click_folder_picker(x, y); return; }
    if (settings_view::active) { click_settings_popup(x, y); return; }
    if (context_menu.active) { click_context_menu(x, y); return; }
    if (click_categories(x, y)) return;
    click_items(x, y);
}

void mouse_wheel(float dx, float dy) {
    // Touchpads send fractions; step once per whole notch.
    static float acc_x = 0, acc_y = 0;
    acc_x += dx; acc_y += dy;
    while (acc_y >= 1)  { keypressed("up");    acc_y -= 1; }
    while (acc_y <= -1) { keypressed("down");  acc_y += 1; }
    if (settings_view::active || context_menu.active || help_overlay_active) { acc_x = 0; return; }
    while (acc_x >= 1)  { if (!in_submenu()) keypressed("right"); acc_x -= 1; }
    while (acc_x <= -1) { if (!in_submenu()) keypressed("left");  acc_x += 1; }
}

} // namespace xmb
