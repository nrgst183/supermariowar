// Xbox SDL3 compatibility layer: window, renderer and texture on Direct3D 8.
//
// The game renders on the CPU into a 640x480 surface, uploads it into a
// streaming texture and presents it. Here presenting copies the frame into a
// linear D3D texture (two, used in turns, so the CPU doesn't wait for the GPU
// to finish with the last one) and draws it as one full-screen quad. Writing
// into the back buffer from the CPU instead is very slow (on xemu at least:
// ~170 ms per frame).

#include <xtl.h>
#include <xgraphics.h>

#include "sdl_internal.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

struct SDL_Window {
    int w = 640;
    int h = 480;
    SDL_WindowFlags flags = SDL_WINDOW_FULLSCREEN;
};

struct SDL_Renderer {
    SDL_Window* window = nullptr;
    D3DDevice* device = nullptr;
    int vsync = 1;
    D3DCOLOR clear_color = D3DCOLOR_XRGB(0, 0, 0);
    SDL_Texture* pending = nullptr;  // texture to present
    SDL_FRect dst {0, 0, 0, 0};      // where (w 0: the whole screen)
};

struct SDL_Texture {
    SDL_Renderer* renderer = nullptr;
    int w = 0;
    int h = 0;
    int bpp = 4;    // 4: X8R8G8B8; 2: the screen's ARGB1555 (shown as X1R5G5B5)
    int pitch = 0;
    Uint32* pixels = nullptr;
    // A whole-texture update only remembers the source (the game's screen
    // surface, which lives for the whole game); presenting copies straight
    // from there, saving a full-screen copy per frame
    const void* source = nullptr;
    int source_pitch = 0;
};

SdlxProfile g_sdlx_profile;
bool g_sdlx_overlay = false;
int g_sdlx_back_buffers = 0;
bool g_sdlx_no_audio = false;
bool g_sdlx_fresh_cache = false;
int g_sdlx_wanted_back_buffers = 1;
int g_sdlx_video_mode = 0;
bool g_sdlx_video_forced = false;
char g_sdlx_video_desc[96] = "";    // the mode chosen, and the dashboard's settings it came from (the test report)    // (1: double buffering, 2: triple; the overlay shows it)

