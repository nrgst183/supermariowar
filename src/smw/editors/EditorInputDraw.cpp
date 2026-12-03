#include "EditorInputInternal.h"
#include "Platform.h"

#include "ui/MI_MenuPanel.h"
#include "WorldShell.h"
#include "ui/SmwTheme.h"
#include "ResourceManager.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <tuple>
#include <vector>

extern CResourceManager* rm;

// Drawing the controllers' cursors and the overlays (EditorInput.h, EditorInputInternal.h)
namespace editors::input::detail {

// ---- drawing

void fill(int x, int y, int w, int h, SDL_Color c)
{
    const SDL_Rect rect {x, y, w, h};
    SDL_FillSurfaceRect(screen, &rect, SDL_MapSurfaceRGB(screen, c.r, c.g, c.b));
}

// A panel around an area
// A cursor: a white glove pointing up and left (Mario Paint's), its cuff in the player's color;
// the fingertip is the hot spot
// A glove's animation: when it last moved, and its button (held, and when it was pressed)
struct Glove {
    float x = -1, y = -1;
    Uint64 movedMs = 0;
    Uint64 pressMs = 0;
    bool down = false;
};
std::map<int, Glove> g_gloves;    // (by pointer: the controllers 0.., the mouse -1, the others online 1000..)

// A cursor: a white glove pointing up and left (Mario Paint's), its cuff in the player's color;
// the fingertip is the hot spot. Still for a moment, it bobs; its button held, the finger bends
// and the hand dips; a press, a little burst at the fingertip.
void drawArrow(float fx, float fy, SDL_Color color, const std::string& label, int id = -2, bool down = false)
{
    const int x0 = static_cast<int>(fx);
    const int y0 = static_cast<int>(fy);
    const Uint64 now = SDL_GetTicks();
    Glove dummy;
    Glove& g = id == -2 ? dummy : g_gloves[id];
    if (g.x != fx || g.y != fy) {
        g.x = fx;
        g.y = fy;
        g.movedMs = now;
    }
    if (down && !g.down)
        g.pressMs = now;
    g.down = down;
    const bool idle = !down && now - g.movedMs > 700;
    const int bob = idle ? static_cast<int>(((now - g.movedMs) / 350) % 2) * 2 : 0;
    if (down) {
        //(pressing: the finger bent down to the spot, the hand lower)
        prompts::art(x0 - 5, y0 + 3, prompts::gloveArt(true), prompts::gloveInks(color), 2);
    } else {
        prompts::art(x0 - 5, y0 - 1 + bob, prompts::gloveArt(), prompts::gloveInks(color), 2);
    }
    //A press: a burst of short white lines around the fingertip
    if (now - g.pressMs < 180 && g.pressMs > 0) {
        const int r = 6 + static_cast<int>((now - g.pressMs) / 40);
        const SDL_Color black {0, 0, 0, 255};
        const SDL_Color white {255, 255, 255, 255};
        const int dirs[][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}};
        for (const auto& d : dirs) {
            const int px = x0 + d[0] * r;
            const int py = y0 + d[1] * r;
            fill(px - 2, py - 2, 4, 4, black);
            fill(px - 1, py - 1, 2, 2, white);
        }
    }
    if (idle || now - g.pressMs < 200)
        s.overlayDirty = true;    //(it moves by itself)
    if (!label.empty()) {
        const int w = rm->menu_font_small.getWidth(label) + 6;
        const int lx = std::min(x0 + 22, SCREEN_W - w);
        const int ly = std::min(y0 + 26, SCREEN_H - 16);
        fill(lx + 2, ly, w - 4, 16, {0, 0, 0, 255});
        fill(lx, ly + 2, w, 12, {0, 0, 0, 255});
        fill(lx + 2, ly + 2, w - 4, 12, color);
        fill(lx + 2, ly + 2, w - 4, 2, theme::shade(color, 140));
        theme::font().draw(lx + 3, ly + 1, label);
    }
}

// A player's reticle on the cell it points at: corner brackets in its color, and its tag
void reticle(float px, float py, SDL_Color c, const std::string& tag)
{
    const int x = static_cast<int>(px) / TILE * TILE;
    const int y = static_cast<int>(py) / TILE * TILE;
    const SDL_Color black {0, 0, 0, 255};
    const int len = 10;
    //Each corner: black under, the color on top
    auto corner = [&](int cx, int cy, int dx, int dy) {
        const int hx = dx > 0 ? cx : cx - len + 1;
        const int vy = dy > 0 ? cy : cy - len + 1;
        fill(hx - 1, cy - 1 - (dy < 0 ? 2 : 0), len + 2, 5, black);
        fill((dx > 0 ? cx : cx - 2) - 1 - (dx < 0 ? 0 : 0), vy - 1, 5, len + 2, black);
        fill(hx, dy > 0 ? cy : cy - 2, len, 3, c);
        fill(dx > 0 ? cx : cx - 2, vy, 3, len, c);
    };
    corner(x - 2, y - 2, 1, 1);
    corner(x + TILE + 1, y - 2, -1, 1);
    corner(x - 2, y + TILE + 1, 1, -1);
    corner(x + TILE + 1, y + TILE + 1, -1, -1);
    //The center: a small dot
    fill(x + TILE / 2 - 2, y + TILE / 2 - 2, 4, 4, black);
    fill(x + TILE / 2 - 1, y + TILE / 2 - 1, 2, 2, c);
    if (!tag.empty()) {
        //The tag on the top left corner (inside the screen)
        const int w = theme::font().getWidth(tag) + 8;
        const int tx = std::clamp(x - 2, 0, SCREEN_W - w);
        const int ty = y - 20 >= 0 ? y - 20 : y + TILE + 4;
        fill(tx, ty, w, 16, black);
        fill(tx + 1, ty + 1, w - 2, 14, c);
        fill(tx + 1, ty + 1, w - 2, 2, theme::shade(c, 140));
        theme::font().draw(tx + 4, ty + 1, tag);
    }
}

