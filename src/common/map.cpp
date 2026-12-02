#include "map.h"
#include "LoadLog.h"

#include "IO_Block.h"
#include "GameValues.h"
#include "GlobalConstants.h"
#include "Game.h"
#include "FileIO.h"
#include "FileList.h"
#include "movingplatform.h"
#include "path.h"
#include "RandomNumberGenerator.h"
#include "Resimulation.h"
#include "ResourceManager.h"
#include "TilesetManager.h"
#include "Version.h"
#include "map/MapReader.h"

#include <SDL3_image/SDL_image.h>

#include <cmath>
#include <iostream>
using std::cout;
using std::endl;

#if defined(__APPLE__)
#include <sys/stat.h>
#endif

short g_iCurrentDrawIndex = 0;

uint32_t CMap::tilesHash(int part) const
{
    //(FNV-1a over the fields, not the structs' bytes: their padding isn't the map's)
    uint32_t h = 2166136261u;
    auto mix = [&h](int v) {
        h = (h ^ static_cast<uint32_t>(v & 0xffff)) * 16777619u;
    };
    for (short x = 0; x < MAPWIDTH; x++) {
        for (short y = 0; y < MAPHEIGHT; y++) {
            if (part == 0 || part == 1) {
                for (short layer = 0; layer < MAPLAYERS; layer++) {
                    const TilesetTile& tile = mapdata[x][y][layer];
                    mix(tile.iID);
                    mix(tile.iCol);
                    mix(tile.iRow);
                }
            }
            if (part == 0 || part == 2)
                mix(static_cast<int>(mapdatatop[x][y]));
            if (part == 0 || part == 3) {
                //(the settings a map file keeps: a ? or view block's, a switch block's state; the other
                //blocks' are whatever the last map left, unused)
                const MapBlock& block = objectdata[x][y];
                mix(block.iType);
                if (block.iType == MapBlock_Powerup || block.iType == MapBlock_View) {
                    for (short setting : block.iSettings)
                        mix(setting);
                } else if (block.iType >= MapBlock_SwitchBlockRed && block.iType <= MapBlock_SwitchBlockBlue) {
                    mix(block.iSettings[0]);
                }
                mix(block.fHidden ? 1 : 0);
            }
        }
    }
    return h;
}

int CMap::busyScore() const
{
    bool tilesets[256] = {};
    int distinct = 0;
    for (int x = 0; x < MAPWIDTH; x++) {
        for (int y = 0; y < MAPHEIGHT; y++) {
            for (int l = 0; l < MAPLAYERS; l++) {
                const int id = mapdata[x][y][l].iID;
                if (id >= 0 && id < 256 && !tilesets[id]) {
                    tilesets[id] = true;
                    distinct++;
                }
            }
        }
    }
    return 15 * static_cast<int>(platforms.size()) + 10 * static_cast<int>(maphazards.size()) +
           3 * static_cast<int>(mapitems.size()) + static_cast<int>(animatedtiles.size()) + 20 * distinct +
           2 * numwarpexits;
}

CMap::CMap()
    : warpexits()
    , tilebltrect()
    , bltrect()
    , drawareas()
    , iSwitches()
    , racegoallocations()
    , flagbaselocations()
{
    mapitems.reserve(MAXMAPITEMS);
    maphazards.reserve(MAXMAPHAZARDS);
}

CMap::~CMap()
{}

//With the new 32x30 tile set, we need to convert old maps to use the
//correct indexes into the tile set

void CMap::clearMap()
{
    int i, j, k;

    for (j = 0; j < MAPHEIGHT; j++) {
        for (i = 0; i < MAPWIDTH; i++) {
            for (k = 0; k < MAPLAYERS; k++) {
                //reset tile
                mapdata[i][j][k].iID = TILESETNONE;  //no tile selected
            }

            mapdatatop[i][j] = TileType::NonSolid;

            objectdata[i][j].iType = -1;
            warpdata[i][j].direction = WARP_UNDEFINED;
            warpdata[i][j].connection = -1;

            for (short iSpawn = 0; iSpawn < NUMSPAWNAREATYPES; iSpawn++)
                nospawn[iSpawn][i][j] = false;
        }
    }

    eyecandy[0] = 0;
    eyecandy[1] = 0;
    eyecandy[2] = 0;

    mapitems.clear();
    maphazards.clear();
    numwarpexits = 0;

    for (short iSwitch = 0; iSwitch < 4; iSwitch++)
        iSwitches[iSwitch] = 0;

    bltrect.w = TILESIZE;
    bltrect.h = TILESIZE;
}

