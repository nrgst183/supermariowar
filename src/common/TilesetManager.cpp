#include "TilesetManager.h"

#include "FileIO.h"
#include "path.h"
#include "Platform.h"
#include "util/ContainerHelpers.h"
#include "util/DirIterator.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <format>
#include <optional>
#include <unordered_set>

#if defined(__APPLE__)
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;


namespace {
constexpr std::array<SDL_Rect, CTileset::MAX_TILES> generateTilesetRects(int tilesize)
{
    std::array<SDL_Rect, CTileset::MAX_TILES> rects {};
    for (int row = 0; row < CTileset::MAX_TILES_PER_AXIS; row++) {
        for (int col = 0; col < CTileset::MAX_TILES_PER_AXIS; col++) {
            rects[row * CTileset::MAX_TILES_PER_AXIS + col] = SDL_Rect {
                col * tilesize,
                row * tilesize,
                tilesize,
                tilesize,
            };
        }
    }
    return rects;
}

std::vector<TileType> readTileTypeFile(const fs::path& path)
{
    printf("Reading %s\n", path.generic_string().c_str());
    //Detect if the tiletype file already exists, if not create it
    if (!fs::exists(path)) {
        printf("Not found, will use blank tiles\n");
        return {};
    }

    BinaryFile tsf(path, "rb");
    if (!tsf.is_open()) {
        printf("ERROR: couldn't open tileset file: %s\n", path.generic_string().c_str());
        return {};
    }

    int tiletype_count = tsf.read_i32();
    if (tiletype_count <= 0 || tiletype_count > CTileset::MAX_TILES)
        return {};

    std::vector<TileType> tiletypes;
    tiletypes.reserve(tiletype_count);
    for (int i = 0; i < tiletype_count; i++)
        tiletypes.emplace_back(static_cast<TileType>(tsf.read_i32()));

    return tiletypes;
}

// The size of a PNG image from its header (without decoding it)
bool readPngSize(const fs::path& path, int& width, int& height)
{
    FILE* file = fopen(path.generic_string().c_str(), "rb");
    if (!file)
        return false;
    unsigned char header[24];
    const bool read = fread(header, 1, sizeof(header), file) == sizeof(header);
    fclose(file);
    if (!read || memcmp(header, "\x89PNG\r\n\x1a\n", 8) != 0 || memcmp(header + 12, "IHDR", 4) != 0)
        return false;
    auto be32 = [&](int at) {
        return static_cast<int>((header[at] << 24) | (header[at + 1] << 16) | (header[at + 2] << 8) | header[at + 3]);
    };
    width = be32(16);
    height = be32(20);
    return width > 0 && height > 0;
}

// (the preview worker's time loading tileset images: see takePreviewTilesetNs)
std::atomic<uint64_t> s_previewTilesetNs {0};

struct PreviewImageTimer {
    const uint64_t start = SDL_GetTicksNS();
    ~PreviewImageTimer()
    {
        if (mapPreviewOnWorker())
            s_previewTilesetNs += SDL_GetTicksNS() - start;
    }
};

// `larger`: the image of the size above (loads it only if this one is missing)
template <typename Larger>
gfxSprite loadImageOrDownscale(const std::filesystem::path& path, Larger larger)
{
    const PreviewImageTimer timer;
    try {
        return ImageLoader(path).compact().create();
    } catch (const std::string& err) {
        printf("\nwarning: %s -> falling back to downscaled image\n", err.c_str());

        const gfxSprite& largeRes = larger();
        auto image = gfxSprite::blank(largeRes.getWidth() / 2, largeRes.getHeight() / 2, std::nullopt);
        if (!SDL_BlitSurfaceScaled(largeRes.getSurface(), nullptr, image.getSurface(), nullptr, SDL_SCALEMODE_PIXELART)) {
            fprintf(stderr, "SDL_BlitSurface error: %s\n", SDL_GetError());
        }

        return image;
    }
}
} // namespace


/*********************************
*  CTileset
*********************************/
CTileset::CTileset(std::filesystem::path dir)
    : m_name(dir.filename().string())
    , m_tileset_dir(std::move(dir))
{}


