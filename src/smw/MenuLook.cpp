// The menus' look (MenuLook.h): the buttons' prompts in the title bar, the focus frame and its motion

#include "MenuLook.h"

#include "DebugProfile.h"

#include "ui/MI_MenuPanel.h"
#include "ResourceManager.h"
#include "SimulationState.h"
#include "ui/MI_Image.h"
#include "ui/MI_Text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
void roundBox(int x, int y, int w, int h, SDL_Color c);

// Whether the menu drawn has no footer (a screen the whole of which is its picture): only then are the
// prompts in its title bar (the others have them in their footer)
bool s_hintsInTitle = false;

} // namespace

void setMenuHintsInTitle(bool inTitle)
{
    s_hintsInTitle = inTitle;
}

// What the buttons do, in the title bar of the menus (with a controller: with the keyboard and mouse
// the menus look as they always have): choose, change a value, select at the left (as much as fits
// before the title), back at the right when it goes back
void drawMenuHints(const UI_Menu& menu)
{
    if (!s_hintsInTitle || prompts::lastDevice() != prompts::Device::Controller)
        return;
    using prompts::Pad;
    using prompts::Prompt;
    using prompts::menuKey;
    const MI_HeaderText* title = menu.Title();
    if (!title)
        return;
    constexpr int GAP = 10;
    constexpr int Y = 2;

    std::vector<Prompt> left;
    const Prompt change {{Pad::Left, Pad::Right}, {menuKey(prompts::MENU_LEFT), menuKey(prompts::MENU_RIGHT)}, "change"};
    if (menu.ChangingValue()) {
        left = {change, {{Pad::A}, {menuKey(prompts::MENU_SELECT)}, "done"}};
    } else {
        left = {{{Pad::Up, Pad::Down}, {menuKey(prompts::MENU_UP), menuKey(prompts::MENU_DOWN)}, "choose"}};
        left.push_back({{Pad::A}, {menuKey(prompts::MENU_SELECT)}, "select"});
    }
    if (menu.Paged())
        left.push_back({{Pad::LB, Pad::RB}, {"PgUp", "PgDn"}, "page"});
    //(their labels large, read from a couch: the least needed drop out first if the bar is short)
    prompts::setLargeLabels(true);
    struct SmallAgain {
        ~SmallAgain() { prompts::setLargeLabels(false); }
    } smallAgain;
    //(clear of the title: the least needed first out)
    while (!left.empty() && 8 + prompts::promptsWidth(left, GAP) > title->left() - 20)
        left.erase(left.begin());
    //(each group on a dark pill, as the hint bar at the bottom: apart from the title bar's own)
    auto pill = [](int x, int w) {
        //(inside the title bar's rim)
        roundBox(x - 6, 4, w + 12, 24, {0, 0, 0, 255});
        roundBox(x - 4, 6, w + 8, 20, {16, 28, 84, 255});
    };
    if (!left.empty()) {
        const int w = prompts::promptsWidth(left, GAP);
        pill(8, w);
        prompts::drawPrompts(8 + w / 2, Y + 5, left, GAP);
    }

    if (menu.CancelCode() != MENU_CODE_NONE) {
        const std::vector<Prompt> right {{{Pad::B}, {menuKey(prompts::MENU_CANCEL)}, "back"}};
        const int w = prompts::promptsWidth(right, GAP);
        if (App::screenWidth - 8 - w > title->right() + 20) {
            pill(App::screenWidth - 8 - w, w);
            prompts::drawPrompts(App::screenWidth - 8 - w / 2, Y + 5, right, GAP);
        }
    }
}