// Cells framed (a rectangle being drawn, the area to paste): a dashed frame in a color, and a tag
void cellFrame(int c0, int r0, int c1, int r1, SDL_Color c, const std::string& tag, float pointerY = -1)
{
    const int x = std::min(c0, c1) * TILE;
    const int y = std::min(r0, r1) * TILE;
    const int w = (std::abs(c1 - c0) + 1) * TILE;
    const int h = (std::abs(r1 - r0) + 1) * TILE;
    const SDL_Color black {0, 0, 0, 255};
    fill(x - 1, y - 1, w + 2, 4, black);
    fill(x - 1, y + h - 3, w + 2, 4, black);
    fill(x - 1, y - 1, 4, h + 2, black);
    fill(x + w - 3, y - 1, 4, h + 2, black);
    //(dashes, marching)
    const int phase = static_cast<int>((SDL_GetTicks() / 80) % 8);
    for (int i = -phase; i < w; i += 8) {
        fill(x + std::max(0, i), y, std::min(4, w - std::max(0, i)), 2, c);
        fill(x + std::max(0, i), y + h - 2, std::min(4, w - std::max(0, i)), 2, c);
    }
    for (int i = -phase; i < h; i += 8) {
        fill(x, y + std::max(0, i), 2, std::min(4, h - std::max(0, i)), c);
        fill(x + w - 2, y + std::max(0, i), 2, std::min(4, h - std::max(0, i)), c);
    }
    s.overlayDirty = true;
    if (!tag.empty()) {
        const int tw = theme::font().getWidth(tag) + 8;
        const int tx = std::clamp(x, 0, SCREEN_W - tw);
        //(below; above when the pointer is in its lower half, so the glove doesn't cover it)
        const bool above = (pointerY >= 0 && pointerY >= static_cast<float>(y + h / 2) && y - 20 >= 0) || y + h + 4 + 16 > SCREEN_H;
        const int ty = above ? std::max(0, y - 20) : y + h + 4;
        fill(tx, ty, tw, 16, black);
        fill(tx + 1, ty + 1, tw - 2, 14, c);
        fill(tx + 1, ty + 1, tw - 2, 2, theme::shade(c, 140));
        theme::font().draw(tx + 4, ty + 1, tag);
    }
}

// What A would put down, faint over the map: the selection in each cell of a rectangle (tiles: their
// pattern repeating, as painting does it); erasing, the cells tinted red
void drawGhost(int c0, int r0, int c1, int r1, bool erase)
{
    namespace sh = leveleditor::shell;
    const int x0 = std::clamp(std::min(c0, c1), 0, sh::MAP_COLS - 1);
    const int y0 = std::clamp(std::min(r0, r1), 0, sh::MAP_ROWS - 1);
    const int x1 = std::clamp(std::max(c0, c1), 0, sh::MAP_COLS - 1);
    const int y1 = std::clamp(std::max(r0, r1), 0, sh::MAP_ROWS - 1);
    const SDL_Rect area {x0 * TILE, y0 * TILE, (x1 - x0 + 1) * TILE, (y1 - y0 + 1) * TILE};
    if (erase) {
        static SDL_Surface* red = nullptr;
        if (!red) {
            red = SDL_CreateSurface(TILE, TILE, SDL_PIXELFORMAT_ARGB8888);
            if (!red)
                return;
            SDL_FillSurfaceRect(red, nullptr, SDL_MapSurfaceRGBA(red, 216, 40, 32, 110));
            SDL_SetSurfaceBlendMode(red, SDL_BLENDMODE_BLEND);
        }
        for (int c = x0; c <= x1; c++) {
            for (int r = y0; r <= y1; r++) {
                SDL_Rect dst {c * TILE, r * TILE, TILE, TILE};
                SDL_BlitSurface(red, nullptr, screen, &dst);
            }
        }
        return;
    }
    const sh::Brush b = sh::brush();
    if (b.mode < 0)
        return;
    static SDL_Surface* canvas = nullptr;
    if (!canvas) {
        //(the screen's format: see-through or not, and its alpha modulation, is all it needs)
        canvas = SDL_CreateSurface(SCREEN_W, SCREEN_H, platform::screenFormat());
        if (!canvas)
            return;
        SDL_SetSurfaceBlendMode(canvas, SDL_BLENDMODE_BLEND);
        SDL_SetSurfaceAlphaMod(canvas, 150);
    }
    SDL_FillSurfaceRect(canvas, &area, SDL_MapSurfaceRGBA(canvas, 0, 0, 0, 0));
    SDL_Surface* const was = screen;
    SDL_Surface* const wasDest = blitdest;
    screen = canvas;
    blitdest = canvas;
    for (int c = x0; c <= x1; c++) {
        for (int r = y0; r <= y1; r++) {
            if (b.mode == LevelModeTiles)
                sh::drawBrushTile(b, c - x0, r - y0, c * TILE, r * TILE);
            else
                drawBrush(b, c * TILE, r * TILE);
        }
    }
    screen = was;
    blitdest = wasDest;
    SDL_Rect dst = area;
    SDL_BlitSurface(canvas, &area, screen, &dst);
}

// Where each controller's A would paint now (no tool armed, not drawing a rectangle): the selection,
// faint, in the cell (the tiles: all of them, from there)
void drawGhosts()
{
    namespace sh = leveleditor::shell;
    if (s.armed != Armed::None || s.overlay != Overlay::None || !sh::paintsCells())
        return;
    const int tool = currentTool();
    if (tool == TOOL_PICK)
        return;
    for (const Pointer& p : s.pointers) {
        if (!p.shown || p.drag >= 0 || inWindow(p.x, p.y))
            continue;
        const int c = std::clamp(static_cast<int>(p.x) / TILE, 0, sh::MAP_COLS - 1);
        const int r = std::clamp(static_cast<int>(p.y) / TILE, 0, sh::MAP_ROWS - 1);
        if (tool == TOOL_ERASE) {
            drawGhost(c, r, c, r, true);
            continue;
        }
        const sh::Brush b = sh::brush();
        const int w = b.mode == LevelModeTiles ? b.cols : 1;
        const int h = b.mode == LevelModeTiles ? b.rows : 1;
        drawGhost(c, r, c + w - 1, r + h - 1, false);
    }
}

