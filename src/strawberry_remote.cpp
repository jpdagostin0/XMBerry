#include "strawberry_remote.h"
#include "strawberry_cli.h"
#include <sdbus-c++/sdbus-c++.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace strawberry_remote {

using namespace std::chrono_literals;

static const char* kService   = "org.mpris.MediaPlayer2.strawberry";
static const char* kPath      = "/org/mpris/MediaPlayer2";
static const char* kPlayer    = "org.mpris.MediaPlayer2.Player";
static const char* kTrackList = "org.mpris.MediaPlayer2.TrackList";
static const char* kPlaylists = "org.mpris.MediaPlayer2.Playlists";
static const char* kProps     = "org.freedesktop.DBus.Properties";
static const char* kQueueName = "XMBerry";

static std::thread g_thread;
static std::atomic<bool> g_running{false};
static std::mutex g_mutex;
static std::condition_variable g_cv;
static std::deque<std::function<void()>> g_commands;
static State g_state;

static std::unique_ptr<sdbus::IConnection> g_conn;
static std::unique_ptr<sdbus::IProxy> g_player;
static std::unique_ptr<sdbus::IProxy> g_bus;

static bool ensure_connection() {
    if (g_conn) return true;
    try {
        g_conn = sdbus::createSessionBusConnection();
        g_player = sdbus::createProxy(*g_conn, sdbus::ServiceName{kService}, sdbus::ObjectPath{kPath});
        g_bus = sdbus::createProxy(*g_conn, sdbus::ServiceName{"org.freedesktop.DBus"},
                                   sdbus::ObjectPath{"/org/freedesktop/DBus"});
        return true;
    } catch (const sdbus::Error&) {
        g_player.reset();
        g_bus.reset();
        g_conn.reset();
        return false;
    }
}

static bool strawberry_running() {
    if (!ensure_connection()) return false;
    try {
        bool owned = false;
        g_bus->callMethod("NameHasOwner").onInterface("org.freedesktop.DBus")
            .withTimeout(1s).withArguments(std::string(kService)).storeResultsTo(owned);
        return owned;
    } catch (const sdbus::Error&) {
        return false;
    }
}

static void call_player(const char* method) {
    if (!strawberry_running()) return;
    try {
        g_player->callMethod(method).onInterface(kPlayer).withTimeout(1s);
    } catch (const sdbus::Error&) {}
}

template <typename T>
static T value_or(const std::map<std::string, sdbus::Variant>& m, const char* key, T fallback) {
    auto it = m.find(key);
    if (it == m.end() || !it->second.containsValueOfType<T>()) return fallback;
    return it->second.get<T>();
}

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

static std::vector<QueueEntry> visible_entries();

static void poll() {
    State next;
    std::string trackid;
    if (strawberry_running()) {
        try {
            std::map<std::string, sdbus::Variant> props;
            g_player->callMethod("GetAll").onInterface(kProps).withTimeout(1s)
                .withArguments(std::string(kPlayer)).storeResultsTo(props);
            next.connected = true;
            next.status = value_or<std::string>(props, "PlaybackStatus", "Stopped");
            next.repeat_track = value_or<std::string>(props, "LoopStatus", "None") == "Track";
            next.position_us = value_or<int64_t>(props, "Position", 0);
            auto meta = value_or<std::map<std::string, sdbus::Variant>>(props, "Metadata", {});
            next.title = value_or<std::string>(meta, "xesam:title", "");
            next.album = value_or<std::string>(meta, "xesam:album", "");
            next.url = value_or<std::string>(meta, "xesam:url", "");
            next.length_us = value_or<int64_t>(meta, "mpris:length", 0);
            next.art_path = file_url_to_path(value_or<std::string>(meta, "mpris:artUrl", ""));
            auto artists = value_or<std::vector<std::string>>(meta, "xesam:artist", {});
            for (size_t i = 0; i < artists.size(); ++i) next.artist += (i ? ", " : "") + artists[i];
            // The track id is per playlist entry, so replaying a song still counts as a change.
            trackid = value_or<sdbus::ObjectPath>(meta, "mpris:trackid", sdbus::ObjectPath{});
        } catch (const sdbus::Error&) {
            next = State{};
        }
    }
    next.track_id = trackid;
    if (next.connected && !trackid.empty()) {
        static auto last_queue_poll = std::chrono::steady_clock::time_point{};
        static std::vector<QueueEntry> cached;
        auto now = std::chrono::steady_clock::now();
        if (trackid != g_state.track_id || now - last_queue_poll >= 1s) {
            cached.clear();
            auto all = visible_entries();
            auto cur = std::find_if(all.begin(), all.end(), [&](const QueueEntry& e) { return e.id == trackid; });
            if (cur != all.end()) cached.assign(cur + 1, all.end());
            last_queue_poll = now;
        }
        next.up_next = cached;
    }
    static std::string last_trackid;
    std::lock_guard<std::mutex> l(g_mutex);
    next.track_serial = g_state.track_serial + (trackid != last_trackid ? 1 : 0);
    last_trackid = trackid;
    g_state = next;
}

