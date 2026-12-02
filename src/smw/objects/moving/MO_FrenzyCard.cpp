#include "MO_FrenzyCard.h"

#include "GameMode.h"
#include "Game.h"
#include "GameValues.h"
#include "map.h"
#include "ObjectContainer.h"
#include "player.h"
#include "RandomNumberGenerator.h"
#include "ResourceManager.h"
#include "SimulationState.h"
#include "gamemodes/Frenzy.h"
#include "objects/carriable/CO_Shell.h"


//------------------------------------------------------------------------------
// class frenzycard (for fire frenzy mode)
//------------------------------------------------------------------------------
MO_FrenzyCard::MO_FrenzyCard(gfxSprite* nspr, short iType)
    : IO_MovingObject(nspr, Vec2s::zero(), 12, 8, -1, -1, -1, -1, 0, iType * 32, 32, 32)
{
    state = 1;
    objectType = object_frenzycard;
    type = iType;

    if (type == NUMFRENZYCARDS - 1)
        type = RANDOM_INT(NUMFRENZYCARDS - 1);

    sparkleanimationtimer = 0;
    sparkledrawframe = 0;

    placeCard();

    fObjectCollidesWithMap = false;
}

bool MO_FrenzyCard::collide(CPlayer* player)
{
    if (type < PowerShellGreen || type > PowerShellBuzzy || game_values.gamemodesettings.frenzy.storedshells) {
        player->SetPowerup(type);
        if (game_values.gamemode->gamemode == game_mode_frenzy)
            static_cast<CGM_Frenzy*>(game_values.gamemode)->setFrenzyOwner(player);
    } else {
        switch (type) {
        case PowerShellGreen: {
            CO_Shell* shell = new CO_Shell(ShellType::Green, Vec2s::zero(), true, true, true, false);
            if (g_sim.objectcontainer[1].add(shell))
                shell->UsedAsStoredPowerup(player);
            break;
        }
        case PowerShellRed: {
            CO_Shell* shell = new CO_Shell(ShellType::Red, Vec2s::zero(), false, true, true, false);
            if (g_sim.objectcontainer[1].add(shell))
                shell->UsedAsStoredPowerup(player);
            break;
        }
        case PowerShellSpiny: {
            CO_Shell* shell = new CO_Shell(ShellType::Spiny, Vec2s::zero(), false, false, true, true);
            if (g_sim.objectcontainer[1].add(shell))
                shell->UsedAsStoredPowerup(player);
            break;
        }
        case PowerShellBuzzy: {
            CO_Shell* shell = new CO_Shell(ShellType::Buzzy, Vec2s::zero(), false, true, false, false);
            if (g_sim.objectcontainer[1].add(shell))
                shell->UsedAsStoredPowerup(player);
            break;
        }
        }
    }

    dead = true;
    return false;
}

void MO_FrenzyCard::update()
{
    animate();

    if (++sparkleanimationtimer >= 4) {
        sparkleanimationtimer = 0;
        sparkledrawframe += 32;
        if (sparkledrawframe >= App::screenHeight)
            sparkledrawframe = 0;
    }

    if (++timer > 1500)
        placeCard();
}

void MO_FrenzyCard::draw()
{
    IO_MovingObject::draw();

    // Draw sparkles
    rm->spr_shinesparkle.draw(ix - collisionOffsetX, iy - collisionOffsetY, {sparkledrawframe, 0, 32, 32});
}

void MO_FrenzyCard::placeCard()
{
    timer = 0;

    short x = 0, y = 0;
    short iAttempts = 32;
    while ((!g_map->findspawnpoint(5, &x, &y, collisionWidth, collisionHeight, false) || g_sim.objectcontainer[1].getClosestObject(x, y, object_frenzycard) <= 150.0f)
        && iAttempts-- > 0)
        ;

    setXi(x);
    setYi(y);
}