namespace {
constexpr int k_screen_w = 640;
constexpr int k_screen_h = 480;

SDL_Window* g_window = nullptr;
bool g_device_up = false;
// The display: its size (the back buffer's), and where the game's 640 x 480 picture goes on it (all of
// it in 480 lines; 4:3 in the middle of an HD mode)
int g_out_w = k_screen_w, g_out_h = k_screen_h;
float g_pic_x = 0, g_pic_y = 0, g_pic_w = k_screen_w, g_pic_h = k_screen_h;
D3DTexture* g_frame_textures[2] = {nullptr, nullptr};
D3DTexture* g_frame_textures16[2] = {nullptr, nullptr};    //(a 16-bit frame's: an editor's own screens)
int g_frame_index = 0;

// The game's screen surface, in memory the GPU reads as a texture (see
// SDL_XboxGetScreenPixels): presenting it needs no copy
void* g_screen_pixels = nullptr;
int g_screen_pitch = 0;
D3DTexture g_screen_texture;

struct QuadVertex {
    float x, y, z, rhw;
    float u, v;
};
constexpr DWORD k_quad_fvf = D3DFVF_XYZRHW | D3DFVF_TEX1;
SDL_Renderer* g_renderer = nullptr;
SDL_DisplayMode g_display_mode {};

float displayRefreshRate()
{
    if (XGetVideoStandard() == XC_VIDEO_STANDARD_PAL_I && !(XGetVideoFlags() & XC_VIDEO_FLAGS_PAL_60Hz))
        return 50.0f;
    return 60.0f;
}


struct Mode {
    int w, h;
    DWORD flags;
    const char* name;
};
D3DPRESENT_PARAMETERS g_pp;    // the mode the device has (a reset starts from it: SDL_XboxSetVideoMode)

// The modes to try, the best first, up to `wanted` lines (0: the best there is); the last one, 480
// lines, is always there
int videoModes(Mode* modes, int wanted)
{
    //The mode: a 4:3 TV gets 480 lines, the game's 640 x 480 picture on them pixel for pixel, unscaled
    //(progressive if the dashboard allows 480p). A widescreen one gets the highest HD mode the dashboard
    //allows, up to --xbox-video's (1080, 720 or 480): 1080i (the picture 2.25 times, 1440 x 1080) or
    //720p (1.5 times, 960 x 720), area scaled (drawArea), square pixels, black bars at the sides.
    //(1080i's two 1920 x 1080 buffers are 8.3 MB of the 64, 4.6 more than 720p's: a console without
    //the room for them gets the next mode down)
    const DWORD videoFlags = XGetVideoFlags();
    const bool ntsc = XGetVideoStandard() != XC_VIDEO_STANDARD_PAL_I;
    if (wanted <= 0)
        wanted = 1080;
    int modeCount = 0;
    const bool widescreenTv = (videoFlags & XC_VIDEO_FLAGS_WIDESCREEN) != 0;
    if (ntsc && widescreenTv && wanted >= 1080 && (videoFlags & XC_VIDEO_FLAGS_HDTV_1080i))
        modes[modeCount++] = {1920, 1080, D3DPRESENTFLAG_INTERLACED | D3DPRESENTFLAG_WIDESCREEN, "1080i"};
    if (ntsc && widescreenTv && wanted >= 720 && (videoFlags & XC_VIDEO_FLAGS_HDTV_720p))
        modes[modeCount++] = {1280, 720, D3DPRESENTFLAG_PROGRESSIVE | D3DPRESENTFLAG_WIDESCREEN, "720p"};
    //(480 lines on a TV the dashboard says is widescreen, without 720p: a widescreen signal, the 4:3
    //picture narrowed in the middle of it, which the TV stretches back to its shape)
    const DWORD wide480 = (videoFlags & XC_VIDEO_FLAGS_WIDESCREEN) ? static_cast<DWORD>(D3DPRESENTFLAG_WIDESCREEN) : 0u;
    modes[modeCount++] = {k_screen_w, k_screen_h, ((videoFlags & XC_VIDEO_FLAGS_HDTV_480p) ? static_cast<DWORD>(D3DPRESENTFLAG_PROGRESSIVE) : 0u) | wide480,
        (videoFlags & XC_VIDEO_FLAGS_HDTV_480p) ? "480p" : "480i"};
    return modeCount;
}

void modeSet(const D3DPRESENT_PARAMETERS& pp);

bool createDevice(SDL_Renderer* renderer)
{
    Direct3D* d3d = Direct3DCreate8(D3D_SDK_VERSION);
    if (!d3d)
        return SDL_SetError("Direct3DCreate8 failed");

    D3DPRESENT_PARAMETERS pp;
    ZeroMemory(&pp, sizeof(pp));
    Mode modes[3];
    const int modeCount = videoModes(modes, g_sdlx_video_mode);
    pp.BackBufferWidth = modes[0].w;
    pp.BackBufferHeight = modes[0].h;
    //(16 bits a pixel, as the original game's screen (SDL 1.2's libSDLx, 16-bit): the front and back
    //buffers in half the memory of the 64 MB; the frame is drawn into them dithered)
    pp.BackBufferFormat = D3DFMT_R5G6B5;
    //(double buffering: one back buffer, 600 KB fewer of the 64 MB; tried on the console against
    //triple, it looked as smooth. The present's fence waits for the refresh each frame (asleep:
    //the map preview worker gets that time), and a frame a little over 16.7 ms takes two. Triple
    //buffering (2, the disc's --xbox-buffers 2) would let the one queued make that up)
    pp.BackBufferCount = static_cast<UINT>(g_sdlx_wanted_back_buffers);
    pp.Windowed = FALSE;
    pp.EnableAutoDepthStencil = FALSE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER | modes[0].flags;
    pp.FullScreen_RefreshRateInHz = static_cast<UINT>(displayRefreshRate());
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;

    // 2D only: a small push buffer is enough
    Direct3D_SetPushBufferSize(256 * 1024, (256 * 1024) / 16);

    HRESULT hr = Direct3D_CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, NULL,
        D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &renderer->device);
    //(an HD mode that can't be had (its buffers' memory, say): the next one down)
    int mode = 0;
    while (FAILED(hr) && mode + 1 < modeCount) {
        sdlx_log("[xbox] No %s (0x%08x): %s\n", modes[mode].name, static_cast<unsigned>(hr), modes[mode + 1].name);
        mode++;
        pp.BackBufferWidth = modes[mode].w;
        pp.BackBufferHeight = modes[mode].h;
        pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER | modes[mode].flags;
        hr = Direct3D_CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, NULL,
            D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &renderer->device);
    }
    if (FAILED(hr)) {
        // Retry without progressive scan
        pp.Flags &= ~D3DPRESENTFLAG_PROGRESSIVE;
        hr = Direct3D_CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, NULL,
            D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &renderer->device);
    }
    if (FAILED(hr)) {
        // Retry in 32 bits
        sdlx_log("[xbox] No 16-bit back buffers (0x%08x): 32-bit\n", static_cast<unsigned>(hr));
        pp.BackBufferFormat = D3DFMT_X8R8G8B8;
        hr = Direct3D_CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, NULL,
            D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &renderer->device);
    }
    if (FAILED(hr)) {
        // Retry with one back buffer (double buffering)
        sdlx_log("[xbox] No triple buffering (0x%08x): one back buffer\n", static_cast<unsigned>(hr));
        pp.BackBufferCount = 1;
        hr = Direct3D_CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, NULL,
            D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &renderer->device);
    }
    g_sdlx_back_buffers = static_cast<int>(pp.BackBufferCount);
    if (FAILED(hr))
        return SDL_SetError("Direct3D_CreateDevice failed (0x%08x)", static_cast<unsigned>(hr));
    g_device_up = true;
    g_pp = pp;
    modeSet(pp);
    return true;
}

// The device in the mode `pp` (created, or reset into it): where the picture goes, the drawing's state
void modeSet(const D3DPRESENT_PARAMETERS& pp)
{
    const DWORD videoFlags = XGetVideoFlags();
    //(the picture: 4:3, as tall as the display, in the middle; 480 lines widescreen: three quarters of
    //its width, which the TV stretches to 16:9)
    g_out_w = static_cast<int>(pp.BackBufferWidth);
    g_out_h = static_cast<int>(pp.BackBufferHeight);
    g_pic_h = static_cast<float>(g_out_h);
    if (g_out_h == k_screen_h)
        g_pic_w = (pp.Flags & D3DPRESENTFLAG_WIDESCREEN) ? static_cast<float>(g_out_w) * 0.75f : static_cast<float>(g_out_w);
    else
        g_pic_w = static_cast<float>(g_out_h) * 4.0f / 3.0f;
    g_pic_x = (static_cast<float>(g_out_w) - g_pic_w) * 0.5f;
    g_pic_y = 0.0f;
    snprintf(g_sdlx_video_desc, sizeof(g_sdlx_video_desc), "%d x %d%s%s (dashboard: %s%s%s%s)", g_out_w, g_out_h,
        (pp.Flags & D3DPRESENTFLAG_INTERLACED) ? " interlaced" : (pp.Flags & D3DPRESENTFLAG_PROGRESSIVE) ? " progressive" : "",
        (pp.Flags & D3DPRESENTFLAG_WIDESCREEN) ? " widescreen" : "",
        (videoFlags & XC_VIDEO_FLAGS_HDTV_480p) ? "480p " : "", (videoFlags & XC_VIDEO_FLAGS_HDTV_720p) ? "720p " : "",
        (videoFlags & XC_VIDEO_FLAGS_HDTV_1080i) ? "1080i " : "", (videoFlags & XC_VIDEO_FLAGS_WIDESCREEN) ? "widescreen" : "4:3");
    sdlx_log("[xbox] Video: %s\n", g_sdlx_video_desc);

    D3DVIEWPORT8 vp;
    ZeroMemory(&vp, sizeof(vp));
    vp.Width = static_cast<DWORD>(g_out_w);
    vp.Height = static_cast<DWORD>(g_out_h);
    vp.MaxZ = 1.0f;
    D3DDevice_SetViewport(&vp);

    // Soften the flicker of an interlaced SD picture (480i); a progressive one, and 1080i, are shown as
    // drawn (the filter blends each line with its neighbors: 480p would no longer be pixel for pixel,
    // and 1080i's lines are fine enough not to flicker)
    D3DDevice_SetFlickerFilter((pp.Flags & D3DPRESENTFLAG_PROGRESSIVE) || g_out_h > k_screen_h ? 0 : 1);
    D3DDevice_SetSoftDisplayFilter(FALSE);

    // The frame textures (linear, not swizzled, so the CPU can write them directly; addressed in
    // texels, 0..640, 0..480) are made when first needed: a game drawing straight into the screen's
    // memory (SDL_XboxGetScreenPixels) never needs them, and they're 2.4 MB of the 64

    // Fixed pipeline state for drawing a textured, pre-transformed quad
    D3DDevice_SetVertexShader(k_quad_fvf);
    D3DDevice_SetRenderState(D3DRS_ZENABLE, FALSE);
    D3DDevice_SetRenderState(D3DRS_LIGHTING, FALSE);
    D3DDevice_SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    D3DDevice_SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    D3DDevice_SetRenderState(D3DRS_DITHERENABLE, TRUE);    //(the 16-bit back buffer: less banding)
    D3DDevice_SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    D3DDevice_SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    D3DDevice_SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    D3DDevice_SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    D3DDevice_SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
    D3DDevice_SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    D3DDevice_SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    D3DDevice_SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    D3DDevice_SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    D3DDevice_SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

    D3DDevice_Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
    D3DDevice_Swap(0);
}

