// The CPU players' routes: when a target needs a path (AINav.h's), and following one

#include "ai.h"

#include "AINav.h"
#include "CmdArgs.h"

#include "movingplatform.h"
#include "SimulationState.h"

#include "AIInternal.h"

#include <algorithm>
#include <cmath>

// The simple "move toward it and jump when close" approach works when the target is about
// level with us; for targets well above us, or below and to the side, we follow a path.
bool CPlayerAI::NeedsPath(int x, int y) const
{
    const int dx = ainav::HorizontalDistance(x - (pPlayer->ix + PW / 2), pPlayer->iy, y);
    const int dy = y - (pPlayer->iy + PH / 2);
    const int adx = dx < 0 ? -dx : dx;
    if (dy < -40 || (dy > 48 && adx > 48))
        return true;
    // A wall between us: walking straight at it gets nowhere
    if (adx > 16 && ainav::FreeRun(pPlayer->ix, pPlayer->iy, dx < 0 ? -1 : 1, 1) == 0)
        return true;
    // On another level and not close: the way there may go around
    return (dy < -24 || dy > 24) && adx > 96;
}

// An item mode's goal (a coin, a card, an egg...): a path only where going straight at it and jumping
// can't get it: more than a jump above, a wall between us, or below and off to the side
bool CPlayerAI::NeedsPathToItem(int x, int y) const
{
    const int dx = ainav::HorizontalDistance(x - (pPlayer->ix + PW / 2), pPlayer->iy, y);
    const int dy = y - (pPlayer->iy + PH / 2);
    const int adx = dx < 0 ? -dx : dx;
    if (dy < -100 || (dy > 48 && adx > 64))
        return true;
    return adx > 16 && ainav::FreeRun(pPlayer->ix, pPlayer->iy, dx < 0 ? -1 : 1, 1) == 0;
}

