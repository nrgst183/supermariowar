// The debug overlay (Back + White + Black): where each frame's time goes, drawn over the picture in small text.
//
// - The frame rate, the longest frame and the frames shown late, the CPU clock and free memory
// - A chart of the last 240 frames: each a bar, its parts stacked in colors (the game's own parts:
//   simulation, drawing; presenting; the rest), with lines at one and two refreshes
// - A table of the game's sections (also the ones inside those parts) and this layer's (blits,
//   fills, presenting, the overlay itself): the average per frame and the longest, in the last second
// - The game's counters (ticks run, objects...)
// - The last slow frames: when, how long, and what took the time
//
// The game reports its sections with SDL_XboxProfileAdd (src/common/DebugProfile.h).

#include <xtl.h>
#include <xfont.h>

#include "sdl_internal.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

extern int g_sdlx_back_buffers;

namespace {
constexpr int k_screen_w = 640;
constexpr int k_screen_h = 480;
constexpr int k_sections = 32;
constexpr int k_counters = 8;
constexpr int k_history = 240;
constexpr int k_parts = 6;      // the chart's: up to 4 of the game's, presenting, the rest
constexpr int k_spikes = 5;
constexpr Uint64 k_spike_ns = 20000000ull;    // a frame this long (a refresh is 16.7 ms)

// Colors (X8R8G8B8)
constexpr Uint32 k_white = 0xFFF0F0F0u;
constexpr Uint32 k_gray = 0xFF909090u;
constexpr Uint32 k_dim = 0xFF505050u;
constexpr Uint32 k_green = 0xFF50E050u;
constexpr Uint32 k_yellow = 0xFFF0D040u;
constexpr Uint32 k_red = 0xFFF05040u;
constexpr Uint32 k_part_colors[k_parts] = {0xFF4090F0u, 0xFF50D070u, 0xFFE070E0u, 0xFFE0A040u, 0xFFB0B0B0u, 0xFF404858u};

struct Section {
    const char* name = nullptr;
    bool top = false;
    int part = -1;               // top: its part of the chart
    Uint64 frame_ns = 0;         // this frame
    Uint32 frame_calls = 0;
    Uint64 window_ns = 0;        // this second
    Uint64 window_worst_ns = 0;
    Uint32 window_calls = 0;
    double avg_ms = 0, worst_ms = 0;    // the last second's
    Uint32 calls = 0;
};

struct Counter {
    const char* name = nullptr;
    int value = 0;
};

// The layer's own timings, in cycles (g_sdlx_profile keeps adding up: these are where they were)
struct LayerMark {
    Uint64 blit = 0, fill = 0, copy = 0, swap = 0, mixer = 0, decode = 0;
    Uint32 blits = 0, pixels = 0;
    Uint64 hud = 0;                        // the test's memory line drawn (its strip made again)
    Uint64 path_cycles[k_blit_paths] = {}; // the blits by the way they went
    Uint32 path_px[k_blit_paths] = {};
};
Uint64 g_hud_cycles = 0;

struct Spike {
    double at_s = 0;             // since the console started the title
    double frame_ms = 0;
    double part_ms[k_parts] = {};
    const char* inner = nullptr; // the longest section inside a part
    double inner_ms = 0;
    int ticks = 0;
};

struct Overlay {
    Section sections[k_sections];
    Counter counters[k_counters];
    int parts_used = 0;          // the game's top sections, in the order they showed up
    const char* part_names[k_parts] = {};

    // The chart: each frame's parts, in 10 us units
    Uint16 history[k_history][k_parts] = {};
    int history_next = 0;

    // This second
    Uint64 window_start_ns = 0;
    Uint64 window_start_cycles = 0;
    Uint32 frames = 0;
    Uint64 worst_frame_ns = 0;
    Uint32 late = 0;
    LayerMark window_mark;
    LayerMark frame_mark;

    // The last second's, for the text
    double fps = 0, frame_ms = 0, worst_ms = 0, mhz = 733;
    Uint32 late_shown = 0;
    double blit_ms = 0, fill_ms = 0, copy_ms = 0, swap_ms = 0, audio_pct = 0;
    double blit_worst = 0, present_worst = 0;
    Uint32 blits_per_frame = 0, kpixels_per_frame = 0;
    double free_mb = 0, total_mb = 0;
    double overlay_ms = 0;
    Uint64 overlay_cycles = 0;

    Uint64 last_present_ns = 0;
    Uint64 last_present_cycles = 0;   // the last present's own time (copy, swap)
    double cycles_per_ns = 0.733;

