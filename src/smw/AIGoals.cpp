// The CPU players' goals: chasing and fighting players, the modes' goals (blocks, flags, the
// star...), evading threats, tagging, stomping

#include "ai.h"

#include "AINav.h"

#include "GameValues.h"
#include "movingplatform.h"
#include "SimulationState.h"
#include "gamemodes/Chicken.h"
#include "gamemodes/Tag.h"

#include "objects/moving/MO_BonusHouseChest.h"

#include "objects/carriable/CO_Flag.h"
#include "objects/carriable/CO_Egg.h"
#include "objects/carriable/CO_Star.h"
#include "objects/powerup/PU_FeatherPowerup.h"

#include "AIInternal.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <cstdlib> // abs()

// Think(): Kill the nearest player
void CPlayerAI::ChaseNearestPlayer(COutputControl * playerKeys, short ix, short iy, MO_CarriedObject * carriedItem)
{
    auto* gmChicken = dynamic_cast<CGM_Chicken*>(game_values.gamemode);
    auto* gmTag = dynamic_cast<CGM_Tag*>(game_values.gamemode);

    CPlayer * player = nearestObjects.player;
    bool * moveToward;
    bool * moveAway;

    if ((player->ix > ix && nearestObjects.playerwrap) || (player->ix < ix && !nearestObjects.playerwrap)) {
        moveToward = &playerKeys->game_left.fDown;
        moveAway = &playerKeys->game_right.fDown;
    } else {
        moveToward = &playerKeys->game_right.fDown;
        moveAway = &playerKeys->game_left.fDown;
    }

    const bool plainFight = !carriedItem && !(gmTag && (gmTag->tagged() == player || gmTag->tagged() == pPlayer)) &&
        !(gmChicken && gmChicken->chicken() == pPlayer) && !player->isInvincible() && !player->shyguy && !player->bobomb &&
        !pPlayer->isInvincible() && !pPlayer->shyguy && !pPlayer->bobomb;

    //Move player relative to opponent when we are playing star mode and we are holding a star
    if (improvedFighting() && plainFight) {
        // Climb up beside an opponent above us, never right under their feet
        int ox = player->ix + PW / 2;
        const int odx = ainav::HorizontalDistance(ox - (ix + PW / 2), iy, player->iy);
        const bool above = player->iy < iy - 40;
        if (above)
            ox += odx > 0 ? -SIDE_OFFSET : SIDE_OFFSET;
        const bool usePath = (pPlayer->inair ? navMove != 0 : true) && NeedsPath(ox, player->iy + PH / 2) && !(above && odx > -NEAR_ABOVE && odx < NEAR_ABOVE);
        const bool midMove = pPlayer->inair && navMove != 0;   // finish a path move we've started
        if (!(usePath || midMove) || !NavigateTo(playerKeys, ox, player->iy + PH - 1)) {
            if (!pPlayer->inair)
                navMove = 0;
            FightPlayer(playerKeys, player, nearestObjects.playerwrap);
        }
    } else if (game_values.gamemode->gamemode == game_mode_star) {
        if (carriedItem && carriedItem->getMovingObjectType() == movingobject_star) {
            if ((static_cast<CO_Star*>(carriedItem))->getType() == 1)
                *moveAway = true;
            else {
                *moveToward = true;

                //If player is close
                if (player->iy <= iy && player->iy > iy - 60 &&
                        player->ix - ix < 90 && player->ix - ix > -90) {
                    //And we are facing toward that player, throw the star
                    if ((player->ix > ix && pPlayer->isFacingRight()) ||
                        ((player->ix < ix) && !pPlayer->isFacingRight())) {
                        pPlayer->throw_star = 30;
                        playerKeys->game_turbo.fDown = false;
                    }
                }
            }
        }
    }
    //Move player relative to opponent when we are carrying a weapon like a shell or throwblock
    else if (carriedItem) {
        if (carriedItem->getMovingObjectType() == movingobject_shell || carriedItem->getMovingObjectType() == movingobject_throwblock) {
            *moveToward = true;

            //If player is close
            if (player->iy > iy - 10 && player->iy < iy + 30 &&
                    abs(player->ix - ix) < 150) {
                //And we are facing toward that player, throw the projectile
                if ((player->ix > ix && pPlayer->isFacingRight()) ||
                    ((player->ix < ix) && !pPlayer->isFacingRight())) {
                    playerKeys->game_turbo.fDown = false;
                }
            }
        }
    } else if ((gmTag && gmTag->tagged() == player) || player->isInvincible() || player->shyguy || (gmChicken && gmChicken->chicken() == pPlayer)) {
        *moveAway = true;
    } else if (pPlayer->isInvincible() || pPlayer->shyguy  || pPlayer->bobomb || (gmTag && gmTag->tagged() == pPlayer)) {
        *moveToward = true;
    } else if (player->iy >= iy && !player->isInvincible() && !player->bobomb) {
        *moveToward = true;
    } else {
        if (nearestObjects.playerdistance < 8100)	//else if player is near but higher, run away (left)
            *moveAway = true;
        else
            *moveToward = true;	//Don't just stand and do nothing
    }

    if (improvedFighting() && plainFight) {
        //FightPlayer() did the jumping
    } else if (player->iy <= iy &&					//jump if player is higher or at the same level and
            player->ix - ix < 45 &&				//player is very near
            player->ix - ix > -45) {
        //or if player is high
        playerKeys->game_jump.fDown = true;
    } else if (player->iy > iy &&			//try to down jump if player is below us
               player->ix - ix < 45 &&
               player->ix - ix > -45 && aiRandom().getBoolean()) {
        //or if player is high
        if (!pPlayer->inair) playerKeys->game_down.fDown = true;

        if (!pPlayer->superstomp.isInSuperStompState()) {
            //If the player has the tanooki or shoe, then try to super stomp on them
            if (pPlayer->tanookisuit.isOn() || pPlayer->kuriboshoe.is_on()) {
                playerKeys->game_down.fDown = true;
                playerKeys->game_jump.fPressed = true;
                if (pPlayer->tanookisuit.isOn())
                {
                    playerKeys->game_turbo.fPressed = true;
                    pPlayer->lockfire = false;
                }
            }
        }
    }
}

