#include "strawberry_cli.h"
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <thread>

extern char** environ;

namespace strawberry_cli {

static std::mutex g_mutex;
static std::vector<pid_t> g_children;

static const char* binary() {
    const char* env = std::getenv("XMBERRY_STRAWBERRY_BIN");
    return (env && *env) ? env : "strawberry";
}

void reap() {
    std::lock_guard<std::mutex> l(g_mutex);
    for (auto it = g_children.begin(); it != g_children.end();) {
        int status;
        if (waitpid(*it, &status, WNOHANG) != 0) it = g_children.erase(it);
        else ++it;
    }
}

bool run(const std::vector<std::string>& args, int timeout_ms) {
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(binary()));
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    // Own process group so the player outlives XMBerry if it was started here.
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);

    pid_t pid;
    int rc = posix_spawnp(&pid, argv[0], &fa, &attr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);
    if (rc != 0) return false;

    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        int status;
        if (waitpid(pid, &status, WNOHANG) == pid) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::lock_guard<std::mutex> l(g_mutex);
    g_children.push_back(pid);
    return true;
}

} // namespace strawberry_cli
