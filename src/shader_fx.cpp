#include "shader_fx.h"
#include "assets.h"
#include "render.h"
#include "graphics.h"
#include <shaderc/shaderc.hpp>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace shader_fx {

static SDL_GPURenderState* g_round = nullptr;
static SDL_GPURenderState* g_glow = nullptr;
static SDL_GPURenderState* g_shadow = nullptr;
static std::vector<SDL_GPUShader*> g_shaders;
static SDL_Texture* g_white = nullptr;
static const float kGlowRadius = 9.0f;
static const float kShadowRadius = 3.0f;

static std::string read_text(const std::string& path) {
    std::ifstream f(path);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static SDL_GPURenderState* make_state(SDL_GPUDevice* dev, const std::string& file,
                                      const std::vector<std::pair<std::string, std::string>>& defines) {
    std::string path = assets::assets_dir() + "/shaders/" + file;
    std::string src = read_text(path);
    if (src.empty()) { SDL_Log("shader_fx: missing %s", path.c_str()); return nullptr; }

    shaderc::Compiler compiler;
    shaderc::CompileOptions opts;
    opts.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_0);
    opts.SetOptimizationLevel(shaderc_optimization_level_performance);
    for (auto& d : defines) opts.AddMacroDefinition(d.first, d.second);
    auto result = compiler.CompileGlslToSpv(src, shaderc_fragment_shader, path.c_str(), opts);
    if (result.GetCompilationStatus() != shaderc_compilation_status_success) {
        SDL_Log("shader_fx: %s: %s", file.c_str(), result.GetErrorMessage().c_str());
        return nullptr;
    }
    std::vector<uint32_t> spv(result.cbegin(), result.cend());

    SDL_GPUShaderCreateInfo info{};
    info.code = reinterpret_cast<const Uint8*>(spv.data());
    info.code_size = spv.size() * sizeof(uint32_t);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_samplers = 1;
    SDL_GPUShader* shader = SDL_CreateGPUShader(dev, &info);
    if (!shader) { SDL_Log("shader_fx: %s: %s", file.c_str(), SDL_GetError()); return nullptr; }
    g_shaders.push_back(shader);

    SDL_GPURenderStateCreateInfo rs{};
    rs.fragment_shader = shader;
    SDL_GPURenderState* state = SDL_CreateGPURenderState(g_app.renderer, &rs);
    if (!state) SDL_Log("shader_fx: render state: %s", SDL_GetError());
    return state;
}

void init() {
    shutdown();
    SDL_GPUDevice* dev = SDL_GetGPURendererDevice(g_app.renderer);
    if (!dev) return; // not the GPU renderer
    if (!(SDL_GetGPUShaderFormats(dev) & SDL_GPU_SHADERFORMAT_SPIRV)) return;

    Uint64 t0 = SDL_GetTicksNS();
    g_round = make_state(dev, "round.frag", {});
    g_glow = make_state(dev, "blur.frag", {{"RADIUS", std::to_string(kGlowRadius)}});
    g_shadow = make_state(dev, "blur.frag", {{"RADIUS", std::to_string(kShadowRadius)}});

    g_white = SDL_CreateTexture(g_app.renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, 1, 1);
    if (g_white) {
        Uint32 px = 0xFFFFFFFF;
        SDL_UpdateTexture(g_white, nullptr, &px, 4);
        SDL_SetTextureBlendMode(g_white, SDL_BLENDMODE_BLEND);
    }
    SDL_Log("shader_fx: shaders compiled in %.1f ms (%s)", (SDL_GetTicksNS() - t0) / 1e6,
            available() ? "ok" : "failed, using fallback drawing");
}

void shutdown() {
    for (auto* s : {g_round, g_glow, g_shadow}) if (s) SDL_DestroyGPURenderState(s);
    g_round = g_glow = g_shadow = nullptr;
    if (SDL_GPUDevice* dev = g_app.renderer ? SDL_GetGPURendererDevice(g_app.renderer) : nullptr)
        for (auto* sh : g_shaders) SDL_ReleaseGPUShader(dev, sh);
    g_shaders.clear();
    if (g_white) { SDL_DestroyTexture(g_white); g_white = nullptr; }
}

bool available() {
    return g_round && g_glow && g_shadow && g_white && graphics::config.shader_effects;
}

