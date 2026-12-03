#pragma once

// NetGame's files (NetGame*.cpp), what they share

#include "NetGame.h"

#ifndef NETWORK_DISABLED
#include "LanDiscovery.h"
#endif

#include <chrono>
#include <cstdint>

namespace rollback {

using Clock = std::chrono::steady_clock;

inline double secondsSince(Clock::time_point start)
{
    return std::chrono::duration<double>(Clock::now() - start).count();
}

// Online, a finished match goes back to the menus by itself after this long
// (offline, a player presses a key); --autotest uses its own, shorter delay.
constexpr int16_t GAME_OVER_TICKS = 310;
constexpr int16_t AUTOTEST_GAME_OVER_TICKS = 120;
// Waiting for the last inputs to be acknowledged before quitting
constexpr uint32_t QUIT_WAIT_MS = 3000;
// The host gives up starting a match if a peer doesn't accept it within this long
constexpr uint32_t START_TIMEOUT_MS = 60000;

#ifndef NETWORK_DISABLED
// System link: a host answers the searches of the local network (LanDiscovery.h)
inline lan::Responder& lanResponder()
{
    static lan::Responder responder;
    return responder;
}
#endif

} // namespace rollback
