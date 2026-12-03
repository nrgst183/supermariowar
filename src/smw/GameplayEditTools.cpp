// The Map Maker (GameplayEdit.cpp): a cell painted and erased, what's undone kept, the first-time hints,
// the sounds, the recent brushes, the eyedropper

#include "GSGameplay.h"

#include "ResourceManager.h"
#include "SimulationState.h"
#include "path.h"
#include "ui/MI_MenuPanel.h"

#include "GSGameplayInternal.h"
#include "GameplayEditInternal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace mapmaker {

// ---- The simulation: the edits

// The palette's tab (X: the next; the mouse: one): the tiles' is the brush's tileset
void openTab(MapMakerBuilder& b, int tab)
{
    const int tilesets = static_cast<int>(tilesetCount());
    const int tileset = b.tile.iID >= 0 && b.tile.iID < tilesets ? b.tile.iID : 0;
    b.page = static_cast<short>(tab == 0 ? tileset : tilesets + tab - 1);
    b.px = b.py = b.scrollX = b.scrollY = 0;
}

// A step of the mouse's: the cursor, or the palette's choice (to the edge, not round it)
void mouseMove(MapMakerBuilder& b, int dx, int dy)
{
    if (!b.palette) {
        b.cx = static_cast<short>(std::clamp(b.cx + dx, 0, MAPWIDTH - 1));
        b.cy = static_cast<short>(std::clamp(b.cy + dy, 0, MAPHEIGHT - 1));
        return;
    }
    if (b.adjusting)
        return;
    int w = 1, h = 1;
    pageSize(b, w, h);
    b.py = static_cast<short>(std::clamp(b.py + dy, 0, h - 1));
    pageSize(b, w, h);
    b.px = static_cast<short>(std::clamp(b.px + dx, 0, w - 1));
    b.scrollX = static_cast<short>(std::clamp<int>(b.scrollX, std::max(0, b.px - MAPWIDTH + 1), b.px));
    b.scrollY = static_cast<short>(std::clamp<int>(b.scrollY, std::max(0, b.py - STRIP_ROWS + 1), b.py));
}

void defaultBlockSettings(MapBlock& block, short contents, uint32_t mix, bool on)
{
    //(as the level editor sets them: a ? block's powerups the default preset's, an item set's, the
    //mix's evenly, or the one chosen alone; a switch's on)
    if (block.iType == MapBlock_Powerup || block.iType == MapBlock_View) {
        for (short iSetting = 0; iSetting < NUM_BLOCK_SETTINGS; iSetting++) {
            short weight;
            if (contents >= 0)
                weight = iSetting == contents ? 1 : 0;
            else if (contents == -2)
                weight = (mix >> iSetting) & 1 ? 1 : 0;
            else if (contents <= -10)
                weight = defaultPowerupSetting(static_cast<size_t>(-contents - 10), iSetting);
            else
                weight = defaultPowerupSetting(0, iSetting);
            block.iSettings[iSetting] = weight;
        }
    } else if (block.iType >= MapBlock_SwitchBlockRed && block.iType <= MapBlock_SwitchBlockBlue) {
        block.iSettings[0] = on ? 1 : 0;
    }
}

// The animated tiles' types (the level editor's table: the game doesn't load it), an animation each
const TileType* animatedTileTypes()
{
    static TileType types[256] {};
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        if (FILE* f = fopen(convertPath("gfx/packs/Classic/tilesets/tile_animation_tileset.tls").c_str(), "rb")) {
            for (int k = 0; k < 256; k++) {
                int32_t v = 0;
                if (fread(&v, sizeof(v), 1, f) != 1)
                    break;
                types[k] = v >= 0 && v < static_cast<int32_t>(TileType::Gap) ? static_cast<TileType>(v) : TileType::NonSolid;
            }
            fclose(f);
        }
    }
    return types;
}

// The type a cell's tiles give it: the topmost that has one
TileType tilesType(int x, int y)
{
    for (short k = MAPLAYERS - 1; k >= 0; k--) {
        const TilesetTile& tile = *g_map->tileAt(static_cast<short>(x), static_cast<short>(y), k);
        TileType type = TileType::NonSolid;
        if (tile.iID == TILESETANIMATED)
            type = animatedTileTypes()[(tile.iRow + (tile.iCol << 5)) & 255];
        else if (const CTileset* tileset = tile.iID >= 0 ? g_tilesetmanager->tilesetInfo(static_cast<size_t>(tile.iID)) : nullptr)
            type = tileset->tileType(tile.iCol, tile.iRow);
        if (type != TileType::NonSolid)
            return type;
    }
    return TileType::NonSolid;
}

