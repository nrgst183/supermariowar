#include "ai.h"

#include "AINav.h"
#include "CmdArgs.h"
#include "DebugProfile.h"

#include "GameValues.h"
#include "movingplatform.h"
#include "IO_Block.h"
#include "SimulationState.h"
#include "gamemodes/Chicken.h"
#include "gamemodes/Star.h"
#include "gamemodes/Tag.h"

#include "objects/moving/MO_BonusHouseChest.h"
#include "objects/moving/MO_Yoshi.h"

#include "objects/carriable/CO_Flag.h"
#include "objects/carriable/CO_Bomb.h"
#include "objects/carriable/CO_Egg.h"
#include "objects/carriable/CO_Star.h"
#include "objects/powerup/PU_FeatherPowerup.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <cstdio>
#include <cstdlib> // abs()

namespace {
RandomNumberGenerator* g_aiRandom = nullptr;

RandomNumberGenerator& aiRandom()
{
    return g_aiRandom ? *g_aiRandom : RandomNumberGenerator::gameplay();
}
}  // namespace

void CPlayerAI::useRandom(RandomNumberGenerator* rng)
{
    g_aiRandom = rng;
}

bool CPlayerAI::canTakeStar() const
{
    return pPlayer->throw_star == 0 && g_sim.tick >= starThrowUntil;
}

// see docs/development/HowAIWorks.txt for more information