// Think(): Hit a ? block from below
void CPlayerAI::HitGoalBlock(COutputControl * playerKeys, short ix, short iy)
{
    CObject * block = nearestObjects.goal;
    const int blockX = block->x() + TILESIZE / 2;
    const int spotY = nearestObjects.goalSpotRow * TILESIZE + TILESIZE / 2;
    int spotCol = -1, spotRow = -1;
    const bool placed = !pPlayer->inair && ainav::PlayerSpot(ix, iy, spotCol, spotRow);
    const int blockCol = block->x() / TILESIZE;
    const int dx = ainav::HorizontalDistance(blockX - (ix + PW / 2), iy, spotY);
    //On its floor, near (3 tiles, a walk away): we see to it ourselves, not by the path (from the next
    //column over it steered us back and forth past the spot at a run)
    bool near = placed && spotRow == nearestObjects.goalSpotRow && dx >= -3 * TILESIZE && dx <= 3 * TILESIZE;
    if (near && spotCol != blockCol) {
        const ainav::Step step = ainav::NextStep(spotCol, spotRow, blockX, spotY);
        near = step.move == ainav::Move::Walk;
    }
    if (near) {
        //Line up with it and jump into it (in the air, the branch below keeps jump held, so that the
        //jump gets its full height, and keeps us under it). Not running: walking, we stop in time; and
        //braking when we'd go past it (we slow by about VELMOVINGADD a tick: v * v pixels to a stop,
        //and as far again as we go until we think again, every few ticks)
        navMove = 0;
        playerKeys->game_turbo.fDown = false;
        const float v = pPlayer->velx;
        const float stop = v * v + (v < 0.0f ? -v : v) * 4.0f;
        if (dx >= -10 && dx <= 10 && v >= -2.5f && v <= 2.5f) {
            playerKeys->game_jump.fDown = !pPlayer->lockjump;
            //(the jump at it: seen through, see Think)
            if (!pPlayer->lockjump && boxJumpBlock != block) {
                boxJumpBlock = block;
                boxJumpTick = static_cast<int>(g_sim.tick);
                boxJumpSpotRow = nearestObjects.goalSpotRow;
            }
            //(and, slowing a little, toward its middle)
            if (dx < -2 && v > -1.0f)
                playerKeys->game_left.fDown = true;
            else if (dx > 2 && v < 1.0f)
                playerKeys->game_right.fDown = true;
        } else if (dx > 0) {
            if (v > 0.0f && stop >= dx - 4)
                playerKeys->game_left.fDown = true;     //brake
            else
                playerKeys->game_right.fDown = true;
        } else {
            if (v < 0.0f && stop >= -dx - 4)
                playerKeys->game_right.fDown = true;    //brake
            else
                playerKeys->game_left.fDown = true;
        }
    } else if (pPlayer->inair && navMove == 0 && dx >= -24 && dx <= 24 && block->y() < iy) {
        //Jumping into it: keep rising, stay under it
        if (pPlayer->vely < 0.0f)
            playerKeys->game_jump.fDown = true;
        if (dx < -4)
            playerKeys->game_left.fDown = true;
        else if (dx > 4)
            playerKeys->game_right.fDown = true;
    } else if (!NavigateTo(playerKeys, blockX, spotY)) {
        //No path known: head that way
        if (dx < 0)
            playerKeys->game_left.fDown = true;
        else
            playerKeys->game_right.fDown = true;
    }
}