// Whether a cell's type was set apart from its tiles' (the Types page: kept when its tiles change)
bool typeSetApart(int x, int y)
{
    TileType now = g_map->tileType(static_cast<short>(x), static_cast<short>(y));
    if (now == TileType::Gap)
        now = TileType::NonSolid;    //(a gap: worked out from the cells around)
    return now != tilesType(x, y);
}

// A cell's tiles changed: its tile type (unless set apart: `keepType`), the gaps around it, the spawn
// areas (its pictures: syncVisuals)
void tilesChanged(int x, int y, bool keepType)
{
    if (!keepType)
        g_map->setTileType(static_cast<short>(x), static_cast<short>(y), tilesType(x, y));
    for (int i = x - 1; i <= x + 1; i++)
        for (int j = y - 1; j <= y + 1; j++)
            if (i >= 0 && i < MAPWIDTH && j >= 0 && j < MAPHEIGHT)
                g_map->UpdateTileGap(static_cast<short>(i), static_cast<short>(j));
    g_map->refreshSpawnAreas();
}

int itemAt(const CGM_MapMaker& m, int x, int y)
{
    for (int k = 0; k < m.itemCount; k++)
        if (m.items[k].ix == x && m.items[k].iy == y)
            return k;
    return -1;
}

// A hazard of the brush's: its type, from its settings (in the level editor's terms: speed 4, 0.02
// radians a frame; every 4, 120 frames; ...)
MapHazard hazardOf(const MapMakerBuilder& b)
{
    MapHazard hazard;
    std::memset(static_cast<void*>(&hazard), 0, sizeof(hazard));    //(the padding too: compared byte for byte)
    const int type = b.hazard % HAZARD_TYPES;
    const short* s = b.hazardSet[type];
    hazard.itype = static_cast<MapHazardType>(type);
    hazard.ix = static_cast<short>(b.cx * 2);
    hazard.iy = static_cast<short>(b.cy * 2);
    switch (hazard.itype) {
    case MapHazardType::FireBar:
        hazard.iparam[0] = s[0];
        hazard.dparam[0] = (s[2] ? -1.0f : 1.0f) * 0.005f * static_cast<float>(s[1]);
        break;
    case MapHazardType::RotoDisc:
        hazard.iparam[0] = s[0];
        hazard.dparam[0] = (s[3] ? -1.0f : 1.0f) * 0.005f * static_cast<float>(s[2]);
        hazard.dparam[2] = 16.0f * static_cast<float>(s[1]);
        break;
    case MapHazardType::BulletBill:
        hazard.iparam[0] = static_cast<short>(s[0] * 30);
        hazard.dparam[0] = (s[2] ? -1.0f : 1.0f) * static_cast<float>(s[1]);
        break;
    default:    //(the flame cannon, the piranha plants)
        hazard.iparam[0] = static_cast<short>(s[0] * 30);
        hazard.iparam[1] = s[1];
        break;
    }
    return hazard;
}

// The hazard in a cell (a hazard is on the half-tile grid: its cell, where its corner is)
int hazardAt(const CGM_MapMaker& m, int x, int y)
{
    for (int k = 0; k < m.hazardCount; k++)
        if (m.hazards[k].ix / 2 == x && m.hazards[k].iy / 2 == y)
            return k;
    return -1;
}

// A made platform where a cell is: under it now, or starting there
int platformAt(const CGM_MapMaker& m, int x, int y)
{
    const int px = x * TILESIZE + TILESIZE / 2, py = y * TILESIZE + TILESIZE / 2;
    for (int k = 0; k < m.platformCount; k++) {
        const MapMakerPlatform& p = m.platforms[k];
        if (y >= p.y && y < p.y + std::max<short>(1, p.h) && x >= p.x && x < p.x + p.w)
            return k;
        const MovingPlatform* live = p.live;
        if (live && std::abs(px - static_cast<int>(live->centerX())) < live->width() / 2
            && std::abs(py - static_cast<int>(live->centerY())) < live->height() / 2)
            return k;
    }
    return -1;
}

