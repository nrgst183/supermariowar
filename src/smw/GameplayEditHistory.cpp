// The Map Maker (GameplayEdit.cpp): the history (undo, redo), the tools' edits (rectangle, fill, copy,
// paste, Clear map), a builder's tick of the simulation

#include "GSGameplay.h"

#include "player.h"

#include "GSGameplayInternal.h"
#include "GameplayEditInternal.h"

#include <algorithm>
#include <tuple>
#include <cmath>
#include <cstring>
#include <vector>

namespace mapmaker {

// ---- The history: every edit packed in a record, the oldest first; an undo takes back a builder's
// newest stroke, as far back as there are records (the oldest go past MAP_MAKER_HISTORY_BYTES).
// A record: u16 its size, u8 its kind (1 a cell or the level-wide things, 2 a rectangle, fill or a
// paste's layer), u8 the builder, i16 the stroke, then what was there before (only the parts it
// changed), and its size again (to walk back from the newest). A tick's edits are staged in full
// (m.edits, m.bulks) and packed at its end (commitStaged).
namespace history {

void put(sim::vector<uint8_t>& out, const void* p, size_t n)
{
    const auto* b = static_cast<const uint8_t*>(p);
    out.insert(out.end(), b, b + n);
}

void begin(sim::vector<uint8_t>& out, uint8_t kind, short slot, short stroke)
{
    const uint16_t size = 0;
    putValue(out, size);
    putValue(out, kind);
    putValue(out, static_cast<uint8_t>(slot));
    putValue(out, stroke);
}

void end(sim::vector<uint8_t>& out, size_t start)
{
    const uint16_t size = static_cast<uint16_t>(out.size() + TAIL - start);
    std::memcpy(&out[start], &size, sizeof(size));
    putValue(out, size);
}

void packEdit(sim::vector<uint8_t>& out, const MapMakerEdit& e)
{
    const size_t start = out.size();
    begin(out, 1, e.slot, e.stroke);
    putValue(out, e.x);
    putValue(out, e.y);
    if (e.x < 0) {
        //(the level-wide things: from the background to the end)
        put(out, &e.background, sizeof(MapMakerEdit) - span(e, e.slot, e.background));
    } else {
        //(the cell: its tiles to its hazard's mark; the hazard, the platform only when there's one)
        put(out, &e.tiles, span(e, e.tiles, e.hazard));
        if (e.hadHazard)
            putValue(out, e.hazard);
        putValue(out, e.platformKind);
        if (e.platformKind != 0) {
            MapMakerPlatform platform = e.platform;
            platform.live = nullptr;
            putValue(out, platform);
        }
    }
    end(out, start);
}

void unpackEdit(const uint8_t* p, MapMakerEdit& e)
{
    std::memset(static_cast<void*>(&e), 0, sizeof(e));
    auto get = [&p](void* to, size_t n) {
        std::memcpy(to, p, n);
        p += n;
    };
    p += HEAD;
    get(&e.x, sizeof(e.x));
    get(&e.y, sizeof(e.y));
    if (e.x < 0) {
        get(&e.background, sizeof(MapMakerEdit) - span(e, e.slot, e.background));
    } else {
        get(&e.tiles, span(e, e.tiles, e.hazard));
        if (e.hadHazard)
            get(&e.hazard, sizeof(e.hazard));
        get(&e.platformKind, sizeof(e.platformKind));
        if (e.platformKind != 0)
            get(&e.platform, sizeof(e.platform));
    }
}

void packBulk(sim::vector<uint8_t>& out, const MapMakerBulk& b)
{
    const size_t start = out.size();
    begin(out, 2, b.slot, b.stroke);
    putValue(out, b.layer);
    putValue(out, static_cast<uint8_t>(b.blocks ? 1 : 0));
    uint16_t count = 0;
    for (int cell = 0; cell < MAP_CELLS; cell++)
        count = static_cast<uint16_t>(count + ((b.changed[cell / 8] >> (cell % 8)) & 1));
    putValue(out, count);
    for (int cell = 0; cell < MAP_CELLS; cell++) {
        if (!((b.changed[cell / 8] >> (cell % 8)) & 1))
            continue;
        putValue(out, static_cast<uint16_t>(cell));
        if (b.blocks) {
            putValue(out, b.blockType[cell]);
        } else {
            putValue(out, b.tiles[cell]);
            putValue(out, b.types[cell]);
        }
    }
    end(out, start);
}

void unpackBulk(const uint8_t* p, MapMakerBulk& b)
{
    std::memset(static_cast<void*>(&b), 0, sizeof(b));
    auto get = [&p](void* to, size_t n) {
        std::memcpy(to, p, n);
        p += n;
    };
    p += HEAD;
    get(&b.layer, sizeof(b.layer));
    uint8_t blocks = 0;
    get(&blocks, 1);
    b.blocks = blocks != 0;
    uint16_t count = 0;
    get(&count, sizeof(count));
    for (int k = 0; k < count; k++) {
        uint16_t cell = 0;
        get(&cell, sizeof(cell));
        if (cell >= MAP_CELLS)
            break;
        b.changed[cell / 8] = static_cast<uint8_t>(b.changed[cell / 8] | (1 << (cell % 8)));
        if (b.blocks) {
            get(&b.blockType[cell], sizeof(b.blockType[cell]));
        } else {
            get(&b.tiles[cell], sizeof(b.tiles[cell]));
            get(&b.types[cell], sizeof(b.types[cell]));
        }
    }
}

uint16_t sizeAt(const sim::vector<uint8_t>& h, size_t at)
{
    uint16_t size = 0;
    std::memcpy(&size, &h[at], sizeof(size));
    return size;
}
} // namespace history

// The tick's staged edits packed into the history (the oldest records dropped past its size)

void commitStaged(CGM_MapMaker& m)
{
    //(a builder that changed the map: its redo gone)
    if (!m.redo.empty()) {
        bool changed[SLOTS] {};
        for (int k = 0; k < m.editCount; k++)
            changed[m.edits[k].slot & 3] = true;
        for (int k = 0; k < m.bulkCount; k++)
            changed[m.bulks[k].slot & 3] = true;
        for (int s = 0; s < SLOTS; s++)
            if (changed[s])
                dropRedo(m, s);
    }
    for (int k = 0; k < m.editCount; k++)
        history::packEdit(m.history, m.edits[k]);
    for (int k = 0; k < m.bulkCount; k++)
        history::packBulk(m.history, m.bulks[k]);
    if (m.editCount > 0)
        std::memset(static_cast<void*>(m.edits), 0, sizeof(m.edits));
    if (m.bulkCount > 0)
        std::memset(static_cast<void*>(m.bulks), 0, sizeof(m.bulks));
    m.editCount = 0;
    m.bulkCount = 0;
    size_t drop = 0;
    while (m.history.size() - drop > MAP_MAKER_HISTORY_BYTES)
        drop += history::sizeAt(m.history, drop);
    if (drop > 0)
        m.history.erase(m.history.begin(), m.history.begin() + static_cast<std::ptrdiff_t>(drop));
}

// What the builders can change, as one number (the test's: undone all the way, the map is as it began)
uint64_t builtMapHash(const CGM_MapMaker& m)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        for (size_t k = 0; k < n; k++)
            h = (h ^ b[k]) * 1099511628211ull;
    };
    for (short x = 0; x < MAPWIDTH; x++) {
        for (short y = 0; y < MAPHEIGHT; y++) {
            for (int l = 0; l < MAPLAYERS; l++) {
                const TilesetTile& t = *g_map->tileAt(x, y, l);
                mix(&t.iID, sizeof(t.iID));
                mix(&t.iCol, sizeof(t.iCol));
                mix(&t.iRow, sizeof(t.iRow));
            }
            const MapBlock& b = *g_map->blockat(x, y);
            mix(&b.iType, sizeof(b.iType));
            mix(&b.fHidden, sizeof(b.fHidden));
            const Warp& w = *g_map->warp(x, y);
            mix(&w.connection, sizeof(w.connection));
            mix(&w.direction, sizeof(w.direction));
            const TileType type = g_map->tileType(x, y);
            mix(&type, sizeof(type));
            for (short t = 0; t < NUMSPAWNAREATYPES; t++) {
                const bool spawn = g_map->spawn(t, x, y);
                mix(&spawn, sizeof(spawn));
            }
        }
    }
    //(the items as a set: an undo puts one back at the list's end)
    mix(&m.itemCount, sizeof(m.itemCount));
    std::vector<MapItem> items(m.items, m.items + m.itemCount);
    std::sort(items.begin(), items.end(), [](const MapItem& p, const MapItem& q) {
        return std::tie(p.iy, p.ix, p.itype) < std::tie(q.iy, q.ix, q.itype);
    });
    for (const MapItem& item : items) {
        mix(&item.itype, sizeof(item.itype));
        mix(&item.ix, sizeof(item.ix));
        mix(&item.iy, sizeof(item.iy));
    }
    mix(&m.hazardCount, sizeof(m.hazardCount));
    mix(&m.platformCount, sizeof(m.platformCount));
    for (int k = 0; k < m.platformCount; k++) {
        mix(&m.platforms[k].x, sizeof(m.platforms[k].x));
        mix(&m.platforms[k].y, sizeof(m.platforms[k].y));
    }
    mix(&m.background, sizeof(m.background));
    mix(&m.music, sizeof(m.music));
    mix(m.eyecandy, sizeof(m.eyecandy));
    mix(m.switches, sizeof(m.switches));
    mix(&m.goalCount, sizeof(m.goalCount));
    mix(&m.baseCount, sizeof(m.baseCount));
    return h;
}

