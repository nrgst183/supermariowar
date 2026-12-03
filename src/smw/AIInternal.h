#pragma once

// The CPU players (ai.cpp, AI*.cpp): what their files share

#include "ai.h"

#include <vector>

class MovingPlatform;
class RandomNumberGenerator;

// The CPU players' random numbers: the match's (gameplay), or a test's (CPlayerAI::useRandom)
RandomNumberGenerator& aiRandom();

// Tuned with AI comparisons (--at-ai-old/--at-ai-bench)
constexpr int SIDE_OFFSET = 96;   // climb to this far beside an opponent above us
constexpr int NEAR_ABOVE = 120;   // an opponent above us closer than this: dodge, don't climb
constexpr float LEAD_FRAMES = 6.0f;   // aim where the opponent will be this many frames from now
constexpr int SAME_LEVEL_JUMP = 120;  // jump at an opponent on our level this close
constexpr int UNDER_FEET = 56;        // keep this far out from under an opponent above us
constexpr int HOP_RANGE = 120;        // hop toward an opponent below us this close
constexpr int WAIT_RANGE = 140;       // an opponent jumping this close: wait for them to come down
constexpr float AIR_BRAKE_FRAMES = 6.0f;  // steering in the air allows for this much drift

// The landing prediction (AIDanger.cpp)
struct LandingState {
    float x, y, vx, vy;
    bool air;
    const std::vector<MovingPlatform*>* platforms;
    bool careful = false;    // (the newest: platforms moved on as they go, lava and spikes at our feet seen)
    bool boarding = false;   // (careful) on the way onto a moving platform on purpose: its landing trusted however far
};

// (track) where the player is after each of the first TRACK_TICKS ticks (the buttons held all the way:
// the evasion's look ahead); after it stops (landed, off the bottom), it stays there
constexpr int TRACK_TICKS = 24;
struct Track {
    float x[TRACK_TICKS], y[TRACK_TICKS];
    int filled = 0;
};

// Where the buttons held (dir -1/0/1 and jump, the same from now on) take a player: the moves of
// PlayerMovement (speeding up, friction, gravity, letting go of jump while rising), the map's walls
// and floors, the screen's edges, and the moving platforms where they are now. 1: onto a safe floor,
// -1: onto a deadly one (lava, spikes), 0: neither within two seconds or off the bottom.
int predictLanding(const LandingState& p, int dirHeld, bool jumpHeld, bool canJump, Track* track = nullptr);