// A made platform in the match: a temporary platform (the simulation's arena) on its path (the level
// editor's speeds: 4, 1.04 pixels a frame; a circle's 4, 0.012 radians a frame)
MovingPlatform* makePlatform(const MapMakerPlatform& p)
{
    const short h = std::max<short>(1, p.h);
    const float halfWidth = static_cast<float>(p.w * TILESIZE) / 2.0f;
    const Vec2f start(static_cast<float>(p.x * TILESIZE) + halfWidth, static_cast<float>(p.y * TILESIZE) + static_cast<float>(h * TILESIZE) / 2.0f);
    static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
    static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
    const int way = p.way & 7;
    MovingPlatformPath* path = nullptr;
    if (p.kind == 1) {
        path = new StraightPathContinuous(0.26f * static_cast<float>(p.speed), start, static_cast<float>(way) * 0.78539816f, false);
    } else if (p.kind == 2) {
        const Vec2f radius(static_cast<float>(p.rx * TILESIZE), static_cast<float>(p.ry * TILESIZE));
        path = new EllipsePath((p.spin ? -1.0f : 1.0f) * 0.003f * static_cast<float>(p.speed), 0.0f, radius, start, false);
    } else {
        const float distance = static_cast<float>(p.dist * TILESIZE);
        const Vec2f end(start.x + static_cast<float>(DX[way]) * distance, start.y + static_cast<float>(DY[way]) * distance);
        path = new StraightPath(0.26f * static_cast<float>(p.speed), start, end, false);
    }
    auto typeOf = [](const TilesetTile& tile, bool solid) {
        TileType type = solid ? TileType::Solid : TileType::NonSolid;
        if (const CTileset* tileset = tile.iID >= 0 ? g_tilesetmanager->tilesetInfo(static_cast<size_t>(tile.iID)) : nullptr)
            type = tileset->tileType(tile.iCol, tile.iRow);
        return type == TileType::NonSolid && solid ? TileType::Solid : type;
    };
    MovingPlatform* platform = nullptr;
    if (p.copied) {
        //(the map's tiles: their own types, the empty ones nothing)
        TileType types[PLATFORM_MAX_W * PLATFORM_MAX_H];
        for (int k = 0; k < p.w * h; k++)
            types[k] = typeOf(p.cells[k], false);
        platform = new MovingPlatform(p.cells, types, p.w, h, 2, path);
    } else {
        //(one tile: a platform to stand on, a tile with no type of its own solid)
        platform = new MovingPlatform(p.tile, typeOf(p.tile, true), p.w, h, 2, path);
    }
    g_map->AddTemporaryPlatform(platform);
    return platform;
}