// Think(): Go for the goal
void CPlayerAI::GoForGoal(COutputControl * playerKeys, short ix, short iy, MO_CarriedObject * carriedItem)
{
    CObject * goal = nearestObjects.goal;
    int goalX = goal->x() + goal->w() / 2;
    int goalY = goal->y() + goal->h() / 2;
    // An item: where it will be (a feather sways, a star slides)
    int leftX = goal->x();
    if (improved() && nearestObjects.goalValue >= 0) {
        ItemAimPoint(goal, goalX, goalY);
        leftX = goalX - goal->w() / 2;
    }
    // (the wrap as the scan found it, unless aiming ahead took us across the middle)
    bool wrap = nearestObjects.goalwrap;
    if (leftX != goal->x()) {
        const int d = leftX - ix;
        wrap = (d > App::screenWidth / 2 || d < -App::screenWidth / 2) && ainav::CanCrossEdge(iy, goalY);
    }

    //(the path to it. The item modes too, but only where going straight at it can't work: higher
    //than a jump, a wall between, below and off to the side; an item a jump up is jumped at)
    const bool pathed = improvedFighting() ? NeedsPath(goalX, goalY) : smarterItems() && NeedsPathToItem(goalX, goalY);
    if ((improvedFighting() || smarterItems()) && (pathed || (pPlayer->inair && navMove != 0)) && NavigateTo(playerKeys, goalX, goalY)) {
        //Following the path to it
    } else {
        //(not following a path: on the ground, the last path's move is forgotten, or the next jump
        //(any jump) would carry it out again: a hop on the spot over and over)
        if (smarterItems() && !pPlayer->inair)
            navMove = 0;
        if ((leftX > ix && wrap) || (leftX < ix && !wrap))
            playerKeys->game_left.fDown = true;
        else
            playerKeys->game_right.fDown = true;
    }
    // Under it: jump up to it (an item rising out of its block can't be taken yet, and a feather
    // up high comes down to us: no point jumping at those); over it: drop down to it
    const bool notYet = improved() && nearestObjects.goalValue >= 0 &&
        (goal->GetState() == 0 || (dynamic_cast<PU_FeatherPowerup*>(goal) && goal->y() < iy - 100));
    if (goal->y() <= iy && leftX - ix < 45 && leftX - ix > -45) {
        if (!notYet)
            playerKeys->game_jump.fDown = true;
    } else if (goal->y() > iy && leftX - ix < 45 && leftX - ix > -45) {
        if (!pPlayer->inair) playerKeys->game_down.fDown = true;
    }

    if (dynamic_cast<CO_Egg*>(goal))
        playerKeys->game_turbo.fDown = true;
    else if (dynamic_cast<CO_Star*>(goal) && canTakeStar())
        playerKeys->game_turbo.fDown = true;
    else if (dynamic_cast<CO_Flag*>(goal))
        playerKeys->game_turbo.fDown = true;

    //Drop current item if we're going after another carried item
    if (carriedItem) {
        if (auto* movingobject = dynamic_cast<IO_MovingObject*>(goal)) {
            MovingObjectType goalobjecttype = movingobject->getMovingObjectType();
            if (goalobjecttype == movingobject_egg || goalobjecttype == movingobject_flag ||
                    goalobjecttype == movingobject_star || goalobjecttype == movingobject_phantokey) {
                MovingObjectType carriedobjecttype = carriedItem->getMovingObjectType();

                //If we are holding something that isn't a mode goal object, then drop it
                if (carriedobjecttype != movingobject_egg && carriedobjecttype != movingobject_flag &&
                        carriedobjecttype != movingobject_star && carriedobjecttype != movingobject_phantokey) {
                    playerKeys->game_turbo.fDown = false;
                }
            }
        }
    }

    //Open treasure chests in bonus houses in world mode
    if (dynamic_cast<MO_BonusHouseChest*>(goal))
        playerKeys->game_turbo.fPressed = true;
}