SDL_FRect g_dst {0, 0, 0, 0};    // the present's quad (w 0: the whole screen)

// `inset`: texels kept off each edge of the texture (a filtered, scaled draw: its edge pixels would
// otherwise blend in what lies past the picture: a pink line along the right and bottom edges)
void drawTextured(D3DTexture* texture, float x0, float y0, float x1, float y1, float u1, float v1, float inset = 0.0f)
{
    const float u0 = inset, v0 = inset;
    u1 -= inset;
    v1 -= inset;
    const QuadVertex quad[4] = {
        {x0, y0, 0.0f, 1.0f, u0, v0},
        {x1, y0, 0.0f, 1.0f, u1, v0},
        {x1, y1, 0.0f, 1.0f, u1, v1},
        {x0, y1, 0.0f, 1.0f, u0, v1},
    };
    D3DDevice_SetTexture(0, reinterpret_cast<D3DBaseTexture*>(texture));
    D3DDevice_DrawVerticesUP(D3DPT_QUADLIST, 4, quad, sizeof(QuadVertex));
    D3DDevice_SetTexture(0, NULL);
}

void setViewport(int w, int h)
{
    D3DVIEWPORT8 vp;
    ZeroMemory(&vp, sizeof(vp));
    vp.Width = static_cast<DWORD>(w);
    vp.Height = static_cast<DWORD>(h);
    vp.MaxZ = 1.0f;
    D3DDevice_SetViewport(&vp);
}

// An HD mode's scaling: area scaling, 1.5 times at 720 lines, 2.25 at 1080. At 1.5 every 2 of the
// picture's pixels make 3 of the screen's: each its own, and the one between them half of each. The
// strokes all as wide, the edges hard but for that one part pixel (point sampled, a pixel was 1 or 2 wide
// in turn: small text came out uneven; filtered, all of it was soft). In two passes, each of strips
// sampling a pixel's middle or the line between two (a linear filter there: each by how much of the
// screen's pixel it covers): across into a texture as wide as the picture on the screen and 480 high
// (960: 0.9 MB, 1440: 1.4 MB), then down onto the screen.
constexpr int k_area_max_w = 1440;                // 1080 lines' picture: 1080 * 4 / 3
constexpr int k_strips_max = k_area_max_w;        // the strips of a pass: up to 1440 across, 1080 down
int g_area_w = 0;                                 // the texture's width: the picture's on this screen
D3DTexture* g_area = nullptr;
D3DSurface* g_areaSurface = nullptr;
bool g_areaTried = false;

bool areaTarget()
{
    if (!g_areaTried) {
        g_areaTried = true;
        g_area_w = SDL_min(g_out_h * 4 / 3, k_area_max_w);
        g_area = D3DDevice_CreateTexture2(g_area_w, k_screen_h, 1, 1, D3DUSAGE_RENDERTARGET, D3DFMT_LIN_R5G6B5, D3DRTYPE_TEXTURE);
        if (g_area)
            g_areaSurface = D3DTexture_GetSurfaceLevel2(g_area, 0);
        if (!g_areaSurface)
            sdlx_log("[xbox] No room for the area scaling's texture: the picture point sampled\n");
    }
    return g_areaSurface != nullptr;
}

// Where output pixel `n` of `count` (the source's `sourceCount` pixels scaled to them: 1 times or more,
// so that an output pixel covers at most two) samples the source, in texels: in one source pixel, its
// middle; over the line between two, the point between their middles that weights each by how much of
// the output pixel it covers (the linear filter's two texels). 1.5 times: a middle, the line, the next middle
float areaSample(int n, int count, int sourceCount)
{
    const double scale = static_cast<double>(count) / sourceCount;
    const double from = n / scale, to = (n + 1) / scale;    // the source span this output pixel covers
    const double line = std::floor(from) + 1.0;              // the next line between source pixels
    if (to <= line + 1e-9)
        return static_cast<float>(std::floor(from) + 0.5);
    const double right = (to - line) * scale;    // the part of it past the line
    return static_cast<float>(line - 0.5 + right);
}