// A new edit staged (the staged ones packed first when they're all used), zeroed: its padding too
MapMakerEdit& pushEdit(CGM_MapMaker& m, int slot, short stroke)
{
    if (m.editCount == MAP_MAKER_UNDO)
        commitStaged(m);
    MapMakerEdit& edit = m.edits[m.editCount++];
    std::memset(static_cast<void*>(&edit), 0, sizeof(edit));
    edit.slot = static_cast<short>(slot);
    edit.stroke = stroke;
    return edit;
}

// A cell as it is now (field by field: the padding stays zero)
void captureCell(const CGM_MapMaker& m, int x, int y, MapMakerEdit& edit)
{
    edit.x = static_cast<short>(x);
    edit.y = static_cast<short>(y);
    for (int l = 0; l < MAPLAYERS; l++)
        edit.tiles[l] = *g_map->tileAt(x, y, l);
    const MapBlock& block = *g_map->blockat(static_cast<short>(x), static_cast<short>(y));
    edit.block.iType = block.iType;
    std::copy(std::begin(block.iSettings), std::end(block.iSettings), std::begin(edit.block.iSettings));
    edit.block.fHidden = block.fHidden;
    const int item = itemAt(m, x, y);
    edit.itemType = static_cast<short>(item >= 0 ? static_cast<short>(m.items[item].itype) : -1);
    const Warp& warp = *g_map->warp(static_cast<short>(x), static_cast<short>(y));
    edit.warp.direction = warp.direction;
    edit.warp.connection = warp.connection;
    const int hazard = hazardAt(m, x, y);
    edit.tileType = static_cast<short>(g_map->tileType(static_cast<short>(x), static_cast<short>(y)));
    for (short t = 0; t < NUMSPAWNAREATYPES; t++)
        edit.noSpawn[t] = !g_map->spawn(t, static_cast<short>(x), static_cast<short>(y));
    edit.hadHazard = hazard >= 0;
    if (hazard >= 0)
        std::memcpy(&edit.hazard, &m.hazards[hazard], sizeof(MapHazard));
}

void copyPlatform(MapMakerPlatform& to, const MapMakerPlatform& from)
{
    to.tile = from.tile;
    to.x = from.x;
    to.y = from.y;
    to.w = from.w;
    to.kind = from.kind;
    to.way = from.way;
    to.dist = from.dist;
    to.speed = from.speed;
    to.rx = from.rx;
    to.ry = from.ry;
    to.spin = from.spin;
    to.h = from.h;
    to.copied = from.copied;
    std::copy(std::begin(from.cells), std::end(from.cells), std::begin(to.cells));
}

void removePlatform(CGM_MapMaker& m, int k)
{
    if (m.platforms[k].live)
        m.platforms[k].live->kill();    //(the map's update deletes it)
    for (int i = k; i + 1 < m.platformCount; i++)
        m.platforms[i] = m.platforms[i + 1];
    m.platformCount--;
    std::memset(static_cast<void*>(&m.platforms[m.platformCount]), 0, sizeof(MapMakerPlatform));
}

// The cell put back as the edit has it
// The platform a record made (platformKind 1), to take away: where the record's copy of it is (a
// redo's), else where the cell is (an undo's: the platform was made there)
int recordPlatform(const CGM_MapMaker& m, const MapMakerEdit& edit)
{
    const short px = edit.platform.w > 0 ? edit.platform.x : edit.x, py = edit.platform.w > 0 ? edit.platform.y : edit.y;
    for (int k = 0; k < m.platformCount; k++)
        if (m.platforms[k].x == px && m.platforms[k].y == py)
            return k;
    return -1;
}