// The rectangles being drawn, the area about to be pasted, the fill's cell
void drawCellTools()
{
    namespace sh = leveleditor::shell;
    auto cellOf = [](float px, float py, int* c, int* r) {
        *c = std::clamp(static_cast<int>(px) / TILE, 0, sh::MAP_COLS - 1);
        *r = std::clamp(static_cast<int>(py) / TILE, 0, sh::MAP_ROWS - 1);
    };
    const SDL_Color red {216, 40, 32, 255};
    for (size_t k = 0; k < s.pointers.size(); k++) {
        const Pointer& p = s.pointers[k];
        if (p.drag < 0)
            continue;
        int c = 0, r = 0;
        cellOf(p.x, p.y, &c, &r);
        const bool erase = p.drag == B || currentTool() == TOOL_ERASE;
        if (s.armed != Armed::Copy)
            drawGhost(p.dragCol, p.dragRow, c, r, erase);
        const std::string size = std::to_string(std::abs(c - p.dragCol) + 1) + " x " + std::to_string(std::abs(r - p.dragRow) + 1);
        cellFrame(p.dragCol, p.dragRow, c, r, s.armed == Armed::Copy ? SDL_Color {255, 255, 255, 255} : erase ? red : pointerColor(static_cast<int>(k)),
            s.armed == Armed::Copy ? "Copy " + size : erase ? "Clear " + size : size, p.y);
    }
    if (s.mouseDrag) {
        int c = 0, r = 0;
        cellOf(s.cx, s.cy, &c, &r);
        cellFrame(s.mouseDragCol, s.mouseDragRow, c, r, {255, 255, 255, 255}, "Copy", s.cy);
    }
    if (s.mouseRect) {
        int c = 0, r = 0;
        cellOf(s.cx, s.cy, &c, &r);
        if (!s.mouseRectErase)
            drawGhost(s.mouseDragCol, s.mouseDragRow, c, r, false);
        const std::string size = std::to_string(std::abs(c - s.mouseDragCol) + 1) + " x " + std::to_string(std::abs(r - s.mouseDragRow) + 1);
        cellFrame(s.mouseDragCol, s.mouseDragRow, c, r, s.mouseRectErase ? red : SDL_Color {255, 255, 255, 255},
            s.mouseRectErase ? "Clear " + size : size, s.cy);
    }
    if (s.armed == Armed::Paste) {
        int w = 1, h = 1;
        sh::clipboard(&w, &h);
        int c = 0, r = 0;
        cellOf(s.cx, s.cy, &c, &r);
        cellFrame(c, r, std::min(c + w - 1, sh::MAP_COLS - 1), std::min(r + h - 1, sh::MAP_ROWS - 1), {255, 255, 255, 255}, padUsed() ? "Paste here (A)" : "Paste here", s.cy);
    } else if (s.armed == Armed::Fill) {
        int c = 0, r = 0;
        cellOf(s.cx, s.cy, &c, &r);
        cellFrame(c, r, c, r, {255, 255, 255, 255}, padUsed() ? "Fill from here (A)" : "Fill from here", s.cy);
    } else if (s.armed == Armed::Properties) {
        int c = 0, r = 0;
        cellOf(s.cx, s.cy, &c, &r);
        const bool block = sh::hasProperties(c, r);
        cellFrame(c, r, c, r, block ? SDL_Color {255, 255, 255, 255} : red, block ? "Open this block" : "Not a ? block", s.cy);
    }
}

// The tools menu, beside the pointer that opened it
void drawTools()
{
    const SDL_Rect r = toolsRect();
    theme::panel(r.x, r.y, r.w, r.h);
    theme::font().draw(r.x + 14, r.y + 14, "Tools");
    const char* LABELS[] = {"Undo", "Redo", "Copy an area", "Paste", "Fill", "Copy selection", "Delete selection",
        leveleditor::shell::moveReplace() ? "Moving: replaces" : "Moving: merges"};
    static const Art* ARTS[] = {nullptr, nullptr, &ART_MOVE, &ART_BRUSH, &ART_SPRING, &ART_MOVE, &ART_CLOSE, &ART_MOVE};
    static const Art ART_UNDO = {"..#.....", ".##.....", "#######.", ".##....#", "..#....#", ".......#", "..#####.", "........"};
    static const Art ART_REDO = {".....#..", ".....##.", ".#######", "#....##.", "#....#..", "#.......", ".#####..", "........"};
    static const Art ART_FILL = {"...#....", "..#w#...", ".#www#..", "#wwwww#.", ".#www#c.", "..#w#.cc", "...#..cc", "......c."};
    for (int k = 0; k < toolsCount(); k++) {
        const SDL_Rect ir = toolsItemRect(k);
        const bool sel = s.toolsIndex == k;
        const bool usable = toolUsable(k);
        theme::block(ir.x, ir.y, ir.w, ir.h, sel ? (usable ? theme::Tone::Gold : theme::Tone::Gray) : theme::Tone::Dark);
        const Art* art = k == T_UNDO ? &ART_UNDO : k == T_REDO ? &ART_REDO : k == T_FILL ? &ART_FILL : ARTS[k];
        drawArt(ir.x + 6, ir.y + (ir.h - 16) / 2, *art);
        std::string label = LABELS[k];
        if (k == T_UNDO && !s.undos.empty())
            label += " (" + std::to_string(s.undos.size()) + ")";
        if (k == T_REDO && !s.redos.empty())
            label += " (" + std::to_string(s.redos.size()) + ")";
        theme::font().draw(ir.x + 30, ir.y + (ir.h - theme::font().getHeight()) / 2, label);
        if (!usable)
            fill(ir.x + 28, ir.y + ir.h / 2, theme::font().getWidth(label) + 4, 2, {0, 0, 0, 255});
    }
    const bool controller = prompts::lastDevice() == prompts::Device::Controller;
    std::vector<prompts::Prompt> row;
    if (controller)
        row = {{{prompts::Pad::A}, {}, "use"}, {{prompts::Pad::B}, {}, "close"}};
    else
        row = {{{}, {"Ctrl+Z"}, "undo"}, {{}, {"Ctrl+Y"}, "redo"}};
    prompts::drawPrompts(r.x + r.w / 2, r.y + r.h - 26, row, 10);
}

// The whole map, while a left stick is held: the level's (the screen, without the editor's
// panels) or the world, small, with where everyone's glove is
void drawPreview()
{
    const std::vector<coedit::Cursor> remote = coedit::remoteCursors();
    if (s.editor == Editor::World && s.worldPicture) {
        //(the world scaled to fit, over a dark screen)
        fill(0, 0, SCREEN_W, SCREEN_H, {16, 16, 24, 255});
        const int pw = s.worldPicture->w;
        const int ph = s.worldPicture->h;
        const float scale = std::min({1.0f, (SCREEN_W - 40.0f) / static_cast<float>(pw), (SCREEN_H - 90.0f) / static_cast<float>(ph)});
        const int w = static_cast<int>(static_cast<float>(pw) * scale);
        const int h = static_cast<int>(static_cast<float>(ph) * scale);
        const int x = (SCREEN_W - w) / 2;
        const int y = 50 + (SCREEN_H - 90 - h) / 2;
        theme::panel(x - 8, y - 8, w + 16, h + 16);
        const SDL_Rect dst {x, y, w, h};
        SDL_BlitSurfaceScaled(s.worldPicture, nullptr, screen, &dst, SDL_SCALEMODE_LINEAR);
        int ox = 0, oy = 0;
        worldeditor::shell::viewOrigin(&ox, &oy);
        //(the part on the screen now)
        const int vx = x + static_cast<int>(static_cast<float>(ox) * scale);
        const int vy = y + static_cast<int>(static_cast<float>(oy) * scale);
        const int vw = static_cast<int>(SCREEN_W * scale);
        const int vh = static_cast<int>(SCREEN_H * scale);
        const SDL_Color white {255, 255, 255, 255};
        fill(vx, vy, vw, 2, white);
        fill(vx, vy + vh - 2, vw, 2, white);
        fill(vx, vy, 2, vh, white);
        fill(vx + vw - 2, vy, 2, vh, white);
        auto mark = [&](float px, float py, SDL_Color c, const std::string& name, int id) {
            drawArrow(static_cast<float>(x) + (px + static_cast<float>(ox)) * scale, static_cast<float>(y) + (py + static_cast<float>(oy)) * scale, c, name, id);
        };
        for (const coedit::Cursor& c : remote)
            mark(c.x, c.y, c.color, c.name, 1000 + static_cast<int>(&c - remote.data()));
        for (size_t k = 0; k < s.pointers.size(); k++) {
            if (s.pointers[k].shown)
                mark(s.pointers[k].x, s.pointers[k].y, pointerColor(static_cast<int>(k)), "P" + std::to_string(k + 1), static_cast<int>(k));
        }
    } else {
        //(the level: the map is the screen; everyone's reticle and name on it)
        for (const coedit::Cursor& c : remote)
            reticle(c.x, c.y, c.color, c.name);
        for (size_t k = 0; k < s.pointers.size(); k++) {
            const Pointer& p = s.pointers[k];
            if (p.shown)
                reticle(p.x, p.y, pointerColor(static_cast<int>(k)), coedit::active() && k == 0 ? "You" : "P" + std::to_string(k + 1));
        }
    }
    theme::announce(SCREEN_W / 2, 10, s.editor == Editor::World ? "The whole world" : "The whole map");
}

