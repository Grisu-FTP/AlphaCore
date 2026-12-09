#pragma once

// Monotonic milliseconds, for the session code that paces itself by the wall of
// real time rather than by world ticks: link keep-alives, retransmission, the
// world server's entity updates, login timeouts.
//
// `std::chrono::steady_clock` is each console's own monotonic counter --
// `armGetSystemTick` on the Switch, `OSGetSystemTime` on the Wii U,
// `svcGetSystemTick` on the 3DS -- through newlib's `clock_gettime`, and it is
// what core/net/client_session.cpp has always used. Only differences between two
// readings mean anything; the `u32` form wraps every 49 days, and every caller
// compares with unsigned subtraction so the wrap is harmless.

#include "core/util/types.hpp"

#include <chrono>

namespace mc {

inline i64 monotonicMillis()
{
    return i64(std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
                   .count());
}

inline u32 monotonicMillis32()
{
    return u32(monotonicMillis());
}

}  // namespace mc
