#include "MI_SwitchField.h"

#include "gfx.h"
#include "ResourceManager.h"

namespace switchfield {

namespace {
void fill(int x, int y, int w, int h, SDL_Color c)
{
    if (!blitdest || w <= 0 || h <= 0)
        return;
    const SDL_Rect rect {x, y, w, h};
    SDL_FillSurfaceRect(blitdest, &rect, SDL_MapSurfaceRGB(blitdest, c.r, c.g, c.b));
}
} // namespace

float knobStop(size_t index, size_t count)
{
    return count > 1 ? static_cast<float>(index) / static_cast<float>(count - 1) : 0.0f;
}

void draw(gfxSprite* spr, short x, short y, short width, short indent, short adjustmentY, bool selected, bool locked,
    const std::string& name, float knob, const std::string& value)
{
    //The select fields' pipe: its name, the joint, then the slider where their value would be
    gfxSprite* body = locked ? &rm->spr_selectfielddisabled : spr;
    const short row = selected ? (locked ? adjustmentY + 32 : 32) : adjustmentY;
    body->draw(x, y, {0, row, indent - 16, 32});
    body->draw(x + indent - 16, y, {0, (selected ? 96 : 64), 32, 32});
    body->draw(x + indent + 16, y, {528 - width + indent, row, width - indent - 16, 32});
    rm->menu_font_large.drawScrolling(x + 16, y + 5, indent - 8, name.c_str(), selected);
    if (value.empty())
        return;

    //The groove: cut into the pipe, a darker green (a dark rim, a shade along its top)
    constexpr int GW = 58;
    constexpr int GH = 10;
    const int gx = x + indent + 22;
    const int gy = y + 11;
    const SDL_Color dark {16, 24, 48, 255};
    fill(gx + 2, gy, GW - 4, GH, dark);
    fill(gx, gy + 2, GW, GH - 4, dark);
    fill(gx + 2, gy + 2, GW - 4, GH - 4, {40, 104, 32, 255});
    fill(gx + 2, gy + 2, GW - 4, 2, {24, 72, 20, 255});

    //The knob: a gold block (a coin's), taller than the groove, riding on it at the value (sliding
    //there), with a shade and a grip line
    constexpr int KW = 16;
    constexpr int KH = 22;
    const int kx = gx - 2 + static_cast<int>(knob * static_cast<float>(GW + 4 - KW) + 0.5f);
    const int ky = y + 5;
    const SDL_Color face = locked ? SDL_Color {200, 196, 184, 255} : SDL_Color {248, 208, 48, 255};
    const SDL_Color shade = locked ? SDL_Color {150, 146, 136, 255} : SDL_Color {200, 136, 16, 255};
    fill(kx + 2, ky, KW - 4, KH, dark);
    fill(kx, ky + 2, KW, KH - 4, dark);
    fill(kx + 2, ky + 2, KW - 4, KH - 4, face);
    fill(kx + 2, ky + KH - 6, KW - 4, 4, shade);
    fill(kx + KW / 2 - 1, ky + 6, 2, KH - 14, shade);

    //The value's name after it
    const int tx = gx + GW + 10;
    const int room = x + width - 14 - tx;
    if (rm->menu_font_large.getWidth(value) <= room)
        rm->menu_font_large.draw(tx, y + 5, value);
    else
        rm->menu_font_small.drawChopRight(tx, y + 9, room, value);
}

} // namespace switchfield
