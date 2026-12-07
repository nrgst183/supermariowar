#include "SmwTheme.h"

#include "gfx.h"
#include "GameValues.h"
#include "Game.h"
#include "ResourceManager.h"
#include "ui/InputPrompts.h"

#include <algorithm>
#include <vector>

extern CResourceManager* rm;

namespace theme {
namespace {

CResourceManager* g_res = nullptr;

constexpr SDL_Color BLACK {0, 0, 0, 255};

struct Palette {
    SDL_Color light, mid, dark, darker;
};

Palette palette(Tone tone)
{
    switch (tone) {
        case Tone::Green: return {{148, 243, 0, 255}, {107, 203, 0, 255}, {57, 154, 0, 255}, {16, 113, 0, 255}};
        case Tone::Gold: return {{255, 240, 144, 255}, {248, 200, 40, 255}, {208, 144, 0, 255}, {144, 88, 0, 255}};
        case Tone::Red: return {{255, 144, 120, 255}, {224, 56, 32, 255}, {168, 24, 16, 255}, {104, 8, 8, 255}};
        case Tone::Blue: return {{144, 200, 255, 255}, {64, 144, 240, 255}, {32, 96, 200, 255}, {16, 48, 136, 255}};
        case Tone::Dark: return {{88, 96, 112, 255}, {52, 58, 72, 255}, {38, 42, 54, 255}, {24, 26, 34, 255}};
        case Tone::Gray:
        default: return {{176, 192, 192, 255}, {144, 160, 160, 255}, {112, 128, 128, 255}, {80, 96, 96, 255}};
    }
}

void fill(int x, int y, int w, int h, SDL_Color c)
{
    prompts::fill(x, y, w, h, c);
}

// Draws a sprite's area tiled over a rectangle
void tile(const gfxSprite& sprite, const SDL_Rect& src, int x, int y, int w, int h)
{
    for (int ty = 0; ty < h; ty += src.h) {
        for (int tx = 0; tx < w; tx += src.w) {
            const SDL_Rect part {src.x, src.y, std::min(src.w, w - tx), std::min(src.h, h - ty)};
            sprite.draw(x + tx, y + ty, part);
        }
    }
}

} // namespace

void init(CResourceManager* resources)
{
    g_res = resources;
}

CResourceManager& res()
{
    return g_res ? *g_res : *rm;
}

gfxFont& font()
{
    return res().menu_font_small;
}

gfxFont& bigFont()
{
    return res().menu_font_large;
}

SDL_Color shade(SDL_Color c, int percent)
{
    auto channel = [percent](Uint8 v) {
        return static_cast<Uint8>(std::clamp(v * percent / 100, 0, 255));
    };
    return {channel(c.r), channel(c.g), channel(c.b), 255};
}

void block(int x, int y, int w, int h, Tone tone)
{
    const Palette p = palette(tone);
    //The outline (the corners cut), then the bands: light at the top, dark at the bottom
    fill(x + 2, y, w - 4, h, BLACK);
    fill(x, y + 2, w, h - 4, BLACK);
    const bool tall = h >= 24;
    const int light = tall ? 4 : 2;
    const int darker = tall ? 4 : 2;
    fill(x + 2, y + 2, w - 4, h - 4, p.mid);
    fill(x + 2, y + (tall ? 4 : 2), w - 4, light, p.light);
    fill(x + 2, y + h - 2 - darker - 2, w - 4, 2, p.dark);
    fill(x + 2, y + h - 2 - darker, w - 4, darker, p.darker);
    //(a shine at the left end)
    fill(x + 2, y + 2, 2, h - 4 - darker - 2, p.light);
}

const Scheme& scheme()
{
    static const Scheme schemes[] = {
        //Night: deep blue in a white line, a pale blue one and black
        {{20, 56, 128, 255}, {28, 68, 148, 255}, {8, 26, 66, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}, {189, 189, 188, 255},
            {255, 255, 255, 255}, false, true, {216, 228, 248, 255}, true},
        //Pipe: the game's green dialog
        {{57, 154, 0, 255}, {48, 140, 0, 255}, {9, 60, 0, 255}, {107, 203, 0, 255}, {148, 243, 0, 255}, {16, 113, 0, 255},
            {255, 255, 255, 255}, true, false, {}},
        //Castle: dark stone, a riveted brick red rim
        {{40, 34, 40, 255}, {56, 48, 54, 255}, {20, 16, 20, 255}, {192, 56, 40, 255}, {248, 128, 96, 255}, {112, 24, 16, 255},
            {208, 208, 216, 255}, false, false, {}},
        //SMB3: the status bar's own blue
        {{0, 95, 177, 255}, {8, 108, 196, 255}, {0, 48, 104, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}, {189, 189, 188, 255},
            {255, 255, 255, 255}, false, true, {42, 154, 240, 255}},
    };
    return schemes[std::clamp<int>(game_values.overlaycolors, 0, 3)];
}

namespace {

// A box with its corners cut (by `cut` pixels)
void rounded(int x, int y, int w, int h, int cut, SDL_Color c)
{
    if (w <= 0 || h <= 0)
        return;
    fill(x + cut, y, w - 2 * cut, h, c);
    fill(x, y + cut, w, h - 2 * cut, c);
}

// The frame and the body inside x, y, w, h; returns nothing, draws everything
void framed(int x, int y, int w, int h, bool rivets)
{
    const Scheme& c = scheme();
    if (c.thinRim && c.edgeOutside) {
        //Night: black, white, the light edge, black, the body
        rounded(x, y, w, h, 4, BLACK);
        rounded(x + 1, y + 1, w - 2, h - 2, 4, c.rim);
        rounded(x + 3, y + 3, w - 6, h - 6, 3, c.edge);
        rounded(x + 5, y + 5, w - 10, h - 10, 2, BLACK);
        fill(x + 7, y + 7, w - 14, h - 14, c.body);
        return;
    }
    if (c.thinRim) {
        //SMB3: black, white, black, the light edge, the body (rounded)
        rounded(x, y, w, h, 4, BLACK);
        rounded(x + 2, y + 2, w - 4, h - 4, 4, c.rim);
        fill(x + 4, y + h - 4, w - 8, 2, c.rimDark);
        rounded(x + 4, y + 4, w - 8, h - 8, 2, BLACK);
        rounded(x + 6, y + 6, w - 12, h - 12, 2, c.edge);
        fill(x + 8, y + 8, w - 16, h - 16, c.body);
        return;
    }
    //A wide rim, lit at the top and the left, rivets in its corners
    rounded(x, y, w, h, 2, BLACK);
    fill(x + 2, y + 2, w - 4, h - 4, c.rim);
    fill(x + 2, y + 2, w - 4, 2, c.rimLight);
    fill(x + 2, y + 2, 2, h - 4, c.rimLight);
    fill(x + 2, y + h - 4, w - 4, 2, c.rimDark);
    fill(x + w - 4, y + 4, 2, h - 6, c.rimDark);
    fill(x + 6, y + 6, w - 12, h - 12, BLACK);
    fill(x + 8, y + 8, w - 16, h - 16, c.body);
    if (rivets) {
        for (int rx : {x + 2, x + w - 6}) {
            for (int ry : {y + 2, y + h - 6}) {
                fill(rx, ry, 4, 4, BLACK);
                fill(rx, ry, 2, 2, c.rivet);
            }
        }
    }
}

} // namespace

void panel(int x, int y, int w, int h)
{
    const Scheme& c = scheme();
    if (c.sprite) {
        dialog(x, y, w, h);
        return;
    }
    //(the same place as the dialog sprite's box)
    const int bx = x + 6;
    const int by = y + 6;
    const int bw = w - 12;
    const int bh = h - 12;
    if (bw < 16 || bh < 16)
        return;
    rounded(bx + 6, by + 6, bw, bh, 4, BLACK);    //the shadow
    framed(bx, by, bw, bh, true);
}

void statusFrame(int x, int y, int w, int h, int shadow)
{
    if (w < 16 || h < 16)
        return;
    constexpr SDL_Color white {255, 255, 255, 255};
    constexpr SDL_Color shade {189, 189, 188, 255};
    constexpr SDL_Color edge {42, 154, 240, 255};
    constexpr SDL_Color body {0, 95, 177, 255};
    if (shadow > 0)
        rounded(x + shadow, y + shadow, w, h, 4, BLACK);    //(as panel()'s: solid black)
    rounded(x, y, w, h, 4, BLACK);
    rounded(x + 2, y + 2, w - 4, h - 4, 4, white);
    fill(x + 4, y + h - 4, w - 8, 2, shade);
    rounded(x + 4, y + 4, w - 8, h - 8, 2, BLACK);
    rounded(x + 6, y + 6, w - 12, h - 12, 2, edge);
    fill(x + 8, y + 8, w - 16, h - 16, body);
}

void statusBar(int x, int y, int w, int h)
{
    //(every line 2 pixels, the game's doubled pixels: a 1-pixel line flickers on a TV's interlaced picture)
    rounded(x, y, w, h, 4, BLACK);
    rounded(x + 2, y + 2, w - 4, h - 4, 2, {255, 255, 255, 255});
    fill(x + 4, y + 4, w - 8, h - 8, {0, 95, 177, 255});
    fill(x + 4, y + 4, w - 8, 2, {42, 154, 240, 255});
    fill(x + 4, y + h - 6, w - 8, 2, {0, 48, 104, 255});
}

void strip(int x, int y, int w, int h)
{
    const Scheme& c = scheme();
    if (c.thinRim) {
        framed(x, y, w, h, false);
        return;
    }
    rounded(x, y, w, h, 2, BLACK);
    fill(x + 2, y + 2, w - 4, h - 4, c.rim);
    fill(x + 2, y + 2, w - 4, 2, c.rimLight);
    fill(x + 4, y + 4, w - 8, h - 8, BLACK);
    fill(x + 6, y + 6, w - 12, h - 12, c.body);
}

void inset(int x, int y, int w, int h)
{
    const Scheme& c = scheme();
    fill(x + 2, y, w - 4, h, BLACK);
    fill(x, y + 2, w, h - 4, BLACK);
    fill(x + 2, y + 2, w - 4, h - 4, c.well);
    fill(x + 2, y + h - 4, w - 4, 2, c.stripe);
}

void dialog(int x, int y, int w, int h)
{
    const gfxSprite& sprite = res().spr_dialog;
    if (!sprite) {
        block(x, y, w, h, Tone::Green);
        return;
    }
    //Nine parts of the sprite: the corners, the edges stretched by tiling, the middle
    constexpr int C = 16;
    const int sw = sprite.getWidth();
    const int sh = sprite.getHeight();
    w = std::max(w, 2 * C);
    h = std::max(h, 2 * C);
    sprite.draw(x, y, {0, 0, C, C});
    sprite.draw(x + w - C, y, {sw - C, 0, C, C});
    sprite.draw(x, y + h - C, {0, sh - C, C, C});
    sprite.draw(x + w - C, y + h - C, {sw - C, sh - C, C, C});
    tile(sprite, {C, 0, sw - 2 * C, C}, x + C, y, w - 2 * C, C);
    tile(sprite, {C, sh - C, sw - 2 * C, C}, x + C, y + h - C, w - 2 * C, C);
    tile(sprite, {0, C, C, sh - 2 * C}, x, y + C, C, h - 2 * C);
    tile(sprite, {sw - C, C, C, sh - 2 * C}, x + w - C, y + C, C, h - 2 * C);
    tile(sprite, {C, C, sw - 2 * C, sh - 2 * C}, x + C, y + C, w - 2 * C, h - 2 * C);
}

void pipe(int x, int y, int w, bool green)
{
    const Palette p = palette(green ? Tone::Green : Tone::Gray);
    if (w <= 0)
        return;
    //The body: outlined, a light band, the shade underneath
    fill(x, y, w, 16, BLACK);
    fill(x, y + 2, w, 12, p.mid);
    fill(x, y + 4, w, 2, p.light);
    fill(x, y + 10, w, 2, p.dark);
    fill(x, y + 12, w, 2, p.darker);
}

void coin(int x, int y)
{
    if (res().spr_scorecoins)
        res().spr_scorecoins.draw(x, y, {0, 0, 16, 16});
}

void crown(int x, int y)
{
    if (res().spr_crown)
        res().spr_crown.draw(x, y, {0, 0, 14, 14});
}

void icon(int x, int y, Icon which)
{
    if (res().spr_storedpowerupsmall)
        res().spr_storedpowerupsmall.draw(x, y, {static_cast<int>(which) * 16, 0, 16, 16});
}

void modeIcon(int x, int y, int index)
{
    if (res().menu_mode_small)
        res().menu_mode_small.draw(x, y, {index * 16, 0, 16, 16});
}

void flag(int x, int y, SDL_Color c)
{
    prompts::art(x, y, {
        "##..",
        "#cc#",
        "#cl#",    //(a light spot)
        "#cc#",
        "##..",
        "#...",
        "#...",
    }, {{'#', BLACK}, {'c', c}, {'l', shade(c, 140)}});
}

void clapperboard(int x, int y)
{
    prompts::art(x, y, {
        "...............k",
        "............wwwk",
        ".........kkkwwkk",
        "......wwwkkwwkk.",
        "...kkkwwkkww....",
        "wwwkkwwkk.......",
        "wwkkww..........",
        "wkk.............",
        "kkkwwwkkkwwwkkkw",
        "wkkkwwwkkkwwwkkk",
        "wwkkkwwwkkkwwwkk",
        "################",
        "kkkkkkkkkkkkkkkk",
        "kkllllllllkkkkkk",
        "kkkkkkkkkkkkkkkk",
        "kkkkkkkkkkkkkkkk",
    }, {{'#', BLACK}, {'w', {255, 255, 255, 255}}, {'k', {32, 32, 40, 255}}, {'l', {176, 192, 192, 255}}});
}

void tooltip(int cx, int y, const std::string& text)
{
    const int w = font().getWidth(text) + 14;
    const int h = 20;
    const int x = std::clamp(cx - w / 2, 2, App::screenWidth - w - 2);
    strip(x, y - h - 10, w, h + 4);
    //(a point under it)
    const int px = std::clamp(cx, x + 8, x + w - 8);
    fill(px - 4, y - 8, 8, 2, BLACK);
    fill(px - 2, y - 6, 4, 2, BLACK);
    fill(px - 2, y - 8, 4, 2, scheme().rim);
    font().draw(x + 7, y - h - 6, text);
}

void heading(int x, int y, int w, const std::string& text)
{
    block(x, y, w, 18, Tone::Gray);
    font().draw(x + 8, y + 1, text);
}

void signal(int x, int y, int pingMs)
{
    int lit = 0;
    SDL_Color color {72, 200, 56, 255};
    if (pingMs >= 0) {
        lit = pingMs < 60 ? 4 : pingMs < 120 ? 3 : pingMs < 200 ? 2 : 1;
        if (lit == 2)
            color = {248, 200, 24, 255};
        else if (lit == 1)
            color = {232, 56, 40, 255};
    }
    for (int k = 0; k < 4; k++) {
        const int h = 4 + 4 * k;
        const int bx = x + k * 6;
        const int by = y + 16 - h;
        fill(bx, by, 6, h, BLACK);
        fill(bx + 2, by + 2, 2, h - 2, k < lit ? color : SDL_Color {150, 150, 160, 255});
    }
}

void signalLarge(int x, int y, int pingMs)
{
    int lit = 0;
    SDL_Color color {72, 200, 56, 255};
    if (pingMs >= 0) {
        lit = pingMs < 60 ? 4 : pingMs < 120 ? 3 : pingMs < 200 ? 2 : 1;
        if (lit == 2)
            color = {248, 200, 24, 255};
        else if (lit == 1)
            color = {232, 56, 40, 255};
    }
    for (int k = 0; k < 4; k++) {
        const int h = 6 + 6 * k;
        const int bx = x + k * 8;
        const int by = y + 24 - h;
        fill(bx, by, 8, h, BLACK);
        fill(bx + 2, by + 2, 4, h - 2, k < lit ? color : SDL_Color {150, 150, 160, 255});
    }
}

void connectionBar(int x, int y, int h, int pingMs)
{
    if (pingMs < 0 || h < 12)
        return;
    //(as signal's: four notches lit by the ping, green, yellow when two, red when one)
    const int lit = pingMs < 60 ? 4 : pingMs < 120 ? 3 : pingMs < 200 ? 2 : 1;
    const SDL_Color color = lit == 2 ? SDL_Color {248, 200, 24, 255} : lit == 1 ? SDL_Color {232, 56, 40, 255} : SDL_Color {72, 200, 56, 255};
    //A dark rim, then the four notches from the bottom up, a dark line between them (a short bar:
    //a thinner line; the bar as tall as its whole notches, from y)
    const int gap = h >= 24 ? 2 : 1;
    const int notch = (h - 2 - 3 * gap) / 4;
    h = 4 * notch + 3 * gap + 2;
    fill(x, y, CONNECTION_BAR_W, h, BLACK);
    const int bottom = y + h - 1;
    for (int k = 0; k < 4; k++) {
        const int ny = bottom - (k + 1) * notch - k * gap;
        fill(x + 1, ny, CONNECTION_BAR_W - 2, notch, k < lit ? color : SDL_Color {90, 90, 104, 255});
    }
}

void itemCard(int x, int y, int size)
{
    strip(x, y, size, size);
}

int announce(int cx, int y, const std::string& text, const std::function<void(int x, int y)>& icon)
{
    const int barW = bigFont().getWidth(text) + 40;
    const int w = barW + (icon ? 6 + 44 : 0);
    const int x = cx - w / 2;
    strip(x, y, barW, 44);
    bigFont().drawCentered(x + barW / 2, y + 22 - bigFont().getHeight() / 2, text);
    if (icon) {
        itemCard(x + barW + 6, y, 44);
        icon(x + barW + 6 + 6, y + 6);
    }
    return w;
}

int pmeterWidth(int scale)
{
    //(black strip: 3 at the left, the arrows 6 apart, 2, the P badge 14, 3: in pixels of `scale`)
    return (3 + 6 * 6 + 2 + 14 + 3) * scale;
}

int pmeter(int x, int y, float fraction, int tick, int scale)
{
    const int w = pmeterWidth(scale);
    const int h = 11 * scale;
    const SDL_Color dark {16, 24, 48, 255};
    //The black strip, as the status bar's
    fill(x + scale, y, w - 2 * scale, h, BLACK);
    fill(x, y + scale, w, h - 2 * scale, BLACK);

    //Six arrows, lit as far as the fraction goes (a part-lit one: lit when half way to it)
    const float f = std::clamp(fraction, 0.0f, 1.0f);
    const int lit = static_cast<int>(f * 6.0f + 0.5f);
    const bool full = f >= 1.0f;
    for (int k = 0; k < 6; k++) {
        const bool on = k < lit;
        const SDL_Color body = on ? SDL_Color {248, 248, 248, 255} : SDL_Color {72, 80, 104, 255};
        const SDL_Color top = on ? SDL_Color {255, 255, 255, 255} : SDL_Color {96, 104, 128, 255};
        prompts::art(x + (3 + k * 6) * scale, y + 2 * scale, {
            "dd    ",
            "dtd   ",
            "dbbd  ",
            "dbbbd ",
            "dbbd  ",
            "dbd   ",
            "dd    ",
        }, {{'d', dark}, {'b', body}, {'t', top}}, scale);
    }
    //The P: red, flashing white and red when the meter is full; dark until then
    const bool flashOn = full && (tick / 8) % 2 == 0;
    const SDL_Color badge = full ? (flashOn ? SDL_Color {248, 248, 248, 255} : SDL_Color {232, 40, 24, 255}) : SDL_Color {72, 80, 104, 255};
    const SDL_Color letter = full ? (flashOn ? SDL_Color {232, 40, 24, 255} : SDL_Color {248, 248, 248, 255}) : SDL_Color {128, 136, 160, 255};
    prompts::art(x + (3 + 36 + 2) * scale, y + 2 * scale, {
        " dddddddddddd ",
        "dbbbbPPPbbbbbd",
        "dbbbbPbbPbbbbd",
        "dbbbbPPPbbbbbd",
        "dbbbbPbbbbbbbd",
        "dbbbbPbbbbbbbd",
        " dddddddddddd ",
    }, {{'d', dark}, {'b', badge}, {'P', letter}}, scale);
    return w;
}

void endBanner(int cx, int y, const std::string& headline, const std::string& result, const std::function<void(int x, int y)>& icon)
{
    const int textW = std::max(bigFont().getWidth(headline), bigFont().getWidth(result));
    const int panelW = textW + 56;
    const int panelH = 84;
    const int cardW = icon ? 52 : 0;
    const int w = panelW + (icon ? 8 + cardW : 0);
    const int x = cx - w / 2;
    statusFrame(x, y, panelW, panelH, 6);
    //(the headline in gold over the result: two lines of the large font, inside the frame's rim)
    bigFont().drawCentered(x + panelW / 2, y + 16, headline);
    fill(x + 24, y + 42, panelW - 48, 2, {42, 154, 240, 255});
    bigFont().drawCentered(x + panelW / 2, y + 50, result);
    if (icon) {
        const int cardX = x + panelW + 8;
        const int cardY = y + (panelH - cardW) / 2;
        statusFrame(cardX, cardY, cardW, cardW, 6);
        icon(cardX + (cardW - 4) / 2 - 8, cardY + (cardW - 4) / 2 - 8);
    }
}

void progressLine(int x, int y, int w, float fraction)
{
    const Scheme& c = scheme();
    if (w < 8)
        return;
    //A rounded bar: black around, a sunk track, the played part white (lit at the top)
    const int ly = y + 4;
    fill(x + 2, ly, w - 4, 8, BLACK);
    fill(x, ly + 2, w, 4, BLACK);
    fill(x + 2, ly + 2, w - 4, 4, c.well);
    fill(x + 2, ly + 2, w - 4, 1, shade(c.edge.a ? c.edge : c.rim, 60));
    const int done = static_cast<int>(static_cast<float>(w - 4) * std::clamp(fraction, 0.0f, 1.0f));
    if (done > 0) {
        fill(x + 2, ly + 2, done, 4, {200, 208, 224, 255});
        fill(x + 2, ly + 2, done, 2, {255, 255, 255, 255});
    }
}

int timerWidth(const std::string& time)
{
    return 18 + font().getWidth(time);
}

int timer(int x, int y, const std::string& time)
{
    icon(x, y, Icon::Clock);
    font().draw(x + 18, y, time);
    return timerWidth(time);
}

void spinningCoin(int x, int y, int tick, int color)
{
    const gfxSprite& coins = res().spr_coin;
    if (!coins)
        return;
    static const int frames[] = {0, 1, 2, 3, 2, 1};    //(face, turning, edge, back: and the way back)
    const int frame = frames[(tick / 6) % 6];
    coins.draw(x, y, {frame * 32, std::clamp(color, 0, 3) * 32, 32, 32});
}

void statusIcon(int x, int y, Status status)
{
    //The game's power-ups (powerups/small.png), else drawn
    if (res().spr_storedpowerupsmall) {
        const int icon = status == Status::Good ? 1 : status == Status::Warn ? 8 : status == Status::Error ? 0 : 27;
        res().spr_storedpowerupsmall.draw(x, y, {icon * 16, 0, 16, 16});
        return;
    }
    SDL_Color c {40, 112, 232, 255};
    std::vector<const char*> sign = {"........", "...ww...", "........", "...ww...", "...ww...", "...ww...", "...ww...", "........"};
    if (status == Status::Good) {
        c = {56, 168, 48, 255};
        sign = {"........", "......w.", ".....ww.", "w...ww..", "ww.ww...", ".www....", "..w.....", "........"};
    } else if (status == Status::Warn) {
        c = {232, 168, 0, 255};
        sign = {"........", "...ww...", "...ww...", "...ww...", "...ww...", "........", "...ww...", "........"};
    } else if (status == Status::Error) {
        c = {216, 40, 32, 255};
        sign = {"........", ".w....w.", "..w..w..", "...ww...", "...ww...", "..w..w..", ".w....w.", "........"};
    }
    prompts::art(x, y, {"..####..", ".#cccc#.", "#cccccc#", "#cccccc#", "#cccccc#", "#cccccc#", ".#cccc#.", "..####.."},
        {{'#', BLACK}, {'c', c}});
    prompts::art(x, y, sign, {{'w', {255, 255, 255, 255}}});
}

void spinner(int cx, int cy, int tick)
{
    static const int dots[8][2] = {{0, -14}, {10, -10}, {14, 0}, {10, 10}, {0, 14}, {-10, 10}, {-14, 0}, {-10, -10}};
    const int lead = (tick / 5) % 8;
    for (int k = 0; k < 8; k++) {
        const int age = (lead - k + 8) % 8;
        const SDL_Color c = age == 0 ? SDL_Color {248, 200, 40, 255} : age < 3 ? SDL_Color {200, 140, 40, 255} : SDL_Color {150, 120, 90, 255};
        fill(cx + dots[k][0] - 3, cy + dots[k][1] - 3, 6, 6, BLACK);
        fill(cx + dots[k][0] - 2, cy + dots[k][1] - 2, 4, 4, c);
    }
}

} // namespace theme
