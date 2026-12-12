#include "ai.h"

#include "AINav.h"
#include "CmdArgs.h"
#include "DebugProfile.h"

#include "GameValues.h"
#include "movingplatform.h"
#include "IO_Block.h"
#include "SimulationState.h"
#include "gamemodes/Star.h"

#include "objects/moving/MO_Yoshi.h"

#include "objects/carriable/CO_Bomb.h"
#include "objects/carriable/CO_Egg.h"
#include "objects/carriable/CO_Star.h"

#include "AIInternal.h"

#include <algorithm>
#include <memory>
#include <cstdio>
#include <cstdlib> // abs()

namespace {
RandomNumberGenerator* g_aiRandom = nullptr;
}  // namespace

RandomNumberGenerator& aiRandom()
{
    return g_aiRandom ? *g_aiRandom : RandomNumberGenerator::gameplay();
}

void CPlayerAI::useRandom(RandomNumberGenerator* rng)
{
    g_aiRandom = rng;
}

bool CPlayerAI::canTakeStar() const
{
    return pPlayer->throw_star == 0 && g_sim.tick >= starThrowUntil;
}

// see docs/development/HowAIWorks.txt for more information

// The improved behaviour is on unless an AI comparison asked for the original logic for this player
bool CPlayerAI::improved() const
{
    return !(cmd::g_autotest.aiLegacyMask & (1 << pPlayer->globalID));
}

// The newest behaviour: on unless an AI comparison asked for the one before it (--at-ai-plain)
bool CPlayerAI::smarter() const
{
    return improved() && !(cmd::g_autotest.aiPlainMask & (1 << pPlayer->globalID));
}

// The safety changes (the cannons' Bullet Bills seen as threats; the careful landing prediction): on
// unless an AI comparison leaves them out for this player (--at-ai-safe-off)
bool CPlayerAI::newest() const
{
    //(the fighting modes: in Coins it fought better but took fewer coins, holding back from them)
    return safer() && improvedFighting() && !(cmd::g_autotest.aiNewOffMask & (1 << pPlayer->globalID));
}

bool CPlayerAI::safer() const
{
    return smarter() && !(cmd::g_autotest.aiSafeOffMask & (1 << pPlayer->globalID));
}

// The item modes where the items stay put (coins, eggs, flags, cards, Frenzy's boxes): choosing one by
// the way there, following that way, and taking one we pass on the way won AI comparisons. Where they
// move about (Stomp's enemies, Greed's dropped coins, a carried star) or the goal is an area to hold
// (Domination), a way worked out to where they were lost: those keep going straight at them
bool CPlayerAI::smarterItems() const
{
    if (!smarter())
        return false;
    switch (game_values.gamemode->gamemode) {
        case game_mode_coins:
        case game_mode_eggs:
        case game_mode_ctf:
        case game_mode_frenzy:
        case game_mode_health:
        case game_mode_collection:
            return true;
        default:
            return false;
    }
}

// The stomp fighting and path following help in the modes that are about knocking out the
// others or getting somewhere; in the item modes (coins, eggs, flags, stars...) they made the
// CPU worse in AI comparisons, so those keep the original behaviour.
bool CPlayerAI::improvedFighting() const
{
    if (!improved())
        return false;
    switch (game_values.gamemode->gamemode) {
        case game_mode_classic:
        case game_mode_frag:
        case game_mode_timelimit:
        case game_mode_jail:
        case game_mode_chicken:
        case game_mode_tag:
        case game_mode_koth:
        case game_mode_race:
        case game_mode_owned:
        case game_mode_frenzy:
        case game_mode_survival:
        case game_mode_chase:
        case game_mode_shyguytag:
        case game_mode_mapmaker:
            return true;
        default:
            return false;
    }
}

CPlayerAI::CPlayerAI()
{
    currentAttentionObject.iID = -1;
    currentAttentionObject.iType = 0;
    currentAttentionObject.iTimer = 0;
}

CPlayerAI::~CPlayerAI()
{
    std::map<int, AttentionObject*>::iterator itr = attentionObjects.begin(), lim = attentionObjects.end();
    while (itr != lim) {
        delete (itr->second);
        itr++;
    }

    attentionObjects.clear();
}