// The tileset screen: the tile under the cursor, framed, and which tileset it is
void drawTilePicker(const leveleditor::shell::TilePicker& picker)
{
    for (size_t k = 0; k < s.pointers.size(); k++) {
        const Pointer& p = s.pointers[k];
        if (!p.shown)
            continue;
        const int c = static_cast<int>(p.x) / TILE;
        const int r = static_cast<int>(p.y) / TILE;
        if (c + picker.viewCol >= picker.cols || r + picker.viewRow >= picker.rows)
            continue;
        const int x = c * TILE;
        const int y = r * TILE;
        const SDL_Color black {0, 0, 0, 255};
        const SDL_Color gold {248, 200, 24, 255};
        fill(x - 3, y - 3, TILE + 6, 3, black);
        fill(x - 3, y + TILE, TILE + 6, 3, black);
        fill(x - 3, y, 3, TILE, black);
        fill(x + TILE, y, 3, TILE, black);
        fill(x - 2, y - 2, TILE + 4, 3, gold);
        fill(x - 2, y + TILE - 1, TILE + 4, 3, gold);
        fill(x - 2, y, 3, TILE, gold);
        fill(x + TILE - 1, y, 3, TILE, gold);
    }
}

// The level editor's chip when the window is closed: what A puts down (or the tool), the layers, the
// cell; with a controller, the last things picked and what its buttons do now
void drawChip()
{
    namespace sh = leveleditor::shell;
    const int tool = currentTool();
    const sh::Brush brush = sh::brush();
    //(the name: the tool when it isn't painting, else the selection, with its size for tiles)
    std::string name = tool == TOOL_ERASE ? "Eraser" : tool == TOOL_PICK ? "Pick: A copies a cell" : selectionName();
    if (tool == TOOL_PAINT && brush.mode == LevelModeTiles)
        name = brushName(brush);
    const int col = static_cast<int>(s.cx) / TILE;
    const int row = static_cast<int>(s.cy) / TILE;
    const std::string where = std::to_string(col) + "," + std::to_string(row);
    const bool controller = prompts::lastDevice() == prompts::Device::Controller;
    const std::vector<prompts::Prompt> row1 = controller ? std::vector<prompts::Prompt> {{{prompts::Pad::Start}, {}, "editor"}}
                                                         : std::vector<prompts::Prompt> {{{}, {"Tab"}, "editor"}};
    //(the buttons: what they do now; with a tool armed, what they do with it)
    bool dragging = false;
    for (const Pointer& p : s.pointers)
        dragging = dragging || p.drag >= 0;
    std::vector<prompts::Prompt> buttons;
    if (s.armed == Armed::Copy)
        buttons = {{{prompts::Pad::A}, {}, "hold and drag over the cells"}, {{prompts::Pad::B}, {}, "stop"}};
    else if (s.armed == Armed::Paste)
        buttons = {{{prompts::Pad::A}, {}, "paste here"}, {{prompts::Pad::B}, {}, "stop pasting"}};
    else if (s.armed == Armed::Fill)
        buttons = {{{prompts::Pad::A}, {}, "fill from this cell"}, {{prompts::Pad::B}, {}, "stop"}};
    else if (s.armed == Armed::Properties)
        buttons = {{{prompts::Pad::A}, {}, "open this ? block"}, {{prompts::Pad::B}, {}, "stop"}};
    else if (dragging)
        buttons = {{{prompts::Pad::LStick}, {}, "size the rectangle"}, {{}, {}, "release to fill it"}};
    else if (sh::paintsCells() && tool != TOOL_PICK)
        buttons = {{{prompts::Pad::A}, {}, tool == TOOL_ERASE ? "erase (hold: area)" : "place (hold: area)"},
            {{prompts::Pad::B}, {}, "erase"}, {{prompts::Pad::X}, {}, "take"}, {{prompts::Pad::Y}, {}, "layer"},
            {{prompts::Pad::RStick}, {}, "tools"}};
    else
        buttons = {{{prompts::Pad::A}, {}, tool == TOOL_PICK ? "take this" : "place"}, {{prompts::Pad::B}, {}, "remove"},
            {{prompts::Pad::X}, {}, "take"}, {{prompts::Pad::Y}, {}, "layer"}, {{prompts::Pad::RStick}, {}, "tools"}};
    const int pw = prompts::promptsWidth(row1, 14);
    const int bw = controller && s.hints ? prompts::promptsWidth(buttons, 10) : 0;
    //(the layers: four boxes, the one painted on lit)
    const int pillW = 22;
    const int layersW = theme::font().getWidth("Layer") + 6 + 4 * (pillW + 3);
    const std::string info = where;
    //(the last things picked, with LB and RB at their ends)
    const bool recents = controller && s.recents.size() >= 2;
    const int recentW = recents ? static_cast<int>(s.recents.size()) * 26 + 2 * prompts::padWidth(prompts::Pad::LB) + 12 : 0;
    const int line2 = layersW + 12 + theme::font().getWidth(info);
    const int w = std::max({46 + std::max(theme::font().getWidth(name), line2) + 16 + pw + 10, bw + 20, recentW + 20});
    const int h = 46 + (recents ? 28 : 0) + (bw > 0 ? 24 : 0);
    //(bottom left; at the top while a pointer is down there)
    bool low = s.cy > SCREEN_H - h - 44 && s.cx < w + 30;
    for (const Pointer& p : s.pointers)
        low = low || (p.shown && p.y > SCREEN_H - h - 44 && p.x < w + 30);
    const int x = 6;
    const int y = low ? 6 : SCREEN_H - h - 6;
    theme::strip(x, y, w, h);
    theme::inset(x + 6, y + 6, 34, 34);
    if (tool == TOOL_ERASE)
        drawArt(x + 15, y + 15, ART_ERASER);
    else if (tool == TOOL_PICK)
        drawArt(x + 15, y + 15, ART_PICK);
    else
        drawSelection(x + 7, y + 7);
    theme::font().draw(x + 46, y + 7, name);
    //(the layers)
    int lx = x + 46;
    theme::font().draw(lx, y + 24, "Layer");
    lx += theme::font().getWidth("Layer") + 6;
    for (int k = 0; k < 4; k++) {
        const bool on = sh::layer() == k;
        theme::block(lx, y + 24, pillW, 16, on ? theme::Tone::Green : theme::Tone::Dark);
        theme::font().drawCentered(lx + pillW / 2, y + 24, std::to_string(k + 1));
        lx += pillW + 3;
    }
    theme::font().draw(lx + 9, y + 24, info);
    prompts::drawPrompts(x + w - pw / 2 - 8, y + 14, row1);
    int by = y + 47;
    if (recents) {
        int rx = x + 10;
        rx += prompts::drawPad(rx, by + 4, prompts::Pad::LB) + 4;
        for (const sh::Brush& b : s.recents) {
            if (b == brush) {
                fill(rx - 2, by - 2, 28, 28, {0, 0, 0, 255});
                fill(rx - 1, by - 1, 26, 26, {248, 200, 24, 255});
            }
            drawScaled(rx, by, 24, [&b](int ix, int iy) { drawBrush(b, ix, iy); });
            rx += 26;
        }
        prompts::drawPad(rx + 2, by + 4, prompts::Pad::RB);
        by += 28;
    }
    if (bw > 0)
        prompts::drawPrompts(x + 10 + bw / 2, by, buttons, 10);
}