void paint(CGM_MapMaker& m, const MapMakerBuilder& b)
{
    if (b.brush == BrushBlock) {
        MapBlock* block = g_map->blockat(b.cx, b.cy);
        MapBlock wanted {};
        wanted.iType = b.block;
        defaultBlockSettings(wanted, b.contents, b.mix, b.blockOn);
        const bool hidden = b.blockHidden && hideable(b.block);
        //(an on/off block: the map's switch of its color starts as it says)
        const bool toggle = b.block >= MapBlock_SwitchToggleRed && b.block <= MapBlock_SwitchToggleBlue;
        const short state = b.blockOn ? 1 : 0;
        const bool switchChanged = toggle && m.switches[b.block - MapBlock_SwitchToggleRed] != state;
        if (!switchChanged && block->iType == b.block && block->fHidden == hidden
            && std::equal(std::begin(block->iSettings), std::end(block->iSettings), std::begin(wanted.iSettings)))
            return;
        block->iType = b.block;
        block->fHidden = hidden;
        std::copy(std::begin(wanted.iSettings), std::end(wanted.iSettings), std::begin(block->iSettings));
        if (switchChanged)
            setSwitchStart(m, b.block - MapBlock_SwitchToggleRed, state);
        SetMapBlockAt(b.cx, b.cy);
        g_map->refreshSpawnAreas();
    } else if (b.brush == BrushHazard) {
        //(one a cell: another there replaced)
        const MapHazard hazard = hazardOf(b);
        int k = hazardAt(m, b.cx, b.cy);
        if (k >= 0 && std::memcmp(&m.hazards[k], &hazard, sizeof(hazard)) == 0)
            return;
        if (k < 0) {
            if (m.hazardCount >= MAXMAPHAZARDS)
                return;
            k = m.hazardCount++;
        }
        m.hazards[k] = hazard;
        RespawnMapHazards(m.hazards, m.hazardCount);
    } else if (b.brush == BrushPlatform) {
        //(where none is yet: one is made, of the tile brush's tile)
        if (platformAt(m, b.cx, b.cy) >= 0 || m.platformCount >= MADE_PLATFORMS)
            return;
        MapMakerPlatform& p = m.platforms[m.platformCount++];
        const int kind = b.platformKind % PLATFORM_KINDS;
        const short* s = b.platformSet[kind];
        p.tile = b.tile.iID >= 0 ? b.tile : TilesetTile {static_cast<short>(g_tilesetmanager->classicTilesetIndex()), 0, 0};
        p.w = static_cast<short>(std::min<int>(std::min<int>(s[0], PLATFORM_MAX_W), MAPWIDTH - b.cx));
        p.h = static_cast<short>(std::min<int>(std::min<int>(s[1], PLATFORM_MAX_H), MAPHEIGHT - b.cy));
        p.copied = s[2];
        p.x = b.cx;
        p.y = b.cy;
        p.kind = static_cast<short>(kind);
        if (kind == 0) {
            p.way = s[3];
            p.dist = s[4];
            p.speed = s[5];
        } else if (kind == 1) {
            p.way = s[3];
            p.speed = s[4];
        } else {
            p.rx = s[3];
            p.ry = s[4];
            p.speed = s[5];
            p.spin = s[6];
        }
        //(of the map's tiles there: the brush's layer's, copied; the map keeps them)
        if (p.copied) {
            for (short col = 0; col < p.w; col++)
                for (short row = 0; row < p.h; row++)
                    p.cells[col * p.h + row] = *g_map->tileAt(p.x + col, p.y + row, b.layer);
        }
        p.live = makePlatform(p);
    } else if (b.brush == BrushWarp) {
        Warp* warp = g_map->warp(b.cx, b.cy);
        if (warp->connection == b.warpConn && warp->direction == b.warpDir)
            return;
        warp->direction = static_cast<WarpEnterDirection>(b.warpDir);
        warp->connection = b.warpConn;
        g_map->recalcWarps();
    } else if (b.brush == BrushItem) {
        //(one item a cell, not in a block)
        if (itemAt(m, b.cx, b.cy) >= 0 || m.itemCount >= MAXMAPITEMS || g_map->blockat(b.cx, b.cy)->iType != -1)
            return;
        //(field by field: the padding stays zero, the state is compared byte for byte)
        MapItem& item = m.items[m.itemCount++];
        item.itype = static_cast<MapItemType>(b.item);
        item.ix = b.cx;
        item.iy = b.cy;
        SpawnMapItem(item);
    } else if (b.brush == BrushModeObject) {
        //(the first placed: all of its kind placed, the others where the level editor puts them)
        const bool goal = b.modeObject < 8;
        const int k = goal ? b.modeObject : b.modeObject - 8;
        short (*places)[2] = goal ? m.goals : m.bases;
        short& count = goal ? m.goalCount : m.baseCount;
        const short x = static_cast<short>(b.cx * TILESIZE), y = static_cast<short>(b.cy * TILESIZE);
        if (count > 0 && places[k][0] == x && places[k][1] == y)
            return;
        if (count == 0) {
            count = static_cast<short>(goal ? 8 : 4);
            for (int i = 0; i < count; i++) {
                places[i][0] = static_cast<short>(goal ? i * 80 + 20 : i * 160 + 64);
                places[i][1] = 18;
            }
        }
        places[k][0] = x;
        places[k][1] = y;
    } else if (b.brush == BrushType) {
        //(the type set apart from the tiles; "from the tiles": the tiles' again)
        const TileType want = b.typeBrush == 0 ? tilesType(b.cx, b.cy) : static_cast<TileType>(b.typeBrush);
        if (g_map->tileType(b.cx, b.cy) == want)
            return;
        g_map->setTileType(b.cx, b.cy, want);
        tilesChanged(b.cx, b.cy, true);
    } else if (b.brush == BrushSpawn) {
        //(no spawning here: everyone's (the teams' too, as the level editor marks it), a team's, the items')
        bool changed = false;
        for (short t = 0; t < NUMSPAWNAREATYPES; t++) {
            const bool mark = b.spawnBrush == 0 ? t <= 4 : t == b.spawnBrush;
            if (mark && g_map->spawn(t, b.cx, b.cy)) {
                g_map->setNoSpawn(t, b.cx, b.cy, true);
                changed = true;
            }
        }
        if (!changed)
            return;
        g_map->refreshSpawnAreas();
    } else {
        TilesetTile* tile = g_map->tileAt(b.cx, b.cy, b.layer);
        if (tile->iID == b.tile.iID && tile->iCol == b.tile.iCol && tile->iRow == b.tile.iRow)
            return;
        const bool keep = typeSetApart(b.cx, b.cy);
        *tile = b.tile;
        tilesChanged(b.cx, b.cy, keep);
    }
    m.edited = true;
}

