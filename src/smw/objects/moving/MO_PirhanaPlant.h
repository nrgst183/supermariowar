#pragma once

#include "MovingObject.h"


class MO_PirhanaPlant : public IO_MovingObject {
public:
    // What kind of plant (the constructor's type: the map's hazard, from PirhanaGreen on)
    enum Kind : short {
        Green = 0,    // fires in a direction of its own
        Red = 1,      // turns to the nearest player and fires at it
        Tall = 2,     // bites (no fire)
        Short = 3,
    };

    MO_PirhanaPlant(Vec2s pos, short type, short freq, short direction, bool preview);

    void draw() override;
    void draw(short iOffsetX, short iOffsetY);
    void update() override;

    bool collide(CPlayer* player) override;
    void collide(IO_MovingObject*) override;

    void KillPlant();

private:
    void SetNewTimer();

    float GetFireballAngle();

    short iType, iDirection;    // (iType: a Kind)
    short iFreq, iTimer;
    // short iHiddenPlane, iHiddenDirection;
    // short iSrcX, iSrcY;
    short iAnimationTimer;
    short iFrame;
    short iActionTimer;

    bool fPreview;

    friend class CPlayerAI;
};
