// The log seam. See log.hpp.

#include "core/diag/log.hpp"

#include <cstdarg>
#include <cstdio>

namespace mc::diag {
namespace {

LogSink gSink = nullptr;

}  // namespace

void setLogSink(LogSink sink)
{
    gSink = sink;
}

void logPrintf(const char* format, ...)
{
    const LogSink sink = gSink;
    if (sink == nullptr) {
        return;
    }
    char line[kMaxLogLine];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    sink(line);
}

}  // namespace mc::diag
