#pragma once

#include "ui/MI_Button.h"

#include <functional>

// The Graphics Options' Adjust Picture: the picture's corners moved where the TV shows them (its
// overscan), as the original Xbox port's screen resize had it. Selected, the whole picture moves and
// resizes as it's changed: the d-pad (or the stick, or the keys) moves a corner, A switches between the
// top left one and the bottom right one, X steps through sizes kept in proportion, B is done. Its place
// is the Picture Size's Custom (game_values' screenx, screeny, screenw, screenh).
class MI_PictureAdjust : public MI_Button {
public:
    MI_PictureAdjust(gfxSprite* nspr, short x, short y, short width);

    MenuCodeEnum Modify(bool modify) override;
    MenuCodeEnum SendInput(CPlayerInput* playerInput) override;
    void DrawOverlay() override;

    // Called when the picture was changed (the Picture Size field shows Custom then)
    void SetOnChanged(std::function<void()>&& changed) { onChanged = std::move(changed); }

private:
    void apply();

    bool bottomRight = false;    // the corner the d-pad moves: false the top left one
    int preset = 0;              // X's steps: this many times 4 x 3 pixels in at each side
    int heldFrames = 0;          // how long a direction has been held: it speeds up
    std::function<void()> onChanged = []() {};
};