void CTileset::ensureLoaded()
{
    if (m_loaded)
        return;
    m_loaded = true;

    m_tiletypes = readTileTypeFile(m_tileset_dir / "tileset.tls");

    int width = 0, height = 0;
    if (!readPngSize(m_tileset_dir / "large.png", width, height)) {
        const gfxSprite& large = sprite(DrawSize::Ingame);
        width = large.getWidth();
        height = large.getHeight();
    }

    m_width = std::min(width / TILESIZE, MAX_TILES_PER_AXIS);
    m_height = std::min(height / TILESIZE, MAX_TILES_PER_AXIS);
}


size_t CTileset::loadedBytes() const
{
    size_t bytes = 0;
    for (const gfxSprite* image : {&m_sprite_large, &m_sprite_medium, &m_sprite_small}) {
        if (const SDL_Surface* surface = image->getSurface())
            bytes += static_cast<size_t>(surface->pitch) * surface->h;
    }
    return bytes;
}


void CTileset::unload()
{
    m_sprite_large = gfxSprite();
    m_sprite_medium = gfxSprite();
    m_sprite_small = gfxSprite();
}


const gfxSprite& CTileset::sprite(DrawSize size) const
{
    assert(m_loaded); // call ensureLoaded first!
    switch (size) {
        case DrawSize::Preview:
            if (!m_sprite_medium)
                m_sprite_medium = loadImageOrDownscale(m_tileset_dir / "medium.png", [this]() -> const gfxSprite& { return sprite(DrawSize::Ingame); });
            return m_sprite_medium;
        case DrawSize::Thumbnail:
            if (!m_sprite_small)
                m_sprite_small = loadImageOrDownscale(m_tileset_dir / "small.png", [this]() -> const gfxSprite& { return sprite(DrawSize::Preview); });
            return m_sprite_small;
        case DrawSize::Ingame:
            break;
    }
    if (!m_sprite_large) {
        const PreviewImageTimer timer;
#ifdef SMW_XBOX
        //(out of memory: the other tilesets freed, then once more; they load again when drawn)
        try {
            m_sprite_large = ImageLoader(m_tileset_dir / "large.png").compact().create();
        } catch (const std::string& err) {
            if (!g_tilesetmanager)
                throw;
            printf("tilesets: %s: freeing the other tilesets and trying again\n", err.c_str());
            g_tilesetmanager->freeAllBut(this);
            m_sprite_large = ImageLoader(m_tileset_dir / "large.png").compact().create();
        }
#else
        m_sprite_large = ImageLoader(m_tileset_dir / "large.png").compact().create();
#endif
    }
    return m_sprite_large;
}


TileType CTileset::tileType(size_t tileCol, size_t tileRow) const
{
    const size_t idx = tileCol + tileRow * m_width;
    return (idx < m_tiletypes.size())
        ? m_tiletypes[idx]
        : TileType::NonSolid;
}


void CTileset::setTileType(size_t tileCol, size_t tileRow, TileType type)
{
    const size_t idx = tileCol + tileRow * m_width;
    if (m_tiletypes.size() <= idx) {
        m_tiletypes.resize(idx + 1);
    }
    m_tiletypes[idx] = type;
    m_modified = true;
}


TileType CTileset::incrementTileType(size_t tileCol, size_t tileRow)
{
    TileType new_type = ::NextTileType(tileType(tileCol, tileRow));
    setTileType(tileCol, tileRow, new_type);
    return new_type;
}


TileType CTileset::decrementTileType(size_t tileCol, size_t tileRow)
{
    TileType new_type = ::PrevTileType(tileType(tileCol, tileRow));
    setTileType(tileCol, tileRow, new_type);
    return new_type;
}


void CTileset::draw(DrawSize drawsize, const SDL_Rect& srcRect, SDL_Surface* dstSurface, const SDL_Rect& dstRect) const
{
    if (drawsize == DrawSize::Ingame && CTilesetManager::atlasActive() && drawFromAtlas(srcRect, dstSurface, dstRect))
        return;
    sprite(drawsize).draw(srcRect, dstSurface, dstRect);
}