namespace aibench {
int kills[4] = {};
int deaths[4] = {};
int selfDeaths[4] = {};
int tileDeaths[4] = {};
int pitDeaths[4] = {};
int otherDeaths[4] = {};
int platformDeaths[4] = {};
bool byPlayer = false;
int lastThreat[4] = {-1, -1, -1, -1};
int lastThreatTick[4] = {};
int hazardDeaths[256] = {};
int lastActionOf[4] = {};
int hazardDeathsEvading = 0;
char lastThink[4][8][160] = {};
int lastThinkAt[4] = {};

// A death of its own doing, by its cause: a death tile touching the player, the bottom of the screen,
// or anything else
void countDeath(int player, int x, int y)
{
    if (byPlayer || player < 0 || player >= 4)
        return;
    if (y + PH >= App::screenHeight - 2) {
        pitDeaths[player]++;
        return;
    }
    for (int cy = (y - 12) / TILESIZE; cy <= (y + PH + 12) / TILESIZE; cy++) {
        for (int cx = (x - 12) / TILESIZE; cx <= (x + PW + 12) / TILESIZE; cx++) {
            if (cy < 0 || cy >= MAPHEIGHT)
                continue;
            if (g_map->map((cx + MAPWIDTH) % MAPWIDTH, cy) & tile_flag_has_death) {
                tileDeaths[player]++;
                static const bool log = getenv("SMW_AIDEATHLOG") != nullptr;
                if (log) {
                    printf("aitiledeath: player %d at %d,%d tick %d\n", player, x, y, static_cast<int>(g_sim.tick));
                    for (int k = 7; k >= 0; k--)
                        printf("   %s\n", lastThink[player][(lastThinkAt[player] - 1 - k + 64) & 7]);
                    printf("   column:");
                    for (int r = 6; r < MAPHEIGHT; r++) {
                        const int c0 = x / TILESIZE, c1 = (x + PW - 1) / TILESIZE;
                        printf(" %d:%d/%d%s", r, g_map->map(c0 % MAPWIDTH, r), g_map->map(c1 % MAPWIDTH, r),
                            g_map->block(static_cast<short>(c0 % MAPWIDTH), static_cast<short>(r)) ? "B" : "");
                    }
                    printf(" platforms %d\n", static_cast<int>(g_map->permanentPlatforms().size()));
                }
                return;
            }
        }
    }
    otherDeaths[player]++;
    for (const MovingPlatform* mp : g_map->permanentPlatforms()) {
        const int left = static_cast<int>(mp->centerX()) - mp->width() / 2, top = static_cast<int>(mp->centerY()) - mp->height() / 2;
        for (int py = y - 3; py <= y + PH + 3; py += PH / 2 + 3) {
            for (int px = x - 3; px <= x + PW + 3; px += PW / 2 + 3) {
                const int col = (px - left) / TILESIZE, row = (py - top) / TILESIZE;
                if (px < left || py < top || col >= mp->tileWidth() || row >= mp->tileHeight())
                    continue;
                if (tileToFlags(mp->tileTypeAt(col, row)) & tile_flag_has_death) {
                    platformDeaths[player]++;
                    return;
                }
            }
        }
    }
    const int kind = lastThreat[player] >= 0 && static_cast<int>(g_sim.tick) - lastThreatTick[player] < 62 ? lastThreat[player] : 255;
    hazardDeaths[kind & 255]++;
    if (kind != 255 && lastActionOf[player] == 2)
        hazardDeathsEvading++;
    //(SMW_AIDEATHLOG: a death with no threat seen, what was round it: the objects within 96 pixels)
    static const bool log = getenv("SMW_AIDEATHLOG") != nullptr;
    if (log && kind == 255) {
        printf("aideath: player %d at %d,%d tick %d near:", player, x, y, static_cast<int>(g_sim.tick));
        for (int c = 0; c < 3; c++) {
            for (const std::unique_ptr<CObject>& obj : g_sim.objectcontainer[c].list()) {
                const int dx = obj->x() - x, dy = obj->y() - y;
                if (dx * dx + dy * dy > 96 * 96)
                    continue;
                int t = obj->getObjectType();
                if (t == object_moving)
                    t = 100 + static_cast<int>(static_cast<IO_MovingObject*>(obj.get())->getMovingObjectType());
                printf(" %d@%d,%d", t, dx, dy);
            }
        }
        printf(" tiles:");
        for (int cy = y / TILESIZE - 1; cy <= (y + PH) / TILESIZE + 1; cy++)
            for (int cx = x / TILESIZE - 1; cx <= (x + PW) / TILESIZE + 1; cx++)
                if (cy >= 0 && cy < MAPHEIGHT)
                    printf(" %d,%d=%d", cx, cy, g_map->map((cx + MAPWIDTH) % MAPWIDTH, cy));
        printf("\n");
    }
}
int styleKills[32] = {};
int stuck[4] = {};
int itemUses[ItemKinds][4] = {};

void count(ItemUse kind, int player)
{
    if (cmd::g_autotest.aiBench && player >= 0 && player < 4)
        itemUses[kind][player]++;
}
int flyThinks[4] = {};
int airThinks[4] = {};
int reversals[4] = {};
int navTried[3] = {};
int navReached[3] = {};
int boxJumps[2] = {};
int warpJumps[2] = {};
int pipesTaken[4] = {};

void reset()
{
    for (int k = 0; k < 4; k++)
        kills[k] = deaths[k] = selfDeaths[k] = 0;
}

void print()
{
    for (int g = 0; g < 4; g++) {
        const CPlayer* p = GetPlayerFromGlobalID(g);
        const int team = p ? p->getTeamID() : -1;
        printf("aibench: player %d %s team %d kills %d deaths %d self %d score %d winner %d stuck %d rev %d\n", g,
            (cmd::g_autotest.aiLegacyMask & (1 << g)) ? "old" : "new", team, kills[g], deaths[g], selfDeaths[g],
            team >= 0 ? g_sim.score[team].score : -1, team >= 0 && game_values.gamemode->winningteam == team ? 1 : 0, stuck[g], reversals[g]);
        stuck[g] = 0;
        reversals[g] = 0;
        printf("aibench: items player %d %s feather %d leaf %d pwings %d statue %d\n", g, (cmd::g_autotest.aiLegacyMask & (1 << g)) ? "old" : "new",
            itemUses[ItemFeather][g], itemUses[ItemLeaf][g], itemUses[ItemPWings][g], itemUses[ItemStatue][g]);
        printf("aibench: air player %d %s flying %d airborne %d\n", g, (cmd::g_autotest.aiLegacyMask & (1 << g)) ? "old" : "new", flyThinks[g], airThinks[g]);
        flyThinks[g] = airThinks[g] = 0;
        printf("aibench: causes player %d tile %d pit %d other %d platform %d\n", g, tileDeaths[g], pitDeaths[g], otherDeaths[g], platformDeaths[g]);
        tileDeaths[g] = pitDeaths[g] = otherDeaths[g] = platformDeaths[g] = 0;
        for (int k = 0; k < ItemKinds; k++)
            itemUses[k][g] = 0;
    }
    printf("aibench: nav jump %d/%d drop %d/%d walk %d/%d\n", navReached[0], navTried[0], navReached[1], navTried[1], navReached[2], navTried[2]);
    printf("aibench: box jumps hit %d missed %d\n", boxJumps[0], boxJumps[1]);
    boxJumps[0] = boxJumps[1] = 0;
    printf("aibench: pipe side jumps %d/%d\n", warpJumps[0], warpJumps[1]);
    warpJumps[0] = warpJumps[1] = 0;
    printf("aibench: pipes taken %d %d %d %d\n", pipesTaken[0], pipesTaken[1], pipesTaken[2], pipesTaken[3]);
    for (int& n : pipesTaken)
        n = 0;
    for (int k = 0; k < 3; k++)
        navTried[k] = navReached[k] = 0;
    printf("aibench: hazard deaths while evading %d\n", hazardDeathsEvading);
    hazardDeathsEvading = 0;
    printf("aibench: hazards");
    for (int k = 0; k < 256; k++) {
        if (hazardDeaths[k])
            printf(" %d:%d", k, hazardDeaths[k]);
        hazardDeaths[k] = 0;
    }
    printf("\n");
    printf("aibench: styles");
    for (int k = 0; k < 32; k++) {
        if (styleKills[k])
            printf(" %d:%d", k, styleKills[k]);
        styleKills[k] = 0;
    }
    printf("\n");
    reset();
}
}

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

