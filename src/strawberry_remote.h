#pragma once
// Talks to a running Strawberry: polls its MPRIS state on a worker thread and
// queues playback commands (MPRIS for transport, Strawberry's own command line
// for loading tracks into its "XMBerry" playlist).
#include <cstdint>
#include <string>
#include <vector>

namespace strawberry_remote {

struct QueueEntry {
    std::string id;   // MPRIS track id, for jumping to it
    std::string url;
    std::string title;
    std::string artist;
};

struct State {
    bool connected = false;
    std::string status;       // "Playing" | "Paused" | "Stopped"
    std::string title;
    std::string artist;
    std::string album;
    std::string art_path;     // local file for mpris:artUrl, empty if none
    std::string url;
    std::string track_id;     // MPRIS object path of the playing playlist entry
    int64_t length_us = 0;
    int64_t position_us = 0;
    bool repeat_track = false;
    uint64_t track_serial = 0; // bumps whenever the current track changes
    // Entries after the current one in the playing playlist (MPRIS only
    // exposes about 20 of them).
    std::vector<QueueEntry> up_next;
};

void start();
void stop();

State snapshot();

// Replace the XMBerry playlist with `urls` and play urls[index].
void play_urls(std::vector<std::string> urls, int index);
// Switch to one of Strawberry's playlists by name and play it.
void play_playlist(const std::string& name);

void play_pause();
void next();
void previous();
void set_repeat_track(bool on);

// Jump to an entry from State::up_next.
void play_queue_entry(const std::string& id);
// Insert right after the playing entry / append to the end of the playing
// playlist. Starts playback if nothing is playing.
void play_next(const std::string& url);
void add_to_queue(const std::string& url);
void seek(double seconds);

} // namespace strawberry_remote