int CTileset::atlasSlot(int col, int row) const
{
    if (col < 0 || row < 0 || col >= m_width || row >= m_height)
        return -1;
    const size_t tiles = static_cast<size_t>(m_width) * static_cast<size_t>(m_height);
    if (m_atlasSlots.size() != tiles)
        m_atlasSlots.assign(tiles, -1);
    const size_t tile = static_cast<size_t>(row) * m_width + col;
    if (m_atlasSlots[tile] >= 0)
        return m_atlasSlots[tile];

    //(not there yet: copied onto a page from the whole image, which loads again if it went)
    if (m_fullReleased && !m_sprite_large)
        platform::perfNote(std::format("tileset {}: its whole image loaded again for a tile not on its pages ({}, {})", m_name, col, row));
    SDL_Surface* full = sprite(DrawSize::Ingame).getSurface();
    if (!full || (col + 1) * TILESIZE > full->w || (row + 1) * TILESIZE > full->h)
        return -1;
    constexpr int PER_PAGE = ATLAS_PAGE_TILES * ATLAS_PAGE_TILES;
    const int slot = m_atlasCount;
    const size_t page = static_cast<size_t>(slot / PER_PAGE);
    if (page == m_atlasPages.size()) {
        SDL_Surface* surface = SDL_CreateSurface(ATLAS_PAGE_TILES * TILESIZE, ATLAS_PAGE_TILES * TILESIZE, full->format);
        if (!surface)
            return -1;
        //(see-through where no tile is; the whole image's way of drawing: its blending, key, alpha)
        if (SDL_LockSurface(surface)) {
            memset(surface->pixels, 0, static_cast<size_t>(surface->pitch) * surface->h);
            SDL_UnlockSurface(surface);
        }
        SDL_BlendMode mode;
        if (SDL_GetSurfaceBlendMode(full, &mode))
            SDL_SetSurfaceBlendMode(surface, mode);
        Uint8 alpha;
        if (SDL_GetSurfaceAlphaMod(full, &alpha))
            SDL_SetSurfaceAlphaMod(surface, alpha);
        Uint32 key;
        if (SDL_SurfaceHasColorKey(full) && SDL_GetSurfaceColorKey(full, &key))
            SDL_SetSurfaceColorKey(surface, true, key);
        m_atlasPages.emplace_back(SdlSurfacePtr(surface), std::nullopt);
    }
    SDL_Surface* to = m_atlasPages[page].getSurface();
    const int bpp = SDL_BYTESPERPIXEL(full->format);
    const int px = (slot % PER_PAGE) % ATLAS_PAGE_TILES * TILESIZE, py = (slot % PER_PAGE) / ATLAS_PAGE_TILES * TILESIZE;
    if (SDL_LockSurface(full) && SDL_LockSurface(to)) {
        for (int y = 0; y < TILESIZE; y++) {
            memcpy(static_cast<Uint8*>(to->pixels) + static_cast<size_t>(py + y) * to->pitch + static_cast<size_t>(px) * bpp,
                static_cast<const Uint8*>(full->pixels) + static_cast<size_t>(row * TILESIZE + y) * full->pitch +
                    static_cast<size_t>(col) * TILESIZE * bpp,
                static_cast<size_t>(TILESIZE) * bpp);
        }
    }
    SDL_UnlockSurface(to);
    SDL_UnlockSurface(full);
    m_atlasSlots[tile] = slot;
    m_atlasCount++;
    return slot;
}