// The world editor's chip: the mode, the world, and (with a controller) its buttons
void drawWorldChip()
{
    namespace sh = worldeditor::shell;
    const std::string name = sh::modeName() + (sh::autoPaint() ? "  (auto-paint)" : "");
    const std::string info = sh::worldName() + "   " + std::to_string(static_cast<int>(s.cx) / TILE) + "," +
                             std::to_string(static_cast<int>(s.cy) / TILE);
    const bool controller = prompts::lastDevice() == prompts::Device::Controller;
    const std::vector<prompts::Prompt> row1 = controller ? std::vector<prompts::Prompt> {{{prompts::Pad::Start}, {}, "editor"}}
                                                         : std::vector<prompts::Prompt> {{{}, {"Tab"}, "editor"}};
    const std::vector<prompts::Prompt> buttons = {{{prompts::Pad::A}, {}, "place"}, {{prompts::Pad::B}, {}, "remove"},
        {{prompts::Pad::LT, prompts::Pad::RT}, {}, "shift/ctrl"}, {{prompts::Pad::RStick}, {}, "undo"}, {{prompts::Pad::LStick}, {}, "see all"}};
    const int pw = prompts::promptsWidth(row1, 14);
    const int bw = controller && s.hints ? prompts::promptsWidth(buttons, 10) : 0;
    const int w = std::max(46 + std::max(theme::font().getWidth(name), theme::font().getWidth(info)) + 16 + pw + 10, bw + 20);
    const int h = bw > 0 ? 70 : 46;
    bool low = s.cy > SCREEN_H - h - 44 && s.cx < w + 30;
    for (const Pointer& p : s.pointers)
        low = low || (p.shown && p.y > SCREEN_H - h - 44 && p.x < w + 30);
    const int x = 6;
    const int y = low ? 6 : SCREEN_H - h - 6;
    theme::strip(x, y, w, h);
    theme::inset(x + 6, y + 6, 34, 34);
    theme::icon(x + 15, y + 15, theme::Icon::Star);
    theme::font().draw(x + 46, y + 7, name);
    theme::font().draw(x + 46, y + 24, info);
    prompts::drawPrompts(x + w - pw / 2 - 8, y + 14, row1);
    if (bw > 0)
        prompts::drawPrompts(x + 10 + bw / 2, y + 47, buttons, 10);
}

