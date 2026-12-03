// The CPU players' dangers: a fall onto death tiles, a landing in lava or on spikes (the landing
// prediction), a jump into death

#include "ai.h"

#include "AINav.h"

#include "movingplatform.h"
#include "IO_Block.h"
#include "SimulationState.h"

#include "AIInternal.h"

#include <algorithm>
#include <cmath>

// Think(): a death tile (or a platform's) under the player, before anything solid: iFallDanger says
// which way to move away from it (-1 right, 1 left), 0 if there is none
void CPlayerAI::CheckFallDanger(COutputControl * playerKeys, short ix, short iy, short iDeathX1, short iDeathX2)
{
    short iDeathY = iy / TILESIZE;
    if (iDeathY < 0)
        iDeathY = 0;

    while (iDeathY < MAPHEIGHT) {
        int ttLeftTile = g_map->map(iDeathX1, iDeathY);
        int ttRightTile = g_map->map(iDeathX2, iDeathY);

        bool fDeathTileUnderPlayer1 = pairIsDeadly(ttLeftTile, ttRightTile, tile_flag_death_on_top);

        if (fDeathTileUnderPlayer1) {
            if (iFallDanger == 0)
                iFallDanger = (playerKeys->game_right.fDown ? -1 : 1);

            return;
        } else if ((ttLeftTile & tile_flag_solid) || (ttLeftTile & tile_flag_solid_on_top) || g_map->block(iDeathX1, iDeathY) ||
                  (ttRightTile & tile_flag_solid) || (ttRightTile & tile_flag_solid_on_top) || g_map->block(iDeathX2, iDeathY)) {
            iFallDanger = 0;
            return;
        }

        //Look through all platforms and see if we are hitting solid or death tiles in them
        for (size_t iPlatform = 0; iPlatform < g_map->platforms.size(); iPlatform++) {
            int lefttile = g_map->platforms[iPlatform]->GetTileTypeFromCoord(ix, iDeathY << 5);
            int righttile = g_map->platforms[iPlatform]->GetTileTypeFromCoord(ix + PW, iDeathY << 5);

            bool fDeathTileUnderPlayer2 = pairIsDeadly(lefttile, righttile, tile_flag_death_on_top);

            if (fDeathTileUnderPlayer2) {
                if (iFallDanger == 0)
                    iFallDanger = (playerKeys->game_right.fDown ? -1 : 1);

                return;
            } else if ((lefttile & tile_flag_solid) || (lefttile & tile_flag_solid_on_top) ||
                      (righttile & tile_flag_solid) || (righttile & tile_flag_solid_on_top)) {
                iFallDanger = 0;
                return;
            }
        }

        iDeathY++;
    }
}

// Think(): no jumping into a death tile above the player (or wildly into 1 tile high gaps)
namespace {
constexpr int kLandingDeath = tile_flag_death_on_top | tile_flag_super_death_top | tile_flag_player_death;

int tileAt(int x, int y)
{
    if (y < 0 || y >= App::screenHeight)
        return tile_flag_nonsolid;
    x = ((x % App::screenWidth) + App::screenWidth) % App::screenWidth;
    const short c = static_cast<short>(x / TILESIZE);
    const short r = static_cast<short>(y / TILESIZE);
    int t = g_map->map(c, r);
    IO_Block* b = g_map->block(c, r);
    if (b && !b->isTransparent() && !b->isHidden())
        t |= tile_flag_solid;
    return t;
}

// (careful) how many ticks ahead a moving platform's place is trusted (its velocity now: a path may turn)
constexpr int PLATFORM_TRUST_TICKS = 12;

// The moving platforms' tiles at x, y `ticks` from now (careful: each moved on by its velocity; else
// where they are now)
int platformTileAt(const std::vector<MovingPlatform*>& platforms, int x, int y, int ticks = 0)
{
    int t = tile_flag_nonsolid;
    for (MovingPlatform* p : platforms) {
        const float dx = p->velX() * static_cast<float>(ticks), dy = p->velY() * static_cast<float>(ticks);
        t |= p->GetTileTypeFromCoord(static_cast<short>(x - static_cast<int>(dx)), static_cast<short>(y - static_cast<int>(dy)));
    }
    return t;
}

// (careful) the buttons are held until the next think can change them (a think every 4 ticks, and one
// to spare); after, the CPU brakes as hard as it can (the other way, no jump) until it stands still: a
// choice is deadly only if even that can't save it, and a landing is safe only once it has stopped on it
constexpr int HOLD_TICKS = 5;

} // namespace