static bool mpris_has_playlist(const std::string& name) {
    try {
        std::vector<sdbus::Struct<sdbus::ObjectPath, std::string, std::string>> lists;
        g_player->callMethod("GetPlaylists").onInterface(kPlaylists).withTimeout(1s)
            .withArguments(uint32_t{0}, uint32_t{10000}, std::string("UserDefined"), false)
            .storeResultsTo(lists);
        for (auto& p : lists) if (std::get<1>(p) == name) return true;
    } catch (const sdbus::Error&) {}
    return false;
}

// Strawberry registers on D-Bus before it has restored its playlists, and
// options it receives until then are dropped, so wait for the restore.
static bool playlists_loaded() {
    if (!strawberry_running()) return false;
    try {
        auto count = g_player->getProperty("PlaylistCount").onInterface(kPlaylists).get<uint32_t>();
        return count > 0;
    } catch (const sdbus::Error&) {
        return false;
    }
}

static bool wait_until(const std::function<bool()>& pred, std::chrono::milliseconds timeout) {
    auto deadline = std::chrono::steady_clock::now() + timeout;
    while (g_running && std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(150ms);
    }
    return false;
}

// MPRIS lists only about 20 entries either side of the current one. Returns
// the listed entries in playlist order as (track id, url).
static std::vector<QueueEntry> visible_entries() {
    std::vector<QueueEntry> out;
    try {
        auto tracks = g_player->getProperty("Tracks").onInterface(kTrackList).get<std::vector<sdbus::ObjectPath>>();
        if (tracks.empty()) return out;
        std::vector<std::map<std::string, sdbus::Variant>> meta;
        g_player->callMethod("GetTracksMetadata").onInterface(kTrackList).withTimeout(1s)
            .withArguments(tracks).storeResultsTo(meta);
        for (size_t i = 0; i < tracks.size() && i < meta.size(); ++i) {
            QueueEntry e;
            e.id = tracks[i];
            e.url = value_or<std::string>(meta[i], "xesam:url", "");
            e.title = value_or<std::string>(meta[i], "xesam:title", "");
            auto artists = value_or<std::vector<std::string>>(meta[i], "xesam:artist", {});
            for (size_t k = 0; k < artists.size(); ++k) e.artist += (k ? ", " : "") + artists[k];
            out.push_back(std::move(e));
        }
    } catch (const sdbus::Error&) {}
    return out;
}

static std::vector<std::pair<sdbus::ObjectPath, std::string>> visible_tracks() {
    std::vector<std::pair<sdbus::ObjectPath, std::string>> out;
    for (auto& e : visible_entries()) out.emplace_back(sdbus::ObjectPath{e.id}, e.url);
    return out;
}

// True once Strawberry finished inserting what we loaded.
static bool active_playlist_contains(const std::string& url) {
    for (auto& t : visible_tracks()) if (t.second == url) return true;
    return false;
}

static void go_to(const sdbus::ObjectPath& id) {
    try {
        g_player->callMethod("GoTo").onInterface(kTrackList).withTimeout(1s).withArguments(id);
    } catch (const sdbus::Error&) {}
}

// Plays the entry for urls[index]. GoTo needs the entry's id and only nearby
// entries are listed, so step through the playlist until it comes into view.
static void play_entry(const std::vector<std::string>& urls, int index) {
    const std::string& want = urls[index];
    for (int hop = 0; hop < 64 && g_running; ++hop) {
        auto vis = visible_tracks();
        if (vis.empty()) return;
        for (auto& t : vis) if (t.second == want) { go_to(t.first); return; }
        sdbus::ObjectPath last = vis.back().first;
        go_to(last);
        wait_until([&] { auto v = visible_tracks(); return !v.empty() && v.back().first != last; }, 3s);
    }
}

static bool launch_strawberry() {
    if (playlists_loaded()) return true;
    if (!strawberry_running()) strawberry_cli::run({}, 500);
    return wait_until(playlists_loaded, 30s);
}