void CMap::clearPlatforms()
{
    for (short iLayer = 0; iLayer < 5; iLayer++)
        platformdrawlayer[iLayer].clear();

    for (MovingPlatform* platform : platforms)
        delete platform;

    platforms.clear();

    auto iter = tempPlatforms.begin(), lim = tempPlatforms.end();

    while (iter != lim) {
        delete (*iter);
        ++iter;
    }

    tempPlatforms.clear();
}

void CMap::ClearAnimatedTiles()
{
    std::vector<AnimatedTile*>::iterator iter = animatedtiles.begin(), lim = animatedtiles.end();

    while (iter != lim) {
        delete (*iter);
        ++iter;
    }

    animatedtiles.clear();
}

void CMap::loadMap(const std::string& file, ReadType iReadType)
{
    //(timed on the main thread: the log isn't written from two at once)
    loadlog::Scope timed(mapPreviewOnWorker() ? nullptr : iReadType == read_type_full ? "map load (full)" : "map load (preview, summary)");
    //(the main thread: a preview loading in the background finishes first, and isn't shown)
    if (!mapPreviewOnWorker()) {
        if (this == g_map)
            bumpMainMapGeneration();
        mapPreviewSettle();
    }
    szLoadedFile = file;
    if (g_tilesetmanager)
        g_tilesetmanager->beginMap();
    iTileAnimationTimer = 0;
    iTileAnimationFrame = 0;

    ClearAnimatedTiles();

    eyecandy[0] = 0;
    eyecandy[1] = 0;
    eyecandy[2] = 0;
    mapitems.clear();
    maphazards.clear();

    BinaryFile mapfile(file, "rb");
    if (!mapfile.is_open()) {
        cout << endl << " ERROR: Couldn't open map" << endl;
        return;
    }

    Version version;
    version.major = mapfile.read_i32();
    version.minor = mapfile.read_i32();
    version.patch = mapfile.read_i32();
    version.build = mapfile.read_i32();

    if (iReadType != read_type_summary) {
        cout << "loading map " << file;

        if (iReadType == read_type_preview)
            cout << " (preview)";

        if (version >= Version {1, 6, 0, 0}) {
            printf(" [v%d.%d.%d.%d]", version.major, version.minor, version.patch, version.build);
        }
        else
            cout << " [v1.5]";

        cout << " ...";
    }

    MapReader* reader = MapReader::getLoaderByVersion(version);
    //(a damaged map file, cut short say: what was read stays, rather than the game quitting)
    try {
        if (!reader->load(*this, mapfile, iReadType))
            fprintf(stderr, "[map] %s couldn't be read completely (see above)\n", file.c_str());
    } catch (const std::exception& e) {
        fprintf(stderr, "[map] %s is damaged: %s\n", file.c_str(), e.what());
    } catch (const std::string& e) {
        fprintf(stderr, "[map] %s is damaged: %s\n", file.c_str(), e.c_str());
    }
    delete reader;
    reader = nullptr;

    //(the counts as the arrays allow: a damaged file's, cut short before the reader checked them,
    //sent everything that walks them past their ends)
    if (numwarpexits < 0 || numwarpexits > MAXWARPS)
        numwarpexits = numwarpexits < 0 ? 0 : MAXWARPS;
    for (short& count : numspawnareas)
        if (count < 0 || count > MAXSPAWNAREAS)
            count = count < 0 ? 0 : MAXSPAWNAREAS;
    if (maxConnection < 0 || maxConnection > 9)
        maxConnection = maxConnection < 0 ? 0 : 9;

    if (iReadType == read_type_summary)
        return;

    //(from the tiles, not the file's: some are wrong, and old maps have none)
    computeDrawAreas();
    clearWarpLocks();
    cout << " done" << endl;
}