// Tuned with AI comparisons (--at-ai-old/--at-ai-bench)
namespace {
constexpr int SIDE_OFFSET = 96;   // climb to this far beside an opponent above us
constexpr int NEAR_ABOVE = 120;   // an opponent above us closer than this: dodge, don't climb
constexpr float LEAD_FRAMES = 6.0f;   // aim where the opponent will be this many frames from now
constexpr int SAME_LEVEL_JUMP = 120;  // jump at an opponent on our level this close
constexpr int UNDER_FEET = 56;        // keep this far out from under an opponent above us
constexpr int HOP_RANGE = 120;        // hop toward an opponent below us this close
constexpr int WAIT_RANGE = 140;       // an opponent jumping this close: wait for them to come down
constexpr float AIR_BRAKE_FRAMES = 6.0f;  // steering in the air allows for this much drift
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
// Where the buttons held (dir -1/0/1 and jump, the same from now on) take a player: the moves of
// PlayerMovement (speeding up, friction, gravity, letting go of jump while rising), the map's walls
// and floors, the screen's edges, and the moving platforms where they are now. 1: onto a safe floor,
// -1: onto a deadly one (lava, spikes), 0: neither within two seconds or off the bottom.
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

struct LandingState {
    float x, y, vx, vy;
    bool air;
    const std::vector<MovingPlatform*>* platforms;
    bool careful = false;    // (the newest: platforms moved on as they go, lava and spikes at our feet seen)
    bool boarding = false;   // (careful) on the way onto a moving platform on purpose: its landing trusted however far
};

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

// (track) where the player is after each of the first TRACK_TICKS ticks (the buttons held all the way:
// the evasion's look ahead); after it stops (landed, off the bottom), it stays there
constexpr int TRACK_TICKS = 24;
struct Track {
    float x[TRACK_TICKS], y[TRACK_TICKS];
    int filled = 0;
};

int predictLanding(const LandingState& p, int dirHeld, bool jumpHeld, bool canJump, Track* track = nullptr)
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
} // namespace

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