//Setup AI so that it can ignore or pay attention to some objects
void CPlayerAI::Init()
{
    //Scan yoshi's egg mode objects to make sure that we ignore eggs without matching yoshis
    if (game_values.gamemode->gamemode == game_mode_eggs) {
        bool fYoshi[4] = {false, false, false, false};

        //Scan Yoshis to see which ones are present
        for (const std::unique_ptr<CObject>& obj : g_sim.objectcontainer[1].list()) {
            if (auto* yoshi = dynamic_cast<MO_Yoshi*>(obj.get())) {
                fYoshi[yoshi->getColor()] = true;
            }
        }

        //Now scan eggs and ignore any egg that doesn't have a yoshi
        for (const std::unique_ptr<CObject>& obj : g_sim.objectcontainer[1].list()) {
            if (auto* egg = dynamic_cast<CO_Egg*>(obj.get())) {
                if (!fYoshi[egg->getColor()]) {
                    AttentionObject * ao = new AttentionObject();
                    ao->iID = egg->networkId();
                    ao->iType = 1;     //Ignore this object
                    ao->iTimer = 0;		//Ignore it forever

                    attentionObjects[ao->iID] = ao;
                }
            }
        }
    }
}

void CPlayerAI::Think(COutputControl * playerKeys)
{
    prof::Scope profile(prof::Section::Ai);
    short iDecisionPercentage[5] = {25, 35, 50, 75, 100};

    //Clear out the old input settings
    playerKeys->game_left.fDown = false;
    playerKeys->game_right.fDown = false;

    //A percentage of the time the cpu will do nothing based on the difficulty level (not in the
    //middle of a running jump: half done, it would only bump its head on the ledge; nor of a jump
    //into a pipe's side: it lets go of jump at the right height)
    const bool committed = (navMove == static_cast<short>(ainav::Move::RunJump) || navMove == static_cast<short>(ainav::Move::WarpSide)) && navActive;
    if (aiRandom().getBoolean(100, iDecisionPercentage[game_values.cpudifficulty]) && pPlayer->isready() && !committed)
        return;

    playerKeys->game_jump.fDown = false;
    playerKeys->game_down.fDown = false;
    playerKeys->game_turbo.fDown = false;
    playerKeys->game_powerup.fDown = false;

    if (pPlayer->isdead() || pPlayer->isspawning())
        return;

    int warpedCols = (pPlayer->ix + PW / 2) / TILESIZE - navLastCol;
    warpedCols = warpedCols < 0 ? -warpedCols : warpedCols;
    warpedCols = std::min(warpedCols, MAPWIDTH - warpedCols);
    if (navMove == static_cast<short>(ainav::Move::WarpSide) && (pPlayer->iswarping() || warpedCols > 2)) {
        // Through the pipe we jumped at (we don't think in it: out of it, somewhere else): done
        // with that move
        if (cmd::g_autotest.aiBench) {
            aibench::warpJumps[0]++;
            aibench::warpJumps[1]++;
        }
        navMove = 0;
    }

    navActive = false;

    /***************************************************
    * 1. Figure out what objects are nearest to us
    ***************************************************/
    GetNearestObjects();
    if (cmd::g_autotest.aiBench && pPlayer->globalID >= 0 && pPlayer->globalID < 4) {
        int kind = -1;
        if (CObject* t = nearestObjects.threat) {
            kind = t->getObjectType();
            if (kind == object_moving)
                kind = 100 + static_cast<int>(static_cast<IO_MovingObject*>(t)->getMovingObjectType());
        }
        aibench::lastThreat[pPlayer->globalID] = kind;
        aibench::lastThreatTick[pPlayer->globalID] = static_cast<int>(g_sim.tick);
    }

    short iTenSeconds = 15 * iDecisionPercentage[game_values.cpudifficulty] / 10;

    //If there is a goal, then make sure we aren't paying attention to it for too long
    if (nearestObjects.goal) {
        if (currentAttentionObject.iID == nearestObjects.goal->networkId()) {
            //If we have been paying attention to this goal for too long, then start ignoring it
            if (++currentAttentionObject.iTimer > iTenSeconds) {
                AttentionObject * ao = new AttentionObject();
                ao->iID = currentAttentionObject.iID;
                ao->iType = 1;     //Ignore this object
                ao->iTimer = iTenSeconds;

                attentionObjects[ao->iID] = ao;
            }
        } else {
            currentAttentionObject.iID = nearestObjects.goal->networkId();
            currentAttentionObject.iTimer = 0;
        }
    } else {
        currentAttentionObject.iID = -1;
    }

    //Expire attention objects
    std::vector<int> toDelete;
    std::map<int, AttentionObject*>::iterator itr = attentionObjects.begin(), lim = attentionObjects.end();
    while (itr != lim) {
        if (itr->second->iTimer > 0) {
            if (--(itr->second->iTimer) == 0) {
                toDelete.push_back(itr->first);
            }
        }

        ++itr;
    }

    for (std::vector<int>::iterator tdIt = toDelete.begin(); tdIt != toDelete.end(); ++tdIt) {
        // perform the actual disposal and removal
        std::map<int, AttentionObject*>::iterator deadObjIt = attentionObjects.find(*tdIt);

        delete deadObjIt->second;

        attentionObjects.erase(deadObjIt);
    }

    short iStoredPowerup = game_values.gamepowerups[pPlayer->globalID];
    MO_CarriedObject * carriedItem = pPlayer->carriedItem;
    short ix = pPlayer->ix;
    short iy = pPlayer->iy;
    short iTeamID = pPlayer->teamID;

    /***************************************************
    * 2. Figure out priority of actions
    ***************************************************/

    Action actionType = ACTION_FIGHT;
    struct SaveAction {
        const Action& from;
        int& to;
        ~SaveAction() { to = static_cast<int>(from); }
    } saveAction {actionType, lastAction};
    struct SaveBench {
        const Action& from;
        int player;
        ~SaveBench() { if (player >= 0 && player < 4) aibench::lastActionOf[player] = static_cast<int>(from); }
    } saveBench {actionType, pPlayer->globalID};
    //A jump at a ? block under way: how it went (it gave its power-up: hit; we're down again: missed),
    //and until then, kept at (unless something to evade): its block the goal still
    if (boxJumpBlock) {
        IO_Block* block = static_cast<IO_Block*>(boxJumpBlock);
        const int since = static_cast<int>(g_sim.tick) - boxJumpTick;
        if (block->GetState() != 0) {
            aibench::boxJumps[0] += cmd::g_autotest.aiBench ? 1 : 0;
            boxJumpBlock = nullptr;
        } else if ((!pPlayer->inair && since > 6) || since > 90) {
            aibench::boxJumps[1] += cmd::g_autotest.aiBench ? 1 : 0;
            boxJumpBlock = nullptr;
        }
    }
    const bool boxJumpOn = boxJumpBlock && newest() && pPlayer->inair;
    if (nearestObjects.threat && nearestObjects.threatdistance < 14400 && !pPlayer->isInvincible()) {
        actionType = ACTION_EVADE;
    } else if (boxJumpOn) {
        nearestObjects.goal = boxJumpBlock;
        nearestObjects.goalIsBlock = true;
        nearestObjects.goalSpotRow = boxJumpSpotRow;
        actionType = ACTION_GOAL;
    } else if (nearestObjects.stomp && nearestObjects.stompdistance < 14400) {
        actionType = ACTION_STOMP;
    } else if (nearestObjects.goal && nearestObjects.teammate) {
        if (nearestObjects.goaldistance < nearestObjects.teammatedistance)
            actionType = ACTION_GOAL;
        else
            actionType = ACTION_TEAMMATE;
    } else if (nearestObjects.teammate) {
        actionType = ACTION_TEAMMATE;
    } else if (nearestObjects.goal) {
        if (nearestObjects.playerdistance < 8100)
            actionType = ACTION_FIGHT;
        else
            actionType = ACTION_GOAL;

        if (improved() && nearestObjects.goalValue >= 0 && nearestObjects.player) {
            // An item: what we have and what it gives decide. With a star or as a bob-omb we're the
            // danger: after them (an item can wait). Unarmed, a strong item (a star, a weapon) is
            // worth getting first unless they're right on us; a weak one not if they're close.
            const bool strong = pPlayer->isInvincible() || pPlayer->bobomb;
            const int value = nearestObjects.goalValue;
            if (strong)
                actionType = ACTION_FIGHT;
            else if (value >= 60 && pPlayer->powerup < PowerFire && !strong && nearestObjects.playerdistance >= 48 * 48 &&
                     nearestObjects.goaldistance < nearestObjects.playerdistance * 4)
                actionType = ACTION_GOAL;
            else if (value < 30 && nearestObjects.playerdistance < 120 * 120)
                actionType = ACTION_FIGHT;
        }
        // A ? block close by: one jump from under it gives a power-up, so the others nearby don't keep
        // us from it (on a small map someone is always within reach, and the box waited). Not when
        // we're the danger (a star, a bob-omb) or one is right on us
        if (smarter() && nearestObjects.goalIsBlock && nearestObjects.player && !pPlayer->isInvincible() && !pPlayer->bobomb &&
                nearestObjects.playerdistance >= 32 * 32 &&
                (nearestObjects.goaldistance <= nearestObjects.playerdistance || nearestObjects.goaldistance < 96 * 96 * 9 / 16))
            actionType = ACTION_GOAL;
    } else {
        actionType = ACTION_FIGHT;
    }

    /***************************************************
    * 3. Deal with closest item
    ***************************************************/
    //return if no players, goals, or threats available
    if (((actionType != ACTION_FIGHT) || nearestObjects.player) && (actionType != ACTION_GOAL || nearestObjects.goal) && ((actionType != ACTION_EVADE) || nearestObjects.threat) &&
            ((actionType != ACTION_TEAMMATE) || nearestObjects.teammate) && ((actionType != ACTION_STOMP) || nearestObjects.stomp) && (iFallDanger == 0)) {
        //Use turbo
        if (pPlayer->bobomb) {
            if (nearestObjects.playerdistance <= 4096 || nearestObjects.stompdistance <= 4096 || nearestObjects.threatdistance <= 4096)
                playerKeys->game_turbo.fDown = true;
        } else {
            if (pPlayer->powerup == PowerNone || !aiRandom().getBoolean(20))
                playerKeys->game_turbo.fDown = true;

            if (carriedItem) {
                //Hold important mode goal objects (we'll drop the star later if it is a bad star)
                MovingObjectType carriedobjecttype = carriedItem->getMovingObjectType();
                if ((carriedobjecttype == movingobject_egg) || (carriedobjecttype == movingobject_flag) ||
                        (carriedobjecttype == movingobject_star) || (carriedobjecttype == movingobject_phantokey)) {
                    playerKeys->game_turbo.fDown = true;
                }
            }
        }

        if (actionType == ACTION_FIGHT) {
            ChaseNearestPlayer(playerKeys, ix, iy, carriedItem);
        } else if (actionType == ACTION_GOAL && nearestObjects.goalIsBlock) {
            HitGoalBlock(playerKeys, ix, iy);
        } else if (actionType == ACTION_GOAL) {
            GoForGoal(playerKeys, ix, iy, carriedItem);
        } else if (actionType == ACTION_EVADE) {
            EvadeThreat(playerKeys, ix, iy);
        } else if (actionType == ACTION_TEAMMATE) {
            TagTeammate(playerKeys, ix, iy);
        } else if (actionType == ACTION_STOMP) {
            StompEnemy(playerKeys, ix, iy, carriedItem);
        }
    }

    if (improved())
        AimWeapon(playerKeys, actionType);

    //Jump if trying to move left/right and x velocity is zero
    // On the way up a jump onto a higher spot of our path: keep to it until the top (steering after
    // something else now drops us back where we jumped from); after, whatever is best. Onto a moving
    // platform: all the way
    if (improved() && !navActive && pPlayer->inair && (navMove == static_cast<short>(ainav::Move::Board) ||
        (pPlayer->vely < 0.0f && navRow < navLastRow &&
         (navMove == static_cast<short>(ainav::Move::Jump) || navMove == static_cast<short>(ainav::Move::RunJump))))) {
        playerKeys->game_left.fDown = false;
        playerKeys->game_right.fDown = false;
        NavigateTo(playerKeys, 0, 0);
    }

    if (!navActive && (playerKeys->game_left.fDown || playerKeys->game_right.fDown) && pPlayer->velx == 0.0f)
        playerKeys->game_jump.fDown = true;

    //Pick up throwable blocks from below
    if (playerKeys->game_turbo.fDown && !carriedItem && !pPlayer->inair)
        playerKeys->game_turbo.fPressed = true;

    //Stay inside tanooki statue (the improved CPU decides that in UseMovementItems())
    if (!improved() && pPlayer->tanookisuit.isOn() && pPlayer->tanookisuit.isStatue())
        playerKeys->game_down.fDown = true;

    //"Star Mode" specific stuff
    //Drop the star if we're not it
    if (game_values.gamemode->gamemode == game_mode_star) {
        CGM_Star * starmode = static_cast<CGM_Star*>(game_values.gamemode);

        if (carriedItem && carriedItem->getMovingObjectType() == movingobject_star && (static_cast<CO_Star*>(carriedItem))->getType() == 0 && !starmode->isplayerstar(pPlayer))
            playerKeys->game_turbo.fDown = false;
        else if (starmode->isplayerstar(pPlayer) && canTakeStar())
            playerKeys->game_turbo.fDown = true;
    }

    if (carriedItem) {
        MovingObjectType carriedobjecttype = carriedItem->getMovingObjectType();

        //"Phanto Mode" specific stuff
        if (game_values.gamemode->gamemode == game_mode_chase) {
            //Ignore the key if a phanto is really close
            if (nearestObjects.threat && nearestObjects.threat->getObjectType() == object_phanto && nearestObjects.threatdistance < 4096 && !pPlayer->isInvincible()) {
                playerKeys->game_turbo.fDown = false;

                //Ignore the key for a little while
                if (attentionObjects.find(carriedItem->networkId()) != attentionObjects.end()) {
                    AttentionObject * ao = attentionObjects[carriedItem->networkId()];
                    ao->iType = 1;
                    ao->iTimer = iDecisionPercentage[game_values.cpudifficulty] / 3;
                } else {
                    AttentionObject * ao = new AttentionObject();
                    ao->iID = carriedItem->networkId();
                    ao->iType = 1;
                    ao->iTimer = iDecisionPercentage[game_values.cpudifficulty] / 3;
                    attentionObjects[ao->iID] = ao;
                }
            }
        }
        //If we are holding something that we are ignoring, drop it
        else if (attentionObjects.find(carriedItem->networkId()) != attentionObjects.end()) {
            playerKeys->game_turbo.fDown = false;
        }

        //Drop live bombs if they are not yours
        if (auto* bomb = dynamic_cast<CO_Bomb*>(carriedItem)) {
            if (bomb->iTeamID != pPlayer->teamID)
                playerKeys->game_turbo.fDown = false;
        } else if (carriedobjecttype == movingobject_carried || carriedobjecttype == movingobject_throwbox) { //Drop springs,spikes,shoes
            playerKeys->game_turbo.fDown = false;
        }
    }

    if (improved())
        Stabilize(playerKeys);

    /***************************************************
    * 4. Deal with falling onto spikes (this needs to be improved)
    ***************************************************/

    //Make sure we don't jump over something that could kill us, or up into it
    //(the columns under the player; its position is not wrapped around the screen edges yet when
    //it was pushed after its last move)
    short iDeathX1;
    short iDeathX2;
    if (ix < 0 && ix / TILESIZE < 0)
        iDeathX1 = (ix + App::screenWidth) / TILESIZE;
    else if (ix >= App::screenWidth)
        iDeathX1 = (ix - App::screenWidth) / TILESIZE;
    else
        iDeathX1 = ix / TILESIZE;

    if (ix + PW >= App::screenWidth)
        iDeathX2 = (ix + PW - App::screenWidth) / TILESIZE;
    else if (ix + PW < 0 && (ix + PW) / TILESIZE < 0)
        iDeathX2 = (ix + PW + App::screenWidth) / TILESIZE;
    else
        iDeathX2 = (ix + PW) / TILESIZE;

    // Coming down onto a moving platform: whatever is under us now, it will be there
    if (improved() && pPlayer->inair && (navMove == static_cast<short>(ainav::Move::Board) || navMove == static_cast<short>(ainav::Move::Ride)) &&
            ainav::OverPlatform(navPlatform, ix, iy, static_cast<int>(AIR_BRAKE_FRAMES)))
        iFallDanger = 0;
    else
        CheckFallDanger(playerKeys, ix, iy, iDeathX1, iDeathX2);

    //There is a death tile below us so move to the side that is safest
    if (iFallDanger < 0) {
        playerKeys->game_right.fDown = true;
        playerKeys->game_left.fDown = false;
        playerKeys->game_jump.fDown = true;
        playerKeys->game_turbo.fDown = true;
        playerKeys->game_down.fDown = false;
    } else if (iFallDanger > 0) {
        playerKeys->game_right.fDown = false;
        playerKeys->game_left.fDown = true;
        playerKeys->game_jump.fDown = true;
        playerKeys->game_turbo.fDown = true;
        playerKeys->game_down.fDown = false;
    }

    AvoidJumpingIntoDeath(playerKeys, iy, iDeathX1, iDeathX2);

    if (improved())
        AvoidDeadlyLanding(playerKeys);

    if (improved())
        UseMovementItems(playerKeys, actionType, nearestObjects);

    /***************************************************
    * 5. Use stored powerups
    ***************************************************/
    if (iStoredPowerup > 0)
        UseStoredPowerup(playerKeys, static_cast<PowerupType>(iStoredPowerup), carriedItem, iTeamID);

    if (cmd::g_autotest.aiBench && pPlayer->globalID < 4)
        CountBenchmarkStats(playerKeys);
    static const bool deathLog = getenv("SMW_AIDEATHLOG") != nullptr;
    if (deathLog && pPlayer->globalID >= 0 && pPlayer->globalID < 4)
        LogThink(playerKeys);
}

