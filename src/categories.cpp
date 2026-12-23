#include "categories.h"

namespace categories {

std::vector<Category>& list() {
    static std::vector<Category> cats = {
        {"settings", "Settings", "icons/settings.png", "",                          ""},
        {"music",    "Music",    "icons/music.png",    "/userdata/medias/music",    "music"},
    };
    return cats;
}

} // namespace categories