void restoreCell(CGM_MapMaker& m, const MapMakerEdit& edit)
{
    const short x = edit.x, y = edit.y;
    flashCell(x, y, 2);
    bool tiles = false;
    for (int l = 0; l < MAPLAYERS; l++) {
        TilesetTile* tile = g_map->tileAt(x, y, l);
        if (tile->iID != edit.tiles[l].iID || tile->iCol != edit.tiles[l].iCol || tile->iRow != edit.tiles[l].iRow) {
            *tile = edit.tiles[l];
            tiles = true;
        }
    }
    //(its type as it was: the tiles' or set apart; its no-spawn marks)
    bool spawns = false;
    for (short t = 0; t < NUMSPAWNAREATYPES; t++) {
        if (g_map->spawn(t, x, y) == edit.noSpawn[t]) {
            g_map->setNoSpawn(t, x, y, edit.noSpawn[t]);
            spawns = true;
        }
    }
    if (tiles || spawns || g_map->tileType(x, y) != static_cast<TileType>(edit.tileType)) {
        g_map->setTileType(x, y, static_cast<TileType>(edit.tileType));
        tilesChanged(x, y, true);
    }
    MapBlock* block = g_map->blockat(x, y);
    if (block->iType != edit.block.iType || block->fHidden != edit.block.fHidden
        || !std::equal(std::begin(block->iSettings), std::end(block->iSettings), std::begin(edit.block.iSettings))) {
        block->iType = edit.block.iType;
        block->fHidden = edit.block.fHidden;
        std::copy(std::begin(edit.block.iSettings), std::end(edit.block.iSettings), std::begin(block->iSettings));
        SetMapBlockAt(x, y);
        g_map->refreshSpawnAreas();
    }
    const int item = itemAt(m, x, y);
    const short itemNow = static_cast<short>(item >= 0 ? static_cast<short>(m.items[item].itype) : -1);
    if (itemNow != edit.itemType) {
        if (item >= 0) {
            for (int k = item; k + 1 < m.itemCount; k++)
                m.items[k] = m.items[k + 1];
            m.itemCount--;
            std::memset(static_cast<void*>(&m.items[m.itemCount]), 0, sizeof(MapItem));
            RemoveMapItemObjectsAt(x, y);
        }
        if (edit.itemType >= 0 && m.itemCount < MAXMAPITEMS) {
            MapItem& added = m.items[m.itemCount++];
            added.itype = static_cast<MapItemType>(edit.itemType);
            added.ix = x;
            added.iy = y;
            SpawnMapItem(added);
        }
    }
    Warp* warp = g_map->warp(x, y);
    if (warp->direction != edit.warp.direction || warp->connection != edit.warp.connection) {
        warp->direction = edit.warp.direction;
        warp->connection = edit.warp.connection;
        g_map->recalcWarps();
    }
    int hazard = hazardAt(m, x, y);
    const bool hazardSame = edit.hadHazard ? hazard >= 0 && std::memcmp(&m.hazards[hazard], &edit.hazard, sizeof(MapHazard)) == 0 : hazard < 0;
    if (!hazardSame) {
        if (!edit.hadHazard) {
            for (int k = hazard; k + 1 < m.hazardCount; k++)
                m.hazards[k] = m.hazards[k + 1];
            m.hazardCount--;
            std::memset(static_cast<void*>(&m.hazards[m.hazardCount]), 0, sizeof(MapHazard));
        } else {
            if (hazard < 0 && m.hazardCount < MAXMAPHAZARDS)
                hazard = m.hazardCount++;
            if (hazard >= 0)
                std::memcpy(&m.hazards[hazard], &edit.hazard, sizeof(MapHazard));
        }
        RespawnMapHazards(m.hazards, m.hazardCount);
    }
    if (edit.platformKind == 1) {
        const int k = recordPlatform(m, edit);
        if (k >= 0)
            removePlatform(m, k);
    } else if (edit.platformKind == 2 && m.platformCount < MADE_PLATFORMS) {
        MapMakerPlatform& p = m.platforms[m.platformCount++];
        copyPlatform(p, edit.platform);
        p.live = makePlatform(p);
    }
}

// A builder's last stroke taken back (its edits, the newest first)
bool bulkBit(const MapMakerBulk& bulk, int cell)
{
    return (bulk.changed[cell / 8] >> (cell % 8)) & 1;
}

// A rectangle or fill taken back: its cells as they were
void restoreBulk(CGM_MapMaker& m, const MapMakerBulk& bulk)
{
    bool tiles = false;
    for (int cell = 0; cell < MAP_CELLS; cell++) {
        if (!bulkBit(bulk, cell))
            continue;
        const short x = static_cast<short>(cell % MAPWIDTH), y = static_cast<short>(cell / MAPWIDTH);
        if (bulk.blocks) {
            MapBlock* block = g_map->blockat(x, y);
            MapBlock wanted {};
            wanted.iType = bulk.blockType[cell];
            defaultBlockSettings(wanted, -1);
            block->iType = wanted.iType;
            block->fHidden = false;
            std::copy(std::begin(wanted.iSettings), std::end(wanted.iSettings), std::begin(block->iSettings));
            SetMapBlockAt(x, y);
        } else {
            *g_map->tileAt(x, y, bulk.layer) = bulk.tiles[cell];
            g_map->setTileType(x, y, static_cast<TileType>(bulk.types[cell]));
            tiles = true;
        }
    }
    if (tiles)
        for (short x = 0; x < MAPWIDTH; x++)
            for (short y = 0; y < MAPHEIGHT; y++)
                g_map->UpdateTileGap(x, y);
    g_map->refreshSpawnAreas();
    m.edited = true;
}

// A record put back (its cells as they were), and the other way packed into `back` (what's there
// now, as the record would put it back): an undo's record goes in the redo, a redo's in the history
void applyRecord(CGM_MapMaker& m, const uint8_t* record, sim::vector<uint8_t>& back)
{
    //(its builder and stroke: in its head, not unpacked)
    const short slot = record[3];
    short stroke = 0;
    std::memcpy(&stroke, record + 4, sizeof(stroke));
    if (record[2] == 2) {
        static MapMakerBulk bulk, now;    //(big: not on the stack)
        history::unpackBulk(record, bulk);
        std::memset(static_cast<void*>(&now), 0, sizeof(now));
        now.slot = slot;
        now.stroke = stroke;
        now.layer = bulk.layer;
        now.blocks = bulk.blocks;
        std::copy(std::begin(bulk.changed), std::end(bulk.changed), std::begin(now.changed));
        for (int cell = 0; cell < MAP_CELLS; cell++) {
            if (!bulkBit(bulk, cell))
                continue;
            const short x = static_cast<short>(cell % MAPWIDTH), y = static_cast<short>(cell / MAPWIDTH);
            if (bulk.blocks) {
                now.blockType[cell] = g_map->blockat(x, y)->iType;
            } else {
                now.tiles[cell] = *g_map->tileAt(x, y, bulk.layer);
                now.types[cell] = static_cast<uint8_t>(g_map->tileType(x, y));
            }
        }
        history::packBulk(back, now);
        restoreBulk(m, bulk);
        return;
    }
    MapMakerEdit edit, now;
    history::unpackEdit(record, edit);
    std::memset(static_cast<void*>(&now), 0, sizeof(now));
    now.slot = slot;
    now.stroke = stroke;
    if (edit.x < 0) {
        captureLevel(m, now);
        history::packEdit(back, now);
        restoreLevel(m, edit);
        return;
    }
    captureCell(m, edit.x, edit.y, now);
    //(a platform it takes away: made again the other way; one it makes: taken away the other way)
    if (edit.platformKind == 1) {
        const int k = recordPlatform(m, edit);
        if (k >= 0) {
            now.platformKind = 2;
            copyPlatform(now.platform, m.platforms[k]);
        }
    } else if (edit.platformKind == 2) {
        now.platformKind = 1;
        copyPlatform(now.platform, edit.platform);
    }
    history::packEdit(back, now);
    restoreCell(m, edit);
}

