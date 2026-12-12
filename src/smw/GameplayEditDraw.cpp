// The Map Maker (GameplayEdit.cpp): its pictures, the cursors' gloves, the palette and its tabs, the
// strip, the layer view, the brush card

#include "GSGameplay.h"

#include "CmdArgs.h"
#include "ResourceManager.h"
#include "path.h"
#include "player.h"
#include "ui/MI_MenuPanel.h"
#include "ui/SmwTheme.h"

#include "GSGameplayInternal.h"
#include "GameplayEditInternal.h"

#include <algorithm>
#include <map>
#include <cmath>
#include <string>
#include <vector>

namespace mapmaker {

// ---- Drawing

const gfxSprite& mapItemsPicture()
{
    static gfxSprite picture;
    if (!picture)
        picture = ImageLoader(convertPath("gfx/leveleditor/leveleditor_mapitems.png")).create();
    return picture;
}

const gfxSprite& warpsPicture()
{
    static gfxSprite picture;
    if (!picture)
        picture = ImageLoader(convertPath("gfx/leveleditor/leveleditor_warp.png")).create();
    return picture;
}

// The level editor's pictures (gfx/leveleditor), loaded once
const gfxSprite& editorPicture(const char* file)
{
    static std::map<std::string, gfxSprite> pictures;
    gfxSprite& picture = pictures[file];
    if (!picture)
        picture = ImageLoader(convertPath(std::string("gfx/leveleditor/") + file)).create();
    return picture;
}

// A tool's small badge (by a builder's cursor, 16 by 16; `scale` 2: 32 by 32): pixel art as SMB3's sprites
// are drawn (black outlines, flat colors, white shaded in its sky blue): a pencil, a rectangle, a paint
// bucket, copy (two pages), paste (a clipboard)
void drawToolBadge(int tool, int x, int y, int scale)
{
    static const std::vector<const char*> ART[TOOLS] = {
        {"............KKK.", "...........KRRRK", "..........KWRRRK", ".........KSWRRK.", "........KYSSSK..", ".......KYYOSK...",
            "......KYYOOK....", ".....KYYOOK.....", "....KYYOOK......", "...KTYOOK.......", "...KTTOK........", "..KTTTTK........",
            "..KKTTK.........", ".KKKKK..........", ".KK.............", "................"},
        {"................", ".KKKKKKKKKKKKKK.", ".KWWWWWWWWWWWWK.", ".KWWKKKKKKKKSSK.", ".KWWK......KSSK.", ".KWWK......KSSK.",
            ".KWWK......KSSK.", ".KWWK......KSSK.", ".KWWK......KSSK.", ".KWWK......KSSK.", ".KWWK......KSSK.", ".KWWKKKKKKKKSSK.",
            ".KWSSSSSSSSSSSK.", ".KKKKKKKKKKKKKK.", "................", "................"},
        {"................", "....KKKKKK......", "...KS....SK.....", "..KS......SK....", ".KKKKKKKKKKKK...", ".KUUUWUUUUUUK...",
            ".KUUUUUUUUUUKK..", ".KWWWWWWWWWSKUK.", "..KWWWWWWWSKKUK.", "..KWWWWWWWSK.KUK", "..KWWWWWWWSK.KUK", "...KWWWWWSK..KK.",
            "...KKKKKKKK.....", "................", "................", "................"},
        {"KKKKKKKKK.......", "KWWWWWWSK.......", "KWUUUUUSK.......", "KWWWWWWSK.......", "KWUUUKKKKKKKKKK.", "KWWWWKWWWWWWWSK.",
            "KWUUUKWUUUUUUSK.", "KWWWWKWWWWWWWSK.", "KWUUUKWUUUUUUSK.", "KWWWWKWWWWWWWSK.", "KSSSSKWUUUUUSSK.", "KKKKKKWWWWWWWSK.",
            ".....KWUUUUUUSK.", ".....KWWWWWWWSK.", ".....KSSSSSSSSK.", ".....KKKKKKKKKK."},
        {"......KKKK......", "....KKWWWWKK....", ".KKKSWWWWWWSKKK.", ".KYOKKKKKKKKOBK.", ".KYOWWWWWWWSOBK.", ".KYOWUUUUUWSOBK.",
            ".KYOWWWWWWWSOBK.", ".KYOWUUUUUWSOBK.", ".KYOWWWWWWWSOBK.", ".KYOWUUUWWWSOBK.", ".KYOWWWWWWWSOBK.", ".KYOSSSSSSSSOBK.",
            ".KYOOOOOOOOOOBK.", ".KBBBBBBBBBBBBK.", "..KKKKKKKKKKKK..", "................"},
    };
    //(SMB3's colors)
    static const std::vector<prompts::Ink> INKS = {{'K', {0, 0, 0, 255}}, {'W', {252, 252, 252, 255}}, {'S', {164, 228, 252, 255}},
        {'U', {0, 120, 248, 255}}, {'Y', {248, 184, 0, 255}}, {'O', {216, 96, 0, 255}}, {'T', {252, 224, 168, 255}},
        {'R', {216, 40, 0, 255}}, {'B', {136, 64, 0, 255}}};
    prompts::art(x, y, ART[tool % TOOLS], INKS, std::max(1, scale));
}

// A tool's picture (32 by 32: the toolbar's, the palette's tools page), made of the game's own sprites: the
// blocks (their small sizes), the builders' glove, a white arrow; the pencil drawn as the blocks are. The
// pencil; the rectangle: a box of bricks in a drag's corners; the fill: a patch of bricks the
// glove touched once; copy: two ? blocks; paste: a ? block put down
void drawToolIcon(int tool, int x, int y, SDL_Color cuff)
{
    const SDL_Color black {0, 0, 0, 255}, white {252, 252, 252, 255};
    auto question = [&](int bx, int by) { rm->spr_blocks[1].draw(bx, by, {16, 0, 16, 16}); };
    auto small = [&](int bx, int by) { rm->spr_blocks[2].draw(bx, by, {0, 0, 8, 8}); };
    auto glove = [&](int gx, int gy) { prompts::art(gx, gy, prompts::gloveArt(), prompts::gloveInks(cuff), 1); };
    //(a corner of a drag's frame: white, 2 wide, its black edge)
    auto corner = [&](int cx, int cy, int dx, int dy) {
        prompts::fill(cx - (dx < 0 ? 6 : 0), cy, 7, 2, white);
        prompts::fill(cx, cy - (dy < 0 ? 6 : 0), 2, 7, white);
    };
    switch (tool % TOOLS) {
    case ToolPencil: {
        //(the pencil: drawn as the blocks are, in their doubled pixels: black outline, their yellows for its
        //body, a white shine)
        static const std::vector<const char*> PENCIL = {"................", "............KKK.", "..........KPPPRK", ".........KPPRRK.", "........KWWSGK..", ".......KWSSGK...", "......KYYMDK....", ".....KYWMDK.....", "....KYYMDK......", "...KYYMDK.......", "..KYYMDK........", ".KTTTUK.........", "KTUK............", "KK..............", "................", "................"};
        static const std::vector<prompts::Ink> INKS = {{'K', {0, 0, 0, 255}}, {'Y', {247, 212, 0, 255}}, {'M', {203, 151, 0, 255}},
            {'D', {151, 109, 0, 255}}, {'W', {247, 247, 247, 255}}, {'S', {200, 200, 200, 255}}, {'G', {136, 136, 136, 255}},
            {'P', {248, 160, 176, 255}}, {'R', {208, 72, 104, 255}}, {'T', {248, 216, 160, 255}}, {'U', {200, 144, 88, 255}}};
        prompts::art(x, y, PENCIL, INKS, 2);
        break;
    }
    case ToolRectangle:
        //(the rectangle: three by three small bricks, a drag's four corners round them)
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++)
                small(x + 4 + c * 8, y + 4 + r * 8);
        corner(x + 1, y + 1, 1, 1);
        corner(x + 29, y + 1, -1, 1);
        corner(x + 1, y + 29, 1, -1);
        corner(x + 29, y + 29, -1, -1);
        break;
    case ToolFill: {
        //(the fill: a round patch of small bricks, the glove pressing in its middle)
        static const char* const PATCH[4] = {".XX.", "XXXX", "XXXX", ".XX."};
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                if (PATCH[r][c] == 'X')
                    small(x + c * 8, y + r * 8);
        glove(x + 12, y + 12);
        break;
    }
    case ToolCopy:
        //(copy: a ? block, and the same again)
        question(x + 2, y + 2);
        prompts::fill(x + 12, y + 12, 18, 18, black);
        question(x + 14, y + 14);
        break;
    case ToolPaste:
        //(paste: a white arrow down, a ? block where it points)
        prompts::fill(x + 12, y + 1, 8, 10, black);
        prompts::fill(x + 6, y + 9, 20, 4, black);
        prompts::fill(x + 8, y + 13, 16, 2, black);
        prompts::fill(x + 10, y + 15, 12, 2, black);
        prompts::fill(x + 12, y + 17, 8, 2, black);
        prompts::fill(x + 14, y + 2, 4, 9, white);
        prompts::fill(x + 8, y + 10, 16, 2, white);
        prompts::fill(x + 10, y + 12, 12, 2, white);
        prompts::fill(x + 12, y + 14, 8, 2, white);
        prompts::fill(x + 14, y + 16, 4, 2, white);
        question(x + 8, y + 16);
        break;
    }
}

