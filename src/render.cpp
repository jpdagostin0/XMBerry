#include "render.h"
#include "common.h"
#include "shader_fx.h"
#include <algorithm>
#include <cmath>
#include <vector>

AppContext g_app;

namespace render {

static std::vector<std::pair<float,float>> g_xform_stack;
static float g_tx = 0, g_ty = 0;

void set_color(const Color& c) {
    SDL_SetRenderDrawColorFloat(g_app.renderer, c.r, c.g, c.b, c.a);
}
void set_color(const Color& c, float alpha_mult) {
    SDL_SetRenderDrawColorFloat(g_app.renderer, c.r, c.g, c.b, c.a * alpha_mult);
}

void clear(const Color& c) {
    SDL_SetRenderDrawColorFloat(g_app.renderer, c.r, c.g, c.b, 1.0f);
    SDL_RenderClear(g_app.renderer);
}

void rect_fill(float x, float y, float w, float h) {
    SDL_FRect r{x + g_tx, y + g_ty, w, h};
    SDL_RenderFillRect(g_app.renderer, &r);
}

void rect_line(float x, float y, float w, float h, float thickness) {
    if (thickness <= 1.0f) {
        SDL_FRect r{x + g_tx, y + g_ty, w, h};
        SDL_RenderRect(g_app.renderer, &r);
        return;
    }
    rect_fill(x, y, w, thickness);
    rect_fill(x, y + h - thickness, w, thickness);
    rect_fill(x, y, thickness, h);
    rect_fill(x + w - thickness, y, thickness, h);
}

static Color draw_color() {
    Color c;
    SDL_GetRenderDrawColorFloat(g_app.renderer, &c.r, &c.g, &c.b, &c.a);
    return c;
}

// Segments for a curve of radius r: smooth on screen without wasting vertices.
static int arc_segments(float r, float sweep) {
    int n = (int)std::ceil(std::sqrt(std::max(r, 1.0f)) * 2.0f * sweep / (float)M_PI);
    return std::clamp(n, 3, 64);
}

// Convex outline as one triangle fan: one draw call instead of a fill per scanline.
static void fill_convex(const std::vector<SDL_FPoint>& pts, float cx, float cy) {
    SDL_FColor col;
    SDL_GetRenderDrawColorFloat(g_app.renderer, &col.r, &col.g, &col.b, &col.a);
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    v.reserve(pts.size() + 1);
    v.push_back({{cx + g_tx, cy + g_ty}, col, {0, 0}});
    for (auto& p : pts) v.push_back({{p.x + g_tx, p.y + g_ty}, col, {0, 0}});
    for (int i = 1; i <= (int)pts.size(); ++i) {
        idx.push_back(0);
        idx.push_back(i);
        idx.push_back(i == (int)pts.size() ? 1 : i + 1);
    }
    SDL_RenderGeometry(g_app.renderer, nullptr, v.data(), (int)v.size(), idx.data(), (int)idx.size());
}

void rect_fill_rounded(float x, float y, float w, float h, float radius) {
    if (radius <= 0.5f || w <= 0 || h <= 0) { rect_fill(x, y, w, h); return; }
    float r = std::min({radius, w * 0.5f, h * 0.5f});
    if (shader_fx::rect_fill_rounded(x, y, w, h, r, draw_color())) return;
    std::vector<SDL_FPoint> pts;
    int n = arc_segments(r, (float)M_PI * 0.5f);
    const float corners[4][3] = {
        {x + w - r, y + r, -0.5f}, {x + w - r, y + h - r, 0.0f},
        {x + r, y + h - r, 0.5f},  {x + r, y + r, 1.0f},
    };
    for (auto& c : corners) {
        for (int i = 0; i <= n; ++i) {
            float a = (float)M_PI * (c[2] + 0.5f * i / n);
            pts.push_back({c[0] + std::cos(a) * r, c[1] + std::sin(a) * r});
        }
    }
    fill_convex(pts, x + w * 0.5f, y + h * 0.5f);
}

void rect_line_rounded(float x, float y, float w, float h, float radius, float thickness) {
    // Approximate: draw four straight lines ignoring corner curve. Good enough.
    rect_line(x + radius, y, w - 2 * radius, thickness);
    rect_line(x + radius, y + h - thickness, w - 2 * radius, thickness);
    rect_line(x, y + radius, thickness, h - 2 * radius);
    rect_line(x + w - thickness, y + radius, thickness, h - 2 * radius);
}

void circle_fill(float cx, float cy, float r) {
    if (r <= 0) return;
    if (shader_fx::circle_fill(cx, cy, r, draw_color())) return;
    int n = arc_segments(r, 2.0f * (float)M_PI);
    std::vector<SDL_FPoint> pts;
    for (int i = 0; i < n; ++i) {
        float a = 2.0f * (float)M_PI * i / n;
        pts.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r});
    }
    fill_convex(pts, cx, cy);
}