// The records past MAP_MAKER_HISTORY_BYTES dropped, the oldest first
void trimRecords(sim::vector<uint8_t>& records)
{
    size_t drop = 0;
    while (records.size() - drop > MAP_MAKER_HISTORY_BYTES)
        drop += history::sizeAt(records, drop);
    if (drop > 0)
        records.erase(records.begin(), records.begin() + static_cast<std::ptrdiff_t>(drop));
}

// A builder's newest stroke in `records`: false if it has none
bool newestStroke(const sim::vector<uint8_t>& records, int slot, short& stroke)
{
    for (size_t at = records.size(); at > 0;) {
        const size_t start = at - history::sizeAt(records, at - history::TAIL);
        if (records[start + 3] == static_cast<uint8_t>(slot)) {
            std::memcpy(&stroke, &records[start + 4], sizeof(stroke));
            return true;
        }
        at = start;
    }
    return false;
}

// A builder's newest stroke in `from` put back, its records the newest first, each the other way into
// `back` (an undo: from the history into the redo; a redo: the other way)
void takeBack(CGM_MapMaker& m, int slot, sim::vector<uint8_t>& from, sim::vector<uint8_t>& back)
{
    short stroke = 0;
    if (!newestStroke(from, slot, stroke))
        return;
    for (size_t at = from.size(); at > 0;) {
        const size_t start = at - history::sizeAt(from, at - history::TAIL);
        short recordStroke = 0;
        std::memcpy(&recordStroke, &from[start + 4], sizeof(recordStroke));
        if (from[start + 3] == static_cast<uint8_t>(slot) && recordStroke == stroke) {
            applyRecord(m, &from[start], back);
            from.erase(from.begin() + static_cast<std::ptrdiff_t>(start), from.begin() + static_cast<std::ptrdiff_t>(at));
        }
        at = start;
    }
    trimRecords(back);
    m.edited = true;
}

// A builder's redo dropped (it changed the map: what it undid can't come back over it)
void dropRedo(CGM_MapMaker& m, int slot)
{
    sim::vector<uint8_t>& r = m.redo;
    for (size_t at = 0; at < r.size();) {
        const size_t n = history::sizeAt(r, at);
        if (r[at + 3] == static_cast<uint8_t>(slot))
            r.erase(r.begin() + static_cast<std::ptrdiff_t>(at), r.begin() + static_cast<std::ptrdiff_t>(at + n));
        else
            at += n;
    }
}

// A builder's newest stroke taken back (in the history, as far back as it goes); kept to redo
void undo(CGM_MapMaker& m, int slot)
{
    commitStaged(m);
    takeBack(m, slot, m.history, m.redo);
}

// What a builder's last undo took back, done again (back in the history, to undo again)
void redo(CGM_MapMaker& m, int slot)
{
    commitStaged(m);
    takeBack(m, slot, m.redo, m.history);
}

// The map cleared (the host's, from the pause menu: Mario Maker's reset rocket): everything placed goes,
// tiles, blocks, items, hazards, platforms, warps, types and no-spawn marks (not the background, the
// music, the weather); one stroke, so an undo brings it all back
void clearMap(CGM_MapMaker& m, int slot, short stroke)
{
    //(the platforms: each one's taken away, to be made again by the undo)
    while (m.platformCount > 0) {
        const int k = m.platformCount - 1;
        MapMakerEdit& edit = pushEdit(m, slot, stroke);
        captureCell(m, m.platforms[k].x, m.platforms[k].y, edit);
        edit.platformKind = 2;
        copyPlatform(edit.platform, m.platforms[k]);
        removePlatform(m, k);
    }
    MapMakerBuilder eraser {};
    eraser.brush = BrushTile;
    for (short y = 0; y < MAPHEIGHT; y++) {
        for (short x = 0; x < MAPWIDTH; x++) {
            bool any = g_map->blockat(x, y)->iType != -1 || itemAt(m, x, y) >= 0 || hazardAt(m, x, y) >= 0 ||
                       g_map->warp(x, y)->connection != -1 || typeSetApart(x, y);
            for (int l = 0; l < MAPLAYERS && !any; l++)
                any = g_map->tileAt(x, y, l)->iID != TILESETNONE;
            for (short t = 0; t < NUMSPAWNAREATYPES && !any; t++)
                any = !g_map->spawn(t, x, y);
            if (!any)
                continue;
            MapMakerEdit& edit = pushEdit(m, slot, stroke);
            captureCell(m, x, y, edit);
            flashCell(x, y, 1);
            //(what's there, a thing at a time, as B takes them; then its type and spawn marks)
            eraser.cx = x;
            eraser.cy = y;
            for (int k = 0; k < 12; k++)
                erase(m, eraser);
            if (typeSetApart(x, y)) {
                g_map->setTileType(x, y, tilesType(x, y));
                tilesChanged(x, y, true);
            }
            bool spawns = false;
            for (short t = 0; t < NUMSPAWNAREATYPES; t++) {
                if (!g_map->spawn(t, x, y)) {
                    g_map->setNoSpawn(t, x, y, false);
                    spawns = true;
                }
            }
            if (spawns)
                g_map->refreshSpawnAreas();
        }
    }
    m.edited = true;
}

// A new rectangle or fill staged (the staged ones packed first when they're all used), zeroed
MapMakerBulk& pushBulk(CGM_MapMaker& m, int slot, short stroke, short layer, bool blocks)
{
    if (m.bulkCount == MAP_MAKER_BULK)
        commitStaged(m);
    MapMakerBulk& bulk = m.bulks[m.bulkCount++];
    std::memset(static_cast<void*>(&bulk), 0, sizeof(bulk));
    bulk.slot = static_cast<short>(slot);
    bulk.stroke = stroke;
    bulk.layer = layer;
    bulk.blocks = blocks;
    return bulk;
}

