#pragma once
// Read-only view of Strawberry's collection database (local collection plus
// streaming-service tables such as Subsonic/Jellyfin). Tracks are keyed by the
// URL Strawberry itself uses, so they can be handed back to Strawberry to play.
#include "indexing.h"
#include <mutex>
#include <string>
#include <vector>

namespace strawberry_db {

struct Playlist {
    std::string name;
    int track_count = 0;
};

// Same shape as the local media index so the XMB views can browse either.
extern indexing::Data data;
extern std::vector<Playlist> playlists;
extern std::mutex mutex;

std::string db_path();

// Loads (or reloads when the file changed) the collection. Returns false when
// the database is missing or unreadable.
bool load();
bool available();

} // namespace strawberry_db
