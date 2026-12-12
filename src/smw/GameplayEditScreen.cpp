// The Map Maker (GameplayEdit.cpp): each frame on this machine, GameplayState's part: the keys read
// (updateEditMode) and the builders drawn over the match (drawEditMode)

#include "GSGameplay.h"

#include "ResourceManager.h"
#include "SimulationState.h"
#include "rollback/NetGame.h"
#include "ui/MI_MenuPanel.h"
#include "ui/SmwTheme.h"

#include "GSGameplayInternal.h"
#include "GameplayEditInternal.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace mapmaker;

// Each frame of the Map Maker on this machine (from update(), after the input): the pause screen's
// rights and Save (the host's) and quit (Back); in play, Back starts and ends building (taken from the
// quit dialog: it goes in the input byte, matchedit::inputByte)
void GameplayState::updateEditMode()
{
    //(the online panel has the keys while it's up: its own rows for the rights)
    if (!matchedit::allowed() || onlinePanelOpen())
        return;
    //(the controls sheet, while it's up: its keys only)
    if (matchedit::helpInput())
        return;
    COutputControl* game = game_values.playerInput.outputControls;    // read as the game's keys

    if (game_values.flags.pausegame && rollback::NetGame::instance().inMatch() && !rollback::NetGame::instance().isHost())
        return;    //(online, paused by the host: only the host's menu)
    if (game_values.flags.pausegame) {
        //(its menu has the keys: B or Escape resumes, its Quit quits; not the game's quit key too)
        matchedit::pauseMenuInput();
        for (int slot = 0; slot < SLOTS; slot++) {
            game[slot].game_cancel.fPressed = false;
            game[slot].game_start.fPressed = false;
        }
        //(a pad's Start, the keyboard's Escape: back to the match)
        for (int d = 0; d < SLOTS; d++)
            if (s_pausePressed[d] || s_escPressed[d])
                game_values.flags.pausegame = false;
        return;
    }
    s_menuWasOpen = false;    //(not paused: the menu opens on Resume next time)
    s_pauseMoved = s_pauseClick = s_pauseRightClick = false;    //(the mouse's then: not the menu's)
    if (s_cursorShown && mouseSlot() < 0) {
        s_cursorShown = false;    //(the mouse's pointer: only while someone here builds)
        SDL_HideCursor();
    }
    if (game_values.flags.exitinggame)
        return;
    //Building, the game's pause and quit keys are building's (a keyboard's Enter paints): not the game's
    //then. The pause: a pad's Start, the keyboard's Escape (the palette open: its back) (Quit: the pause
    //menu's)
    for (int slot = 0; slot < SLOTS; slot++) {
        if (!localHuman(slot) || !building(slot))
            continue;
        const int device = deviceOf(slot) & 3;
        game[device].game_start.fPressed = false;
        game[device].game_cancel.fPressed = false;
        const bool escape = s_escPressed[device] && !mode()->builders[slot].palette;
        //(online: the host's pause stops everyone, RollbackSession's PAUSE)
        if ((s_pausePressed[device] || escape) && (!rollback::NetGame::instance().inMatch() || rollback::NetGame::instance().isHost()))
            game_values.flags.pausegame = true;
    }

}

namespace {

// Where a builder's cursor is drawn: its cell; the mouse's builder's, the cell under the mouse (at
// once: the match has it a tick or two later)
SDL_Point shownCell(int slot, const MapMakerBuilder& b)
{
    if (b.palette || slot != mouseSlot() || !s_mouse.active)
        return {b.cx, b.cy};
    return {std::clamp(s_mouse.x / TILESIZE, 0, MAPWIDTH - 1), std::clamp(s_mouse.y / TILESIZE, 0, MAPHEIGHT - 1)};
}

} // namespace

namespace {
SDL_Surface* s_barPicture = nullptr;    // the Map Maker's bar, kept as a picture (drawBar)
} // namespace

void mapmaker::freeBarPicture()
{
    if (s_barPicture)
        SDL_DestroySurface(s_barPicture);
    s_barPicture = nullptr;
}

