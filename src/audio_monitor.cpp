#include "audio_monitor.h"
#include <pulse/error.h>
#include <pulse/simple.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace audio_monitor {

static constexpr int kKeep = 4096;   // samples kept for the visualizers
static constexpr int kChunk = 512;   // ~12 ms per read

static std::thread g_thread;
static std::atomic<bool> g_running{false};
static std::mutex g_mutex;
static std::vector<float> g_ring(kKeep, 0.0f);
static int g_write = 0;
static bool g_have = false;

static void worker() {
    pa_sample_spec spec{PA_SAMPLE_FLOAT32NE, kSampleRate, 1};
    // Small fragments keep the visualizer close to what is heard.
    pa_buffer_attr attr{};
    attr.maxlength = (uint32_t)-1;
    attr.fragsize = kChunk * sizeof(float);
    std::vector<float> buf(kChunk);
    while (g_running) {
        int err = 0;
        pa_simple* pa = pa_simple_new(nullptr, "XMBerry", PA_STREAM_RECORD, "@DEFAULT_MONITOR@",
                                      "visualizer", &spec, nullptr, &attr, &err);
        if (!pa) {
            // No server yet; retry rather than spin.
            for (int i = 0; i < 20 && g_running; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        while (g_running) {
            if (pa_simple_read(pa, buf.data(), buf.size() * sizeof(float), &err) < 0) break;
            std::lock_guard<std::mutex> l(g_mutex);
            for (float s : buf) {
                g_ring[g_write] = s;
                g_write = (g_write + 1) % kKeep;
            }
            g_have = true;
        }
        pa_simple_free(pa);
    }
}

void start() {
    if (g_running) return;
    g_running = true;
    g_thread = std::thread(worker);
}

void stop() {
    if (!g_running) return;
    g_running = false;
    // pa_simple_read returns after at most one fragment.
    if (g_thread.joinable()) g_thread.join();
    std::lock_guard<std::mutex> l(g_mutex);
    g_have = false;
    std::fill(g_ring.begin(), g_ring.end(), 0.0f);
}

bool latest(std::vector<float>& out) {
    std::lock_guard<std::mutex> l(g_mutex);
    if (!g_have) return false;
    out.resize(kKeep);
    for (int i = 0; i < kKeep; ++i) out[i] = g_ring[(g_write + i) % kKeep];
    return true;
}

} // namespace audio_monitor