// Think(): Evade the threat
void CPlayerAI::EvadeThreat(COutputControl * playerKeys, short ix, short iy)
{
    CObject * threat = nearestObjects.threat;

    //(safer: looking ahead. How the threat moves (since the last think: a fire bar's turn, a Bullet Bill's
    //flight), and where each choice of buttons takes us (the moves of PlayerMovement, walls, floors):
    //the choice that keeps furthest from it over the next TRACK_TICKS ticks. What lands in lava or on
    //spikes is put right after (AvoidDeadlyLanding))
    if (newest() && !pPlayer->flying) {
        const float tx = static_cast<float>(threat->x() + threat->w() / 2), ty = static_cast<float>(threat->y() + threat->h() / 2);
        float tvx = 0.0f, tvy = 0.0f;
        const int now = static_cast<int>(g_sim.tick);
        if (lastThreatObject == threat && lastThreatSeen >= 0 && now > lastThreatSeen && now - lastThreatSeen <= 8) {
            tvx = (tx - lastThreatX) / static_cast<float>(now - lastThreatSeen);
            tvy = (ty - lastThreatY) / static_cast<float>(now - lastThreatSeen);
            //(across the screen's edge: not a move)
            if (std::fabs(tvx) > 32.0f)
                tvx = 0.0f;
        }
        lastThreatObject = threat;
        lastThreatX = tx;
        lastThreatY = ty;
        lastThreatSeen = now;

        //Every hazard near us, not only the nearest (dodging one into another was most of the deaths
        //while evading): the map's hazards (fire bars, rotodiscs, the cannons' Bullet Bills: the
        //second container), each moving as it did since we last saw it
        struct Danger {
            float x, y, vx, vy, reach;
        };
        std::vector<Danger> dangers;
        dangers.push_back({tx, ty, tvx, tvy, static_cast<float>(threat->w() + PW) * 0.5f + 6.0f});
        std::vector<SeenHazard> seen;
        const float px = static_cast<float>(pPlayer->ix + PW / 2), py = static_cast<float>(pPlayer->iy + PH / 2);
        for (const std::unique_ptr<CObject>& obj : g_sim.objectcontainer[1].list()) {
            if (!obj || obj.get() == threat || obj->isDead())
                continue;
            const float ox = static_cast<float>(obj->x() + obj->w() / 2), oy = static_cast<float>(obj->y() + obj->h() / 2);
            float dx = ox - px;
            if (dx > App::screenWidth / 2)
                dx -= static_cast<float>(App::screenWidth);
            else if (dx < -App::screenWidth / 2)
                dx += static_cast<float>(App::screenWidth);
            const float dy = oy - py;
            if (dx * dx + dy * dy > 200.0f * 200.0f)
                continue;
            float ovx = 0.0f, ovy = 0.0f;
            for (const SeenHazard& h : seenHazards) {
                if (h.id == obj->networkId() && now > h.tick && now - h.tick <= 8) {
                    ovx = (ox - h.x) / static_cast<float>(now - h.tick);
                    ovy = (oy - h.y) / static_cast<float>(now - h.tick);
                    if (std::fabs(ovx) > 32.0f)
                        ovx = 0.0f;
                    break;
                }
            }
            seen.push_back({obj->networkId(), ox, oy, now});
            dangers.push_back({ox, oy, ovx, ovy, static_cast<float>(obj->w() + PW) * 0.5f + 6.0f});
        }
        seenHazards.assign(seen.begin(), seen.end());

        const LandingState state {static_cast<float>(pPlayer->ix), static_cast<float>(pPlayer->iy), pPlayer->velx, pPlayer->vely,
                                 pPlayer->inair, &g_map->platforms, false, false};
        const bool canJump = !pPlayer->lockjump && !pPlayer->inair;
        struct Choice { int dir; bool jump; };
        const Choice choices[] = {{0, false}, {-1, false}, {1, false}, {0, true}, {-1, true}, {1, true}};
        float best = -1.0f;
        Choice chosen {0, false};
        for (const Choice& ch : choices) {
            if (ch.jump && !canJump)
                continue;
            Track track;
            predictLanding(state, ch.dir, ch.jump, canJump, &track);
            //(the closest it comes, the early ticks counting most: a hit soon can't be dodged later)
            float worst = 1.0e9f;
            for (int k = 0; k < TRACK_TICKS; k++) {
                for (const Danger& z : dangers) {
                    float dx = track.x[k] + PW * 0.5f - (z.x + z.vx * static_cast<float>(k + 1));
                    if (dx > App::screenWidth / 2)
                        dx -= static_cast<float>(App::screenWidth);
                    else if (dx < -App::screenWidth / 2)
                        dx += static_cast<float>(App::screenWidth);
                    const float dy = track.y[k] + PH * 0.5f - (z.y + z.vy * static_cast<float>(k + 1));
                    const float d = std::sqrt(dx * dx + dy * dy) - z.reach;
                    worst = std::min(worst, d + static_cast<float>(k) * 0.75f);
                }
            }
            if (worst > best) {
                best = worst;
                chosen = ch;
            }
        }
        playerKeys->game_turbo.fDown = true;
        playerKeys->game_left.fDown = chosen.dir < 0;
        playerKeys->game_right.fDown = chosen.dir > 0;
        playerKeys->game_jump.fDown = chosen.jump || (pPlayer->inair && pPlayer->vely < 0.0f && chosen.dir != 0);
        playerKeys->game_down.fDown = false;
        return;
    }

    //If threat, always use turbo
    playerKeys->game_turbo.fDown = true;

    if ((threat->x() > ix && nearestObjects.threatwrap) || (threat->x() < ix && !nearestObjects.threatwrap))
        playerKeys->game_right.fDown = true;
    else
        playerKeys->game_left.fDown = true;

    if (threat->y() <= iy && threat->x() - ix < 60 && threat->x() - ix > -60) {
        if (!pPlayer->inair) playerKeys->game_down.fDown = true;
    } else if (threat->y() > iy && threat->x() - ix < 60 && threat->x() - ix > -60) {
        playerKeys->game_jump.fDown = true;
    }
}

