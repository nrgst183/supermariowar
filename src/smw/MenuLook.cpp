// The menus' look (MenuLook.h): the buttons' prompts in the title bar, the focus frame and its motion

#include "MenuLook.h"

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

// A filled rounded box
void roundBox(int x, int y, int w, int h, SDL_Color c)
{
    for (int row = 0; row < h; row++) {
        const int in = roundInset(row, h);
        prompts::fill(x + in, y + row, w - 2 * in, 1, c);
    }
}

// A rounded ring `t` pixels thick (only the ring: what's inside shows through)
void roundRing(int x, int y, int w, int h, int t, SDL_Color c)
{
    for (int row = 0; row < h; row++) {
        const int outer = roundInset(row, h);
        if (row < t || row >= h - t) {
            prompts::fill(x + outer, y + row, w - 2 * outer, 1, c);
            continue;
        }
        const int inner = t + roundInset(row - t, h - 2 * t);
        prompts::fill(x + outer, y + row, inner - outer, 1, c);
        prompts::fill(x + w - inner, y + row, inner - outer, 1, c);
    }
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
// pipe: darker, a shadow along its top and left inside edges, light along the bottom and right
// (the pixels there made darker or lighter, so that it works on any field's color); the arrows
// are drawn again over it all, at its sides. The darkened part: the control drawn alone on a
// scratch surface (kept while the same control is changed: each frame only blits it and shades
// the edges).
namespace {
SDL_Surface* s_focusScratch = nullptr;    // the screen's size: the changing focus's drawing (drawChangingFocus)
bool s_focusReleased = false;             // freed for a match: the shadow cache goes too, when next drawn
} // namespace

void drawChangingFocus(const UI_Control& control, const UI_Control::Box& v, float wave)
{
    SDL_Surface* const screen = blitdest;
    if (!screen || v.w <= 8 || v.h <= 8)
        return;
    const int bpp = SDL_BYTESPERPIXEL(screen->format);
    if (bpp != 2 && bpp != 4)
        return;
    SDL_Surface*& scratch = s_focusScratch;
    if (!scratch || scratch->w != screen->w || scratch->h != screen->h || scratch->format != screen->format) {
        if (scratch)
            SDL_DestroySurface(scratch);
        scratch = SDL_CreateSurface(screen->w, screen->h, screen->format);
        if (!scratch)
            return;
    }
    const SDL_PixelFormatDetails* format = SDL_GetPixelFormatDetails(screen->format);
    const Uint32 key = SDL_MapRGB(format, nullptr, 255, 0, 255);    //(nothing draws the see-through magenta)

    auto pixel = [bpp](SDL_Surface* s, int x, int y) -> Uint8* {
        return static_cast<Uint8*>(s->pixels) + static_cast<ptrdiff_t>(y) * s->pitch + x * bpp;
    };
    auto read = [&](SDL_Surface* s, int x, int y) -> Uint32 {
        const Uint8* p = pixel(s, x, y);
        return bpp == 4 ? *reinterpret_cast<const Uint32*>(p) : *reinterpret_cast<const Uint16*>(p);
    };
    auto write = [&](SDL_Surface* s, int x, int y, Uint32 value) {
        Uint8* p = pixel(s, x, y);
        if (bpp == 4)
            *reinterpret_cast<Uint32*>(p) = value;
        else
            *reinterpret_cast<Uint16*>(p) = static_cast<Uint16>(value);
    };

    constexpr int EDGE = 3;    // the shaded edges' width
    const std::array<MI_Image*, 2> arrows = control.ModifyArrows();

    struct FramePixel {
        short x, y;
        signed char shade;    // -100..100: darker (shadow) or lighter (light), in percent
    };
    //The value part's light and frame: made again for another control (or if it moved)
    struct Cache {
        const UI_Control* control = nullptr;
        UI_Control::Box box;
        SDL_PixelFormat format = SDL_PIXELFORMAT_UNKNOWN;
        SDL_Rect r {};
        SDL_Surface* shadow = nullptr;    // black where the control is, in the value part; see-through elsewhere
        Uint32 drawn = 0;                 // a sum of what the screen showed there (its text changes: made again)
        std::vector<FramePixel> frame;
    };
    static Cache cache;
    static bool releaseSeen = false;
    if (s_focusReleased && !releaseSeen) {
        //(freed for a match: its shadow too, made again below)
        if (cache.shadow)
            SDL_DestroySurface(cache.shadow);
        cache = Cache();
    }
    releaseSeen = s_focusReleased;
    s_focusReleased = false;
    static Uint64 lastMs = 0;
    const Uint64 nowMs = SDL_GetTicks();
    const bool stale = nowMs - lastMs > 250;    //(after a pause: another screen, maybe another control at that address)
    lastMs = nowMs;
    const int x0 = std::max(0, static_cast<int>(v.x)), y0 = std::max(0, static_cast<int>(v.y));
    const SDL_Rect area {x0, y0, std::min(screen->w, v.x + v.w) - x0, std::min(screen->h, v.y + v.h) - y0};
    if (area.w <= 8 || area.h <= 8)
        return;
    //(what the control drew there this frame, but its arrows, which move: another value, the text
    //scrolling, is another shape to keep out of the shadow)
    Uint32 drawn = 2166136261u;
    {
        std::array<SDL_Rect, 2> skip {};
        for (size_t i = 0; i < arrows.size(); i++) {
            if (arrows[i]) {
                short ax, ay, aw, ah;
                arrows[i]->GetPositionAndSize(ax, ay, aw, ah);
                skip[i] = {ax, ay, aw, ah};
            }
        }
        if (SDL_MUSTLOCK(screen))
            SDL_LockSurface(screen);
        for (int y = area.y; y < area.y + area.h; y++) {
            for (int x = area.x; x < area.x + area.w; x++) {
                bool arrow = false;
                for (const SDL_Rect& s : skip)
                    arrow = arrow || (x >= s.x && x < s.x + s.w && y >= s.y && y < s.y + s.h);
                if (!arrow)
                    drawn = (drawn ^ read(screen, x, y)) * 16777619u;
            }
        }
        SDL_UnlockSurface(screen);
    }
    if (stale || cache.control != &control || cache.box.x != v.x || cache.box.y != v.y || cache.box.w != v.w || cache.box.h != v.h
        || cache.format != screen->format || !cache.shadow || cache.drawn != drawn) {
        cache.control = &control;
        cache.box = v;
        cache.format = screen->format;
        cache.drawn = drawn;
        cache.r = area;
        const SDL_Rect& r = cache.r;

        //The control without its arrows, only its value part
        for (MI_Image* arrow : arrows)
            if (arrow)
                arrow->setVisible(false);
        //(twice: as it is, then without its text, which stays out of the shadow: it keeps its colors)
        auto drawAlone = [&](bool text) {
            SDL_FillSurfaceRect(scratch, &r, key);
            SDL_SetSurfaceClipRect(scratch, &r);
            SDL_Surface* const saved = blitdest;
            blitdest = scratch;
            gfxFont::s_hidden = !text;
            const_cast<UI_Control&>(control).Draw();
            gfxFont::s_hidden = false;
            blitdest = saved;
            SDL_SetSurfaceClipRect(scratch, nullptr);
            std::vector<Uint32> pixels(static_cast<size_t>(r.w) * r.h);
            if (SDL_MUSTLOCK(scratch))
                SDL_LockSurface(scratch);
            for (int y = 0; y < r.h; y++)
                for (int x = 0; x < r.w; x++)
                    pixels[static_cast<size_t>(y) * r.w + x] = read(scratch, r.x + x, r.y + y);
            SDL_UnlockSurface(scratch);
            return pixels;
        };
        const std::vector<Uint32> withText = drawAlone(true);
        const std::vector<Uint32> noText = drawAlone(false);
        for (MI_Image* arrow : arrows)
            if (arrow)
                arrow->setVisible(true);

        if (cache.shadow)
            SDL_DestroySurface(cache.shadow);
        cache.shadow = SDL_CreateSurface(r.w, r.h, screen->format);
        if (!cache.shadow)
            return;
        //(only the pipe goes into the shadow: the pixels of the fields' pipe art's colors; what a
        //field draws on it, a slider's track and marks, keeps its colors as the text does)
        static std::unordered_set<Uint32> pipeColors;
        static SDL_PixelFormat pipeFormat = SDL_PIXELFORMAT_UNKNOWN;
        if (pipeFormat != screen->format) {
            pipeFormat = screen->format;
            pipeColors.clear();
            for (const gfxSprite* art : {&rm->spr_selectfield, &rm->spr_selectfielddisabled}) {
                SDL_Surface* surface = art->getSurface();
                if (!surface)
                    continue;
                if (SDL_MUSTLOCK(surface))
                    SDL_LockSurface(surface);
                for (int y = 0; y < surface->h; y++) {
                    for (int x = 0; x < surface->w; x++) {
                        const RGB c = getRgb(surface, x, y);
                        if (!(c.r == 255 && c.g == 0 && c.b == 255))
                            pipeColors.insert(SDL_MapRGB(format, nullptr, c.r, c.g, c.b));
                    }
                }
                SDL_UnlockSurface(surface);
            }
        }
        const Uint32 black = SDL_MapRGB(format, nullptr, 0, 0, 0);
        if (SDL_MUSTLOCK(cache.shadow))
            SDL_LockSurface(cache.shadow);
        for (int y = 0; y < r.h; y++) {
            for (int x = 0; x < r.w; x++) {
                const size_t i = static_cast<size_t>(y) * r.w + x;
                const bool pipe = noText[i] != key && noText[i] == withText[i] && pipeColors.count(noText[i]) != 0;
                write(cache.shadow, x, y, pipe ? black : key);
            }
        }
        SDL_UnlockSurface(cache.shadow);
        SDL_SetSurfaceColorKey(cache.shadow, true, key);
        SDL_SetSurfaceBlendMode(cache.shadow, SDL_BLENDMODE_BLEND);

        //The edges: EDGE pixels just inside the value part, its corners round; shadow on the sides
        //nearest the top and the left, light on the others, strongest at the very edge
        std::vector<Uint8> inner(static_cast<size_t>(r.w) * r.h, 0);
        for (int y = EDGE + 1; y < r.h - EDGE - 1; y++) {
            const int in = roundInset(y - EDGE - 1, r.h - 2 * EDGE - 2);
            for (int x = EDGE + 1 + in; x < r.w - EDGE - 1 - in; x++)
                inner[static_cast<size_t>(y) * r.w + x] = 1;
        }
        const std::vector<Uint8> dist = ringAround(inner, r.w, r.h, EDGE);
        static constexpr signed char SHADOW[EDGE + 1] = {0, -42, -60, -74};
        static constexpr signed char LIGHT[EDGE + 1] = {0, 14, 34, 56};
        cache.frame.clear();
        for (int y = 0; y < r.h; y++) {
            for (int x = 0; x < r.w; x++) {
                const Uint8 d = dist[static_cast<size_t>(y) * r.w + x];
                if (!d)
                    continue;
                const int top = y, bottom = r.h - 1 - y, left = x, right = r.w - 1 - x;
                const bool shaded = std::min(top, left) <= std::min(bottom, right);
                const signed char shade = shaded ? SHADOW[d] : LIGHT[d];
                if (shade != 0)
                    cache.frame.push_back({static_cast<short>(r.x + x), static_cast<short>(r.y + y), shade});
            }
        }
    }

    (void)wave;
    //The value, pressed in: darker
    SDL_SetSurfaceAlphaMod(cache.shadow, 40);
    SDL_Rect to = cache.r;
    SDL_BlitSurface(cache.shadow, nullptr, screen, &to);

    //Its edges: shadow at the top and left, light at the bottom and right
    if (SDL_MUSTLOCK(screen))
        SDL_LockSurface(screen);
    for (const FramePixel& p : cache.frame) {
        Uint8 cr, cg, cb;
        SDL_GetRGB(read(screen, p.x, p.y), format, nullptr, &cr, &cg, &cb);
        const SDL_Color to = p.shade < 0 ? SDL_Color {0, 0, 0, 255} : SDL_Color {255, 255, 255, 255};
        const SDL_Color c = mix({cr, cg, cb, 255}, to, static_cast<float>(p.shade < 0 ? -p.shade : p.shade) / 100.0f);
        write(screen, p.x, p.y, SDL_MapRGB(format, nullptr, c.r, c.g, c.b));
    }
    SDL_UnlockSurface(screen);

    //The arrows over it all, at its sides
    for (MI_Image* arrow : arrows)
        if (arrow)
            arrow->Draw();
}

} // namespace

void releaseMenuLookSurfaces()
{
    if (s_focusScratch)
        SDL_DestroySurface(s_focusScratch);
    s_focusScratch = nullptr;
    s_focusReleased = true;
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
    roundRing(b.x - 6 - LIP, b.y - 6, b.w + 12 + 2 * LIP, b.h + 12, 6, dark);
    roundRing(b.x - 4 - LIP, b.y - 4, b.w + 8 + 2 * LIP, b.h + 8, 2, light);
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