void drawKeyboard()
{
    const bool controller = prompts::lastDevice() == prompts::Device::Controller;
    const int px = OSK_PANEL_X;
    const int py = OSK_PANEL_Y;
    //The panel (over the dialog: it shows the dialog's title and text itself)
    menupanel::box(px - 4, py - 4, OSK_PANEL_W + 8, OSK_PANEL_H + 8);
    theme::bigFont().drawCentered(SCREEN_W / 2, py + 10, s.oskTitle ? s.oskTitle : "Type");
    if (s.oskPrompt)
        rm->menu_font_small.drawCentered(SCREEN_W / 2, py + 40, s.oskPrompt);
    //The text so far, in a field, with a blinking cursor
    const SDL_Rect field {px + 20, py + 60, OSK_PANEL_W - 40, 36};
    theme::inset(field.x, field.y, field.w, field.h);
    const std::string text = s.oskTyped && s.oskText ? s.oskText : std::string();
    const int tw = theme::bigFont().getWidth(text);
    const int tx = field.x + 12 + std::min(0, field.w - 36 - tw);
    SDL_Rect clip {field.x + 4, field.y, field.w - 8, field.h};
    SDL_SetSurfaceClipRect(screen, &clip);
    theme::bigFont().draw(tx, field.y + 6, text);
    if ((SDL_GetTicks() / 400) % 2 == 0)
        fill(tx + tw + 2, field.y + 7, 3, field.h - 14, {255, 255, 255, 255});
    SDL_SetSurfaceClipRect(screen, nullptr);
    s.overlayDirty = true;    //(the cursor blinks)

    //The keys: the pipes (light green selected; Done green, Shift and Caps Lock green while on), the blocks
    //(gray; the selected one gold, a ? block's, in a white frame); a key pressed is drawn down for a moment
    const std::vector<OskKey>& keys = oskKeys();
    const bool justPressed = s.oskPressedKey >= 0 && SDL_GetTicks() - s.oskPressedMs < 140;
    //(drawn here: the game's menu graphics are put away while an editor runs)
    struct PipeColors {
        SDL_Color light, mid, dark, darker;
    };
    auto pipe = [](const SDL_Rect& r, const PipeColors& c) {
        const SDL_Color black {0, 0, 0, 255};
        //The body, between its lips: a light band on top, shade underneath
        const int bx = r.x + 8;
        const int bw = r.w - 16;
        fill(bx, r.y + 3, bw, 26, black);
        fill(bx, r.y + 4, bw, 24, c.mid);
        fill(bx, r.y + 6, bw, 4, c.light);
        fill(bx, r.y + 20, bw, 4, c.dark);
        fill(bx, r.y + 24, bw, 4, c.darker);
        //The lips at both ends: a little taller and wider
        for (const int lx : {r.x, r.x + r.w - 12}) {
            fill(lx, r.y, 12, 32, black);
            fill(lx + 1, r.y + 1, 10, 30, c.mid);
            fill(lx + 1, r.y + 1, 3, 30, c.light);
            fill(lx + 8, r.y + 1, 3, 30, c.dark);
            fill(lx + 1, r.y + 27, 10, 4, c.darker);
        }
    };
    static const PipeColors GRAY {{176, 192, 192, 255}, {144, 160, 160, 255}, {112, 128, 128, 255}, {53, 64, 64, 255}};
    static const PipeColors LIGHT_GRAY {{216, 228, 228, 255}, {184, 200, 200, 255}, {144, 160, 160, 255}, {80, 96, 96, 255}};
    static const PipeColors GREEN {{107, 203, 0, 255}, {57, 154, 0, 255}, {40, 128, 0, 255}, {9, 60, 0, 255}};
    static const PipeColors LIGHT_GREEN {{180, 255, 64, 255}, {148, 243, 0, 255}, {107, 203, 0, 255}, {16, 113, 0, 255}};
    for (size_t i = 0; i < keys.size(); i++) {
        const OskKey& k = keys[i];
        const bool selected = (controller && s.oskKey == static_cast<int>(i)) || (!controller && s.hoverKey == static_cast<int>(i));
        const bool down = justPressed && s.oskPressedKey == static_cast<int>(i);
        SDL_Rect r = k.r;
        if (down)
            r.y += 2;
        if (k.kind == OSK_CHAR) {
            theme::block(r.x, r.y, r.w, r.h, selected ? theme::Tone::Gold : down ? theme::Tone::Green : theme::Tone::Gray);
            char ch = k.ch;
            if ((s.oskShift != s.oskCaps) && ch >= 'a' && ch <= 'z')
                ch = static_cast<char>(ch - 32);
            theme::bigFont().drawCentered(r.x + r.w / 2, r.y + (r.h - theme::bigFont().getHeight()) / 2 + 1, std::string(1, ch));
            if (selected) {
                const SDL_Color white {255, 255, 255, 255};
                fill(r.x - 3, r.y - 3, r.w + 6, 2, white);
                fill(r.x - 3, r.y + r.h + 1, r.w + 6, 2, white);
                fill(r.x - 3, r.y - 1, 2, r.h + 2, white);
                fill(r.x + r.w + 1, r.y - 1, 2, r.h + 2, white);
            }
            continue;
        }
        const bool on = (k.kind == OSK_SHIFT && s.oskShift) || (k.kind == OSK_CAPS && s.oskCaps);
        pipe(r, selected ? LIGHT_GREEN : (k.kind == OSK_ENTER || on) ? GREEN : down ? LIGHT_GRAY : GRAY);
        static const char* labels[] = {"", "SHIFT", "CAPS LOCK", "CLEAR", "SPACE", "BACKSPACE", "DONE", "CANCEL"};
        //(between the lips: the small font if the large one doesn't fit)
        const bool fits = rm->menu_font_large.getWidth(labels[k.kind]) <= r.w - 30;
        gfxFont& font = fits ? rm->menu_font_large : rm->menu_font_small;
        font.drawCentered(r.x + r.w / 2, r.y + (32 - font.getHeight()) / 2, labels[k.kind]);
    }
    if (justPressed)
        s.overlayDirty = true;    //(it comes up again)

    //The buttons, for the device in use
    std::vector<prompts::Prompt> row;
    if (controller)
        row = {{{prompts::Pad::A}, {}, "type"}, {{prompts::Pad::B}, {}, "delete"}, {{prompts::Pad::X}, {}, "shift"},
            {{prompts::Pad::Y}, {}, "space"}, {{prompts::Pad::Start}, {}, "done"}, {{prompts::Pad::Back}, {}, "cancel"}};
    else
        row = {{{}, {"Enter"}, "done"}, {{}, {"Esc"}, "cancel"}};
    prompts::drawPrompts(SCREEN_W / 2, py + OSK_PANEL_H - 26, row, 14);
    if (!controller)
        rm->menu_font_small.drawCentered(SCREEN_W / 2, py + OSK_PANEL_H - 44, "Type, or click the keys");
}

// The level editor's other screens: a strip with the screen's name and what the buttons do
void drawScreenStrip()
{
    const leveleditor::shell::Screen& sc = s.screen;
    const bool controller = prompts::lastDevice() == prompts::Device::Controller;
    std::vector<prompts::Prompt> row;
    const bool exitShown = s.editor == Editor::Level && leveleditor::shell::exitPrompt();
    if (controller) {
        if (!sc.a.empty())
            row.push_back({{prompts::Pad::A}, {}, sc.a});
        if (!sc.b.empty())
            row.push_back({{prompts::Pad::B}, {}, sc.b});
        if (!sc.shoulders.empty())
            row.push_back({{prompts::Pad::LB, prompts::Pad::RB}, {}, sc.shoulders});
        //(the exit prompt: only its own answers)
        if (!exitShown) {
            row.push_back({{prompts::Pad::Start}, {}, "more"});
            row.push_back({{prompts::Pad::Back}, {}, "done"});
        }
    } else if (exitShown) {
        row.push_back({{}, {"Enter"}, "choose"});
        row.push_back({{}, {"Esc"}, "stay"});
    } else {
        row.push_back({{}, {"Tab"}, "commands"});
        row.push_back({{}, {"Esc"}, "done"});
    }
    //(a long row: closer together)
    const int gap = prompts::promptsWidth(row, 12) > SCREEN_W - 40 ? 6 : 12;
    const int pw = prompts::promptsWidth(row, gap);
    const std::string hold = controller ? sc.holds : std::string();
    const int w = std::min(SCREEN_W - 12, std::max({pw + 24, theme::font().getWidth(sc.title) + 24, theme::font().getWidth(hold) + 24}));
    const int h = hold.empty() ? 48 : 66;
    //(at the bottom; at the top while a cursor is down there)
    bool low = s.cy > SCREEN_H - h - 30;
    for (const Pointer& p : s.pointers)
        low = low || (p.shown && p.y > SCREEN_H - h - 30);
    const int x = (SCREEN_W - w) / 2;
    const int y = low ? 6 : SCREEN_H - h - 6;
    theme::strip(x, y, w, h);
    theme::font().drawCentered(SCREEN_W / 2, y + 6, sc.title);
    prompts::drawPrompts(SCREEN_W / 2, y + 26, row, gap);
    if (!hold.empty())
        theme::font().drawCentered(SCREEN_W / 2, y + 46, hold);
}