// Think(): Tag the teammate
void CPlayerAI::TagTeammate(COutputControl * playerKeys, short ix, short iy)
{
    CPlayer * teammate = nearestObjects.teammate;

    if ((teammate->ix > ix && nearestObjects.teammatewrap) || (teammate->ix < ix && !nearestObjects.teammatewrap))
        playerKeys->game_left.fDown = true;
    else
        playerKeys->game_right.fDown = true;

    if (teammate->iy <= iy && teammate->ix - ix < 45 && teammate->ix - ix > -45) {
        playerKeys->game_jump.fDown = true;
    } else if (teammate->iy > iy && teammate->ix - ix < 45 && teammate->ix - ix > -45) {
        if (!pPlayer->inair) playerKeys->game_down.fDown = true;
    }
}

// Think(): Stomp something (goomba, koopa, cheep cheep)
void CPlayerAI::StompEnemy(COutputControl * playerKeys, short ix, short iy, MO_CarriedObject * carriedItem)
{
    CObject * stomp = nearestObjects.stomp;
    bool * moveToward;
    bool * moveAway;

    if ((stomp->x() > ix && nearestObjects.stompwrap) || (stomp->x() < ix && !nearestObjects.stompwrap)) {
        moveToward = &playerKeys->game_left.fDown;
        moveAway = &playerKeys->game_right.fDown;
    } else {
        moveToward = &playerKeys->game_right.fDown;
        moveAway = &playerKeys->game_left.fDown;
    }

    if (stomp->y() > iy + PH || pPlayer->shyguy || pPlayer->isInvincible() ||
            (carriedItem && (carriedItem->getMovingObjectType() == movingobject_shell || carriedItem->getMovingObjectType() == movingobject_throwblock))) {
        //if true stomp target is lower or at the same level, run toward
        *moveToward = true;
    } else {
        if (nearestObjects.stompdistance < 8100)
            *moveAway = true;
        else
            *moveToward = true;
    }

    if (stomp->y() <= iy + PH && nearestObjects.stompdistance < 2025) {
        playerKeys->game_jump.fDown = true;
    } else if (stomp->y() > iy + PH && nearestObjects.stompdistance < 2025) {
        if (!pPlayer->inair) playerKeys->game_down.fDown = true;

        if (!pPlayer->superstomp.isInSuperStompState()) {
            //If the player has the tanooki or shoe, then try to super stomp on them
            if (pPlayer->tanookisuit.isOn() || pPlayer->kuriboshoe.is_on()) {
                playerKeys->game_down.fDown = true;
                playerKeys->game_jump.fPressed = true;
                if (pPlayer->tanookisuit.isOn())
                {
                    playerKeys->game_turbo.fPressed = true;
                    pPlayer->lockfire = false;
                }
            }
        }
    }
}