// Where the buttons held (dir -1/0/1 and jump, the same from now on) take a player: the moves of
// PlayerMovement (speeding up, friction, gravity, letting go of jump while rising), the map's walls
// and floors, the screen's edges, and the moving platforms where they are now. 1: onto a safe floor,
// -1: onto a deadly one (lava, spikes), 0: neither within two seconds or off the bottom.
int predictLanding(const LandingState& p, int dirHeld, bool jumpHeld, bool canJump, Track* track)
{
    const int ahead = p.careful ? 1 : 0;    //(times the tick: the platforms' moves taken into account)
    float x = p.x, y = p.y;
    float vx = p.vx, vy = p.vy;
    bool air = p.air;
    const std::vector<MovingPlatform*>& platforms = *p.platforms;
    const bool edges = ainav::CanCrossEdge(static_cast<int>(p.y), static_cast<int>(p.y));
    //(the track: the place after each tick so far, and to its end the last one when we stop early)
    struct Fill {
        Track* track;
        const float& x;
        const float& y;
        ~Fill()
        {
            if (!track)
                return;
            for (int k = track->filled; k < TRACK_TICKS; k++) {
                track->x[k] = x;
                track->y[k] = y;
            }
            track->filled = TRACK_TICKS;
        }
    } fill {track, x, y};
    for (int t = 0; t < 120; t++) {
        if (track && t > 0 && t <= TRACK_TICKS) {
            track->x[t - 1] = x;
            track->y[t - 1] = y;
            track->filled = t;
        }
        if (track && t >= TRACK_TICKS && !p.careful)
            return 0;    //(only the track wanted)
        int dir = dirHeld;
        bool jump = jumpHeld;
        if (p.careful && t >= HOLD_TICKS) {
            dir = vx > 0.3f ? -1 : vx < -0.3f ? 1 : 0;
            jump = false;
        }
        if (jump && !air && canJump) {
            vy = -VELJUMP;
            air = true;
        }
        if (dir != 0) {
            vx += VELMOVINGADD * static_cast<float>(dir);
            const float cap = std::max(VELMOVING, vx * static_cast<float>(dir));
            if (vx * static_cast<float>(dir) > cap)
                vx = cap * static_cast<float>(dir);
        } else {
            const float f = air ? VELAIRFRICTION : VELMOVINGFRICTION;
            vx = vx > f ? vx - f : vx < -f ? vx + f : 0.0f;
        }

        // Sideways, stopped by walls (and the screen's edges where the map closes them)
        const float nx = x + vx;
        const int side = vx > 0.0f ? static_cast<int>(nx) + PW - 1 : static_cast<int>(nx);
        bool blocked = !edges && (nx < 0.0f || nx + PW > static_cast<float>(App::screenWidth));
        for (int yy = static_cast<int>(y); yy < static_cast<int>(y) + PH && !blocked && vx != 0.0f; yy += TILESIZE / 2)
            blocked = (tileAt(side, yy) & tile_flag_solid) != 0;
        if (!blocked && vx != 0.0f)
            blocked = (tileAt(side, static_cast<int>(y) + PH - 1) & tile_flag_solid) != 0;
        if (blocked)
            vx = 0.0f;
        else
            x = nx;
        if (x < 0.0f)
            x += static_cast<float>(App::screenWidth);
        else if (x >= static_cast<float>(App::screenWidth))
            x -= static_cast<float>(App::screenWidth);

        const int left = static_cast<int>(x), right = static_cast<int>(x) + PW - 1;
        if (!air) {
            // Walked off the edge of what we stand on?
            const int feet = static_cast<int>(y) + PH;
            const int pl = platformTileAt(platforms, left, feet, t * ahead), pr = platformTileAt(platforms, right, feet, t * ahead);
            const int tl = tileAt(left, feet), tr = tileAt(right, feet);
            const int under = tl | tr | pl | pr;
            if (!(under & (tile_flag_solid | tile_flag_solid_on_top)))
                air = true;
            //(careful: walking onto lava or spikes level with the floor is a death too, not a floor)
            else if (p.careful && pairIsDeadly(tl, tr, kLandingDeath) && !((pl | pr) & (tile_flag_solid | tile_flag_solid_on_top) && !pairIsDeadly(pl, pr, kLandingDeath)))
                return -1;
            //(careful: stopped on a safe floor once the buttons are ours again: it stays so)
            else if (p.careful && t >= HOLD_TICKS && std::fabs(vx) <= 0.3f)
                return 1;
            continue;
        }

        if (!jump && vy < -VELSTOPJUMP)
            vy = -VELSTOPJUMP;
        vy += GRAVITATION;
        if (vy > MAXVELY)
            vy = MAXVELY;
        const float ny = y + vy;
        if (vy < 0.0f) {
            if ((tileAt(left, static_cast<int>(ny)) | tileAt(right, static_cast<int>(ny))) & tile_flag_solid)
                vy = 0.0f;
            else
                y = ny;
            continue;
        }
        // Falling: onto a floor when our feet cross the top of a tile (or a platform's)
        const int feetBefore = static_cast<int>(y) + PH;
        const int feetAfter = static_cast<int>(ny) + PH;
        if (feetAfter >= App::screenHeight)
            return 0;
        if (feetAfter / TILESIZE != (feetBefore - 1) / TILESIZE || feetBefore % TILESIZE == 0) {
            const int row = feetAfter;
            const int tl = tileAt(left, row), tr = tileAt(right, row);
            const int pl = platformTileAt(platforms, left, row, t * ahead), pr = platformTileAt(platforms, right, row, t * ahead);
            const bool floor = ((tl | tr) & (tile_flag_solid | tile_flag_solid_on_top)) != 0;
            //(careful: a moving platform far ahead may not be there by then: looked through, unless we're
            //boarding it)
            const bool trusted = !p.careful || p.boarding || t <= PLATFORM_TRUST_TICKS;
            const bool platform = trusted && ((pl | pr) & (tile_flag_solid | tile_flag_solid_on_top)) != 0;
            if (floor || platform) {
                if (pairIsDeadly(tl, tr, kLandingDeath) && !(platform && !pairIsDeadly(pl, pr, kLandingDeath)))
                    return -1;
                if (platform && !floor && pairIsDeadly(pl, pr, kLandingDeath))
                    return -1;
                //(careful: on the map's own floor still moving: on along it, braking, until we stop, walk off
                //its edge or onto lava)
                if (p.careful && floor && !platform && !(t >= HOLD_TICKS && std::fabs(vx) <= 0.3f)) {
                    air = false;
                    vy = 0.0f;
                    y = static_cast<float>((feetAfter / TILESIZE) * TILESIZE - PH);
                    continue;
                }
                return 1;
            }
        }
        y = ny;
    }
    return 0;
}

