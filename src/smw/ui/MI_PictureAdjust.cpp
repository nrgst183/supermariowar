#include "MI_PictureAdjust.h"

#include "GameValues.h"
#include "gfx.h"
#include "input.h"
#include "ResourceManager.h"
#include "ui/InputPrompts.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace {
constexpr int SCREEN_W = 640, SCREEN_H = 480;
constexpr int MIN_W = SCREEN_W / 2, MIN_H = SCREEN_H / 2;    // (as GraphicsSDL::setScreenRect keeps it)
constexpr int PRESETS = 22;                                  // X's steps: 0..21 times 4 x 3 pixels in
}

MI_PictureAdjust::MI_PictureAdjust(gfxSprite* nspr, short x, short y, short width)
    : MI_Button(nspr, x, y, "Adjust Picture", width)
{}

void MI_PictureAdjust::apply()
{
    gfx_setpicturesize(3, game_values.screenx, game_values.screeny, game_values.screenw, game_values.screenh);
    onChanged();
}

MenuCodeEnum MI_PictureAdjust::Modify(bool modify)
{
    if (fDisable || !modify)
        return MENU_CODE_UNSELECT_ITEM;
    //(from where the picture is now: a preset size's place, centered, or the custom one)
    if (game_values.screensize != 3) {
        const float scale = game_values.screensize == 2 ? 0.90f : game_values.screensize == 1 ? 0.95f : 1.0f;
        game_values.screenw = static_cast<short>(std::lround(SCREEN_W * scale));
        game_values.screenh = static_cast<short>(std::lround(SCREEN_H * scale));
        game_values.screenx = static_cast<short>((SCREEN_W - game_values.screenw) / 2);
        game_values.screeny = static_cast<short>((SCREEN_H - game_values.screenh) / 2);
        game_values.screensize = 3;
        apply();
    }
    bottomRight = false;
    heldFrames = 0;
    fModifying = true;
    return MENU_CODE_MODIFY_ACCEPTED;
}

MenuCodeEnum MI_PictureAdjust::SendInput(CPlayerInput* playerInput)
{
    int dx = 0, dy = 0;
    bool changed = false;
    for (const COutputControl& o : playerInput->outputControls) {
        if (o.menu_cancel.fPressed) {
            fModifying = false;
            return MENU_CODE_UNSELECT_ITEM;
        }
        if (o.menu_select.fPressed)
            bottomRight = !bottomRight;
        if (o.menu_random.fPressed) {
            //(the next size, the same proportion: in by 4 x 3 more at each side, round to full again)
            preset = (preset + 1) % PRESETS;
            game_values.screenx = static_cast<short>(preset * 4);
            game_values.screeny = static_cast<short>(preset * 3);
            game_values.screenw = static_cast<short>(SCREEN_W - preset * 8);
            game_values.screenh = static_cast<short>(SCREEN_H - preset * 6);
            changed = true;
        }
        if (o.menu_left.fDown)
            dx = -1;
        if (o.menu_right.fDown)
            dx = 1;
        if (o.menu_up.fDown)
            dy = -1;
        if (o.menu_down.fDown)
            dy = 1;
    }

    if (dx || dy) {
        //(a pixel a frame, faster once held half a second)
        const int step = ++heldFrames > 30 ? 3 : 1;
        int x = game_values.screenx, y = game_values.screeny, w = game_values.screenw, h = game_values.screenh;
        if (!bottomRight) {
            //(the top left corner: the bottom right one stays)
            const int right = x + w, bottom = y + h;
            x = std::clamp(x + dx * step, 0, right - MIN_W);
            y = std::clamp(y + dy * step, 0, bottom - MIN_H);
            w = right - x;
            h = bottom - y;
        } else {
            w = std::clamp(w + dx * step, MIN_W, SCREEN_W - x);
            h = std::clamp(h + dy * step, MIN_H, SCREEN_H - y);
        }
        game_values.screenx = static_cast<short>(x);
        game_values.screeny = static_cast<short>(y);
        game_values.screenw = static_cast<short>(w);
        game_values.screenh = static_cast<short>(h);
        changed = true;
    } else {
        heldFrames = 0;
    }

    if (changed)
        apply();
    return MENU_CODE_NONE;
}

void MI_PictureAdjust::DrawOverlay()
{
    if (!fModifying)
        return;
    using prompts::Pad;
    using prompts::menuKey;
    //(the picture's edges, where the TV shows them: a frame round all of it, the corner moved marked)
    const SDL_Color edge {255, 220, 64, 255};
    const SDL_Color dark {16, 24, 48, 255};
    prompts::fill(0, 0, SCREEN_W, 3, edge);
    prompts::fill(0, SCREEN_H - 3, SCREEN_W, 3, edge);
    prompts::fill(0, 0, 3, SCREEN_H, edge);
    prompts::fill(SCREEN_W - 3, 0, 3, SCREEN_H, edge);
    constexpr int ARM = 48, THICK = 8;
    if (!bottomRight) {
        prompts::fill(0, 0, ARM, THICK, edge);
        prompts::fill(0, 0, THICK, ARM, edge);
    } else {
        prompts::fill(SCREEN_W - ARM, SCREEN_H - THICK, ARM, THICK, edge);
        prompts::fill(SCREEN_W - THICK, SCREEN_H - ARM, THICK, ARM, edge);
    }

    //(what the buttons do, in the middle)
    prompts::frame(110, 160, 420, 150, edge, dark);
    rm->menu_font_large.drawCentered(320, 172, "Adjust Picture");
    const std::string where = std::format("{} corner: {}, {}   size {} x {}", bottomRight ? "Bottom right" : "Top left",
        bottomRight ? game_values.screenx + game_values.screenw : game_values.screenx,
        bottomRight ? game_values.screeny + game_values.screenh : game_values.screeny, game_values.screenw, game_values.screenh);
    rm->menu_font_small.drawCentered(320, 202, where.c_str());
    prompts::drawPrompts(320, 228,
        {{{Pad::DPad}, {menuKey(prompts::MENU_UP), menuKey(prompts::MENU_DOWN), menuKey(prompts::MENU_LEFT), menuKey(prompts::MENU_RIGHT)},
             "move the corner"},
            {{Pad::A}, {menuKey(prompts::MENU_SELECT)}, bottomRight ? "top left" : "bottom right"}});
    prompts::drawPrompts(320, 258,
        {{{Pad::X}, {menuKey(prompts::MENU_RANDOM)}, "sizes"}, {{Pad::B}, {menuKey(prompts::MENU_CANCEL)}, "done"}});
}