void CMap::UpdateAllTileGaps()
{
    //Detect 1 tile gaps between solid tiles
    for (short j = 0; j < MAPHEIGHT; j++) {
        for (short i = 0; i < MAPWIDTH; i++) {
            SetTileGap(i, j);
        }
    }
}

void CMap::UpdateTileGap(short i, short j)
{
    for (short iRow = j; iRow <= j + 1; iRow++) {
        for (short iCol = i - 1; iCol <= i + 1; iCol++) {
            if (iRow >= MAPHEIGHT)
                break;

            short ix = iCol;
            if (ix < 0)
                ix = MAPWIDTH - 1;
            else if (ix >= MAPWIDTH)
                ix = 0;

            SetTileGap(ix, iRow);
        }
    }
}

void CMap::SetTileGap(short i, short j)
{
    short iLeftTile = i - 1;
    if (iLeftTile < 0)
        iLeftTile = MAPWIDTH - 1;

    short iRightTile = i + 1;
    if (iRightTile >= MAPWIDTH)
        iRightTile = 0;

    int topLeftTile = 0;
    int topCenterTile = 0;
    int topRightTile = 0;

    IO_Block * topLeftBlock = nullptr;
    IO_Block * topCenterBlock = nullptr;
    IO_Block * topRightBlock = nullptr;

    if (j > 0) {
        topLeftTile = tileToFlags(mapdatatop[iLeftTile][j - 1]);
        topCenterTile = tileToFlags(mapdatatop[i][j - 1]);
        topRightTile = tileToFlags(mapdatatop[iRightTile][j - 1]);

        topLeftBlock = blockdata[iLeftTile][j - 1];
        topCenterBlock = blockdata[i][j - 1];
        topRightBlock = blockdata[iRightTile][j - 1];
    }

    int leftTile = tileToFlags(mapdatatop[iLeftTile][j]);
    int centerTile = tileToFlags(mapdatatop[i][j]);
    int rightTile = tileToFlags(mapdatatop[iRightTile][j]);

    IO_Block * leftBlock = blockdata[iLeftTile][j];
    IO_Block * centerBlock = blockdata[i][j];
    IO_Block * rightBlock = blockdata[iRightTile][j];

    bool fLeftSolid = (leftTile != tile_flag_nonsolid && leftTile != tile_flag_gap) || (leftBlock && !leftBlock->isTransparent() && !leftBlock->isHidden());

    //The following line used to be:
    //bool fCenterSolid = centerTile != tile_flag_nonsolid || (centerBlock && !centerBlock->isTransparent() && !centerBlock->isHidden());
    //And I don't remember why I specifically did it that way.  It was causing a bug so I changed it back to this:
    bool fCenterSolid = (centerTile != tile_flag_nonsolid && centerTile != tile_flag_gap) || (centerBlock && !centerBlock->isTransparent() && !centerBlock->isHidden());

    bool fRightSolid = (rightTile != tile_flag_nonsolid && rightTile != tile_flag_gap) || (rightBlock && !rightBlock->isTransparent() && !rightBlock->isHidden());

    bool fTopLeftSolid = (topLeftTile & tile_flag_solid) || (topLeftBlock && !topLeftBlock->isTransparent() && !topLeftBlock->isHidden());
    bool fTopCenterSolid = (topCenterTile & tile_flag_solid) || (topCenterBlock && !topCenterBlock->isTransparent() && !topCenterBlock->isHidden());
    bool fTopRightSolid = (topRightTile & tile_flag_solid) || (topRightBlock && !topRightBlock->isTransparent() && !topRightBlock->isHidden());

    if (fLeftSolid && !fCenterSolid && fRightSolid && !fTopLeftSolid && !fTopCenterSolid && !fTopRightSolid) {
        mapdatatop[i][j] = TileType::Gap;
    } else if (mapdatatop[i][j] == TileType::Gap) {
        mapdatatop[i][j] = TileType::NonSolid;
    }
}