bool CPlayerAI::NavigateTo(COutputControl * playerKeys, int x, int y)
{
    bool& left = playerKeys->game_left.fDown;
    bool& right = playerKeys->game_right.fDown;
    const int px = pPlayer->ix;

    auto steerToX = [&](int x) {
        // Toward x (the player's left side), the short way around the screen; in the air we
        // keep moving the way we're going for a while, so aim with where that takes us
        const int ahead = pPlayer->inair ? static_cast<int>(pPlayer->velx * AIR_BRAKE_FRAMES) : 0;
        int d = x - px - ahead;
        if (d > App::screenWidth / 2)
            d -= App::screenWidth;
        else if (d < -App::screenWidth / 2)
            d += App::screenWidth;
        if (d < -3)
            left = true;
        else if (d > 3)
            right = true;
    };
    // Toward the middle of the column
    auto steerTo = [&](int col) {
        steerToX(col * TILESIZE + (TILESIZE - PW) / 2);
    };

    if (pPlayer->inair) {
        if (navMove == 0)
            return false;
        navActive = true;
        if (navMove == static_cast<short>(ainav::Move::Board) || navMove == static_cast<short>(ainav::Move::Ride)) {
            // Onto the platform (back onto it, off it riding): where it will be when we come down
            int aim;
            if (pPlayer->vely < 0.0f)
                playerKeys->game_jump.fDown = true;
            if (ainav::PlatformAim(navPlatform, px, static_cast<int>(AIR_BRAKE_FRAMES), aim))
                steerToX(aim);
        } else if (navMove == static_cast<short>(ainav::Move::WarpUp)) {
            // Up into the pipe over us: jump held (the pipe takes us only then), straight up
            playerKeys->game_jump.fDown = true;
        } else if (navMove == static_cast<short>(ainav::Move::WarpSide)) {
            // Straight up at our column's edge, then sideways into the pipe while we're level with it.
            // The game takes us in when we move into its column with both our top and our feet in its
            // rows (CPlayer::mapcolldet_moveHorizontally: rows by truncation, so in the top row a top
            // a little over the screen still counts; all of us over the screen: no collisions at all).
            // We think every 4th frame and the keys stay as they are in between: so we look 4 frames
            // ahead.
            const int dir = navDir < 0 ? -1 : 1;
            const int wc = (navLastCol + dir + MAPWIDTH) % MAPWIDTH;
            const int q = navPipeRow;
            int qt = q;    //(the pipe's top row)
            for (;;) {
                const Warp* below = g_map->warp(static_cast<short>(wc), static_cast<short>(q));
                const Warp* above = qt > 0 ? g_map->warp(static_cast<short>(wc), static_cast<short>(qt - 1)) : nullptr;
                if (!below || !above || above->id != below->id || above->direction != below->direction)
                    break;
                qt--;
            }
            auto level = [&](float y) {
                const short sy = static_cast<short>(y);
                const int ty = sy / TILESIZE, ty2 = (sy + PH) / TILESIZE;
                return y + PH >= 0.0f && ty >= qt && ty <= q && ty2 >= qt && ty2 <= q;
            };
            // Where our feet should top out: the middle of that span
            const int feetLow = qt == 0 ? 0 : qt * TILESIZE + PH;
            const int feetHigh = (q + 1) * TILESIZE - 1;
            const float want = static_cast<float>(feetLow + feetHigh) * 0.5f;
            const float feet = pPlayer->fy + PH;
            if (pPlayer->vely < 0.0f) {
                // Let go when the rest of the rise (capped at VELSTOPJUMP then) gets us there
                float v = std::min(-pPlayer->vely, VELSTOPJUMP), rise = 0.0f;
                while (v > 0.0f) {
                    rise += v;
                    v -= GRAVITATION;
                }
                playerKeys->game_jump.fDown = feet - rise > want;
            }
            // Pushing in for the next 4 frames: do we get into its column, and level with it then?
            const float boundary = static_cast<float>(dir > 0 ? (navLastCol + 1) * TILESIZE : navLastCol * TILESIZE);
            float x = pPlayer->fx, y = pPlayer->fy, vx = pPlayer->velx, vy = pPlayer->vely;
            int cross = 0;    //(1 in it level with it, -1 not level)
            bool levelSoon = false;
            for (int f = 0; f < 4 && cross == 0; f++) {
                vx = std::max(-VELMOVING, std::min(VELMOVING, vx + VELMOVINGADD * static_cast<float>(dir)));
                x += vx;
                if (dir > 0 ? x + PW >= boundary : x < boundary)
                    cross = level(y) ? 1 : -1;
                if (!playerKeys->game_jump.fDown && vy < -VELSTOPJUMP)
                    vy = -VELSTOPJUMP;
                vy += GRAVITATION;
                y += vy;
                levelSoon = levelSoon || level(y);
            }
            if (cross > 0 || (cross == 0 && levelSoon)) {
                if (dir < 0)
                    left = true;
                else
                    right = true;
            } else if (pPlayer->velx * static_cast<float>(dir) > 0.3f) {
                // Not yet (or we'd go over it, or under): stop short of it
                if (dir < 0)
                    right = true;
                else
                    left = true;
            }
        } else if (navMove == static_cast<short>(ainav::Move::Jump)) {
            // Rise straight up until our feet are above the floor we're jumping onto, then steer
            const int floorTop = (navRow + 1) * TILESIZE;
            if (pPlayer->vely < 0.0f)
                playerKeys->game_jump.fDown = true;
            if (pPlayer->iy + PH <= floorTop + 4 || navRow * TILESIZE >= pPlayer->iy) {
                steerTo(navCol);
            } else if (navRow < navLastRow && navCol != navLastCol) {
                // Still below it: as close to it as the way up is open (against the ledge's side
                // when that's all), so we're there when our feet clear it
                const int rise = ainav::RiseColumn(navLastCol, navLastRow, navCol, navRow);
                if (rise == navCol) {
                    steerTo(navCol);
                } else {
                    int dx = navCol - rise;
                    if (dx > MAPWIDTH / 2)
                        dx -= MAPWIDTH;
                    else if (dx < -MAPWIDTH / 2)
                        dx += MAPWIDTH;
                    steerToX(dx > 0 ? (rise + 1) * TILESIZE - PW : rise * TILESIZE);
                }
            }
        } else if (navMove == static_cast<short>(ainav::Move::RunJump)) {
            // The whole jump; brake (back toward where we took off) until our head is above the
            // ledge's underside, then onto it (its side may stop us on the way up: harmless)
            const int floorBottom = (navRow + 2) * TILESIZE;
            if (pPlayer->vely < 0.0f)
                playerKeys->game_jump.fDown = true;
            if (pPlayer->iy >= floorBottom)
                steerTo(navLastCol);
            else
                steerTo(navCol);
        } else {
            steerTo(navCol);
        }
        return true;
    }

    int col, row;
    ainav::Step step;
    if (pPlayer->platform) {
        // Riding a platform: where we are on its way (and our column and row on the screen)
        int cx = px + PW / 2;
        if (cx < 0)
            cx += App::screenWidth;
        else if (cx >= App::screenWidth)
            cx -= App::screenWidth;
        col = cx / TILESIZE;
        row = (pPlayer->iy + PH - 1) / TILESIZE;
        step = ainav::NextStepFromPlatform(pPlayer->platform, px, pPlayer->iy, x, y);
    } else {
        if (!ainav::PlayerSpot(pPlayer->ix, pPlayer->iy, col, row))
            return false;
        step = ainav::NextStep(col, row, x, y);
    }
    if (cmd::g_autotest.aiBench && navMove != 0 && !pPlayer->platform && !(col == navLastCol && row == navLastRow)) {
        // We were following a move and have landed: did we get where it leads?
        const int k = navMove == static_cast<short>(ainav::Move::Jump) || navMove == static_cast<short>(ainav::Move::RunJump) ? 0
                      : navMove == static_cast<short>(ainav::Move::Drop) ? 1 : 2;
        aibench::navTried[k]++;
        if (col == navCol && row == navRow)
            aibench::navReached[k]++;
        if (navMove == static_cast<short>(ainav::Move::WarpSide))
            aibench::warpJumps[1]++;    //(down again, not in it)
    }
    if (step.move == ainav::Move::None) {
        navMove = 0;
        return false;
    }

    navActive = true;
    navLastCol = static_cast<short>(col);
    navLastRow = static_cast<short>(row);
    navCol = static_cast<short>(step.toCol);
    navRow = static_cast<short>(step.toRow);
    navMove = static_cast<short>(step.move);
    navPlatform = static_cast<short>(step.platform);
    navDir = static_cast<short>(step.dir);
    navPipeRow = static_cast<short>(step.pipeRow);

    switch (step.move) {
        case ainav::Move::Ride: {
            // Stay on (away from its ends) while it carries us
            int aim;
            if (ainav::PlatformAim(step.platform, px, 0, aim))
                steerToX(aim);
            break;
        }
        case ainav::Move::Board: {
            // Wait in the middle of our spot until it's in reach, then onto it
            int aim;
            const ainav::BoardKind how = ainav::BoardNow(step, col, row, x, y, aim);
            if (how == ainav::BoardNone) {
                // In the middle of our spot; now and then a tap toward it all the same (standing
                // still too long, the game kills us)
                // (by where we'll come to a stop: walking on we'd swing past it, to and fro)
                const int stop = static_cast<int>(pPlayer->velx * 6.0f);
                const int d = col * TILESIZE + (TILESIZE - PW) / 2 - (px + stop);
                if (d < -6)
                    left = true;
                else if (d > 6)
                    right = true;
                else if ((g_sim.tick / 4) % 12 == 0 && pPlayer->velx > -0.5f && pPlayer->velx < 0.5f)
                    (d < 0 ? left : right) = true;
                break;
            }
            steerToX(aim);
            if (how == ainav::BoardJump)
                playerKeys->game_jump.fDown = !pPlayer->lockjump;
            break;
        }
        case ainav::Move::Walk:
            if (step.dir < 0)
                left = true;
            else if (step.dir > 0)
                right = true;
            //(onto the start of a running jump: get there running, fast enough to take off)
            if (step.dir != 0 && ainav::RunJumpFrom(step.toCol, step.toRow, step.dir))
                playerKeys->game_turbo.fDown = true;
            break;
        case ainav::Move::Drop:
            // Falling through needs a fresh press of down
            playerKeys->game_down.fDown = !pPlayer->lockfall;
            break;
        case ainav::Move::Warp: {
            // Walk into the pipe's side, or stand over the pipe under us and press down
            if (step.dir < 0) {
                left = true;
            } else if (step.dir > 0) {
                right = true;
            } else {
                const int d = col * TILESIZE + (TILESIZE - PW) / 2 - px;
                if (d < -4 || d > 4)
                    steerTo(col);
                else
                    playerKeys->game_down.fDown = true;
            }
            break;
        }
        case ainav::Move::WarpSide: {
            // All in our column (anywhere in it: the air's, above, moves us over when we're level
            // with the pipe) and slow (at a run we'd overshoot, under the pipe): a fresh press of jump.
            // We think every 4th frame (the keys stay as they are in between): the key that gets us
            // there slow, 4 frames on.
            const int lo = col * TILESIZE, hi = (col + 1) * TILESIZE - PW;
            const bool inColumn = px >= lo - 1 && px <= hi + 1;
            if (inColumn && std::fabs(pPlayer->velx) <= 1.5f) {
                playerKeys->game_jump.fDown = !pPlayer->lockjump;
            } else {
                // The key (left, none, right) that has us in the column and slowest 4 frames from now
                int best = 0;
                float bestScore = 1.0e9f;
                const float add = pPlayer->onice ? VELMOVINGADDICE : VELMOVINGADD;
                const float friction = pPlayer->onice ? VELICEFRICTION : VELMOVINGFRICTION;
                for (int key : {0, -1, 1}) {
                    float x = pPlayer->fx, v = pPlayer->velx;
                    for (int f = 0; f < 4; f++) {
                        if (key != 0)
                            v = std::max(-VELMOVING, std::min(VELMOVING, v + add * static_cast<float>(key)));
                        else
                            v = v > 0.0f ? std::max(0.0f, v - friction) : std::min(0.0f, v + friction);
                        x += v;
                    }
                    const float out = x < static_cast<float>(lo) ? static_cast<float>(lo) - x : x > static_cast<float>(hi) ? x - static_cast<float>(hi) : 0.0f;
                    const float score = out * 4.0f + std::fabs(v);
                    if (score < bestScore) {
                        bestScore = score;
                        best = key;
                    }
                }
                left = best < 0;
                right = best > 0;
            }
            break;
        }
        case ainav::Move::WarpUp: {
            // Under the pipe, a fresh press of jump (held on the way up: see the air's, above)
            const int d = col * TILESIZE + (TILESIZE - PW) / 2 - px;
            if (d < -4 || d > 4)
                steerTo(col);
            else
                playerKeys->game_jump.fDown = !pPlayer->lockjump;
            break;
        }
        case ainav::Move::Jump: {
            // Jumping needs a fresh press of jump; line up under the gap for straight-up jumps
            int d = col * TILESIZE + (TILESIZE - PW) / 2 - px;
            if (step.dir == 0 && (d < -6 || d > 6)) {
                steerTo(col);
            } else {
                playerKeys->game_jump.fDown = !pPlayer->lockjump;
                if (step.toRow >= row && step.dir != 0) {
                    // Across a gap: run for it
                    if (step.dir < 0)
                        left = true;
                    else
                        right = true;
                }
            }
            break;
        }
        case ainav::Move::RunJump: {
            // Run (with run held, past walking speed) toward the ledge and jump while we're still
            // in this column's first part, braking at once (the jump keeps its height: the speed
            // counts when it starts). Too far in, or too slow to get there in time: back up first.
            const int d = step.dir < 0 ? -1 : 1;
            const float v = pPlayer->velx * static_cast<float>(d);
            const int along = (px + PW / 2 - (col * TILESIZE + TILESIZE / 2)) * d;
            constexpr float TAKEOFF = VELMOVING + 0.6f;    // still over walking speed after a frame of braking
            constexpr int LAST = 8;                          // the last place to take off (pixels past the middle)
            bool& ahead = d < 0 ? left : right;
            bool& back = d < 0 ? right : left;
            if (v > TAKEOFF && along <= LAST) {
                playerKeys->game_turbo.fDown = true;
                playerKeys->game_jump.fDown = !pPlayer->lockjump;
                back = true;
            } else {
                const float speed = v > 0.0f ? v : 0.0f;
                const float need = (TAKEOFF * TAKEOFF - speed * speed) / (2.0f * VELMOVINGADD) + (v < 0.0f ? v * v / (2.0f * VELMOVINGADD) : 0.0f);
                if (v >= 0.0f && static_cast<float>(along) + need <= static_cast<float>(LAST)) {
                    playerKeys->game_turbo.fDown = true;
                    ahead = true;
                } else {
                    back = true;
                }
            }
            break;
        }
        default:
            break;
    }
    return true;
}