// Where the hint bar is: shown, and its top
bool hintsShown(int* top)
{
    const bool controller = prompts::lastDevice() == prompts::Device::Controller;
    const bool shown = controller ? s.hints : SDL_GetTicks() - s.startMs <= 8000;
    //(at the bottom, or at the top while a cursor is down there)
    bool low = s.cy > SCREEN_H - 70;
    for (const Pointer& p : s.pointers)
        low = low || (p.shown && p.y > SCREEN_H - 70);
    if (top)
        *top = low ? 20 : SCREEN_H - 22;
    return shown && s.overlay == Overlay::None;
}

// The controller's buttons (LB hides it); on the keyboard, how to open the actions
void drawHints()
{
    const bool controller = prompts::lastDevice() == prompts::Device::Controller;
    int y = 0;
    if (!hintsShown(&y))
        return;
    //(the help has its own table, and any button closes it)
    if (s.editor == Editor::Level && leveleditor::shell::helpShown())
        return;
    std::vector<std::tuple<prompts::Pad, std::string, std::string>> items;
    if (controller)
        items = {{prompts::Pad::A, "", "place"}, {prompts::Pad::B, "", "remove"}, {prompts::Pad::X, "", "shift"},
            {prompts::Pad::Y, "", "ctrl"}, {prompts::Pad::RB, "", "ok"}, {prompts::Pad::Start, "", "editor"},
            {prompts::Pad::Back, "", "back"}, {prompts::Pad::LB, "", "hide bar"}};
    else
        items = {{prompts::Pad::Start, "Tab", "editor"}, {prompts::Pad::Back, "F1", "help"}, {prompts::Pad::B, "Esc", "back"}};
    const int gap = 7;
    int w = 8;
    for (const auto& [pad, key, label] : items)
        w += prompts::promptWidth(pad, key, label) + gap;
    const int x = (SCREEN_W - w) / 2;
    theme::strip(x - 6, y - 6, w + 12, 28);
    int ix = x + 4;
    for (const auto& [pad, key, label] : items)
        ix += prompts::drawPrompt(ix, y, pad, key, label) + gap;
}

// The level editor's help (F1): a table of what the controller's buttons do, or the mouse's and the
// keys' (whichever was used last; the prompts draw that device's)
void drawLevelHelp()
{
    const bool controller = prompts::lastDevice() == prompts::Device::Controller;
    struct Line {
        prompts::Pad pad;
        const char* key;
        std::string text;
    };
    using prompts::Pad;
    //(the shoulders' names as the style draws them: RB, or the original's Black)
    const Line PAD[] = {
        {Pad::A, "", "place (hold and move: a rectangle)"},
        {Pad::B, "", "erase (hold and move: a rectangle)"},
        {Pad::LT, "", "held: A and B paint and erase freely"},
        {Pad::X, "", "pick up what's under the cursor"},
        {Pad::Y, "", "the next layer"},
        {Pad::LB, "", "and " + prompts::padName(Pad::RB) + ": what you used lately"},
        {Pad::LStick, "", "move (pressed: the whole map)"},
        {Pad::RStick, "", "move slowly (pressed: the tools)"},
        {Pad::Start, "", "the editor window: everything else"},
        {Pad::Back, "", "leave the editor"},
    };
    const Line KEYS[] = {
        {Pad::A, "", "place (drag: paint)"},
        {Pad::B, "RMB", "erase"},
        {Pad::A, "Shift", "and drag: fill a rectangle"},
        {Pad::A, "Alt", "and click: pick up a cell"},
        {Pad::A, "Wheel", "what you used lately (Ctrl: the layer)"},
        {Pad::A, "Middle", "button: the tools"},
        {Pad::A, "Ctrl+Z", "undo (Ctrl+Y: redo)"},
        {Pad::A, "Ctrl+C", "copy an area (Ctrl+V: paste it)"},
        {Pad::A, "Tab", "the editor window: every command, with its key"},
        {Pad::A, "Esc", "leave the editor"},
    };
    const Line* lines = controller ? PAD : KEYS;
    const int count = 10;
    const int lineH = 24;
    const int w = 500;
    const int h = 70 + count * lineH + 30;
    const int x = (SCREEN_W - w) / 2;
    const int y = (SCREEN_H - h) / 2;
    theme::panel(x, y, w, h);
    theme::font().drawCentered(SCREEN_W / 2, y + 14, controller ? "Map editor: the controller" : "Map editor: the mouse and keys");
    for (int k = 0; k < count; k++)
        prompts::drawPrompt(x + 30, y + 50 + k * lineH, lines[k].pad, lines[k].key, lines[k].text);
    rm->menu_font_small.drawCentered(SCREEN_W / 2, y + h - 26,
        controller ? "Elsewhere, the bar at the bottom shows the buttons" : "Elsewhere, Tab lists a screen's commands");
}

// Who is editing (online), and the latest notice
void drawSession()
{
    const std::vector<coedit::Person> people = coedit::people();
    if (!people.empty()) {
        const int lineH = 18;
        int w = theme::font().getWidth("Editing together") + 28;
        for (const coedit::Person& p : people)
            w = std::max(w, theme::font().getWidth(p.name + (p.you ? " (you)" : "")) + (p.host ? 64 : 46));
        const int h = lineH * static_cast<int>(people.size()) + 46;
        const int x = 2;
        //(above the hint bar when it is at the bottom)
        int hintsTop = 0;
        const int bottom = hintsShown(&hintsTop) && hintsTop > SCREEN_H / 2 ? hintsTop - 6 : SCREEN_H;
        const int y = bottom - h;
        theme::panel(x, y, w, h);
        theme::font().draw(x + 14, y + 10, "Editing together");
        int py = y + 30;
        for (const coedit::Person& p : people) {
            //A coin in their color
            prompts::art(x + 14, py + 1, {
                ".####.",
                "#llcc#",
                "#lcDc#",
                "#ccDc#",
                "#ccDd#",
                "#cccd#",
                "#ccdd#",
                ".####.",
            }, {{'#', {0, 0, 0, 255}}, {'l', theme::shade(p.color, 150)}, {'c', p.color}, {'d', theme::shade(p.color, 60)},
                {'D', theme::shade(p.color, 75)}}, 2);
            const std::string name = p.name + (p.you ? " (you)" : "");
            theme::font().draw(x + 32, py, name);
            if (p.host)
                theme::crown(x + 36 + theme::font().getWidth(name), py + 1);
            py += lineH;
        }
    }
    const std::string notice = coedit::notice();
    if (!notice.empty()) {
        //An announcement (the card: a 1-up for who came, else a Bob-omb)
        const bool came = notice.find("joined") != std::string::npos;
        theme::announce(SCREEN_W / 2, 36, notice, [came](int ix, int iy) {
            theme::statusIcon(ix + 8, iy + 8, came ? theme::Status::Good : theme::Status::Warn);
        });
    }
}

