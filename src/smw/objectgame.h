#pragma once

#include "math/Vec2.h"

class IO_MovingObject;


enum class PowerupType : unsigned char {
    PoisonMushroom,
    ExtraLife1,
    ExtraLife2,
    ExtraLife3,
    ExtraLife5,
    Fire,
    Star,
    Clock,
    Bobomb,
    Pow,
    BulletBill,
    Hammer,
    ShellGreen,
    ShellRed,
    ShellSpiny,
    ShellBuzzy,
    Mod,
    Feather,
    MysteryMushroom,
    Boomerang,
    Tanooki,
    IceWand,
    Podobo,
    Bomb,
    Leaf,
    PWings,
    JailKey,
};

// A power given to a player (CPlayer::SetPowerup; the Frenzy cards' kinds too): one it wears
// (PowerFire..PowerPWings: CPlayer::powerup holds it, or PowerNone), a Bob-omb or the tanooki suit
// (its own state), or one put in its item box (PowerPow..). Not PowerupType: that's the item box's
// numbering. (A plain enum on a short: CPlayer::powerup stays a short, as the snapshots have it)
enum PlayerPower : short {
    PowerNone = -1,
    PowerBobomb = 0,
    PowerFire = 1,
    PowerHammer = 2,
    PowerFeather = 3,
    PowerBoomerang = 4,
    PowerIceWand = 5,
    PowerBomb = 6,
    PowerLeaf = 7,
    PowerPWings = 8,
    PowerTanooki = 9,
    PowerPow = 10,
    PowerMod = 11,
    PowerBulletBill = 12,
    PowerPodobo = 13,
    PowerShellGreen = 14,
    PowerShellRed = 15,
    PowerShellSpiny = 16,
    PowerShellBuzzy = 17,
};


IO_MovingObject* createpowerup(short iType, Vec2s pos, bool side, bool spawn);
void CheckSecret(short id);