// Stomp an opponent and avoid being stomped (both just need the higher feet when the players meet).
// We aim where the opponent will be in a few frames, get above opponents next to us by jumping,
// steer onto opponents below us while we fall, and stay out from under opponents above us.
void CPlayerAI::FightPlayer(COutputControl * playerKeys, CPlayer * player, bool wrap)
{
    // Horizontal distance, the short way around the screen
    int dx = player->ix - pPlayer->ix;
    if (wrap)
        dx += dx > 0 ? -App::screenWidth : App::screenWidth;
    const int lead = static_cast<int>(player->velx * LEAD_FRAMES);    // where the opponent will be in ~6 frames
    const int aimDx = dx + lead;
    const int dy = player->iy - pPlayer->iy;                   // > 0: the opponent is lower

    bool& left = playerKeys->game_left.fDown;
    bool& right = playerKeys->game_right.fDown;
    auto toward = [&](int d) { if (d < 0) left = true; else if (d > 0) right = true; };
    auto away = [&](int d) {
        // Away from them; straight above or below us, toward the side with more room
        int dir = d < 0 ? 1 : d > 0 ? -1 : 0;
        const int runRight = ainav::FreeRun(pPlayer->ix, pPlayer->iy, 1);
        const int runLeft = ainav::FreeRun(pPlayer->ix, pPlayer->iy, -1);
        if (dir == 0 || (dir > 0 ? runRight : runLeft) == 0)
            dir = runRight >= runLeft ? 1 : -1;
        if (dir > 0)
            right = true;
        else
            left = true;
    };

    // A tanooki statue or a shielded opponent can't be hurt, and a statue lands as a super stomp:
    // keep away until it's over
    if (player->IsTanookiStatue() || player->isShielded()) {
        away(dx);
        return;
    }

    if (dy < -12) {
        // The opponent is above us
        if (abs(dx) < UNDER_FEET && player->vely >= 0.0f) {
            away(dx);                                          // don't stand under falling feet
        } else if (abs(dx) < WAIT_RANGE && dy > -100 && !pPlayer->inair && player->vely < 0.0f) {
            away(dx);                                          // they're jumping right next to us: wait it out
        } else {
            toward(aimDx);
            // Climb toward them when they're not over us
            if (abs(dx) >= UNDER_FEET && !pPlayer->inair && dy > -150)
                playerKeys->game_jump.fDown = true;
        }
        // Keep jumping up if we're already above their feet level on the way up
        if (pPlayer->inair && pPlayer->vely < 0.0f && abs(dx) >= 56)
            playerKeys->game_jump.fDown = true;
    } else if (dy > 12) {
        // The opponent is below us: get over them and come down
        if (pPlayer->inair) {
            if (abs(aimDx) > 4)
                toward(aimDx);
            // Right above them with the tanooki suit or the shoe: super stomp
            if (abs(aimDx) < 24 && !pPlayer->superstomp.isInSuperStompState() &&
                    (pPlayer->tanookisuit.isOn() || pPlayer->kuriboshoe.is_on())) {
                playerKeys->game_down.fDown = true;
                playerKeys->game_jump.fPressed = true;
                if (pPlayer->tanookisuit.isOn()) {
                    playerKeys->game_turbo.fPressed = true;
                    pPlayer->lockfire = false;
                }
            }
        } else {
            toward(aimDx);
            if (abs(aimDx) < 24)
                playerKeys->game_down.fDown = true;           // drop through a platform onto them
            else if (abs(dx) < HOP_RANGE)
                playerKeys->game_jump.fDown = true;           // hop so we come down on them, not walk into them
        }
    } else {
        // Same level: jump to get above them, then come down on them
        toward(aimDx);
        if (!pPlayer->inair && abs(dx) < SAME_LEVEL_JUMP)
            playerKeys->game_jump.fDown = true;
        else if (pPlayer->inair && pPlayer->vely < 0.0f)
            playerKeys->game_jump.fDown = true;               // full height
    }
}

