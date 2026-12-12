#include "GSGameplay.h"

#include "CmdArgs.h"
#include "Determinism.h"
#include "ResourceManager.h"
#include "SimulationState.h"
#include "MapList.h"
#include "rollback/NetGame.h"
#include "ui/MI_MenuPanel.h"

#include "GSGameplayInternal.h"
#include "GameplayEditInternal.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

// THE MAP MAKER (game_mode_mapmaker): the match is a workshop. Everyone plays the map while the
// players with the right to build change it, live: a builder's character leaves play (it waits, as
// after a death) and a cursor of its own paints tiles, blocks and items into g_map, the match's own
// map. L+Up (Tab) starts building, the cursor where the character was, and ends it: the character spawns
// where the cursor is. The host's player always builds, and gives and takes the others' right (the pause
// screen; online, the online panel).
//
// Building is part of the simulation, so that it plays the same on every machine of an online match
// and in replays, and rolls back: a builder's buttons go in its slot's input byte (its character is
// out of play, the byte is free), and the tick applies them (matchedit::simulate, before the players'
// input). The builders' state is the Map Maker mode's, the level data the editing changes is in the
// rollback snapshots then (CMap::forEachLevelRegion). Nothing is drawn in the simulation: the layer
// pictures follow the map each frame drawn (syncVisuals), a rollback's undoing too.
//
// The input byte while building: Left, Right, Up (Jump's bit), Down, B erase (Turbo's), A paint
// (Powerup's), X palette (bit 6), Y layer (bit 7). Done (L+Up, Tab: playing, at the cursor): 0xC0 alone.
// Undo (RB, Backspace or Ctrl+Z): 0x0F alone. While playing, bit 6 (L+Up, Tab) starts building, the
// cursor where the character is. While playing, bit 6 (never a
// person's) starts building. The host's rights commands: 0xF8 | on << 2 | slot.

using namespace mapmaker;

