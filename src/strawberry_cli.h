#pragma once
// Runs Strawberry's command line (`strawberry --load ...`). A running
// Strawberry receives the options over its single-instance socket; when none is
// running the spawned process becomes the player itself.
#include <string>
#include <vector>

namespace strawberry_cli {

// Spawns `strawberry args...` and waits up to timeout_ms for it to hand the
// options over and exit. Returns false if it could not be started. A process
// still running after the timeout is the new Strawberry instance and is left
// alone (reaped later by reap()).
bool run(const std::vector<std::string>& args, int timeout_ms = 5000);

// Collects exited children started by run().
void reap();

} // namespace strawberry_cli