void CMap::calculatespawnareas(short iType, bool fUseTempBlocks, bool fIgnoreDeath)
{
    bool usedtile[MAPWIDTH][MAPHEIGHT];
    short i, j;

    for (j = 0; j < MAPHEIGHT; j++)
        for (i = 0; i < MAPWIDTH; i++)
            usedtile[i][j] = false;

    //Figure out areas where spawning is allowed
    for (j = 0; j < MAPHEIGHT; j++) {
        for (i = 0; i < MAPWIDTH; i++) {
            bool fUsed = false;

            if (j >= 13 || j == 0)
                fUsed = true;

            if (!fUsed) {
                if (nospawn[iType][i][j])
                    fUsed = true;
            }

            if (!fUsed && tileToFlags(mapdatatop[i][j]) & tile_flag_solid) {
                fUsed = true;
            }

            //If there is a block there
            if (!fUsed) {
                if (objectdata[i][j].iType != -1)
                    fUsed = true;
            }

            //If this is a player spawn area, have extra restrictions like don't spawn over spikes etc.
            if (0 <= iType && 4 >= iType) {
                //If there is a death tile directly above
                if (!fUsed) {
                    if (j > 0) {
                        if (tileToFlags(mapdatatop[i][j - 1]) & tile_flag_death_on_bottom) {
                            fUsed = true;
                        }
                    }
                }

                //If there is a death tile anywhere below this tile
                if (!fUsed && !fIgnoreDeath) {
                    int m;
                    for (m = j; m < MAPHEIGHT; m++) {
                        TileType type = mapdatatop[i][m];
                        int flags = tileToFlags(type);
                        short objBlock = objectdata[i][m].iType;

                        if (m == j && (flags & tile_flag_solid_on_top))
                            continue;

                        if (type == TileType::DeathOnTop || type == TileType::Death || type == TileType::SuperDeathTop || type == TileType::SuperDeath || type == TileType::PlayerDeath) {
                            fUsed = true;
                            break;
                        }

                        if (fUseTempBlocks) {
                            if ((type != TileType::NonSolid && type != TileType::Gap) || objBlock != -1) {
                                break;
                            }
                        } else {
                            //Ignore the blocks that might not be there anymore (destroyed, turned off, etc)
                            if ((type != TileType::NonSolid && type != TileType::Gap) || (objBlock != -1 && objBlock != 0 && objBlock != 2 && objBlock != 6 && (objBlock < 11 || objBlock > 14) && objBlock != 16 && objBlock < 19)) {
                                break;
                            }
                        }
                    }

                    //If we didn't find a landing spot from here to bottom, then try to wrap around and see
                    if (m == MAPHEIGHT) {
                        for (m = 0; m < j; m++) {
                            TileType type = mapdatatop[i][m];
                            short objBlock = objectdata[i][m].iType;

                            if (type == TileType::DeathOnTop || type == TileType::Death || type == TileType::SuperDeathTop || type == TileType::SuperDeath || type == TileType::PlayerDeath) {
                                fUsed = true;
                                break;
                            }

                            if (fUseTempBlocks) {
                                if ((type != TileType::NonSolid && type != TileType::Gap) || objBlock != -1) {
                                    break;
                                }
                            } else {
                                if ((type != TileType::NonSolid && type != TileType::Gap) || (objBlock != -1 && objBlock != 0 && objBlock != 2 && objBlock != 6 && (objBlock < 11 || objBlock > 14) && objBlock != 16 && objBlock < 19)) {
                                    break;
                                }
                            }
                        }
                    }
                }
            }

            usedtile[i][j] = fUsed;
        }
    }

    //Figure out where the spawn areas are
    numspawnareas[iType] = 0;
    for (j = 0; j < MAPHEIGHT; j++) {
        for (i = 0; i < MAPWIDTH; i++) {
            if (!usedtile[i][j]) {
                bool fDownDone = false;
                bool fRightDone = false;

                short downsize = j + 1;
                short rightsize = i + 1;
                short attempt = 1;

                while (true) {
                    if (!fRightDone) {
                        for (int right = i; right < rightsize; right++) {
                            if (right >= MAPWIDTH || j + attempt >= MAPHEIGHT || usedtile[right][j + attempt])
                                fRightDone = true;
                        }

                        if (!fRightDone)
                            downsize++;
                    }

                    if (!fDownDone) {
                        for (int down = j; down < downsize; down++) {
                            if (i + attempt >= MAPWIDTH || down >= MAPHEIGHT || usedtile[i + attempt][down])
                                fDownDone = true;
                        }

                        if (!fDownDone)
                            rightsize++;
                    }

                    if (fDownDone && fRightDone) {
                        if (numspawnareas[iType] < MAXSPAWNAREAS) {
                            spawnareas[iType][numspawnareas[iType]].left = i;
                            spawnareas[iType][numspawnareas[iType]].top = j;
                            spawnareas[iType][numspawnareas[iType]].width = rightsize - 1 - i;
                            spawnareas[iType][numspawnareas[iType]].height = downsize - 1 - j;
                            spawnareas[iType][numspawnareas[iType]].size = (rightsize - i) * (downsize - j);

                            numspawnareas[iType]++;
                        }

                        for (short down = j; down < downsize; down++) {
                            for (short right = i; right < rightsize; right++) {
                                usedtile[right][down] = true;
                            }
                        }

                        break;
                    }

                    attempt++;
                }
            }
        }
    }
}

