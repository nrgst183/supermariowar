// Xbox SDL3 compatibility layer: SDL3_image (stb_image / stb_image_write).

#include <SDL3_image/SDL_image.h>

#include "sdl_internal.h"

#define STBI_NO_STDIO
#include "stb_image.h"
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
// (the system's reads, in big blocks: sdlx_open)
bool readFile(const char* path, std::vector<unsigned char>& out)
{
    void* file = sdlx_open(path, false);
    if (!file)
        return SDL_SetError("Couldn't open %s", path);
    const Sint64 size = sdlx_size(file);
    if (size <= 0) {
        sdlx_close(file);
        return SDL_SetError("Couldn't read %s", path);
    }
    out.resize(static_cast<size_t>(size));
    const bool ok = sdlx_read(file, out.data(), out.size());
    sdlx_close(file);
    if (!ok)
        return SDL_SetError("Couldn't read %s", path);
    return true;
}

void writeToFile(void* context, void* data, int size)
{
    fwrite(data, 1, static_cast<size_t>(size), static_cast<FILE*>(context));
}

// ---- Images: decoded from their files each time, nothing kept on the cache drive. The game runs from
// the hard disk (its files copied there): a decoded copy read from the same disk was no faster than
// the PNG read and decoded (the startup's sprites are 376 KB of PNG, about half a second to decode),
// and writing the copies made a first boot several seconds slower (and left half-written ones when
// the console was switched off right after: a black menu backdrop, a broken skin)
std::atomic<int> s_testDecoded {0};    // (SDL_XboxTakeImageCounts)
} // namespace


void SDL_XboxTakeImageCounts(int* decoded, int* cached)
{
    if (decoded)
        *decoded = s_testDecoded.exchange(0);
    if (cached)
        *cached = 0;    //(nothing is cached any more)
}

int IMG_Version(void)
{
    return SDL_VERSIONNUM(SDL_IMAGE_MAJOR_VERSION, SDL_IMAGE_MINOR_VERSION, SDL_IMAGE_MICRO_VERSION);
}

SDL_Surface* IMG_Load(const char* file)
{
    if (!file) {
        SDL_SetError("Parameter 'file' is invalid");
        return nullptr;
    }

    SDL_XboxLoadStats& stats = g_sdlx_image_stats;

    Uint64 t = sdlx_ticks_ns();

    t = sdlx_ticks_ns();
    std::vector<unsigned char> data;
    if (!readFile(file, data))
        return nullptr;
    stats.discReads++;
    stats.discReadNs += sdlx_ticks_ns() - t;
    stats.discReadBytes += data.size();

    t = sdlx_ticks_ns();
    int w = 0, h = 0, channels = 0;
    unsigned char* rgba = stbi_load_from_memory(data.data(), static_cast<int>(data.size()), &w, &h, &channels, 4);
    if (!rgba) {
        SDL_SetError("Couldn't decode %s: %s", file, stbi_failure_reason());
        return nullptr;
    }
    // Free the file data before allocating the surface (big backgrounds)
    std::vector<unsigned char>().swap(data);

    //(the decoded pixels become the surface's, made ARGB in place: a second copy of a big image (4 MB
    //for a 1024x1024 one) was more than the 64 MB had free in a match's loading)
    bool opaque = true;
    Uint32* px = reinterpret_cast<Uint32*>(rgba);
    const size_t count = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < count; i++) {
        const unsigned char* p = rgba + i * 4;
        const Uint32 argb = (static_cast<Uint32>(p[3]) << 24) | (static_cast<Uint32>(p[0]) << 16) | (static_cast<Uint32>(p[1]) << 8) | p[2];
        opaque = opaque && p[3] == 255;
        px[i] = argb;
    }
    SDL_Surface* surface = sdlx_adopt_pixels(w, h, rgba);
    if (!surface) {
        stbi_image_free(rgba);
        return nullptr;
    }
    sdlx_surface_name(surface, file);

    // Opaque images don't need blending (as in SDL_image, where an image
    // without an alpha channel loads into a format without alpha). This also
    // goes for PNGs with an alpha channel that is opaque everywhere: their
    // blits become plain copies. The game turns blending on when it sets a
    // color key or an alpha.
    if (opaque)
        surface->blend_mode = SDL_BLENDMODE_NONE;
    stats.decodes++;
    s_testDecoded++;
    stats.decodeNs += sdlx_ticks_ns() - t;

    return surface;
}

bool IMG_SavePNG(SDL_Surface* surface, const char* file)
{
    if (!surface || !surface->pixels || !file)
        return SDL_SetError("Invalid surface or file");
    if (SDL_BYTESPERPIXEL(surface->format) == 2) {
        //(the screen and the compact images: 16 bits a pixel)
        SDL_Surface* wide = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_ARGB8888);
        if (!wide)
            return false;
        const bool ok = IMG_SavePNG(wide, file);
        SDL_DestroySurface(wide);
        return ok;
    }

    std::vector<unsigned char> rgba(static_cast<size_t>(surface->w) * surface->h * 4);
    unsigned char* dst = rgba.data();
    const bool alpha = surface->format == SDL_PIXELFORMAT_ARGB8888;
    for (int y = 0; y < surface->h; y++) {
        const Uint32* src = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(surface->pixels) + static_cast<size_t>(y) * surface->pitch);
        for (int x = 0; x < surface->w; x++, dst += 4) {
            const Uint32 p = src[x];
            dst[0] = static_cast<unsigned char>(p >> 16);
            dst[1] = static_cast<unsigned char>(p >> 8);
            dst[2] = static_cast<unsigned char>(p);
            dst[3] = alpha ? static_cast<unsigned char>(p >> 24) : 255;
        }
    }

    FILE* out = fopen(file, "wb");
    if (!out)
        return SDL_SetError("Couldn't open %s for writing", file);
    const int ok = stbi_write_png_to_func(writeToFile, out, surface->w, surface->h, 4, rgba.data(), surface->w * 4);
    fclose(out);
    if (!ok)
        return SDL_SetError("Couldn't encode %s", file);
    return true;
}
