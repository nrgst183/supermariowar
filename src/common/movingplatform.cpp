#include "movingplatform.h"

namespace {
//The Xbox copies a platform's opaque tiles (see drawOpaque); a PC's SDL draws them keyed as fast
//(build with SMW_COPY_OPAQUE_PLATFORMS to try the Xbox's way on a PC)
#if defined(SMW_XBOX) || defined(SMW_COPY_OPAQUE_PLATFORMS)
constexpr bool kCopyOpaqueParts = true;
#else
constexpr bool kCopyOpaqueParts = false;
#endif
}

#include "player.h"
#include "ResourceManager.h"
#include "TilesetManager.h"

//------------------------------------------------------------------------------
// Moving Platform
//------------------------------------------------------------------------------

MovingPlatform::MovingPlatform(const std::vector<TilesetTile>& tiledata, const std::vector<TileType>& tiletypes, short w, short h, short drawlayer, MovingPlatformPath * path, bool fPreview)
{
    fDead = false;
    iPlayerId = -1;

    short iTileSize = TILESIZE;
    DrawSize drawsize = DrawSize::Ingame;

    if (fPreview) {
        iTileSize = PREVIEWTILESIZE;
        drawsize = DrawSize::Preview;
    }

    iTileData.assign(tiledata.begin(), tiledata.end());
    iTileType.assign(tiletypes.begin(), tiletypes.end());
    assert(iTileData.size() == iTileType.size());
    assert(iTileData.size() == static_cast<size_t>(w * h));

    iTileWidth = w;
    iTileHeight = h;

    iDrawLayer = drawlayer;

    iWidth = w * iTileSize;
    iHeight = h * iTileSize;

    iHalfWidth = iWidth >> 1;
    iHalfHeight = iHeight >> 1;

    pPath = path;
    pPath->SetPlatform(this);

    ResetPath();

    for (const TilesetTile& tile : iTileData)
        animatedTiles = animatedTiles || tile.iID == TILESETANIMATED;
    const short surfaceCount = animatedTiles ? 2 : 1;

    for (short iSurface = 0; iSurface < surfaceCount; iSurface++) {
        sprites[iSurface] = gfxSprite::blank(w * iTileSize, h * iTileSize);
        sprites[iSurface].setWrap();

        if (!SDL_SetSurfaceColorKey(sprites[iSurface].getSurface(), true, SDL_MapSurfaceRGB(sprites[iSurface].getSurface(), 255, 0, 255)))
            printf("\n ERROR: Couldn't set ColorKey for moving platform: %s\n", SDL_GetError());

        SDL_FillSurfaceRect(sprites[iSurface].getSurface(), nullptr, SDL_MapSurfaceRGB(sprites[iSurface].getSurface(), 255, 0, 255));
    }

    //Run through all tiles in the platform, detect unknown and blank tiles,
    //and draw all static tiles to the platform surface
    for (short iSurface = 0; iSurface < surfaceCount; iSurface++) {
        for (short iCol = 0; iCol < iTileWidth; iCol++) {
            for (short iRow = 0; iRow < iTileHeight; iRow++) {
                const TilesetTile& tile = iTileData[iCol * iTileHeight + iRow];

                if (tile.iID == TILESETNONE)
                    continue;

                if (tile.iID >= 0) {
                    g_tilesetmanager->Draw(sprites[iSurface].getSurface(), tile.iID, drawsize, tile.iCol, tile.iRow, iCol, iRow);
                } else if (tile.iID == TILESETANIMATED) {
                    const SDL_Rect& srcRect = CTilesetManager::rect(drawsize, tile.iCol * 4, tile.iRow);
                    const SDL_Rect& dstRect = CTilesetManager::rect(drawsize, iCol, iRow);
                    rm->spr_tileanimation[static_cast<size_t>(drawsize)].draw(srcRect, sprites[iSurface].getSurface(), dstRect);
                } else if (tile.iID == TILESETUNKNOWN) {
                    const SDL_Rect& srcRect = CTilesetManager::rect(drawsize, 0, 0);
                    const SDL_Rect& dstRect = CTilesetManager::rect(drawsize, iCol, iRow);
                    rm->spr_unknowntile[static_cast<size_t>(drawsize)].draw(srcRect, sprites[iSurface].getSurface(), dstRect);
                }
            }
        }
    }

    //Which tiles are opaque all over (the Xbox's: see drawOpaque): static ones (an animated tile's
    //frames change it) without a pixel of the color key on either surface
    std::vector<bool> opaque(iTileData.size(), false);
    if (kCopyOpaqueParts) {
        SDL_Surface* surfaces[2] = {sprites[0].getSurface(), drawnSprite(1).getSurface()};
        const Uint32 key = surfaces[0] ? SDL_MapSurfaceRGB(surfaces[0], 255, 0, 255) & 0x00FFFFFFu : 0;
        const bool locked = surfaces[0] && surfaces[1] && SDL_LockSurface(surfaces[0]) && SDL_LockSurface(surfaces[1]);
        for (short iCol = 0; locked && iCol < iTileWidth; iCol++) {
            for (short iRow = 0; iRow < iTileHeight; iRow++) {
                const TilesetTile& tile = iTileData[iCol * iTileHeight + iRow];
                if (tile.iID == TILESETNONE || tile.iID == TILESETANIMATED)
                    continue;
                bool all = true;
                for (SDL_Surface* surface : surfaces) {
                    for (int y = iRow * iTileSize; all && y < (iRow + 1) * iTileSize && y < surface->h; y++) {
                        const Uint32* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(surface->pixels) + y * surface->pitch);
                        for (int x = iCol * iTileSize; x < (iCol + 1) * iTileSize && x < surface->w; x++) {
                            if ((row[x] & 0x00FFFFFFu) == key) {
                                all = false;
                                break;
                            }
                        }
                    }
                }
                opaque[iCol * iTileHeight + iRow] = all;
            }
        }
        if (locked) {
            SDL_UnlockSurface(surfaces[0]);
            SDL_UnlockSurface(surfaces[1]);
        }
    }

    //The tiles drawn: runs of tiles in each row, rows with the same runs merged (the opaque ones and
    //the rest apart)
    const auto buildParts = [&](sim::vector<SDL_Rect>& parts, bool wantOpaque) {
        std::vector<SDL_Rect> rowRuns;
        for (short iRow = 0; iRow < iTileHeight; iRow++) {
            rowRuns.clear();
            for (short iCol = 0; iCol < iTileWidth; iCol++) {
                const size_t at = iCol * iTileHeight + iRow;
                if (iTileData[at].iID == TILESETNONE || opaque[at] != wantOpaque)
                    continue;
                if (!rowRuns.empty() && rowRuns.back().x + rowRuns.back().w == iCol * iTileSize)
                    rowRuns.back().w += iTileSize;
                else
                    rowRuns.push_back({iCol * iTileSize, iRow * iTileSize, iTileSize, iTileSize});
            }
            //(the same columns as the rows just above: those get taller)
            size_t above = 0;
            while (above < parts.size() && parts[parts.size() - 1 - above].y + parts[parts.size() - 1 - above].h == iRow * iTileSize)
                above++;
            bool same = above == rowRuns.size() && above > 0;
            for (size_t i = 0; same && i < above; i++) {
                const SDL_Rect& r = parts[parts.size() - above + i];
                same = r.x == rowRuns[i].x && r.w == rowRuns[i].w;
            }
            if (same) {
                for (size_t i = 0; i < above; i++)
                    parts[parts.size() - above + i].h += iTileSize;
            } else {
                parts.insert(parts.end(), rowRuns.begin(), rowRuns.end());
            }
        }
    };
    buildParts(drawParts, false);
    buildParts(drawOpaque, true);

    fVelX = pPath->velocity0().x;
    fVelY = pPath->velocity0().y;

    fOldVelX = fVelX;
    fOldVelY = fVelY;
}