bool CTileset::drawFromAtlas(const SDL_Rect& srcRect, SDL_Surface* dstSurface, const SDL_Rect& dstRect) const
{
    //(one tile, or a part of one; anything else is drawn from the whole image)
    if (srcRect.x < 0 || srcRect.y < 0 || srcRect.w <= 0 || srcRect.h <= 0)
        return false;
    const int col = srcRect.x / TILESIZE, row = srcRect.y / TILESIZE;
    const int ox = srcRect.x - col * TILESIZE, oy = srcRect.y - row * TILESIZE;
    if (ox + srcRect.w > TILESIZE || oy + srcRect.h > TILESIZE)
        return false;
    const int slot = atlasSlot(col, row);
    if (slot < 0)
        return false;
    constexpr int PER_PAGE = ATLAS_PAGE_TILES * ATLAS_PAGE_TILES;
    const int px = (slot % PER_PAGE) % ATLAS_PAGE_TILES * TILESIZE, py = (slot % PER_PAGE) / ATLAS_PAGE_TILES * TILESIZE;
    m_atlasPages[static_cast<size_t>(slot / PER_PAGE)].draw(SDL_Rect {px + ox, py + oy, srcRect.w, srcRect.h}, dstSurface, dstRect);
    return true;
}


void CTileset::releaseFullImage()
{
    if (m_modified || !m_sprite_large)
        return;
    m_sprite_large = gfxSprite();
    m_fullReleased = true;
}


void CTileset::clearAtlas()
{
    m_atlasPages.clear();
    m_atlasSlots.clear();
    m_atlasCount = 0;
    m_fullReleased = false;
}


size_t CTileset::atlasBytes() const
{
    size_t bytes = 0;
    for (const gfxSprite& page : m_atlasPages) {
        if (const SDL_Surface* surface = page.getSurface())
            bytes += static_cast<size_t>(surface->pitch) * surface->h;
    }
    return bytes;
}


void CTileset::saveTileset() const
{
    assert(isLoaded());
    if (!isLoaded())
        return;

    const fs::path tileset_path = m_tileset_dir / "tileset.tls";
    s_savedCount++;
    BinaryFile tsf(tileset_path, "wb");
    if (!tsf.is_open()) {
        printf("ERROR: couldn't open tileset file to save tile types: %s\n", tileset_path.generic_string().c_str());
        return;
    }

    tsf.write_i32(m_tiletypes.size());

    for (TileType tiletype : m_tiletypes)
        tsf.write_i32(static_cast<int>(tiletype));

#if defined(__APPLE__)
    chmod(tileset_path.string().c_str(), S_IRWXU | S_IRWXG | S_IROTH);
#endif
}


/*********************************
*  CTilesetManager
*********************************/

const std::array<SDL_Rect, CTileset::MAX_TILES> CTilesetManager::s_rects_ingame = generateTilesetRects(TILESIZE);
const std::array<SDL_Rect, CTileset::MAX_TILES> CTilesetManager::s_rects_preview = generateTilesetRects(PREVIEWTILESIZE);
const std::array<SDL_Rect, CTileset::MAX_TILES> CTilesetManager::s_rects_thumb = generateTilesetRects(THUMBTILESIZE);

CTilesetManager::CTilesetManager(const fs::path& gfxPack)
{
    std::unordered_set<std::string> found_tileset_names;

    SubdirsIterator dir(convertPath("gfx/packs/tilesets", gfxPack) + '/');
    while (auto path = dir.next()) {
        CTileset tileset(*path);
        found_tileset_names.insert(tileset.name());
        m_tilesets.emplace_back(std::move(tileset));
    }

    //Add tilesets from the Classic pack to fill the gaps
    if (gfxPack.filename() != "Classic") {
        dir = SubdirsIterator(convertPath("gfx/packs/Classic/tilesets/"));
        while (auto path = dir.next()) {
            if (!found_tileset_names.contains(path->filename().string())) {
                CTileset tileset(*path);
                m_tilesets.emplace_back(std::move(tileset));
            }
        }
    }

    utils::sort(m_tilesets, [](const CTileset& a, const CTileset& b) {
        return a.name() < b.name();
    });

    const auto it = utils::find_if(m_tilesets, [](const CTileset& tileset){ return tileset.name() == "Classic"; });
    if (it != m_tilesets.cend()) {
        m_classicTilesetIndex = std::distance(m_tilesets.cbegin(), it);
    }
}