// The two passes' strips, made once in vertex buffers the GPU reads from (remade only when the
// picture's place changes: the screen size). Made each frame and copied into the push buffer
// (DrawVerticesUP: 160 KB a frame, 1,680 strips' sampling worked out in doubles) they took enough
// of the frame's time to make a busy menu lag
struct Strips {
    D3DVertexBuffer* buffer = nullptr;
    int quads = 0;
    int x = -1, y = -1, w = -1, h = -1;    // what they were made for
};
Strips g_columns, g_rows;

// `count` strips, across (columns: x varies, u fixed) or down (rows), each one output pixel wide,
// from a source `sourceCount` pixels wide (or high); false if there's no room for them
bool makeStrips(Strips& strips, bool columns, int count, int sourceCount, float x0, float y0, float length, float texLength)
{
    if (!strips.buffer) {
        strips.buffer = D3DDevice_CreateVertexBuffer2(static_cast<UINT>(k_strips_max * 4 * sizeof(QuadVertex)));
        if (!strips.buffer)
            return false;
    } else {
        D3DDevice_BlockUntilIdle();    //(remade while the GPU might still draw from it: rare, a screen size change)
    }
    auto* quads = reinterpret_cast<QuadVertex*>(D3DVertexBuffer_Lock2(strips.buffer, 0));
    int n = 0;
    for (int k = 0; k < count && k < k_strips_max; k++) {
        const float s = areaSample(k, count, sourceCount);
        if (columns) {
            const float x = x0 + static_cast<float>(k);
            quads[n++] = {x, y0, 0.0f, 1.0f, s, 0.0f};
            quads[n++] = {x + 1.0f, y0, 0.0f, 1.0f, s, 0.0f};
            quads[n++] = {x + 1.0f, y0 + length, 0.0f, 1.0f, s, texLength};
            quads[n++] = {x, y0 + length, 0.0f, 1.0f, s, texLength};
        } else {
            const float y = y0 + static_cast<float>(k);
            quads[n++] = {x0, y, 0.0f, 1.0f, 0.0f, s};
            quads[n++] = {x0 + length, y, 0.0f, 1.0f, texLength, s};
            quads[n++] = {x0 + length, y + 1.0f, 0.0f, 1.0f, texLength, s};
            quads[n++] = {x0, y + 1.0f, 0.0f, 1.0f, 0.0f, s};
        }
    }
    strips.quads = n / 4;
    return true;
}

void drawStrips(const Strips& strips, D3DTexture* texture)
{
    D3DDevice_SetTexture(0, reinterpret_cast<D3DBaseTexture*>(texture));
    D3DDevice_SetStreamSource(0, strips.buffer, sizeof(QuadVertex));
    D3DDevice_DrawVertices(D3DPT_QUADLIST, 0, static_cast<UINT>(strips.quads * 4));
    D3DDevice_SetStreamSource(0, NULL, 0);
    D3DDevice_SetTexture(0, NULL);
}

// The strips for the picture at (x, y), `w` x `h`, made if they aren't yet; false if there's no room
bool areaStrips(int x, int y, int w, int h)
{
    if (g_columns.w != w) {
        if (!makeStrips(g_columns, true, w, k_screen_w, -0.5f, -0.5f, static_cast<float>(k_screen_h), static_cast<float>(k_screen_h)))
            return false;
        g_columns.w = w;
    }
    if (g_rows.x != x || g_rows.y != y || g_rows.w != w || g_rows.h != h) {
        if (!makeStrips(g_rows, false, h, k_screen_h, static_cast<float>(x) - 0.5f, static_cast<float>(y) - 0.5f, static_cast<float>(w),
                static_cast<float>(w)))
            return false;
        g_rows.x = x, g_rows.y = y, g_rows.w = w, g_rows.h = h;
    }
    return true;
}

// The 640 x 480 picture onto the screen's `w` x `h` pixels at (x, y) (whole pixels, up to 960 x 720 or
// 1440 x 1080: 1.5 or 2.25 times, or less with the screen size smaller for a TV's overscan)
void drawArea(D3DTexture* texture)
{
    D3DDevice_SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
    D3DDevice_SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
    //(across: 640 to w, into the texture, the lines as they are)
    D3DSurface* screen = D3DDevice_GetRenderTarget2();
    D3DDevice_SetRenderTarget(g_areaSurface, NULL);
    setViewport(g_area_w, k_screen_h);
    drawStrips(g_columns, texture);
    D3DDevice_SetRenderTarget(screen, NULL);
    if (screen)
        D3DResource_Release(reinterpret_cast<D3DResource*>(screen));
    setViewport(g_out_w, g_out_h);
    //(down: 480 to h, onto the screen)
    drawStrips(g_rows, g_area);
}

// The device reset into the best mode up to `wanted` lines (0: the best there is): the area scaling's
// texture, sized for a mode, goes (made again when first drawn); no mode that can be had: the one it was
bool resetVideo(int wanted)
{
    if (!g_device_up)
        return false;
    D3DDevice_BlockUntilIdle();
    if (g_areaSurface)
        D3DResource_Release(reinterpret_cast<D3DResource*>(g_areaSurface));
    if (g_area)
        D3DResource_Release(reinterpret_cast<D3DResource*>(g_area));
    g_areaSurface = nullptr;
    g_area = nullptr;
    g_areaTried = false;
    g_area_w = 0;
    g_columns.w = -1;
    g_rows.x = g_rows.y = g_rows.w = g_rows.h = -1;

    Mode modes[3];
    const int count = videoModes(modes, wanted);
    for (int i = 0; i < count; i++) {
        D3DPRESENT_PARAMETERS pp = g_pp;
        pp.BackBufferWidth = static_cast<UINT>(modes[i].w);
        pp.BackBufferHeight = static_cast<UINT>(modes[i].h);
        pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER | modes[i].flags;
        const HRESULT hr = D3DDevice_Reset(&pp);
        if (SUCCEEDED(hr)) {
            g_pp = pp;
            modeSet(pp);
            return i == 0;    //(the best of them; a later one: there was no room for the better)
        }
        sdlx_log("[xbox] No %s (0x%08x)\n", modes[i].name, static_cast<unsigned>(hr));
    }
    D3DDevice_Reset(&g_pp);
    modeSet(g_pp);
    return false;
}