const gfxSprite& hazardsPicture()
{
    static gfxSprite picture;
    if (!picture)
        picture = ImageLoader(convertPath("gfx/leveleditor/leveleditor_maphazard_buttons.png")).create();
    return picture;
}

// A tileset's tile, a block, a map item, a warp, a hazard or a platform (its number: `index`; a warp's:
// its connection + 10 x its direction; a hazard's: its type; a platform's: its path) at x, y (the
// brush, the palette)

void drawBrushPiece(uint8_t kind, const TilesetTile& tile, short index, int x, int y)
{
    if (kind == BrushType) {
        //(the level editor's picture of the type: solid an X, on top triangles, ice a snowflake, death a
        //skull or arrows to its deadly sides; the tiles' own: a tile, an arrow down to it)
        const int type = index % TILE_TYPES;
        if (type == 0) {
            prompts::fill(x + 6, y + 12, 20, 16, SDL_Color {120, 120, 136, 255});
            prompts::fill(x + 8, y + 14, 16, 12, SDL_Color {168, 168, 184, 255});
            prompts::fill(x + 14, y + 2, 4, 6, SDL_Color {248, 248, 248, 255});
            prompts::fill(x + 11, y + 6, 10, 2, SDL_Color {248, 248, 248, 255});
            prompts::fill(x + 13, y + 8, 6, 2, SDL_Color {248, 248, 248, 255});
        } else {
            editorPicture("leveleditor_transparent_tiles.png").draw(x, y, {(type - 1) * TILESIZE, 0, TILESIZE, TILESIZE});
        }
        return;
    }
    if (kind == BrushSpawn) {
        //(the level editor's: a crossed cell, everyone's gray, a team's its color; the items' own)
        const int k = index % SPAWN_KINDS;
        if (k == 5)
            editorPicture("leveleditor_noitemspawntile.png").draw(x, y, {0, 0, TILESIZE, TILESIZE});
        else
            editorPicture("leveleditor_nospawntile.png").draw(x, y, {k * TILESIZE, 0, TILESIZE, TILESIZE});
        return;
    }
    if (kind == BrushModeObject) {
        //(the game's own, small: a race goal's flag pole and its number; a team's flag base)
        if (index < 8) {
            rm->spr_racegoal.drawStretch({0, 0, 68, 54}, blitdest, {x, y + 4, TILESIZE, 26});
            rm->spr_racetext.draw(x + TILESIZE - 14, y + TILESIZE - 16, {(index + 1) * 16, 0, 16, 16});
        } else {
            rm->spr_flagbases.drawStretch({((index - 8) & 3) * 48, 0, 48, 48}, blitdest, {x, y, TILESIZE, TILESIZE});
        }
        return;
    }
    if (kind == BrushHazard) {
        hazardsPicture().draw(x + 4, y + 4, {(index % HAZARD_TYPES) * 24, 32, 24, 24});
    } else if (kind == BrushPlatform) {
        //(the tile it's made of, its path's mark)
        if (tile.iID >= 0)
            if (CTileset* tileset = g_tilesetmanager->tileset(static_cast<size_t>(tile.iID)))
                tileset->draw(DrawSize::Ingame, CTilesetManager::rect(DrawSize::Ingame, tile.iCol, tile.iRow), blitdest, SDL_Rect {x, y, TILESIZE, TILESIZE});
        //(its path: a line, a line on round the screen, a circle; the level editor's pictures)
        prompts::fill(x + 5, y + 5, 22, 22, SDL_Color {16, 24, 48, 255});
        editorPicture("leveleditor_pathtype_buttons.png").draw(x + 6, y + 6, {2 + (index % PLATFORM_KINDS) * 24, 34, 20, 20});
    } else if (kind == BrushWarp) {
        warpsPicture().draw(x, y, {(index % WARP_CONNECTIONS) * TILESIZE, (index / WARP_CONNECTIONS) * TILESIZE, TILESIZE, TILESIZE});
    } else if (kind == BrushBlock) {
        rm->spr_blocks[0].draw(x, y, blockPicture(static_cast<short>(index & 63), !(index & 64)));
        if (index & 128)
            rm->menu_font_small.drawRightJustified(x + TILESIZE - 2, y + TILESIZE - 15, "H");
    } else if (kind == BrushItem) {
        mapItemsPicture().draw(x, y, {index * TILESIZE, 0, TILESIZE, TILESIZE});
    } else if (tile.iID == TILESETANIMATED) {
        //(its frames side by side: the first; its row iCol, its column iRow, as the map keeps them)
        const int frame = static_cast<int>((animClock() / 133) % 4);
        rm->spr_tileanimation[0].draw(x, y, {(tile.iCol * 4 + frame) * TILESIZE, tile.iRow * TILESIZE, TILESIZE, TILESIZE});
    } else if (tile.iID >= 0) {
        if (CTileset* tileset = g_tilesetmanager->tileset(static_cast<size_t>(tile.iID)))
            tileset->draw(DrawSize::Ingame, CTilesetManager::rect(DrawSize::Ingame, tile.iCol, tile.iRow), blitdest,
                SDL_Rect {x, y, TILESIZE, TILESIZE});
    }
}

// A frame round a cell, two pixels: dark outside, `light` inside (it shows on anything)
void cellFrame(int x, int y, int w, int h, SDL_Color light)
{
    const SDL_Color dark {16, 24, 48, 255};
    prompts::fill(x - 2, y - 2, w + 4, 2, dark);
    prompts::fill(x - 2, y + h, w + 4, 2, dark);
    prompts::fill(x - 2, y, 2, h, dark);
    prompts::fill(x + w, y, 2, h, dark);
    prompts::fill(x, y, w, 2, light);
    prompts::fill(x, y + h - 2, w, 2, light);
    prompts::fill(x, y + 2, 2, h - 4, light);
    prompts::fill(x + w - 2, y + 2, 2, h - 4, light);
}

// The clock of the hands' and the pictures' motion: the wall clock's; the autotest's run as fast as it
// goes (no --at-realtime), a drawn frame a 60th of a second (its screenshots as a person would see them)
Uint64 s_drawnFrames = 0;
Uint64 animClock()
{
    if (cmd::g_autotest.enabled && cmd::g_autotest.realtime == 0)
        return s_drawnFrames * 16;
    return SDL_GetTicks();
}