static void do_play_urls(const std::vector<std::string>& urls, int index) {
    if (urls.empty() || !launch_strawberry()) return;

    std::vector<std::string> args;
    if (mpris_has_playlist(kQueueName)) {
        // --play-playlist makes the queue both the shown and the active
        // playlist, so --load can never land in one of the user's playlists.
        strawberry_cli::run({"--play-playlist", kQueueName});
        args = {"--load"};
        args.insert(args.end(), urls.begin(), urls.end());
        strawberry_cli::run(args);
    } else {
        args = {"--create", kQueueName};
        args.insert(args.end(), urls.begin(), urls.end());
        strawberry_cli::run(args);
        wait_until([] { return mpris_has_playlist(kQueueName); }, 10s);
        strawberry_cli::run({"--play-playlist", kQueueName});
    }
    wait_until([&] { return active_playlist_contains(urls[0]); }, 10s);
    play_entry(urls, index);
}

static void worker() {
    auto last_poll = std::chrono::steady_clock::time_point{};
    while (g_running) {
        std::function<void()> cmd;
        {
            std::unique_lock<std::mutex> l(g_mutex);
            g_cv.wait_for(l, 100ms, [] { return !g_commands.empty() || !g_running; });
            if (!g_running) break;
            if (!g_commands.empty()) { cmd = std::move(g_commands.front()); g_commands.pop_front(); }
        }
        if (cmd) { cmd(); last_poll = {}; }
        strawberry_cli::reap();
        auto now = std::chrono::steady_clock::now();
        if (now - last_poll >= 300ms) { poll(); last_poll = now; }
    }
    g_player.reset();
    g_bus.reset();
    g_conn.reset();
}

static void enqueue(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> l(g_mutex);
        g_commands.push_back(std::move(fn));
    }
    g_cv.notify_one();
}

void start() {
    if (g_running) return;
    g_running = true;
    g_thread = std::thread(worker);
}

void stop() {
    if (!g_running) return;
    g_running = false;
    g_cv.notify_one();
    if (g_thread.joinable()) g_thread.join();
}

State snapshot() {
    std::lock_guard<std::mutex> l(g_mutex);
    return g_state;
}

void play_urls(std::vector<std::string> urls, int index) {
    enqueue([urls = std::move(urls), index] { do_play_urls(urls, std::clamp(index, 0, (int)urls.size() - 1)); });
}

void play_playlist(const std::string& name) {
    enqueue([name] {
        if (launch_strawberry()) strawberry_cli::run({"--play-playlist", name});
    });
}

void play_pause() { enqueue([] { call_player("PlayPause"); }); }
void next()       { enqueue([] { call_player("Next"); }); }
void previous()   { enqueue([] { call_player("Previous"); }); }

void seek(double seconds) {
    enqueue([seconds] {
        std::string id = snapshot().track_id;
        if (id.empty() || !strawberry_running()) return;
        try {
            g_player->callMethod("SetPosition").onInterface(kPlayer).withTimeout(1s)
                .withArguments(sdbus::ObjectPath{id}, (int64_t)(seconds * 1e6));
        } catch (const sdbus::Error&) {}
    });
}

void play_queue_entry(const std::string& id) {
    enqueue([id] { if (strawberry_running()) go_to(sdbus::ObjectPath{id}); });
}

// Strawberry's AddTrack inserts after `after`; an id that names no entry
// appends to the end of the playlist.
static void add_track(const std::string& url, const std::string& after) {
    try {
        g_player->callMethod("AddTrack").onInterface(kTrackList).withTimeout(1s)
            .withArguments(url, sdbus::ObjectPath{after}, false);
    } catch (const sdbus::Error&) {}
}

static bool something_playing() {
    auto st = snapshot();
    return st.connected && st.status != "Stopped" && !st.track_id.empty();
}

void play_next(const std::string& url) {
    enqueue([url] {
        if (!something_playing()) { do_play_urls({url}, 0); return; }
        add_track(url, snapshot().track_id);
    });
}

void add_to_queue(const std::string& url) {
    enqueue([url] {
        if (!something_playing()) { do_play_urls({url}, 0); return; }
        add_track(url, "/org/strawberrymusicplayer/strawberry/Track/end");
    });
}

void set_repeat_track(bool on) {
    enqueue([on] {
        if (!strawberry_running()) return;
        try {
            g_player->setProperty("LoopStatus").onInterface(kPlayer).toValue(std::string(on ? "Track" : "None"));
        } catch (const sdbus::Error&) {}
    });
}

} // namespace strawberry_remote
