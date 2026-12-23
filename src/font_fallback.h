#pragma once
// System fonts to fall back on for characters the bundled fonts don't have
// (CJK, Arabic, Hebrew, Thai, Indic, symbols, ...), found with fontconfig.
#include <string>
#include <vector>

namespace font_fallback {

struct Face {
    std::string path;
    int index = 0; // face inside a collection (.ttc)
};

// Bold sans-serif faces in fontconfig's preference order, trimmed to those
// that add coverage. Cached after the first call.
const std::vector<Face>& system_faces();

} // namespace font_fallback
