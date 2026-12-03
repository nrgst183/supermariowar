#pragma once

#include "MovingObject.h"


class gfxSprite;
class CPlayer;

class MO_Coin : public IO_MovingObject {
public:
    // What kind of coin (the constructor's type)
    enum Kind : short {
        Respawning = 0,    // the Coins mode's: taken, it appears again elsewhere
        Dropped = 1,       // Greed's: dropped by a player hit, gone after a while
        Minigame = 2,      // the minigames' and the throw boxes' (counted apart: subscore)
    };

    MO_Coin(gfxSprite* nspr, Vec2f vel, Vec2s pos, short color, short team, short type, short uncollectabletime, bool placecoin);

    void update() override;
    void draw() override;
    bool collide(CPlayer* player) override;
    void placeCoin();

private:
    short timer;
    short sparkleanimationtimer;
    short sparkledrawframe;

    short iType;    // Kind
    short iTeam;
    short iUncollectableTime;
};