// A builder's hand: the level editor's glove (Mario Paint's), white, pointing up and left, its cuff in
// the player's color, its fingertip at the middle of the builder's cell (cx, cy: the cell's top left),
// the player's name on a tag beside it; the cell framed in the color. Drawn only: nothing of it is the
// match's; its motion is by the clock (the same at any frame rate):
//  - it glides to the cell (eased; a jump across the screen snaps), a short trail behind it fast
//  - the cell's frame pops: a little wider as the hand gets there, snapping to the cell
//  - a button held: the hand dips on a spring (overshooting a little, bouncing back as it's let go), the
//    finger bending at the bottom, a mark where it touches
//  - a press: sparks out from the fingertip, white and the color, shrinking as they go
//  - still a while: a slow bob, a tap of the finger now and then
//  - the tag follows the hand a little behind; the hand pops in, a sparkle round it, as building starts
void drawGlove(int slot, SDL_Rect cell, SDL_Point tip, SDL_Color color, const std::string& label, bool down, bool snap)
{
    const int cx = cell.x, cy = cell.y;
    struct Glove {
        float x = 0, y = 0;            // the fingertip as drawn
        float tagX = 0, tagY = 0;
        float dip = 0, dipVel = 0;     // the press's spring (1: down)
        int cellX = -1, cellY = -1, cellW = 0, cellH = 0;
        Uint64 lastMs = 0, movedMs = 0, pressMs = 0, tapMs = 0, appearMs = 0, arriveMs = 0;
        bool down = false;
        float trail[6][2] {};
        int trailAt = 0;
    };
    static Glove gloves[4];
    Glove& g = gloves[slot & 3];
    const Uint64 now = animClock();
    const float tx = static_cast<float>(tip.x), ty = static_cast<float>(tip.y);

    //(not drawn a while: it appears where it is, popping in)
    if (g.lastMs == 0 || now - g.lastMs > 400) {
        g.x = g.tagX = tx;
        g.y = g.tagY = ty;
        g.dip = g.dipVel = 0;
        g.appearMs = g.movedMs = g.tapMs = now;
        for (auto& point : g.trail) {
            point[0] = tx;
            point[1] = ty;
        }
    }
    const float dt = std::clamp(static_cast<float>(now - g.lastMs) / 1000.0f, 0.0f, 0.05f);
    g.lastMs = now;
    if (cx != g.cellX || cy != g.cellY || cell.w != g.cellW || cell.h != g.cellH) {
        //(a new cell: the frame pops; round the screen's edge: the hand is there at once)
        if (g.cellX >= 0 && std::abs(cx - g.cellX) > App::screenWidth / 2) {
            g.x = tx;
            g.y = ty;
        }
        g.cellX = cx;
        g.cellY = cy;
        g.cellW = cell.w;
        g.cellH = cell.h;
        g.movedMs = g.arriveMs = now;
    }

    //The glide: eased toward the cell (a time constant of 40 ms), the tag slower behind it
    const float follow = 1.0f - std::exp(-dt / 0.04f);
    const float tagFollow = 1.0f - std::exp(-dt / 0.09f);
    g.x += (tx - g.x) * follow;
    g.y += (ty - g.y) * follow;
    if (snap) {
        g.x = tx;    //(the mouse's: on the pointer, exactly)
        g.y = ty;
    }
    g.tagX += (g.x - g.tagX) * tagFollow;
    g.tagY += (g.y - g.tagY) * tagFollow;
    g.trail[g.trailAt][0] = g.x;
    g.trail[g.trailAt][1] = g.y;
    g.trailAt = (g.trailAt + 1) % 6;

    //The press: a spring to 1 (held) or 0, a little under critical damping (it overshoots a touch)
    if (down && !g.down)
        g.pressMs = now;
    g.down = down;
    const bool idle = !snap && !down && now - g.movedMs > 900 && now - g.pressMs > 900;
    if (idle && now - g.tapMs > 2600) {
        g.tapMs = now;
        g.dipVel += 9.0f;    //(a tap of the finger, now and then)
    }
    const float target = down ? 1.0f : 0.0f;
    g.dipVel += ((target - g.dip) * 520.0f - g.dipVel * 26.0f) * dt;
    g.dip = std::clamp(g.dip + g.dipVel * dt, -0.4f, 1.3f);

    //The bob, still a while: a slow wave, faded in
    float bob = 0;
    if (idle) {
        const float t = static_cast<float>(now - g.movedMs - 900) / 1000.0f;
        bob = std::sin(t * 2.0f * 3.14159265f * 0.8f) * 2.0f * std::min(1.0f, t / 0.4f);
    }

    const int fx = static_cast<int>(std::lround(g.x));
    const int fy = static_cast<int>(std::lround(g.y + bob + g.dip * 5.0f));

    //The cell's frame: popped wide as the hand gets there, snapping in (eased out)
    {
        const float t = std::min(1.0f, static_cast<float>(now - g.arriveMs) / 140.0f);
        const int grow = static_cast<int>(std::lround(6.0f * (1.0f - t) * (1.0f - t)));
        cellFrame(cx - grow, cy - grow, cell.w + grow * 2, cell.h + grow * 2, color);
    }

    //The trail: dots where the hand was, the oldest smallest (fast only)
    const float speed = std::hypot(tx - g.x, ty - g.y);
    if (speed > 10.0f) {
        for (int k = 1; k <= 3; k++) {
            const float* point = g.trail[(g.trailAt + 6 - 1 - k * 2) % 6];
            const int size = 5 - k;
            prompts::fill(static_cast<int>(point[0]) - size / 2, static_cast<int>(point[1]) - size / 2, size, size, k == 1 ? SDL_Color {255, 255, 255, 255} : color);
        }
    }

    //(where it touches, held: a dark mark under the fingertip)
    if (g.dip > 0.6f) {
        prompts::fill(fx - 4, static_cast<int>(ty) + 6, 8, 2, theme::shade(color, 45));
        prompts::fill(fx - 2, static_cast<int>(ty) + 5, 4, 1, theme::shade(color, 45));
    }

    const std::vector<prompts::Ink> inks = prompts::gloveInks(color);
    //(popping in: a size bigger for a moment)
    const bool popping = now - g.appearMs < 90;
    const int scale = popping ? 3 : 2;
    if (g.dip > 0.5f) {
        //(the finger bent: its tip drawn shorter)
        prompts::art(fx - 5 * scale / 2, fy - scale / 2 + 4, prompts::gloveArt(true), inks, scale);
    } else {
        prompts::art(fx - 5 * scale / 2, fy - scale / 2, prompts::gloveArt(), inks, scale);
    }

    //Sparks: a press's, eight out from the fingertip (white and the color, shrinking); popping in, a ring
    auto sparks = [&](Uint64 since, float reach, int count) {
        const float t = static_cast<float>(now - since) / 260.0f;
        if (since == 0 || t >= 1.0f)
            return;
        const float eased = 1.0f - (1.0f - t) * (1.0f - t);
        const float r = 5.0f + reach * eased;
        const int size = std::max(1, static_cast<int>(std::lround(4.0f * (1.0f - t))));
        for (int k = 0; k < count; k++) {
            const float a = static_cast<float>(k) * 2.0f * 3.14159265f / static_cast<float>(count) - 3.14159265f / 2.0f;
            const int px = static_cast<int>(g.x + std::cos(a) * r), py = static_cast<int>(ty + std::sin(a) * r);
            prompts::fill(px - size / 2 - 1, py - size / 2 - 1, size + 2, size + 2, {0, 0, 0, 255});
            prompts::fill(px - size / 2, py - size / 2, size, size, k % 2 ? color : SDL_Color {255, 255, 255, 255});
        }
    };
    sparks(g.pressMs, 20.0f, 8);
    sparks(g.appearMs, 30.0f, 12);

    //The tag: the player's name in its color, a little behind the hand (none: one builder alone)
    if (label.empty())
        return;
    const int w = rm->menu_font_small.getWidth(label.c_str()) + 6;
    const int lx = std::min(static_cast<int>(g.tagX) + 22, App::screenWidth - w);
    const int ly = std::min(static_cast<int>(g.tagY + bob) + 26, App::screenHeight - 16);
    prompts::fill(lx + 2, ly, w - 4, 16, {0, 0, 0, 255});
    prompts::fill(lx, ly + 2, w, 12, {0, 0, 0, 255});
    prompts::fill(lx + 2, ly + 2, w - 4, 12, color);
    prompts::fill(lx + 2, ly + 2, w - 4, 2, theme::shade(color, 140));
    rm->menu_font_small.draw(lx + 3, ly + 1, label.c_str());
}

