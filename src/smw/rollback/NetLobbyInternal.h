#pragma once

// NetLobby's files (NetLobby*.cpp), what they share

#include "NetLobby.h"

#include <algorithm>
#include <cstdint>
#include <string>

namespace rollback {

constexpr float TICK_MS = 16.0f;
constexpr int ROLLBACK_FRAMES = 4;    // (a correction glides: GameplayCorrection.h)
constexpr int MIN_DELAY = 0;    // (on a LAN the inputs arrive within a frame: rollback alone hides that)
constexpr int MAX_DELAY = 6;
constexpr uint32_t STATE_INTERVAL_MS = 100;    // at most this often (host)

enum class ByeKind : uint8_t { Leave = 0, Close = 1, Kick = 2, HostLeave = 3 };
constexpr uint32_t HOST_GONE_WAIT_MS = 6000;    // (the others notice it at their own time: their timeouts)

inline std::string cleanName(const std::string& name)
{
    std::string out;
    for (char c : name) {
        if (c >= 32 && c < 127 && out.size() < MAX_NAME_LENGTH)
            out += c;
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    while (!out.empty() && out.front() == ' ')
        out.erase(out.begin());
    return out;
}

inline uint16_t clampMs(float ms)
{
    return static_cast<uint16_t>(std::clamp(ms + 0.5f, 0.0f, 65535.0f));
}

} // namespace rollback
