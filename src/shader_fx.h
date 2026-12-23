#pragma once
// GPU effects for the SDL GPU renderer: anti-aliased rounded shapes and
// blurred glow/shadow halos. The GLSL in assets/shaders is compiled to SPIR-V
// with shaderc at startup. Every function returns false when the effects are
// unavailable (other renderer, compile failure) so callers can fall back.
#include "common.h"
#include <SDL3/SDL.h>

namespace shader_fx {

void init();     // after the renderer exists
void shutdown();
bool available();

// Positions are in the current render::push_translate space.
bool rect_fill_rounded(float x, float y, float w, float h, float radius, const Color& c);
bool circle_fill(float cx, float cy, float r, const Color& c);

// Halo around a texture drawn at (x, y, w, h). Glow uses the wide kernel,
// shadow the narrow one.
bool glow(SDL_Texture* tex, float x, float y, float w, float h, const Color& c);
bool shadow(SDL_Texture* tex, float x, float y, float w, float h, const Color& c);

} // namespace shader_fx