// Erasing: the block there, else the item, the hazard, the made platform, the warp, else the tile of
// the topmost layer that has one
void erase(CGM_MapMaker& m, const MapMakerBuilder& b)
{
    //(a mode object here: back where the level editor puts it; none placed of its kind: random again)
    if (b.brush == BrushModeObject) {
        bool changed = false;
        for (int kind = 0; kind < 2; kind++) {
            short (*places)[2] = kind == 0 ? m.goals : m.bases;
            short& count = kind == 0 ? m.goalCount : m.baseCount;
            bool placed = false;
            for (int i = 0; i < count; i++) {
                const short dx = static_cast<short>(kind == 0 ? i * 80 + 20 : i * 160 + 64), dy = 18;
                if (places[i][0] / TILESIZE == b.cx && places[i][1] / TILESIZE == b.cy && (places[i][0] != dx || places[i][1] != dy)) {
                    places[i][0] = dx;
                    places[i][1] = dy;
                    changed = true;
                }
                placed = placed || places[i][0] != dx || places[i][1] != dy;
            }
            if (count > 0 && !placed) {
                count = 0;
                changed = true;
            }
        }
        if (changed) {
            m.edited = true;
            return;
        }
        //(none of its kind here: what's there goes, as with any other brush)
    }
    //(the type brush: the type the tiles give; the spawn brush: spawning here again; else, nothing of
    //theirs here, what's there goes)
    if (b.brush == BrushType && typeSetApart(b.cx, b.cy)) {
        g_map->setTileType(b.cx, b.cy, tilesType(b.cx, b.cy));
        tilesChanged(b.cx, b.cy, true);
        m.edited = true;
        return;
    }
    if (b.brush == BrushSpawn) {
        bool changed = false;
        for (short t = 0; t < NUMSPAWNAREATYPES; t++) {
            const bool mark = b.spawnBrush == 0 ? t <= 4 : t == b.spawnBrush;
            if (mark && !g_map->spawn(t, b.cx, b.cy)) {
                g_map->setNoSpawn(t, b.cx, b.cy, false);
                changed = true;
            }
        }
        if (changed) {
            g_map->refreshSpawnAreas();
            m.edited = true;
            return;
        }
    }
    MapBlock* block = g_map->blockat(b.cx, b.cy);
    if (block->iType != -1) {
        block->iType = -1;
        block->fHidden = false;
        SetMapBlockAt(b.cx, b.cy);
        g_map->refreshSpawnAreas();
        m.edited = true;
        return;
    }
    const int item = itemAt(m, b.cx, b.cy);
    if (item >= 0) {
        for (int k = item; k + 1 < m.itemCount; k++)
            m.items[k] = m.items[k + 1];
        m.itemCount--;
        RemoveMapItemObjectsAt(b.cx, b.cy);
        m.edited = true;
        return;
    }
    const int hazard = hazardAt(m, b.cx, b.cy);
    if (hazard >= 0) {
        for (int k = hazard; k + 1 < m.hazardCount; k++)
            m.hazards[k] = m.hazards[k + 1];
        m.hazardCount--;
        std::memset(static_cast<void*>(&m.hazards[m.hazardCount]), 0, sizeof(MapHazard));
        RespawnMapHazards(m.hazards, m.hazardCount);
        m.edited = true;
        return;
    }
    const int platform = platformAt(m, b.cx, b.cy);
    if (platform >= 0) {
        if (m.platforms[platform].live)
            m.platforms[platform].live->kill();    //(the map's update deletes it)
        for (int k = platform; k + 1 < m.platformCount; k++)
            m.platforms[k] = m.platforms[k + 1];
        m.platformCount--;
        std::memset(static_cast<void*>(&m.platforms[m.platformCount]), 0, sizeof(MapMakerPlatform));
        m.edited = true;
        return;
    }
    Warp* warp = g_map->warp(b.cx, b.cy);
    if (warp->connection != -1) {
        warp->connection = -1;
        warp->direction = WARP_UNDEFINED;
        g_map->recalcWarps();
        m.edited = true;
        return;
    }
    for (int layer = MAPLAYERS - 1; layer >= 0; layer--) {
        TilesetTile* tile = g_map->tileAt(b.cx, b.cy, layer);
        if (tile->iID == TILESETNONE)
            continue;
        const bool keep = typeSetApart(b.cx, b.cy);
        *tile = TilesetTile {TILESETNONE, 0, 0};
        tilesChanged(b.cx, b.cy, keep);
        m.edited = true;
        return;
    }
}

// ---- Undo

// The map's switch of a color: how it starts (the on/off blocks of that color made again)
void setSwitchStart(CGM_MapMaker& m, int color, short state)
{
    m.switches[color] = state;
    g_map->switches()[color] = state;
    for (short x = 0; x < MAPWIDTH; x++)
        for (short y = 0; y < MAPHEIGHT; y++)
            if (g_map->blockat(x, y)->iType == MapBlock_SwitchToggleRed + color)
                SetMapBlockAt(x, y);
}