// Think(): the power-up kept in the item box, used when it helps now
void CPlayerAI::UseStoredPowerup(COutputControl * playerKeys, PowerupType powerup, MO_CarriedObject * carriedItem, short iTeamID)
{
    // The opponents a POW (on the ground) or a MOd (in the air) would get now: their shake kills
    // whoever is so while it lasts
    const auto shakeWouldHit = [this, iTeamID](bool inAir) -> bool {
        for (CPlayer* other : g_sim.players) {
            if (!other || other == pPlayer || !other->isready() || other->IsInvincibleOnBottom())
                continue;
            if (game_values.teamcollision != TeamCollisionStyle::On && other->teamID == iTeamID)
                continue;
            if (other->inair == inAir)
                return true;
        }
        return false;
    };
    const auto canUse = [this, carriedItem, iTeamID, &shakeWouldHit](PowerupType powerup) -> bool {
        if (improved()) {
            switch (powerup) {
                case PowerupType::Pow:
                    return shakeWouldHit(false);
                case PowerupType::Mod:
                    return shakeWouldHit(true);
                default:
                    break;
            }
        }
        switch (powerup) {
            case PowerupType::PoisonMushroom:
                return false;
            case PowerupType::ExtraLife1:
            case PowerupType::ExtraLife2:
            case PowerupType::ExtraLife3:
            case PowerupType::ExtraLife5:
            case PowerupType::Clock:
            case PowerupType::Pow:
            case PowerupType::BulletBill:
            case PowerupType::Mod:
            case PowerupType::Podobo:
                return true;  // use 1-5up, clock, pow, bulletbill, mod, podobo, right away
            case PowerupType::Fire:
            case PowerupType::Hammer:
            case PowerupType::Feather:
            case PowerupType::Boomerang:
            case PowerupType::IceWand:
            case PowerupType::Bomb:
            case PowerupType::Leaf:
            case PowerupType::PWings:
                return pPlayer->powerup == PowerNone;
            case PowerupType::Star:
                return !pPlayer->isInvincible();
            case PowerupType::Bobomb:
                return !pPlayer->bobomb;
            case PowerupType::ShellGreen:
            case PowerupType::ShellRed:
            case PowerupType::ShellSpiny:
            case PowerupType::ShellBuzzy:
                return !carriedItem;
            case PowerupType::Tanooki:
                return !pPlayer->tanookisuit.isOn();
            case PowerupType::JailKey:
                return pPlayer->jail.isActive();
            case PowerupType::MysteryMushroom:
                //See if another player has a powerup
                for (size_t iPlayer = 0; iPlayer < g_sim.players.size(); iPlayer++) {
                    if (iPlayer == static_cast<size_t>(pPlayer->localID) || g_sim.players[iPlayer]->teamID == iTeamID) {
                        continue;
                    }
                    if (game_values.gamepowerups[g_sim.players[iPlayer]->globalID] > 0) {
                        return true;
                    }
                }
                break;
        }
        return false;
    };
    if (canUse(powerup))
        playerKeys->game_powerup.fDown = true;
}