namespace {

// Rounded boxes in pixels (radius 3: a row's ends come in 3, 1, 1 pixels near the top and bottom)
int roundInset(int row, int h)
{
    static constexpr int IN[3] = {3, 1, 1};
    if (row < 3)
        return IN[row];
    if (row >= h - 3)
        return IN[h - 1 - row];
    return 0;
}

// A shape's rows, each one or two spans (x, width): the rows in a run with the same spans filled
// as one rectangle. A rounded box's sides are straight but for its corners: one fill each, not one a
// row (a tall control's focus frame was some 1400 fills a frame; on the Xbox each is a call to the
// drawing, and the frame took most of the menu's frame time)
struct RowSpans {
    int a, aw, b, bw;
    bool operator==(const RowSpans&) const = default;
};
template <typename Spans>
void fillRows(int y, int h, Spans&& spansOf, SDL_Color c)
{
    if (h <= 0)
        return;
    int start = 0;
    RowSpans run = spansOf(0);
    for (int row = 1; row <= h; row++) {
        const RowSpans next = row < h ? spansOf(row) : RowSpans {};
        if (row < h && next == run)
            continue;
        prompts::fill(run.a, y + start, run.aw, row - start, c);
        if (run.bw > 0)
            prompts::fill(run.b, y + start, run.bw, row - start, c);
        start = row;
        run = next;
    }
}

// A filled rounded box
void roundBox(int x, int y, int w, int h, SDL_Color c)
{
    fillRows(y, h, [&](int row) {
        const int in = roundInset(row, h);
        return RowSpans {x + in, w - 2 * in, 0, 0};
    }, c);
}

// A rounded ring `t` pixels thick (only the ring: what's inside shows through)
void roundRing(int x, int y, int w, int h, int t, SDL_Color c)
{
    fillRows(y, h, [&](int row) {
        const int outer = roundInset(row, h);
        if (row < t || row >= h - t)
            return RowSpans {x + outer, w - 2 * outer, 0, 0};
        const int inner = t + roundInset(row - t, h - 2 * t);
        return RowSpans {x + outer, inner - outer, x + w - inner, inner - outer};
    }, c);
}

SDL_Color mix(SDL_Color a, SDL_Color b, float t)
{
    auto m = [t](Uint8 p, Uint8 q) { return static_cast<Uint8>(static_cast<float>(p) + (static_cast<float>(q) - static_cast<float>(p)) * t); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 255};
}

// The pixels around a shape (`mask`, w x h): how far each one is from it, 1 to `width` (0: in it,
// or farther); the steps alternate 8 and 4 neighbors, so that the corners come out round
std::vector<Uint8> ringAround(const std::vector<Uint8>& mask, int w, int h, int width)
{
    std::vector<Uint8> dist(mask.size(), 0);
    std::vector<Uint8> grown = mask;
    for (Uint8 step = 1; step <= width; step++) {
        const bool diagonal = (step & 1) != 0;
        std::vector<Uint8> next = grown;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                if (grown[static_cast<size_t>(y) * w + x])
                    continue;
                bool near = false;
                for (int dy = -1; dy <= 1 && !near; dy++) {
                    for (int dx = -1; dx <= 1 && !near; dx++) {
                        if ((dx == 0 && dy == 0) || (!diagonal && dx != 0 && dy != 0))
                            continue;
                        const int nx = x + dx, ny = y + dy;
                        near = nx >= 0 && ny >= 0 && nx < w && ny < h && grown[static_cast<size_t>(ny) * w + nx];
                    }
                }
                if (near) {
                    next[static_cast<size_t>(y) * w + x] = 1;
                    dist[static_cast<size_t>(y) * w + x] = step;
                }
            }
        }
        grown = std::move(next);
    }
    return dist;
}

// While a value is being changed (after A), on the value's part of the control (ValueBox: between
// its arrows), the row's own frame staying as it is: the value is pressed in, recessed into the
// pipe: the pipe's pixels there darker (what the field draws on it, its text, a slider's track and
// marks, keeps its colors), a shadow along its top and left inside edges, light along the bottom and
// right (the pixels there made darker or lighter, so that it works on any field's color); the arrows
// are drawn again over it all, at its sides. One pass over the screen's own pixels: it was the
// control drawn twice more, alone, on a scratch surface, and a color conversion for each edge pixel
// (60 ms of a slider screen's frame on the Xbox)
constexpr int k_pressDarken = 40;    // the pipe's darkening, of 255 (what a black shadow at alpha 40 was)

