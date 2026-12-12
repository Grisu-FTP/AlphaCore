// The debug menu's arithmetic -- see debug_commands.hpp.

#include "core/play/debug_commands.hpp"

#include "core/play/game.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace mc::play::debug {

i64 nextTimeOfDay(i64 now, i64 timeOfDay)
{
    timeOfDay %= kDayLength;
    if (timeOfDay < 0) timeOfDay += kDayLength;
    i64 into = now % kDayLength;
    if (into < 0) into += kDayLength;
    i64 ahead = timeOfDay - into;
    if (ahead < 0) ahead += kDayLength;
    return now + ahead;
}

namespace {

bool isSeparator(char c) { return c == ' ' || c == ',' || c == '\t'; }

// One number out of `token`, which holds no separators. False for anything
// `strtod` would not read to the end, and for infinities and NaN, which it
// would.
bool parseNumber(std::string_view token, double* out, bool* whole)
{
    char buffer[32];
    if (token.empty() || token.size() >= sizeof buffer) return false;
    for (const char c : token) {
        // Digits, a sign, a point -- nothing `strtod` would also read as hex,
        // an exponent or "inf".
        if (!((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.')) return false;
    }
    std::memcpy(buffer, token.data(), token.size());
    buffer[token.size()] = '\0';
    char* end = nullptr;
    const double value = std::strtod(buffer, &end);
    if (end != buffer + token.size() || !std::isfinite(value)) return false;
    *out = value;
    *whole = token.find('.') == std::string_view::npos;
    return true;
}

}  // namespace

bool parseTeleport(std::string_view text, TeleportTarget* out)
{
    double values[3] = {};
    bool whole[3] = {};
    int count = 0;
    usize i = 0;
    while (i < text.size()) {
        while (i < text.size() && isSeparator(text[i])) ++i;
        if (i == text.size()) break;
        usize end = i;
        while (end < text.size() && !isSeparator(text[end])) ++end;
        if (count == 3) return false;
        if (!parseNumber(text.substr(i, end - i), &values[count], &whole[count])) return false;
        if (std::fabs(values[count]) > kTeleportLimit) return false;
        ++count;
        i = end;
    }
    if (count != 3) return false;
    out->x = values[0] + (whole[0] ? 0.5 : 0.0);
    out->y = values[1];
    out->z = values[2] + (whole[2] ? 0.5 : 0.0);
    return true;
}

bool apply(Game& game, const Command& command)
{
    switch (command.kind) {
    case Command::Kind::SpawnMob:
        return game.debugSpawnMob(command.mob);
    case Command::Kind::Teleport:
        return game.debugTeleport(command.target.x, command.target.y, command.target.z);
    case Command::Kind::SetTime:
        return game.debugSetTimeOfDay(command.timeOfDay);
    case Command::Kind::None:
        break;
    }
    return false;
}

}  // namespace mc::play::debug