// --at-ai-bench: direction reversals (dithering) and turns spent pushing against something without moving
void CPlayerAI::CountBenchmarkStats(COutputControl * playerKeys)
{
    if (pPlayer->flying)
        aibench::flyThinks[pPlayer->globalID]++;
    if (pPlayer->inair)
        aibench::airThinks[pPlayer->globalID]++;
    {
        static int benchLastDir[4] = {0, 0, 0, 0};
        const int d = playerKeys->game_left.fDown == playerKeys->game_right.fDown ? 0 : playerKeys->game_left.fDown ? -1 : 1;
        if (d != 0 && benchLastDir[pPlayer->globalID] == -d)
            aibench::reversals[pPlayer->globalID]++;
        if (d != 0)
            benchLastDir[pPlayer->globalID] = d;
    }
    {
        // Stuck: pushing the same way as last turn and not having moved at all since
        static int benchLastIx[4] = {-1000, -1000, -1000, -1000};
        static int benchLastPush[4] = {0, 0, 0, 0};
        const int g = pPlayer->globalID;
        const int push = playerKeys->game_left.fDown == playerKeys->game_right.fDown ? 0 : playerKeys->game_left.fDown ? -1 : 1;
        if (push != 0 && push == benchLastPush[g] && pPlayer->ix == benchLastIx[g] && !pPlayer->inair && !pPlayer->isFrozen())
            aibench::stuck[g]++;
        benchLastPush[g] = push;
        benchLastIx[g] = pPlayer->ix;
    }
}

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
    const bool under = !pPlayer->inair && ainav::PlayerSpot(ix, iy, spotCol, spotRow) && spotRow == nearestObjects.goalSpotRow &&
                       spotCol == block->x() / TILESIZE;
    const int dx = ainav::HorizontalDistance(blockX - (ix + PW / 2), iy, spotY);
    if (under) {
        //Under it: line up with it, then jump into it (not following a path: in the air, the
        //branch below keeps jump held, so that the jump gets its full height)
        navMove = 0;
        //(the box can be in a 1-tile shaft: jump nearly still, or we'd rise beside it)
        const float v = pPlayer->velx;
        if (dx >= -8 && dx <= 8) {
            if (v > 1.0f)
                playerKeys->game_left.fDown = true;     //brake
            else if (v < -1.0f)
                playerKeys->game_right.fDown = true;
            else {
                playerKeys->game_jump.fDown = !pPlayer->lockjump;
                //(the jump at it: seen through, see Think)
                if (!pPlayer->lockjump && boxJumpBlock != block) {
                    boxJumpBlock = block;
                    boxJumpTick = static_cast<int>(g_sim.tick);
                    boxJumpSpotRow = nearestObjects.goalSpotRow;
                }
            }
        } else if (dx < 0) {
            playerKeys->game_left.fDown = true;
        } else {
            playerKeys->game_right.fDown = true;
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
        seenHazards = std::move(seen);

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

// The items that move us or protect us: the feather (an extra jump in the air), the leaf (shaking
// the tail slows a fall), the P-Wings (flight) and the tanooki suit (the statue can't be hurt, and
// comes down as a super stomp). Each starts with a fresh press of a button, so a button we hold
// is let go for a turn first.
void CPlayerAI::UseMovementItems(COutputControl * playerKeys, Action actionType, const NearestObjects& nearest)
{
    if (pPlayer->isFrozen() || pPlayer->bobomb || pPlayer->kuriboshoe.is_on())
        return;

    // Where we want to go
    bool hasTarget = false;
    int tx = 0, ty = 0;
    if (actionType == ACTION_FIGHT && nearest.player) {
        tx = nearest.player->ix + PW / 2;
        ty = nearest.player->iy + PH / 2;
        hasTarget = true;
    } else if (actionType == ACTION_GOAL && nearest.goal) {
        tx = nearest.goal->x() + nearest.goal->w() / 2;
        ty = nearest.goalIsBlock ? nearest.goalSpotRow * TILESIZE + TILESIZE / 2 : nearest.goal->y() + nearest.goal->h() / 2;
        hasTarget = true;
    }
    const int dx = hasTarget ? ainav::HorizontalDistance(tx - (pPlayer->ix + PW / 2), pPlayer->iy, ty) : 0;
    const int dy = hasTarget ? ty - (pPlayer->iy + PH / 2) : 0;
    const bool targetAbove = hasTarget && dy < -40 && dx > -220 && dx < 220;
    const bool fallingIntoDanger = iFallDanger != 0 && pPlayer->vely > 0.0f;
    bool& jump = playerKeys->game_jump.fDown;
    auto freshJump = [&]() { jump = !pPlayer->lockjump; };   // let go first if we're holding it

    // Tanooki: become a statue when someone is about to land on us or something dangerous is close
    if (pPlayer->tanookisuit.isOn()) {
        const bool threatened = AboutToBeStomped() || (actionType == ACTION_EVADE && nearest.threat && nearest.threatdistance < 64 * 64);
        if (pPlayer->tanookisuit.isStatue()) {
            // Stay a statue for as long as it lasts (letting go early measured worse)
            playerKeys->game_down.fDown = true;
            playerKeys->game_left.fDown = playerKeys->game_right.fDown = false;
            return;
        }
        if (threatened && !pPlayer->tail.isInUse()) {
            playerKeys->game_down.fDown = true;
            if (pPlayer->lockfire) {
                playerKeys->game_turbo.fDown = false;   // let go of turbo: the statue needs a fresh press
            } else {
                playerKeys->game_turbo.fDown = true;
                playerKeys->game_turbo.fPressed = true;
                aibench::count(aibench::ItemStatue, pPlayer->globalID);
            }
            return;
        }
    }

    // P-Wings on the ground: a flight starts with a jump in the air, so to get somewhere far or high
    // (or onto an opponent from above) we take off
    if (!pPlayer->inair) {
        if (pPlayer->powerup == PowerPWings && hasTarget && actionType != ACTION_EVADE && !pPlayer->lockjump &&
                (dy < -40 || dx < -96 || dx > 96))
            jump = true;
        return;
    }

    // In a fight we want to come down on them, so we aim above them
    const bool fight = actionType == ACTION_FIGHT && hasTarget;
    const int aboveDy = dy - 56;   // to a point a little above their head

    switch (pPlayer->powerup) {
        case PowerFeather: // Feather: an extra jump at the top of a jump
            if (pPlayer->extrajumps < game_values.featherjumps && pPlayer->vely > -1.0f) {
                // ... to get above an opponent next to us (not one right over us), to a goal above
                // us, or out of danger. (Using it more measured worse in AI comparisons, everyone
                // with a feather: more often near opponents, or to carry a jump further across)
                const bool overThem = fight && dx > -110 && dx < 110 && (dx < -40 || dx > 40) && dy > -70 && dy < 16;
                const bool upToGoal = actionType == ACTION_GOAL && targetAbove;
                if (overThem || upToGoal || fallingIntoDanger) {
                    freshJump();
                    aibench::count(aibench::ItemFeather, pPlayer->globalID);
                }
            }
            break;

        case PowerLeaf: // Leaf: shake the tail to glide over danger or across to a goal
            if (pPlayer->vely > 1.0f && (fallingIntoDanger || (actionType == ACTION_GOAL && hasTarget && dy > -40 && (dx < -64 || dx > 64)))) {
                freshJump();
                aibench::count(aibench::ItemLeaf, pPlayer->globalID);
            }
            break;

        case PowerPWings: // P-Wings: fly over an opponent and dive onto them, to a goal, or out of danger
            if (pPlayer->flying) {
                jump = true;   // letting go of jump ends the flight (CPlayer::move keeps it held)
                // Not above the top of the screen: staying there a few seconds kills (the out of
                // arena timer)
                const bool tooHigh = pPlayer->iy < 40;
                if (iFallDanger != 0) {
                    // Over something deadly: up, and the way out the fall check chose (Think)
                    playerKeys->game_down.fDown = tooHigh;
                } else if (hasTarget) {
                    // An opponent: hold a little above them, then dive when over their head; a goal:
                    // straight to it
                    const int wantDy = fight ? aboveDy : dy;
                    const bool overHead = fight && dx > -20 && dx < 20 && dy > 8 && dy < 160;
                    playerKeys->game_down.fDown = tooHigh || (!fallingIntoDanger && (overHead || wantDy > 16));
                    playerKeys->game_left.fDown = dx < -6;
                    playerKeys->game_right.fDown = dx > 6;
                } else {
                    playerKeys->game_down.fDown = tooHigh;   // nothing to go for: stay up, out of reach
                }
            } else if (pPlayer->extrajumps == 0 &&
                    (fallingIntoDanger || actionType == ACTION_EVADE ||
                     (hasTarget && (dy < -24 || dx < -48 || dx > 48 || (fight && dy > -8))))) {
                freshJump();
                aibench::count(aibench::ItemPWings, pPlayer->globalID);
            }
            break;

        default:
            break;
    }
}

// Fire the held weapon when an opponent is in its line of fire, instead of at random moments.
// The weapon fires on the press of the turbo button (CPlayer::useSpecialPowerup), so it is
// released for one frame before a shot.
void CPlayerAI::AimWeapon(COutputControl * playerKeys, Action actionType)
{
    const short powerup = pPlayer->powerup;
    if (pPlayer->bobomb || pPlayer->carriedItem || powerup < PowerFire || powerup > PowerLeaf)
        return;

    const int px = pPlayer->ix + PW / 2;
    const int py = pPlayer->iy + PH / 2;
    const bool facingRight = pPlayer->isFacingRight();

    bool aligned = false;
    for (CPlayer* other : g_sim.players) {
        if (!other || other == pPlayer || !other->isready() || other->getTeamID() == pPlayer->getTeamID() || other->isInvincible())
            continue;

        const int dx = ainav::HorizontalDistance(other->ix + PW / 2 - px, pPlayer->iy, other->iy);
        const int dy = other->iy + PH / 2 - py;   // > 0: the opponent is lower
        const int adx = abs(dx);
        const bool inFront = dx == 0 || (dx > 0) == facingRight;

        switch (powerup) {
            case PowerFire: // fireballs roll along the floor: same level or a little lower
                aligned = inFront && adx < 260 && dy > -20 && dy < 48;
                break;
            case PowerIceWand: // ice blast flies straight
                aligned = inFront && adx < 300 && dy > -24 && dy < 24;
                break;
            case PowerBoomerang: // boomerang flies straight and comes back
                aligned = inFront && adx < 320 && dy > -28 && dy < 28;
                break;
            case PowerHammer: // hammers arc up and forward
                aligned = inFront && adx > 16 && adx < 180 && dy > -120 && dy < 40;
                break;
            case PowerBomb: // bombs are thrown in a short arc
                aligned = inFront && adx > 24 && adx < 170 && dy > -60 && dy < 60;
                break;
            case PowerFeather: // cape and tail spin hit right next to us
            case PowerLeaf:
                aligned = adx < 44 && dy > -30 && dy < 30;
                break;
        }
        if (aligned)
            break;
    }

    // Turbo is also the run button: keep running while we hold fire
    if (aligned)
        playerKeys->game_turbo.fDown = !pPlayer->lockfire;
    else if (actionType != ACTION_EVADE)
        playerKeys->game_turbo.fDown = true;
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
