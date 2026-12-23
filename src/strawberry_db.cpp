#include "strawberry_db.h"
#include <sqlite3.h>
#include <sys/stat.h>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <tuple>

namespace strawberry_db {

indexing::Data data;
std::vector<Playlist> playlists;
std::mutex mutex;

static std::mutex g_load_mutex;
static time_t g_loaded_mtime = 0;
static bool g_available = false;

std::string db_path() {
    if (const char* env = std::getenv("XMBERRY_STRAWBERRY_DB"); env && *env) return env;
    std::string base;
    if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x) base = x;
    else if (const char* h = std::getenv("HOME"); h && *h) base = std::string(h) + "/.local/share";
    return base + "/strawberry/strawberry/strawberry.db";
}

bool available() { return g_available; }

// Cover art is stored as a URL; only local files can be drawn.
static std::string file_url_to_path(const std::string& url) {
    static const std::string prefix = "file://";
    if (url.compare(0, prefix.size(), prefix) != 0) return "";
    std::string out;
    for (size_t i = prefix.size(); i < url.size(); ++i) {
        if (url[i] == '%' && i + 2 < url.size()) {
            out += (char)std::strtol(url.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else {
            out += url[i];
        }
    }
    return out;
}

static std::string col_text(sqlite3_stmt* st, int i) {
    const unsigned char* t = sqlite3_column_text(st, i);
    return t ? (const char*)t : "";
}

struct Row {
    std::string url, title, artist, album, album_artist, art;
    int track, disc, year;
    double length_sec;
};

// Every per-source song table shares the collection schema; the
// *_albums_songs / *_artists_songs tables are favourites caches, not libraries.
static std::vector<std::string> song_tables(sqlite3* db) {
    std::vector<std::string> out;
    sqlite3_stmt* st = nullptr;
    const char* q = "SELECT name FROM sqlite_master WHERE type='table' AND "
                    "(name='songs' OR (name LIKE '%\\_songs' ESCAPE '\\' AND name NOT LIKE '%\\_albums\\_songs' ESCAPE '\\' "
                    "AND name NOT LIKE '%\\_artists\\_songs' ESCAPE '\\' AND name <> 'duplicated_songs'))";
    if (sqlite3_prepare_v2(db, q, -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(col_text(st, 0));
    sqlite3_finalize(st);
    return out;
}

static void read_table(sqlite3* db, const std::string& table, std::vector<Row>& rows) {
    std::string q =
        "SELECT url, title, artist, album, COALESCE(NULLIF(albumartist, ''), artist), "
        "COALESCE(NULLIF(art_manual, ''), art_automatic), track, disc, year, length "
        "FROM \"" + table + "\" WHERE COALESCE(unavailable, 0) = 0";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, q.c_str(), -1, &st, nullptr) != SQLITE_OK) return;
    while (sqlite3_step(st) == SQLITE_ROW) {
        Row r;
        r.url = col_text(st, 0);
        if (r.url.empty()) continue;
        r.title = col_text(st, 1);
        r.artist = col_text(st, 2);
        r.album = col_text(st, 3);
        r.album_artist = col_text(st, 4);
        r.art = file_url_to_path(col_text(st, 5));
        r.track = sqlite3_column_int(st, 6);
        r.disc = sqlite3_column_int(st, 7);
        r.year = sqlite3_column_int(st, 8);
        r.length_sec = sqlite3_column_int64(st, 9) / 1e9; // stored in nanoseconds
        rows.push_back(std::move(r));
    }
    sqlite3_finalize(st);
}

static std::vector<Playlist> read_playlists(sqlite3* db) {
    std::vector<Playlist> out;
    sqlite3_stmt* st = nullptr;
    const char* q = "SELECT p.name, (SELECT COUNT(*) FROM playlist_items i WHERE i.playlist = p.ROWID) "
                    "FROM playlists p ORDER BY p.ui_order";
    if (sqlite3_prepare_v2(db, q, -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back({col_text(st, 0), sqlite3_column_int(st, 1)});
    sqlite3_finalize(st);
    return out;
}

static indexing::Data build(std::vector<Row>& rows) {
    indexing::Data d;
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return std::tie(a.album_artist, a.year, a.album, a.disc, a.track, a.title)
             < std::tie(b.album_artist, b.year, b.album, b.disc, b.track, b.title);
    });
    for (const Row& r : rows) {
        indexing::MusicFileInfo info;
        info.title = r.title.empty() ? r.url : r.title;
        info.artist = r.artist;
        info.album = r.album;
        info.album_artist = r.album_artist;
        info.track_number = r.track;
        info.disc_number = r.disc;
        info.length_sec = r.length_sec;
        info.art_path = r.art;
        d.music_files[r.url] = info;

        std::string album_name = r.album.empty() ? "Unknown Album" : r.album;
        std::string artist_name = r.album_artist.empty() ? "Unknown Artist" : r.album_artist;
        std::string key = album_name + "::" + artist_name;
        auto& album = d.music_albums[key];
        if (album.name.empty()) {
            album.name = album_name;
            album.artist = artist_name;
        }
        if (album.thumb_path.empty()) album.thumb_path = r.art;
        album.tracks.push_back(r.url);

        auto& artist = d.music_artists[artist_name];
        artist.name = artist_name;
        if (artist.albums.empty() || artist.albums.back() != key) artist.albums.push_back(key);
        artist.tracks.push_back(r.url);
    }
    return d;
}

bool load() {
    std::lock_guard<std::mutex> load_lock(g_load_mutex);
    std::string path = db_path();
    struct stat sb;
    if (::stat(path.c_str(), &sb) != 0) { g_available = false; return false; }
    if (g_available && sb.st_mtime == g_loaded_mtime) return true;

    sqlite3* db = nullptr;
    if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        g_available = false;
        return false;
    }
    sqlite3_busy_timeout(db, 2000);
    std::vector<Row> rows;
    for (const auto& t : song_tables(db)) read_table(db, t, rows);
    auto pls = read_playlists(db);
    sqlite3_close(db);

    indexing::Data d = build(rows);
    {
        std::lock_guard<std::mutex> l(mutex);
        data = std::move(d);
        playlists = std::move(pls);
    }
    g_loaded_mtime = sb.st_mtime;
    g_available = true;
    return true;
}

} // namespace strawberry_db