MovingPlatform::MovingPlatform(const gfxSprite& sprite, short w, short h, short drawlayer, MovingPlatformPath * path)
{
    fDead = false;
    iPlayerId = -1;

    TilesetTile tile;
    tile.iID = TILESETNONE;
    tile.iCol = 0;
    tile.iRow = 0;
    iTileData.assign(static_cast<size_t>(w * h), tile);
    iTileType.assign(static_cast<size_t>(w * h), TileType::Solid);

    iTileWidth = w;
    iTileHeight = h;

    iDrawLayer = drawlayer;

    iWidth = w * TILESIZE;
    iHeight = h * TILESIZE;

    iHalfWidth = iWidth >> 1;
    iHalfHeight = iHeight >> 1;

    customSprite = &sprite;

    pPath = path;
    pPath->SetPlatform(this);

    ResetPath();

    rSrcRect = {0, 0, iWidth, iHeight};

    fVelX = pPath->velocity0().x;
    fVelY = pPath->velocity0().y;

    fOldVelX = fVelX;
    fOldVelY = fVelY;
}

MovingPlatform::MovingPlatform(const TilesetTile* tiles, const TileType* types, short w, short h, short drawlayer, MovingPlatformPath * path)
    : MovingPlatform(tiles[0], types[0], w, h, drawlayer, path)
{
    iTileData.assign(tiles, tiles + w * h);
    iTileType.assign(types, types + w * h);
}