bool overlayWanted()
{
    if (s.overlay != Overlay::None || coedit::active() || !coedit::notice().empty() || levelMap() || s.mouseUsed || !s.screen.title.empty() ||
        s.preview || toastShown())
        return true;
    if (prompts::lastDevice() == prompts::Device::Controller ? s.hints && !s.pointers.empty() : SDL_GetTicks() - s.startMs < 8000)
        return true;
    for (const Pointer& p : s.pointers) {
        if (p.shown)
            return true;
    }
    return false;
}

void drawOverlay()
{
    if (!rm)
        return;
    const bool mapView = s.editor != Editor::Level || leveleditor::shell::inMapView();
    const bool keyboard = s.overlay == Overlay::Keyboard;
    const std::vector<coedit::Cursor> remote = coedit::remoteCursors();
    //The whole map: nothing else
    if (s.preview && !keyboard) {
        drawPreview();
        if (s.editor == Editor::Level) {
            for (const coedit::Cursor& c : remote)
                drawArrow(c.x, c.y, c.color, std::string(), 1000 + static_cast<int>(&c - remote.data()));
            for (size_t k = 0; k < s.pointers.size(); k++) {
                if (s.pointers[k].shown)
                    drawArrow(s.pointers[k].x, s.pointers[k].y, pointerColor(static_cast<int>(k)), std::string(), static_cast<int>(k));
            }
        }
        return;
    }
    //The tileset screen: the tile under each cursor
    leveleditor::shell::TilePicker picker;
    if (s.editor == Editor::Level && !keyboard && leveleditor::shell::tilePicker(&picker))
        drawTilePicker(picker);
    if (levelMap() && !keyboard) {
        drawGhosts();
        drawCellTools();
    }
    //Where everyone edits: a reticle on each player's cell
    if (mapView && !keyboard) {
        const bool several = s.pointers.size() > 1 || coedit::active();
        for (const coedit::Cursor& c : remote) {
            if (!inWindow(c.x, c.y))
                reticle(c.x, c.y, c.color, c.name);
        }
        if (s.owner < 0 && s.mouseUsed && !inWindow(s.cx, s.cy))
            reticle(s.cx, s.cy, pointerColor(0), several ? (coedit::active() ? "You" : "P1") : std::string());
        for (size_t k = 0; k < s.pointers.size(); k++) {
            const Pointer& p = s.pointers[k];
            if (p.shown && !inWindow(p.x, p.y))
                reticle(p.x, p.y, pointerColor(static_cast<int>(k)), several ? "P" + std::to_string(k + 1) : std::string());
        }
    }
    if (s.overlay == Overlay::None) {
        if (levelMap())
            drawChip();
        else if (s.editor == Editor::World && worldeditor::shell::inMapView())
            drawWorldChip();
        else if (!s.screen.title.empty())
            drawScreenStrip();
        else
            drawHints();
    }
    drawSession();
    if (s.overlay == Overlay::Window)
        drawWindow();
    else if (keyboard)
        drawKeyboard();
    else if (s.overlay == Overlay::Tools)
        drawTools();
    if (toastShown() && !keyboard)
        theme::announce(SCREEN_W / 2, 36, s.toast);
    //The cursors on top (the controllers' drawn pointers; the others' online)
    for (const coedit::Cursor& c : remote)
        drawArrow(c.x, c.y, c.color, mapView ? std::string() : c.name, 1000 + static_cast<int>(&c - remote.data()));
    if (!keyboard) {
        for (size_t k = 0; k < s.pointers.size(); k++) {
            const Pointer& p = s.pointers[k];
            if (p.shown)
                drawArrow(p.x, p.y, pointerColor(static_cast<int>(k)), std::string(), static_cast<int>(k), p.pad.buttons[A] || p.pad.buttons[B]);
        }
    }
    //The mouse: a glove too, on top
    if (s.mouseUsed && s.mouseX >= 0)
        drawArrow(s.mouseX, s.mouseY, pointerColor(0), std::string(), -1, (SDL_GetMouseState(nullptr, nullptr) & (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK)) != 0);
}

// Presents the frame with the overlay; the screen keeps the editor's frame
//(the overlay is drawn on a copy of the frame, which is shown: the screen is left as the editor drew
//it, for the editors that draw only what changes. One copy of the screen a frame, not two: on the
//Xbox a copy of the whole screen is some 4 ms)
void present()
{
    if (!screen)
        return;
    if (!s.frame || s.frame->w != screen->w || s.frame->h != screen->h || s.frame->format != screen->format) {
        if (s.frame)
            SDL_DestroySurface(s.frame);
        s.frame = SDL_CreateSurface(screen->w, screen->h, screen->format);
    }
    const bool overlay = overlayWanted() && s.frame;
    if (overlay) {
        SDL_BlitSurface(screen, nullptr, s.frame, nullptr);
        SDL_Surface* const editorScreen = screen;
        SDL_Surface* const editorDest = blitdest;
        screen = s.frame;
        blitdest = s.frame;
        drawOverlay();
        screen = editorScreen;
        blitdest = editorDest;
    }
    if (!g_pendingShot.empty()) {
        //(the screenshot is of the screen: the overlay on it for a moment)
        SDL_Surface* const frame = overlay ? SDL_DuplicateSurface(screen) : nullptr;
        if (frame)
            SDL_BlitSurface(s.frame, nullptr, screen, nullptr);
        gfx_save_screenshot(g_testShotDir + "/" + g_pendingShot + ".png");
        if (frame) {
            SDL_BlitSurface(frame, nullptr, screen, nullptr);
            SDL_DestroySurface(frame);
        }
        printf("shots: saved %s/%s.png\n", g_testShotDir.c_str(), g_pendingShot.c_str());
        g_pendingShot.clear();
    }
    if (overlay)
        gfx_flipsurface(s.frame);
    else
        gfx_flipscreen();
    s.lastPresentMs = SDL_GetTicks();
    s.overlayDirty = false;
}

} // namespace editors::input::detail

namespace leveleditor::shell {

void drawHelp()
{
    editors::input::detail::drawLevelHelp();
}

void drawConfirm(const char* question, const char* detail, bool yes)
{
    menupanel::dialogBox();
    rm->menu_font_large.drawCentered(320, 195, question);
    rm->menu_font_large.drawCentered(320, 220, detail);
    menupanel::dialogChoice(320, 252, "Yes", "No", yes);
}

} // namespace leveleditor::shell