void CMap::holdPlatforms()
{
    for (MovingPlatform* platform : platforms)
        platform->hold();
    for (MovingPlatform* platform : tempPlatforms)
        platform->hold();
}

void CMap::updatePlatforms()
{
    for (MovingPlatform* platform : platforms) {
        platform->update();
    }

    auto iter = tempPlatforms.begin(), lim = tempPlatforms.end();

    while (iter != lim) {
        if ((*iter)->fDead) {
            delete (*iter);

            iter = tempPlatforms.erase(iter);
            lim = tempPlatforms.end();
        } else {
            (*iter)->update();
            ++iter;
        }
    }
}

void CMap::movingPlatformCollision(IO_MovingObject * object)
{
    for (MovingPlatform* platform : platforms) {
        platform->collide(object);
    }

    auto iterateAll = tempPlatforms.begin(), lim = tempPlatforms.end();
    while (iterateAll != lim) {
        (*iterateAll)->collide(object);
        iterateAll++;
    }
}

bool CMap::movingPlatformCheckSides(IO_MovingObject * object)
{
    bool fRet = false;
    for (MovingPlatform* platform : platforms) {
        fRet |= platform->collision_detection_check_sides(object);
    }

    auto iterateAll = tempPlatforms.begin(), lim = tempPlatforms.end();
    while (iterateAll != lim) {
        fRet |= (*iterateAll)->collision_detection_check_sides(object);
        iterateAll++;
    }

    return fRet;
}

void CMap::resetPlatforms()
{
    for (MovingPlatform* platform : platforms) {
        platform->ResetPath();
    }

    auto iter = tempPlatforms.begin(), lim = tempPlatforms.end();

    while (iter != lim) {
        delete (*iter);
        ++iter;
    }

    tempPlatforms.clear();
}

void CMap::lockconnection(int connection)
{
    //Lock all warp connections
    if (connection == -1) {
        for (short iConnection = 0; iConnection <= maxConnection; iConnection++) {
            warplocked[iConnection] = true;
        }
    } else { //otherwise just lock the one connection
        warplocked[connection] = true;
    }
}

WarpExit * CMap::getRandomWarpExit(int connection, int currentID)
{
    int indices[MAXWARPS];
    int numIndices = 0;

    WarpExit * currentWarp = nullptr;

    for (int k = 0; k < numwarpexits; k++) {
        //(an exit pointing nowhere, in a damaged map, isn't one)
        if (warpexits[k].direction > WarpExitDirection::Left)
            continue;
        if (warpexits[k].connection == connection) {
            if (warpexits[k].id == currentID) {
                currentWarp = &warpexits[k];
            } else {
                indices[numIndices++] = k;
            }
        }
    }

    if (numIndices == 0)
        return currentWarp;

    return &warpexits[indices[RANDOM_INT(numIndices)]];
}

void CMap::recalcTileType(short x, short y)
{
    for (short k = MAPLAYERS - 1; k >= 0; k--) {
        const TilesetTile& tile = mapdata[x][y][k];
        if (tile.iID == TILESETANIMATED)
            return;
        if (tile.iID >= 0) {
            const CTileset* tileset = g_tilesetmanager->tilesetInfo(static_cast<size_t>(tile.iID));
            const TileType type = tileset ? tileset->tileType(tile.iCol, tile.iRow) : TileType::NonSolid;
            if (type != TileType::NonSolid) {
                mapdatatop[x][y] = type;
                return;
            }
        }
    }
    mapdatatop[x][y] = TileType::NonSolid;
}