static SDL_FColor fc(const Color& c) { return {c.r, c.g, c.b, c.a}; }

// Quad (x0,y0)-(x1,y1) with uv corners u0,v0 -> u1,v1, appended to verts/idx.
static void quad(std::vector<SDL_Vertex>& v, std::vector<int>& idx, float x0, float y0, float x1, float y1,
                 float u0, float v0, float u1, float v1, SDL_FColor col) {
    float tx, ty;
    render::get_translate(tx, ty);
    int b = (int)v.size();
    v.push_back({{x0 + tx, y0 + ty}, col, {u0, v0}});
    v.push_back({{x1 + tx, y0 + ty}, col, {u1, v0}});
    v.push_back({{x1 + tx, y1 + ty}, col, {u1, v1}});
    v.push_back({{x0 + tx, y1 + ty}, col, {u0, v1}});
    idx.insert(idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
}

static void draw(SDL_GPURenderState* state, SDL_Texture* tex, const std::vector<SDL_Vertex>& v, const std::vector<int>& idx) {
    SDL_SetGPURenderState(g_app.renderer, state);
    SDL_RenderGeometry(g_app.renderer, tex, v.data(), (int)v.size(), idx.data(), (int)idx.size());
    SDL_SetGPURenderState(g_app.renderer, nullptr);
}

bool rect_fill_rounded(float x, float y, float w, float h, float radius, const Color& c) {
    if (!available() || w <= 0 || h <= 0) return false;
    float r = std::min({radius, w * 0.5f, h * 0.5f});
    SDL_FColor col = fc(c);
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    // Everything is drawn with the disc shader: uv (0,0) inside, so the
    // straight parts come out solid and only the corners get the falloff.
    quad(v, idx, x + r, y, x + w - r, y + h, 0, 0, 0, 0, col);
    quad(v, idx, x, y + r, x + r, y + h - r, 0, 0, 0, 0, col);
    quad(v, idx, x + w - r, y + r, x + w, y + h - r, 0, 0, 0, 0, col);
    quad(v, idx, x, y, x + r, y + r, -1, -1, 0, 0, col);
    quad(v, idx, x + w - r, y, x + w, y + r, 0, -1, 1, 0, col);
    quad(v, idx, x, y + h - r, x + r, y + h, -1, 0, 0, 1, col);
    quad(v, idx, x + w - r, y + h - r, x + w, y + h, 0, 0, 1, 1, col);
    draw(g_round, g_white, v, idx);
    return true;
}

bool circle_fill(float cx, float cy, float r, const Color& c) {
    if (!available() || r <= 0) return false;
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    quad(v, idx, cx - r, cy - r, cx + r, cy + r, -1, -1, 1, 1, fc(c));
    draw(g_round, g_white, v, idx);
    return true;
}

static bool halo(SDL_GPURenderState* state, float radius, SDL_Texture* tex,
                 float x, float y, float w, float h, const Color& c) {
    if (!available() || !tex || w <= 0 || h <= 0) return false;
    // Pad the quad by the blur radius; uv stays normalised to the image.
    float pad = radius;
    float pu = pad / w, pv = pad / h;
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    quad(v, idx, x - pad, y - pad, x + w + pad, y + h + pad, -pu, -pv, 1 + pu, 1 + pv, fc(c));
    // The shader reads alpha only; colour mod would tint nothing, alpha mod
    // would double-apply, so neutralise both for this draw.
    float r, g, b, a;
    SDL_GetTextureColorModFloat(tex, &r, &g, &b);
    SDL_GetTextureAlphaModFloat(tex, &a);
    SDL_SetTextureColorModFloat(tex, 1, 1, 1);
    SDL_SetTextureAlphaModFloat(tex, 1);
    draw(state, tex, v, idx);
    SDL_SetTextureColorModFloat(tex, r, g, b);
    SDL_SetTextureAlphaModFloat(tex, a);
    return true;
}

bool glow(SDL_Texture* tex, float x, float y, float w, float h, const Color& c) {
    return halo(g_glow, kGlowRadius, tex, x, y, w, h, c);
}

bool shadow(SDL_Texture* tex, float x, float y, float w, float h, const Color& c) {
    return halo(g_shadow, kShadowRadius, tex, x, y, w, h, c);
}

} // namespace shader_fx
