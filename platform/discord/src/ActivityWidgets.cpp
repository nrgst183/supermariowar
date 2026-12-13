// The Discord Activity's match settings widgets (see ActivityWidgets.h)
#include "ActivityWidgets.h"

#include "GameMode.h"
#include "ResourceManager.h"
#include "gfx.h"
#include "input.h"
#include "ui/MI_Button.h"
#include "ui/MI_ImageSelectField.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {
// What each mode is (under the mode grid)
const char* const g_modeHelp[GAMEMODE_LAST] {
    "Stomp the others to take their lives. The last one with lives left wins.",
    "A point for every player you stomp. First to the goal wins.",
    "A point for every player you stomp. The most when time runs out wins.",
    "Stomped players go to jail, slowed. Touch a jailed teammate to free them.",
    "Grab the coins as they appear. First to the goal wins.",
    "Stomp the goombas, koopas and cheeps that appear. The most stomps wins.",
    "Carry each egg to the Yoshi of the same color.",
    "Grab the other teams' flags and bring them back to your base.",
    "Points while you're the chicken. Stomp the chicken to become it.",
    "Whoever is It loses life over time. Stomp someone to make them It.",
    "Hot potato: pass the star on. Holding it when the time's up costs a point.",
    "Touch the bases to claim them. Points for every base you hold.",
    "Stand in the zone to score. Keep the others out of it.",
    "Touch the checkpoints in order. First to finish the laps wins.",
    "Stomp players to own them: points for each one you own.",
    "A point for every stomp, while powerup cards keep appearing.",
    "Classic, but dodge the thwomps and fireballs falling from the sky.",
    "Stomp the others to knock their coins out. The most coins wins.",
    "Every hit costs health, and a life when it's gone. The last one wins.",
    "Collect cards: points for each, more for three of a kind.",
    "Hold the key for points while the Phantos chase you.",
    "Stomped players turn into Shy Guys and hunt the rest, who score.",
    "Build the map while you play it.",
};

// The modes as a grid of their icons, under the mode's name: a click picks one, as does the wheel
// over it; on the keys and a controller, A, then the arrows go through them (each one picked at once),
// A again when done. The mode field (hidden) keeps the value, as before.
class MI_ModeGrid : public UI_Control {
public:
    static constexpr short COLS = 6;
    static constexpr short CELL = 36;
    static constexpr short INFO_H = 100;    // the name and description below the icons

    MI_ModeGrid(short x, short y, MI_ImageSelectField* field)
        : UI_Control(x, y)
        , m_field(field)
    {}

    Box FocusBox() const override
    {
        return {m_pos.x, m_pos.y, static_cast<short>(COLS * CELL), static_cast<short>(rows() * CELL)};
    }
    bool CanNudge() const override { return !locked(); }
    MenuCodeEnum Nudge(int dir) override { return pick(step(dir)); }
    bool PointerPress(short x, short y, MenuCodeEnum& code) override
    {
        code = locked() ? MENU_CODE_NONE : pickAt(x, y);
        return true;
    }
    bool PointerHoverInside(short, short) override { return true; }
    void PointerOver(short x, short y) override { m_hover = indexAt(x, y); }
    bool PointerClickInside(short x, short y, MenuCodeEnum& code) override
    {
        code = locked() ? MENU_CODE_NONE : pickAt(x, y);
        return true;
    }
    MenuCodeEnum SendInput(CPlayerInput* input) override
    {
        if (locked()) {
            fModifying = false;
            return MENU_CODE_UNSELECT_ITEM;
        }
        for (int p = 0; p < 4; p++) {
            const COutputControl& keys = input->outputControls[p];
            const int dir = keys.menu_right.fPressed ? 1 : keys.menu_left.fPressed ? -1 : keys.menu_down.fPressed ? COLS : keys.menu_up.fPressed ? -COLS : 0;
            if (dir != 0)
                return pick(step(dir));
            if (keys.menu_select.fPressed || keys.menu_cancel.fPressed) {
                fModifying = false;
                return MENU_CODE_UNSELECT_ITEM;
            }
        }
        return MENU_CODE_NONE;
    }