void CMap::refreshAfterEdit()
{
    ClearAnimatedTiles();
    computeDrawAreas();
    refreshSpawnAreas();
    UpdateAllTileGaps();
}

void CMap::makeBlank(const TilesetTile& floor)
{
    for (short x = 0; x < MAPWIDTH; x++) {
        for (short y = 0; y < MAPHEIGHT; y++) {
            for (short l = 0; l < MAPLAYERS; l++)
                mapdata[x][y][l] = TilesetTile {TILESETNONE, 0, 0};
            objectdata[x][y].iType = -1;
            objectdata[x][y].fHidden = false;
            warpdata[x][y].connection = -1;
            warpdata[x][y].direction = WARP_UNDEFINED;
            warpdata[x][y].id = -1;
            for (short t = 0; t < NUMSPAWNAREATYPES; t++)
                nospawn[t][x][y] = false;
        }
        mapdata[x][MAPHEIGHT - 1][0] = floor;
    }
    mapitems.clear();
    maphazards.clear();
    clearPlatforms();
    for (short x = 0; x < MAPWIDTH; x++)
        for (short y = 0; y < MAPHEIGHT; y++)
            recalcTileType(x, y);
    recalcWarps();
    refreshAfterEdit();
}

void CMap::recalcWarps()
{
    bool used[MAPWIDTH][MAPHEIGHT] {};
    const short before = numwarpexits;
    numwarpexits = 0;
    for (short j = 0; j < MAPHEIGHT; j++) {
        for (short i = 0; i < MAPWIDTH; i++) {
            const Warp& first = warpdata[i][j];
            if (first.connection == -1 || used[i][j] || first.direction < 0)
                continue;
            //(across for an up or down warp, down for a left or right one)
            const int movex = first.direction == 0 || first.direction == 2 ? 1 : 0;
            const int movey = 1 - movex;
            const WarpEnterDirection direction = first.direction;
            const short connection = first.connection;
            int x = i, y = j, blocks = 0;
            while (x < MAPWIDTH && y < MAPHEIGHT && warpdata[x][y].direction == direction && warpdata[x][y].connection == connection) {
                used[x][y] = true;
                if (numwarpexits < MAXWARPS) {
                    warpdata[x][y].id = numwarpexits;
                } else {
                    warpdata[x][y].connection = -1;
                    warpdata[x][y].direction = WARP_UNDEFINED;
                }
                x += movex;
                y += movey;
                blocks++;
            }
            if (numwarpexits >= MAXWARPS)
                continue;
            x -= movex;
            y -= movey;
            WarpExit& exit = warpexits[numwarpexits];
            //(its lock stays with it: another warp in its place unlocked)
            if (numwarpexits >= before || exit.warpx != i || exit.warpy != j)
                exit.locktimer = 0;
            exit.direction = static_cast<WarpExitDirection>(direction);
            exit.connection = connection;
            exit.id = numwarpexits;
            //(where the player comes out, where the lock is shown: CMap::saveMap's)
            if (direction == 0 || direction == 2) {
                exit.x = static_cast<short>((((x << 5) + TILESIZE - (i << 5)) >> 1) + (i << 5) - HALFPW);
                exit.y = static_cast<short>((j << 5) + (direction == 0 ? -1 : 1) + PHOFFSET);
                exit.lockx = static_cast<short>((((x << 5) + TILESIZE - (i << 5)) >> 1) + (i << 5) - 16);
                exit.locky = static_cast<short>(j << 5);
            } else {
                exit.x = static_cast<short>(direction == 1 ? (i << 5) + TILESIZE - PW - PWOFFSET : (i << 5) - 1 + PWOFFSET);
                exit.y = static_cast<short>((y << 5) + TILESIZE - PH - 1);
                exit.lockx = static_cast<short>(i << 5);
                exit.locky = static_cast<short>((((y << 5) + TILESIZE - (j << 5)) >> 1) + (j << 5) - 16);
            }
            exit.warpx = i;
            exit.warpy = j;
            exit.numblocks = static_cast<short>(blocks);
            numwarpexits++;
        }
    }
}

