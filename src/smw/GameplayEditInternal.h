#pragma once

// The Map Maker's building (GameplayEdit*.cpp), shared between its files: not part of the game's
// interface (GSGameplay.h's matchedit is). See GameplayEdit.cpp for how the building works.

#include "gamemodes/MapMaker.h"
#include "map.h"
#include "movingplatform.h"
#include "gfx.h"
#include "FileList.h"
#include "input.h"
#include "TilesetManager.h"
#include "GameValues.h"

#include <cstdint>
#include <string>
#include <vector>

class CPlayer;
struct TilesetTile;

namespace mapmaker {

// ---- GameplayEdit.cpp: this machine's state, the palette's pages, the input byte's codes

constexpr int SLOTS = 4;
constexpr int BLOCK_TYPES = 15;    // the first row of the blocks' picture (gfx/packs/*/tilesets/blocks.png)
constexpr int ITEM_TYPES = 6;      // MapItemType: springs, spikes, shoes, throw boxes
constexpr int STRIP_ROWS = 3;      // the palette: a strip of the page, three rows of tiles

enum Brush : uint8_t { BrushTile, BrushBlock, BrushItem, BrushWarp, BrushHazard, BrushPlatform, BrushType, BrushSpawn, BrushModeObject };

// The Blocks page: the level editor's rows. The blocks, then the on/off and switch blocks on, then off,
// then the ones only a weapon breaks
constexpr int BLOCK_ROWS = 4;
constexpr int BLOCK_ROW_CELLS[BLOCK_ROWS] = {12, 8, 8, 10};
const char* const BLOCK_NAMES[30] = {"Brick", "? block", "Donut block", "Flip block", "Bounce block", "Note block", "Throw block",
    "Red on/off block", "Green on/off block", "Yellow on/off block", "Blue on/off block", "Red switch", "Green switch",
    "Yellow switch", "Blue switch", "View block", "Red throw block", "Red note block", "Blue note block", "Gray throw block",
    "Fireball breaks it", "Feather breaks it", "Shell breaks it", "Bomb breaks it", "Boomerang breaks it", "Hammer breaks it",
    "Shoe breaks it", "P-Wings break it", "Star breaks it", "Leaf breaks it"};
short blockOfCell(int col, int row, bool& on);
void cellOfBlock(short type, bool on, short& col, short& row);
SDL_Rect blockPicture(short type, bool on);
bool hideable(short type);

// The Mode objects page: the race goals (1..8), the flag bases (1..4)
constexpr int MODE_OBJECTS = 12;

// A cell's type set apart from its tiles' (the Types page): their names (their pictures: the level editor's)
constexpr int TILE_TYPES = 19;    // "from the tiles", then Solid (1) to Player Death (18)
const char* const TILE_TYPE_NAMES[TILE_TYPES] = {"From the tiles", "Solid", "Solid on top", "Ice", "Death", "Death on top",
    "Death on bottom", "Death on left", "Death on right", "Ice on top", "Ice, death on bottom", "Ice, death on left",
    "Ice, death on right", "Super death", "Super death on top", "Super death on bottom", "Super death on left",
    "Super death on right", "Player death"};

// The no-spawn zones (the Spawns page): who doesn't spawn where
constexpr int SPAWN_KINDS = 6;
const char* const SPAWN_NAMES[SPAWN_KINDS] = {"No player spawns here", "Team 1 doesn't spawn here", "Team 2 doesn't spawn here",
    "Team 3 doesn't spawn here", "Team 4 doesn't spawn here", "No items or mode objects here"};
constexpr int WARP_CONNECTIONS = 10;    // the warps' picture: a column a connection, a row a direction

constexpr uint8_t B_LEFT = 1 << 0, B_RIGHT = 1 << 1, B_UP = 1 << 2, B_DOWN = 1 << 3;
constexpr uint8_t B_ERASE = 1 << 4, B_PAINT = 1 << 5, B_PALETTE = 1 << 6, B_LAYER = 1 << 7;
constexpr uint8_t B_DONE = 0xC0;
constexpr uint8_t B_UNDO = 0x0F;    //(left, right, up and down at once: no pad's d-pad; the undo button)
constexpr uint8_t RIGHTS_CMD = 0xF8;
extern CPlayerInput s_menuKeys;
extern bool s_switchPressed[SLOTS];
extern bool s_lbHeld[SLOTS];
extern bool s_chordHeld[SLOTS];
extern bool s_undoPressed[SLOTS];
extern bool s_undoHeld[SLOTS];
extern int s_undoHeldTicks[SLOTS];
extern bool s_redoPressed[SLOTS];
extern bool s_redoHeld[SLOTS];
extern int s_redoHeldTicks[SLOTS];
extern bool s_toolPressed[SLOTS];
extern int s_recentJump[SLOTS];
extern bool s_recentJumpGap[SLOTS];
extern int s_tabStep[SLOTS];
extern int s_recentStep[SLOTS];
extern bool s_pickPressed[SLOTS];
extern bool s_grabPressed[SLOTS];
extern bool s_lbChord[SLOTS][5];
extern bool s_clearPending;
extern bool s_triggerHeld[SLOTS][2];
extern bool s_layerHeld[SLOTS];
extern bool s_layerStepped[SLOTS];
extern bool s_layerDir[SLOTS][2];
extern bool s_xClosed[SLOTS];
extern int s_windowStepGap[SLOTS];
extern bool s_pausePressed[SLOTS];
extern bool s_escPressed[SLOTS];
extern bool s_escHeld;
extern bool s_deleteHeld;
extern bool s_wantRights[SLOTS];
extern bool s_wantPending[SLOTS];
extern int s_rightsSlot;
extern int s_pauseRow;
extern int s_menuRow;
extern bool s_menuWasOpen;
extern std::string s_savedNote;
extern Uint64 s_savedAt;
extern bool s_savedThisPause;
extern bool s_clearArmed;
extern bool s_helpOpen;
extern bool s_helpToggle;
extern std::string s_toast;
extern Uint64 s_toastAt;
extern bool s_carrying[SLOTS];
constexpr int TOOLBAR_H = 44;      // the toolbar: the part in hand, the recent ones, the tools, the layer
extern int s_scriptByte[SLOTS];
extern TilesetTile s_shown[MAPWIDTH][MAPHEIGHT][MAPLAYERS];
extern bool s_shownValid;
extern short s_shownBackground, s_shownMusic;
extern std::string s_mapBackground;
extern short s_mapMusic;
CGM_MapMaker* mode();
bool building(int slot);
bool localHuman(int slot);
int deviceOf(int slot);
size_t tilesetCount();

// ---- The hazards' and platforms' settings (the palette: a row of them under the types)

enum SettingFormat : uint8_t { Number, Spin, LeftRight, FlameFacing, PlantFacing, Seconds, Way8, Tiles, HalfTiles, MadeOf };

struct Setting {
    const char* name;
    short min, max, def;
    SettingFormat format;
};

// Each hazard type's (the level editor's values: fire bar length 5, speed 0.02, ...)
const Setting HAZARD_SETTING[HAZARD_TYPES][HAZARD_SETTINGS] = {
    {{"Length", 1, 9, 5, Number}, {"Speed", 1, 10, 4, Number}, {"Spin", 0, 1, 0, Spin}, {}},
    {{"Discs", 1, 8, 2, Number}, {"Radius", 2, 14, 7, HalfTiles}, {"Speed", 1, 10, 4, Number}, {"Spin", 0, 1, 0, Spin}},
    {{"Fires every", 1, 20, 4, Seconds}, {"Speed", 1, 10, 2, Number}, {"Facing", 0, 1, 0, LeftRight}, {}},
    {{"Fires every", 1, 20, 4, Seconds}, {"Facing", 0, 3, 0, FlameFacing}, {}, {}},
    {{"Comes up every", 1, 20, 10, Seconds}, {"Facing", 0, 3, 0, PlantFacing}, {}, {}},
    {{"Comes up every", 1, 20, 10, Seconds}, {"Facing", 0, 3, 0, PlantFacing}, {}, {}},
    {{"Comes up every", 1, 20, 10, Seconds}, {"Facing", 0, 3, 0, PlantFacing}, {}, {}},
    {{"Comes up every", 1, 20, 10, Seconds}, {"Facing", 0, 3, 0, PlantFacing}, {}, {}},
};

// Each platform path's
const Setting PLATFORM_SETTING[PLATFORM_KINDS][PLATFORM_SETTINGS] = {
    {{"Width", 1, 8, 3, Tiles}, {"Height", 1, 4, 1, Tiles}, {"Made of", 0, 1, 0, MadeOf}, {"Goes", 0, 7, 0, Way8},
        {"Distance", 1, 16, 4, Tiles}, {"Speed", 1, 10, 4, Number}, {}},
    {{"Width", 1, 8, 3, Tiles}, {"Height", 1, 4, 1, Tiles}, {"Made of", 0, 1, 0, MadeOf}, {"Goes", 0, 7, 0, Way8},
        {"Speed", 1, 10, 4, Number}, {}, {}},
    {{"Width", 1, 8, 3, Tiles}, {"Height", 1, 4, 1, Tiles}, {"Made of", 0, 1, 0, MadeOf}, {"Across", 0, 8, 3, Tiles},
        {"Up and down", 0, 6, 2, Tiles}, {"Speed", 1, 10, 4, Number}, {"Spin", 0, 1, 0, Spin}},
};

const char* const PLATFORM_KIND_NAMES[PLATFORM_KINDS] = {"back and forth", "on around the screen", "in a circle"};
int settingCount(const Setting* row, int max);
std::string settingText(const Setting& s, short v);
short stepSetting(const Setting& s, short v, int step);

// The palette's pages: the tilesets, then these
enum ExtraPage { PageBlocks, PageContents, PageItems, PageWarps, PageHazards, PagePlatforms, PageBackgrounds, PageMusic, PageTypes, PageSpawns,
    PageAnimated, PageWeather, PageModeObjects, PageTools, EXTRA_PAGES };
constexpr int ANIMATIONS_ACROSS = 32, ANIMATIONS_DOWN = 8;    // the animated tiles' picture: 256 of them
constexpr int WEATHERS = 7;                                  // CMap::eyecandy's bits
const char* const WEATHER_NAMES[WEATHERS] = {"Clouds", "Ghosts", "Leaves", "Snow", "Fish", "Rain", "Bubbles"};
const char* const WEATHER_LAYERS[3] = {"behind everything", "behind the players", "in front of everything"};
// A builder's tool (MapMakerBuilder::tool): what A (or B) does on the map
enum MakerTool : int {
    ToolPencil = 0,       // a cell at a time
    ToolRectangle = 1,    // a rectangle, from where it's pressed to where it's let go
    ToolFill = 2,         // the same tiles around
    ToolCopy = 3,         // a rectangle copied
    ToolPaste = 4,        // what was copied, here
};
constexpr int TOOLS = 5;
const char* const TOOL_NAMES[TOOLS] = {"Pencil: a cell at a time", "Rectangle: A (or B) here, let go there", "Fill: the same tiles around",
    "Copy: A here, let go there (10 by 8 at most)", "Paste: what was copied, here"};
int pageCount();

// The palette's tabs (X goes through them): the tiles (every tileset: Y goes through them), then the
// other pages, a tab each
constexpr int PALETTE_TABS = 1 + EXTRA_PAGES;
constexpr int CYCLE_TABS = PALETTE_TABS - 1;    // X goes round these: the tools, the last, are on the toolbar instead
const char* const TAB_NAMES[PALETTE_TABS] = {"Tiles", "Blocks", "?", "Items", "Warps", "Hazards", "Moving", "Backdrop", "Music",
    "Types", "Spawns", "Animated", "Weather", "Goals", "Tools"};
// The tabs in groups (next to each other, as X goes): a group's name along the top, its pages beside it
// when it's open
struct TabGroup {
    const char* name;
    int first, count;
};
const TabGroup TAB_GROUPS[] = {{"Tiles", 0, 1}, {"Blocks", 1, 2}, {"Items", 3, 1}, {"Warps", 4, 1}, {"Hazards", 5, 2},
    {"Scene", 7, 2}, {"Rules", 9, 2}, {"More", 11, 3}};

// The mouse's commands, in its builder's byte: left and right at once (not a d-pad's, and the keys'
// are let go of one of them), and a number in the rest: MOUSE_STEP.. a step of the cursor (a cell any
// way, or none) with A or B held; MOUSE_TAB.. a tab of the palette. (Not 3: the undo button's; not 62
// or 63: the host's rights commands)
// After the tabs, the builder's commands of the same kind: the brush of what's under the cursor (the
// eyedropper), the map cleared (the host's), the recent brushes' next and previous
constexpr int MOUSE_STEP = 4, MOUSE_TAB = 40;
constexpr int CMD_PICK = MOUSE_TAB + PALETTE_TABS, CMD_CLEAR = CMD_PICK + 1, CMD_RECENT_NEXT = CMD_PICK + 2, CMD_RECENT_PREV = CMD_PICK + 3,
              CMD_GRAB = CMD_PICK + 4, CMD_REDO = CMD_PICK + 5, CMD_TOOL = CMD_PICK + 6;
//(the eyedropper; Clear map; the recent brushes; pick up (to move); redo; the next tool: pencil,
//rectangle, fill. 62 and up would be RIGHTS_CMD's)
static_assert(MOUSE_STEP + 36 <= MOUSE_TAB && CMD_TOOL < 62, "the mouse's commands fit the byte");
bool mouseCommand(uint8_t byte);
uint8_t commandByte(int command);
uint8_t mouseStepByte(int dx, int dy, bool paint, bool erase);

// The mouse's jumps: up and down at once (the keys' are let go of both, as left and right), the rest a
// number: 0..19 the cursor to that column, 20..34 to that row (the mouse's cell at once, a tick an
// axis, not a cell a tick). Not 0xFC and up: the host's rights commands
// After them, 35..39 a tool, 40..43 a layer (the toolbar's, clicked)
constexpr int JUMP_ROWS_AT = MAPWIDTH, JUMPS = MAPWIDTH + MAPHEIGHT;
constexpr int JUMP_TOOL_AT = JUMPS, JUMP_LAYER_AT = JUMP_TOOL_AT + TOOLS, JUMP_COUNT = JUMP_LAYER_AT + MAPLAYERS;
static_assert(JUMP_COUNT <= 45, "the jumps fit the bytes with up and down");
bool jumpByte(uint8_t byte);
int jumpOf(uint8_t byte);
uint8_t jumpTo(int jump);
uint8_t mouseTabByte(int tab);
uint8_t mouseButtons(uint8_t byte);
int tabOfPage(int page);
short pageOf(ExtraPage page);
bool onPage(const MapMakerBuilder& b, ExtraPage page);
bool onWarpsPage(const MapMakerBuilder& b);
bool onTypesPage(const MapMakerBuilder& b);
bool onSpawnsPage(const MapMakerBuilder& b);
bool onAnimatedPage(const MapMakerBuilder& b);
bool onWeatherPage(const MapMakerBuilder& b);
bool onModeObjectsPage(const MapMakerBuilder& b);
bool onToolsPage(const MapMakerBuilder& b);
bool onHazardsPage(const MapMakerBuilder& b);
bool onPlatformsPage(const MapMakerBuilder& b);

// The ? block page's item sets: the game's (MI_PowerupSelection's Item Set, after its custom ones)
constexpr int ITEM_SET_CELLS = 13;    // random, then 12 sets
constexpr short ITEM_SETS[ITEM_SET_CELLS - 1] = {5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
const char* const ITEM_SET_NAMES[ITEM_SET_CELLS - 1] = {"Balanced Set", "Weapons Only", "Koopa Bros Weapons", "Support Items",
    "Booms and Shakes", "Fly and Glide", "Shells Only", "Mushrooms Only", "Super Mario Bros 1", "Super Mario Bros 2",
    "Super Mario Bros 3", "Super Mario World"};

// The powerups in the order the item menus show them (MI_PowerupSelection's)
constexpr short POWERUP_ORDER[NUM_POWERUPS] = {1, 0, 2, 6, 3, 8, 4, 20, 18, 7, 5, 10, 11, 22, 19, 9, 23, 16, 21, 12, 17, 13, 24, 15, 25, 14};
bool onContentsPage(const MapMakerBuilder& b);
const BackgroundList& backgrounds();
bool onBackgroundsPage(const MapMakerBuilder& b);
bool onMusicPage(const MapMakerBuilder& b);
bool onBlocksPage(const MapMakerBuilder& b);
bool onItemsPage(const MapMakerBuilder& b);
void pageSize(const MapMakerBuilder& b, int& w, int& h);

// ---- GameplayEditTools.cpp: painting and erasing a cell, the first-time hints, the recent brushes, the eyedropper

void openTab(MapMakerBuilder& b, int tab);
void mouseMove(MapMakerBuilder& b, int dx, int dy);
void defaultBlockSettings(MapBlock& block, short contents, uint32_t mix = 0, bool on = true);
const TileType* animatedTileTypes();
TileType tilesType(int x, int y);
bool typeSetApart(int x, int y);
void tilesChanged(int x, int y, bool keepType = false);
int itemAt(const CGM_MapMaker& m, int x, int y);
MapHazard hazardOf(const MapMakerBuilder& b);
int hazardAt(const CGM_MapMaker& m, int x, int y);
int platformAt(const CGM_MapMaker& m, int x, int y);
MovingPlatform* makePlatform(const MapMakerPlatform& p);
void setSwitchStart(CGM_MapMaker& m, int color, short state);
void paint(CGM_MapMaker& m, const MapMakerBuilder& b);
void erase(CGM_MapMaker& m, const MapMakerBuilder& b);
void captureLevel(const CGM_MapMaker& m, MapMakerEdit& edit);
void restoreLevel(CGM_MapMaker& m, const MapMakerEdit& edit);

// The cells just changed, each a moment's ring drawn round it (as Mario Maker's pieces pop in): put
// down (white), taken away (red), undone (yellow). Only drawn: not while the match is played again
struct CellFlash {
    short x, y;
    uint8_t kind;    // 0 put, 1 taken away, 2 undone
    Uint64 at;       // SDL_GetTicks()
};
extern std::vector<CellFlash> s_flashes;
void flashCell(int x, int y, int kind);

const char* const TOOL_SHORT[TOOLS] = {"Pencil", "Rectangle", "Fill", "Copy", "Paste"};

// ---- The first-time hints: three, one after another, the first time anyone on this computer builds
// (painting, the parts palette, undo), each gone once it's been done; kept done in the settings folder
// ("mapmaker_tips.txt": a bit each)
constexpr int TIPS = 3;
extern int s_tipsDone;
std::string tipsPath();
int tipsDone();
void tipDone(int tip);
void toast(int slot, const std::string& text);
void buildSound(const CGM_MapMaker& m, int slot, uint8_t byte, bool changed, bool undone, bool newBrush);
MapMakerRecent recentOf(const MapMakerBuilder& b);
bool sameRecent(const MapMakerRecent& x, const MapMakerRecent& y);
void applyRecent(MapMakerBuilder& b, const MapMakerRecent& r);
void noteRecent(MapMakerBuilder& b);
void stepRecent(MapMakerBuilder& b, int dir);
void blockContentsOf(const MapBlock& block, short& contents, uint32_t& mix);
short settingFrom(const Setting& setting, float value);
bool pickBrush(const CGM_MapMaker& m, MapMakerBuilder& b);

// ---- GameplayEditHistory.cpp: the history (undo, redo), the tools' edits (rectangle, fill, copy, paste), a builder's tick

// ---- The history: every edit packed in a record, the oldest first; an undo takes back a builder's
// newest stroke, as far back as there are records (the oldest go past MAP_MAKER_HISTORY_BYTES).
// A record: u16 its size, u8 its kind (1 a cell or the level-wide things, 2 a rectangle, fill or a
// paste's layer), u8 the builder, i16 the stroke, then what was there before (only the parts it
// changed), and its size again (to walk back from the newest). A tick's edits are staged in full
// (m.edits, m.bulks) and packed at its end (commitStaged).
namespace history {

constexpr size_t HEAD = 6, TAIL = 2;
void put(sim::vector<uint8_t>& out, const void* p, size_t n);

template <typename T>
void putValue(sim::vector<uint8_t>& out, const T& v)
{
    put(out, &v, sizeof(T));
}

// (the bytes of a struct from one field to before another: the fields between)
template <typename A, typename B>
size_t span(const MapMakerEdit& e, const A& from, const B& to)
{
    return static_cast<size_t>(reinterpret_cast<const uint8_t*>(&to) - reinterpret_cast<const uint8_t*>(&from));
    (void)e;
}
void begin(sim::vector<uint8_t>& out, uint8_t kind, short slot, short stroke);
void end(sim::vector<uint8_t>& out, size_t start);
void packEdit(sim::vector<uint8_t>& out, const MapMakerEdit& e);
void unpackEdit(const uint8_t* p, MapMakerEdit& e);
void packBulk(sim::vector<uint8_t>& out, const MapMakerBulk& b);
void unpackBulk(const uint8_t* p, MapMakerBulk& b);
uint16_t sizeAt(const sim::vector<uint8_t>& h, size_t at);
} // namespace history
void dropRedo(CGM_MapMaker& m, int slot);
void commitStaged(CGM_MapMaker& m);
uint64_t builtMapHash(const CGM_MapMaker& m);
MapMakerEdit& pushEdit(CGM_MapMaker& m, int slot, short stroke);
void captureCell(const CGM_MapMaker& m, int x, int y, MapMakerEdit& edit);
void copyPlatform(MapMakerPlatform& to, const MapMakerPlatform& from);
void removePlatform(CGM_MapMaker& m, int k);
int recordPlatform(const CGM_MapMaker& m, const MapMakerEdit& edit);
void restoreCell(CGM_MapMaker& m, const MapMakerEdit& edit);
bool bulkBit(const MapMakerBulk& bulk, int cell);
void restoreBulk(CGM_MapMaker& m, const MapMakerBulk& bulk);
void applyRecord(CGM_MapMaker& m, const uint8_t* record, sim::vector<uint8_t>& back);
void trimRecords(sim::vector<uint8_t>& records);
bool newestStroke(const sim::vector<uint8_t>& records, int slot, short& stroke);
void takeBack(CGM_MapMaker& m, int slot, sim::vector<uint8_t>& from, sim::vector<uint8_t>& back);
void undo(CGM_MapMaker& m, int slot);
void redo(CGM_MapMaker& m, int slot);
void clearMap(CGM_MapMaker& m, int slot, short stroke);
MapMakerBulk& pushBulk(CGM_MapMaker& m, int slot, short stroke, short layer, bool blocks);
void paintCells(CGM_MapMaker& m, const MapMakerBuilder& b, int slot, const short* cells, int n, bool erase);
void copyRectangle(MapMakerBuilder& b);
void pasteClip(CGM_MapMaker& m, const MapMakerBuilder& b, int slot);
void paintRectangle(CGM_MapMaker& m, const MapMakerBuilder& b, int slot);
void fillAround(CGM_MapMaker& m, const MapMakerBuilder& b, int slot, bool erase);
void editCell(CGM_MapMaker& m, MapMakerBuilder& b, int slot, bool painting);
void openPalette(MapMakerBuilder& b);
void builderTick(CGM_MapMaker& m, MapMakerBuilder& b, uint8_t byte, uint8_t prev);
void setBuilding(CGM_MapMaker& m, int slot, bool on, bool atCursor = false);

// ---- GameplayEditDraw.cpp: the pictures, the cursor's glove, the palette, the strip, the layer view, the brush card

const gfxSprite& mapItemsPicture();
const gfxSprite& warpsPicture();
const gfxSprite& editorPicture(const char* file);
void drawToolBadge(int tool, int x, int y, int scale = 1);
void drawToolIcon(int tool, int x, int y, SDL_Color cuff = {200, 200, 216, 255});
const gfxSprite& hazardsPicture();

const char* const HAZARD_NAMES[HAZARD_TYPES] = {"Fire bar", "Roto disc", "Bullet Bill cannon", "Flame cannon",
    "Piranha plant", "Fire piranha plant", "Tall piranha plant", "Short piranha plant"};
Uint64 animClock();
void drawBrushPiece(uint8_t kind, const TilesetTile& tile, short index, int x, int y);
void cellFrame(int x, int y, int w, int h, SDL_Color light);
extern Uint64 s_drawnFrames;
void drawGlove(int slot, SDL_Rect cell, SDL_Point tip, SDL_Color color, const std::string& label, bool down, bool snap = false);
SDL_Color slotColor(int slot);

// The mouse (this machine's): it steers one builder (mouseSlot()), a cell a tick, by commands in its
// byte. Where its builder will be is foreseen (`pred`: the match has the commands a few ticks late
// online), from the match's own once it's had them all
struct MouseState {
    bool active = false;          // used last (a key or a pad's button: not)
    int x = 0, y = 0;             // the screen's pixels
    bool moved = false;           // since the last tick
    bool left = false, right = false;
    bool leftClick = false, rightClick = false, middleClick = false;    // pressed since the last tick
    int wheel = 0;
    bool ctrlWheel = false;       // the wheel turned with Ctrl held (the map: the layer)
    int lineX = -1, lineY = -1;   // the map: where a stroke began; with Shift held then, it keeps to its row
    bool lineShift = false;       // or column (a straight line)
    bool back = false, forward = false;    // the side buttons: undo, redo
    bool stroke = false;          // the map: a button held, the cursor got to where it went down: painting
    bool take = false;            // the palette: A pressed where the cursor gets to
    bool pick = false;            // the map: Ctrl+click, the eyedropper where the cursor gets to
    bool grab = false;            // the map: Ctrl+right click, pick up where the cursor gets to
    int aimX = -1, aimY = -1;     // the palette: the cell it goes to
    MapMakerBuilder pred;
    bool predValid = false;
    int wait = 0;                 // ticks until the match's builder is read again (after what can't be foreseen)
    int idle = 0;                 // ticks since the last step
    std::vector<uint8_t> queue;   // bytes to send first (presses, and let go)
};
extern MouseState s_mouse;
extern SDL_Rect s_pauseRowRect[6];
extern SDL_Rect s_recentRect[MAP_MAKER_RECENT];
extern SDL_Rect s_toolRect[5];
extern SDL_Rect s_layerRect[4];
extern SDL_Rect s_toolbarRect;
extern int s_recentShown;
extern SDL_Rect s_pauseChipRect[SLOTS];
extern bool s_pauseClick, s_pauseRightClick, s_pauseMoved;
extern int s_pauseClickX, s_pauseClickY;
extern bool s_cursorShown;
bool inRect(const SDL_Point& p, const SDL_Rect& r);

struct PaletteHit {
    SDL_Rect r;
    short px, py, tab;
};
extern std::vector<PaletteHit> s_paletteHits;
constexpr short TAB_WHEEL = 99;    // (a hit's: the tabs' row, for the wheel)
extern SDL_Rect s_stripRect;
int mouseSlot();
extern int s_windowSlot;
extern bool s_mouseInWindow;
extern std::vector<PaletteHit> s_windowHits;
extern bool s_paletteCellShown[SLOTS];
int paletteOwner(const CGM_MapMaker& m);
bool recordsMouse(int slot);
void paletteHit(int slot, int x, int y, int w, int h, int px, int py, int tab = -1);
extern SDL_Rect s_paletteCell[SLOTS];
extern SDL_Point s_paletteTip[SLOTS];
void paletteSelect(int slot, int x, int y, int w, int h, int tipX = -1, int tipY = -1);
void drawTabs(int slot, int tab, int y);
std::string brushName(const MapMakerBuilder& b);
void drawStrip(int slot, const MapMakerBuilder& b);
short brushPieceIndex(const MapMakerBuilder& b);

// The layer button (LAYER_W by 32): the layer in use, "Layer 3" (a click: the next)
constexpr int LAYER_W = 72;
void drawLayerButton(int layer, int x, int y);
extern bool s_layerViewDirty;
extern bool s_layerViewOn;
void drawLayerView(int layer);
// The Map Maker's screen-sized pictures (the layer view's, the toolbar's) freed: a match starts
// (matchedit::reset); made again when the Map Maker draws them (2.4 MB the Xbox's other matches need)
void freeLayerViewPictures();
void freeBarPicture();
extern bool s_toolbarTip;
void drawBrushCard(int slot, const MapMakerBuilder& b, int barY, bool barAtTop);

// ---- GameplayEdit.cpp: saving the map, the rights wanted

extern std::string s_savedPath;
std::string saveMadeMap();
void syncWantedRights();
bool shownRight(const CGM_MapMaker& m, int slot);

} // namespace mapmaker

namespace matchedit {

// ---- GameplayEditInput.cpp: this machine's keys, pads and mouse

void mouseEvent(const SDL_Event& event);
uint8_t mouseByte(int slot, const CGM_MapMaker& m, bool& used);    // the mouse's builder's byte this tick

// Per input device: `apply` to the devices whose players' controls are `from`
template <typename Apply>
void forDevice(SDL_JoystickID from, Apply apply)
{
    for (int device = 0; device < mapmaker::SLOTS; device++) {
        const CInputPlayerControl* control = game_values.playerInput.inputControls[device];
        if (control && control->iDevice == from)
            apply(device);
    }
}

// ---- GameplayEditPause.cpp: the pause menu, the controls sheet

enum PauseRow { RowResume, RowRights, RowSave, RowClear, RowControls, RowQuit, PAUSE_ROWS };
bool helpInput();          // the controls sheet's keys (true: it's up, they're its)
void drawControlsSheet();

} // namespace matchedit