// Cells (`cells`: x + y * MAPWIDTH, `n` of them) painted with the brush's tile (or block) or erased, on
// the brush's layer; one undo takes them all back
void paintCells(CGM_MapMaker& m, const MapMakerBuilder& b, int slot, const short* cells, int n, bool erase)
{
    const bool blocks = b.brush == BrushBlock;
    MapMakerBulk* bulk = nullptr;
    bool tiles = false;
    for (int k = 0; k < n; k++) {
        const int cell = cells[k];
        const short x = static_cast<short>(cell % MAPWIDTH), y = static_cast<short>(cell / MAPWIDTH);
        if (blocks) {
            MapBlock* block = g_map->blockat(x, y);
            const short type = erase ? static_cast<short>(-1) : b.block;
            if (block->iType == type && !block->fHidden)
                continue;
            if (!bulk)
                bulk = &pushBulk(m, slot, b.stroke, b.layer, true);
            bulk->blockType[cell] = block->iType;
            bulk->changed[cell / 8] = static_cast<uint8_t>(bulk->changed[cell / 8] | (1 << (cell % 8)));
            MapBlock wanted {};
            wanted.iType = type;
            defaultBlockSettings(wanted, b.contents, b.mix);
            block->iType = type;
            block->fHidden = false;
            std::copy(std::begin(wanted.iSettings), std::end(wanted.iSettings), std::begin(block->iSettings));
            SetMapBlockAt(x, y);
        } else {
            TilesetTile* tile = g_map->tileAt(x, y, b.layer);
            const TilesetTile want = erase ? TilesetTile {TILESETNONE, 0, 0} : b.tile;
            if (tile->iID == want.iID && tile->iCol == want.iCol && tile->iRow == want.iRow)
                continue;
            if (!bulk)
                bulk = &pushBulk(m, slot, b.stroke, b.layer, false);
            bulk->tiles[cell] = *tile;
            bulk->types[cell] = static_cast<uint8_t>(g_map->tileType(x, y));
            bulk->changed[cell / 8] = static_cast<uint8_t>(bulk->changed[cell / 8] | (1 << (cell % 8)));
            const bool keep = typeSetApart(x, y);
            *tile = want;
            if (!keep)
                g_map->setTileType(x, y, tilesType(x, y));
            tiles = true;
        }
    }
    if (!bulk)
        return;
    if (tiles)
        for (short x = 0; x < MAPWIDTH; x++)
            for (short y = 0; y < MAPHEIGHT; y++)
                g_map->UpdateTileGap(x, y);
    g_map->refreshSpawnAreas();
    m.edited = true;
}

// Copy: the rectangle from the anchor to the cursor (from its top left, CLIP_W by CLIP_H at most), its
// layers' tiles and its blocks
void copyRectangle(MapMakerBuilder& b)
{
    const int x0 = std::min(b.ax, b.cx), y0 = std::min(b.ay, b.cy);
    b.clipW = static_cast<short>(std::min(std::abs(b.ax - b.cx) + 1, CLIP_W));
    b.clipH = static_cast<short>(std::min(std::abs(b.ay - b.cy) + 1, CLIP_H));
    for (int i = 0; i < b.clipW * b.clipH; i++) {
        const short x = static_cast<short>(x0 + i % b.clipW), y = static_cast<short>(y0 + i / b.clipW);
        for (short l = 0; l < MAPLAYERS; l++)
            b.clipTiles[l][i] = *g_map->tileAt(x, y, l);
        b.clipBlocks[i] = g_map->blockat(x, y)->iType;
    }
}

// Paste: what was copied, its top left at the cursor (its empty tiles leave the map's; its blocks set);
// a bulk a layer (and one for the blocks), one stroke: one undo
void pasteClip(CGM_MapMaker& m, const MapMakerBuilder& b, int slot)
{
    bool tiles = false, any = false;
    for (short l = 0; l < MAPLAYERS; l++) {
        MapMakerBulk* bulk = nullptr;
        for (int i = 0; i < b.clipW * b.clipH; i++) {
            const int x = b.cx + i % b.clipW, y = b.cy + i / b.clipW;
            const TilesetTile want = b.clipTiles[l][i];
            if (x >= MAPWIDTH || y >= MAPHEIGHT || want.iID == TILESETNONE)
                continue;
            TilesetTile* tile = g_map->tileAt(static_cast<short>(x), static_cast<short>(y), l);
            if (tile->iID == want.iID && tile->iCol == want.iCol && tile->iRow == want.iRow)
                continue;
            if (!bulk)
                bulk = &pushBulk(m, slot, b.stroke, l, false);
            const int cell = x + y * MAPWIDTH;
            bulk->tiles[cell] = *tile;
            bulk->types[cell] = static_cast<uint8_t>(g_map->tileType(static_cast<short>(x), static_cast<short>(y)));
            bulk->changed[cell / 8] = static_cast<uint8_t>(bulk->changed[cell / 8] | (1 << (cell % 8)));
            const bool keep = typeSetApart(x, y);
            *tile = want;
            if (!keep)
                g_map->setTileType(static_cast<short>(x), static_cast<short>(y), tilesType(x, y));
            tiles = any = true;
        }
    }
    MapMakerBulk* blocks = nullptr;
    for (int i = 0; i < b.clipW * b.clipH; i++) {
        const int x = b.cx + i % b.clipW, y = b.cy + i / b.clipW;
        const short type = b.clipBlocks[i];
        if (x >= MAPWIDTH || y >= MAPHEIGHT || type < 0)
            continue;
        MapBlock* block = g_map->blockat(static_cast<short>(x), static_cast<short>(y));
        if (block->iType == type)
            continue;
        if (!blocks)
            blocks = &pushBulk(m, slot, b.stroke, b.layer, true);
        const int cell = x + y * MAPWIDTH;
        blocks->blockType[cell] = block->iType;
        blocks->changed[cell / 8] = static_cast<uint8_t>(blocks->changed[cell / 8] | (1 << (cell % 8)));
        MapBlock wanted {};
        wanted.iType = type;
        defaultBlockSettings(wanted, -1);
        block->iType = type;
        block->fHidden = false;
        std::copy(std::begin(wanted.iSettings), std::end(wanted.iSettings), std::begin(block->iSettings));
        SetMapBlockAt(static_cast<short>(x), static_cast<short>(y));
        any = true;
    }
    if (!any)
        return;
    if (tiles)
        for (short x = 0; x < MAPWIDTH; x++)
            for (short y = 0; y < MAPHEIGHT; y++)
                g_map->UpdateTileGap(x, y);
    g_map->refreshSpawnAreas();
    m.edited = true;
}