void CMap::refreshSpawnAreas()
{
    //(as a save finds them: CMap::saveMap)
    for (short iType = 0; iType < NUMSPAWNAREATYPES; iType++) {
        calculatespawnareas(iType, false, false);
        if (numspawnareas[iType] == 0)
            calculatespawnareas(iType, true, false);
        if (numspawnareas[iType] == 0)
            calculatespawnareas(iType, true, true);
    }
}

void CMap::clearWarpLocks()
{
    for (short iConnection = 0; iConnection < 10; iConnection++) {
        warplocktimer[iConnection] = 0;
        warplocked[iConnection] = false;
    }

    for (short iWarpExit = 0; iWarpExit < numwarpexits; iWarpExit++) {
        warpexits[iWarpExit].locktimer = 0;
    }
}

void CMap::update()
{
    //Unlock locked warps if the time is up
    for (short iConnection = 0; iConnection <= maxConnection; iConnection++) {
        if (warplocked[iConnection]) {
            if (++warplocktimer[iConnection] > game_values.warplocktime) {
                warplocked[iConnection] = false;
                warplocktimer[iConnection] = 0;
            }
        }
    }

    //If warp is individually locked, then reduce lock timer
    for (short iWarpExit = 0; iWarpExit < numwarpexits; iWarpExit++) {
        if (warpexits[iWarpExit].locktimer > 0)
            --warpexits[iWarpExit].locktimer;
    }

    //Animating the tiles is cosmetic (not part of rollback snapshots): a
    //re-simulated tick doesn't advance it again
    if (sim::isResimulating())
        return;

    //An animated background: its next frame when it's time (both background layers drawn again)
    const BackgroundAnimation& background = mapBackgroundAnimation();
    if (background.frames() > 1) {
        const int frame = background.frameAt(++iBackgroundTicks);
        if (frame != iBackgroundFrame)
            redrawBackgroundFrame(frame);
    }

    //Animate the animated tiles
    if (++iTileAnimationTimer >= NUM_FRAMES_BETWEEN_TILE_ANIMATION) {
        iTileAnimationTimer = 0;

        //Flip front and back buffers
        animatedFrontmapSurface = rm->spr_frontmap[g_iCurrentDrawIndex].getSurface();
        animatedBackmapSurface = rm->spr_backmap[g_iCurrentDrawIndex].getSurface();

        //(no second pair, a map without animated tiles: the one pair shows)
        if (rm->spr_backmap[1] && rm->spr_frontmap[1])
            g_iCurrentDrawIndex = 1 - g_iCurrentDrawIndex;

        if (++iTileAnimationFrame >= NUM_FRAMES_IN_TILE_ANIMATION)
            iTileAnimationFrame = 0;
    }

    //If there is at least 1 animated tile, then draw its animation
    if (iAnimatedTileCount > 0)
        AnimateTiles(iTileAnimationTimer);
}

bool CMap::findspawnpoint(short iType, short * x, short * y, short width, short height, bool tilealigned)
{
    if (totalspawnsize[iType] <= 0) {
        *x = RANDOM_INT(App::screenWidth);
        *y = RANDOM_INT(App::screenHeight * 0.87f);
        return true;
    }

    int spawnarea = RANDOM_INT(totalspawnsize[iType]);

    int currentsize = 0;
    for (int m = 0; m < numspawnareas[iType]; m++) {
        currentsize += spawnareas[iType][m].size;

        if (spawnarea >= currentsize)
            continue;

        short areawidth = (spawnareas[iType][m].width << 5) + TILESIZE;
        short areaheight = (spawnareas[iType][m].height << 5) + TILESIZE;

        if (width > areawidth || height > areaheight)
            continue;

        if (tilealigned) {
            short xoffset = spawnareas[iType][m].width;
            short yoffset = spawnareas[iType][m].height;

            if (xoffset > 0)
                xoffset = static_cast<short>(RANDOM_INT(xoffset));

            if (yoffset > 0)
                yoffset = static_cast<short>(RANDOM_INT(yoffset));

            *x = (xoffset << 5) + (spawnareas[iType][m].left << 5) + (TILESIZE >> 1) - (width >> 1);
            *y = (yoffset << 5) + (spawnareas[iType][m].top << 5) + (TILESIZE >> 1) - (height >> 1);
        } else {
            short xoffset = areawidth - width - 2;
            short yoffset = areaheight - height - 2;

            if (xoffset > 0)
                xoffset = static_cast<short>(RANDOM_INT(xoffset)) + 1;

            if (yoffset > 0)
                yoffset = static_cast<short>(RANDOM_INT(yoffset)) + 1;

            *x = xoffset + (spawnareas[iType][m].left << 5);
            *y = yoffset + (spawnareas[iType][m].top << 5);
        }

        break;
    }
    //Check to see if we are spawning into a platform
    for (MovingPlatform* platform : platforms) {
        if (platform->IsInNoSpawnZone(*x, *y, width, height))
            return false;
    }

    //Check to see if we are spawning into a temporary (falling) platform
    auto iterateAll = tempPlatforms.begin(), lim = tempPlatforms.end();
    while (iterateAll != lim) {
        if ((*iterateAll)->IsInNoSpawnZone(*x, *y, width, height))
            return false;

        iterateAll++;
    }

    return true;
}