void GameplayState::drawEditMode()
{
    if (!mode())
        return;
    s_toolbarRect = {};    //(drawn again below, if it's up)
    s_drawnFrames++;
    const CGM_MapMaker& m = *mode();
    {
        static short s_weather[3] = {-1, -1, -1};
        static const CGM_MapMaker* s_weatherMode = nullptr;
        if (s_weatherMode != &m || g_sim.tick < 2) {
            s_weatherMode = &m;
            for (int k = 0; k < 3; k++)
                s_weather[k] = g_map->eyecandy[k];
        }
        if (s_weather[0] != g_map->eyecandy[0] || s_weather[1] != g_map->eyecandy[1] || s_weather[2] != g_map->eyecandy[2]) {
            for (int k = 0; k < 3; k++) {
                s_weather[k] = g_map->eyecandy[k];
                eyecandy[k].clean();
            }
            initEyeCandy();
        }
    }
    //(the layer view: this machine's first builder, tiles in hand: its layer shown on the map; the front
    //layers, drawn before this, see-through from the next frame while it's on)
    s_layerViewOn = false;
    for (int slot = 0; slot < SLOTS; slot++) {
        if (building(slot) && localHuman(slot)) {
            const MapMakerBuilder& b = m.builders[slot];
            if (b.brush == BrushTile && !b.palette)
                drawLayerView(b.layer);
            break;
        }
    }
    for (gfxSprite& front : rm->spr_frontmap) {
        if (front)
            SDL_SetSurfaceAlphaMod(front.getSurface(), s_layerViewOn ? 90 : 255);
    }
    //(the types set apart, and the no-spawn zones, shown while a builder has their brush)
    bool showTypes = false, showSpawns = false;
    for (int slot = 0; slot < SLOTS; slot++) {
        if (building(slot)) {
            showTypes = showTypes || m.builders[slot].brush == BrushType;
            showSpawns = showSpawns || m.builders[slot].brush == BrushSpawn;
        }
    }
    for (short x = 0; x < MAPWIDTH && (showTypes || showSpawns); x++) {
        for (short y = 0; y < MAPHEIGHT; y++) {
            if (showTypes) {
                const TileType type = g_map->tileType(x, y);
                if (type != TileType::NonSolid && type != TileType::Gap) {
                    const int t = static_cast<int>(type);
                    drawBrushPiece(BrushType, TilesetTile {}, static_cast<short>(t), x * TILESIZE, y * TILESIZE);
                    if (typeSetApart(x, y))
                        cellFrame(x * TILESIZE + 2, y * TILESIZE + 2, TILESIZE - 4, TILESIZE - 4, SDL_Color {255, 255, 255, 255});
                }
            }
            if (showSpawns) {
                for (short t = 0; t < NUMSPAWNAREATYPES; t++) {
                    if (!g_map->spawn(t, x, y) && (t == 0 || t == 5 || g_map->spawn(0, x, y))) {
                        drawBrushPiece(BrushSpawn, TilesetTile {}, static_cast<short>(t), x * TILESIZE, y * TILESIZE);
                        break;
                    }
                }
            }
        }
    }
    //(the warps and the hazards, shown while someone builds: the warps, the cannons and the plants in
    //their pipes are not seen in play; the hidden blocks, the race goals and flag bases placed too)
    //(only where they matter, not all over the map: all of a kind while a builder has its brush (the
    //hidden blocks: the blocks'), else only near a builder's cursor)
    if (matchedit::active()) {
        bool allHidden = false, allGoals = false, allHazards = false, allWarps = false;
        std::vector<SDL_Point> builders;
        for (int slot = 0; slot < SLOTS; slot++) {
            if (!building(slot))
                continue;
            const MapMakerBuilder& b = m.builders[slot];
            allHidden = allHidden || b.brush == BrushBlock;
            allGoals = allGoals || b.brush == BrushModeObject;
            allHazards = allHazards || b.brush == BrushHazard;
            allWarps = allWarps || b.brush == BrushWarp;
            builders.push_back({b.cx, b.cy});
        }
        auto nearBuilder = [&](int x, int y) {
            for (const SDL_Point& c : builders)
                if (std::abs(x - c.x) <= 4 && std::abs(y - c.y) <= 4)
                    return true;
            return false;
        };
        for (short x = 0; x < MAPWIDTH; x++)
            for (short y = 0; y < MAPHEIGHT; y++)
                if (g_map->blockat(x, y)->fHidden && g_map->blockat(x, y)->iType >= 0 && (allHidden || nearBuilder(x, y)))
                    rm->menu_font_small.draw(x * TILESIZE + 2, y * TILESIZE + 2, "H");
        for (int i = 0; i < m.goalCount; i++)
            if (allGoals || nearBuilder(m.goals[i][0] / TILESIZE, m.goals[i][1] / TILESIZE))
                drawBrushPiece(BrushModeObject, TilesetTile {}, static_cast<short>(i), m.goals[i][0], m.goals[i][1]);
        for (int i = 0; i < m.baseCount; i++)
            if (allGoals || nearBuilder(m.bases[i][0] / TILESIZE, m.bases[i][1] / TILESIZE))
                drawBrushPiece(BrushModeObject, TilesetTile {}, static_cast<short>(8 + i), m.bases[i][0], m.bases[i][1]);
        for (int k = 0; k < m.hazardCount; k++)
            if (allHazards || nearBuilder(m.hazards[k].ix / 2, m.hazards[k].iy / 2))
                hazardsPicture().draw(m.hazards[k].ix * 16 + 4, m.hazards[k].iy * 16 + 4, {static_cast<int>(m.hazards[k].itype) * 24, 32, 24, 24});
        for (short x = 0; x < MAPWIDTH; x++) {
            for (short y = 0; y < MAPHEIGHT; y++) {
                const Warp* warp = g_map->warp(x, y);
                if (warp->connection >= 0 && warp->direction >= 0 && (allWarps || nearBuilder(x, y)))
                    drawBrushPiece(BrushWarp, TilesetTile {}, static_cast<short>(warp->connection + warp->direction * WARP_CONNECTIONS), x * TILESIZE, y * TILESIZE);
            }
        }
    }
    //(a builder of this machine's on the map: the grid round its cursor, marks at the cells' corners, as
    //Mario Maker's; not over the whole map)
    constexpr int GRID_REACH = 3;
    std::vector<SDL_Point> cursors;
    for (int slot = 0; slot < SLOTS; slot++)
        if (building(slot) && localHuman(slot) && !m.builders[slot].palette)
            cursors.push_back({m.builders[slot].cx, m.builders[slot].cy});
    auto nearCursor = [&](int x, int y) {
        for (const SDL_Point& c : cursors)
            if (x >= c.x - GRID_REACH + 1 && x <= c.x + GRID_REACH && y >= c.y - GRID_REACH + 1 && y <= c.y + GRID_REACH)
                return true;
        return false;
    };
    for (short x = 1; x < MAPWIDTH && !cursors.empty(); x++) {
        for (short y = 1; y < MAPHEIGHT; y++) {
            if (!nearCursor(x, y))
                continue;
            //(a small cross, light on a dark shadow: seen on light and dark tiles)
            const int px = x * TILESIZE, py = y * TILESIZE;
            prompts::fill(px - 2, py, 6, 1, SDL_Color {16, 16, 24, 255});
            prompts::fill(px, py - 2, 1, 6, SDL_Color {16, 16, 24, 255});
            prompts::fill(px - 3, py - 1, 6, 1, SDL_Color {236, 236, 244, 255});
            prompts::fill(px - 1, py - 3, 1, 6, SDL_Color {236, 236, 244, 255});
        }
    }
    bool any = false;
    int lowest = 0;
    int lowestTool = 0;
    for (int slot = 0; slot < SLOTS; slot++) {
        if (!building(slot))
            continue;
        any = true;
        const MapMakerBuilder& b = m.builders[slot];
        if (b.cy >= lowest) {
            lowest = b.cy;
            lowestTool = b.tool;
        }
        //The brush at the cursor, framed in the player's color (pulsing), the player's number on it (the
        //mouse's builder: under the mouse, at once)
        const SDL_Point at = shownCell(slot, b);
        const int x = at.x * TILESIZE, y = at.y * TILESIZE;
        drawBrushPiece(b.brush, b.tile,
            static_cast<short>(b.brush == BrushItem ? b.item
                : b.brush == BrushWarp ? b.warpConn + b.warpDir * WARP_CONNECTIONS
                : b.brush == BrushHazard ? b.hazard
                : b.brush == BrushPlatform ? b.platformKind
                : b.brush == BrushType ? b.typeBrush
                : b.brush == BrushSpawn ? b.spawnBrush
                : b.brush == BrushModeObject ? b.modeObject
                : static_cast<short>(b.block | (b.blockOn ? 0 : 64) | (b.blockHidden && hideable(b.block) ? 128 : 0))), x, y);
        //(a ? block with a powerup chosen: the powerup on it, small)
        if (b.brush == BrushBlock && b.contents >= 0)
            rm->spr_storedpowerupsmall.draw(x + 16, y + 16, {b.contents * 16, 0, 16, 16});
        else if (b.brush == BrushBlock && b.contents != -1)
            rm->menu_font_small.drawRightJustified(x + TILESIZE - 1, y + TILESIZE - 14, b.contents == -2 ? "mix" : std::to_string(-b.contents - 10).c_str());
        const bool bright = (SDL_GetTicks() / 300) % 2 == 0;
        if (b.anchoring) {
            //(the rectangle so far: from its corner to the cursor; red erasing)
            const int x0 = std::min(b.ax, b.cx) * TILESIZE, y0 = std::min(b.ay, b.cy) * TILESIZE;
            const int w = (std::abs(b.ax - b.cx) + 1) * TILESIZE, h = (std::abs(b.ay - b.cy) + 1) * TILESIZE;
            cellFrame(x0, y0, w, h, b.anchorErase ? SDL_Color {232, 64, 48, 255} : slotColor(slot));
        }
        if (b.tool == ToolPaste && b.clipW > 0)
            cellFrame(x, y, std::min(b.clipW, static_cast<short>(MAPWIDTH - b.cx)) * TILESIZE, std::min(b.clipH, static_cast<short>(MAPHEIGHT - b.cy)) * TILESIZE,
                SDL_Color {248, 248, 248, 255});
        (void)bright;
    }
    //(the cells just changed: a ring each, growing out from it, a quarter of a second)
    {
        const Uint64 now = SDL_GetTicks();
        constexpr Uint64 FLASH_MS = 240;
        static const SDL_Color FLASH_COLOR[3] = {{248, 248, 248, 255}, {232, 72, 56, 255}, {248, 216, 64, 255}};
        s_flashes.erase(std::remove_if(s_flashes.begin(), s_flashes.end(), [&](const CellFlash& f) { return now - f.at >= FLASH_MS; }),
            s_flashes.end());
        for (const CellFlash& f : s_flashes) {
            const int grow = 1 + static_cast<int>((now - f.at) * 6 / FLASH_MS);
            cellFrame(f.x * TILESIZE - grow, f.y * TILESIZE - grow, TILESIZE + grow * 2, TILESIZE + grow * 2, FLASH_COLOR[f.kind % 3]);
        }
    }
    //(what's under a builder's cursor, named over it, once the cursor's rested there a moment: what B
    //takes, the eyedropper copies; not while painting or erasing)
    static int s_restFrames[SLOTS] {};
    static SDL_Point s_restAt[SLOTS] {};
    for (int slot = 0; slot < SLOTS; slot++) {
        const MapMakerBuilder& b = m.builders[slot];
        const bool moved = s_restAt[slot].x != b.cx || s_restAt[slot].y != b.cy;
        s_restAt[slot] = {b.cx, b.cy};
        s_restFrames[slot] = moved || (g_sim.previousInput[slot] & (B_PAINT | B_ERASE)) ? 0 : std::min(s_restFrames[slot] + 1, 1000);
        if (!building(slot) || !localHuman(slot) || b.palette || b.anchoring || s_restFrames[slot] < 20)
            continue;
        MapMakerBuilder here = b;
        if (!pickBrush(m, here))
            continue;
        //(what B would take, outlined: its cell, a platform all of it)
        const SDL_Color amber {248, 184, 48, 255};
        const int platform = here.brush == BrushPlatform ? platformAt(m, b.cx, b.cy) : -1;
        if (platform >= 0 && m.platforms[platform].live) {
            const MovingPlatform* live = m.platforms[platform].live;
            cellFrame(static_cast<int>(live->centerX()) - live->width() / 2, static_cast<int>(live->centerY()) - live->height() / 2,
                live->width(), live->height(), amber);
        } else {
            cellFrame(b.cx * TILESIZE, b.cy * TILESIZE, TILESIZE, TILESIZE, amber);
        }
        const std::string name = brushName(here);
        const int w = rm->menu_font_small.getWidth(name.c_str()) + 10, h = 18;
        const int x = std::clamp(b.cx * TILESIZE + TILESIZE / 2 - w / 2, 2, App::screenWidth - w - 2);
        const int y = b.cy > 0 ? b.cy * TILESIZE - h - 2 : (b.cy + 1) * TILESIZE + 2;
        prompts::fill(x, y, w, h, SDL_Color {0, 0, 0, 255});
        prompts::fill(x + 1, y + 1, w - 2, h - 2, SDL_Color {24, 32, 64, 255});
        rm->menu_font_small.draw(x + 5, y + 2, name.c_str());
    }
    //(this machine's parts window: its first open one's; the others' hands in it, on their cells, where
    //they're on its page and in sight)
    for (bool& shown : s_paletteCellShown)
        shown = false;
    s_windowHits.clear();
    s_windowSlot = paletteOwner(m);
    if (s_windowSlot >= 0) {
        const MapMakerBuilder& w = m.builders[s_windowSlot];
        const int ms = mouseSlot();
        s_mouseInWindow = ms == s_windowSlot || (ms >= 0 && m.builders[ms].palette && m.builders[ms].page == w.page);
        drawStrip(s_windowSlot, w);
        for (int slot = 0; slot < SLOTS; slot++) {
            const MapMakerBuilder& b = m.builders[slot];
            if (slot == s_windowSlot || !building(slot) || !localHuman(slot) || !b.palette || b.page != w.page)
                continue;
            for (const PaletteHit& hit : s_windowHits) {
                if (hit.tab == -1 && hit.px == b.px && hit.py == b.py) {
                    paletteSelect(slot, hit.r.x, hit.r.y, hit.r.w, hit.r.h);
                    break;
                }
            }
        }
    }
    //(the builders' hands, after it all: over their cells, or their palette's choice; a hand isn't hidden
    //under another's cell or strip. Their "P1" tags only when there's more than one)
    int builders = 0;
    for (int slot = 0; slot < SLOTS; slot++)
        builders += building(slot) ? 1 : 0;
    for (int slot = 0; slot < SLOTS; slot++) {
        if (!building(slot))
            continue;
        const MapMakerBuilder& b = m.builders[slot];
        const bool down = (g_sim.previousInput[slot] & (B_PAINT | B_ERASE)) && g_sim.previousInput[slot] != B_UNDO;
        const SDL_Point at = shownCell(slot, b);
        //(in a parts window: not shown in this one (another machine's, or out of sight): no hand)
        if (b.palette && !s_paletteCellShown[slot])
            continue;
        const SDL_Rect cell = b.palette ? s_paletteCell[slot] : SDL_Rect {at.x * TILESIZE, at.y * TILESIZE, TILESIZE, TILESIZE};
        //(the mouse's: its fingertip on the pointer, exactly)
        const bool mouseHere = !b.palette && slot == mouseSlot() && s_mouse.active;
        const SDL_Point tip = b.palette ? s_paletteTip[slot]
            : mouseHere ? SDL_Point {std::clamp(s_mouse.x, 0, App::screenWidth - 1), std::clamp(s_mouse.y, 0, App::screenHeight - 1)}
                        : SDL_Point {cell.x + TILESIZE / 2, cell.y + TILESIZE / 2};
        drawGlove(slot, cell, tip, slotColor(slot), builders > 1 ? "P" + std::to_string(slot + 1) : std::string(), down, mouseHere);
        if (!b.palette) {
            const uint8_t was = g_sim.previousInput[slot];
            if (was != B_UNDO && (mouseButtons(was) & B_ERASE))
                cellFrame(cell.x + 3, cell.y + 3, TILESIZE - 6, TILESIZE - 6, SDL_Color {232, 64, 48, 255});
            if (b.tool % TOOLS != ToolPencil) {
                prompts::fill(cell.x + TILESIZE - 2, cell.y - 14, 18, 18, SDL_Color {0, 0, 0, 255});
                drawToolBadge(b.tool, cell.x + TILESIZE - 1, cell.y - 13, 1);
            }
            if (s_carrying[slot]) {
                //(dashes round the cell, marching)
                const int phase = static_cast<int>(SDL_GetTicks() / 80) % 8;
                for (int k = -8; k < TILESIZE + 8; k += 8) {
                    const int a = std::clamp(k + phase, 0, TILESIZE), e = std::clamp(k + phase + 4, 0, TILESIZE);
                    if (e <= a)
                        continue;
                    prompts::fill(cell.x + a, cell.y - 3, e - a, 2, SDL_Color {248, 248, 248, 255});
                    prompts::fill(cell.x + a, cell.y + TILESIZE + 1, e - a, 2, SDL_Color {248, 248, 248, 255});
                    prompts::fill(cell.x - 3, cell.y + a, 2, e - a, SDL_Color {248, 248, 248, 255});
                    prompts::fill(cell.x + TILESIZE + 1, cell.y + a, 2, e - a, SDL_Color {248, 248, 248, 255});
                }
            }
        }
    }
    //What the builders' buttons do: a bar at the bottom, if one of this machine's players builds
    //(not while one's palette is open: it has its own, and the bar would cover its last row)
    bool local = false, palette = false;
    for (int slot = 0; slot < SLOTS; slot++) {
        local = local || (building(slot) && localHuman(slot));
        palette = palette || (building(slot) && localHuman(slot) && m.builders[slot].palette);
    }
    using prompts::Pad;
    using prompts::menuKey;
    //(always at the bottom (the screen's things don't move about); a cursor under it: the bar see-through,
    //the cells behind it showing, put over the map faded)
    const int barY = App::screenHeight - 24;
    const bool barShown = any && local && !palette;
    const SDL_Rect barRect {0, barY - TOOLBAR_H, App::screenWidth, App::screenHeight - (barY - TOOLBAR_H)};
    SDL_Surface* const screen = blitdest;
    const bool underBar = lowest * TILESIZE + TILESIZE > barRect.y;
    int barSlot = -1;    //(this machine's builder's toolbar: the first of them)
    for (int slot = 0; slot < SLOTS && barShown; slot++) {
        if (building(slot) && localHuman(slot)) {
            barSlot = slot;
            break;
        }
    }
    auto drawBar = [&]() {
            theme::statusBar(0, barY, App::screenWidth, 24);
            //(this machine's builder's toolbar: the first of them)
            for (int slot = 0; slot < SLOTS; slot++) {
                if (building(slot) && localHuman(slot)) {
                    drawBrushCard(slot, m.builders[slot], barY, barY == 0);
                    break;
                }
            }
            //(only the main ones; the rest on the controls sheet. The mouse's buttons if it was used last, else
            //the keys)
            const bool mouse = s_mouse.active;
            std::vector<prompts::Prompt> row {{{Pad::A}, {mouse ? "LMB" : menuKey(prompts::MENU_SELECT)}, lowestTool == ToolRectangle ? "rectangle" : lowestTool == ToolFill ? "fill"
                    : lowestTool == ToolCopy ? "copy" : lowestTool == ToolPaste ? "paste" : "paint"},
                {{Pad::B}, {mouse ? "RMB" : "Del"}, "erase"},
                {{Pad::X}, {mouse ? "MMB" : menuKey(prompts::MENU_RANDOM)}, "parts"},
                {{Pad::RB}, {"Bksp"}, "undo"}, {{Pad::LB, Pad::Up}, {"Tab"}, "play here"},
                {{Pad::Start}, {"F1"}, "all controls"}};
            //(the tips done (paint, the parts, undo: known): only these two, the rest on the controls sheet)
            if (tipsDone() == (1 << TIPS) - 1)
                row = {row[4], row[5]};
            int gap = 14;
            const int room = App::screenWidth - 8;
            if (prompts::promptsWidth(row, gap) > room)
                gap = 8;
            if (prompts::promptsWidth(row, gap) > room && row.size() > 5)
                row[5].label = "help";
            prompts::drawPrompts(App::screenWidth / 2, barY + 2, row, gap);
    };
    //The bar kept as a picture (in the screen's own pixel format: put over it the fast way, not pixel by
    //pixel), drawn again when what it shows changes and every few frames (the parts' pictures that move):
    //its hundreds of little squares, letters and icons were most of the Map Maker's drawing, every frame
    //(drawn as it is when the mouse is over it: the tooltips)
    SDL_Surface*& barPicture = s_barPicture;
    static uint64_t barKey = 0;
    static int barAge = 0;
    static SDL_Rect barToolbarRect {};
    if (barPicture && screen && barPicture->format != screen->format) {
        SDL_DestroySurface(barPicture);
        barPicture = nullptr;
    }
    if (barShown && barSlot >= 0 && screen && !barPicture) {
        barPicture = SDL_CreateSurface(App::screenWidth, App::screenHeight, screen->format);
        if (barPicture)
            SDL_SetSurfaceBlendMode(barPicture, SDL_BLENDMODE_BLEND);
        barKey = 0;
    }
    if (barShown && barSlot >= 0 && barPicture) {
        const MapMakerBuilder& b = m.builders[barSlot];
        const bool hover = barSlot == mouseSlot() && s_mouse.active && inRect(SDL_Point {s_mouse.x, s_mouse.y}, barToolbarRect);
        //(what the bar shows, as one number)
        uint64_t key = 1469598103934665603ull;
        auto mix = [&key](uint64_t v) { key = (key ^ v) * 1099511628211ull; };
        const std::string name = brushName(b);
        for (char c : name)
            mix(static_cast<uint8_t>(c));
        const SDL_Color color = slotColor(barSlot);
        for (const uint64_t v : {static_cast<uint64_t>(barSlot), static_cast<uint64_t>(b.brush), static_cast<uint64_t>(static_cast<uint16_t>(b.tile.iID)),
                 static_cast<uint64_t>(static_cast<uint16_t>(b.tile.iCol)), static_cast<uint64_t>(static_cast<uint16_t>(b.tile.iRow)),
                 static_cast<uint64_t>(static_cast<uint16_t>(brushPieceIndex(b))), static_cast<uint64_t>(b.recentCount), static_cast<uint64_t>(b.tool),
                 static_cast<uint64_t>(b.layer), static_cast<uint64_t>(color.r) << 16 | static_cast<uint64_t>(color.g) << 8 | color.b,
                 static_cast<uint64_t>(mouseSlot() == barSlot), static_cast<uint64_t>(s_mouse.active), static_cast<uint64_t>(prompts::lastDevice()),
                 static_cast<uint64_t>(lowestTool), static_cast<uint64_t>(tipsDone()), static_cast<uint64_t>(barY)})
            mix(v);
        for (int k = 0; k < MAP_MAKER_RECENT; k++) {
            const MapMakerRecent& r = b.recent[k];
            mix(static_cast<uint64_t>(r.brush) | static_cast<uint64_t>(r.flags) << 8 | static_cast<uint64_t>(static_cast<uint16_t>(r.a)) << 16
                | static_cast<uint64_t>(static_cast<uint16_t>(r.b)) << 32 | static_cast<uint64_t>(static_cast<uint16_t>(r.c)) << 48);
            mix(r.mix);
        }
        if (hover) {
            //(drawn as it is, straight on the screen: its tooltips go over the map above it; into the picture
            //again once the mouse leaves)
            drawBar();
            barToolbarRect = s_toolbarRect;
            barKey = 0;
        } else if (key != barKey || ++barAge >= 8) {
            blitdest = barPicture;
            SDL_FillSurfaceRect(barPicture, &barRect, SDL_MapSurfaceRGBA(barPicture, 0, 0, 0, 0));
            drawBar();
            blitdest = screen;
            barToolbarRect = s_toolbarRect;
            barKey = key;
            barAge = 0;
        } else {
            s_toolbarRect = barToolbarRect;    //(where the mouse's clicks on it go)
        }
        if (!hover) {
            SDL_SetSurfaceAlphaMod(barPicture, underBar ? 120 : 255);
            SDL_Rect to = barRect;
            SDL_BlitSurface(barPicture, &barRect, screen, &to);
        }
    } else if (barShown && barSlot >= 0) {
        drawBar();    //(no picture: as before, straight on the screen)
    }
    //A first-time hint (the first not done yet), at the top: what to press, for this machine's builder
    if (barShown && tipsDone() != (1 << TIPS) - 1) {
        const bool mouse = s_mouse.active;
        int tip = 0;
        while ((tipsDone() >> tip) & 1)
            tip++;
        const prompts::Prompt hint = tip == 0 ? prompts::Prompt {{Pad::A}, {mouse ? "LMB" : menuKey(prompts::MENU_SELECT)}, "paints (hold it and move: a line)"}
            : tip == 1 ? prompts::Prompt {{Pad::X}, {mouse ? "MMB" : menuKey(prompts::MENU_RANDOM)}, "opens the parts: blocks, items, hazards..."}
                       : prompts::Prompt {{Pad::RB}, {"Bksp"}, "undoes (as far back as you like)"};
        const std::string head = "Tip " + std::to_string(tip + 1) + " of " + std::to_string(TIPS) + ":";
        const int hw = rm->menu_font_small.getWidth(head.c_str());
        const int w = hw + 10 + prompts::promptsWidth({hint}, 14) + 24, h = 24;
        const int x = App::screenWidth / 2 - w / 2, y = barY == 0 ? 24 + TOOLBAR_H + 34 : 30;
        prompts::fill(x, y, w, h, SDL_Color {0, 0, 0, 255});
        prompts::fill(x + 1, y + 1, w - 2, h - 2, SDL_Color {200, 152, 24, 255});
        prompts::fill(x + 2, y + 2, w - 4, h - 4, SDL_Color {24, 40, 96, 255});
        rm->menu_font_small.draw(x + 12, y + 5, head.c_str());
        prompts::drawPrompts(x + 12 + hw + 10 + prompts::promptsWidth({hint}, 14) / 2, y + 4, {hint}, 14);
    }
    //A short message (what was just done), over the toolbar a moment
    if (!s_toast.empty() && SDL_GetTicks() - s_toastAt < 1600 && !palette && !(barShown && s_toolbarTip)) {
        const int tw = rm->menu_font_small.getWidth(s_toast.c_str()) + 20, th = 20;
        const int tx = App::screenWidth / 2 - tw / 2;
        const int ty = !barShown ? App::screenHeight - th - 6 : barY == 0 ? 24 + TOOLBAR_H + 6 : barY - TOOLBAR_H - th - 6;
        prompts::fill(tx, ty, tw, th, SDL_Color {0, 0, 0, 255});
        prompts::fill(tx + 1, ty + 1, tw - 2, th - 2, SDL_Color {24, 40, 96, 255});
        rm->menu_font_small.drawCentered(App::screenWidth / 2, ty + 3, s_toast.c_str());
    }
    //The controls sheet over it all (paused: the pause menu draws it)
    if (s_helpOpen && !game_values.flags.pausegame)
        matchedit::drawControlsSheet();
}