// The rectangle from the anchor to the cursor
void paintRectangle(CGM_MapMaker& m, const MapMakerBuilder& b, int slot)
{
    short cells[MAP_CELLS];
    int n = 0;
    for (int y = std::min(b.ay, b.cy); y <= std::max(b.ay, b.cy); y++)
        for (int x = std::min(b.ax, b.cx); x <= std::max(b.ax, b.cx); x++)
            cells[n++] = static_cast<short>(x + y * MAPWIDTH);
    paintCells(m, b, slot, cells, n, b.anchorErase);
}

// The cells around the cursor's with its tile (on the brush's layer, side by side), filled with the
// brush's tile or erased
void fillAround(CGM_MapMaker& m, const MapMakerBuilder& b, int slot, bool erase)
{
    const TilesetTile start = *g_map->tileAt(b.cx, b.cy, b.layer);
    auto same = [&](int x, int y) {
        const TilesetTile* t = g_map->tileAt(x, y, b.layer);
        return t->iID == start.iID && t->iCol == start.iCol && t->iRow == start.iRow;
    };
    bool seen[MAP_CELLS] {};
    short cells[MAP_CELLS];
    short stack[MAP_CELLS];
    int n = 0, top = 0;
    stack[top++] = static_cast<short>(b.cx + b.cy * MAPWIDTH);
    seen[stack[0]] = true;
    while (top > 0) {
        const short cell = stack[--top];
        cells[n++] = cell;
        const int x = cell % MAPWIDTH, y = cell / MAPWIDTH;
        const int nx[4] = {x - 1, x + 1, x, x}, ny[4] = {y, y, y - 1, y + 1};
        for (int k = 0; k < 4; k++) {
            if (nx[k] < 0 || nx[k] >= MAPWIDTH || ny[k] < 0 || ny[k] >= MAPHEIGHT)
                continue;
            const short next = static_cast<short>(nx[k] + ny[k] * MAPWIDTH);
            if (!seen[next] && same(nx[k], ny[k])) {
                seen[next] = true;
                stack[top++] = next;
            }
        }
    }
    paintCells(m, b, slot, cells, n, erase);
}

// A builder's paint or erase at its cursor, kept to undo when it changed something
void editCell(CGM_MapMaker& m, MapMakerBuilder& b, int slot, bool painting)
{
    MapMakerEdit before;
    std::memset(static_cast<void*>(&before), 0, sizeof(before));
    captureCell(m, b.cx, b.cy, before);
    const int platformBefore = platformAt(m, b.cx, b.cy);
    MapMakerPlatform taken;
    std::memset(static_cast<void*>(&taken), 0, sizeof(taken));
    if (platformBefore >= 0)
        copyPlatform(taken, m.platforms[platformBefore]);
    const short platforms = m.platformCount;

    MapMakerEdit level;
    std::memset(static_cast<void*>(&level), 0, sizeof(level));
    captureLevel(m, level);

    const bool wasEdited = m.edited;
    m.edited = false;
    if (painting)
        paint(m, b);
    else
        erase(m, b);
    const bool changed = m.edited;
    m.edited = wasEdited || changed;
    if (!changed)
        return;

    MapMakerEdit after;
    std::memset(static_cast<void*>(&after), 0, sizeof(after));
    captureLevel(m, after);
    if (std::memcmp(&level, &after, sizeof(level)) != 0) {
        MapMakerEdit& was = pushEdit(m, slot, b.stroke);
        level.slot = was.slot;
        level.stroke = was.stroke;
        std::memcpy(static_cast<void*>(&was), &level, sizeof(level));
    }

    MapMakerEdit& edit = pushEdit(m, slot, b.stroke);
    before.slot = edit.slot;
    before.stroke = edit.stroke;
    std::memcpy(static_cast<void*>(&edit), &before, sizeof(before));    //(the padding too: zero)
    if (m.platformCount > platforms) {
        edit.platformKind = 1;
    } else if (m.platformCount < platforms) {
        edit.platformKind = 2;
        copyPlatform(edit.platform, taken);
    }
}

void openPalette(MapMakerBuilder& b)
{
    b.palette = true;
    b.adjusting = false;
    if (b.brush == BrushType || b.brush == BrushSpawn) {
        b.page = pageOf(b.brush == BrushType ? PageTypes : PageSpawns);
        b.px = b.brush == BrushType ? b.typeBrush : b.spawnBrush;
        b.py = b.scrollX = b.scrollY = 0;
        return;
    }
    //(on the brush: its tileset and tile, the blocks and the block, the items and the item)
    if (b.brush == BrushHazard) {
        b.page = pageOf(PageHazards);
        b.px = b.hazard;
        b.py = 0;
    } else if (b.brush == BrushPlatform) {
        b.page = pageOf(PagePlatforms);
        b.px = b.platformKind;
        b.py = 0;
    } else if (b.brush == BrushWarp) {
        b.page = pageOf(PageWarps);
        b.px = b.warpConn;
        b.py = b.warpDir;
    } else if (b.brush == BrushItem) {
        b.page = pageOf(PageItems);
        b.px = b.item;
        b.py = 0;
    } else if (b.brush == BrushTile && b.tile.iID == TILESETANIMATED) {
        b.page = pageOf(PageAnimated);
        b.px = b.tile.iRow;
        b.py = b.tile.iCol;
    } else if (b.brush == BrushModeObject) {
        b.page = pageOf(PageModeObjects);
        b.px = static_cast<short>(b.modeObject % 8);
        b.py = static_cast<short>(b.modeObject >= 8 ? 1 : 0);
    } else if (b.brush == BrushBlock || b.tile.iID < 0) {
        b.page = pageOf(PageBlocks);
        b.px = b.py = 0;
        if (b.brush == BrushBlock)
            cellOfBlock(b.block, b.blockOn, b.px, b.py);
    } else {
        b.page = b.tile.iID;
        b.px = b.tile.iCol;
        b.py = b.tile.iRow;
    }
    b.scrollX = static_cast<short>(std::max(0, b.px - MAPWIDTH / 2));
    b.scrollY = static_cast<short>(std::max(0, b.py - 1));
}