void drawQuad(D3DTexture* texture)
{
    // One quad over the screen; -0.5 lines the texels up with the pixels. A smaller one (a TV's
    // overscan, gfx_setscreenscale), or an HD mode's (the 640 x 480 picture scaled up, bars at the
    // sides): the border black, and the picture filtered, not point sampled
    const bool hd = g_out_w != k_screen_w || g_out_h != k_screen_h;
    const bool narrowed = !hd && g_pic_w != static_cast<float>(g_out_w);    //(480 lines widescreen)
    const bool scaled = hd || narrowed || (g_dst.w > 0 && (g_dst.w < k_screen_w || g_dst.h < k_screen_h));
    const bool inset = g_dst.w > 0 && (g_dst.w < k_screen_w || g_dst.h < k_screen_h);
    const float sx = g_pic_w / static_cast<float>(k_screen_w), sy = g_pic_h / static_cast<float>(k_screen_h);
    const float x0 = g_pic_x + (inset ? g_dst.x : 0.0f) * sx - 0.5f, y0 = g_pic_y + (inset ? g_dst.y : 0.0f) * sy - 0.5f;
    const float x1 = g_pic_x + (inset ? g_dst.x + g_dst.w : static_cast<float>(k_screen_w)) * sx - 0.5f;
    const float y1 = g_pic_y + (inset ? g_dst.y + g_dst.h : static_cast<float>(k_screen_h)) * sy - 0.5f;
    if (scaled) {
        D3DDevice_Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
        D3DDevice_SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
        D3DDevice_SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
    }
    const float u1 = static_cast<float>(k_screen_w), v1 = static_cast<float>(k_screen_h);

    D3DDevice_BeginScene();
    //(720 or 1080 lines: the picture area scaled (drawArea): 1.5 or 2.25 times, or less with a smaller
    //screen size (a TV's overscan: 95%, 90%), even and sharp either way. With no room for its texture:
    //point sampled)
    const int areaX = static_cast<int>(x0 + 1.0f), areaY = static_cast<int>(y0 + 1.0f);    //(x0, y0: a pixel's edge, -0.5)
    const int areaW = static_cast<int>(x1 - x0 + 0.5f), areaH = static_cast<int>(y1 - y0 + 0.5f);
    const bool areaFits = hd && areaW >= k_screen_w && areaW <= k_area_max_w && areaH >= k_screen_h && areaH <= g_out_h;
    if (areaFits && areaTarget() && areaW <= g_area_w && areaStrips(areaX, areaY, areaW, areaH)) {
        drawArea(texture);
    } else if (hd) {
        D3DDevice_SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
        D3DDevice_SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
        drawTextured(texture, x0, y0, x1, y1, u1, v1);
    } else {
        drawTextured(texture, x0, y0, x1, y1, u1, v1, scaled ? 0.5f : 0.0f);
    }
    D3DDevice_EndScene();
    if (scaled) {
        D3DDevice_SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
        D3DDevice_SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    }
}

// Draws the frame; returns a fence to wait on before the game may draw into
// the frame's memory again (0: none needed)
DWORD presentTexture(const SDL_Texture* texture)
{
    const Uint8* src = texture->source ? static_cast<const Uint8*>(texture->source) : reinterpret_cast<const Uint8*>(texture->pixels);
    const int src_pitch = texture->source ? texture->source_pitch : texture->pitch;

    // The game drew straight into the screen texture: no copy
    if (g_screen_pixels && src == g_screen_pixels && texture->w == k_screen_w && texture->h == k_screen_h) {
        sdlx_overlay_draw(static_cast<Uint8*>(g_screen_pixels), g_screen_pitch, 2);
        // The memory is cached (fast for the CPU's drawing, which also reads it
        // to blend), and the GPU doesn't see the CPU's caches: write them back
        __asm__ volatile("wbinvd" ::: "memory");
        drawQuad(&g_screen_texture);
        return D3DDevice_InsertFence();
    }

    // Otherwise copy the frame into one of the frame textures (used in turns; in the frame's format)
    const bool small = texture->bpp == 2;
    D3DTexture*& slot = (small ? g_frame_textures16 : g_frame_textures)[g_frame_index];
    if (!slot)
        slot = D3DDevice_CreateTexture2(k_screen_w, k_screen_h, 1, 1, 0, small ? D3DFMT_LIN_X1R5G5B5 : D3DFMT_LIN_X8R8G8B8, D3DRTYPE_TEXTURE);
    D3DTexture* frame = slot;
    g_frame_index ^= 1;
    if (!frame)
        return 0;

    // Waits if the GPU still draws from this texture (two frames ago)
    D3DLOCKED_RECT locked;
    locked.pBits = nullptr;
    D3DTexture_LockRect(frame, 0, &locked, NULL, 0);
    if (locked.pBits) {
        auto* dst = static_cast<Uint8*>(locked.pBits);
        const int w = SDL_min(texture->w, k_screen_w);
        const int h = SDL_min(texture->h, k_screen_h);
        if (locked.Pitch == src_pitch && w == k_screen_w) {
            memcpy(dst, src, static_cast<size_t>(src_pitch) * h);
        } else {
            for (int y = 0; y < h; y++)
                memcpy(dst + static_cast<size_t>(y) * locked.Pitch, src + static_cast<size_t>(y) * src_pitch, static_cast<size_t>(w) * texture->bpp);
        }
        sdlx_overlay_draw(dst, locked.Pitch, texture->bpp);
    }
    D3DTexture_UnlockRect(frame, 0);

    drawQuad(frame);
    return 0;
}
} // namespace


bool SDL_XboxSetVideoMode(int lines)
{
    //(a disc's --xbox-video (a test's): it stays; the same as now: nothing to do)
    if (g_sdlx_video_forced || lines == g_sdlx_video_mode)
        return true;
    g_sdlx_video_mode = lines;
    return resetVideo(lines);
}