// The buttons chosen would land us in lava or on spikes (in the air already, walking off an edge or
// jumping): the nearest other choice that doesn't (the jump the other way, letting go, the other
// way), or failing that one that at least isn't certain death
void CPlayerAI::AvoidDeadlyLanding(COutputControl * playerKeys)
{
    if (pPlayer->isInvincible() || pPlayer->flying)
        return;
    bool& left = playerKeys->game_left.fDown;
    bool& right = playerKeys->game_right.fDown;
    bool& jump = playerKeys->game_jump.fDown;
    const int dir = right ? 1 : left ? -1 : 0;
    const bool canJump = !pPlayer->lockjump;
    const bool boarding = navMove == static_cast<short>(ainav::Move::Board) || navMove == static_cast<short>(ainav::Move::Ride);
    //(the careful prediction where it won comparisons: the fighting modes. In Coins it halved the deaths
    //but lost coins, holding back from ledges a coin was worth the risk of)
    const LandingState state {static_cast<float>(pPlayer->ix), static_cast<float>(pPlayer->iy), pPlayer->velx, pPlayer->vely,
                             pPlayer->inair, &g_map->platforms, safer() && improvedFighting(), boarding};
    if (predictLanding(state, dir, jump, canJump) >= 0)
        return;

    struct Choice { int dir; bool jump; };
    const Choice choices[] = {{dir, !jump}, {0, jump}, {0, !jump}, {dir == 0 ? 1 : -dir, jump}, {dir == 0 ? 1 : -dir, !jump},
                              {dir == 0 ? -1 : dir, jump}};
    const Choice* fallback = nullptr;
    for (const Choice& ch : choices) {
        const int r = predictLanding(state, ch.dir, ch.jump, canJump);
        if (r == 1) {
            fallback = &ch;
            break;
        }
        if (r == 0 && !fallback)
            fallback = &ch;
    }
    if (!fallback)
        return;
    left = fallback->dir < 0;
    right = fallback->dir > 0;
    jump = fallback->jump;
}

void CPlayerAI::AvoidJumpingIntoDeath(COutputControl * playerKeys, short iy, short iDeathX1, short iDeathX2)
{
    short iDeathY = iy / TILESIZE;

    if (iDeathY < 0)
        iDeathY = 0;

    short heightlimit = 3;
    while (iDeathY >= 0 && heightlimit > 0) {
        int ttLeftTile = g_map->map(iDeathX1, iDeathY);
        int ttRightTile = g_map->map(iDeathX2, iDeathY);

        //(not when jumping into a pipe's side: the pipe's lip is that tile)
        const bool pipeSideJump = navMove == static_cast<short>(ainav::Move::WarpSide) && navActive;
        if (heightlimit == 2 && (ttLeftTile & tile_flag_solid || ttRightTile & tile_flag_solid) &&
            !g_map->checkforwarp(iDeathX1, iDeathX2, iDeathY, 2) && !pipeSideJump) //Avoid jumping wildly in 1 tile high gaps
            playerKeys->game_jump.fDown = false;

        if ((ttLeftTile & tile_flag_solid && (ttLeftTile & tile_flag_death_on_bottom) == 0) ||
                (ttRightTile & tile_flag_solid && (ttRightTile & tile_flag_death_on_bottom) == 0) ||
                g_map->block(iDeathX1, iDeathY) || g_map->block(iDeathX2, iDeathY)) {
            break;
        } else if (ttLeftTile & tile_flag_death_on_bottom || ttRightTile & tile_flag_death_on_bottom) {
            playerKeys->game_jump.fDown = false;
            break;
        }

        iDeathY--;
        heightlimit--;
    }
}