void CMap::AddPermanentPlatform(MovingPlatform * platform)
{
    platforms.emplace_back(platform);
    platformdrawlayer[platform->iDrawLayer].push_back(platform);
}

void CMap::AddTemporaryPlatform(MovingPlatform * platform)
{
    tempPlatforms.push_back(platform);
}

bool CMap::IsInPlatformNoSpawnZone(short x, short y, short width, short height)
{
    for (MovingPlatform* platform : platforms) {
        if (platform->IsInNoSpawnZone(x, y, width, height))
            return true;
    }

    auto iterateAll = tempPlatforms.begin(), lim = tempPlatforms.end();
    while (iterateAll != lim) {
        if ((*iterateAll)->IsInNoSpawnZone(x, y, width, height))
            return true;

        iterateAll++;
    }

    return false;
}

bool CMap::checkforwarp(short iData1, short iData2, short iData3, short iDirection)
{
    Warp * warp1 = nullptr;
    Warp * warp2 = nullptr;

    if (iDirection == 0 || iDirection == 2) {
        warp1 = &warpdata[iData1][iData3];
        warp2 = &warpdata[iData2][iData3];
    } else {
        warp1 = &warpdata[iData1][iData2];
        warp2 = &warpdata[iData1][iData3];
    }

    if (warp1->direction != warp2->direction || warp1->id != warp2->id || warp1->direction != iDirection)
        return false;

    //(a broken map's warp: out of range, or with no exit to come out of, is no warp: entering it
    //crashed the game)
    if (warp1->id < 0 || warp1->id >= numwarpexits || warp1->connection < 0 || warp1->connection >= 10)
        return false;
    bool exit = false;
    for (int k = 0; k < numwarpexits && !exit; k++)
        exit = warpexits[k].connection == warp1->connection && warpexits[k].direction <= WarpExitDirection::Left;
    if (!exit)
        return false;

    return !warplocked[warp1->connection] && warpexits[warp1->id].locktimer <= 0;
}

void CMap::optimize()
{
    for (int j = 0; j < MAPHEIGHT; j++) {
        for (int i = 0; i < MAPWIDTH; i++) {
            for (int m = 1; m < MAPLAYERS; m++) {
                TilesetTile * tile = &mapdata[i][j][m];
                TileType type = g_tilesetmanager->tileset(tile->iID)->tileType(tile->iCol, tile->iRow);
                if (type != TileType::NonSolid && type != TileType::Gap && type != TileType::SolidOnTop) {
                    for (int k = m - 1; k >= 0; k--) {
                        TilesetTile * compareTile = &mapdata[i][j][k];
                        if (compareTile->iID == TILESETNONE) {
                            TilesetTile * fromTile = &mapdata[i][j][k + 1];
                            compareTile->iID = fromTile->iID;
                            compareTile->iCol = fromTile->iCol;
                            compareTile->iRow = fromTile->iRow;

                            fromTile->iID = TILESETNONE;
                            fromTile->iCol = 0;
                            fromTile->iRow = 0;
                        } else {
                            break;
                        }
                    }
                }
            }
        }
    }
}