void drawChangingFocus(const UI_Control& control, const UI_Control::Box& v, float wave)
{
    (void)wave;
    SDL_Surface* const screen = blitdest;
    if (!screen || v.w <= 8 || v.h <= 8)
        return;
    const int bpp = SDL_BYTESPERPIXEL(screen->format);
    if (bpp != 2 && bpp != 4)
        return;
    const int x0 = std::max(0, static_cast<int>(v.x)), y0 = std::max(0, static_cast<int>(v.y));
    const SDL_Rect r {x0, y0, std::min(screen->w, v.x + v.w) - x0, std::min(screen->h, v.y + v.h) - y0};
    if (r.w <= 8 || r.h <= 8)
        return;
    const SDL_PixelFormatDetails* format = SDL_GetPixelFormatDetails(screen->format);
    const bool fast = screen->format == SDL_PIXELFORMAT_ARGB1555;    //(the Xbox's screen)

    //The pipe's colors: the fields' pipe art's (what a field draws on it keeps its colors). A 16-bit
    //screen's: a table of every value (either alpha bit), one look a pixel; a 32-bit one's: a set
    static std::unordered_set<Uint32> pipeColors;
    static std::vector<bool> pipeTable;
    static SDL_PixelFormat pipeFormat = SDL_PIXELFORMAT_UNKNOWN;
    if (pipeFormat != screen->format) {
        pipeFormat = screen->format;
        pipeColors.clear();
        pipeTable.assign(bpp == 2 ? 65536u : 0u, false);
        for (const gfxSprite* art : {&rm->spr_selectfield, &rm->spr_selectfielddisabled}) {
            SDL_Surface* surface = art->getSurface();
            if (!surface)
                continue;
            if (SDL_MUSTLOCK(surface))
                SDL_LockSurface(surface);
            for (int y = 0; y < surface->h; y++) {
                for (int x = 0; x < surface->w; x++) {
                    const RGB c = getRgb(surface, x, y);
                    if (c.r == 255 && c.g == 0 && c.b == 255)
                        continue;
                    const Uint32 mapped = SDL_MapRGB(format, nullptr, c.r, c.g, c.b);
                    pipeColors.insert(mapped);
                    if (bpp == 2) {
                        pipeTable[mapped & 0xFFFFu] = true;
                        if (fast)
                            pipeTable[(mapped ^ 0x8000u) & 0xFFFFu] = true;
                    }
                }
            }
            SDL_UnlockSurface(surface);
        }
    }

    //The edges: EDGE pixels just inside the value part, its corners round; shadow on the sides
    //nearest the top and the left, light on the others, strongest at the very edge (by the part's
    //size only: made again for another size)
    constexpr int EDGE = 3;
    struct FramePixel {
        short x, y;
        signed char shade;    // -100..100: darker (shadow) or lighter (light), in percent
    };
    static int frameW = 0, frameH = 0;
    static std::vector<FramePixel> frame;
    if (frameW != r.w || frameH != r.h) {
        frameW = r.w;
        frameH = r.h;
        std::vector<Uint8> inner(static_cast<size_t>(r.w) * r.h, 0);
        for (int y = EDGE + 1; y < r.h - EDGE - 1; y++) {
            const int in = roundInset(y - EDGE - 1, r.h - 2 * EDGE - 2);
            for (int x = EDGE + 1 + in; x < r.w - EDGE - 1 - in; x++)
                inner[static_cast<size_t>(y) * r.w + x] = 1;
        }
        const std::vector<Uint8> dist = ringAround(inner, r.w, r.h, EDGE);
        static constexpr signed char SHADOW[EDGE + 1] = {0, -42, -60, -74};
        static constexpr signed char LIGHT[EDGE + 1] = {0, 14, 34, 56};
        frame.clear();
        for (int y = 0; y < r.h; y++) {
            for (int x = 0; x < r.w; x++) {
                const Uint8 d = dist[static_cast<size_t>(y) * r.w + x];
                if (!d)
                    continue;
                const int top = y, bottom = r.h - 1 - y, left = x, right = r.w - 1 - x;
                const bool shaded = std::min(top, left) <= std::min(bottom, right);
                const signed char shade = shaded ? SHADOW[d] : LIGHT[d];
                if (shade != 0)
                    frame.push_back({static_cast<short>(x), static_cast<short>(y), shade});
            }
        }
    }

    prof::Scope edgesProfile(prof::Section::FocusEdges);
    if (SDL_MUSTLOCK(screen))
        SDL_LockSurface(screen);
    Uint8* const pixels = static_cast<Uint8*>(screen->pixels);
    if (fast) {
        //(each 5-bit channel through a table: the press, and each edge's shade, made when first needed)
        static Uint8 press[32];
        static Uint8 shadeTable[201][32];
        static bool shadeMade[201] = {};
        static bool pressMade = false;
        if (!pressMade) {
            pressMade = true;
            for (int c = 0; c < 32; c++)
                press[c] = static_cast<Uint8>((c * (255 - k_pressDarken) + 127) / 255);
        }
        auto through = [](Uint16 p, const Uint8* t) {
            return static_cast<Uint16>((p & 0x8000u) | (t[(p >> 10) & 31] << 10) | (t[(p >> 5) & 31] << 5) | t[p & 31]);
        };
        for (int y = r.y; y < r.y + r.h; y++) {
            Uint16* const row = reinterpret_cast<Uint16*>(pixels + static_cast<ptrdiff_t>(y) * screen->pitch) + r.x;
            for (int x = 0; x < r.w; x++) {
                if (pipeTable[row[x]])
                    row[x] = through(row[x], press);
            }
        }
        for (const FramePixel& p : frame) {
            const int s = p.shade + 100;
            if (!shadeMade[s]) {
                shadeMade[s] = true;
                const int t = p.shade < 0 ? -p.shade : p.shade, to = p.shade < 0 ? 0 : 31;
                for (int c = 0; c < 32; c++)
                    shadeTable[s][c] = static_cast<Uint8>((c * (100 - t) + to * t + 50) / 100);
            }
            Uint16* const at = reinterpret_cast<Uint16*>(pixels + static_cast<ptrdiff_t>(r.y + p.y) * screen->pitch) + r.x + p.x;
            *at = through(*at, shadeTable[s]);
        }
    } else {
        //(another screen format (the other platforms'): a color at a time)
        auto at = [&](int x, int y) { return pixels + static_cast<ptrdiff_t>(y) * screen->pitch + x * bpp; };
        auto read = [&](int x, int y) -> Uint32 {
            const Uint8* p = at(x, y);
            return bpp == 4 ? *reinterpret_cast<const Uint32*>(p) : *reinterpret_cast<const Uint16*>(p);
        };
        auto write = [&](int x, int y, Uint32 value) {
            Uint8* p = at(x, y);
            if (bpp == 4)
                *reinterpret_cast<Uint32*>(p) = value;
            else
                *reinterpret_cast<Uint16*>(p) = static_cast<Uint16>(value);
        };
        auto shadeTo = [&](int x, int y, SDL_Color to, int percent) {
            Uint8 cr, cg, cb;
            SDL_GetRGB(read(x, y), format, nullptr, &cr, &cg, &cb);
            auto m = [percent](Uint8 c, Uint8 t) { return static_cast<Uint8>((c * (100 - percent) + t * percent + 50) / 100); };
            write(x, y, SDL_MapRGB(format, nullptr, m(cr, to.r), m(cg, to.g), m(cb, to.b)));
        };
        const int pressPercent = (k_pressDarken * 100 + 127) / 255;
        for (int y = r.y; y < r.y + r.h; y++) {
            for (int x = r.x; x < r.x + r.w; x++) {
                const Uint32 p = read(x, y);
                if (bpp == 2 ? pipeTable[p & 0xFFFFu] : pipeColors.count(p) != 0)
                    shadeTo(x, y, {0, 0, 0, 255}, pressPercent);
            }
        }
        for (const FramePixel& p : frame)
            shadeTo(r.x + p.x, r.y + p.y, p.shade < 0 ? SDL_Color {0, 0, 0, 255} : SDL_Color {255, 255, 255, 255}, p.shade < 0 ? -p.shade : p.shade);
    }
    SDL_UnlockSurface(screen);

    //The arrows over it all, at its sides
    for (MI_Image* arrow : control.ModifyArrows())
        if (arrow)
            arrow->Draw();
}

} // namespace