// The map-wide things as they are, in an edit (x -1): the background, music, weather, switches, mode objects
void captureLevel(const CGM_MapMaker& m, MapMakerEdit& edit)
{
    edit.x = edit.y = -1;
    edit.background = m.background;
    edit.music = m.music;
    for (int k = 0; k < 3; k++)
        edit.eyecandy[k] = m.eyecandy[k];
    for (int k = 0; k < 4; k++)
        edit.switches[k] = m.switches[k];
    edit.goalCount = m.goalCount;
    edit.baseCount = m.baseCount;
    std::copy(&m.goals[0][0], &m.goals[0][0] + 16, &edit.goals[0][0]);
    std::copy(&m.bases[0][0], &m.bases[0][0] + 8, &edit.bases[0][0]);
}

void restoreLevel(CGM_MapMaker& m, const MapMakerEdit& edit)
{
    m.background = edit.background;
    m.music = edit.music;
    for (int k = 0; k < 3; k++)
        g_map->eyecandy[k] = m.eyecandy[k] = edit.eyecandy[k];
    for (int k = 0; k < 4; k++)
        if (m.switches[k] != edit.switches[k])
            setSwitchStart(m, k, edit.switches[k]);
    m.goalCount = edit.goalCount;
    m.baseCount = edit.baseCount;
    std::copy(&edit.goals[0][0], &edit.goals[0][0] + 16, &m.goals[0][0]);
    std::copy(&edit.bases[0][0], &edit.bases[0][0] + 8, &m.bases[0][0]);
}
std::vector<CellFlash> s_flashes;

void flashCell(int x, int y, int kind)
{
    if (sim::isResimulating() || x < 0 || y < 0 || s_flashes.size() >= 600)
        return;
    s_flashes.push_back({static_cast<short>(x), static_cast<short>(y), static_cast<uint8_t>(kind), SDL_GetTicks()});
}
int s_tipsDone = -1;    // (-1: not read yet)

std::string tipsPath()
{
    return GetHomeDirectory() + "mapmaker_tips.txt";
}

int tipsDone()
{
    if (s_tipsDone < 0) {
        s_tipsDone = 0;
        if (FILE* f = fopen(tipsPath().c_str(), "r")) {
            if (fscanf(f, "%d", &s_tipsDone) != 1)
                s_tipsDone = 0;
            fclose(f);
        }
    }
    return s_tipsDone;
}

void tipDone(int tip)
{
    if (sim::isResimulating() || (tipsDone() >> tip) & 1)
        return;
    s_tipsDone |= 1 << tip;
    if (FILE* f = fopen(tipsPath().c_str(), "w")) {
        fprintf(f, "%d\n", s_tipsDone);
        fclose(f);
    }
}

// A short message for this machine's builder, over its toolbar a moment (not while played again)
void toast(int slot, const std::string& text)
{
    if (sim::isResimulating() || !localHuman(slot))
        return;
    s_toast = text;
    s_toastAt = SDL_GetTicks();
}

// A sound for what a builder did this tick (Mario Maker's: every piece put down makes one): a piece
// put, taken away, undone, a brush taken. Not too often (a stroke drawn makes one every few ticks);
// not while the match is played again (a rollback)
void buildSound(const CGM_MapMaker& m, int slot, uint8_t byte, bool changed, bool undone, bool newBrush)
{
    static int lastTick[4] {-100, -100, -100, -100};
    if (sim::isResimulating() || !rm || slot < 0 || slot >= 4)
        return;
    sfxSound* sound = nullptr;
    if (undone)
        sound = &rm->sfx_spit;
    else if (changed && (mouseButtons(byte) & B_PAINT))
        sound = &rm->sfx_bump;
    else if (changed && (mouseButtons(byte) & B_ERASE))
        sound = &rm->sfx_kicksound;
    else if (newBrush && !m.builders[slot].palette)
        sound = &rm->sfx_inventory;
    if (!sound || (g_sim.tick - lastTick[slot] < 5 && g_sim.tick >= lastTick[slot]))
        return;
    lastTick[slot] = g_sim.tick;
    ifSoundOnPlay(*sound);
}