size_t CTilesetManager::indexFromName(const std::string& name) const
{
    for (size_t i = 0; i < m_tilesets.size(); i++) {
        if (m_tilesets[i].name() == name)
            return i;
    }

    return TILESETUNKNOWN;
}


void CTilesetManager::Draw(
    SDL_Surface* dstSurface, size_t iTilesetID, DrawSize drawsize,
    short iSrcTileCol, short iSrcTileRow,
    short iDstTileCol, short iDstTileRow)
{
    CTileset* tileset_ptr = tileset(iTilesetID);
    if (!tileset_ptr)
        return;

    const SDL_Rect& src_rect = rect(drawsize, iSrcTileCol, iSrcTileRow);
    const SDL_Rect& dst_rect = rect(drawsize, iDstTileCol, iDstTileRow);

    tileset_ptr->draw(drawsize, src_rect, dstSurface, dst_rect);
}


// ---- The worker of the menus' background map preview loads (see TilesetManager.h)

namespace {
std::atomic<bool> s_previewRunning {false};
std::atomic<SDL_ThreadID> s_previewWorker {0};
void (*s_previewWait)() = nullptr;
unsigned s_mainMapGeneration = 0;
} // namespace

bool mapPreviewOnWorker()
{
    const SDL_ThreadID worker = s_previewWorker;
    return worker != 0 && worker == SDL_GetCurrentThreadID();
}

void mapPreviewWaitForLoads()
{
    //(cheap when nothing loads: the tilesets call it for every tile drawn)
    if (s_previewRunning && s_previewWait && !mapPreviewOnWorker())
        s_previewWait();
}

void mapPreviewSettle()
{
    if (s_previewWait && !mapPreviewOnWorker())
        s_previewWait();
}

unsigned mainMapGeneration()
{
    return s_mainMapGeneration;
}

void bumpMainMapGeneration()
{
    ++s_mainMapGeneration;
}

void setMapPreviewWorker(bool onThisThread)
{
    s_previewWorker = onThisThread ? SDL_GetCurrentThreadID() : 0;
}

void setMapPreviewWaiter(void (*wait)())
{
    s_previewWait = wait;
}

void setMapPreviewRunning(bool running)
{
    s_previewRunning = running;
}

uint64_t takePreviewTilesetNs()
{
    return s_previewTilesetNs.exchange(0);
}

CTileset* CTilesetManager::tileset(size_t index)
{
    //(the main thread: a preview loading in the background uses the tilesets; it finishes first)
    mapPreviewWaitForLoads();
    if (index < m_tilesets.size()) {
#ifdef SMW_XBOX
        trackUse(index);
#endif
        m_tilesets[index].ensureLoaded();
        return &m_tilesets[index];
    }
    return nullptr;
}


void CTilesetManager::unloadImages()
{
    mapPreviewWaitForLoads();
    for (CTileset& tileset : m_tilesets) {
        if (!tileset.isModified())
            tileset.unload();
    }
}

void CTilesetManager::setAtlasActive(bool active)
{
    s_atlasActive = active;
}

void CTilesetManager::clearAtlases()
{
    mapPreviewWaitForLoads();
    for (CTileset& tileset : m_tilesets)
        tileset.clearAtlas();
}

void CTilesetManager::prepareAtlas(std::vector<TileRef> tiles)
{
    mapPreviewWaitForLoads();
    const Uint64 start = SDL_GetTicksNS();
    std::sort(tiles.begin(), tiles.end(), [](const TileRef& a, const TileRef& b) { return a.tileset < b.tileset; });
    size_t pages = 0;
    int used = 0;
    for (size_t i = 0; i < tiles.size();) {
        const short id = tiles[i].tileset;
        CTileset* set = tileset(static_cast<size_t>(id));
        for (; i < tiles.size() && tiles[i].tileset == id; i++) {
            if (set)
                set->atlasSlot(tiles[i].col, tiles[i].row);
        }
        if (set) {
            set->releaseFullImage();
            pages += set->atlasBytes();
            used++;
        }
    }
    platform::perfNote(std::format("tilesets: {} gathered onto {} KB of tile pages in {} ms, one at a time", used, pages / 1024,
        (SDL_GetTicksNS() - start) / 1000000));
}