void releaseMenuLookSurfaces()
{
    //(the changing focus keeps no surfaces now: nothing to free for a match)
}

// The frame around the focused control: a light band between two dark edges (so that it shows on
// the green and gray buttons and on any backdrop), its corners round like the buttons' ends. It
// breathes slowly from white to a pale silver blue; with a controller, a silver pointer bobs at its
// left, at the item the buttons work on. Gold is only for a value being changed (after A: see
// drawChangingFocus), so that the two never look alike.
void drawMenuFocus(const UI_Control& control, bool modifying)
{
    const UI_Control::Box b = control.FocusBox();
    if (b.w <= 0 || !control.DrawsFocusFrame())
        return;
    const Uint64 ms = SDL_GetTicks();
    const float wave = 0.5f + 0.5f * std::sin(static_cast<float>(ms % 1400) * (6.2831853f / 1400.0f));
    const SDL_Color dark {16, 24, 48, 255};
    const SDL_Color silver {208, 216, 232, 255};
    const SDL_Color light = mix({252, 252, 252, 255}, {176, 204, 240, 255}, wave * 0.6f);

    //(2 pixels each, dark, light, dark: no 1-pixel line to flicker on an interlaced TV; 2 more at the
    //sides: a lit pipe's ends reach 8 past its box, the frame goes round them)
    constexpr int LIP = 2;
    {
        prof::Scope ringProfile(prof::Section::FocusRing);
        roundRing(b.x - 6 - LIP, b.y - 6, b.w + 12 + 2 * LIP, b.h + 12, 6, dark);
        roundRing(b.x - 4 - LIP, b.y - 4, b.w + 8 + 2 * LIP, b.h + 8, 2, light);
    }
    //(its value being changed: that part of it, in gold)
    if (modifying)
        drawChangingFocus(control, control.ValueBox(), wave);

    if (prompts::lastDevice() != prompts::Device::Controller)
        return;
    //(the pointer: a silver arrowhead, a few pixels to and fro)
    const int bob = static_cast<int>(wave * 3.0f + 0.5f);
    const int px = b.x - 6 - LIP - 2 - 12 - bob;
    const int py = b.y + b.h / 2 - 9;
    if (px < 2)
        return;
    //(lit from above: a white edge on top, a darker steel underneath)
    prompts::art(px, py, {
        "dd    ",
        "dhd   ",
        "dhgd  ",
        "dhggd ",
        "dhgggd",
        "dggod ",
        "dgod  ",
        "dod   ",
        "dd    ",
    }, {{'d', dark}, {'g', silver}, {'h', {255, 255, 255, 255}}, {'o', {120, 136, 168, 255}}}, 2);
}