// ---- The recent brushes (the strip by the brush card): every brush taken goes first; the next and
// previous go round them
MapMakerRecent recentOf(const MapMakerBuilder& b)
{
    MapMakerRecent r {};
    r.brush = b.brush;
    switch (b.brush) {
    case BrushTile: r.a = b.tile.iID; r.b = b.tile.iCol; r.c = b.tile.iRow; break;
    case BrushBlock:
        r.a = b.block;
        r.flags = static_cast<uint8_t>((b.blockOn ? 1 : 0) | (b.blockHidden ? 2 : 0));
        r.c = b.contents;
        r.mix = b.mix;
        break;
    case BrushItem: r.a = b.item; break;
    case BrushWarp: r.a = b.warpConn; r.b = b.warpDir; break;
    case BrushHazard: r.a = b.hazard; break;
    case BrushPlatform: r.a = b.platformKind; break;
    case BrushType: r.a = b.typeBrush; break;
    case BrushSpawn: r.a = b.spawnBrush; break;
    default: r.a = b.modeObject; break;
    }
    return r;
}

bool sameRecent(const MapMakerRecent& x, const MapMakerRecent& y)
{
    return x.brush == y.brush && x.flags == y.flags && x.a == y.a && x.b == y.b && x.c == y.c && x.mix == y.mix;
}

void applyRecent(MapMakerBuilder& b, const MapMakerRecent& r)
{
    b.brush = r.brush;
    switch (r.brush) {
    case BrushTile: b.tile = TilesetTile {r.a, r.b, r.c}; break;
    case BrushBlock:
        b.block = r.a;
        b.blockOn = r.flags & 1;
        b.blockHidden = (r.flags & 2) != 0;
        b.contents = r.c;
        b.mix = r.mix;
        break;
    case BrushItem: b.item = r.a; break;
    case BrushWarp: b.warpConn = r.a; b.warpDir = r.b; break;
    case BrushHazard: b.hazard = r.a; break;
    case BrushPlatform: b.platformKind = r.a; break;
    case BrushType: b.typeBrush = r.a; break;
    case BrushSpawn: b.spawnBrush = r.a; break;
    default: b.modeObject = r.a; break;
    }
}

// The brush now first in the recent ones (taken from the palette, picked up, gone back to)
void noteRecent(MapMakerBuilder& b)
{
    const MapMakerRecent now = recentOf(b);
    if (b.recentCount > 0 && sameRecent(b.recent[0], now))
        return;
    int k = 0;
    while (k < b.recentCount && !sameRecent(b.recent[k], now))
        k++;
    if (k == b.recentCount && b.recentCount < MAP_MAKER_RECENT)
        b.recentCount++;
    k = std::min(k, MAP_MAKER_RECENT - 1);
    for (; k > 0; k--)
        b.recent[k] = b.recent[k - 1];
    b.recent[0] = now;
}

// The next (1) or previous (-1) of the recent brushes: they go round, the first is the brush
void stepRecent(MapMakerBuilder& b, int dir)
{
    if (b.recentCount < 2)
        return;
    if (dir > 0) {
        const MapMakerRecent first = b.recent[0];
        for (int k = 0; k + 1 < b.recentCount; k++)
            b.recent[k] = b.recent[k + 1];
        b.recent[b.recentCount - 1] = first;
    } else {
        const MapMakerRecent last = b.recent[b.recentCount - 1];
        for (int k = b.recentCount - 1; k > 0; k--)
            b.recent[k] = b.recent[k - 1];
        b.recent[0] = last;
    }
    applyRecent(b, b.recent[0]);
}

// A ? block's contents as the brush gives them (defaultBlockSettings's other way): the default
// weights, an item set's, one powerup, or a mix of those it can give
void blockContentsOf(const MapBlock& block, short& contents, uint32_t& mix)
{
    auto gives = [&](short c, uint32_t x) {
        MapBlock made {};
        made.iType = block.iType;
        defaultBlockSettings(made, c, x);
        return std::equal(std::begin(block.iSettings), std::end(block.iSettings), std::begin(made.iSettings));
    };
    mix = 0;
    contents = -1;
    if (gives(-1, 0))
        return;
    for (const short set : ITEM_SETS) {
        if (gives(static_cast<short>(-10 - set), 0)) {
            contents = static_cast<short>(-10 - set);
            return;
        }
    }
    int count = 0, one = 0;
    for (int i = 0; i < NUM_BLOCK_SETTINGS && i < 32; i++) {
        if (block.iSettings[i] > 0) {
            mix |= 1u << i;
            count++;
            one = i;
        }
    }
    if (count == 1) {
        contents = static_cast<short>(one);
        mix = 0;
    } else if (count > 1) {
        contents = -2;
    }
}