const char* SDL_XboxVideoDescription(void)
{
    return g_sdlx_video_desc;
}

void sdlx_video_quit()
{
    // The display stays up until the title exits; nothing to tear down
}

void sdlx_video_shutdown()
{
    if (!g_device_up)
        return;
    D3DDevice_BlockUntilIdle();
    D3DDevice_PersistDisplay();
}


/* ---- Window -------------------------------------------------------------- */

SDL_Window* SDL_CreateWindow(const char* title, int w, int h, SDL_WindowFlags flags)
{
    (void)title;
    (void)flags;
    if (g_window)
        return g_window;
    g_window = new SDL_Window();
    g_window->w = w > 0 ? w : k_screen_w;
    g_window->h = h > 0 ? h : k_screen_h;
    return g_window;
}

void SDL_DestroyWindow(SDL_Window* window)
{
    if (window && window == g_window) {
        delete g_window;
        g_window = nullptr;
    }
}

SDL_WindowID SDL_GetWindowID(SDL_Window* window)
{
    return window ? 1 : 0;
}

SDL_WindowFlags SDL_GetWindowFlags(SDL_Window* window)
{
    return window ? window->flags : 0;
}

bool SDL_SetWindowTitle(SDL_Window* window, const char* title)
{
    (void)window;
    (void)title;
    return true;
}

bool SDL_SetWindowFullscreen(SDL_Window* window, bool fullscreen)
{
    (void)fullscreen;
    // Always fullscreen on a TV
    if (window)
        window->flags |= SDL_WINDOW_FULLSCREEN;
    return true;
}

SDL_DisplayID SDL_GetDisplayForWindow(SDL_Window* window)
{
    (void)window;
    return 1;
}

const SDL_DisplayMode* SDL_GetCurrentDisplayMode(SDL_DisplayID displayID)
{
    (void)displayID;
    g_display_mode.displayID = 1;
    g_display_mode.format = SDL_PIXELFORMAT_XRGB8888;
    g_display_mode.w = k_screen_w;
    g_display_mode.h = k_screen_h;
    g_display_mode.pixel_density = 1.0f;
    g_display_mode.refresh_rate = displayRefreshRate();
    g_display_mode.refresh_rate_numerator = static_cast<int>(g_display_mode.refresh_rate);
    g_display_mode.refresh_rate_denominator = 1;
    return &g_display_mode;
}

bool SDL_ShowCursor(void) { return true; }
bool SDL_HideCursor(void) { return true; }
bool SDL_CursorVisible(void) { return false; }


/* ---- Renderer ------------------------------------------------------------ */

SDL_Renderer* SDL_CreateRenderer(SDL_Window* window, const char* name)
{
    (void)name;
    if (!window) {
        SDL_SetError("Parameter 'window' is invalid");
        return nullptr;
    }
    if (g_renderer)
        return g_renderer;

    auto* renderer = new SDL_Renderer();
    renderer->window = window;
    if (!createDevice(renderer)) {
        delete renderer;
        return nullptr;
    }
    g_renderer = renderer;
    return renderer;
}

void SDL_DestroyRenderer(SDL_Renderer* renderer)
{
    // The D3D device lives as long as the title; keep it for a new renderer
    (void)renderer;
}

const char* SDL_GetRendererName(SDL_Renderer* renderer)
{
    (void)renderer;
    return "xbox-d3d8";
}

bool SDL_SetRenderDrawColor(SDL_Renderer* renderer, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    (void)a;
    if (!renderer)
        return SDL_SetError("Parameter 'renderer' is invalid");
    renderer->clear_color = D3DCOLOR_XRGB(r, g, b);
    return true;
}

bool SDL_SetRenderLogicalPresentation(SDL_Renderer* renderer, int w, int h, SDL_RendererLogicalPresentation mode)
{
    (void)renderer;
    (void)w;
    (void)h;
    (void)mode;
    return true;
}

bool SDL_SetRenderVSync(SDL_Renderer* renderer, int vsync)
{
    if (!renderer)
        return SDL_SetError("Parameter 'renderer' is invalid");
    renderer->vsync = vsync != 0 ? 1 : 0;
    D3DDevice_SetRenderState(D3DRS_PRESENTATIONINTERVAL,
        renderer->vsync ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE);
    return true;
}

bool SDL_GetRenderVSync(SDL_Renderer* renderer, int* vsync)
{
    if (!renderer)
        return SDL_SetError("Parameter 'renderer' is invalid");
    if (vsync)
        *vsync = renderer->vsync;
    return true;
}

bool SDL_RenderClear(SDL_Renderer* renderer)
{
    if (!renderer)
        return SDL_SetError("Parameter 'renderer' is invalid");
    renderer->pending = nullptr;
    return true;
}

bool SDL_RenderTexture(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_FRect* srcrect, const SDL_FRect* dstrect)
{
    (void)srcrect;
    if (!renderer || !texture)
        return SDL_SetError("Invalid renderer or texture");
    renderer->pending = texture;
    renderer->dst = dstrect ? *dstrect : SDL_FRect {0, 0, 0, 0};
    return true;
}

namespace {
// The frames presented (a test stage's frame rate: SDL_XboxTakeFrameStats)
struct FrameStats {
    Uint64 last = 0;
    int frames = 0;
    double totalMs = 0;
    double worstMs = 0;
    int slow = 0;
};
FrameStats g_frame_stats;
} // namespace

void SDL_XboxTakeFrameStats(int* frames, double* averageMs, double* worstMs, int* slow)
{
    const FrameStats& s = g_frame_stats;
    if (frames) *frames = s.frames;
    if (averageMs) *averageMs = s.frames > 0 ? s.totalMs / s.frames : 0;
    if (worstMs) *worstMs = s.worstMs;
    if (slow) *slow = s.slow;
    const Uint64 last = s.last;
    g_frame_stats = FrameStats();
    g_frame_stats.last = last;
}

