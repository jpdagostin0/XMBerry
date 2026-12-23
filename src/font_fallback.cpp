#include "font_fallback.h"
#include <SDL3/SDL.h>
#include <fontconfig/fontconfig.h>
#include <algorithm>
#include <cctype>

namespace font_fallback {

// Every fallback is opened at every UI size, so keep the chain short.
static const size_t kMaxFaces = 32;

// Scripts matched explicitly first: a generic sorted list is trimmed by
// coverage count and can leave out whole scripts (Thai, Indic, ...). For Han
// characters the first CJK face wins, so Japanese comes first.
static const char* const kLanguages[] = {
    "el", "ru", "hy", "ka", "he", "ar", "fa", "ur", "hi", "bn", "pa", "gu", "or", "ta", "te",
    "kn", "ml", "si", "th", "lo", "km", "my", "bo", "am", "ja", "ko", "zh-cn", "zh-tw",
};

static bool is_outline_font(const std::string& path) {
    std::string ext = path.substr(path.find_last_of('.') + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return ext == "ttf" || ext == "otf" || ext == "ttc" || ext == "otc";
}

static bool add_face(std::vector<Face>& out, FcPattern* f) {
    FcChar8* file = nullptr;
    if (FcPatternGetString(f, FC_FILE, 0, &file) != FcResultMatch || !file) return false;
    std::string path = (const char*)file;
    if (!is_outline_font(path)) return false;
    // Colour emoji fonts are fixed-size bitmaps that don't scale to UI sizes.
    FcBool color = FcFalse;
    if (FcPatternGetBool(f, FC_COLOR, 0, &color) == FcResultMatch && color) return false;
    int index = 0;
    FcPatternGetInteger(f, FC_INDEX, 0, &index);
    for (auto& e : out) if (e.path == path && e.index == index) return false;
    out.push_back({path, index});
    return true;
}

static void add_language_faces(std::vector<Face>& out) {
    for (const char* lang : kLanguages) {
        std::string spec = std::string("sans-serif:weight=bold:lang=") + lang;
        FcPattern* pat = FcNameParse((const FcChar8*)spec.c_str());
        if (!pat) continue;
        FcConfigSubstitute(nullptr, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);
        FcResult result;
        FcPattern* match = FcFontMatch(nullptr, pat, &result);
        if (match) {
            // FcFontMatch always returns something; only keep real coverage.
            FcLangSet* langs = nullptr;
            if (FcPatternGetLangSet(match, FC_LANG, 0, &langs) == FcResultMatch &&
                FcLangSetHasLang(langs, (const FcChar8*)lang) != FcLangDifferentLang)
                add_face(out, match);
            FcPatternDestroy(match);
        }
        FcPatternDestroy(pat);
    }
}

static std::vector<Face> query() {
    std::vector<Face> out;
    if (!FcInit()) return out;
    add_language_faces(out);
    FcPattern* pat = FcNameParse((const FcChar8*)"sans-serif:weight=bold");
    if (!pat) return out;
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);

    FcResult result;
    // trim = true drops fonts that add no characters the earlier ones lack.
    FcFontSet* set = FcFontSort(nullptr, pat, FcTrue, nullptr, &result);
    if (set) {
        // Then whatever else adds coverage (symbols, rarer scripts).
        for (int i = 0; i < set->nfont && out.size() < kMaxFaces; ++i) add_face(out, set->fonts[i]);
        FcFontSetDestroy(set);
    }
    FcPatternDestroy(pat);
    SDL_Log("font_fallback: %zu system fallback fonts", out.size());
    return out;
}

const std::vector<Face>& system_faces() {
    static const std::vector<Face> faces = query();
    return faces;
}

} // namespace font_fallback
