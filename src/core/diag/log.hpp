#pragma once

// Where the core's few log lines go: the session code in core/play says when a
// player dies, respawns or uses an item, and why a login failed. The core has no
// file or console of its own to write to, so a platform hands it a sink -- the
// Switch's SD-card log, the Wii U's WHB log, the 3DS's debug console -- and a
// build that sets none (the host tests) drops the lines.
//
// One line per call, without its newline; the sink adds whatever its medium
// wants. Lines longer than `kMaxLogLine` are cut, never split.

#include "core/util/types.hpp"

namespace mc::diag {

using LogSink = void (*)(const char* line);

inline constexpr usize kMaxLogLine = 512;

// Process-wide, like the worker seam: set once at startup, before any world or
// login exists. Null turns logging off.
void setLogSink(LogSink sink);

void logPrintf(const char* format, ...) __attribute__((format(printf, 1, 2)));

}  // namespace mc::diag
