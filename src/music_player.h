#pragma once
#include "ui.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace music_player {

struct Track { std::string name; std::string path; };

struct Tags {
    std::string title;
    std::string artist;
    std::string album;
};

struct State {
    bool active = false;
    bool playing = false;
    bool paused = false;
    Track current_track;
    int current_index = 0;
    std::vector<Track> playlist;
    double elapsed = 0;
    double duration = 0;
    void* cover_art = nullptr; // SDL_Texture*
    bool repeat_one = false;
    int auto_sleep_minutes = 0;
    double auto_sleep_remaining = -1;
    std::string visualizer_mode = "wave"; // off|wave|bars
    float fade_alpha = 0;
    std::unordered_map<std::string, ui::Marquee> marquees;
    Tags tags;
    Tags next_tags;
    bool remote = false; // showing Strawberry's playback instead of our own
    uint64_t remote_serial = 0;
    std::string remote_art;
};

extern State s;

void init();
void play(const std::string& filepath, const std::vector<Track>* custom_playlist = nullptr);
// Show the now-playing screen for Strawberry; controls go to Strawberry.
// `url` is the track just sent to Strawberry, shown right away from the
// collection; empty to show whatever Strawberry is playing.
void open_strawberry(const std::string& url = "");

struct UpNext {
    std::string title;
    std::string artist;
    std::string remote_id; // Strawberry entry, or empty for our own playlist
    int local_index = -1;
};
// Tracks after the current one, at most `max`.
std::vector<UpNext> up_next(size_t max);
void play_up_next(const UpNext& entry);
void stop();
void toggle_pause();
void seek(double seconds);
void next_track();
void prev_track();
void close();
void set_repeat_one(bool e);
void set_auto_sleep_minutes(int m);
void set_visualizer_mode(const std::string& m);
void update(float dt);

const float* pcm();
int pcm_count();
int pcm_pos();
int pcm_sample_rate();

} // namespace music_player