// Keep the CPU from getting stuck: it hops over low obstacles right away, and after 3 turns of
// pushing without moving it jumps and turns around for a while. This runs every turn, whatever
// the CPU was doing.
void CPlayerAI::Stabilize(COutputControl * playerKeys)
{
    bool& left = playerKeys->game_left.fDown;
    bool& right = playerKeys->game_right.fDown;
    int dir = left == right ? 0 : left ? -1 : 1;

    if (unstickTimer > 0) {
        unstickTimer--;
        dir = unstickDir;
        // Still against something: hop
        if (!pPlayer->inair && pPlayer->ix == lastIx)
            playerKeys->game_jump.fDown = !pPlayer->lockjump;
    } else {
        // A low obstacle right in front of us (one tile, free above it): hop over it now (jumping
        // needs a fresh press of the button)
        if (dir != 0 && !pPlayer->inair && ainav::FreeRun(pPlayer->ix, pPlayer->iy, dir, 1) == 0 &&
                ainav::FreeRun(pPlayer->ix, pPlayer->iy - TILESIZE, dir, 1) > 0)
            playerKeys->game_jump.fDown = !pPlayer->lockjump;

        const bool pushing = dir != 0 && !pPlayer->inair && pPlayer->ix == lastIx && !pPlayer->isFrozen();
        stuckThinks = pushing ? static_cast<short>(stuckThinks + 1) : 0;
        if (stuckThinks >= 3) {
            stuckThinks = 0;
            navMove = 0;
            // Turn around (if there's room behind us) and jump: that clears most things
            const int back = ainav::FreeRun(pPlayer->ix, pPlayer->iy, -dir);
            unstickDir = static_cast<short>(back > 0 ? -dir : dir);
            unstickTimer = 6;
            playerKeys->game_jump.fDown = !pPlayer->lockjump;
            dir = unstickDir;
        }
    }

    left = dir < 0;
    right = dir > 0;
    lastIx = pPlayer->ix;
}

// Is an opponent about to land on us (they're above us, close, and on the way down)?
bool CPlayerAI::AboutToBeStomped() const
{
    for (const CPlayer* other : g_sim.players) {
        if (!other || other == pPlayer || !other->isready() || other->getTeamID() == pPlayer->getTeamID())
            continue;
        const int dx = ainav::HorizontalDistance(other->ix - pPlayer->ix, other->iy, pPlayer->iy);
        const int dy = other->iy - pPlayer->iy;   // < 0: above us
        if (dx > -40 && dx < 40 && dy < -8 && dy > -96 && other->vely > -1.0f)
            return true;
    }
    return false;
}
