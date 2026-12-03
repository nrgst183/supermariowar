#include "EditorInputInternal.h"

#include "ui/InputPrompts.h"
#include "ui/SmwTheme.h"
#include "map.h"
#include "ResourceManager.h"

#include <algorithm>
#include <string>
#include <vector>

extern CResourceManager* rm;

// The editor window (Tab / Start; EditorInputInternal.h): its look, the level editor's palettes, the
// layout of its widgets (each drawn is clickable), the controller's highlight, the pages
namespace editors::input::detail {

// ---- the window's look

void drawArt(int x, int y, const Art& art, int scale)
{
    prompts::art(x, y, art, {{'#', {0, 0, 0, 255}}, {'w', {255, 255, 255, 255}}, {'b', {168, 96, 40, 255}}, {'d', {112, 56, 16, 255}},
                                {'g', {56, 184, 48, 255}}, {'G', {152, 232, 88, 255}}, {'r', {216, 40, 32, 255}}, {'y', {248, 208, 48, 255}},
                                {'c', {104, 168, 240, 255}}, {'s', {168, 168, 176, 255}}}, scale);
}

// ---- the level editor's palettes

struct Entry {
    int id;
    const char* name;
    const char* tip;
};

const Entry BLOCKS[] = {
    {0, "Brick block", "breaks when a big player hits it from below"},
    {1, "? block", "gives a power-up when hit (set what's inside on the Modes page)"},
    {2, "Donut block", "falls a moment after a player stands on it"},
    {3, "Flip block", "spins when hit, and players fall through it while it spins"},
    {4, "Bounce block", "bounces a player that hits it from below"},
    {5, "Note block", "bounces players that land on it"},
    {6, "Throw block", "hold run to pick it up, then throw it"},
    {15, "View block", "a ? block that shows what's inside"},
    {16, "Red throw block", "hold run to pick it up, then throw it"},
    {17, "Red note block", "a note block with a big bounce"},
    {18, "Blue note block", "a note block with a small bounce"},
    {19, "Gray throw block", "hold run to pick it up, then throw it"},
};
const Entry BREAKABLE[] = {
    {20, "Fireball block", "only a fireball breaks it"}, {21, "Feather block", "only a cape spin breaks it"},
    {22, "Shell block", "only a thrown shell breaks it"}, {23, "Bob-omb block", "only a Bob-omb's blast breaks it"},
    {24, "Boomerang block", "only a boomerang breaks it"}, {25, "Hammer block", "only a hammer breaks it"},
    {26, "Kuribo's shoe block", "only a Kuribo's shoe breaks it"}, {27, "P-wings block", "only a player with P-wings breaks it"},
    {28, "Star block", "only a player with a star breaks it"}, {29, "Leaf block", "only a tail swipe breaks it"},
};
const char* COLORS[] = {"Red", "Green", "Yellow", "Blue"};
const Entry ITEMS[] = {
    {0, "Spring", "bounces whoever lands on it, and can be carried"}, {1, "Spike", "hurts whoever touches it"},
    {2, "Kuribo's shoe", "hop in to stomp on anything"}, {3, "Gold spring", "a spring with a much bigger bounce"},
    {4, "Sticky Kuribo's shoe", "a Kuribo's shoe you can't get out of"}, {5, "Throw box", "pick it up and throw it; it breaks when it hits"},
};
const char* TILE_TYPES[] = {"Solid", "Solid on top", "Ice", "Death", "Death on top", "Death on bottom", "Death on left", "Death on right",
    "Ice on top", "Ice, death on bottom", "Ice, death on left", "Ice, death on right", "Super death", "Super death on top",
    "Super death on bottom", "Super death on left", "Super death on right", "Player death"};

// Where a block is in the block sheet (32 pixels a block)
SDL_Rect blockSrc(int id, bool on)
{
    if (id >= 0 && id <= 6)
        return {id * 32, 0, 32, 32};
    if (id >= 15 && id <= 19)
        return {(id - 15) * 32, 32, 32, 32};
    if (id >= 7 && id <= 10)
        return {224 + (id - 7) * 32, on ? 0 : 32, 32, 32};
    if (id >= 11 && id <= 14)
        return {352 + (id - 11) * 32, on ? 0 : 32, 32, 32};
    return {(id - 20) * 32, 64, 32, 32};
}

void drawBlock(int x, int y, int id, bool on)
{
    if (rm->spr_blocks[0])
        rm->spr_blocks[0].draw(x, y, blockSrc(id, on));
}

// ---- laying out and drawing the window: every widget drawn is also clickable

struct Layout {
    SDL_Rect win {};
    int x = 0;      // the page's left
    int w = 0;      // and width
    int y = 0;      // where the next thing goes
};

// While the page is drawn: its visible part (widgets outside it can't be clicked)
SDL_Rect g_clip {0, 0, SCREEN_W, SCREEN_H};
SDL_Rect g_pageView {};    // the scrolling part of the page (the last frame's)

// (widgets scrolled out of the page stay in the list: the d-pad can go to them, and the page scrolls)
void addWidget(const SDL_Rect& r, std::function<void()> act, std::string tip, Zone zone = ZONE_PAGE, bool selected = false, bool pick = false)
{
    Widget w;
    w.r = r;
    w.act = std::move(act);
    w.tip = std::move(tip);
    w.visible = SDL_GetRectIntersection(&r, &g_clip, &w.hit);
    w.zone = zone;
    w.selected = selected;
    w.pick = pick;
    g_widgets.push_back(std::move(w));
}

bool sameRect(const SDL_Rect& a, const SDL_Rect& b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

bool hovered(const SDL_Rect& r)
{
    return s.hover >= 0 && sameRect(s.hoverRect, r);
}

// ---- the highlight (a controller's d-pad in the window)

int focusIndex()
{
    if (!s.focusValid)
        return -1;
    for (size_t k = 0; k < g_widgets.size(); k++) {
        if (sameRect(g_widgets[k].r, s.focusRect))
            return static_cast<int>(k);
    }
    return -1;
}

// The page scrolled so the highlight shows
void scrollToFocus()
{
    const int k = focusIndex();
    if (k < 0 || g_widgets[static_cast<size_t>(k)].zone != ZONE_PAGE || g_pageView.h <= 0)
        return;
    const SDL_Rect& r = g_widgets[static_cast<size_t>(k)].r;
    int delta = 0;
    if (r.y < g_pageView.y)
        delta = r.y - g_pageView.y - 4;
    else if (r.y + r.h > g_pageView.y + g_pageView.h)
        delta = r.y + r.h - (g_pageView.y + g_pageView.h) + 4;
    const int scroll = std::clamp(s.scroll + delta, 0, s.scrollMax);
    s.focusRect.y -= scroll - s.scroll;
    s.scroll = scroll;
}

void focusOn(int k)
{
    s.focusRect = g_widgets[static_cast<size_t>(k)].r;
    s.focusValid = true;
    scrollToFocus();
    s.hover = k;
    s.hoverRect = s.focusRect;
    s.overlayDirty = true;
}

// Once the window is laid out: the highlight on a widget (the page's selected item, else its first)
void settleFocus()
{
    if (focusIndex() >= 0) {
        s.hover = focusIndex();
        s.hoverRect = s.focusRect;
        return;
    }
    int best = -1;
    for (int pass = 0; pass < 4 && best < 0; pass++) {
        for (size_t k = 0; k < g_widgets.size() && best < 0; k++) {
            const Widget& w = g_widgets[k];
            const bool ok = pass == 0 ? w.zone == ZONE_PAGE && w.selected
                          : pass == 1 ? w.zone == ZONE_PAGE
                          : pass == 2 ? w.zone == ZONE_RAIL && w.selected
                                      : true;
            if (ok)
                best = static_cast<int>(k);
        }
    }
    if (best >= 0)
        focusOn(best);
}

// The highlight to the nearest widget that way
void moveFocus(int dx, int dy)
{
    const int from = focusIndex();
    if (from < 0)
        return;
    const SDL_Rect& a = g_widgets[static_cast<size_t>(from)].r;
    const float ax = a.x + a.w / 2.0f;
    const float ay = a.y + a.h / 2.0f;
    int best = -1;
    float bestScore = 1e9f;
    for (size_t k = 0; k < g_widgets.size(); k++) {
        if (static_cast<int>(k) == from)
            continue;
        const SDL_Rect& b = g_widgets[k].r;
        //(beyond the highlight's edge that way)
        const bool beyond = dx > 0 ? b.x >= a.x + a.w - 2 : dx < 0 ? b.x + b.w <= a.x + 2 : dy > 0 ? b.y >= a.y + a.h - 2 : b.y + b.h <= a.y + 2;
        if (!beyond)
            continue;
        const float bx = b.x + b.w / 2.0f;
        const float by = b.y + b.h / 2.0f;
        const float along = dx != 0 ? (bx - ax) * static_cast<float>(dx) : (by - ay) * static_cast<float>(dy);
        //(how far off the line: rows and columns that overlap count as on it)
        const float across = dx != 0 ? std::max(0.0f, std::max(static_cast<float>(a.y - (b.y + b.h)), static_cast<float>(b.y - (a.y + a.h))))
                                     : std::max(0.0f, std::max(static_cast<float>(a.x - (b.x + b.w)), static_cast<float>(b.x - (a.x + a.w))));
        const float score = along + across * 4.0f;
        if (score < bestScore) {
            bestScore = score;
            best = static_cast<int>(k);
        }
    }
    if (best >= 0)
        focusOn(best);
}

// Text wrapped to a width (at most maxLines lines: the last one ends in "..." if cut); returns the height used
int drawWrapped(int x, int y, int w, const std::string& text, int maxLines = 99)
{
    gfxFont& f = theme::font();
    const int lineH = f.getHeight();
    std::vector<std::string> lines;
    std::string line;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t space = text.find(' ', pos);
        if (space == std::string::npos)
            space = text.size();
        const std::string word = text.substr(pos, space - pos);
        const std::string trial = line.empty() ? word : line + " " + word;
        if (!line.empty() && f.getWidth(trial) > w) {
            lines.push_back(line);
            line = word;
        } else {
            line = trial;
        }
        pos = space + 1;
    }
    if (!line.empty())
        lines.push_back(line);
    if (static_cast<int>(lines.size()) > maxLines) {
        lines.resize(static_cast<size_t>(maxLines));
        std::string& last = lines.back();
        while (!last.empty() && f.getWidth(last + "...") > w)
            last.pop_back();
        last += "...";
    }
    for (size_t k = 0; k < lines.size(); k++)
        f.draw(x, y + static_cast<int>(k) * lineH, lines[k]);
    return static_cast<int>(lines.size()) * lineH;
}

// A palette cell (a 32 pixel picture, framed): gold when selected, green under the pointer
void cell(const SDL_Rect& r, bool selected, const std::function<void(int, int)>& picture, std::function<void()> act, const std::string& tip)
{
    const bool hover = hovered(r);
    theme::block(r.x, r.y, r.w, r.h, selected ? theme::Tone::Gold : hover ? theme::Tone::Green : theme::Tone::Dark);
    picture(r.x + (r.w - 32) / 2, r.y + (r.h - 32) / 2);
    addWidget(r, std::move(act), tip, ZONE_PAGE, selected, true);
}

// A button with a label (and an icon)
void button(const SDL_Rect& r, const std::string& label, bool selected, std::function<void()> act, const std::string& tip,
    const Art* icon = nullptr, const char* key = nullptr)
{
    const bool hover = hovered(r);
    theme::block(r.x, r.y, r.w, r.h, hover ? theme::Tone::Green : selected ? theme::Tone::Gold : theme::Tone::Gray);
    int tx = r.x + 8;
    if (icon) {
        drawArt(r.x + 5, r.y + (r.h - 16) / 2, *icon);
        tx = r.x + 26;
    }
    theme::font().draw(tx, r.y + (r.h - theme::font().getHeight()) / 2, label);
    if (key) {
        const int kw = std::max(16, theme::font().getWidth(key) + 8);
        prompts::drawKey(r.x + r.w - kw - 4, r.y + (r.h - 16) / 2, key);
    }
    addWidget(r, std::move(act), tip, ZONE_PAGE, selected);
}

// A small labelled heading in the page
void section(Layout& l, const char* title)
{
    theme::font().draw(l.x, l.y, title);
    fill(l.x, l.y + theme::font().getHeight() + 1, l.w, 1, theme::shade(theme::scheme().edge.a ? theme::scheme().edge : theme::scheme().rim, 70));
    l.y += theme::font().getHeight() + 5;
}

// A grid of palette cells
template <typename F>
void grid(Layout& l, int count, F each, int wantCols = 0)
{
    const int size = 36;
    const int cols = wantCols > 0 ? wantCols : std::max(1, (l.w + 2) / (size + 2));
    for (int k = 0; k < count; k++) {
        const SDL_Rect r {l.x + (k % cols) * (size + 2), l.y + (k / cols) * (size + 2), size, size};
        each(k, r);
    }
    l.y += ((count + cols - 1) / cols) * (size + 2) + 6;
}

void pageButton(Layout& l, const std::string& label, std::function<void()> act, const std::string& tip, const Art* icon = nullptr,
    const char* key = nullptr, bool selected = false)
{
    button({l.x, l.y, l.w, 24}, label, selected, std::move(act), tip, icon, key);
    l.y += 27;
}

// ---- the pages

struct Page {
    const char* name;
    const Art* art;           // its icon (or a sprite, see drawPageIcon)
    const char* about;        // what it is
};

const Page LEVEL_PAGES[] = {
    {"Terrain", &ART_GROUND, "Ground, walls and scenery. Take tiles from a tileset and paint them on one of 4 layers."},
    {"Blocks", nullptr, "Things players can bump, break, bounce on and flip. Pick one, then click on the map."},
    {"Items", &ART_SPRING, "Springs, spikes, shoes and boxes that start on the map."},
    {"Types", &ART_TYPES, "How tiles behave: solid, solid on top, icy or deadly. Paint them over the tiles."},
    {"Zones", &ART_ZONE, "Mark the places where players can't spawn or items can't appear."},
    {"Warps", &ART_PIPE, "Pipes and doors that take players to another warp of the same color."},
    {"Platforms", &ART_PLATFORM, "Moving platforms. Set their tiles, path and speed."},
    {"Hazards", &ART_FIRE, "Fireballs, rotodiscs, bullet bills and other things that move on their own."},
    {"Modes", &ART_FLAG, "Race goals and flag bases, for the modes that use them."},
    {"Look", &ART_LOOK, "The map's background, eyecandy and music."},
    {"File", &ART_DISK, "Create, open and save maps, or leave the editor."},
};
constexpr int LEVEL_PAGE_COUNT = static_cast<int>(sizeof(LEVEL_PAGES) / sizeof(LEVEL_PAGES[0]));

// The world editor's pages: its commands, by group
std::vector<std::string> worldGroups()
{
    std::vector<std::string> groups;
    for (const Action& a : WORLD_ACTIONS) {
        if (a.group[0])
            groups.push_back(a.group);
    }
    return groups;
}

int pageCount()
{
    return s.editor == Editor::Level ? LEVEL_PAGE_COUNT : static_cast<int>(worldGroups().size());
}

void drawPageIcon(int x, int y, int page, int size = 16)
{
    //(the pixel art at a whole number of times its 8 pixels; the sprites scaled)
    const int scale = std::max(2, size / 8);
    const int pad = (size - 8 * scale) / 2;
    if (s.editor != Editor::Level) {
        static const Art* arts[] = {&ART_BRUSH, &ART_LOOK, &ART_DISK, &ART_CLOSE};
        drawArt(x + pad, y + pad, *arts[std::min(page, 3)], scale);
        return;
    }
    if (LEVEL_PAGES[page].art)
        drawArt(x + pad, y + pad, *LEVEL_PAGES[page].art, scale);
    else if (size == 16)
        theme::icon(x, y, theme::Icon::QuestionBlock);
    else
        drawScaled(x, y, size, [](int ix, int iy) { theme::icon(ix + 8, iy + 8, theme::Icon::QuestionBlock); });
}

void levelPage(Layout& l)
{
    namespace sh = leveleditor::shell;
    const int mode = sh::mode();
    switch (s.category) {
        case LevelPageTerrain: {
            section(l, "Selected tiles");
            const SDL_Rect box {l.x, l.y, 72, 72};
            theme::inset(box.x, box.y, box.w, box.h);
            if (!sh::drawTiles(box.x + 4, box.y + 4, 64))
                theme::font().drawCentered(box.x + 36, box.y + 28, "none");
            theme::font().draw(l.x + 82, l.y + 4, mode == LevelModeTiles ? "Painting" : "Not painting");
            theme::font().draw(l.x + 82, l.y + 20, "on layer " + std::to_string(sh::layer() + 1));
            l.y += 80;
            pageButton(l, "Choose tiles", [] { runKey(SDLK_T); }, "Open the tilesets. Drag across tiles to take several", &ART_GROUND, "T",
                mode == LevelModeTiles);
            pageButton(l, "Animated tiles", [] { runKey(SDLK_A); }, "Moving tiles like water, lava and coins", &ART_LOOK, "A", mode == LevelModeAnimatedTiles);
            pageButton(l, "Use the tiles", [] { sh::setMode(LevelModeTiles); }, "Back to painting the selected tiles", &ART_BRUSH, nullptr, false);
            break;
        }
        case LevelPageBlocks: {
            section(l, "Blocks");
            grid(l, 12, [&](int k, const SDL_Rect& r) {
                const Entry& e = BLOCKS[k];
                cell(r, mode == LevelModeBlocks && sh::block() == e.id, [&](int x, int y) { drawBlock(x, y, e.id, true); },
                    [id = e.id] { sh::setBlock(id, true); }, std::string(e.name) + ": " + e.tip);
            });
            section(l, "ON/OFF switches");
            grid(l, 8, [&](int k, const SDL_Rect& r) {
                const int color = k % 4;
                const bool on = k < 4;
                const int id = MapBlock_SwitchToggleRed + color;
                cell(r, mode == LevelModeBlocks && sh::block() == id && sh::switchOn(color) == on, [&](int x, int y) { drawBlock(x, y, id, on); },
                    [id, on] { sh::setBlock(id, on); },
                    std::string(COLORS[color]) + " switch, starts " + (on ? "ON" : "OFF") + ". Hit it to flip every " + COLORS[color] + " switch block");
            }, 4);
            section(l, "Switch blocks");
            grid(l, 8, [&](int k, const SDL_Rect& r) {
                const int color = k % 4;
                const bool on = k < 4;
                const int id = MapBlock_SwitchBlockRed + color;
                cell(r, mode == LevelModeBlocks && sh::block() == id && sh::switchBlockOn() == on, [&](int x, int y) { drawBlock(x, y, id, on); },
                    [id, on] { sh::setBlock(id, on); },
                    std::string(COLORS[color]) + " switch block, starts " + (on ? "solid" : "as an outline") + ". " + COLORS[color] + " switches flip it");
            }, 4);
            section(l, "Breakable only by...");
            grid(l, 10, [&](int k, const SDL_Rect& r) {
                const Entry& e = BREAKABLE[k];
                cell(r, mode == LevelModeBlocks && sh::block() == e.id, [&](int x, int y) { drawBlock(x, y, e.id, true); },
                    [id = e.id] { sh::setBlock(id, true); }, std::string(e.name) + ": " + e.tip);
            });
            break;
        }
        case LevelPageItems:
            section(l, "Map items");
            grid(l, 6, [&](int k, const SDL_Rect& r) {
                const Entry& e = ITEMS[k];
                cell(r, mode == LevelModeMapItems && sh::item() == e.id,
                    [&](int x, int y) {
                        if (rm->spr_mapitems[0])
                            rm->spr_mapitems[0].draw(x, y, {e.id * 32, 0, 32, 32});
                    },
                    [id = e.id] { sh::setItem(id); }, std::string(e.name) + ": " + e.tip);
            });
            break;
        case LevelPageTypes:
            section(l, "Tile types");
            grid(l, 18, [&](int k, const SDL_Rect& r) {
                cell(r, mode == LevelModeTileTypes && sh::tileType() == k + 1,
                    [&](int x, int y) {
                        if (rm->spr_transparenttiles)
                            rm->spr_transparenttiles.draw(x, y, {k * 32, 0, 32, 32});
                    },
                    [k] { sh::setTileType(k + 1); }, TILE_TYPES[k]);
            });
            l.y += 4;
            pageButton(l, "Clear all tile types", [] {
                if (!confirmed("clear-types", "This removes every tile type from the map"))
                    return;
                sh::setMode(LevelModeTileTypes);
                runKey(SDLK_DELETE, false, false, true);
            }, "Remove every tile type from the map", &ART_TYPES, "Del");
            break;
        case LevelPageZones:
            pageButton(l, "No player starts", [] { runKey(SDLK_X, false, false, true); }, "Cells where players can't appear at the start or after dying",
                &ART_ZONE, "X", mode == LevelModeNoPlayerSpawn);
            pageButton(l, "No items", [] { runKey(SDLK_Z, false, false, true); }, "Cells where items can't appear", &ART_ZONE, "Z", mode == LevelModeNoItemSpawn);
            l.y += 4;
            l.y += drawWrapped(l.x, l.y, l.w, padUsed() ? "Mark cells on the map with A, clear them with B." :
                                                          "Click or drag on the map to mark cells. Right-click to clear them.") + 6;
            if (mode == LevelModeNoPlayerSpawn) {
                //(whose start zone: everyone's, or a team's; then the whole map at once)
                section(l, "Whose zone");
                grid(l, 5, [&](int k, const SDL_Rect& r) {
                    cell(r, sh::zoneTeam() == k,
                        [k](int x, int y) { theme::font().drawCentered(x + 16, y + 8, k == 0 ? "All" : std::to_string(k).c_str()); },
                        [k] { runKey(k == 0 ? SDLK_X : static_cast<SDL_Keycode>(SDLK_1 + k - 1), false, false, true); },
                        k == 0 ? "Everyone's zone" : "Team " + std::to_string(k) + "'s own zone");
                });
                pageButton(l, "Mark every cell", [] { sh::setMode(LevelModeNoPlayerSpawn); runKey(SDLK_A, false, false, true); }, "Mark the whole map for this zone", &ART_ZONE, "A");
                pageButton(l, "Clear every cell", [] { sh::setMode(LevelModeNoPlayerSpawn); runKey(SDLK_N, false, false, true); }, "Clear the whole map for this zone", &ART_ZONE, "N");
                pageButton(l, "Invert", [] { sh::setMode(LevelModeNoPlayerSpawn); runKey(SDLK_I, false, false, true); }, "Swap marked and unmarked cells", &ART_ZONE, "I");
            }
            break;
        case LevelPageWarps:
            pageButton(l, "Warps", [] { runKey(SDLK_W); }, "Pick a warp's color and direction, then click its cells", &ART_PIPE, "W", mode == LevelModeWarps);
            break;
        case LevelPagePlatforms:
            pageButton(l, "Platforms", [] { runKey(SDLK_P); }, "Draw a platform's tiles, then set its path and speed", &ART_PLATFORM, "P");
            break;
        case LevelPageHazards:
            pageButton(l, "Hazards", [] { runKey(SDLK_H); }, "Add, move and set up the hazards", &ART_FIRE, "H");
            break;
        case LevelPageModes:
            pageButton(l, "Race goals, flag bases", [] { runKey(SDLK_J); }, "Place the race goals and flag bases", &ART_FLAG, "J");
            pageButton(l, "? block contents", [] { armBlockContents(); }, "Choose a ? block on the map to set what's inside it",
                nullptr, "K");
            break;
        case LevelPageLook:
            pageButton(l, "Backgrounds", [] { runKey(SDLK_B); }, "Choose the map's background from all of them", &ART_LOOK, "B");
            pageButton(l, "Next background", [] { runKey(SDLK_G, false, false, true); }, "Switch to the next background (and its music)", &ART_LOOK, "G");
            pageButton(l, "Eyecandy", [] { runKey(SDLK_E); }, "Clouds, ghosts, leaves, snow, bubbles...", &ART_LOOK, "E");
            pageButton(l, "Music", [] { runKey(SDLK_R, false, false, true); }, "Change which kind of music plays", &ART_LOOK, "R");
            break;
        default: {    //File
            bool file = false;
            for (const Action& a : LEVEL_ACTIONS) {
                if (a.group[0])
                    file = std::string(a.group) == "File" || std::string(a.group) == "Other";
                if (!file)
                    continue;
                const std::string key = keyName(a);
                pageButton(l, a.label, [&a] {
                    //(the actions that throw the map's changes away: chosen twice)
                    const std::string label = a.label;
                    if (label == "Clear all" && !confirmed("clear", "This clears the whole map"))
                        return;
                    if (label == "New map" && !confirmed("new", "This starts a new, empty map"))
                        return;
                    //(N is "no zone here" in the zones mode: from the tiles' mode, it's a new map)
                    if (label == "New map")
                        sh::setMode(LevelModeTiles);
                    if ((label == "Previous map" || label == "Next map") && !s.undos.empty() &&
                        !confirmed(label, "Changes you haven't saved will be lost"))
                        return;
                    runKey(a.key, a.shift, a.ctrl);
                }, a.label, nullptr, nullptr);
                //(its key, drawn over the button's right end: for the keyboard)
                if (!padUsed()) {
                    const int kw = std::max(16, theme::font().getWidth(key) + 8);
                    prompts::drawKey(l.x + l.w - kw - 4, l.y - 27 + 4, key);
                }
            }
            break;
        }
    }
}

void worldPage(Layout& l)
{
    const std::vector<std::string> groups = worldGroups();
    const std::string group = groups[static_cast<size_t>(std::clamp(s.category, 0, static_cast<int>(groups.size()) - 1))];
    bool in = false;
    for (const Action& a : WORLD_ACTIONS) {
        if (a.group[0])
            in = group == a.group;
        if (!in)
            continue;
        const std::string key = keyName(a);
        pageButton(l, a.label, [&a] { runKey(a.key, a.shift, a.ctrl); }, a.label);
        const int kw = std::max(16, theme::font().getWidth(key) + 8);
        prompts::drawKey(l.x + l.w - kw - 4, l.y - 27 + 4, key);
    }
}

// What is selected now, small (the window's title row, the chip)
std::string selectionName()
{
    if (s.editor != Editor::Level)
        return {};
    namespace sh = leveleditor::shell;
    switch (sh::mode()) {
        case LevelModeBlocks:
            for (const Entry& e : BLOCKS)
                if (e.id == sh::block())
                    return e.name;
            for (const Entry& e : BREAKABLE)
                if (e.id == sh::block())
                    return e.name;
            if (sh::block() >= MapBlock_SwitchToggleRed && sh::block() <= MapBlock_SwitchToggleBlue)
                return std::string(COLORS[sh::block() - MapBlock_SwitchToggleRed]) + " switch";
            if (sh::block() >= MapBlock_SwitchBlockRed && sh::block() <= MapBlock_SwitchBlockBlue)
                return std::string(COLORS[sh::block() - MapBlock_SwitchBlockRed]) + " switch block";
            return "Blocks";
        case LevelModeTiles: return "Tiles";
        case LevelModeWarps: return "Warps";
        case LevelModeMove: return "Select and move";
        case LevelModeNoPlayerSpawn: return "No player starts";
        case LevelModeNoItemSpawn: return "No items";
        case LevelModeTileTypes: return sh::tileType() >= 1 && sh::tileType() <= 18 ? TILE_TYPES[sh::tileType() - 1] : "Tile types";
        case LevelModeMapItems: return sh::item() >= 0 && sh::item() < 6 ? ITEMS[sh::item()].name : "Items";
        case LevelModeAnimatedTiles: return "Animated tiles";
        default: return {};
    }
}

void drawSelection(int x, int y)
{
    namespace sh = leveleditor::shell;
    switch (sh::mode()) {
        case 0: drawBlock(x, y, sh::block(), sh::block() >= 11 && sh::block() <= 14 ? sh::switchBlockOn() : (sh::block() >= 7 && sh::block() <= 10 ? sh::switchOn(sh::block() - 7) : true)); break;
        case 1:
        case 8:
            if (!sh::drawTiles(x, y, 32))
                drawArt(x + 8, y + 8, ART_GROUND);
            break;
        case 2: drawArt(x + 8, y + 8, ART_PIPE); break;
        case 3: drawArt(x + 8, y + 8, ART_MOVE); break;
        case 4:
        case 5: drawArt(x + 8, y + 8, ART_ZONE); break;
        case 6:
            if (rm->spr_transparenttiles)
                rm->spr_transparenttiles.draw(x, y, {(sh::tileType() - 1) * 32, 0, 32, 32});
            break;
        case 7:
            if (rm->spr_mapitems[0])
                rm->spr_mapitems[0].draw(x, y, {sh::item() * 32, 0, 32, 32});
            break;
        default: break;
    }
}

// Something picked before (the recently used), 32 pixels
void drawBrush(const leveleditor::shell::Brush& b, int x, int y)
{
    switch (b.mode) {
        case 0: drawBlock(x, y, b.id, b.on); break;
        case 1: leveleditor::shell::drawBrushTiles(b, x, y, 32); break;
        case 6:
            if (rm->spr_transparenttiles)
                rm->spr_transparenttiles.draw(x, y, {(b.id - 1) * 32, 0, 32, 32});
            break;
        case 7:
            if (rm->spr_mapitems[0])
                rm->spr_mapitems[0].draw(x, y, {b.id * 32, 0, 32, 32});
            break;
        default: break;
    }
}

std::string brushName(const leveleditor::shell::Brush& b)
{
    switch (b.mode) {
        case 0:
            for (const Entry& e : BLOCKS)
                if (e.id == b.id)
                    return e.name;
            for (const Entry& e : BREAKABLE)
                if (e.id == b.id)
                    return e.name;
            if (b.id >= 7 && b.id <= 10)
                return std::string(COLORS[b.id - 7]) + " switch, " + (b.on ? "ON" : "OFF");
            if (b.id >= 11 && b.id <= 14)
                return std::string(COLORS[b.id - 11]) + " switch block, " + (b.on ? "solid" : "an outline");
            return "A block";
        case 1: return b.cols * b.rows > 1 ? std::to_string(b.cols) + " x " + std::to_string(b.rows) + " tiles" : "A tile";
        case 6: return b.id >= 1 && b.id <= 18 ? TILE_TYPES[b.id - 1] : "A tile type";
        case 7: return b.id >= 0 && b.id < 6 ? ITEMS[b.id].name : "A map item";
        default: return {};
    }
}

// A key's short name (for a key cap)
std::string keyCap(SDL_Keycode key, bool shift)
{
    std::string name = key == SDLK_ESCAPE ? "Esc" : key == SDLK_PAGEUP ? "PgUp" : key == SDLK_PAGEDOWN ? "PgDn" : key == SDLK_DELETE ? "Del"
                     : key == SDLK_GRAVE ? "~" : SDL_GetKeyName(key);
    return shift ? "Shift+" + name : name;
}

// The level editor's other screens: what the buttons do there, and its commands
void screenPage(Layout& l)
{
    const leveleditor::shell::Screen& sc = s.screen;
    l.y += drawWrapped(l.x, l.y, l.w, sc.title) + 6;
    for (const leveleditor::shell::Command& c : sc.commands) {
        const std::string cap = keyCap(c.key, c.shift);
        const SDL_Keycode key = c.key;
        const bool shift = c.shift;
        pageButton(l, c.label, [key, shift] { runKey(key, shift); }, c.label + " (" + cap + ")");
        const int kw = std::max(16, theme::font().getWidth(cap) + 8);
        prompts::drawKey(l.x + l.w - kw - 4, l.y - 27 + 4, cap);
    }
    if (!sc.holds.empty())
        l.y += drawWrapped(l.x, l.y + 4, l.w, sc.holds) + 8;
}

void drawWindow()
{
    g_widgets.clear();
    const SDL_Rect win = windowRect();
    theme::panel(win.x - 6, win.y - 6, win.w + 12, win.h + 12);
    const bool level = s.editor == Editor::Level;
    namespace sh = leveleditor::shell;

    //Title: the editor, the map, and the window's own buttons
    theme::strip(win.x + 4, win.y + 4, win.w - 8, 30);
    theme::icon(win.x + 12, win.y + 11, level ? theme::Icon::QuestionBlock : theme::Icon::Star);
    theme::font().draw(win.x + 32, win.y + 12, level ? "Level Editor" : "World Editor");
    if (level) {
        std::string name = sh::mapName();
        const int room = win.w - 180 - theme::font().getWidth("Level Editor");
        while (!name.empty() && theme::font().getWidth(name) > room)
            name.pop_back();
        theme::font().drawRightJustified(win.x + win.w - 90, win.y + 12, name);
        //Play this map: the editor closes and the game plays it, then opens it here again (F5)
        const SDL_Rect play {win.x + win.w - 84, win.y + 8, 24, 22};
        theme::block(play.x, play.y, play.w, play.h, hovered(play) ? theme::Tone::Gold : theme::Tone::Green);
        drawArt(play.x + 5, play.y + 3, ART_PLAY);
        addWidget(play, [] { runKey(SDLK_F5); }, "Play this map: run around on it, then come back here (F5)", ZONE_TITLE);
    }
    {
        const SDL_Rect swap {win.x + win.w - 56, win.y + 8, 24, 22};
        theme::block(swap.x, swap.y, swap.w, swap.h, hovered(swap) ? theme::Tone::Green : theme::Tone::Gray);
        drawArt(swap.x + 4, swap.y + 3, ART_SWAP);
        addWidget(swap, [] { s.dockLeft = !s.dockLeft; s.overlayDirty = true; s.focusValid = false; }, "Move the window to the other side", ZONE_TITLE);
        const SDL_Rect close {win.x + win.w - 30, win.y + 8, 22, 22};
        theme::block(close.x, close.y, close.w, close.h, hovered(close) ? theme::Tone::Red : theme::Tone::Gray);
        drawArt(close.x + 3, close.y + 3, ART_CLOSE);
        addWidget(close, [] { closeWindow(); }, "Close (Tab)", ZONE_TITLE);
    }

    //(on one of the level editor's other screens: just its commands)
    const bool screenMode = level && !sh::inMapView() && !s.screen.title.empty();

    //Tools: paint, erase, move, pick; the layer; what is shown
    int ty = win.y + 40;
    if (level && !screenMode) {
        static const Art* toolArt[] = {&ART_BRUSH, &ART_ERASER, &ART_MOVE, &ART_PICK};
        static const char* toolTip[] = {"Paint: click or drag to place. Right-click removes",
            "Erase: click or drag to remove", "Move: drag over cells, then drag them to a new spot (M)",
            "Pick: click the map to copy the block or tile there"};
        int x = win.x + 8;
        for (int t = 0; t < TOOL_COUNT; t++) {
            const SDL_Rect r {x, ty, 26, 26};
            theme::block(r.x, r.y, r.w, r.h, hovered(r) ? theme::Tone::Green : currentTool() == t ? theme::Tone::Gold : theme::Tone::Gray);
            drawArt(r.x + 5, r.y + 5, *toolArt[t]);
            addWidget(r, [t] { setTool(t); }, toolTip[t], ZONE_TOOLS, currentTool() == t, true);
            x += 28;
        }
        x += 4;
        //The layers: L1 to L4
        for (int layer = 0; layer < 4; layer++) {
            const SDL_Rect r {x, ty, 25, 26};
            theme::block(r.x, r.y, r.w, r.h, hovered(r) ? theme::Tone::Green : sh::layer() == layer ? theme::Tone::Gold : theme::Tone::Gray);
            theme::font().drawCentered(r.x + 13, r.y + (r.h - theme::font().getHeight()) / 2, "L" + std::to_string(layer + 1));
            addWidget(r, [layer] { sh::setLayer(layer); }, "Layer " + std::to_string(layer + 1) + " of 4: where tiles are painted (Y goes through them)",
                ZONE_TOOLS, sh::layer() == layer);
            x += 26;
        }
        x += 4;
        const SDL_Rect only {x, ty, 26, 26};
        theme::block(only.x, only.y, only.w, only.h, hovered(only) ? theme::Tone::Green : sh::othersHidden() ? theme::Tone::Gold : theme::Tone::Gray);
        drawArt(only.x + 5, only.y + 5, ART_EYE);
        addWidget(only, [] { sh::setOthersHidden(!sh::othersHidden()); }, "Show only the active layer (U)", ZONE_TOOLS);
        x += 28;
        const SDL_Rect blocks {x, ty, 26, 26};
        theme::block(blocks.x, blocks.y, blocks.w, blocks.h, hovered(blocks) ? theme::Tone::Green : sh::blocksShown() ? theme::Tone::Gray : theme::Tone::Gold);
        theme::icon(blocks.x + 5, blocks.y + 5, theme::Icon::QuestionBlock);
        if (!sh::blocksShown())
            fill(blocks.x + 4, blocks.y + 12, 18, 2, {216, 40, 32, 255});
        addWidget(blocks, [] { sh::setBlocksShown(!sh::blocksShown()); }, "Hide blocks to see the tiles under them (V)", ZONE_TOOLS);
        ty += 32;
        //The last things picked (LB / RB on the map)
        if (!s.recents.empty()) {
            const bool controller = prompts::lastDevice() == prompts::Device::Controller;
            int rx = win.x + 8;
            if (controller)
                rx += prompts::drawPad(rx, ty + 7, prompts::Pad::LB) + 4;
            const sh::Brush now = sh::brush();
            for (const sh::Brush& b : s.recents) {
                const SDL_Rect r {rx, ty, 28, 28};
                const bool sel = b == now;
                theme::block(r.x, r.y, r.w, r.h, hovered(r) ? theme::Tone::Green : sel ? theme::Tone::Gold : theme::Tone::Dark);
                drawScaled(r.x + 2, r.y + 2, 24, [&b](int x, int y) { drawBrush(b, x, y); });
                addWidget(r, [b] { s.stepped = b; sh::setBrush(b); if (currentTool() != TOOL_ERASE) setTool(TOOL_PAINT); },
                    "Used recently: " + brushName(b), ZONE_TOOLS, sel, true);
                rx += 30;
            }
            if (controller)
                prompts::drawPad(rx + 2, ty + 7, prompts::Pad::RB);
            ty += 34;
        }
    }

    //The pages: a rail of icons, the page beside it
    const int bodyTop = ty;
    const int footH = 66;
    const int bodyBottom = win.y + win.h - footH;
    const int count = pageCount();
    const int itemH = std::min(36, (bodyBottom - bodyTop) / count);
    const std::vector<std::string> groups = level ? std::vector<std::string>() : worldGroups();
    for (int k = 0; k < count && !screenMode; k++) {
        const SDL_Rect r {win.x + 8, bodyTop + k * itemH, RAIL_W - 6, itemH - 2};
        const bool sel = s.category == k;
        theme::block(r.x, r.y, r.w, r.h, sel ? theme::Tone::Gold : hovered(r) ? theme::Tone::Green : theme::Tone::Dark);
        const std::string label = level ? LEVEL_PAGES[k].name : groups[static_cast<size_t>(k)];
        //Its icon, big (its name: the page's title, and in the footer)
        const int size = std::min(24, r.h - 4);
        drawPageIcon(r.x + (r.w - size) / 2, r.y + (r.h - size) / 2, k, size);
        addWidget(r, [k] { s.category = k; s.scroll = 0; s.hover = -1; s.focusValid = false; s.overlayDirty = true; },
            level ? label + ": " + LEVEL_PAGES[k].about : label, ZONE_RAIL, sel);
    }

    Layout l;
    l.win = win;
    l.x = screenMode ? win.x + 14 : win.x + RAIL_W + 10;
    l.w = win.x + win.w - 16 - l.x;
    l.y = bodyTop + 2;
    const std::string title = screenMode ? std::string("This screen")
                            : level      ? LEVEL_PAGES[std::clamp(s.category, 0, count - 1)].name
                                         : groups[static_cast<size_t>(std::clamp(s.category, 0, count - 1))];
    theme::bigFont().draw(l.x, l.y - 2, title);
    l.y += theme::bigFont().getHeight() + 2;
    //The page below the title scrolls (the wheel, or the right stick over the window)
    const int viewTop = l.y;
    const int viewH = bodyBottom - 4 - viewTop;
    g_clip = SDL_Rect {l.x - 2, viewTop, l.w + 4, viewH};
    g_pageView = g_clip;
    SDL_SetSurfaceClipRect(screen, &g_clip);
    l.y -= s.scroll;
    const int contentTop = l.y;
    if (screenMode) {
        screenPage(l);
    } else {
        if (level)
            l.y += drawWrapped(l.x, l.y, l.w, LEVEL_PAGES[s.category].about) + 8;
        if (level)
            levelPage(l);
        else
            worldPage(l);
    }
    SDL_SetSurfaceClipRect(screen, nullptr);
    g_clip = SDL_Rect {0, 0, SCREEN_W, SCREEN_H};
    s.scrollMax = std::max(0, l.y - contentTop - viewH);
    if (s.scroll > s.scrollMax)
        s.scroll = s.scrollMax;
    if (s.scrollMax > 0) {
        //A scroll bar at the page's right edge
        const int barX = l.x + l.w + 3;
        fill(barX, viewTop, 3, viewH, {0, 0, 0, 255});
        const int thumbH = std::max(16, viewH * viewH / (viewH + s.scrollMax));
        const int thumbY = viewTop + (viewH - thumbH) * s.scroll / s.scrollMax;
        fill(barX, thumbY, 3, thumbH, {255, 255, 255, 255});
    }

    //Footer: what is under the pointer, and how to close
    const int fy = win.y + win.h - footH + 4;
    theme::inset(win.x + 8, fy, win.w - 16, footH - 12);
    std::string tip = level ? "Selected: " + selectionName() : std::string(s.nav ? "Choose a command" : "Click a command");
    if (s.hover >= 0) {
        for (const Widget& w : g_widgets) {
            if (sameRect(w.r, s.hoverRect))
                tip = w.tip;
        }
    }
    drawWrapped(win.x + 14, fy + 4, win.w - 28, tip, 2);
    const bool controller = prompts::lastDevice() == prompts::Device::Controller;
    std::vector<prompts::Prompt> row;
    if (controller && s.nav)
        row = {{{prompts::Pad::DPad}, {}, ""}, {{prompts::Pad::A}, {}, "choose"}, {{prompts::Pad::LB, prompts::Pad::RB}, {}, "pages"},
            {{prompts::Pad::B}, {}, "close"}};
    else if (controller)
        row = {{{prompts::Pad::A}, {}, "pick"}, {{prompts::Pad::LB, prompts::Pad::RB}, {}, "pages"}, {{prompts::Pad::Start}, {}, "close"}};
    else
        row = {{{}, {"Tab"}, "close"}, {{}, {"F1"}, "help"}};
    const int pw = prompts::promptsWidth(row, 14);
    prompts::drawPrompts(win.x + win.w - 14 - pw / 2, fy + footH - 33, row);
    if (s.nav) {
        settleFocus();
        //The highlight: a white frame (inside the page's view, for the page's widgets)
        const int k = focusIndex();
        if (k >= 0) {
            const Widget& w = g_widgets[static_cast<size_t>(k)];
            if (w.zone == ZONE_PAGE)
                SDL_SetSurfaceClipRect(screen, &g_pageView);
            const SDL_Rect r = w.r;
            const SDL_Color black {0, 0, 0, 255};
            const SDL_Color white {255, 255, 255, 255};
            fill(r.x - 4, r.y - 4, r.w + 8, 4, black);
            fill(r.x - 4, r.y + r.h, r.w + 8, 4, black);
            fill(r.x - 4, r.y, 4, r.h, black);
            fill(r.x + r.w, r.y, 4, r.h, black);
            fill(r.x - 3, r.y - 3, r.w + 6, 2, white);
            fill(r.x - 3, r.y + r.h + 1, r.w + 6, 2, white);
            fill(r.x - 3, r.y - 1, 2, r.h + 2, white);
            fill(r.x + r.w + 1, r.y - 1, 2, r.h + 2, white);
            SDL_SetSurfaceClipRect(screen, nullptr);
        }
    }
}

} // namespace editors::input::detail