MovingPlatform::MovingPlatform(const TilesetTile& tile, TileType type, short w, short h, short drawlayer, MovingPlatformPath * path)
{
    fDead = false;
    iPlayerId = -1;

    iTileData.assign(static_cast<size_t>(w * h), tile);
    iTileType.assign(static_cast<size_t>(w * h), type);

    iTileWidth = w;
    iTileHeight = h;

    iDrawLayer = drawlayer;

    iWidth = w * TILESIZE;
    iHeight = h * TILESIZE;

    iHalfWidth = iWidth >> 1;
    iHalfHeight = iHeight >> 1;

    drawTiles = true;

    pPath = path;
    pPath->SetPlatform(this);

    ResetPath();

    rSrcRect = {0, 0, iWidth, iHeight};

    fVelX = pPath->velocity0().x;
    fVelY = pPath->velocity0().y;

    fOldVelX = fVelX;
    fOldVelY = fVelY;
}

MovingPlatform::~MovingPlatform()
{
    delete pPath;
}

const TilesetTile& MovingPlatform::tileAt(size_t col, size_t row) const
{
    return iTileData[col * iTileHeight + row];
}

TileType MovingPlatform::tileTypeAt(size_t col, size_t row) const
{
    return iTileType[col * iTileHeight + row];
}

void MovingPlatform::draw()
{
    const SDL_Rect rDstRect = {ix - iHalfWidth + x_shake, iy - iHalfHeight + y_shake, iWidth, iHeight};

    if (drawTiles) {
        //(each tile, and its copy wrapped round the screen's edge where it shows)
        const int w = App::screenWidth;
        for (short iCol = 0; iCol < iTileWidth; iCol++) {
            for (short iRow = 0; iRow < iTileHeight; iRow++) {
                const TilesetTile& tile = iTileData[iCol * iTileHeight + iRow];
                CTileset* tileset = tile.iID >= 0 ? g_tilesetmanager->tileset(static_cast<size_t>(tile.iID)) : nullptr;
                if (!tileset)
                    continue;
                const int x = rDstRect.x + iCol * TILESIZE;
                for (const int at : {x, x - w, x + w}) {
                    if (at >= w || at + TILESIZE <= 0)
                        continue;
                    tileset->draw(DrawSize::Ingame, CTilesetManager::rect(DrawSize::Ingame, tile.iCol, tile.iRow), blitdest,
                        SDL_Rect {at, rDstRect.y + iRow * TILESIZE, TILESIZE, TILESIZE});
                }
            }
        }
    } else if (customSprite) {
        customSprite->draw(rSrcRect, blitdest, rDstRect);

        //Wrap around the screen edges, like the prerendered tiles do
        SDL_Rect rWrapRect = rDstRect;
        if (rDstRect.x + iWidth >= App::screenWidth)
            rWrapRect.x -= App::screenWidth;
        else if (rDstRect.x < 0)
            rWrapRect.x += App::screenWidth;

        if (rWrapRect.x != rDstRect.x)
            customSprite->draw(rSrcRect, blitdest, rWrapRect);
    } else {
        //Each part where the whole would put it, and its copies wrapped around the screen's edges
        //where they show (a platform as wide as the screen can show on both sides)
        SDL_Surface* surface = drawnSprite(1 - g_iCurrentDrawIndex).getSurface();
        const int w = App::screenWidth;
        const auto drawAll = [&](const sim::vector<SDL_Rect>& parts) {
            for (const SDL_Rect& part : parts) {
                const int x = rDstRect.x + part.x;
                const int y = rDstRect.y + part.y;
                for (const int at : {x, x - w, x + w}) {
                    if (at >= w || at + part.w <= 0)
                        continue;
                    SDL_Rect src = part;
                    SDL_Rect dst = {at, y, part.w, part.h};
                    SDL_BlitSurface(surface, &src, blitdest, &dst);
                }
            }
        };
        //(the opaque parts copied: without the color key, a memcpy)
        if (!drawOpaque.empty()) {
            Uint32 key = 0;
            SDL_GetSurfaceColorKey(surface, &key);
            SDL_SetSurfaceColorKey(surface, false, 0);
            drawAll(drawOpaque);
            SDL_SetSurfaceColorKey(surface, true, key);
        }
        drawAll(drawParts);
    }
}

