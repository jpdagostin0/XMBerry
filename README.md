# XMBerry

An XMB (PSP/PS3 cross-bar) frontend for the [Strawberry](https://www.strawberrymusicplayer.org) music player. XMBerry browses your Strawberry collection, including streaming sources such as Subsonic/Navidrome, and plays everything through a running Strawberry. Strawberry keeps doing the playback, scrobbling and streaming; XMBerry is the interface.

XMBerry is a fork of [REG-Player](https://github.com/REG-Linux/REG-Player) (C++/SDL3), which is itself a port of [XMPlayer](https://github.com/atalaygrgn/XMPlayer) (Lua/Love2D). REG-Player's own local-file player is still built in and can be selected in Settings.

![license](https://img.shields.io/badge/license-MIT-green)

## Features

- Cross-bar menu with two categories: Settings and Music
- Music: Now Playing, Albums (with covers), Artists, Playlists, Shuffle All
- Reads Strawberry's collection database directly: the local collection plus the Subsonic, Jellyfin, Tidal, Qobuz, Spotify and Plex tables
- Plays through Strawberry: picked tracks go into a dedicated `XMBerry` playlist tab, so your own playlists are never touched
- Now-playing screen: cover, title/artist/album, progress bar with seeking, previous/play/next, repeat one, auto sleep, display sleep
- Up Next list with jump-to-track, plus "Play Next" and "Add to Queue" on any track (X or middle click)
- Wave and spectrum-bar visualizers, fed from the system audio output (PipeWire/PulseAudio monitor), since Strawberry makes the sound
- Starts Strawberry if it isn't running
- Keyboard, gamepad and mouse input
- Normal resizable window on a desktop; fullscreen on handhelds (KMSDRM), with `--fullscreen`, or with F11
- Themes (Light/Dark, 14 accent colours), particles, wallpaper
- Unicode titles: Orbitron for Latin, Exo 2 (bundled, similar squared style) for Latin Extended, Greek and Cyrillic, and system fonts found with fontconfig for everything else (CJK, Hangul, Arabic, Hebrew, Thai, Indic, symbols)

## How it talks to Strawberry

| What | How |
|---|---|
| Library, playlists, covers | Read-only SQLite access to `~/.local/share/strawberry/strawberry/strawberry.db` |
| Loading tracks | Strawberry's command line (`--create` / `--load` / `--play-playlist`), handed to the running instance |
| Transport, seeking, Up Next, queueing, current track | MPRIS over D-Bus (`org.mpris.MediaPlayer2.strawberry`) |
| Visualizer audio | `@DEFAULT_MONITOR@` via libpulse-simple, only while the now-playing screen is open |

Streamed entries (e.g. `subsonic:` URLs) have no tags in Strawberry's playlist until they play, so XMBerry fills titles, artists, lengths and covers in from the collection database.

MPRIS only lists about 20 entries either side of the current track, so the Up Next list shows at most that many.

## Controls

| Input | Action |
|---|---|
| Arrow keys / D-pad | Navigate |
| Enter / A | Select; play/pause on the now-playing screen |
| Backspace / Esc / B | Back |
| X | Queue menu on a track; options on the now-playing screen |
| Down (now playing) | Move into the Up Next list |
| Left / Right (now playing) | Previous / next track |
| F11 | Toggle fullscreen |
| Ctrl+Q | Quit |
| Mouse | Click categories, items, popup rows, transport buttons and Up Next entries; click the progress bar to seek; wheel scrolls; right click goes back; middle click is X |

## Settings

- General → Music Source: `Strawberry` (default) or `Local Files` (REG-Player's built-in player, which scans the music directory)
- Theme Settings: mode, accent colour, particles, wallpaper
- Graphics:
  - Renderer: Vulkan (SDL GPU, default) or OpenGL ES. Vulkan falls back to OpenGL ES when unavailable. Restart to apply.
  - GPU: integrated (default, power saving) or discrete. Restart to apply.
  - VSync (on / adaptive / off), frame rate cap (30 / 60 / 120 / 144 / unlimited)
  - Idle frame rate: drops to this after 10 s without input or while unfocused, unless music is playing on the now-playing screen. Nothing is drawn while the window is hidden.
  - Shader effects: glow, shadows and rounded shapes from shaders in `assets/shaders`, compiled to SPIR-V with shaderc at startup (Vulkan only)
  - Glow & Shadows: full / light / off
  - Show frame rate

The built-in player plays mp3, wav, flac, ogg, m4a, opus, tracker modules (libxmp), console chiptunes (libgme), Atari ST YM/SNDH and C64 SID.

## Build

System dependencies (Void Linux package names; other distributions have `-dev` equivalents):

```sh
xbps-install SDL3-devel SDL3_image-devel SDL3_ttf-devel mpv-devel taglib-devel \
             libxmp-devel libgme-devel opusfile-devel alsa-lib-devel zlib-devel \
             sqlite-devel sdbus-c++-devel pulseaudio-devel shaderc fontconfig-devel cmake pkg-config
```

Strawberry itself is needed at runtime (`strawberry` on `PATH`, or set `XMBERRY_STRAWBERRY_BIN`).

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
sudo cmake --install build
```

Run from the source tree:

```sh
XMBERRY_ASSETS_DIR=$PWD/assets ./build/xmberry
```

Cross-compiling for aarch64 handhelds: see `docs/CROSSCOMPILE.md` (inherited from REG-Player; the target also needs sqlite3, sdbus-c++ and libpulse).

## Environment

| Variable | Purpose |
|---|---|
| `XMBERRY_ASSETS_DIR` | Assets directory (default `<prefix>/share/xmberry/assets`) |
| `XMBERRY_STRAWBERRY_DB` | Path to Strawberry's database |
| `XMBERRY_STRAWBERRY_BIN` | Strawberry executable |

## Config / cache paths

| Purpose | Path |
|---|---|
| Settings | `~/.config/xmberry/settings.json` |
| Local media index | `~/.config/xmberry/index.json` |
| Thumbnails | `~/.cache/xmberry/thumbnails/` |

## Layout

```
src/strawberry_db.*      Strawberry collection database reader
src/strawberry_remote.*  MPRIS state polling and playback commands (worker thread)
src/strawberry_cli.*     Runs Strawberry's command line
src/audio_monitor.*      System-output capture for the visualizers
src/xmb*.cpp             Cross-bar navigation, drawing, mouse input
src/music_*.cpp          Now-playing screen and the built-in player
third_party/             Bundled single-header libraries, StSound, cSID-light, kissfft
assets/                  Fonts, icons, wallpaper, sfx
packaging/               .desktop file, man page, launch script
```

## License

MIT, see [`LICENSE`](LICENSE). Copyright REG-Player contributors; XMPlayer (the Lua original) by Atalay Görgün, MIT. Third-party attributions are in [`NOTICES.md`](NOTICES.md).