void CTilesetManager::releaseFullImages()
{
    mapPreviewWaitForLoads();
    size_t freed = 0, pages = 0;
    for (CTileset& tileset : m_tilesets) {
        const size_t before = tileset.loadedBytes();
        tileset.releaseFullImage();
        freed += before - tileset.loadedBytes();
        pages += tileset.atlasBytes();
    }
    platform::perfNote(std::format("tilesets: {} KB of whole images let go, {} KB of tile pages kept", freed / 1024, pages / 1024));
}

void CTilesetManager::beginMap()
{
#ifdef SMW_XBOX
    m_map++;
#endif
}


#ifdef SMW_XBOX
void CTilesetManager::trackUse(size_t index)
{
    if (m_last_map.size() != m_tilesets.size())
        m_last_map.assign(m_tilesets.size(), m_map);
    m_last_map[index] = m_map;

    if (!m_recently_used.empty() && m_recently_used.back() == index)
        return;

    std::erase(m_recently_used, index);
    m_recently_used.push_back(index);

    // Over the budget: unload the least recently used tilesets that the
    // current map doesn't use. The callers only keep a tileset pointer for the
    // call at hand, so this is safe here. (The budget is only what's kept of
    // the others: counting the current map's too, a map whose own were over it
    // unloaded every other one at each switch between two tilesets, and the
    // menus' previews loaded them again and again.)
    size_t total = 0;
    for (size_t i : m_recently_used) {
        if (m_last_map[i] != m_map && !m_tilesets[i].isModified())
            total += m_tilesets[i].loadedBytes();
    }
    for (auto it = m_recently_used.begin(); total > MAX_LOADED_BYTES && it != m_recently_used.end();) {
        const size_t i = *it;
        if (m_last_map[i] == m_map || m_tilesets[i].isModified()) {
            ++it;
            continue;
        }
        total -= m_tilesets[i].loadedBytes();
        m_tilesets[i].unload();
        it = m_recently_used.erase(it);
    }

    // All of them over their cap: the least recently used go, the current map's too (not the one
    // used now, nor an edited one)
    size_t all = 0;
    for (size_t i : m_recently_used) {
        if (!m_tilesets[i].isModified())
            all += m_tilesets[i].loadedBytes();
    }
    for (auto it = m_recently_used.begin(); all > MAX_ALL_LOADED_BYTES && it != m_recently_used.end();) {
        const size_t i = *it;
        if (i == index || m_tilesets[i].isModified()) {
            ++it;
            continue;
        }
        all -= m_tilesets[i].loadedBytes();
        m_tilesets[i].unload();
        it = m_recently_used.erase(it);
    }
}

void CTilesetManager::freeAllBut(const CTileset* keep)
{
    for (auto it = m_recently_used.begin(); it != m_recently_used.end();) {
        CTileset& tileset = m_tilesets[*it];
        if (&tileset == keep || tileset.isModified()) {
            ++it;
            continue;
        }
        tileset.unload();
        it = m_recently_used.erase(it);
    }
}
#endif


const SDL_Rect& CTilesetManager::rect(DrawSize size, size_t col, size_t row)
{
    const size_t rect_idx = row * CTileset::MAX_TILES_PER_AXIS + col;
    return rect(size, rect_idx);
}


const SDL_Rect& CTilesetManager::rect(DrawSize size, size_t idx)
{
    switch (size) {
        case DrawSize::Ingame: return s_rects_ingame.at(idx);
        case DrawSize::Preview: return s_rects_preview.at(idx);
        case DrawSize::Thumbnail: return s_rects_thumb.at(idx);
    }
    return s_rects_ingame.at(idx);
}


void CTilesetManager::saveTilesets() const
{
    for (const CTileset& tileset : m_tilesets) {
        if (tileset.isLoaded() && tileset.isModified()) {
            tileset.saveTileset();
        }
    }
}