//Draw path for map preview
void MovingPlatform::draw(short iOffsetX, short iOffsetY)
{
    gfx_drawpreview(sprites[0],
        ix - iHalfWidth + iOffsetX, iy - iHalfHeight + iOffsetY,
        0, 0, iWidth, iHeight,
        {iOffsetX, iOffsetY, App::screenWidth/2, App::screenHeight/2},
        true);
}

void MovingPlatform::update()
{
    fOldX = pPath->currentPos0().x;
    fOldY = pPath->currentPos0().y;

    fOldVelX = pPath->velocity0().x;
    fOldVelY = pPath->velocity0().y;

    //Path will affect new fVelX and fVelY to move the platform to it's next location
    pPath->Move(0);

    //Will move the path "shadow" to the next location (for spawn collision detection)
    pPath->Move(1);

    fVelX = pPath->velocity0().x;
    fVelY = pPath->velocity0().y;

    setXf(pPath->currentPos0().x);
    setYf(pPath->currentPos0().y);
}

void MovingPlatform::hold()
{
    fOldX = fx;
    fOldY = fy;
    fOldVelX = fOldVelY = 0.0f;
    fVelX = fVelY = 0.0f;
}

void MovingPlatform::ResetPath()
{
    pPath->Reset();

    setXf(pPath->currentPos0().x);
    setYf(pPath->currentPos0().y);

    fOldX = fx;
    fOldY = fy;

    //Need to advance spawn platform here if spawn time is greater than 0
    //Advance it the spawn time amount here

}

bool MovingPlatform::IsInNoSpawnZone(short iX, short iY, short w, short h)
{
    short iTop = static_cast<short>(pPath->currentPos1().y) - iHalfHeight;

    if (iY + h < iTop)
        return false;

    short iBottom = static_cast<short>(pPath->currentPos1().y) + iHalfHeight;

    if (iY >= iBottom)
        return false;

    short iLeft = static_cast<short>(pPath->currentPos1().x) - iHalfWidth;
    short iRight = static_cast<short>(pPath->currentPos1().x) + iHalfWidth;

    //Deal with screen side overlap
    if (iX + w < iLeft)
        iX += App::screenWidth;
    else if (iX >= iRight)
        iX -= App::screenWidth;

    if (iX + w < iLeft || iX >= iRight)
        return false;

    //If we have reached this point, the item is colliding with the bounding rect of the platform
    //but not necessarily colliding with the platform (example a U shaped platform has an open area in the center)

    short iRelativeX[2] = {static_cast<short>(iX - iLeft), static_cast<short>(iX + w - iLeft)};
    short iRelativeY[2] = {static_cast<short>(iY - iTop), static_cast<short>(iY + h - iTop)};

    for (short sX = 0; sX < 2; sX++) {
        for (short sY = 0; sY < 2; sY++) {
            if (iRelativeX[sX] >= 0 && iRelativeX[sX] < iWidth && iRelativeY[sY] >= 0 && iRelativeY[sY] < iHeight) {
                short tx = iRelativeX[sX] / TILESIZE;
                short ty = iRelativeY[sY] / TILESIZE;

                int t = tileToFlags(tileTypeAt(tx, ty));

                if (t & tile_flag_solid) {
                    return true;
                }
            }
        }
    }

    return false;
}