// The players' colors, for their cursors and names (red, green, yellow, blue)
SDL_Color slotColor(int slot)
{
    static const SDL_Color COLORS[SLOTS] {{232, 64, 48, 255}, {64, 200, 64, 255}, {248, 200, 40, 255}, {64, 136, 240, 255}};
    return COLORS[slot & 3];
}
MouseState s_mouse;
SDL_Rect s_pauseRowRect[6] {};    // the pause menu's rows and players (the mouse's)
SDL_Rect s_recentRect[MAP_MAKER_RECENT] {};    // the mouse's builder's recent brushes, drawn by its card (k: k nexts on)
SDL_Rect s_toolRect[5] {};                     // ... its toolbar's tools, layers, and the whole bar (a click there
SDL_Rect s_layerRect[4] {};                    // doesn't paint the map under it)
SDL_Rect s_toolbarRect {};
int s_recentShown = 0;
SDL_Rect s_pauseChipRect[SLOTS] {};
bool s_pauseClick = false, s_pauseRightClick = false, s_pauseMoved = false;
int s_pauseClickX = 0, s_pauseClickY = 0;
bool s_cursorShown = false;

// The palette's places (drawn last, for the mouse's builder): a cell (px, py) or a tab
bool inRect(const SDL_Point& p, const SDL_Rect& r)    // (the Xbox's SDL hasn't SDL_PointInRect)
{
    return p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h;
}
std::vector<PaletteHit> s_paletteHits;
SDL_Rect s_stripRect {};

// The builder the mouse steers: this machine's keyboard player's, else its first builder's
int mouseSlot()
{
    int first = -1;
    for (int slot = 0; slot < SLOTS; slot++) {
        if (!localHuman(slot) || !building(slot))
            continue;
        const CInputPlayerControl* control = game_values.playerInput.inputControls[deviceOf(slot) & 3];
        if (control && control->iDevice == DEVICE_KEYBOARD_ID)
            return slot;
        if (first < 0)
            first = slot;
    }
    return first;
}

// One parts window on a machine's screen, however many of its players have theirs open: the first's (by
// slot), the window's; the others' go to its page and their hands pick in it too (paletteOwner,
// inputByte). Another machine's builders' windows are on their own screens
int s_windowSlot = -1;          // whose window this frame's is
bool s_mouseInWindow = false;   // the mouse's builder is in it (its clicks go there)
std::vector<PaletteHit> s_windowHits;    // its cells this frame (other hands are placed by them)
bool s_paletteCellShown[SLOTS] {};       // a builder's hand has its cell in the window this frame

// This machine's parts window's builder: its first player (by slot) with theirs open; -1 none
int paletteOwner(const CGM_MapMaker& m)
{
    for (int slot = 0; slot < SLOTS; slot++)
        if (building(slot) && localHuman(slot) && m.builders[slot].palette)
            return slot;
    return -1;
}

// Whether the window's mouse hits are recorded: its owner's, if the mouse's builder is in it
bool recordsMouse(int slot)
{
    return slot == s_windowSlot ? s_mouseInWindow : slot == mouseSlot();
}

void paletteHit(int slot, int x, int y, int w, int h, int px, int py, int tab)
{
    if (recordsMouse(slot))
        s_paletteHits.push_back({{x, y, w, h}, static_cast<short>(px), static_cast<short>(py), static_cast<short>(tab)});
    if (slot == s_windowSlot)
        s_windowHits.push_back({{x, y, w, h}, static_cast<short>(px), static_cast<short>(py), static_cast<short>(tab)});
}

// What a builder's palette has chosen: the hand's (drawn over the strip) rectangle and where it touches
SDL_Rect s_paletteCell[SLOTS] {};
SDL_Point s_paletteTip[SLOTS] {};

void paletteSelect(int slot, int x, int y, int w, int h, int tipX, int tipY)
{
    s_paletteCell[slot & 3] = SDL_Rect {x, y, w, h};
    s_paletteTip[slot & 3] = SDL_Point {tipX >= 0 ? tipX : x + w / 2, tipY >= 0 ? tipY : y + h / 2};
    s_paletteCellShown[slot & 3] = true;
}

// A builder's palette: a strip of three rows of the page, always at the bottom of the screen (it doesn't
// move about with the cursor), its page's name in a bar over it
// The palette's tabs, along its top, in groups: a group's name a tab; the open group's pages its tabs
// instead, in a band of the player's color, the open page bright (a window round them, if they don't
// all fit)
void drawTabs(int slot, int tab, int y)
{
    constexpr int PAD = 8, H = 18;
    struct Piece {
        int tab;            // the tab it opens (a group's: its first)
        std::string name;
        int kind;           // 0 a group, 2 a page of the open group, 3 the open group (one page)
        int w;
    };
    std::vector<Piece> pieces;
    size_t openPiece = 0;
    for (const TabGroup& g : TAB_GROUPS) {
        const bool here = tab >= g.first && tab < g.first + g.count;
        if (here && g.count > 1) {
            for (int k = 0; k < g.count; k++) {
                if (g.first + k == tab)
                    openPiece = pieces.size();
                pieces.push_back({g.first + k, TAB_NAMES[g.first + k], 2, 0});
            }
        } else {
            if (here)
                openPiece = pieces.size();
            pieces.push_back({g.first, g.name, here ? 3 : 0, 0});
        }
    }
    int total = 0;
    for (Piece& piece : pieces) {
        piece.w = rm->menu_font_small.getWidth(piece.name.c_str()) + PAD * 2;
        total += piece.w + 2;
    }
    int x = 4;
    if (total + 8 > App::screenWidth) {
        //(the open one in the middle, as far as the ends allow)
        int before = 0;
        for (size_t k = 0; k < openPiece; k++)
            before += pieces[k].w + 2;
        x = std::clamp(App::screenWidth / 2 - before - pieces[openPiece].w / 2, App::screenWidth - 4 - total, 4);
    }
    prompts::fill(0, y, App::screenWidth, H, SDL_Color {8, 12, 28, 255});
    const SDL_Color color = slotColor(slot), groupColor = theme::shade(slotColor(slot), 55);
    for (const Piece& piece : pieces) {
        const int w = piece.w;
        if (x + w > 0 && x < App::screenWidth) {
            const bool open = piece.kind == 3 || (piece.kind == 2 && piece.tab == tab);
            const bool inGroup = piece.kind == 2;
            const SDL_Color ink = open ? color : inGroup ? groupColor : SDL_Color {40, 52, 88, 255};
            const int top = open || inGroup ? 0 : 3;
            prompts::fill(x, y + top, w, H - top, ink);
            if (open)
                prompts::fill(x, y, w, 2, theme::shade(color, 140));
            rm->menu_font_small.drawCentered(x + w / 2, y + (top == 0 ? 2 : 4), piece.name.c_str());
            paletteHit(slot, x, y, w, H, 0, 0, piece.tab);
        }
        //(the open group's pages joined: the band unbroken between them)
        if (piece.kind == 2 && &piece != &pieces.back() && (&piece + 1)->kind == 2)
            prompts::fill(x + w, y, 2, H, groupColor);
        x += w + 2;
    }
    //(more to the side: an arrow)
    if (total + 8 > App::screenWidth) {
        rm->menu_font_small.draw(2, y + 3, "<");
        rm->menu_font_small.drawRightJustified(App::screenWidth - 2, y + 3, ">");
        //(the mouse: the arrows, the tab before and after; the tabs' row wheeled, the same)
        paletteHit(slot, 0, y, 12, H, 0, 0, std::max(0, tab - 1));
        paletteHit(slot, App::screenWidth - 12, y, 12, H, 0, 0, std::min(CYCLE_TABS - 1, tab + 1));
    }
    paletteHit(slot, 0, y, App::screenWidth, H, 0, 0, TAB_WHEEL);
}

