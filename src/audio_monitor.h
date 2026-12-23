#pragma once
// Records what the system is playing (the default sink's monitor source) so the
// visualizers have samples while Strawberry, not XMBerry, produces the audio.
#include <vector>

namespace audio_monitor {

constexpr int kSampleRate = 44100;

void start();
void stop();

// Copies the most recent mono samples, oldest first. Returns false when
// nothing has been captured (no PulseAudio/PipeWire server, or not started).
bool latest(std::vector<float>& out);

} // namespace audio_monitor