namespace mapmaker {

// A cell of the Blocks page: its block, and (on/off, switch) whether it starts on
short blockOfCell(int col, int row, bool& on)
{
    on = row != 2;
    if (row == 0)
        return static_cast<short>(col < 7 ? col : col + 8);
    if (row == 3)
        return static_cast<short>(20 + col);
    return static_cast<short>(7 + col);
}

void cellOfBlock(short type, bool on, short& col, short& row)
{
    if (type >= 7 && type <= 14) {
        col = static_cast<short>(type - 7);
        row = on ? 1 : 2;
    } else if (type >= 20) {
        col = static_cast<short>(type - 20);
        row = 3;
    } else {
        col = static_cast<short>(type < 7 ? type : type - 8);
        row = 0;
    }
}

// Where a block's picture is (the blocks' sheet: on/off and switch blocks on above, off under)
SDL_Rect blockPicture(short type, bool on)
{
    if (type >= 7 && type <= 10)
        return {224 + (type - 7) * TILESIZE, on ? 0 : TILESIZE, TILESIZE, TILESIZE};
    if (type >= 11 && type <= 14)
        return {352 + (type - 11) * TILESIZE, on ? 0 : TILESIZE, TILESIZE, TILESIZE};
    if (type >= 20)
        return {(type - 20) * TILESIZE, 2 * TILESIZE, TILESIZE, TILESIZE};
    if (type >= 15)
        return {(type - 15) * TILESIZE, TILESIZE, TILESIZE, TILESIZE};
    return {type * TILESIZE, 0, TILESIZE, TILESIZE};
}

// The blocks that can be hidden (the level editor's: ?, flip, bounce, note, view)
bool hideable(short type)
{
    return type == 1 || type == 3 || type == 4 || type == 5 || type == 15 || type == 17 || type == 18;
}

// ---- This machine's (not simulation state)
CPlayerInput s_menuKeys;           // the builders' keys, read as the menus' (the match reads the game's)
bool s_switchPressed[SLOTS] {};    // Tab (or the script): building starts or ends, by input device
bool s_lbHeld[SLOTS] {};           // a pad's LB held (L+Up: the switch), by input device
bool s_chordHeld[SLOTS] {};        // L+Up held last time (the switch on the press only)
bool s_undoPressed[SLOTS] {};      // the undo button (RB, Backspace, Ctrl+Z), by input device
bool s_undoHeld[SLOTS] {};         // ... held down (it undoes again and again after a moment)
int s_undoHeldTicks[SLOTS] {};
bool s_redoPressed[SLOTS] {};      // redo (LB+RB, Ctrl+Y, Ctrl+Shift+Z, the mouse's forward button), as undo's
bool s_redoHeld[SLOTS] {};
int s_redoHeldTicks[SLOTS] {};
bool s_toolPressed[SLOTS] {};      // T: the next tool (pencil, rectangle, fill)
int s_recentJump[SLOTS] {};        // 1..8: that many recent brushes on (the strip's numbers), a next a tick
bool s_recentJumpGap[SLOTS] {};
int s_tabStep[SLOTS] {};           // the triggers (Page Up/Down): the palette's tab before (-1) or after (1)
int s_recentStep[SLOTS] {};        // LB+Left/Right, Q/E, the mouse's wheel: the recent brush before (-1) or after (1)
bool s_pickPressed[SLOTS] {};      // LB+Down, R, Ctrl+click: the brush of what's under the cursor
bool s_grabPressed[SLOTS] {};      // LB+B, G, Ctrl+right click: what's under the cursor picked up (to move it)
bool s_lbChord[SLOTS][5] {};       // (LB with Left, Right, Down, B held last tick: each a press once)
bool s_clearPending = false;       // the pause menu's Clear map: the host's command, sent next tick
bool s_triggerHeld[SLOTS][2] {};   // (a trigger pressed in: one step until it's let go)
bool s_layerHeld[SLOTS] {};        // the layer button (Y, Shift) held on the map: Up/Down step the layer, not the cursor
bool s_layerStepped[SLOTS] {};     // ... and stepped it since it went down (let go: no "next" then)
bool s_layerDir[SLOTS][2] {};
bool s_xClosed[SLOTS] {};          // X shut the parts window: held on, it doesn't open it again
int s_windowStepGap[SLOTS] {};     // (a page step to the window's every other tick: each a press)      // (Up, Down held last tick with it: a step a press)
bool s_pausePressed[SLOTS] {};     // building: the pause (a pad's Start), by input device
bool s_escPressed[SLOTS] {};       // the keyboard's Escape: the pause (the palette open: back), by input device
bool s_escHeld = false;            // the keyboard's Escape, Delete held (Delete erases; Escape: the palette's back)
bool s_deleteHeld = false;
bool s_wantRights[SLOTS] {};       // the host's toggles on its panel, sent as commands until the match has them
bool s_wantPending[SLOTS] {};      // (only those: else the panel shows the match's rights)
int s_rightsSlot = 1;              // the panel: the player whose right the host gives or takes
int s_pauseRow = 0;                // the online panel: 0 the players' rights, 1 Save, 2 Clear map
int s_menuRow = 0;                 // the pause screen's menu: 0 Resume, 1 the rights, 2 Save, 3 Quit
bool s_menuWasOpen = false;        // (opened again: on Resume)
std::string s_savedNote;           // "Saved as ...", shown on the pause screen a while
Uint64 s_savedAt = 0;
bool s_savedThisPause = false;     // saved since the pause screen opened (nothing's changed since)
bool s_clearArmed = false;         // Clear map pressed once: pressed again, it clears
bool s_helpOpen = false;           // the controls sheet (F1, the pause menu's Controls): every control on a page
bool s_helpToggle = false;         // F1 pressed
std::string s_toast;               // a short message over the toolbar ("Undo", "Copied Brick"...), a moment
Uint64 s_toastAt = 0;
bool s_carrying[SLOTS] {};         // a builder's picked-up part, not put down yet (its cursor: a dashed frame)
int s_scriptByte[SLOTS] {-1, -1, -1, -1};    // --at-role matchedit: the bytes it plays
TilesetTile s_shown[MAPWIDTH][MAPHEIGHT][MAPLAYERS];    // the map the layer pictures show
bool s_shownValid = false;
short s_shownBackground = -1, s_shownMusic = -1;          // the background and music shown and playing
std::string s_mapBackground;                             // the map's own (the choice -1)
short s_mapMusic = 0;

CGM_MapMaker* mode()
{
    if (game_values.gamemode && game_values.gamemode->gamemode == game_mode_mapmaker)
        return static_cast<CGM_MapMaker*>(game_values.gamemode);
    return nullptr;
}

bool building(int slot)
{
    CPlayer* player = GetPlayerFromGlobalID(slot);
    return player && player->isEditing();
}

// A player at the controls of this machine (not a CPU, not another machine's)
bool localHuman(int slot)
{
    if (slot < 0 || slot >= SLOTS || game_values.playercontrol[slot] != ControlHuman || !GetPlayerFromGlobalID(slot))
        return false;
    rollback::NetGame& net = rollback::NetGame::instance();
    return !net.inMatch() || net.isLocalSlot(slot);
}

// The input device of a local player: its slot here; online, the local players use the first devices
int deviceOf(int slot)
{
    rollback::NetGame& net = rollback::NetGame::instance();
    if (!net.inMatch())
        return slot;
    int device = 0;
    for (int s = 0; s < slot; s++)
        if (net.isLocalSlot(s) && game_values.playercontrol[s] == ControlHuman)
            device++;
    return device;
}

size_t tilesetCount()
{
    return g_tilesetmanager ? g_tilesetmanager->count() : 0;
}

int settingCount(const Setting* row, int max)
{
    int n = 0;
    while (n < max && row[n].name)
        n++;
    return n;
}

std::string settingText(const Setting& s, short v)
{
    static const char* const WAY8[8] = {"right", "down right", "down", "down left", "left", "up left", "up", "up right"};
    switch (s.format) {
    case Spin: return v ? "counterclockwise" : "clockwise";
    case MadeOf: return v ? "map tiles" : "brush tile";
    case LeftRight: return v ? "left" : "right";
    case FlameFacing: return v == 0 ? "right" : v == 1 ? "left" : v == 2 ? "up" : "down";
    case PlantFacing: return v == 0 ? "up" : v == 1 ? "down" : v == 2 ? "left" : "right";
    case Seconds: return std::to_string(v / 2) + (v % 2 ? ".5" : "") + " s";
    case Way8: return WAY8[v & 7];
    case Tiles: return std::to_string(v) + (v == 1 ? " tile" : " tiles");
    case HalfTiles: return std::to_string(v / 2) + (v % 2 ? ".5" : "") + " tiles";
    default: return std::to_string(v);
    }
}

// A setting changed by a step (-1, 1): a number held at its ends, a choice round and round
short stepSetting(const Setting& s, short v, int step)
{
    const bool choice = s.format == Spin || s.format == LeftRight || s.format == FlameFacing || s.format == PlantFacing || s.format == Way8
        || s.format == MadeOf;
    const int n = s.max - s.min + 1;
    if (choice)
        return static_cast<short>(s.min + ((v - s.min + step) % n + n) % n);
    return static_cast<short>(std::clamp<int>(v + step, s.min, s.max));
}

int pageCount()
{
    return static_cast<int>(tilesetCount()) + EXTRA_PAGES;
}

bool mouseCommand(uint8_t byte)
{
    return (byte & 3) == 3 && (byte >> 2) >= MOUSE_STEP && (byte >> 2) <= CMD_TOOL;
}

uint8_t commandByte(int command)
{
    return static_cast<uint8_t>((command << 2) | 3);
}

uint8_t mouseStepByte(int dx, int dy, bool paint, bool erase)
{
    const int q = (dx + 1) + (dy + 1) * 3 + (paint ? 9 : 0) + (erase ? 18 : 0);
    return static_cast<uint8_t>(((MOUSE_STEP + q) << 2) | 3);
}

bool jumpByte(uint8_t byte)
{
    return (byte & 0x0C) == 0x0C && (byte & 3) != 3 && byte < 0xF0 && (byte & 3) + 3 * (byte >> 4) < JUMP_COUNT;
}

int jumpOf(uint8_t byte)
{
    return (byte & 3) + 3 * (byte >> 4);
}

uint8_t jumpTo(int jump)
{
    return static_cast<uint8_t>(((jump / 3) << 4) | 0x0C | (jump % 3));
}

uint8_t mouseTabByte(int tab)
{
    return static_cast<uint8_t>(((MOUSE_TAB + tab) << 2) | 3);
}

// A byte's buttons as the keys' would be: a mouse command's A and B (a tab's: none); another's as it is
uint8_t mouseButtons(uint8_t byte)
{
    if (jumpByte(byte))
        return 0;
    if (!mouseCommand(byte))
        return byte;
    if ((byte >> 2) >= MOUSE_TAB)
        return 0;
    const int q = (byte >> 2) - MOUSE_STEP;
    return static_cast<uint8_t>(((q / 9) & 1 ? B_PAINT : 0) | ((q / 18) & 1 ? B_ERASE : 0));
}

int tabOfPage(int page)
{
    const int tilesets = static_cast<int>(tilesetCount());
    return page < tilesets ? 0 : 1 + page - tilesets;
}

short pageOf(ExtraPage page)
{
    return static_cast<short>(tilesetCount() + page);
}

bool onPage(const MapMakerBuilder& b, ExtraPage page)
{
    return b.page == pageOf(page);
}

bool onWarpsPage(const MapMakerBuilder& b)
{
    return onPage(b, PageWarps);
}

bool onTypesPage(const MapMakerBuilder& b)
{
    return onPage(b, PageTypes);
}

bool onSpawnsPage(const MapMakerBuilder& b)
{
    return onPage(b, PageSpawns);
}

bool onAnimatedPage(const MapMakerBuilder& b)
{
    return onPage(b, PageAnimated);
}

bool onWeatherPage(const MapMakerBuilder& b)
{
    return onPage(b, PageWeather);
}

bool onModeObjectsPage(const MapMakerBuilder& b)
{
    return onPage(b, PageModeObjects);
}

bool onToolsPage(const MapMakerBuilder& b)
{
    return onPage(b, PageTools);
}

bool onHazardsPage(const MapMakerBuilder& b)
{
    return onPage(b, PageHazards);
}

bool onPlatformsPage(const MapMakerBuilder& b)
{
    return onPage(b, PagePlatforms);
}

bool onContentsPage(const MapMakerBuilder& b)
{
    return onPage(b, PageContents);
}

const BackgroundList& backgrounds()
{
    static BackgroundList list;
    return list;
}

bool onBackgroundsPage(const MapMakerBuilder& b)
{
    return onPage(b, PageBackgrounds);
}

bool onMusicPage(const MapMakerBuilder& b)
{
    return onPage(b, PageMusic);
}

bool onBlocksPage(const MapMakerBuilder& b)
{
    return onPage(b, PageBlocks);
}

bool onItemsPage(const MapMakerBuilder& b)
{
    return onPage(b, PageItems);
}

void pageSize(const MapMakerBuilder& b, int& w, int& h)
{
    if (onWarpsPage(b)) {
        w = WARP_CONNECTIONS;
        h = 4;
        return;
    }
    if (onPage(b, PageBlocks)) {
        h = BLOCK_ROWS;
        w = BLOCK_ROW_CELLS[std::clamp<int>(b.py, 0, BLOCK_ROWS - 1)];
        return;
    }
    if (onModeObjectsPage(b)) {
        h = 2;
        w = b.py == 0 ? 8 : 4;
        return;
    }
    if (onAnimatedPage(b) || onWeatherPage(b)) {
        w = onAnimatedPage(b) ? ANIMATIONS_ACROSS : WEATHERS;
        h = onAnimatedPage(b) ? ANIMATIONS_DOWN : 3;
        return;
    }
    if (onToolsPage(b) || onTypesPage(b) || onSpawnsPage(b)) {
        w = onToolsPage(b) ? TOOLS : onTypesPage(b) ? TILE_TYPES : SPAWN_KINDS;
        h = 1;
        return;
    }
    //(the hazards' and platforms': a row of the types, then the settings of the one there, a row each)
    if (onHazardsPage(b)) {
        w = HAZARD_TYPES;
        h = 1 + settingCount(HAZARD_SETTING[b.px % HAZARD_TYPES], HAZARD_SETTINGS);
        return;
    }
    if (onPlatformsPage(b)) {
        w = PLATFORM_KINDS;
        h = 1 + settingCount(PLATFORM_SETTING[b.px % PLATFORM_KINDS], PLATFORM_SETTINGS);
        return;
    }
    if (onContentsPage(b)) {
        //(the item sets above: random by the default weights, then the game's sets; the powerups
        //under them, a mix)
        w = b.py == 0 ? ITEM_SET_CELLS : NUM_POWERUPS;
        h = 2;
        return;
    }
    if (onBlocksPage(b) || onItemsPage(b) || onBackgroundsPage(b) || onMusicPage(b)) {
        w = onBlocksPage(b) ? BLOCK_TYPES
            : onItemsPage(b) ? ITEM_TYPES
            : onBackgroundsPage(b) ? std::max<int>(1, static_cast<int>(backgrounds().count()))
            : static_cast<int>(MusicCategory::COUNT);
        h = 1;
        return;
    }
    const CTileset* tileset = g_tilesetmanager->tilesetInfo(static_cast<size_t>(b.page));
    w = tileset ? std::max<int>(1, tileset->width()) : 1;
    h = tileset ? std::max<int>(1, tileset->height()) : 1;
}

std::string s_savedPath;    // the last save's file

// The built map saved: "<the map's name> made.map" next to the maps (the data folder, or the home
// folder's copy of it), in the map list from then on; saved again, that file again
std::string saveMadeMap()
{
    CGM_MapMaker* m = mode();
    if (!m)
        return {};
    std::vector<MapItem>& items = g_map->items();
    items.assign(m->items, m->items + m->itemCount);
    g_map->hazards().assign(m->hazards, m->hazards + m->hazardCount);
    g_map->iNumRaceGoals = m->goalCount;
    g_map->iNumFlagBases = m->baseCount;
    for (int k = 0; k < 8; k++)
        g_map->raceGoals()[k] = Point {m->goals[k][0], m->goals[k][1]};
    for (int k = 0; k < 4; k++)
        g_map->flagBases()[k] = Point {m->bases[k][0], m->bases[k][1]};
    //(the switches as the map starts, not as play left them)
    const std::array<short, 4> live = g_map->switches();
    for (int k = 0; k < 4; k++)
        g_map->switches()[k] = m->switches[k];
    std::vector<MovingPlatform*> made;
    for (int k = 0; k < m->platformCount; k++)
        if (m->platforms[k].live)
            made.push_back(m->platforms[k].live);
    std::string name = game_values.mapmaker.blank ? std::string("new map") : maplist ? maplist->currentShortmapname() : std::string("map");
    const std::string suffix = " made";
    if (name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
        name.resize(name.size() - suffix.size());
    //(the file's name 42 characters at most, as FATX takes: the map's own cut to fit " made.map")
    constexpr size_t FATX_NAME = 42;
    const size_t room = FATX_NAME - suffix.size() - std::string(".map").size();
    if (name.size() > room)
        name.resize(room);
    while (!name.empty() && name.back() == ' ')
        name.pop_back();
    name += suffix;
    const std::string file = name + ".map";
    const std::string path = writablePath(convertPath("maps/" + file));
    g_map->saveMap(path, made);
    //(its filters as it is now; its thumbnail made again when it's next shown)
    if (maplist)
        maplist->refreshAutoFilters(path);
    std::remove(mapThumbnailPath(path).c_str());
    g_map->switches() = live;
    s_savedPath = path;
    if (maplist && !maplist->hasFile(path))
        maplist->add(file.c_str());
    return name;
}

// The host's toggles the match has now: no longer pending
void syncWantedRights()
{
    if (CGM_MapMaker* m = mode()) {
        for (int slot = 0; slot < SLOTS; slot++)
            if (s_wantPending[slot] && s_wantRights[slot] == m->rights[slot])
                s_wantPending[slot] = false;
    }
}

// A player's right as the host's panel shows it: its toggle on the way, else the match's
bool shownRight(const CGM_MapMaker& m, int slot)
{
    return s_wantPending[slot] ? s_wantRights[slot] : m.rights[slot];
}

} // namespace mapmaker

namespace matchedit {

void prepareMap()
{
    if (!game_values.gamemode || game_values.gamemode->gamemode != game_mode_mapmaker || !game_values.mapmaker.blank || !g_tilesetmanager)
        return;
    //(the floor: the classic tileset's first solid tile)
    TilesetTile floor {static_cast<short>(g_tilesetmanager->classicTilesetIndex()), 0, 0};
    if (const CTileset* tileset = g_tilesetmanager->tilesetInfo(static_cast<size_t>(floor.iID))) {
        bool found = false;
        for (short row = 0; row < tileset->height() && !found; row++) {
            for (short col = 0; col < tileset->width() && !found; col++) {
                if (tileset->tileType(col, row) == TileType::Solid) {
                    floor.iCol = col;
                    floor.iRow = row;
                    found = true;
                }
            }
        }
    }
    g_map->makeBlank(floor);
}

void defaultSettings(MapMakerBuilder& b)
{
    for (int t = 0; t < HAZARD_TYPES; t++)
        for (int k = 0; k < HAZARD_SETTINGS; k++)
            b.hazardSet[t][k] = HAZARD_SETTING[t][k].def;
    for (int t = 0; t < PLATFORM_KINDS; t++)
        for (int k = 0; k < PLATFORM_SETTINGS; k++)
            b.platformSet[t][k] = PLATFORM_SETTING[t][k].def;
    b.adjusting = false;
}

bool allowed()
{
    //(the Map Maker, played here: not a replay's, not the determinism test's; the screenshots' script
    //of it: --at-role matchedit)
    const bool script = (cmd::g_autotest.kind == cmd::AutoTestArgs::Kind::Shots && cmd::g_autotest.shotsRole == "matchedit")
        || cmd::g_autotest.onlinePanel    //(--at-online-panel: the panel's screenshot, its Map Maker rows)
        || (cmd::g_autotest.everything && cmd::g_autotest.kind == cmd::AutoTestArgs::Kind::Editors);    //(the memory test's)
    return mode() && !replay::playing() && !determinism::active() && (!cmd::g_autotest.enabled || script) && g_map && g_tilesetmanager;
}

bool building(int slot)
{
    return ::building(slot);
}

bool active()
{
    for (int slot = 0; slot < SLOTS; slot++) {
        if (building(slot))
            return true;
    }
    return false;
}

bool motionFrozen()
{
    const CGM_MapMaker* m = mode();
    if (!m)
        return false;
    for (int slot = 0; slot < SLOTS; slot++)
        if (building(slot) && m->builders[slot].palette)
            return true;
    return false;
}

bool edited()
{
    const CGM_MapMaker* m = mode();
    return m && m->edited;
}

int hostSlot()
{
    //(the first player of the host's machine; here, the first player at the controls)
    rollback::NetGame& net = rollback::NetGame::instance();
    for (int slot = 0; slot < SLOTS; slot++) {
        if (game_values.playercontrol[slot] == ControlHuman && (!net.inMatch() || net.slotPeer(slot) == 0))
            return slot;
    }
    return 0;
}

void reset()
{
    for (int slot = 0; slot < SLOTS; slot++) {
        s_switchPressed[slot] = false;
        s_lbHeld[slot] = false;
        s_chordHeld[slot] = false;
        s_undoPressed[slot] = false;
        s_scriptByte[slot] = -1;
        s_layerHeld[slot] = false;
    }
    for (int slot = 0; slot < SLOTS; slot++)
        s_wantPending[slot] = false;
    //(the map's front picture opaque again: the layer view's see-through ends with the match)
    for (gfxSprite& front : rm->spr_frontmap) {
        if (front)
            SDL_SetSurfaceAlphaMod(front.getSurface(), 255);
    }
    s_layerViewDirty = true;
    freeLayerViewPictures();
    freeBarPicture();
    s_rightsSlot = 1;
    s_pauseRow = 0;
    s_shownValid = false;
}

void beginFrame()
{
    for (bool& pressed : s_pausePressed)
        pressed = false;
    for (bool& pressed : s_escPressed)
        pressed = false;
    for (int slot = 0; slot < SLOTS; slot++)
        s_menuKeys.inputControls[slot] = game_values.playerInput.inputControls[slot];
    s_menuKeys.ClearPressedKeys(1);
}

void simulate(const InputFrame& input)
{
    CGM_MapMaker* m = mode();
    if (!m)
        return;
    //(the first tick: the players who may build start building, if the rules say so)
    if (!m->started) {
        m->started = true;
        if (game_values.mapmaker.start == 0) {
            for (int slot = 0; slot < SLOTS; slot++)
                if (m->rights[slot] && game_values.playercontrol[slot] == ControlHuman)
                    setBuilding(*m, slot, true);
        }
    }
    for (int slot = 0; slot < SLOTS; slot++) {
        const uint8_t byte = input.players[slot];
        const uint8_t prev = g_sim.previousInput[slot];
        CPlayer* player = GetPlayerFromGlobalID(slot);
        if (!player)
            continue;
        //The host gives or takes a right
        if (slot == m->hostSlot && (byte & RIGHTS_CMD) == RIGHTS_CMD) {
            const int target = byte & 3;
            if (target != m->hostSlot) {
                m->rights[target] = (byte & 4) != 0;
                if (!m->rights[target])
                    setBuilding(*m, target, false);
            }
            continue;
        }
        //The host clears the map (from its pause menu: building or not)
        if (slot == m->hostSlot && byte == commandByte(CMD_CLEAR)) {
            if (prev != byte) {
                clearMap(*m, slot, ++m->builders[slot].stroke);
                toast(slot, "Map cleared: undo brings it all back");
                if (!sim::isResimulating())
                    ifSoundOnPlay(rm->sfx_bobombsound);
            }
            continue;
        }
        if (!m->rights[slot])
            continue;
        if (player->isEditing()) {
            if (byte == B_DONE && prev != B_DONE) {
                setBuilding(*m, slot, false, true);
            } else {
                MapMakerBuilder& b = m->builders[slot];
                const size_t historyBefore = m->history.size(), redoBefore = m->redo.size();
                const int stagedBefore = m->editCount + m->bulkCount;
                const int editsBefore = m->editCount;
                const MapMakerRecent brushBefore = recentOf(b);
                const short toolBefore = b.tool, layerBefore = b.layer;
                const bool paletteBefore = b.palette;
                builderTick(*m, b, byte, prev);
                //(the first-time hints: each gone once it's done)
                if (!sim::isResimulating() && localHuman(slot)) {
                    if (m->editCount + m->bulkCount > stagedBefore && (mouseButtons(byte) & B_PAINT))
                        tipDone(0);
                    if (b.palette && !paletteBefore)
                        tipDone(1);
                    if (m->history.size() < historyBefore && m->redo.size() > redoBefore)
                        tipDone(2);
                }
                //(what it did, said a moment over this machine's toolbar)
                if (!sim::isResimulating() && localHuman(slot)) {
                    const bool changed = m->editCount + m->bulkCount > stagedBefore;
                    const int command = mouseCommand(byte) && byte != prev ? byte >> 2 : -1;
                    const bool newBrush = !sameRecent(brushBefore, recentOf(b));
                    if (m->history.size() < historyBefore && m->redo.size() > redoBefore) {
                        toast(slot, "Undo");
                    } else if (m->redo.size() < redoBefore && m->history.size() > historyBefore) {
                        toast(slot, "Redo");
                    } else if (command == CMD_GRAB && changed) {
                        toast(slot, "Picked up " + brushName(b) + ": paint to put it down");
                        s_carrying[slot] = true;
                    } else if (command == CMD_PICK && newBrush) {
                        toast(slot, "Copied " + brushName(b));
                    } else if (b.tool != toolBefore) {
                        toast(slot, std::string("Tool: ") + TOOL_SHORT[b.tool % TOOLS]);
                    } else if (b.layer != layerBefore) {
                        toast(slot, "Layer " + std::to_string(b.layer + 1));
                    }
                    if (s_carrying[slot] && command != CMD_GRAB && ((changed && (mouseButtons(byte) & B_PAINT)) || newBrush || b.palette))
                        s_carrying[slot] = false;
                }
                //(the cells it changed: a ring each; taken away red (B, a pick up))
                const bool away = (mouseButtons(byte) & B_ERASE) || (mouseCommand(byte) && (byte >> 2) == CMD_GRAB);
                for (int k = m->editCount >= editsBefore ? editsBefore : 0; k < m->editCount; k++)
                    flashCell(m->edits[k].x, m->edits[k].y, away ? 1 : 0);
                noteRecent(b);
                buildSound(*m, slot, byte, m->editCount + m->bulkCount > stagedBefore,
                    m->history.size() < historyBefore || m->redo.size() < redoBefore,
                    !sameRecent(brushBefore, recentOf(b)));
            }
        } else if (!mouseCommand(byte) && !jumpByte(byte) && (byte & B_PALETTE) && !(prev & B_PALETTE) && game_values.playercontrol[slot] == ControlHuman) {
            setBuilding(*m, slot, true);
        }
    }
    commitStaged(*m);    //(the tick's edits into the history)
}

void afterLoadState()
{
    if (CGM_MapMaker* m = mode()) {
        RebuildSwitchBlocks();
        for (int k = 0; k < 3; k++)
            g_map->eyecandy[k] = m->eyecandy[k];
    }
}

void syncVisuals()
{
    if (!mode() || !g_map || !rm)
        return;
    const CGM_MapMaker& m = *mode();
    if (!s_shownValid) {
        //(a new match: its pictures were drawn from its map)
        for (int x = 0; x < MAPWIDTH; x++)
            for (int y = 0; y < MAPHEIGHT; y++)
                for (int l = 0; l < MAPLAYERS; l++)
                    s_shown[x][y][l] = *g_map->tileAt(x, y, l);
        s_shownValid = true;
        s_shownBackground = s_shownMusic = -1;
        s_mapBackground = g_map->szBackgroundFile;
        s_mapMusic = g_map->musicCategoryID;
        return;
    }
    //The background and the music chosen (the map's are the level's data: a save writes them)
    bool newBackground = false;
    if (m.background != s_shownBackground) {
        s_shownBackground = m.background;
        g_map->szBackgroundFile = m.background >= 0 && static_cast<size_t>(m.background) < backgrounds().count()
            ? backgrounds().at(static_cast<size_t>(m.background)).filename().string() : s_mapBackground;
        LoadCurrentMapBackground();
        newBackground = true;
    }
    if (m.music != s_shownMusic) {
        s_shownMusic = m.music;
        g_map->musicCategoryID = m.music >= 0 ? m.music : s_mapMusic;
        //(online, a joiner plays the song the host's game picks: joinerFollowsHostMusic())
        rollback::NetGame& net = rollback::NetGame::instance();
        const bool joiner = net.inMatch() && !net.isHost();
        if (game_values.music && !sim::isResimulating() && !joiner) {
            musiclist->setRandomMusic(static_cast<MusicCategory>(g_map->musicCategoryID), "", "");
            rm->backgroundmusic[0].stop();    //(stopped before it's let go: the mixer plays it)
            rm->backgroundmusic[0] = sfxMusic(musiclist->currentMusic());
            rm->backgroundmusic[0].play(game_values.playnextmusic, false);
        }
    }
    bool changed = false, whole = false;
    for (int x = 0; x < MAPWIDTH && !whole; x++) {
        for (int y = 0; y < MAPHEIGHT && !whole; y++) {
            bool cell = false;
            for (int l = 0; l < MAPLAYERS; l++) {
                const TilesetTile& now = *g_map->tileAt(x, y, l);
                TilesetTile& was = s_shown[x][y][l];
                if (now.iID != was.iID || now.iCol != was.iCol || now.iRow != was.iRow) {
                    //(an animated tile, there before or now: the animated tiles are set up for the whole map)
                    if (now.iID == TILESETANIMATED || was.iID == TILESETANIMATED)
                        whole = true;
                    was = now;
                    cell = true;
                }
            }
            if (!cell || whole)
                continue;
            changed = true;
            g_map->redrawCell(static_cast<short>(x), static_cast<short>(y), rm->spr_background, rm->spr_backmap[0], rm->spr_frontmap[0]);
            if (rm->useSecondMapLayers(g_map->hasAnimatedTiles())) {
                const SDL_Rect r {x * TILESIZE, y * TILESIZE, TILESIZE, TILESIZE};
                gfx_copyrect(rm->spr_backmap[0].getSurface(), rm->spr_backmap[1].getSurface(), r);
                gfx_copyrect(rm->spr_frontmap[0].getSurface(), rm->spr_frontmap[1].getSurface(), r);
            }
        }
    }
    if (whole || changed)
        s_layerViewDirty = true;
    if (whole || newBackground) {
        for (int x = 0; x < MAPWIDTH; x++)
            for (int y = 0; y < MAPHEIGHT; y++)
                for (int l = 0; l < MAPLAYERS; l++)
                    s_shown[x][y][l] = *g_map->tileAt(x, y, l);
        g_map->refreshVisuals();
        BuildMatchMapLayers();
    } else if (changed) {
        g_map->refreshDrawAreas();
        g_map->fitDrawAreas(rm->spr_frontmap[0]);
    }
}

uint32_t levelHash()
{
    const CGM_MapMaker* m = mode();
    if (!m)
        return 0;
    uint32_t hash = g_map->tilesHash(0);
    for (int k = 0; k < m->itemCount; k++)
        hash = (hash * 16777619u) ^ (static_cast<uint32_t>(m->items[k].itype) | (m->items[k].ix << 8) | (m->items[k].iy << 16));
    return hash;
}

bool rights(int slot)
{
    const CGM_MapMaker* m = mode();
    return m && slot >= 0 && slot < SLOTS && m->rights[slot];
}

bool isHostHere()
{
    const CGM_MapMaker* m = mode();
    return m && localHuman(m->hostSlot);
}

void setPanelRow(int row)
{
    if (row != s_pauseRow)
        s_clearArmed = false;    //(Clear map's "press again": gone once another row's chosen)
    s_pauseRow = row;
}

void hostPanelInput(bool left, bool right, bool down, bool select)
{
    CGM_MapMaker* m = mode();
    if (!m || !isHostHere())
        return;
    syncWantedRights();
    if (down)
        setPanelRow((s_pauseRow + 1) % 3);
    if (s_pauseRow < 0)
        return;
    if (s_pauseRow == 0) {
        //(the players but the host's)
        for (int step = 0; step < SLOTS && (left || right); step++) {
            s_rightsSlot = (s_rightsSlot + (right ? 1 : SLOTS - 1)) % SLOTS;
            if (s_rightsSlot != m->hostSlot)
                break;
        }
        if (s_rightsSlot == m->hostSlot)
            s_rightsSlot = (s_rightsSlot + 1) % SLOTS;
        if (select && game_values.playercontrol[s_rightsSlot] == ControlHuman && GetPlayerFromGlobalID(s_rightsSlot)) {
            s_wantRights[s_rightsSlot] = !shownRight(*m, s_rightsSlot);
            s_wantPending[s_rightsSlot] = true;
        }
    } else if (s_pauseRow == 2 && select) {
        //Clear map (online, where the match can't pause): twice, as the pause menu's
        if (!s_clearArmed) {
            s_clearArmed = true;
        } else {
            s_clearArmed = false;
            s_clearPending = true;
            s_savedNote = "Map cleared: undo brings it back";
            s_savedAt = SDL_GetTicks();
        }
        ifSoundOnPlay(rm->sfx_pause);
    } else if (s_pauseRow == 1 && select) {
        s_savedNote = "Saved as " + saveMadeMap();
        s_savedAt = SDL_GetTicks();
        s_savedThisPause = true;
        ifSoundOnPlay(rm->sfx_pause);
    }
}

} // namespace matchedit