void drawStrip(int slot, const MapMakerBuilder& b)
{
    constexpr int TABS_H = 18;
    const int h = STRIP_ROWS * TILESIZE + 24 + TABS_H;
    const int stripTop = App::screenHeight - h;
    prompts::fill(0, stripTop, App::screenWidth, h, SDL_Color {16, 24, 48, 255});
    if (recordsMouse(slot)) {
        s_paletteHits.clear();
        s_stripRect = {0, stripTop, App::screenWidth, h};
    }
    drawTabs(slot, tabOfPage(b.page), stripTop);
    const int top = stripTop + TABS_H;
    theme::statusBar(0, top, App::screenWidth, 24);
    static const char* const DIRECTIONS[4] = {"up", "right", "down", "left"};
    std::string title = "P" + std::to_string(slot + 1) + "  Items";
    if (onPage(b, PageItems)) {
        MapMakerBuilder item = b;
        item.brush = BrushItem;
        item.item = static_cast<short>(b.px);
        title = "P" + std::to_string(slot + 1) + "  " + brushName(item);
    }
    if (onBlocksPage(b)) {
        bool on = true;
        const short type = blockOfCell(b.px, b.py, on);
        title = "P" + std::to_string(slot + 1) + "  " + BLOCK_NAMES[type % 30] + (type >= 7 && type <= 14 ? (on ? ", on" : ", off") : "")
            + (hideable(type) && b.blockHidden ? " (hidden)" : "");
    }
    if (onModeObjectsPage(b))
        title = "P" + std::to_string(slot + 1) + (b.py == 0 ? "  Race goal " + std::to_string(b.px + 1) : "  Flag base, team " + std::to_string(b.px + 1))
            + " (B: back to random)";
    if (onContentsPage(b)) {
        int count = 0;
        for (int k = 0; k < NUM_POWERUPS; k++)
            count += (b.mix >> k) & 1;
        title = "P" + std::to_string(slot + 1) + "  ? Block: " + (b.py == 0 ? (b.px == 0 ? std::string("random (the usual mix)") : ITEM_SET_NAMES[b.px - 1])
            : "mix of " + std::to_string(count));
    }
    if (onWarpsPage(b))
        title = "P" + std::to_string(slot + 1) + "  Warp " + std::to_string(b.px + 1) + ", " + DIRECTIONS[b.py & 3];    //(a number's warps go to each other)
    if (onToolsPage(b))
        title = "P" + std::to_string(slot + 1) + "  " + TOOL_NAMES[b.px % TOOLS];
    if (onTypesPage(b))
        title = "P" + std::to_string(slot + 1) + "  Type: " + TILE_TYPE_NAMES[b.px % TILE_TYPES];
    if (onAnimatedPage(b))
        title = "P" + std::to_string(slot + 1) + "  Animated tiles";
    if (onWeatherPage(b)) {
        const CGM_MapMaker* m = mode();
        const bool on = m && (m->eyecandy[b.py % 3] >> (b.px % WEATHERS)) & 1;
        title = "P" + std::to_string(slot + 1) + "  " + WEATHER_NAMES[b.px % WEATHERS] + " " + WEATHER_LAYERS[b.py % 3] + (on ? ": on" : ": off");
    }
    if (onSpawnsPage(b))
        title = "P" + std::to_string(slot + 1) + "  " + SPAWN_NAMES[b.px % SPAWN_KINDS];
    if (onHazardsPage(b))
        title = "P" + std::to_string(slot + 1) + "  " + HAZARD_NAMES[b.px % HAZARD_TYPES];
    if (onPlatformsPage(b))
        title = "P" + std::to_string(slot + 1) + "  Platform: " + PLATFORM_KIND_NAMES[b.px % PLATFORM_KINDS];
    if (onBackgroundsPage(b) || onMusicPage(b)) {
        const int count = onBackgroundsPage(b) ? static_cast<int>(backgrounds().count()) : static_cast<int>(MusicCategory::COUNT);
        const std::string name = onBackgroundsPage(b)
            ? (backgrounds().count() ? backgrounds().at(static_cast<size_t>(b.px)).stem().string() : std::string("-"))
            : std::string(to_string(static_cast<MusicCategory>(b.px)));
        title = "P" + std::to_string(slot + 1) + (onBackgroundsPage(b) ? "  Background: " : "  Music: ") + name + "  (" + std::to_string(b.px + 1) + "/" + std::to_string(count) + ")";
    } else if (b.page < static_cast<int>(tilesetCount())) {
        const CTileset* tileset = g_tilesetmanager->tilesetInfo(static_cast<size_t>(b.page));
        title = "P" + std::to_string(slot + 1) + "  " + (tileset ? tileset->name() : std::string()) + "  (" + std::to_string(b.page + 1) + "/"
            + std::to_string(tilesetCount()) + ")";
    }
    //(the player's number in its color, then what's chosen)
    {
        const std::string tag = "P" + std::to_string(slot + 1);
        const int tw = rm->menu_font_small.getWidth(tag.c_str()) + 8;
        prompts::fill(6, top + 4, tw, 16, slotColor(slot));
        rm->menu_font_small.draw(10, top + 5, tag.c_str());
        const std::string rest = title.size() > tag.size() ? title.substr(tag.size()) : std::string();
        rm->menu_font_small.draw(10 + tw, top + 5, rest.c_str());
    }
    using prompts::Pad;
    using prompts::menuKey;
    //(right-aligned in the bar, the title on the left)
    //(on a setting: A changes it; changing: left/right, A done)
    const bool settings = (onHazardsPage(b) || onPlatformsPage(b)) && b.py > 0;
    const std::vector<prompts::Prompt> row = b.adjusting
        ? std::vector<prompts::Prompt> {{{Pad::Left, Pad::Right}, s_mouse.active ? std::vector<std::string> {"Wheel"}
                  : std::vector<std::string> {menuKey(prompts::MENU_LEFT), menuKey(prompts::MENU_RIGHT)}, "change"},
              {{Pad::A}, {s_mouse.active ? "LMB" : menuKey(prompts::MENU_SELECT)}, "done"}}
        : std::vector<prompts::Prompt> {{{Pad::LT, Pad::RT}, {"PgUp", "PgDn"}, "tabs"},
              {{Pad::A}, {s_mouse.active ? "LMB" : menuKey(prompts::MENU_SELECT)}, settings ? "change" : onContentsPage(b) && b.py == 1 ? "add/remove" : "take"},
              {{Pad::RB}, {"Bksp"}, "undo"}, {{Pad::B}, {s_mouse.active ? "RMB" : "Esc"}, "close"}};
    //(Y: on the tiles, the next tileset; on the blocks, hidden or not)
    std::vector<prompts::Prompt> rowY = row;
    if (!b.adjusting && b.page < static_cast<int>(tilesetCount()))
        rowY.insert(rowY.begin() + 1, prompts::Prompt {{Pad::Y}, {menuKey(prompts::MENU_SCROLL)}, "tileset"});
    else if (!b.adjusting && onBlocksPage(b))
        rowY.insert(rowY.begin() + 1, prompts::Prompt {{Pad::Y}, {menuKey(prompts::MENU_SCROLL)}, b.blockHidden ? "shown" : "hidden"});
    prompts::drawPrompts(App::screenWidth - 8 - prompts::promptsWidth(rowY, 12) / 2, top + 2, rowY, 12);

    const int rows = top + 24;
    if (onBackgroundsPage(b)) {
        //(a band of the background chosen there: left/right go through them)
        static int s_previewIndex = -1;
        static gfxSprite s_preview;
        if (s_previewIndex != b.px && backgrounds().count()) {
            s_previewIndex = b.px;
            const std::string name = backgrounds().at(static_cast<size_t>(b.px)).filename().string();
            s_preview = ImageLoader(convertPath("gfx/packs/backgrounds/" + name, gamegraphicspacklist->currentPath())).withoutColorKey().create();
        }
        if (s_preview)
            s_preview.draw(0, rows, {0, App::screenHeight / 2 - STRIP_ROWS * TILESIZE / 2, App::screenWidth, STRIP_ROWS * TILESIZE});
        paletteSelect(slot, 4, rows + 4, App::screenWidth - 8, STRIP_ROWS * TILESIZE - 8);
        paletteHit(slot, 0, rows, App::screenWidth, STRIP_ROWS * TILESIZE, b.px, 0);
        return;
    }
    if (onMusicPage(b)) {
        const std::string music = "< " + std::string(to_string(static_cast<MusicCategory>(b.px))) + " >";
        rm->menu_font_large.drawCentered(App::screenWidth / 2, rows + 36, music.c_str());
        const int w = rm->menu_font_large.getWidth(music.c_str()) + 24;
        paletteSelect(slot, App::screenWidth / 2 - w / 2, rows + 30, w, 30);
        paletteHit(slot, 0, rows, App::screenWidth, STRIP_ROWS * TILESIZE, b.px, 0);
        return;
    }
    int w = 1, ph = 1;
    pageSize(b, w, ph);
    if (onContentsPage(b)) {
        //(above: ? blocks, random and the item sets, their numbers on them; under them the powerups, the
        //item menus' order, the mix's ticked)
        const int scroll = b.py == 0 ? 0 : b.scrollX;
        for (int i = 0; i < ITEM_SET_CELLS; i++) {
            rm->spr_blocks[0].draw(i * TILESIZE, rows, {TILESIZE, 0, TILESIZE, TILESIZE});
            paletteHit(slot, i * TILESIZE, rows, TILESIZE, TILESIZE, i, 0);
            if (i > 0)
                rm->menu_font_small.drawRightJustified(i * TILESIZE + TILESIZE - 1, rows + TILESIZE - 14, std::to_string(i).c_str());
            const bool chosen = b.brush == BrushBlock && b.block == MapBlock_Powerup && (i == 0 ? b.contents == -1 : b.contents == -10 - ITEM_SETS[i - 1]);
            if (chosen)
                prompts::fill(i * TILESIZE + 2, rows + 2, 6, 6, SDL_Color {248, 200, 40, 255});
        }
        for (int i = 0; i < MAPWIDTH && scroll + i < NUM_POWERUPS; i++) {
            const short powerup = POWERUP_ORDER[scroll + i];
            const int y = rows + TILESIZE + 4;
            rm->spr_storedpoweruplarge.draw(i * TILESIZE, y, {powerup * 32, 0, 32, 32});
            paletteHit(slot, i * TILESIZE, y, TILESIZE, TILESIZE, scroll + i, 1);
            if ((b.mix >> powerup) & 1) {
                prompts::fill(i * TILESIZE + 20, y + 20, 12, 12, SDL_Color {16, 24, 48, 255});
                prompts::fill(i * TILESIZE + 22, y + 22, 8, 8, SDL_Color {64, 200, 64, 255});
            }
        }
        paletteSelect(slot, (b.px - (b.py == 0 ? 0 : scroll)) * TILESIZE, rows + (b.py == 0 ? 0 : TILESIZE + 4), TILESIZE, TILESIZE);
        return;
    }
    if (onWeatherPage(b)) {
        //(a row a layer: back, middle, front; the weathers on green)
        const CGM_MapMaker* m = mode();
        for (int layer = 0; layer < 3; layer++) {
            for (int k = 0; k < WEATHERS; k++) {
                const bool on = m && (m->eyecandy[layer] >> k) & 1;
                const int x = k * TILESIZE + 4 * TILESIZE, y = rows + layer * TILESIZE;
                //(on: green, a tick in its corner; off: dark)
                prompts::fill(x + 1, y + 1, TILESIZE - 2, TILESIZE - 2, on ? SDL_Color {48, 152, 64, 255} : SDL_Color {28, 34, 56, 255});
                editorPicture("leveleditor_eyecandy.png").draw(x, y, {k * TILESIZE, 0, TILESIZE, TILESIZE});
                paletteHit(slot, x, y, TILESIZE, TILESIZE, k, layer);
                if (on)
                    prompts::art(x + TILESIZE - 14, y + TILESIZE - 12, {"......#.", ".....#w#", "#...#w#.", "##.#w#..", "#w#w#...", ".#w#....", "..#....."},
                        {{'#', {0, 0, 0, 255}}, {'w', {255, 255, 255, 255}}}, 1);
            }
            static const char* const LAYER_MARKS[3] = {"Back", "Middle", "Front"};
            rm->menu_font_small.draw(8, rows + layer * TILESIZE + 9, LAYER_MARKS[layer]);
        }
        paletteSelect(slot, (b.px + 4) * TILESIZE, rows + b.py * TILESIZE, TILESIZE, TILESIZE);
        return;
    }
    if (onTypesPage(b) || onSpawnsPage(b)) {
        const bool types = onTypesPage(b);
        for (int i = 0; i < w; i++) {
            drawBrushPiece(types ? BrushType : BrushSpawn, b.tile, static_cast<short>(i), i * TILESIZE, rows);
            paletteHit(slot, i * TILESIZE, rows, TILESIZE, TILESIZE, i, 0);
        }
        paletteSelect(slot, b.px * TILESIZE, rows, TILESIZE, TILESIZE);
        return;
    }
    if (onToolsPage(b)) {
        //(the tools: a cell, a rectangle's outline, a filled one; the one in use dotted)
        for (int i = 0; i < TOOLS; i++) {
            const int x = i * TILESIZE, y = rows;
            const SDL_Color ink {248, 248, 248, 255};
            (void)ink;
            drawToolIcon(i, x, y, slotColor(slot));
            paletteHit(slot, x, y, TILESIZE, TILESIZE, i, 0);
            if (i == b.tool)
                prompts::fill(x + 14, y + 28, 4, 3, SDL_Color {248, 200, 40, 255});
        }
        paletteSelect(slot, b.px * TILESIZE, rows, TILESIZE, TILESIZE);
        return;
    }
    if (onHazardsPage(b) || onPlatformsPage(b)) {
        //(the types in a row; under it the settings of the one there, in two columns)
        const bool hazards = onHazardsPage(b);
        for (int i = 0; i < w; i++) {
            drawBrushPiece(hazards ? BrushHazard : BrushPlatform, b.tile, static_cast<short>(i), i * TILESIZE, rows);
            paletteHit(slot, i * TILESIZE, rows, TILESIZE, TILESIZE, i, 0);
        }
        const int type = b.px % w;
        const Setting* table = hazards ? HAZARD_SETTING[type] : PLATFORM_SETTING[type];
        const short* values = hazards ? b.hazardSet[type] : b.platformSet[type];
        if (b.py == 0)
            paletteSelect(slot, b.px * TILESIZE, rows, TILESIZE, TILESIZE);
        const int column = App::screenWidth / 3;
        for (int k = 0; k + 1 < ph; k++) {
            const int x = (k / 3) * column + 10;
            const int y = rows + TILESIZE + 6 + (k % 3) * 20;
            const bool here = b.py == k + 1;
            paletteHit(slot, x - 6, y - 2, column - 8, 18, b.px, k + 1);
            std::string text = std::string(table[k].name) + ": " + settingText(table[k], values[k]);
            if (here && b.adjusting) {
                //(being changed: sunk in, the arrows either side)
                prompts::fill(x - 6, y - 2, column - 8, 18, SDL_Color {8, 12, 28, 255});
                text = std::string(table[k].name) + ": <" + settingText(table[k], values[k]) + ">";
            }
            //(the hand at the end of its text: the text stays in sight)
            if (here)
                paletteSelect(slot, x - 6, y - 2, column - 8, 18, std::min(x + rm->menu_font_small.getWidth(text.c_str()) + 4, x + column - 20), y + 8);
            rm->menu_font_small.draw(x, y, text.c_str());
        }
        return;
    }
    if (onPage(b, PageBlocks)) {
        //(the level editor's rows; the one in use dotted)
        for (int row = 0; row < BLOCK_ROWS; row++) {
            for (int col = 0; col < BLOCK_ROW_CELLS[row]; col++) {
                bool on = true;
                const short type = blockOfCell(col, row, on);
                const int y = rows + row * (TILESIZE * 3 / 4);
                rm->spr_blocks[0].draw(col * TILESIZE, y, {blockPicture(type, on).x, blockPicture(type, on).y, TILESIZE, TILESIZE * 3 / 4});
                paletteHit(slot, col * TILESIZE, y, TILESIZE, TILESIZE * 3 / 4, col, row);
            }
        }
        paletteSelect(slot, b.px * TILESIZE, rows + b.py * (TILESIZE * 3 / 4), TILESIZE, TILESIZE * 3 / 4);
        return;
    }
    if (onModeObjectsPage(b)) {
        for (int i = 0; i < MODE_OBJECTS; i++) {
            drawBrushPiece(BrushModeObject, b.tile, static_cast<short>(i), (i % 8) * TILESIZE, rows + (i / 8) * TILESIZE);
            paletteHit(slot, (i % 8) * TILESIZE, rows + (i / 8) * TILESIZE, TILESIZE, TILESIZE, i % 8, i / 8);
        }
        paletteSelect(slot, b.px * TILESIZE, rows + b.py * TILESIZE, TILESIZE, TILESIZE);
        return;
    }
    const uint8_t kind = onWarpsPage(b) ? BrushWarp : onBlocksPage(b) ? BrushBlock : onItemsPage(b) ? BrushItem : BrushTile;
    const int across = WARP_CONNECTIONS;
    for (int j = 0; j < STRIP_ROWS && b.scrollY + j < ph; j++) {
        for (int i = 0; i < MAPWIDTH && b.scrollX + i < w; i++) {
            const int col = b.scrollX + i, row = b.scrollY + j;
            const TilesetTile tile = onAnimatedPage(b) ? TilesetTile {TILESETANIMATED, static_cast<short>(row), static_cast<short>(col)}
                                                       : TilesetTile {b.page, static_cast<short>(col), static_cast<short>(row)};
            const bool grid = kind == BrushWarp;
            drawBrushPiece(kind, tile, static_cast<short>(grid ? col + row * across : col), i * TILESIZE, rows + j * TILESIZE);
            paletteHit(slot, i * TILESIZE, rows + j * TILESIZE, TILESIZE, TILESIZE, col, row);
        }
    }
    paletteSelect(slot, (b.px - b.scrollX) * TILESIZE, rows + (b.py - b.scrollY) * TILESIZE, TILESIZE, TILESIZE);
}