void line(float x1, float y1, float x2, float y2, float thickness) {
    (void)thickness;
    SDL_RenderLine(g_app.renderer, x1 + g_tx, y1 + g_ty, x2 + g_tx, y2 + g_ty);
}

void polyline(const std::vector<float>& xy) {
    if (xy.size() < 4) return;
    for (size_t i = 0; i + 3 < xy.size(); i += 2) {
        SDL_RenderLine(g_app.renderer,
            xy[i] + g_tx, xy[i + 1] + g_ty,
            xy[i + 2] + g_tx, xy[i + 3] + g_ty);
    }
}

void render_geometry(const std::vector<SDL_Vertex>& verts, const std::vector<int>& indices, SDL_Texture* tex) {
    if (verts.empty()) return;
    std::vector<SDL_Vertex> tv = verts;
    for (auto& v : tv) {
        v.position.x += g_tx;
        v.position.y += g_ty;
    }
    if (indices.empty()) {
        SDL_RenderGeometry(g_app.renderer, tex, tv.data(), (int)tv.size(), nullptr, 0);
    } else {
        SDL_RenderGeometry(g_app.renderer, tex, tv.data(), (int)tv.size(), indices.data(), (int)indices.size());
    }
}

void push_translate(float dx, float dy) {
    g_xform_stack.push_back({g_tx, g_ty});
    g_tx += dx;
    g_ty += dy;
}

void pop_translate() {
    if (g_xform_stack.empty()) { g_tx = 0; g_ty = 0; return; }
    auto p = g_xform_stack.back();
    g_xform_stack.pop_back();
    g_tx = p.first;
    g_ty = p.second;
}

void get_translate(float& tx, float& ty) { tx = g_tx; ty = g_ty; }

void set_clip(int x, int y, int w, int h) {
    SDL_Rect r{x, y, w, h};
    SDL_SetRenderClipRect(g_app.renderer, &r);
}
void clear_clip() {
    SDL_SetRenderClipRect(g_app.renderer, nullptr);
}

void draw_texture(SDL_Texture* tex, float dst_x, float dst_y, float dst_w, float dst_h) {
    if (!tex) return;
    SDL_FRect dst{dst_x + g_tx, dst_y + g_ty, dst_w, dst_h};
    SDL_RenderTexture(g_app.renderer, tex, nullptr, &dst);
}

void draw_texture_rotated(SDL_Texture* tex, float cx, float cy, float w, float h, float angle_rad) {
    if (!tex) return;
    SDL_FRect dst{cx - w * 0.5f + g_tx, cy - h * 0.5f + g_ty, w, h};
    SDL_FPoint center{w * 0.5f, h * 0.5f};
    SDL_RenderTextureRotated(g_app.renderer, tex, nullptr, &dst, angle_rad * 180.0 / M_PI, &center, SDL_FLIP_NONE);
}

void draw_texture_scaled(SDL_Texture* tex, float anchor_x, float anchor_y, float scale, float origin_u, float origin_v) {
    if (!tex) return;
    float w, h;
    SDL_GetTextureSize(tex, &w, &h);
    float dw = w * scale, dh = h * scale;
    SDL_FRect dst{anchor_x - dw * origin_u + g_tx, anchor_y - dh * origin_v + g_ty, dw, dh};
    SDL_RenderTexture(g_app.renderer, tex, nullptr, &dst);
}

} // namespace render
