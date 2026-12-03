// The CPU players' items: the stored power-up, the movement items (feather, leaf, P-Wings, tanooki),
// aiming a weapon; the bench's counts of dithering

#include "ai.h"

#include "AINav.h"

#include "GameValues.h"
#include "SimulationState.h"

#include "AIInternal.h"

#include <cstdlib> // abs()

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