// What a builder's brush is, in words (the brush card's)
std::string brushName(const MapMakerBuilder& b)
{
    static const char* const ITEMS[ITEM_TYPES] = {"Spring", "Spike", "Kuribo's shoe", "Golden spring", "Sticky shoe", "Throw box"};
    static const char* const DIRECTIONS[4] = {"up", "right", "down", "left"};
    switch (b.brush) {
    case BrushBlock: {
        std::string name = BLOCK_NAMES[b.block % 30];
        if (b.block >= MapBlock_SwitchToggleRed && b.block <= MapBlock_SwitchBlockBlue)
            name += b.blockOn ? ", on" : ", off";
        if (b.block == MapBlock_Powerup && b.contents >= 0)
            name += ": one powerup";
        else if (b.block == MapBlock_Powerup && b.contents == -2)
            name += ": a mix";
        else if (b.block == MapBlock_Powerup && b.contents <= -10)
            name += std::string(": ") + ITEM_SET_NAMES[std::clamp(-b.contents - 10 - ITEM_SETS[0], 0, ITEM_SET_CELLS - 2)];
        if (hideable(b.block) && b.blockHidden)
            name += " (hidden)";
        return name;
    }
    case BrushItem: return ITEMS[b.item % ITEM_TYPES];
    case BrushWarp: return "Warp " + std::to_string(b.warpConn + 1) + ", " + DIRECTIONS[b.warpDir & 3];
    case BrushHazard: return HAZARD_NAMES[b.hazard % HAZARD_TYPES];
    case BrushPlatform: return std::string("Platform ") + PLATFORM_KIND_NAMES[b.platformKind % PLATFORM_KINDS];
    case BrushType: return std::string("Type: ") + TILE_TYPE_NAMES[b.typeBrush % TILE_TYPES];
    case BrushSpawn: return SPAWN_NAMES[b.spawnBrush % SPAWN_KINDS];
    case BrushModeObject: return b.modeObject < 8 ? "Race goal " + std::to_string(b.modeObject + 1) : "Flag base, team " + std::to_string(b.modeObject - 7);
    default:
        if (b.tile.iID == TILESETANIMATED)
            return "Animated tile";
        if (const CTileset* tileset = b.tile.iID >= 0 ? g_tilesetmanager->tilesetInfo(static_cast<size_t>(b.tile.iID)) : nullptr)
            return tileset->name() + " tile";
        return "Tile";
    }
}