// One tick of a builder, from its slot's byte (and the previous tick's: what was just pressed)
void builderTick(CGM_MapMaker& m, MapMakerBuilder& b, uint8_t byte, uint8_t prev)
{
    const int slot = static_cast<int>(&b - m.builders);
    //The undo button: the builder's last stroke taken back (in the palette too; a setting being changed
    //stays so)
    if (byte == B_UNDO) {
        if (prev != B_UNDO)
            undo(m, slot);
        return;
    }
    //The mouse's jump: the cursor to the mouse's column or row, at once (on the map)
    if (jumpByte(byte)) {
        const int jump = jumpOf(byte);
        if (!b.palette && byte != prev) {
            if (jump >= JUMP_LAYER_AT) {
                b.layer = static_cast<short>(jump - JUMP_LAYER_AT);
            } else if (jump >= JUMP_TOOL_AT) {
                b.tool = static_cast<short>(jump - JUMP_TOOL_AT);
                b.anchoring = false;
            }
        }
        if (!b.palette && jump < JUMP_TOOL_AT) {
            if (jump < JUMP_ROWS_AT)
                b.cx = static_cast<short>(jump);
            else
                b.cy = static_cast<short>(jump - JUMP_ROWS_AT);
        }
        return;
    }
    //The mouse's: a tab; a step, with A or B held (then read as the keys' A and B)
    const bool mouse = mouseCommand(byte);
    if (mouse && (byte >> 2) >= MOUSE_TAB && (byte >> 2) < CMD_PICK) {
        if (b.palette && !b.adjusting)
            openTab(b, (byte >> 2) - MOUSE_TAB);
        return;
    }
    //(the eyedropper, the recent brushes: on the map, as it's pressed)
    if (mouse && (byte >> 2) >= CMD_PICK) {
        if ((byte >> 2) == CMD_REDO) {
            if (byte != prev)
                redo(m, slot);
        } else if (!b.palette && byte != prev) {
            if ((byte >> 2) == CMD_TOOL) {
                //(pencil, rectangle, fill, round; from copy or paste: the pencil)
                b.tool = static_cast<short>(b.tool >= 2 ? 0 : b.tool + 1);
                b.anchoring = false;
            } else if ((byte >> 2) == CMD_PICK) {
                pickBrush(m, b);
            } else if ((byte >> 2) == CMD_GRAB) {
                //(pick up, as Mario Maker's: the brush of what's there, and it's taken off the map (one
                //stroke: undone, back); painted, it's put down there)
                if (pickBrush(m, b)) {
                    b.stroke++;
                    editCell(m, b, slot, false);
                }
            }
            else if ((byte >> 2) == CMD_RECENT_NEXT || (byte >> 2) == CMD_RECENT_PREV)
                stepRecent(b, (byte >> 2) == CMD_RECENT_NEXT ? 1 : -1);
        }
        return;
    }
    int mdx = 0, mdy = 0;
    if (mouse) {
        const int q = (byte >> 2) - MOUSE_STEP;
        mdx = q % 3 - 1;
        mdy = (q / 3) % 3 - 1;
        byte = mouseButtons(byte);
    }
    prev = mouseButtons(prev);
    auto pressed = [&](uint8_t bit) { return (byte & bit) && !(prev & bit); };
    const bool held = byte & (B_LEFT | B_RIGHT | B_UP | B_DOWN);
    b.holdFrames = held ? static_cast<short>(std::min(b.holdFrames + 1, 1000)) : 0;
    //(held: again after a moment, every 3 ticks; held longer, faster: every 2, then every tick)
    const int every = b.holdFrames > 90 ? 1 : b.holdFrames > 45 ? 2 : 3;
    auto stepped = [&](uint8_t bit) { return pressed(bit) || ((byte & bit) && b.holdFrames > 14 && b.holdFrames % every == 0); };

    if (b.palette) {
        int w = 1, h = 1;
        pageSize(b, w, h);
        //(the hazards' and platforms' settings, rows under the types: A, then left/right, then A)
        const bool settings = (onHazardsPage(b) || onPlatformsPage(b)) && b.py > 0;
        if (b.adjusting) {
            const bool hazards = onHazardsPage(b);
            const int type = b.px % (hazards ? HAZARD_TYPES : PLATFORM_KINDS);
            const Setting& setting = hazards ? HAZARD_SETTING[type][b.py - 1] : PLATFORM_SETTING[type][b.py - 1];
            short& value = hazards ? b.hazardSet[type][b.py - 1] : b.platformSet[type][b.py - 1];
            if (stepped(B_LEFT))
                value = stepSetting(setting, value, -1);
            if (stepped(B_RIGHT))
                value = stepSetting(setting, value, 1);
            if (pressed(B_PAINT) || pressed(B_ERASE))
                b.adjusting = false;
            return;
        }
        if (mouse)
            mouseMove(b, mdx, mdy);
        if (stepped(B_LEFT) && !settings)
            b.px = static_cast<short>((b.px + w - 1) % w);
        if (stepped(B_RIGHT) && !settings)
            b.px = static_cast<short>((b.px + 1) % w);
        if (stepped(B_UP))
            b.py = static_cast<short>((b.py + h - 1) % h);
        if (stepped(B_DOWN))
            b.py = static_cast<short>((b.py + 1) % h);
        if (onContentsPage(b) || onPage(b, PageBlocks) || onModeObjectsPage(b)) {
            pageSize(b, w, h);
            b.px = static_cast<short>(std::min<int>(b.px, w - 1));
        }
        //(Y on the Blocks page: the blocks hidden, or not)
        if (pressed(B_LAYER) && onPage(b, PageBlocks))
            b.blockHidden = !b.blockHidden;
        b.scrollX = static_cast<short>(std::clamp<int>(b.scrollX, std::max(0, b.px - MAPWIDTH + 1), b.px));
        b.scrollY = static_cast<short>(std::clamp<int>(b.scrollY, std::max(0, b.py - STRIP_ROWS + 1), b.py));
        //X: the next page (the tilesets, the blocks, the items); A takes; B goes back
        //X: the next tab (into the tiles: the brush's tileset); Y on the tiles: the next tileset
        const int tilesets = static_cast<int>(tilesetCount());
        if (pressed(B_PALETTE)) {
            openTab(b, (tabOfPage(b.page) + 1) % CYCLE_TABS);
        } else if (pressed(B_LAYER) && b.page < tilesets && tilesets > 0) {
            b.page = static_cast<short>((b.page + 1) % tilesets);
            b.px = b.py = b.scrollX = b.scrollY = 0;
        }
        if (pressed(B_PAINT) && settings) {
            //(changing a setting: the brush is that hazard or platform, the palette stays)
            b.adjusting = true;
            if (onHazardsPage(b)) {
                b.brush = BrushHazard;
                b.hazard = b.px;
            } else {
                b.brush = BrushPlatform;
                b.platformKind = b.px;
            }
        } else if (pressed(B_PAINT) && onContentsPage(b) && b.py == 1) {
            //(a powerup in the mix or out of it: one alone is that one; the brush a ? block of it)
            const short powerup = POWERUP_ORDER[b.px % NUM_POWERUPS];
            b.mix ^= 1u << powerup;
            b.brush = BrushBlock;
            b.block = MapBlock_Powerup;
            int count = 0, only = -1;
            for (int k = 0; k < NUM_POWERUPS; k++) {
                if ((b.mix >> k) & 1) {
                    count++;
                    only = k;
                }
            }
            b.contents = static_cast<short>(count == 0 ? -1 : count == 1 ? only : -2);
        } else if (pressed(B_PAINT) && onModeObjectsPage(b)) {
            b.brush = BrushModeObject;
            b.modeObject = static_cast<short>(b.py == 0 ? b.px : 8 + b.px);
            b.palette = false;
        } else if (pressed(B_PAINT) && onWeatherPage(b)) {
            //(the weather of a layer: on or off, at once; it can be undone)
            MapMakerEdit& edit = pushEdit(m, slot, ++b.stroke);
            captureLevel(m, edit);
            m.eyecandy[b.py % 3] = static_cast<short>(m.eyecandy[b.py % 3] ^ (1 << (b.px % WEATHERS)));
            for (int k = 0; k < 3; k++)
                g_map->eyecandy[k] = m.eyecandy[k];    //(the rain's steps read it in play)
            m.edited = true;
        } else if (pressed(B_PAINT) && onAnimatedPage(b)) {
            b.brush = BrushTile;
            b.tile = TilesetTile {TILESETANIMATED, b.py, b.px};    //(its row, its column: the animations' order)
            b.palette = false;
        } else if (pressed(B_PAINT) && (onTypesPage(b) || onSpawnsPage(b))) {
            b.brush = onTypesPage(b) ? BrushType : BrushSpawn;
            (onTypesPage(b) ? b.typeBrush : b.spawnBrush) = b.px;
            b.palette = false;
        } else if (pressed(B_PAINT) && onToolsPage(b)) {
            b.tool = b.px;
            b.anchoring = false;
            b.palette = false;
        } else if (pressed(B_PAINT)) {
            if (onBackgroundsPage(b) || onMusicPage(b)) {
                //(the level's background and music: not a brush; the choice can be undone)
                MapMakerEdit& edit = pushEdit(m, slot, ++b.stroke);
                captureLevel(m, edit);
                if (onBackgroundsPage(b))
                    m.background = b.px;
                else
                    m.music = b.px;
                m.edited = true;
            } else if (onBlocksPage(b)) {
                b.brush = BrushBlock;
                b.block = blockOfCell(b.px, b.py, b.blockOn);
                b.contents = -1;
            } else if (onHazardsPage(b)) {
                b.brush = BrushHazard;
                b.hazard = b.px;
            } else if (onPlatformsPage(b)) {
                b.brush = BrushPlatform;
                b.platformKind = b.px;
            } else if (onWarpsPage(b)) {
                b.brush = BrushWarp;
                b.warpConn = b.px;
                b.warpDir = b.py;
            } else if (onContentsPage(b)) {
                //(an item set: the mix forgotten)
                b.brush = BrushBlock;
                b.block = MapBlock_Powerup;    //(a ? block)
                b.contents = static_cast<short>(b.px == 0 ? -1 : -10 - ITEM_SETS[b.px - 1]);
                b.mix = 0;
            } else if (onItemsPage(b)) {
                b.brush = BrushItem;
                b.item = b.px;
            } else {
                b.brush = BrushTile;
                b.tile.iID = b.page;
                b.tile.iCol = b.px;
                b.tile.iRow = b.py;
            }
            b.palette = false;
        } else if (pressed(B_ERASE)) {
            b.palette = false;
        }
        return;
    }
    if (mouse)
        mouseMove(b, mdx, mdy);
    if (stepped(B_LEFT))
        b.cx = static_cast<short>((b.cx + MAPWIDTH - 1) % MAPWIDTH);
    if (stepped(B_RIGHT))
        b.cx = static_cast<short>((b.cx + 1) % MAPWIDTH);
    if (stepped(B_UP))
        b.cy = static_cast<short>((b.cy + MAPHEIGHT - 1) % MAPHEIGHT);
    if (stepped(B_DOWN))
        b.cy = static_cast<short>((b.cy + 1) % MAPHEIGHT);
    //A paints, B erases: held, along the way the cursor goes (a stroke: an undo takes it back whole). The
    //rectangle (tiles, blocks): from where A or B went down to where it comes up; the fill (tiles): at once
    if (pressed(B_PAINT) || pressed(B_ERASE))
        b.stroke++;
    const bool shapes = b.brush == BrushTile || b.brush == BrushBlock;
    if (b.anchoring) {
        if (!(byte & (b.anchorErase ? B_ERASE : B_PAINT))) {
            if (b.tool == ToolCopy)
                copyRectangle(b);
            else
                paintRectangle(m, b, slot);
            b.anchoring = false;
        }
    } else if (b.tool == ToolCopy && pressed(B_PAINT)) {
        b.anchoring = true;
        b.anchorErase = false;
        b.ax = b.cx;
        b.ay = b.cy;
    } else if (b.tool == ToolPaste && pressed(B_PAINT)) {
        if (b.clipW > 0)
            pasteClip(m, b, slot);
    } else if (b.tool >= 3) {
        //(copy and paste: the press, not the hold)
    } else if (b.tool == ToolRectangle && shapes && (pressed(B_PAINT) || pressed(B_ERASE))) {
        b.anchoring = true;
        b.anchorErase = !pressed(B_PAINT);
        b.ax = b.cx;
        b.ay = b.cy;
    } else if (b.tool == ToolFill && b.brush == BrushTile && (pressed(B_PAINT) || pressed(B_ERASE))) {
        fillAround(m, b, slot, !pressed(B_PAINT));
    } else if (b.tool != ToolPencil && shapes) {
        //(the rectangle's and the fill's: the press, not the hold)
    } else if (byte & B_PAINT) {
        editCell(m, b, slot, true);
    } else if (byte & B_ERASE) {
        editCell(m, b, slot, false);
    }
    if (pressed(B_PALETTE))
        openPalette(b);
    //Y: the layer the tiles go on (1, 2 behind the players; 3, 4 in front of them)
    if (pressed(B_LAYER))
        b.layer = static_cast<short>((b.layer + 1) % MAPLAYERS);
}

// Building starts (the cursor where the character is, if it's in play) or ends (`atCursor`: the
// character spawns where the cursor is, else where the map lets it)
void setBuilding(CGM_MapMaker& m, int slot, bool on, bool atCursor)
{
    CPlayer* player = GetPlayerFromGlobalID(slot);
    if (!player || player->isEditing() == on)
        return;
    MapMakerBuilder& b = m.builders[slot];
    if (on) {
        if (player->isready()) {
            b.cx = static_cast<short>(std::clamp((player->leftX() + HALFPW) / TILESIZE, 0, MAPWIDTH - 1));
            b.cy = static_cast<short>(std::clamp((player->topY() + HALFPH) / TILESIZE, 0, MAPHEIGHT - 1));
        }
        player->beginEditing();
        b.palette = false;
        b.adjusting = false;
    } else if (atCursor) {
        //(standing on the cell's floor, in the middle of it)
        player->endEditing(static_cast<short>(b.cx * TILESIZE + TILESIZE / 2 - HALFPW), static_cast<short>(b.cy * TILESIZE + TILESIZE - PH));
    } else {
        player->endEditing();
    }
}

} // namespace mapmaker