// (a setting from a hazard's or platform's number, within its range)
short settingFrom(const Setting& setting, float value)
{
    return static_cast<short>(std::clamp(static_cast<int>(value + 0.5f), static_cast<int>(setting.min), static_cast<int>(setting.max)));
}

// The eyedropper: the brush of what's under the cursor (what B would erase first: a block, an item, a
// hazard, a platform, a warp, the topmost tile, whose layer the brush goes on), with its settings (a ?
// block's contents, a fire bar's length, a platform's path...): painted, the same again. Nothing
// there: as it was (false)
bool pickBrush(const CGM_MapMaker& m, MapMakerBuilder& b)
{
    const short x = b.cx, y = b.cy;
    const MapBlock& block = *g_map->blockat(x, y);
    if (block.iType != -1) {
        b.brush = BrushBlock;
        b.block = block.iType;
        b.blockOn = true;
        b.blockHidden = block.fHidden;
        b.contents = -1;
        b.mix = 0;
        if (block.iType >= MapBlock_SwitchToggleRed && block.iType <= MapBlock_SwitchToggleBlue)
            b.blockOn = m.switches[block.iType - MapBlock_SwitchToggleRed] != 0;
        else if (block.iType >= MapBlock_SwitchBlockRed && block.iType <= MapBlock_SwitchBlockBlue)
            b.blockOn = block.iSettings[0] != 0;
        else if (block.iType == MapBlock_Powerup || block.iType == MapBlock_View)
            blockContentsOf(block, b.contents, b.mix);
        return true;
    }
    if (const int item = itemAt(m, x, y); item >= 0) {
        b.brush = BrushItem;
        b.item = static_cast<short>(m.items[item].itype);
        return true;
    }
    if (const int k = hazardAt(m, x, y); k >= 0) {
        const MapHazard& h = m.hazards[k];
        const int type = static_cast<int>(h.itype) % HAZARD_TYPES;
        const Setting* set = HAZARD_SETTING[type];
        short* s = b.hazardSet[type];
        b.brush = BrushHazard;
        b.hazard = static_cast<short>(type);
        switch (h.itype) {
        case MapHazardType::FireBar:
            s[0] = settingFrom(set[0], h.iparam[0]);
            s[1] = settingFrom(set[1], std::fabs(h.dparam[0]) / 0.005f);
            s[2] = h.dparam[0] < 0 ? 1 : 0;
            break;
        case MapHazardType::RotoDisc:
            s[0] = settingFrom(set[0], h.iparam[0]);
            s[1] = settingFrom(set[1], h.dparam[2] / 16.0f);
            s[2] = settingFrom(set[2], std::fabs(h.dparam[0]) / 0.005f);
            s[3] = h.dparam[0] < 0 ? 1 : 0;
            break;
        case MapHazardType::BulletBill:
            s[0] = settingFrom(set[0], h.iparam[0] / 30.0f);
            s[1] = settingFrom(set[1], std::fabs(h.dparam[0]));
            s[2] = h.dparam[0] < 0 ? 1 : 0;
            break;
        default:
            s[0] = settingFrom(set[0], h.iparam[0] / 30.0f);
            s[1] = settingFrom(set[1], h.iparam[1]);
            break;
        }
        return true;
    }
    if (const int k = platformAt(m, x, y); k >= 0) {
        const MapMakerPlatform& p = m.platforms[k];
        const int kind = p.kind % PLATFORM_KINDS;
        short* s = b.platformSet[kind];
        b.brush = BrushPlatform;
        b.platformKind = static_cast<short>(kind);
        s[0] = p.w;
        s[1] = p.h;
        s[2] = p.copied;
        if (kind == 0) {
            s[3] = p.way;
            s[4] = p.dist;
            s[5] = p.speed;
        } else if (kind == 1) {
            s[3] = p.way;
            s[4] = p.speed;
        } else {
            s[3] = p.rx;
            s[4] = p.ry;
            s[5] = p.speed;
            s[6] = p.spin;
        }
        if (!p.copied)
            b.tile = p.tile;    //(what it's made of: the tile brush's)
        return true;
    }
    const Warp& warp = *g_map->warp(x, y);
    if (warp.connection != -1) {
        b.brush = BrushWarp;
        b.warpConn = warp.connection;
        b.warpDir = warp.direction;
        return true;
    }
    for (int layer = MAPLAYERS - 1; layer >= 0; layer--) {
        const TilesetTile& tile = *g_map->tileAt(x, y, layer);
        if (tile.iID == TILESETNONE)
            continue;
        b.brush = BrushTile;
        b.tile = tile;
        b.layer = static_cast<short>(layer);
        return true;
    }
    return false;
}

} // namespace mapmaker