    void Draw() override
    {
        if (!m_visible)
            return;
        const std::vector<short> list = modes();
        const short current = m_field->currentValue();
        //(a panel: the icons, and below them the mode pointed at (else the mode chosen), its name and what
        //it is)
        const short gridH = static_cast<short>(rows() * CELL);
        fill(m_pos.x - 4, m_pos.y - 4, COLS * CELL + 8, gridH + INFO_H + 8, {16, 24, 64});
        for (size_t i = 0; i < list.size(); i++) {
            const short cx = static_cast<short>(m_pos.x + (i % COLS) * CELL);
            const short cy = static_cast<short>(m_pos.y + (i / COLS) * CELL);
            if (list[i] == current) {
                const SDL_Color mark = locked() ? SDL_Color {140, 140, 140, 255} : fModifying ? SDL_Color {255, 255, 255, 255} : SDL_Color {248, 200, 48, 255};
                fill(cx, cy, CELL, CELL, mark);
            } else if (static_cast<int>(i) == m_hover) {
                fill(cx, cy, CELL, CELL, {72, 88, 160});
            }
            const short icon = list[i] == game_mode_mapmaker ? 23 : list[i];
            rm->menu_mode_large.draw(cx + 2, cy + 2, {icon << 5, 0, 32, 32});
        }
        const short shown = m_hover >= 0 && m_hover < static_cast<int>(list.size()) ? list[m_hover] : current;
        if (shown < 0 || shown >= GAMEMODE_LAST)
            return;
        fill(m_pos.x, m_pos.y + gridH + 2, COLS * CELL, 2, {72, 88, 160});
        const int mid = m_pos.x + COLS * CELL / 2;
        rm->menu_font_large.drawCentered(mid, m_pos.y + gridH + 8, gamemodes[shown]->GetModeName().c_str());
        //(the description, its words wrapped to the panel)
        const std::string text = g_modeHelp[shown];
        std::string line;
        int y = m_pos.y + gridH + 34;
        size_t at = 0;
        while (at < text.size() && y < m_pos.y + gridH + INFO_H - 10) {
            const size_t space = text.find(' ', at);
            const std::string word = text.substr(at, space == std::string::npos ? std::string::npos : space - at);
            const std::string tried = line.empty() ? word : line + " " + word;
            if (!line.empty() && rm->menu_font_small.getWidth(tried) > COLS * CELL - 12) {
                rm->menu_font_small.drawCentered(mid, y, line.c_str());
                y += 18;
                line = word;
            } else {
                line = tried;
            }
            at = space == std::string::npos ? text.size() : space + 1;
        }
        if (!line.empty() && y < m_pos.y + gridH + INFO_H - 10)
            rm->menu_font_small.drawCentered(mid, y, line.c_str());
    }

private:
    static void fill(int x, int y, int w, int h, SDL_Color c)
    {
        if (!blitdest)
            return;
        const SDL_Rect rect {x, y, w, h};
        SDL_FillSurfaceRect(blitdest, &rect, SDL_MapSurfaceRGB(blitdest, c.r, c.g, c.b));
    }
    bool locked() const { return fDisable || m_field->IsDisabled(); }
    // The modes shown: all but the Map Maker, unless it's the mode (its session)
    std::vector<short> modes() const
    {
        std::vector<short> list;
        for (short m = 0; m < GAMEMODE_LAST; m++) {
            if (m != game_mode_mapmaker || m_field->currentValue() == game_mode_mapmaker)
                list.push_back(m);
        }
        return list;
    }
    short rows() const
    {
        const short n = static_cast<short>(modes().size());
        return static_cast<short>((n + COLS - 1) / COLS);
    }
    // The mode `dir` along (1, -1: the next, the one before, round the ends; COLS: the row below...)
    short step(int dir) const
    {
        const std::vector<short> list = modes();
        const int n = static_cast<int>(list.size());
        int at = 0;
        for (int i = 0; i < n; i++)
            at = list[i] == m_field->currentValue() ? i : at;
        if (dir == 1 || dir == -1)
            at = (at + dir + n) % n;
        else if (at + dir >= 0 && at + dir < n)
            at += dir;
        return list[at];
    }
    // The icon at x, y (its place in modes()), -1: none
    int indexAt(short x, short y) const
    {
        if (x < m_pos.x || y < m_pos.y || (x - m_pos.x) / CELL >= COLS)
            return -1;
        const int i = (y - m_pos.y) / CELL * COLS + (x - m_pos.x) / CELL;
        return i < static_cast<int>(modes().size()) ? i : -1;
    }
    MenuCodeEnum pickAt(short x, short y)
    {
        const int i = indexAt(x, y);
        return i < 0 ? MENU_CODE_NONE : pick(modes()[static_cast<size_t>(i)]);
    }
    MenuCodeEnum pick(short mode)
    {
        if (mode == m_field->currentValue())
            return MENU_CODE_NONE;
        m_field->setCurrentValue(mode);
        return MENU_CODE_MODE_CHANGED;
    }

    MI_ImageSelectField* m_field;
    int m_hover = -1;    // the icon pointed at (PointerOver), -1: none
};

// Start: a tall button, the screen's widest
class MI_BigButton : public MI_Button {
public:
    MI_BigButton(short x, short y, std::string name, short width, short height)
        : MI_Button(&rm->spr_selectfield, x, y, std::move(name), width, TextAlign::CENTER)
        , m_height(height)
    {}
    Box FocusBox() const override
    {
        return {static_cast<short>(m_pos.x + 8), m_pos.y, static_cast<short>(iWidth - 16), m_height};
    }
    void Draw() override
    {
        if (!m_visible)
            return;
        gfxSprite* body = fLocked ? &rm->spr_selectfielddisabled : spr;
        const short row = fSelected ? (fLocked ? iAdjustmentY + 32 : 32) : iAdjustmentY;
        //(the pipe's top half, its middle row stretched, its bottom half)
        auto slice = [&](short dy, short sy, short h) {
            body->draw(m_pos.x, m_pos.y + dy, {0, row + sy, iHalfWidth, h});
            body->draw(m_pos.x + iHalfWidth, m_pos.y + dy, {512 - iWidth + iHalfWidth, row + sy, iWidth - iHalfWidth, h});
        };
        slice(0, 0, 16);
        for (short dy = 16; dy < m_height - 16; dy++)
            slice(dy, 15, 1);
        slice(m_height - 16, 16, 16);
        rm->menu_font_large.drawCentered(m_pos.x + iWidth / 2, m_pos.y + m_height / 2 - 11, szName.c_str());
    }

private:
    short m_height;
};
} // namespace

namespace discord {

UI_Control* newModeGrid(short x, short y, MI_ImageSelectField* field)
{
    return new MI_ModeGrid(x, y, field);
}

MI_Button* newBigButton(short x, short y, std::string name, short width, short height)
{
    return new MI_BigButton(x, y, std::move(name), width, height);
}

} // namespace discord