bool SDL_RenderPresent(SDL_Renderer* renderer)
{
    if (!renderer || !renderer->device)
        return SDL_SetError("Parameter 'renderer' is invalid");

    {
        const Uint64 now = sdlx_ticks_ns();
        FrameStats& s = g_frame_stats;
        if (s.last) {
            const double ms = static_cast<double>(now - s.last) / 1e6;
            //(a long pause, a loading screen's: not a frame)
            if (ms < 1000.0) {
                s.frames++;
                s.totalMs += ms;
                if (ms > s.worstMs)
                    s.worstMs = ms;
                if (ms > 20.0)
                    s.slow++;
            }
        }
        s.last = now;
    }
    sdlx_overlay_frame();
    sdlx_memory_sample();

    const Uint64 copy_start = sdlx_cycles();
    DWORD fence = 0;
    if (renderer->pending) {
        g_dst = renderer->dst;
        fence = presentTexture(renderer->pending);
    } else {
        D3DDevice_Clear(0, NULL, D3DCLEAR_TARGET, renderer->clear_color, 1.0f, 0);
    }
    const Uint64 swap_start = sdlx_cycles();
    D3DDevice_Swap(0);
    // The game draws the next frame into the memory the GPU just showed: wait
    // until the GPU has read it (this is also where the wait for the vertical
    // blank ends up)
    //(asleep, not D3D's BlockOnFence, which spins: the menus' map preview worker, below the game's
    //priority on the one core, gets this wait's time; it ends within a millisecond of the fence)
    while (fence && D3DDevice_IsFencePending(fence))
        Sleep(1);
    const Uint64 swap_end = sdlx_cycles();
    {
        //(the refreshes since the last present: the video chip's own count)
        static UINT lastVBlank = 0;
        D3DFIELD_STATUS field;
        D3DDevice_GetDisplayFieldStatus(&field);
        if (lastVBlank != 0)
            sdlx_overlay_vblanks(field.VBlankCount - lastVBlank);
        lastVBlank = field.VBlankCount;
    }
    sdlx_overlay_presented(swap_end - copy_start);
    g_sdlx_profile.copy = g_sdlx_profile.copy + (swap_start - copy_start);
    g_sdlx_profile.swap = g_sdlx_profile.swap + (swap_end - swap_start);
    return true;
}

bool SDL_RenderCoordinatesFromWindow(SDL_Renderer* renderer, float window_x, float window_y, float* x, float* y)
{
    (void)renderer;
    if (x) *x = window_x;
    if (y) *y = window_y;
    return true;
}

bool SDL_ConvertEventToRenderCoordinates(SDL_Renderer* renderer, SDL_Event* event)
{
    (void)renderer;
    (void)event;
    return true;
}


/* ---- The screen in GPU-visible memory ----------------------------------- */

void* SDL_XboxGetScreenPixels(int w, int h, int* pitch)
{
    if (w != k_screen_w || h != k_screen_h || !g_renderer)
        return nullptr;

    if (!g_screen_pixels) {
        // 16 bits a pixel (ARGB1555, shown as X1R5G5B5), as the original game's screen: half the
        // memory and half the bytes every blit writes. Linear textures need a pitch that's a
        // multiple of 64 bytes
        const int row = ((w * 2) + 63) & ~63;
        // Physically contiguous (the GPU has no virtual memory), cached
        void* memory = XPhysicalAlloc(static_cast<SIZE_T>(row) * h, MAXULONG_PTR, 4096, PAGE_READWRITE);
        if (!memory) {
            sdlx_log("[gfx] Couldn't allocate the screen texture; copying frames instead\n");
            return nullptr;
        }
        memset(memory, 0, static_cast<size_t>(row) * h);

        memset(&g_screen_texture, 0, sizeof(g_screen_texture));
        XGSetTextureHeader(w, h, 1, 0, D3DFMT_LIN_X1R5G5B5, D3DPOOL_DEFAULT, &g_screen_texture, 0, row);
        D3DResource_Register(reinterpret_cast<D3DResource*>(&g_screen_texture), memory);

        g_screen_pixels = memory;
        g_screen_pitch = row;
    }

    if (pitch)
        *pitch = g_screen_pitch;
    return g_screen_pixels;
}


/* ---- Texture ------------------------------------------------------------- */

SDL_Texture* SDL_CreateTexture(SDL_Renderer* renderer, SDL_PixelFormat format, SDL_TextureAccess access, int w, int h)
{
    (void)access;
    if (!renderer) {
        SDL_SetError("Parameter 'renderer' is invalid");
        return nullptr;
    }
    if (format != SDL_PIXELFORMAT_ARGB8888 && format != SDL_PIXELFORMAT_XRGB8888 && format != SDL_PIXELFORMAT_ARGB1555) {
        SDL_SetError("Unsupported texture format");
        return nullptr;
    }
    auto* texture = new SDL_Texture();
    texture->renderer = renderer;
    texture->w = w;
    texture->h = h;
    texture->bpp = format == SDL_PIXELFORMAT_ARGB1555 ? 2 : 4;
    texture->pitch = w * texture->bpp;
    texture->pixels = static_cast<Uint32*>(sdlx_calloc(static_cast<size_t>(w) * h, static_cast<size_t>(texture->bpp)));
    if (!texture->pixels) {
        delete texture;
        SDL_SetError("Out of memory");
        return nullptr;
    }
    return texture;
}

void SDL_DestroyTexture(SDL_Texture* texture)
{
    if (!texture)
        return;
    if (texture->renderer && texture->renderer->pending == texture)
        texture->renderer->pending = nullptr;
    sdlx_free(texture->pixels);
    delete texture;
}