/**************************************************
* CSimpleAI class
***************************************************/
//This simple ai makes the player jump every so often
//The jump is to the maximum jump height, then the game_jump.fDown is released
void CSimpleAI::Think(COutputControl * playerKeys)
{
    playerKeys->game_left.fDown = false;
    playerKeys->game_right.fDown = false;

    playerKeys->game_down.fDown = false;
    playerKeys->game_turbo.fDown = false;
    playerKeys->game_powerup.fDown = false;

    if (pPlayer->isdead() || pPlayer->isspawning())
        return;

    //Hold down jump until player starts moving down again, then release jump button
    if (pPlayer->inair) {
        if (pPlayer->vely > 0.0f)
            playerKeys->game_jump.fDown = false;
        else
            playerKeys->game_jump.fDown = true;
    } else {
        //Try to jump 1 out of 50 chances when on ground
        if (aiRandom().getBoolean(50))
            playerKeys->game_jump.fDown = true;
        else
            playerKeys->game_jump.fDown = false;
    }
}

// (SMW_AIDEATHLOG) this think's decision, for the bench's death log
void CPlayerAI::LogThink(COutputControl* playerKeys)
{
    const int dir = playerKeys->game_right.fDown ? 1 : playerKeys->game_left.fDown ? -1 : 0;
    const LandingState st {static_cast<float>(pPlayer->ix), static_cast<float>(pPlayer->iy), pPlayer->velx, pPlayer->vely,
                           pPlayer->inair, &g_map->platforms, safer() && improvedFighting()};
    const int g = pPlayer->globalID;
    snprintf(aibench::lastThink[g][aibench::lastThinkAt[g]++ & 7], sizeof(aibench::lastThink[0][0]),
        "tick %d at %d,%d v %.1f,%.1f air %d action %d dir %d jump %d down %d fall %d nav %d/%d predict %d",
        static_cast<int>(g_sim.tick), pPlayer->ix, pPlayer->iy, pPlayer->velx, pPlayer->vely, pPlayer->inair ? 1 : 0,
        lastAction, dir, playerKeys->game_jump.fDown ? 1 : 0, playerKeys->game_down.fDown ? 1 : 0, iFallDanger,
        navActive ? 1 : 0, navMove, predictLanding(st, dir, playerKeys->game_jump.fDown, !pPlayer->lockjump));
}