// A brush's piece number for drawBrushPiece (its item, hazard, block and its state...)
short brushPieceIndex(const MapMakerBuilder& b)
{
    return static_cast<short>(b.brush == BrushItem ? b.item
            : b.brush == BrushWarp ? b.warpConn + b.warpDir * WARP_CONNECTIONS
            : b.brush == BrushHazard ? b.hazard
            : b.brush == BrushPlatform ? b.platformKind
            : b.brush == BrushType ? b.typeBrush
            : b.brush == BrushSpawn ? b.spawnBrush
            : b.brush == BrushModeObject ? b.modeObject
            : static_cast<short>(b.block | (b.blockOn ? 0 : 64) | (b.blockHidden && hideable(b.block) ? 128 : 0)));
}
void drawLayerButton(int layer, int x, int y)
{
    const std::string name = "Layer " + std::to_string(layer + 1);
    rm->menu_font_small.drawCentered(x + LAYER_W / 2, y + 8, name.c_str());
}

// The layer view, while a builder has tiles in hand: the map a little darker, the layer in use drawn
// over it bright, the layers in front of it over that as faint ghosts (on layer 1 three of them, on 4
// none): which layer it is shows on the map itself. (Its pictures kept between frames: drawn again when
// the map or the layer changes)
bool s_layerViewDirty = true;
bool s_layerViewOn = false;    // drawn this frame (the map's front picture see-through, from the next)
namespace {
SDL_Surface* s_layerVeil = nullptr;     // (only where the screen can't be darkened in place)
SDL_Surface* s_layerMid = nullptr;      // the layer in use
SDL_Surface* s_layerFront = nullptr;    // the layers in front of it
} // namespace

void freeLayerViewPictures()
{
    for (SDL_Surface** s : {&s_layerVeil, &s_layerMid, &s_layerFront}) {
        if (*s)
            SDL_DestroySurface(*s);
        *s = nullptr;
    }
}

void drawLayerView(int layer)
{
    //(every frame it's up, so cheap: the screen darkened in place; the layer and the ones in front of it
    //kept as pictures in the screen's own pixel format (the Xbox's 16 bits: a 32-bit picture blended onto
    //it took the slowest way, pixel by pixel, the whole screen twice a frame), each put back only where
    //it has tiles)
    SDL_Surface*& veil = s_layerVeil;
    SDL_Surface*& mid = s_layerMid;
    SDL_Surface*& front = s_layerFront;
    static SDL_Rect midRect {}, frontRect {};
    static int pictureOf = -1;
    SDL_Surface* const screen = blitdest;
    if (!screen)
        return;
    const int w = MAPWIDTH * TILESIZE, h = MAPHEIGHT * TILESIZE;
    if (!mid || mid->format != screen->format) {
        for (SDL_Surface** s : {&veil, &mid, &front}) {
            if (*s)
                SDL_DestroySurface(*s);
            *s = nullptr;
        }
        mid = SDL_CreateSurface(w, h, screen->format);
        front = SDL_CreateSurface(w, h, screen->format);
        if (!mid || !front)
            return;
        SDL_SetSurfaceBlendMode(mid, SDL_BLENDMODE_BLEND);
        SDL_SetSurfaceBlendMode(front, SDL_BLENDMODE_BLEND);
        SDL_SetSurfaceAlphaMod(front, 90);
        pictureOf = -1;
    }
    //(a layer's tiles drawn on a picture; where they are, the rectangle round them)
    auto tiles = [](SDL_Surface* target, int l, SDL_Rect& box) {
        int x0 = MAPWIDTH, y0 = MAPHEIGHT, x1 = -1, y1 = -1;
        for (short x = 0; x < MAPWIDTH; x++) {
            for (short y = 0; y < MAPHEIGHT; y++) {
                const TilesetTile& tile = *g_map->tileAt(x, y, static_cast<short>(l));
                if (tile.iID < 0)
                    continue;
                g_tilesetmanager->Draw(target, tile.iID, DrawSize::Ingame, tile.iCol, tile.iRow, x, y);
                x0 = std::min<int>(x0, x), y0 = std::min<int>(y0, y), x1 = std::max<int>(x1, x), y1 = std::max<int>(y1, y);
            }
        }
        if (x1 < 0)
            return;
        const SDL_Rect r {x0 * TILESIZE, y0 * TILESIZE, (x1 - x0 + 1) * TILESIZE, (y1 - y0 + 1) * TILESIZE};
        box = box.w > 0 ? SDL_Rect {std::min(box.x, r.x), std::min(box.y, r.y), std::max(box.x + box.w, r.x + r.w) - std::min(box.x, r.x),
                                    std::max(box.y + box.h, r.y + r.h) - std::min(box.y, r.y)}
                        : r;
    };
    if (s_layerViewDirty || pictureOf != layer) {
        SDL_FillSurfaceRect(mid, nullptr, SDL_MapSurfaceRGBA(mid, 0, 0, 0, 0));
        SDL_FillSurfaceRect(front, nullptr, SDL_MapSurfaceRGBA(front, 0, 0, 0, 0));
        midRect = frontRect = {};
        tiles(mid, layer, midRect);
        for (int l = layer + 1; l < MAPLAYERS; l++)
            tiles(front, l, frontRect);
        pictureOf = layer;
        s_layerViewDirty = false;
    }
    //(the Xbox's 16-bit screen: each channel halved, two pixels a 32-bit word, a few operations each;
    //darkening by a fraction looked each channel up, pixel by pixel, the whole screen every frame)
    bool darkened = false;
    if (screen->format == SDL_PIXELFORMAT_ARGB1555 && (screen->w & 1) == 0 && (screen->pitch & 3) == 0 && SDL_LockSurface(screen)) {
        Uint8* const pixels = static_cast<Uint8*>(screen->pixels);
        const int words = screen->w / 2;
        for (int y = 0; y < screen->h; y++) {
            Uint32* const row = reinterpret_cast<Uint32*>(pixels + static_cast<ptrdiff_t>(y) * screen->pitch);
            for (int x = 0; x < words; x++) {
                const Uint32 p = row[x];
                row[x] = ((p >> 1) & 0x3DEF3DEFu) | (p & 0x80008000u);
            }
        }
        SDL_UnlockSurface(screen);
        darkened = true;
    }
    if (!darkened && !gfx_darken(screen, 110)) {
        if (!veil) {
            veil = SDL_CreateSurface(w, h, screen->format);
            if (!veil)
                return;
            SDL_FillSurfaceRect(veil, nullptr, SDL_MapSurfaceRGBA(veil, 0, 0, 0, 255));
            SDL_SetSurfaceBlendMode(veil, SDL_BLENDMODE_BLEND);
            SDL_SetSurfaceAlphaMod(veil, 110);
        }
        SDL_BlitSurface(veil, nullptr, screen, nullptr);
    }
    if (midRect.w > 0) {
        SDL_Rect to = midRect;
        SDL_BlitSurface(mid, &midRect, screen, &to);
    }
    s_layerViewOn = true;
    if (frontRect.w > 0) {
        SDL_Rect to = frontRect;
        SDL_BlitSurface(front, &frontRect, screen, &to);
    }
}