bool SDL_UpdateTexture(SDL_Texture* texture, const SDL_Rect* rect, const void* pixels, int pitch)
{
    if (!texture || !pixels)
        return SDL_SetError("Invalid texture or pixels");

    // Whole texture: just remember the source (see SDL_Texture::source)
    if (!rect || (rect->x == 0 && rect->y == 0 && rect->w == texture->w && rect->h == texture->h)) {
        texture->source = pixels;
        texture->source_pitch = pitch;
        return true;
    }
    if (texture->source) {
        // A partial update after a whole one: bring the buffer up to date first
        for (int y = 0; y < texture->h; y++) {
            memcpy(reinterpret_cast<Uint8*>(texture->pixels) + static_cast<size_t>(y) * texture->pitch,
                   static_cast<const Uint8*>(texture->source) + static_cast<size_t>(y) * texture->source_pitch,
                   static_cast<size_t>(texture->w) * texture->bpp);
        }
        texture->source = nullptr;
    }

    SDL_Rect area = rect ? *rect : SDL_Rect {0, 0, texture->w, texture->h};
    const int x0 = SDL_max(area.x, 0), y0 = SDL_max(area.y, 0);
    const int x1 = SDL_min(area.x + area.w, texture->w), y1 = SDL_min(area.y + area.h, texture->h);
    if (x1 <= x0 || y1 <= y0)
        return true;

    for (int y = y0; y < y1; y++) {
        const int bpp = texture->bpp;
        memcpy(reinterpret_cast<Uint8*>(texture->pixels) + static_cast<size_t>(y) * texture->pitch + x0 * bpp,
               static_cast<const Uint8*>(pixels) + static_cast<size_t>(y - area.y) * pitch + (x0 - area.x) * bpp,
               static_cast<size_t>(x1 - x0) * bpp);
    }
    return true;
}

bool SDL_SetTextureScaleMode(SDL_Texture* texture, SDL_ScaleMode scaleMode)
{
    (void)texture;
    (void)scaleMode;
    return true;
}

SDL_Window* SDL_GetKeyboardFocus(void)
{
    return g_window;
}

bool SDL_CaptureMouse(bool)
{
    return true;
}


/* ---- The crash screen ---------------------------------------------------- */

namespace {
// The crash screen or a report on the screen (the screen's memory, else a frame texture)
void showScreen(const char* heading, Uint32 color, const char* title, const char* message, int page = 0, int pages = 0)
{
    if (!g_renderer)
        return;
    Uint8* pixels = static_cast<Uint8*>(g_screen_pixels);
    int pitch = g_screen_pitch;
    int bpp = 2;
    D3DTexture* texture = &g_screen_texture;
    D3DLOCKED_RECT locked;
    locked.pBits = nullptr;
    if (!pixels) {
        if (!g_frame_textures[0])
            g_frame_textures[0] = D3DDevice_CreateTexture2(k_screen_w, k_screen_h, 1, 1, 0, D3DFMT_LIN_X8R8G8B8, D3DRTYPE_TEXTURE);
        if (!g_frame_textures[0])
            return;
        texture = g_frame_textures[0];
        D3DTexture_LockRect(texture, 0, &locked, NULL, 0);
        pixels = static_cast<Uint8*>(locked.pBits);
        pitch = locked.Pitch;
        bpp = 4;
    }
    if (!pixels)
        return;
    if (pages > 1)
        sdlx_report_page_draw(pixels, pitch, bpp, heading, color, title, message, page, pages);
    else
        sdlx_report_draw(pixels, pitch, bpp, heading, color, title, message);
    if (locked.pBits)
        D3DTexture_UnlockRect(texture, 0);
    __asm__ volatile("wbinvd" ::: "memory");
    drawQuad(texture);
    D3DDevice_Swap(0);
}
} // namespace

void SDL_XboxShowReport(const char* heading, const char* title, const char* text)
{
    sdlx_log("[report] %s: %s\n", title, text);
    //(one too long for the screen: in pages, each for 8 seconds, round and round until a button)
    const char* starts[12];
    const int pages = strlen(text) > 240 ? sdlx_report_pages(text, starts, 12) : 1;
    if (pages <= 1) {
        showScreen(heading, 0xFF50E050u, title, text);
        sdlx_wait_for_button();
        return;
    }
    for (int p = 0;; p = (p + 1) % pages) {
        std::string page(starts[p], p + 1 < pages ? static_cast<size_t>(starts[p + 1] - starts[p]) : strlen(starts[p]));
        showScreen(heading, 0xFF50E050u, title, page.c_str(), p + 1, pages);
        if (sdlx_wait_for_button_ms(8000))
            return;
    }
}

void sdlx_fatal(const char* title, const char* message)
{
    // One crash screen: another thread's crash meanwhile waits here
    static volatile LONG s_crashed = 0;
    if (InterlockedExchange(&s_crashed, 1)) {
        for (;;)
            Sleep(1000);
    }
    sdlx_log("[crash] %s: %s\n", title, message);
    // The report in a file too (T:\crash_report.txt, the settings folder): it outlasts the screen, the
    // console switched off there (written through, not left in the drive's cache)
    {
        char text[4096];
        MEMORYSTATUS memory;
        memory.dwLength = sizeof(memory);
        GlobalMemoryStatus(&memory);
        int n = snprintf(text, sizeof(text), "%s\r\n%s\r\nDoing: %s\r\nMemory: %.1f MB free\r\nThe log's last lines:\r\n", title, message,
            sdlx_crash_context(), static_cast<double>(memory.dwAvailPhys) / (1024.0 * 1024.0));
        const char* lines[16];
        const int count = sdlx_log_tail(lines, 16);
        for (int i = 0; i < count && n > 0 && n < static_cast<int>(sizeof(text)); i++)
            n += snprintf(text + n, sizeof(text) - n, "  %s\r\n", lines[i]);
        HANDLE file = CreateFileA("T:\\crash_report.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_WRITE_THROUGH, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, text, static_cast<DWORD>(SDL_min(n, static_cast<int>(sizeof(text)) - 1)), &written, NULL);
            FlushFileBuffers(file);
            CloseHandle(file);
        }
    }
    // Into the screen's memory if the game drew there, else a frame texture; the GPU may still read
    // either (the frame before), which only matters for that frame
    showScreen("The game crashed", 0xFFF05040u, title, message);

    sdlx_wait_for_button();
    SDL_XboxReturnToDashboard();
    for (;;)
        Sleep(1000);
}