    Spike spikes[k_spikes];
    int spike_count = 0;
};
Overlay g;

// A test stage's frames (SDL_XboxTakeSlowFrames): on time (one refresh, 16.7 ms), a refresh late, later;
// the slow ones' causes: the part that took the most of the frame (and the longest section inside)
bool g_stage_profile = false;    // (the memory line up: a test runs)
struct SlowCause {
    char label[96] = "";
    Uint32 count = 0;
    double worst_ms = 0;
    double ms[32] = {};    // its frames' time in each section (sections by number)
};
constexpr int k_causes = 12;
struct StageFrames {
    Uint32 frames = 0, on_time = 0, one_late = 0, later = 0;
    double late_ms[32] = {};     // the late frames' time in each section (sections by number)
    double late_frame_ms = 0;    // and their whole time
    SlowCause causes[k_causes];
    int cause_count = 0;
};
StageFrames g_stage_frames;
// The frame being presented: the layer's own share of it (blits, fills; the last present's copy
// and swap), for the late frames' dump
LayerMark g_pending_layer;
Uint64 g_pending_present_cycles = 0;
void noteMatchFrame();    // the dump's slowest match frames (below)
char g_pending_cause[96] = "";
double g_pending_sections[32] = {};    // the frame being presented: each section's ms    // what took the most of the frame being presented (sdlx_overlay_vblanks)
double g_pending_ms = 0;

/* ---- Text ---------------------------------------------------------------- */

// 5x7 font: digits, letters (lower case shows as upper) and a few symbols
const Uint8* glyph(char c)
{
    static const Uint8 k_digits[10][7] = {
        {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
        {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
        {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
        {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
        {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    };
    static const Uint8 k_letters[26][7] = {
        {0x0E,0x11,0x11,0x11,0x1F,0x11,0x11}, {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
        {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
        {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
        {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
        {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
        {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, {0x11,0x11,0x19,0x15,0x13,0x11,0x11},
        {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
        {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
        {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
        {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
        {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}, {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
        {0x11,0x11,0x11,0x0A,0x04,0x04,0x04}, {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
    };
    static const Uint8 k_dot[7] = {0, 0, 0, 0, 0, 0x0C, 0x0C};
    static const Uint8 k_colon[7] = {0, 0x0C, 0x0C, 0, 0x0C, 0x0C, 0};
    static const Uint8 k_percent[7] = {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03};
    static const Uint8 k_slash[7] = {0, 0x01, 0x02, 0x04, 0x08, 0x10, 0};
    static const Uint8 k_dash[7] = {0, 0, 0, 0x1F, 0, 0, 0};
    static const Uint8 k_plus[7] = {0, 0x04, 0x04, 0x1F, 0x04, 0x04, 0};
    static const Uint8 k_open[7] = {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02};
    static const Uint8 k_close[7] = {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08};
    static const Uint8 k_less[7] = {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02};
    static const Uint8 k_greater[7] = {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08};
    static const Uint8 k_equals[7] = {0, 0, 0x1F, 0, 0x1F, 0, 0};
    static const Uint8 k_comma[7] = {0, 0, 0, 0, 0x0C, 0x04, 0x08};
    static const Uint8 k_square[7] = {0, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0};
    static const Uint8 k_bang[7] = {0x04, 0x04, 0x04, 0x04, 0x04, 0, 0x04};
    static const Uint8 k_question[7] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0, 0x04};
    static const Uint8 k_apostrophe[7] = {0x04, 0x04, 0x08, 0, 0, 0, 0};
    static const Uint8 k_quote[7] = {0x0A, 0x0A, 0, 0, 0, 0, 0};
    static const Uint8 k_underscore[7] = {0, 0, 0, 0, 0, 0, 0x1F};
    static const Uint8 k_open_square[7] = {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E};
    static const Uint8 k_close_square[7] = {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E};
    static const Uint8 k_star[7] = {0, 0x04, 0x15, 0x0E, 0x15, 0x04, 0};
    static const Uint8 k_semicolon[7] = {0, 0x0C, 0x0C, 0, 0x0C, 0x04, 0x08};
    static const Uint8 k_backslash[7] = {0, 0x10, 0x08, 0x04, 0x02, 0x01, 0};
    if (c >= '0' && c <= '9') return k_digits[c - '0'];
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return k_letters[c - 'A'];
    switch (c) {
        case '.': return k_dot;
        case ':': return k_colon;
        case '%': return k_percent;
        case '/': return k_slash;
        case '-': return k_dash;
        case '+': return k_plus;
        case '(': return k_open;
        case ')': return k_close;
        case '<': return k_less;
        case '>': return k_greater;
        case '=': return k_equals;
        case ',': return k_comma;
        case '#': return k_square;
        case '!': return k_bang;
        case '?': return k_question;
        case '\'': return k_apostrophe;
        case '"': return k_quote;
        case '_': return k_underscore;
        case '[': return k_open_square;
        case ']': return k_close_square;
        case '*': return k_star;
        case ';': return k_semicolon;
        case '\\': return k_backslash;
        default: return nullptr;
    }
}

constexpr int k_char_w = 6;     // (about an average letter's width: wrapping, columns)
constexpr int k_line_h = 11;    // a line of text: the small size's 10 pixels, and a gap
constexpr int k_text_h = 10;    // the small size; `scale` 2: 20

// The text: Arial, the Xbox library's default font (XFONT_OpenDefaultFont, 24 pixels high), drawn
// into a buffer of its own and from there scaled to the size asked for (each pixel the share of the
// letter over it), blended onto the picture in the color asked for
XFONT* g_font = nullptr;
bool g_fontTried = false;
constexpr int k_font_h = 24;
constexpr int k_font_buffer_w = 1600;
Uint32 g_font_buffer[k_font_buffer_w * k_font_h];

XFONT* font()
{
    if (!g_fontTried) {
        g_fontTried = true;
        if (FAILED(XFONT_OpenDefaultFont(&g_font)))
            g_font = nullptr;
        if (g_font) {
            XFONT_SetBkMode(g_font, XFONT_TRANSPARENT);
            XFONT_SetTextColor(g_font, 0xFFFFFFFFu);
        }
    }
    return g_font;
}

// The pixels drawn on: 4 bytes (X8R8G8B8) or 2 (the screen's ARGB1555); set by the drawing's caller
int g_canvas_bpp = 4;

struct Canvas {
    Uint8* pixels;
    int pitch;

    Uint32* row(int y) const { return reinterpret_cast<Uint32*>(pixels + static_cast<size_t>(y) * pitch); }
    Uint16* row16(int y) const { return reinterpret_cast<Uint16*>(pixels + static_cast<size_t>(y) * pitch); }
    static Uint16 to16(Uint32 c)
    {
        return static_cast<Uint16>(0x8000u | ((c >> 9) & 0x7C00u) | ((c >> 6) & 0x03E0u) | ((c >> 3) & 0x001Fu));
    }

    void put(int x, int y, Uint32 color) const
    {
        if (x >= 0 && x < k_screen_w && y >= 0 && y < k_screen_h) {
            if (g_canvas_bpp == 2)
                row16(y)[x] = to16(color);
            else
                row(y)[x] = color;
        }
    }

    void fill(int x, int y, int w, int h, Uint32 color) const
    {
        const Uint16 c16 = to16(color);
        for (int py = SDL_max(y, 0); py < SDL_min(y + h, k_screen_h); py++) {
            const int x0 = SDL_max(x, 0), x1 = SDL_min(x + w, k_screen_w);
            if (g_canvas_bpp == 2) {
                Uint16* r = row16(py);
                for (int px = x0; px < x1; px++)
                    r[px] = c16;
            } else {
                Uint32* r = row(py);
                for (int px = x0; px < x1; px++)
                    r[px] = color;
            }
        }
    }

    // A quarter as bright (the picture shows through, darkened)
    void darken(int x, int y, int w, int h) const
    {
        for (int py = SDL_max(y, 0); py < SDL_min(y + h, k_screen_h); py++) {
            const int x0 = SDL_max(x, 0), x1 = SDL_min(x + w, k_screen_w);
            if (g_canvas_bpp == 2) {
                Uint16* r = row16(py);
                for (int px = x0; px < x1; px++)
                    r[px] = static_cast<Uint16>(0x8000u | ((r[px] >> 2) & 0x1CE7u));
            } else {
                Uint32* r = row(py);
                for (int px = x0; px < x1; px++)
                    r[px] = 0xFF000000u | ((r[px] >> 2) & 0x003F3F3Fu);
            }
        }
    }

    // A pixel `coverage` (0..255) of `color` over what's there
    void blend(int x, int y, Uint32 color, unsigned coverage) const
    {
        if (x < 0 || x >= k_screen_w || y < 0 || y >= k_screen_h || coverage == 0)
            return;
        Uint32 under;
        if (g_canvas_bpp == 2) {
            const Uint16 p = row16(y)[x];
            under = ((p & 0x7C00u) << 9) | ((p & 0x03E0u) << 6) | ((p & 0x001Fu) << 3);
        } else {
            under = row(y)[x];
        }
        auto mix = [coverage](Uint32 a, Uint32 b, int shift) {
            const Uint32 ca = (a >> shift) & 0xFFu, cb = (b >> shift) & 0xFFu;
            return ((cb * coverage + ca * (255u - coverage)) / 255u) << shift;
        };
        put(x, y, 0xFF000000u | mix(under, color, 16) | mix(under, color, 8) | mix(under, color, 0));
    }

    // Returns where the text ends (`scale` 1: the small size, 10 pixels high; 2: twice that)
    int text(int x, int y, Uint32 color, const char* s, int scale = 1) const
    {
        if (XFONT* f = font())
            return arialText(f, x, y, color, s, scale);
        return pixelText(x, y, color, s, scale);
    }

    int arialText(XFONT* f, int x, int y, Uint32 color, const char* s, int scale) const
    {
        WCHAR wide[192];
        int n = 0;
        for (; s[n] && n < 191; n++)
            wide[n] = static_cast<unsigned char>(s[n]);
        wide[n] = 0;
        unsigned width = 0;
        XFONT_GetTextExtent(f, wide, static_cast<unsigned>(n), &width);
        width = SDL_min(width, static_cast<unsigned>(k_font_buffer_w));
        memset(g_font_buffer, 0, sizeof(g_font_buffer));
        XFONT_TextOutToMemory(f, g_font_buffer, k_font_buffer_w * 4, k_font_buffer_w, k_font_h, D3DFMT_LIN_X8R8G8B8, wide,
            static_cast<unsigned>(n), 0, 0);
        //(scaled: each target pixel the average of the font's pixels it covers)
        const int h = k_text_h * scale;
        const int w = static_cast<int>(width) * h / k_font_h;
        for (int ty = 0; ty < h; ty++) {
            const int sy0 = ty * k_font_h / h, sy1 = SDL_max(sy0 + 1, (ty + 1) * k_font_h / h);
            for (int tx = 0; tx < w; tx++) {
                const int sx0 = tx * k_font_h / h, sx1 = SDL_max(sx0 + 1, (tx + 1) * k_font_h / h);
                unsigned sum = 0, count = 0;
                for (int sy = sy0; sy < sy1; sy++)
                    for (int sx = sx0; sx < sx1; sx++, count++)
                        sum += g_font_buffer[sy * k_font_buffer_w + sx] & 0xFFu;
                if (sum)
                    blend(x + tx, y + ty, color, sum / count);
            }
        }
        return x + w;
    }

    int pixelText(int x, int y, Uint32 color, const char* s, int scale) const
    {
        for (; *s; s++, x += k_char_w * scale) {
            const Uint8* g = glyph(*s);
            if (!g)
                continue;
            for (int gy = 0; gy < 7; gy++) {
                for (int gx = 0; gx < 5; gx++) {
                    if (g[gy] & (0x10 >> gx))
                        fill(x + gx * scale, y + gy * scale, scale, scale, color);
                }
            }
        }
        return x;
    }

    int textf(int x, int y, Uint32 color, const char* fmt, ...) const
    {
        char buffer[96];
        va_list args;
        va_start(args, fmt);
        vsnprintf(buffer, sizeof(buffer), fmt, args);
        va_end(args);
        return text(x, y, color, buffer);
    }
};

Uint32 msColor(double ms, double warn, double bad)
{
    return ms >= bad ? k_red : ms >= warn ? k_yellow : k_white;
}

double toMs(Uint64 ns)
{
    return static_cast<double>(ns) / 1e6;
}

Uint64 cyclesToNs(Uint64 cycles)
{
    return g.cycles_per_ns > 0 ? static_cast<Uint64>(static_cast<double>(cycles) / g.cycles_per_ns) : 0;
}

LayerMark layerNow()
{
    LayerMark m;
    m.blit = g_sdlx_profile.blit;
    m.fill = g_sdlx_profile.fill;
    m.copy = g_sdlx_profile.copy;
    m.swap = g_sdlx_profile.swap;
    m.mixer = g_sdlx_profile.mixer;
    m.decode = g_sdlx_profile.decode;
    m.blits = g_sdlx_profile.blits;
    m.pixels = g_sdlx_profile.blit_pixels;
    m.hud = g_hud_cycles;
    for (int i = 0; i < k_blit_paths; i++) {
        m.path_cycles[i] = g_sdlx_blit_path_cycles[i];
        m.path_px[i] = g_sdlx_blit_path_px[i];
    }
    return m;
}

// A frame's part, in the chart's units (10 us)
Uint16 toUnits(Uint64 ns)
{
    const Uint64 u = ns / 10000ull;
    return static_cast<Uint16>(u > 65535ull ? 65535ull : u);
}

// The second is over: the averages for the text, the counters start again
void closeWindow(Uint64 now_ns, Uint64 now_cycles)
{
    const Uint64 elapsed_ns = now_ns - g.window_start_ns;
    const double frames = g.frames > 0 ? g.frames : 1;
    g.cycles_per_ns = static_cast<double>(now_cycles - g.window_start_cycles) / static_cast<double>(elapsed_ns);
    g.mhz = g.cycles_per_ns * 1000.0;
    g.fps = g.frames * 1e9 / static_cast<double>(elapsed_ns);
    g.frame_ms = toMs(elapsed_ns) / frames;
    g.worst_ms = toMs(g.worst_frame_ns);
    g.late_shown = g.late;

    const LayerMark now = layerNow();
    const LayerMark& w = g.window_mark;
    g.blit_ms = toMs(cyclesToNs(now.blit - w.blit)) / frames;
    g.fill_ms = toMs(cyclesToNs(now.fill - w.fill)) / frames;
    g.copy_ms = toMs(cyclesToNs(now.copy - w.copy)) / frames;
    g.swap_ms = toMs(cyclesToNs(now.swap - w.swap)) / frames;
    g.audio_pct = static_cast<double>(cyclesToNs(now.mixer - w.mixer)) / static_cast<double>(elapsed_ns) * 100.0;
    g.blits_per_frame = static_cast<Uint32>((now.blits - w.blits) / frames);
    g.kpixels_per_frame = static_cast<Uint32>((now.pixels - w.pixels) / frames / 1000);
    g.overlay_ms = toMs(cyclesToNs(g.overlay_cycles)) / frames;
    g.overlay_cycles = 0;
    g.window_mark = now;

    for (Section& s : g.sections) {
        if (!s.name)
            continue;
        s.avg_ms = toMs(s.window_ns) / frames;
        s.worst_ms = toMs(s.window_worst_ns);
        s.calls = s.window_calls;
        s.window_ns = s.window_worst_ns = 0;
        s.window_calls = 0;
    }

    MEMORYSTATUS memory;
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatus(&memory);
    g.free_mb = static_cast<double>(memory.dwAvailPhys) / (1024.0 * 1024.0);
    g.total_mb = static_cast<double>(memory.dwTotalPhys) / (1024.0 * 1024.0);

    g.frames = 0;
    g.worst_frame_ns = 0;
    g.late = 0;
    g.blit_worst = g.present_worst = 0;
    g.window_start_ns = now_ns;
    g.window_start_cycles = now_cycles;
}
// The crash screen's text: `s` in lines of up to `columns` (broken at spaces when it can, and at its
// own new lines); returns the y below it. Stops at `bottom`.
int wrappedText(const Canvas& c, int x, int y, Uint32 color, const char* s, int scale, int bottom, const char** rest = nullptr,
                bool draw = true)
{
    const int columns = (k_screen_w - 2 * x) / (k_char_w * scale);
    char line[128];
    while (*s && y + k_line_h * scale <= bottom) {
        int n = 0, lastSpace = -1;
        while (s[n] && s[n] != '\n' && n < columns && n < static_cast<int>(sizeof(line)) - 1) {
            if (s[n] == ' ')
                lastSpace = n;
            n++;
        }
        int take = n;
        if (s[n] && s[n] != '\n' && lastSpace > 0)
            take = lastSpace;    //(the line is full: broken at its last space)
        memcpy(line, s, static_cast<size_t>(take));
        line[take] = 0;
        if (draw)
            c.text(x, y, color, line, scale);
        y += k_line_h * scale;
        s += take;
        while (*s == ' ')
            s++;
        if (*s == '\n')
            s++;
    }
    if (rest)
        *rest = s;
    return y;
}

// A report's pages: where the text is, how far down it may go (the line above the memory line)
constexpr int k_report_x = 40;
constexpr int k_report_top = 32 + k_line_h * 3 + 6 + k_line_h * 2 + 4;
constexpr int k_report_bottom = k_screen_h - 36 - k_line_h * 2 - 6 - k_line_h * 2 - 6;
} // namespace


void SDL_XboxProfileAdd(int section, const char* name, bool top, Uint64 ns)
{
    if (section < 0 || section >= k_sections)
        return;
    Section& s = g.sections[section];
    if (!s.name) {
        s.name = name;
        s.top = top;
        if (top && g.parts_used < k_parts - 2) {
            s.part = g.parts_used;
            g.part_names[g.parts_used++] = name;
        }
    }
    s.frame_ns += ns;
    s.frame_calls++;
}

void SDL_XboxProfileCount(int counter, const char* name, int value)
{
    if (counter < 0 || counter >= k_counters)
        return;
    g.counters[counter].name = name;
    g.counters[counter].value = value;
}

bool SDL_XboxProfileOn(void)
{
    return g_sdlx_overlay || g_stage_profile;
}

// At the start of each present (the game's frame is done): the frame into the chart and the second
void sdlx_overlay_frame()
{
    const Uint64 now_ns = sdlx_ticks_ns();
    const Uint64 now_cycles = sdlx_cycles();
    if (g.window_start_ns == 0) {
        g.window_start_ns = now_ns;
        g.window_start_cycles = now_cycles;
        g.window_mark = g.frame_mark = layerNow();
        g.last_present_ns = now_ns;
        return;
    }

    // This frame: from the last present's start to this one's
    const Uint64 frame_ns = now_ns - g.last_present_ns;
    g.last_present_ns = now_ns;
    g.frames++;
    if (frame_ns > g.worst_frame_ns)
        g.worst_frame_ns = frame_ns;
    if (frame_ns > 25000000ull)    //(two refreshes or more)
        g.late++;

    // Its parts: the game's top sections, the last present (copy, swap: also the wait for the
    // refresh), the rest (the game's work it didn't name, waiting for the next frame's time)
    Uint64 parts[k_parts] = {};
    Uint64 named = 0;
    const char* inner = nullptr;
    Uint64 inner_ns = 0;
    for (Section& s : g.sections) {
        if (!s.name)
            continue;
        if (s.top && s.part >= 0) {
            parts[s.part] += s.frame_ns;
            named += s.frame_ns;
        } else if (!s.top && s.frame_ns > inner_ns) {
            inner = s.name;
            inner_ns = s.frame_ns;
        }
        s.window_ns += s.frame_ns;
        if (s.frame_ns > s.window_worst_ns)
            s.window_worst_ns = s.frame_ns;
        s.window_calls += s.frame_calls;
    }
    const Uint64 present_ns = cyclesToNs(g.last_present_cycles);
    parts[k_parts - 2] = present_ns;
    named += present_ns;
    parts[k_parts - 1] = frame_ns > named ? frame_ns - named : 0;
    for (int p = 0; p < k_parts; p++)
        g.history[g.history_next][p] = toUnits(parts[p]);
    g.history_next = (g.history_next + 1) % k_history;

    // The test stage's slow frames: what took the most of this one (counted, if the screen showed a
    // frame twice, when its present comes: sdlx_overlay_vblanks)
    if (g_stage_profile) {
        const double ms = toMs(frame_ns);
        g_pending_ms = ms;
        for (int i = 0; i < k_sections && i < 32; i++)
            g_pending_sections[i] = g.sections[i].name ? toMs(g.sections[i].frame_ns) : 0.0;
        {
            int big = k_parts - 1;
            for (int p = 0; p < k_parts; p++) {
                if (parts[p] > parts[big])
                    big = p;
            }
            const char* part = big < g.parts_used ? g.part_names[big] : big == k_parts - 2 ? "PRESENT" : "OTHER";
            //(where: in a match, or the menus (the world map's among them))
            //(the menus: which one, as the game named it: "The menus: UI_TournamentScoreboardMenu")
            const char* context = sdlx_crash_context();
            const char* where = strncmp(context, "A match", 7) == 0 ? "match" : strncmp(context, "The menus: ", 11) == 0 ? context + 11 : "menus";
            //(and every section inside it of 3 ms or more, the longest first: the one that holds the
            //others, and the one inside it that took the time)
            int n = snprintf(g_pending_cause, sizeof(g_pending_cause), "%s %s", where, part);
            bool used[k_sections] = {};
            for (int pick = 0; pick < 3; pick++) {
                int best = -1;
                for (int i = 0; i < k_sections; i++) {
                    const Section& sec = g.sections[i];
                    if (sec.name && !sec.top && !used[i] && toMs(sec.frame_ns) >= 3.0 &&
                            (best < 0 || sec.frame_ns > g.sections[best].frame_ns))
                        best = i;
                }
                if (best < 0)
                    break;
                used[best] = true;
                if (n > 0 && n < static_cast<int>(sizeof(g_pending_cause)))
                    n += snprintf(g_pending_cause + n, sizeof(g_pending_cause) - n, "/%s", g.sections[best].name);
            }
        }
    }

    // A slow one: kept, with what took the time
    if (frame_ns >= k_spike_ns) {
        if (g.spike_count == k_spikes) {
            memmove(&g.spikes[0], &g.spikes[1], sizeof(Spike) * (k_spikes - 1));
            g.spike_count--;
        }
        Spike& spike = g.spikes[g.spike_count++];
        spike = Spike();
        spike.at_s = static_cast<double>(now_ns) / 1e9;
        spike.frame_ms = toMs(frame_ns);
        for (int p = 0; p < k_parts; p++)
            spike.part_ms[p] = toMs(parts[p]);
        spike.inner = inner;
        spike.inner_ms = toMs(inner_ns);
        spike.ticks = g.counters[0].name ? g.counters[0].value : -1;
    }

    for (Section& s : g.sections) {
        s.frame_ns = 0;
        s.frame_calls = 0;
    }
    {
        const LayerMark now = layerNow();
        g_pending_layer.blit = now.blit - g.frame_mark.blit;
        g_pending_layer.fill = now.fill - g.frame_mark.fill;
        g_pending_layer.mixer = now.mixer - g.frame_mark.mixer;
        g_pending_layer.decode = now.decode - g.frame_mark.decode;
        g_pending_layer.copy = now.copy - g.frame_mark.copy;
        g_pending_layer.swap = now.swap - g.frame_mark.swap;
        g_pending_layer.blits = now.blits - g.frame_mark.blits;
        g_pending_layer.pixels = now.pixels - g.frame_mark.pixels;
        g_pending_layer.hud = now.hud - g.frame_mark.hud;
        for (int i = 0; i < k_blit_paths; i++) {
            g_pending_layer.path_cycles[i] = now.path_cycles[i] - g.frame_mark.path_cycles[i];
            g_pending_layer.path_px[i] = now.path_px[i] - g.frame_mark.path_px[i];
        }
        g_pending_present_cycles = g.last_present_cycles;
        g.frame_mark = now;
    }
    if (g_stage_profile)
        noteMatchFrame();

    if (now_ns - g.window_start_ns >= 1000000000ull) {
        closeWindow(now_ns, now_cycles);
        if (g_sdlx_overlay)
            sdlx_log("[prof] fps %.1f frame %.1f worst %.1f late %u blit %.1f present %.1f\n", g.fps, g.frame_ms, g.worst_ms,
                static_cast<unsigned>(g.late_shown), g.blit_ms, g.copy_ms + g.swap_ms);
    }
}

// After presenting: its own time, the next frame's "present" part
void sdlx_overlay_presented(Uint64 cycles)
{
    g.last_present_cycles = cycles;
}

namespace {
bool g_memory_hud = false;
char g_memory_hud_label[96] = "";

// The memory line in three parts, one a frame (all of it at once was up to 13 ms of one frame, a late
// frame in the very test that measures them): 0 the numbers, 1 the label, 2 the biggest images
void drawMemoryHud(Uint8* pixels, int pitch, int part)
{
    const Canvas c {pixels, pitch};
    if (part == 1) {
        c.fill(0, 29, k_screen_w, 14, 0xFF101830u);
        c.text(16, 31, k_gray, g_memory_hud_label);    //(below a TV's overscan)
        return;
    }
    if (part == 2) {
        c.fill(0, 43, k_screen_w, 15, 0xFF101830u);
        //(the biggest images now: where the memory is)
        static char biggest[4][64];
        const int n = sdlx_biggest_surfaces(biggest, 4);
        for (int i = 0; i < n; i++) {
            biggest[i][24] = 0;    //(four side by side)
            c.text(16 + i * 152, 44, k_dim + 0x00404040u, biggest[i]);
        }
        return;
    }
    MEMORYSTATUS memory;
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatus(&memory);
    const double mb = 1024.0 * 1024.0;
    const double freeMb = static_cast<double>(memory.dwAvailPhys) / mb;
    const double lowMb = static_cast<double>(sdlx_memory_lowest()) / mb;
    c.fill(0, 0, k_screen_w, 29, 0xFF101830u);    //(solid: a paused match keeps its picture, so a darkening would add up)
    char line[128];
    snprintf(line, sizeof(line), "FREE %.1f MB", freeMb);
    int x = c.text(16, 8, freeMb < 4.0 ? k_red : freeMb < 8.0 ? k_yellow : k_green, line, 2);
    snprintf(line, sizeof(line), "LOW %.1f", lowMb);
    x = c.text(x + 14, 8, lowMb < 4.0 ? k_red : lowMb < 8.0 ? k_yellow : k_white, line, 2);
    snprintf(line, sizeof(line), "IMG %.1f  SND %.1f", static_cast<double>(g_sdlx_surface_bytes) / mb,
             static_cast<double>(g_sdlx_sound_bytes) / mb);
    c.text(x + 14, 8, k_white, line, 2);
}
} // namespace

namespace {
// The test strip: a status line and the log's last lines (repeats counted on one line, not scrolled)
constexpr int k_test_lines = 4;
constexpr int k_test_h = 6 + 12 + k_line_h * k_test_lines + 4;
constexpr int k_test_y = k_screen_h - 12 - k_test_h;    //(above a TV's overscan)
bool g_test_hud = false;
volatile LONG g_test_dirty = 1;
char g_test_status[120] = "";
struct TestLine {
    char text[100];
    int count;
    bool error;
};
TestLine g_test_log[k_test_lines] = {};
int g_test_log_count = 0;
int g_test_errors = 0;

void testAppend(const char* text, bool error)
{
    if (error)
        g_test_errors++;
    if (g_test_log_count > 0) {
        TestLine& last = g_test_log[(g_test_log_count - 1) % k_test_lines];
        if (strncmp(last.text, text, sizeof(last.text) - 1) == 0) {
            last.count++;
            g_test_dirty = 1;
            return;
        }
    }
    TestLine& line = g_test_log[g_test_log_count % k_test_lines];
    snprintf(line.text, sizeof(line.text), "%s", text);
    line.count = 1;
    line.error = error;
    g_test_log_count++;
    g_test_dirty = 1;
}

void drawTestStrip(Uint8* pixels, int pitch)
{
    const Canvas c {pixels, pitch};
    c.fill(0, 0, k_screen_w, k_test_h, 0xFF101830u);
    c.fill(0, 0, k_screen_w, 1, k_dim);
    int x = c.text(16, 6, k_white, g_test_status);
    char errors[32];
    snprintf(errors, sizeof(errors), "ERRORS %d", g_test_errors);
    c.text(SDL_max(x + 12, k_screen_w - 96), 6, g_test_errors ? k_red : k_green, errors);
    const int shown = SDL_min(g_test_log_count, k_test_lines);
    if (shown == 0)
        c.text(16, 18, k_dim, "(no errors)");
    for (int i = 0; i < shown; i++) {
        const TestLine& line = g_test_log[(g_test_log_count - shown + i) % k_test_lines];
        char text[120];
        if (line.count > 1)
            snprintf(text, sizeof(text), "%s  (x%d)", line.text, line.count);
        else
            snprintf(text, sizeof(text), "%s", line.text);
        c.text(16, 18 + i * k_line_h, line.error ? k_red : k_yellow, text);
    }
}
} // namespace

void sdlx_test_note_error(const char* text)
{
    testAppend(text, true);
}

void SDL_XboxSetTestStatus(const char* line)
{
    g_test_hud = true;
    if (strncmp(g_test_status, line ? line : "", sizeof(g_test_status) - 1) != 0) {
        snprintf(g_test_status, sizeof(g_test_status), "%s", line ? line : "");
        g_test_dirty = 1;
    }
}

void SDL_XboxTestLog(const char* line)
{
    sdlx_log("[test] %s\n", line ? line : "");
    testAppend(line ? line : "", true);
}

void SDL_XboxSetMemoryHud(bool on, const char* label)
{
    g_memory_hud = on;
    g_stage_profile = on;
    snprintf(g_memory_hud_label, sizeof(g_memory_hud_label), "%s", label ? label : "");
}

void sdlx_overlay_draw(Uint8* pixels, int pitch, int bpp)
{
    g_canvas_bpp = bpp;
    if (g_memory_hud) {
        //(drawn into a strip of its own every 2 seconds, and the strip copied onto each frame: drawn on
        //each frame, it was about 4 ms of every frame of a test, and each drawing takes several)
        constexpr int k_hud_h = 58;
        static Uint8 strip[k_screen_w * 4 * k_hud_h];
        static int stripBpp = 0;
        static unsigned frames = 0;
        const int stripPitch = k_screen_w * bpp;
        //(its three parts on three frames in a row, every 2 seconds; all three when the format changes)
        const unsigned phase = frames++ % 120;
        if (stripBpp != bpp || phase < 3) {
            const Uint64 hudStart = sdlx_cycles();
            const bool all = stripBpp != bpp;
            stripBpp = bpp;
            for (int part = 0; part < 3; part++)
                if (all || static_cast<unsigned>(part) == phase)
                    drawMemoryHud(strip, stripPitch, part);
            g_hud_cycles += sdlx_cycles() - hudStart;
        }
        for (int y = 0; y < k_hud_h; y++)
            memcpy(pixels + static_cast<size_t>(y) * pitch, strip + static_cast<size_t>(y) * stripPitch, static_cast<size_t>(stripPitch));
    }
    if (g_test_hud) {
        //(as the memory line: drawn into a strip of its own when it changes, the strip copied onto each frame)
        static Uint8 strip[k_screen_w * 4 * k_test_h];
        static int stripBpp = 0;
        const int stripPitch = k_screen_w * bpp;
        if (stripBpp != bpp || InterlockedExchange(&g_test_dirty, 0)) {
            const Uint64 hudStart = sdlx_cycles();
            stripBpp = bpp;
            drawTestStrip(strip, stripPitch);
            g_hud_cycles += sdlx_cycles() - hudStart;
        }
        for (int y = 0; y < k_test_h; y++)
            memcpy(pixels + static_cast<size_t>(k_test_y + y) * pitch, strip + static_cast<size_t>(y) * stripPitch,
                   static_cast<size_t>(stripPitch));
    }
    if (!g_sdlx_overlay)
        return;
    const Uint64 start = sdlx_cycles();
    const Canvas c {pixels, pitch};

    constexpr int X = 8, Y = 8, W = 336;
    int y = Y + 4;
    const int x = X + 5;

    // How tall the panel is: worked out from what it shows
    int rows = 0;
    for (const Section& s : g.sections)
        rows += s.name ? 1 : 0;
    int counters = 0;
    for (const Counter& k : g.counters)
        counters += k.name ? 1 : 0;
    const int chart_h = 64;
    const int h = 4 + k_line_h * 3 + 4 + chart_h + 4 + k_line_h * 2 + k_line_h * (rows + 6) + 4 +
                  (counters ? k_line_h * ((counters + 2) / 3) + 4 : 0) + k_line_h * (1 + SDL_max(g.spike_count, 1)) + 4;
    c.darken(X, Y, W, h);
    c.fill(X, Y, W, 1, k_dim);
    c.fill(X, Y + h - 1, W, 1, k_dim);
    c.fill(X, Y, 1, h, k_dim);
    c.fill(X + W - 1, Y, 1, h, k_dim);

    // The frame rate
    int tx = c.textf(x, y, g.fps >= 59.0 ? k_green : g.fps >= 50.0 ? k_yellow : k_red, "%.1f FPS", g.fps);
    tx = c.textf(tx + 8, y, k_white, "FRAME %.1f", g.frame_ms);
    tx = c.textf(tx + 8, y, msColor(g.worst_ms, 20.0, 34.0), "WORST %.1f", g.worst_ms);
    c.textf(tx + 8, y, g.late_shown ? k_red : k_gray, "LATE %u/S", static_cast<unsigned>(g.late_shown));
    y += k_line_h;
    tx = c.textf(x, y, k_gray, "CPU %.0f MHZ  BUFFERS %d  AUDIO %.0f%%", g.mhz, g_sdlx_back_buffers + 1, g.audio_pct);
    y += k_line_h;
    c.textf(x, y, g.free_mb < 4.0 ? k_red : k_gray, "RAM FREE %.1f / %.0f MB", g.free_mb, g.total_mb);
    y += k_line_h + 4;

    // The chart: 2 px a ms, 32 ms tall; a bar's parts stacked from the bottom
    const int cx = x, cy = y, cw = k_history;
    c.fill(cx - 1, cy - 1, cw + 2, chart_h + 2, 0xFF101418u);
    for (int i = 0; i < k_history; i++) {
        const Uint16* f = g.history[(g.history_next + i) % k_history];
        int bottom = cy + chart_h;
        int total = 0;
        for (int p = 0; p < k_parts; p++) {
            total += f[p];
            const int top = cy + chart_h - total * 2 / 100;
            const int from = SDL_max(top, cy);
            if (from < bottom)
                c.fill(cx + i, from, 1, bottom - from, k_part_colors[p]);
            bottom = SDL_max(from, cy);
        }
        if (total * 2 / 100 > chart_h)
            c.fill(cx + i, cy, 1, 2, k_red);    //(off the top)
    }
    for (int i = 0; i < cw; i += 2) {
        c.put(cx + i, cy + chart_h - 33, k_yellow);    // 16.7 ms
        c.put(cx + i, cy + chart_h - 64 + 1, k_red);   // 32 ms
    }
    c.text(cx + cw + 4, cy + chart_h - 37, k_yellow, "16");
    c.text(cx + cw + 4, cy, k_red, "32 MS");
    // The legend
    int ly = cy + 14;
    for (int p = 0; p < k_parts; p++) {
        const char* name = p < g.parts_used ? g.part_names[p] : p == k_parts - 2 ? "PRESENT" : p == k_parts - 1 ? "REST" : nullptr;
        if (!name)
            continue;
        c.fill(cx + cw + 4, ly + 1, 5, 5, k_part_colors[p]);
        c.text(cx + cw + 12, ly, k_gray, name);
        ly += k_line_h;
    }
    y += chart_h + 4;

    // The sections: the game's (inside ones indented), then this layer's
    c.text(x, y, k_gray, "SECTION");
    c.text(x + 132, y, k_gray, "AVG MS");
    c.text(x + 180, y, k_gray, "MAX MS");
    c.text(x + 228, y, k_gray, "CALLS/S");
    y += k_line_h;
    auto row = [&](const char* name, bool inner, double avg, double worst, long calls, Uint32 color) {
        c.text(x + (inner ? 8 : 0), y, color, name);
        c.textf(x + 132, y, msColor(avg, 8.0, 14.0), "%6.2f", avg);
        if (worst >= 0)
            c.textf(x + 180, y, msColor(worst, 12.0, 17.0), "%6.2f", worst);
        if (calls >= 0)
            c.textf(x + 228, y, k_gray, "%6ld", calls);
        y += k_line_h;
    };
    for (const Section& s : g.sections) {
        if (s.name && s.top)
            row(s.name, false, s.avg_ms, s.worst_ms, s.calls, k_part_colors[s.part >= 0 ? s.part : 0]);
    }
    for (const Section& s : g.sections) {
        if (s.name && !s.top)
            row(s.name, true, s.avg_ms, s.worst_ms, s.calls, k_white);
    }
    row("BLIT", true, g.blit_ms, -1, -1, k_white);
    c.textf(x + 228, y - k_line_h, k_gray, "%u/F %uK PX", static_cast<unsigned>(g.blits_per_frame), static_cast<unsigned>(g.kpixels_per_frame));
    row("FILL", true, g.fill_ms, -1, -1, k_white);
    row("PRESENT COPY", false, g.copy_ms, -1, -1, k_part_colors[k_parts - 2]);
    row("PRESENT SWAP+WAIT", false, g.swap_ms, -1, -1, k_part_colors[k_parts - 2]);
    row("THIS OVERLAY", false, g.overlay_ms, -1, -1, k_gray);
    y += 4;

    // The game's counters, three a line
    if (counters) {
        int n = 0;
        for (const Counter& k : g.counters) {
            if (!k.name)
                continue;
            c.textf(x + (n % 3) * 100, y, k_white, "%s %d", k.name, k.value);
            if (++n % 3 == 0)
                y += k_line_h;
        }
        if (n % 3)
            y += k_line_h;
        y += 4;
    }

    // The slow frames
    c.textf(x, y, k_gray, "SLOW FRAMES (> %.0f MS):", toMs(k_spike_ns));
    y += k_line_h;
    if (g.spike_count == 0)
        c.text(x + 8, y, k_gray, "NONE YET");
    for (int i = g.spike_count - 1; i >= 0; i--) {
        const Spike& s = g.spikes[i];
        int biggest = 0;
        for (int p = 1; p < k_parts; p++) {
            if (s.part_ms[p] > s.part_ms[biggest])
                biggest = p;
        }
        const char* part = biggest < g.parts_used ? g.part_names[biggest] : biggest == k_parts - 2 ? "PRESENT" : "REST";
        int sx = c.textf(x + 8, y, k_gray, "%.0fS", s.at_s);
        sx = c.textf(SDL_max(sx + 6, x + 50), y, msColor(s.frame_ms, 20.0, 34.0), "%.1f", s.frame_ms);
        sx = c.textf(sx + 6, y, k_part_colors[biggest], "%s %.1f", part, s.part_ms[biggest]);
        if (s.inner && s.inner_ms >= 1.0)
            sx = c.textf(sx + 6, y, k_white, "(%s %.1f)", s.inner, s.inner_ms);
        if (s.ticks >= 0)
            c.textf(sx + 6, y, k_gray, "T%d", s.ticks);
        y += k_line_h;
    }

    g.overlay_cycles += sdlx_cycles() - start;
}


/* ---- The crash screen ---------------------------------------------------- */

void sdlx_fatal_draw(Uint8* pixels, int pitch, int bpp, const char* title, const char* message)
{
    sdlx_report_draw(pixels, pitch, bpp, "The game crashed", k_red, title, message);
}

void sdlx_report_draw(Uint8* pixels, int pitch, int bpp, const char* heading, Uint32 color, const char* title, const char* message)
{
    g_canvas_bpp = bpp;
    const Canvas c {pixels, pitch};
    c.fill(0, 0, k_screen_w, k_screen_h, 0xFF101830u);

    //(inside a TV's overscan)
    const int x = 40;
    int y = 32;
    c.text(x, y, color, heading, 3);
    y += k_line_h * 3 + 6;
    c.text(x, y, k_yellow, title, 2);
    y += k_line_h * 2 + 4;
    //(a long report, the tests': the small font, and room for it)
    const bool longText = strlen(message) > 240;
    y = wrappedText(c, x, y, k_white, message, longText ? 1 : 2, longText ? 360 : 250) + 6;

    c.text(x, y, k_gray, "Doing:", 2);
    y = wrappedText(c, x + 7 * k_char_w * 2, y, k_white, sdlx_crash_context(), 2, y + k_line_h * 4);

    MEMORYSTATUS memory;
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatus(&memory);
    const double free_mb = static_cast<double>(memory.dwAvailPhys) / (1024.0 * 1024.0);
    const double total_mb = static_cast<double>(memory.dwTotalPhys) / (1024.0 * 1024.0);
    c.text(x, y, k_gray, "Memory:", 2);
    char amount[48];
    snprintf(amount, sizeof(amount), "%.1f MB free of %.0f MB", free_mb, total_mb);
    c.text(x + 8 * k_char_w * 2, y, free_mb < 4.0 ? k_red : k_white, amount, 2);
    y += k_line_h * 2 + 6;

    // The biggest images (where the memory is), then the log's last lines (what led up to it)
    const int bottom = k_screen_h - 40 - k_line_h * 2;
    static char biggest[10][64];
    const int images = sdlx_biggest_surfaces(biggest, 10);
    if (images > 0) {
        c.text(x, y, k_gray, "The biggest images:");
        y += k_line_h + 2;
        for (int i = 0; i < images; i += 2, y += k_line_h) {
            c.text(x, y, k_dim + 0x00404040u, biggest[i]);
            if (i + 1 < images)
                c.text(x + 290, y, k_dim + 0x00404040u, biggest[i + 1]);
        }
        y += 4;
    }
    //(all of them, by folder: two lines of it)
    static char groups[512];
    if (sdlx_surface_groups(groups, sizeof(groups)) > 0) {
        c.text(x, y, k_gray, "Images by folder:");
        y += k_line_h + 2;
        const int per = 96;
        for (int start = 0; start < static_cast<int>(strlen(groups)) && start < per * 5; start += per, y += k_line_h) {
            char line[per + 1];
            snprintf(line, sizeof(line), "%s", groups + start);
            c.text(x, y, k_dim + 0x00404040u, line);
        }
        y += 4;
    }
    const char* lines[12];
    const int have = sdlx_log_tail(lines, 12);
    const int fit = SDL_min(have, (bottom - y - k_line_h - 4) / k_line_h);
    if (fit > 0) {
        c.text(x, y, k_gray, "The log's last lines:");
        y += k_line_h + 2;
        for (int i = have - fit; i < have; i++, y += k_line_h)
            c.text(x, y, k_dim + 0x00404040u, lines[i]);
    }

    c.text(x, k_screen_h - 36 - k_line_h * 2, k_green, "Press A or Start: back to the dashboard", 2);
}

int sdlx_report_pages(const char* message, const char** starts, int max)
{
    const Canvas none {nullptr, 0};
    int pages = 0;
    const char* s = message;
    while (*s && pages < max) {
        starts[pages++] = s;
        wrappedText(none, k_report_x, k_report_top, 0, s, 1, k_report_bottom, &s, false);
    }
    return pages;
}

void sdlx_report_page_draw(Uint8* pixels, int pitch, int bpp, const char* heading, Uint32 color, const char* title, const char* page,
                           int number, int pages)
{
    g_canvas_bpp = bpp;
    const Canvas c {pixels, pitch};
    c.fill(0, 0, k_screen_w, k_screen_h, 0xFF101830u);
    const int x = k_report_x;
    int y = 32;
    c.text(x, y, color, heading, 3);
    y += k_line_h * 3 + 6;
    c.text(x, y, k_yellow, title, 2);
    wrappedText(c, x, k_report_top, k_white, page, 1, k_report_bottom);

    MEMORYSTATUS memory;
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatus(&memory);
    char line[96];
    snprintf(line, sizeof(line), "Memory: %.1f MB free of %.0f MB", static_cast<double>(memory.dwAvailPhys) / (1024.0 * 1024.0),
             static_cast<double>(memory.dwTotalPhys) / (1024.0 * 1024.0));
    c.text(x, k_report_bottom + 6, k_gray, line, 2);
    snprintf(line, sizeof(line), "Page %d of %d (the next in 8 s)   A or Start: back to the dashboard", number, pages);
    c.text(x, k_screen_h - 36 - k_line_h * 2, k_green, line, 2);
}

void SDL_XboxTakeSlowFrames(char* out, int size)
{
    if (!out || size <= 0)
        return;
    StageFrames& st = g_stage_frames;
    //(the causes, the most frequent first)
    for (int a = 0; a < st.cause_count; a++) {
        for (int b = a + 1; b < st.cause_count; b++) {
            if (st.causes[b].count > st.causes[a].count) {
                const SlowCause t = st.causes[a];
                st.causes[a] = st.causes[b];
                st.causes[b] = t;
            }
        }
    }
    int n = snprintf(out, size, "%u on time, %u dropped one refresh, %u dropped more", st.on_time, st.one_late, st.later);
    for (int i = 0; i < st.cause_count && i < 3 && n > 0 && n < size; i++) {
        const SlowCause& c = st.causes[i];
        n += snprintf(out + n, size - n, "%s%s %u (worst %.0f ms", i == 0 ? "; late: " : ", ", c.label, c.count, c.worst_ms);
        //(its frames' average in their biggest sections: where its time goes)
        bool used[32] = {};
        for (int pick = 0; pick < 4 && n > 0 && n < size; pick++) {
            int best = -1;
            for (int k = 0; k < k_sections && k < 32; k++) {
                if (g.sections[k].name && !used[k] && c.ms[k] >= 0.05 * c.count && (best < 0 || c.ms[k] > c.ms[best]))
                    best = k;
            }
            if (best < 0)
                break;
            used[best] = true;
            n += snprintf(out + n, size - n, "%s%s %.1f", pick == 0 ? "; " : " ", g.sections[best].name, c.ms[best] / c.count);
        }
        if (n > 0 && n < size)
            n += snprintf(out + n, size - n, ")");
    }
    //(the late frames' average: the whole, and each section's, the biggest first)
    const Uint32 late = st.one_late + st.later;
    if (late > 0 && n > 0 && n < size) {
        n += snprintf(out + n, size - n, "; a late frame %.1f ms:", st.late_frame_ms / late);
        bool used[32] = {};
        for (int pick = 0; pick < 4 && n > 0 && n < size; pick++) {
            int best = -1;
            for (int i = 0; i < k_sections && i < 32; i++) {
                if (g.sections[i].name && !used[i] && st.late_ms[i] > 0.0 && (best < 0 || st.late_ms[i] > st.late_ms[best]))
                    best = i;
            }
            if (best < 0)
                break;
            used[best] = true;
            n += snprintf(out + n, size - n, " %s %.1f", g.sections[best].name, st.late_ms[best] / late);
        }
    }
    g_stage_frames = StageFrames();
}

/* ---- The late frames' dump (a test run: T:\perf_dump.txt) ---------------- */

namespace {
char g_dump[192 * 1024];
size_t g_dump_len = 0;
bool g_dump_started = false;

void dumpf(const char* fmt, ...)
{
    if (g_dump_len + 512 > sizeof(g_dump))
        return;    //(full until the next write)
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(g_dump + g_dump_len, sizeof(g_dump) - g_dump_len, fmt, args);
    va_end(args);
    if (n > 0)
        g_dump_len += static_cast<size_t>(n) < sizeof(g_dump) - g_dump_len ? static_cast<size_t>(n) : 0;
}

// The blit paths that took 0.5 ms or more, and the memory line's drawing
void dumpLayerDetail(const LayerMark& m)
{
    for (int i = 0; i < k_blit_paths; i++) {
        const double ms = toMs(cyclesToNs(m.path_cycles[i]));
        if (ms >= 0.5)
            dumpf("  %s %.1f/%uK", g_sdlx_blit_path_names[i], ms, static_cast<unsigned>(m.path_px[i] / 1000));
    }
    if (m.hud)
        dumpf("  hud %.1f", toMs(cyclesToNs(m.hud)));
}

// One late frame: its time, the refreshes it took, where, each section of 0.3 ms or more, and the
// layer's own share (blits, fills, the present)
void dumpLateFrame(unsigned refreshes)
{
    const char* context = sdlx_crash_context();
    dumpf("%7.1f s  %5.1f ms  x%u  %-40.40s", static_cast<double>(sdlx_ticks_ns()) / 1e9, g_pending_ms, refreshes, context);
    for (int i = 0; i < k_sections && i < 32; i++) {
        if (g.sections[i].name && g_pending_sections[i] >= 0.3)
            dumpf("  %s %.1f", g.sections[i].name, g_pending_sections[i]);
    }
    dumpf("  | blit %.1f (%u, %uK px)  fill %.1f  present %.1f (copy %.1f, swap+wait %.1f)  mixer %.1f  decode %.1f\n",
        toMs(cyclesToNs(g_pending_layer.blit)), static_cast<unsigned>(g_pending_layer.blits),
        static_cast<unsigned>(g_pending_layer.pixels / 1000), toMs(cyclesToNs(g_pending_layer.fill)),
        toMs(cyclesToNs(g_pending_present_cycles)), toMs(cyclesToNs(g_pending_layer.copy)), toMs(cyclesToNs(g_pending_layer.swap)),
        toMs(cyclesToNs(g_pending_layer.mixer)), toMs(cyclesToNs(g_pending_layer.decode)));
    g_dump_len -= g_dump_len > 0 && g_dump[g_dump_len - 1] == '\n' ? 1 : 0;
    dumpLayerDetail(g_pending_layer);
    dumpf("\n");
}

// The match frames that took the most of their refresh: their work (the frame less the wait in the
// last present's swap: an on-time frame is a refresh long whatever it did), kept for the stage's
// end. A match's loading frame (100 ms or more) is not one of them
struct WorkFrame {
    double work_ms = 0, frame_ms = 0, at_s = 0;
    double sections[32] = {};
    LayerMark layer;
    Uint64 present_cycles = 0;
    char where[48] = "";
};
constexpr int k_work_frames = 10;
WorkFrame g_work[k_work_frames];
int g_work_count = 0;
Uint32 g_match_frames = 0;
double g_match_work_total = 0;

void noteMatchFrame()
{
    const char* context = sdlx_crash_context();
    if (strncmp(context, "A match", 7) != 0 || g_pending_ms >= 100.0)
        return;
    const double work = g_pending_ms - toMs(cyclesToNs(g_pending_layer.swap));
    g_match_frames++;
    g_match_work_total += work;
    int slot = g_work_count;
    if (g_work_count == k_work_frames) {
        slot = 0;
        for (int i = 1; i < k_work_frames; i++) {
            if (g_work[i].work_ms < g_work[slot].work_ms)
                slot = i;
        }
        if (g_work[slot].work_ms >= work)
            return;
    } else {
        g_work_count++;
    }
    WorkFrame& f = g_work[slot];
    f.work_ms = work;
    f.frame_ms = g_pending_ms;
    f.at_s = static_cast<double>(sdlx_ticks_ns()) / 1e9;
    memcpy(f.sections, g_pending_sections, sizeof(f.sections));
    f.layer = g_pending_layer;
    f.present_cycles = g_pending_present_cycles;
    snprintf(f.where, sizeof(f.where), "%s", context);
}

void dumpMatchFrames()
{
    if (g_match_frames == 0)
        return;
    dumpf("  match frames: %u, their work %.1f ms on average; the slowest:\n", static_cast<unsigned>(g_match_frames),
        g_match_work_total / g_match_frames);
    for (int a = 0; a < g_work_count; a++) {
        for (int b = a + 1; b < g_work_count; b++) {
            if (g_work[b].work_ms > g_work[a].work_ms) {
                const WorkFrame t = g_work[a];
                g_work[a] = g_work[b];
                g_work[b] = t;
            }
        }
    }
    for (int i = 0; i < g_work_count; i++) {
        const WorkFrame& f = g_work[i];
        dumpf("%7.1f s  work %5.1f ms (frame %.1f)  %-40.40s", f.at_s, f.work_ms, f.frame_ms, f.where);
        for (int k = 0; k < k_sections && k < 32; k++) {
            if (g.sections[k].name && f.sections[k] >= 0.3)
                dumpf("  %s %.1f", g.sections[k].name, f.sections[k]);
        }
        dumpf("  | blit %.1f (%u, %uK px)  fill %.1f  copy %.1f  mixer %.1f  decode %.1f", toMs(cyclesToNs(f.layer.blit)),
            static_cast<unsigned>(f.layer.blits), static_cast<unsigned>(f.layer.pixels / 1000), toMs(cyclesToNs(f.layer.fill)),
            toMs(cyclesToNs(f.layer.copy)), toMs(cyclesToNs(f.layer.mixer)), toMs(cyclesToNs(f.layer.decode)));
        dumpLayerDetail(f.layer);
        dumpf("\n");
    }
    g_work_count = 0;
    g_match_frames = 0;
    g_match_work_total = 0;
}
} // namespace

void SDL_XboxPerfNote(const char* line)
{
    if (line)
        dumpf("%7.1f s  note: %s\n", static_cast<double>(sdlx_ticks_ns()) / 1e9, line);
}

void SDL_XboxPerfDumpFlush(const char* heading)
{
    dumpMatchFrames();
    //(the 32-bit images drawn onto the 16-bit screen this stage, the costliest first)
    static char slow32[1400];
    if (sdlx_take_slow32(slow32, sizeof(slow32), static_cast<double>(cyclesToNs(1000000))) > 0)
        dumpf("  32-bit images drawn on the 16-bit screen (the slow way), the costliest:\n%s", slow32);
    //(the first write of the run starts the file again)
    FILE* out = fopen("T:\\perf_dump.txt", g_dump_started ? "ab" : "wb");
    g_dump_started = true;
    if (!out)
        return;
    if (heading)
        fprintf(out, "==== %s\n", heading);
    fwrite(g_dump, 1, g_dump_len, out);
    fclose(out);
    g_dump_len = 0;
}

void sdlx_overlay_vblanks(unsigned refreshes)
{
    if (!g_stage_profile || refreshes == 0 || refreshes > 600)
        return;
    StageFrames& st = g_stage_frames;
    st.frames++;
    if (refreshes == 1) {
        st.on_time++;
        return;
    }
    dumpLateFrame(refreshes);
    if (refreshes == 2)
        st.one_late++;
    else
        st.later++;
    for (int i = 0; i < 32; i++)
        st.late_ms[i] += g_pending_sections[i];
    st.late_frame_ms += g_pending_ms;
    int i = 0;
    while (i < st.cause_count && strcmp(st.causes[i].label, g_pending_cause) != 0)
        i++;
    if (i == st.cause_count && st.cause_count < k_causes)
        snprintf(st.causes[st.cause_count++].label, sizeof(st.causes[0].label), "%s", g_pending_cause);
    if (i < st.cause_count) {
        st.causes[i].count++;
        if (g_pending_ms > st.causes[i].worst_ms)
            st.causes[i].worst_ms = g_pending_ms;
        for (int k = 0; k < 32; k++)
            st.causes[i].ms[k] += g_pending_sections[k];
    }
}