// The toolbar: a builder's brush (its picture, its name; a tile's layer under it), its recent brushes
// (LB+Left/Right, Q/E, the wheel, the number keys), its tools and its layer. SMB3's status bar (as the
// help line under it), every square one of its item cards, the one in use framed in the player's color.
// The layer: a button, the layer in words; a click, the next (the map shows which: drawLayerView) The mouse: a click picks one, the pointer
// over a tool or a layer says what it is
bool s_toolbarTip = false;    // a toolbar tooltip drawn this frame (the short message waits: they'd overlap)

void drawBrushCard(int slot, const MapMakerBuilder& b, int barY, bool barAtTop)
{
    s_toolbarTip = false;
    static const char* const TOOL_NAMES[TOOLS] = {"Pencil", "Rectangle", "Fill", "Copy", "Paste"};
    const SDL_Color black {0, 0, 0, 255}, white {252, 252, 252, 255}, sunk {0, 48, 104, 255};
    const SDL_Color color = slotColor(slot);
    const int h = TOOLBAR_H, y = barAtTop ? barY + 24 : barY - h;
    const bool mouseOne = slot == mouseSlot();
    theme::statusBar(0, y, App::screenWidth, h);
    prompts::fill(4, y + 6, 4, h - 12, color);
    if (mouseOne)
        s_toolbarRect = {0, y, App::screenWidth, h};

    //A square of the bar, as SMB3's item cards: black in a white line (its corners cut); the one in use
    //in the player's color, a thicker line (`dim`: in use, but not for this brush); `empty`: sunk
    auto square = [&](int x, int w, bool on, bool dim, bool empty) {
        const int top = y + 4, sh = h - 8;
        const SDL_Color line = on ? (dim ? theme::shade(color, 60) : color) : empty ? sunk : white;
        prompts::fill(x + 1, top, w - 2, sh, black);
        prompts::fill(x, top + 1, w, sh - 2, black);
        prompts::fill(x + 2, top + 1, w - 4, sh - 2, line);
        prompts::fill(x + 1, top + 2, w - 2, sh - 4, line);
        const int in = on ? 3 : 2;
        prompts::fill(x + in, top + in, w - 2 * in, sh - 2 * in, black);
    };

    //The part in hand: its picture and name (cut short to fit); a tile's layer under it
    constexpr int NAME_W = 86;
    auto cut = [](std::string text) {
        if (rm->menu_font_small.getWidth(text.c_str()) <= NAME_W)
            return text;
        while (!text.empty() && rm->menu_font_small.getWidth((text + "...").c_str()) > NAME_W)
            text.pop_back();
        return text + "...";
    };
    drawBrushPiece(b.brush, b.tile, brushPieceIndex(b), 11, y + 6);
    const bool tiles = b.brush == BrushTile;
    rm->menu_font_small.draw(46, y + 14, cut(brushName(b)).c_str());

    //The recent parts: the others, in the order the next goes (numbered for the keys 2..8)
    const int shown = std::min<int>(b.recentCount, MAP_MAKER_RECENT);
    if (mouseOne)
        s_recentShown = std::min(shown, MAP_MAKER_RECENT - 1);
    const bool numbers = s_mouse.active || prompts::lastDevice() == prompts::Device::Keyboard;
    constexpr int RECENT_SHOWN = MAP_MAKER_RECENT - 1;    //(the bar's room: six; the keys 2..7, the wheel past them)
    const int cell = 38, rx = 136;
    for (int k = 1; k < RECENT_SHOWN; k++) {
        const int cx = rx + (k - 1) * cell;
        //(only the parts there: no row of empty boxes)
        if (k >= shown)
            continue;
        square(cx, cell - 2, false, false, false);
        MapMakerBuilder r = b;
        applyRecent(r, b.recent[k]);
        drawBrushPiece(r.brush, r.tile, brushPieceIndex(r), cx + 2, y + 6);
        if (mouseOne)
            s_recentRect[k] = {cx, y + 4, cell - 2, h - 8};
        if (numbers) {
            const std::string key = std::to_string(k + 1);
            prompts::fill(cx + 2, y + 6, 10, 13, black);
            rm->menu_font_small.draw(cx + 3, y + 5, key.c_str());
        }
    }

    //The tools: their pictures at a tile's size, the one in use lit
    const int tx = rx + (RECENT_SHOWN - 1) * cell + 3, tw = cell;
    for (int t = 0; t < TOOLS; t++) {
        const int ix = tx + t * tw;
        square(ix, tw - 2, t == b.tool % TOOLS, false, false);
        drawToolIcon(t, ix + 2, y + 6, color);
        if (mouseOne)
            s_toolRect[t] = {ix, y + 4, tw - 2, h - 8};
    }

    //The layer: a button with its name (dimmer: the brush isn't tiles); a click goes to the next (as the
    //layer key)
    const int lx = tx + TOOLS * tw + 3;
    square(lx, LAYER_W + 4, true, !tiles, false);
    drawLayerButton(b.layer, lx + 2, y + 6);
    for (int l = 0; l < MAPLAYERS; l++)
        s_layerRect[l] = {};
    if (mouseOne)
        s_layerRect[(b.layer + 1) % MAPLAYERS] = {lx, y + 4, LAYER_W + 4, h - 8};

    //(the mouse over a tool or a layer: what it is, over it; the bar at the top: under it)
    if (mouseOne && s_mouse.active) {
        const SDL_Point at {s_mouse.x, s_mouse.y};
        auto tip = [&](const SDL_Rect& r, const std::string& text) {
            if (!inRect(at, r))
                return;
            theme::tooltip(r.x + r.w / 2, barAtTop ? y + h + 32 : y - 2, text);
            s_toolbarTip = true;
        };
        for (int t = 0; t < TOOLS; t++)
            tip(s_toolRect[t], TOOL_NAMES[t]);
        for (int l = 0; l < MAPLAYERS; l++)
            tip(s_layerRect[l], "Next: layer " + std::to_string(l + 1));
    }
}

} // namespace mapmaker
