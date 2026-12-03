// --at-ai-bench: the CPU players' numbers (ai.h's aibench)

#include "ai.h"

#include "CmdArgs.h"

#include "GameValues.h"
#include "movingplatform.h"
#include "SimulationState.h"
#include "gamemodes/Tag.h"

#include "objects/powerup/PU_FeatherPowerup.h"

#include "AIInternal.h"

#include <memory>
#include <cstdio>
#include <cstdlib> // abs()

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
