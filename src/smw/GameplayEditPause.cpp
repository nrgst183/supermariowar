// The Map Maker (GameplayEdit.cpp): the pause menu, the controls sheet, the rights row, the
// scoreboard's builder portraits

#include "GSGameplay.h"

#include "ResourceManager.h"
#include "MapList.h"
#include "player.h"
#include "ui/MI_MenuPanel.h"
#include "ui/SmwTheme.h"

#include "GSGameplayInternal.h"
#include "GameplayEditInternal.h"

#include <string>
#include <vector>

using namespace mapmaker;

namespace matchedit {

namespace {

// A row the local player can use: the rights, Save and Clear are the host's
bool pauseRowUsable(int row)
{
    return (row != RowRights && row != RowSave && row != RowClear) || isHostHere();
}

void pauseMenuDo(int row, bool left, bool right, bool select)
{
    CGM_MapMaker* m = mode();
    if (!m)
        return;
    if (row == RowRights && isHostHere()) {
        s_pauseRow = 0;
        hostPanelInput(left, right, false, select);
    } else if (row == RowSave && select && isHostHere()) {
        s_pauseRow = 1;
        hostPanelInput(false, false, false, true);
    } else if (row == RowClear && select && isHostHere()) {
        //(twice: the first asks; the second clears it, as the host's next tick: one undo brings it back)
        if (!s_clearArmed) {
            s_clearArmed = true;
            ifSoundOnPlay(rm->sfx_pause);
        } else {
            s_clearArmed = false;
            s_clearPending = true;
            game_values.flags.pausegame = false;
        }
    } else if (row == RowControls && select) {
        s_helpOpen = true;
    } else if (row == RowResume && select) {
        game_values.flags.pausegame = false;
    } else if (row == RowQuit && select) {
        game_values.flags.pausegame = false;
        game_values.flags.exitinggame = true;
        game_values.flags.exityes = false;
        game_values.playerInput.ResetKeys();
    }
}
} // namespace

// A builder's scoreboard portrait: its cursor's glove (the same one, its cuff in the player's color), in
// the 32 by 32 the character would have, in place of it
bool drawBuilderPortrait(int slot, int x, int y)
{
    //(a shadow under it, as the characters' sprites stand out from the map: the glove's shape, black, 2 down)
    const std::vector<prompts::Ink> shadow = {{'#', {0, 0, 0, 255}}, {'w', {0, 0, 0, 255}}, {'g', {0, 0, 0, 255}}, {'c', {0, 0, 0, 255}},
        {'C', {0, 0, 0, 255}}};
    prompts::art(x + 5, y + 3, prompts::gloveArt(), shadow, 2);
    prompts::art(x + 3, y + 1, prompts::gloveArt(), prompts::gloveInks(slotColor(slot)), 2);
    return true;
}

bool sheetCoversScreen()
{
    static bool wasOpen = false;
    const bool covers = s_helpOpen || wasOpen;
    wasOpen = s_helpOpen;
    return covers;
}

// The controls sheet's keys (true: it has them this frame)
bool helpInput()
{
    COutputControl* game = game_values.playerInput.outputControls;
    bool close = s_helpToggle && s_helpOpen;
    if (s_helpToggle && !s_helpOpen) {
        s_helpToggle = false;
        s_helpOpen = true;
        return true;
    }
    s_helpToggle = false;
    if (!s_helpOpen)
        return false;
    for (int d = 0; d < SLOTS; d++) {
        const COutputControl& keys = s_menuKeys.outputControls[d];
        close = close || keys.menu_cancel.fPressed || keys.menu_select.fPressed || s_escPressed[d] || s_pausePressed[d];
        s_escPressed[d] = s_pausePressed[d] = false;
        game[d].game_cancel.fPressed = false;
        game[d].game_start.fPressed = false;
    }
    close = close || s_pauseClick || s_pauseRightClick;
    s_pauseClick = s_pauseRightClick = s_pauseMoved = false;
    if (close)
        s_helpOpen = false;
    return true;
}

void pauseMenuInput()
{
    if (!s_menuWasOpen) {
        s_menuWasOpen = true;
        s_menuRow = RowResume;
        s_savedThisPause = false;
        s_clearArmed = false;
    }
    //(any local player's buttons, read as the menus')
    bool up = false, down = false, left = false, right = false, select = false, cancel = false;
    for (int d = 0; d < SLOTS; d++) {
        const COutputControl& keys = s_menuKeys.outputControls[d];
        up = up || keys.menu_up.fPressed;
        down = down || keys.menu_down.fPressed;
        left = left || keys.menu_left.fPressed;
        right = right || keys.menu_right.fPressed;
        select = select || keys.menu_select.fPressed;
        cancel = cancel || keys.menu_cancel.fPressed;
    }
    const int rowBefore = s_menuRow;
    for (int step = 0; step < PAUSE_ROWS && (up || down); step++) {
        s_menuRow = (s_menuRow + (down ? 1 : PAUSE_ROWS - 1)) % PAUSE_ROWS;
        if (pauseRowUsable(s_menuRow))
            break;
    }
    //The mouse: the row under it chosen (a player's square on the rights: that player); clicked, as A;
    //the right button, back to the match
    if (s_pauseMoved || s_pauseClick) {
        const SDL_Point at = s_pauseClick ? SDL_Point {s_pauseClickX, s_pauseClickY} : SDL_Point {s_mouse.x, s_mouse.y};
        for (int row = 0; row < PAUSE_ROWS; row++) {
            if (!inRect(at, s_pauseRowRect[row]) || !pauseRowUsable(row))
                continue;
            s_menuRow = row;
            bool onPlayer = row != RowRights;
            const CGM_MapMaker* m = mode();
            for (int slot = 0; slot < SLOTS && row == RowRights; slot++) {
                if (inRect(at, s_pauseChipRect[slot]) && m && slot != m->hostSlot) {
                    s_rightsSlot = slot;
                    onPlayer = true;
                }
            }
            select = select || (s_pauseClick && onPlayer);
        }
    }
    cancel = cancel || s_pauseRightClick;
    s_pauseMoved = s_pauseClick = s_pauseRightClick = false;
    //(Clear map's "press again": gone once another row's chosen)
    if (s_menuRow != rowBefore || s_menuRow != RowClear)
        s_clearArmed = false;
    if (cancel) {
        game_values.flags.pausegame = false;    //(B: back to the match)
        return;
    }
    pauseMenuDo(s_menuRow, left, right, select);
}

void pauseMenuPress(int row)
{
    s_menuWasOpen = true;
    s_menuRow = row;
    pauseMenuDo(row, false, false, true);
}

// The controls sheet (F1; the pause menu's Controls): every control of building, by what it's for, the
// controller's, the keyboard's and the mouse's side by side
void drawControlsSheet()
{
    using prompts::Pad;
    struct Row {
        const char* what;
        std::vector<Pad> pads;    // one after another with a "+" (from `orFrom` on: a "/"); none: "-"
        const char* keys;         // key caps, ", " between
        const char* mouse;
        int orFrom = 99;
    };
    struct Section {
        const char* title;
        std::vector<Row> rows;
    };
    static const std::vector<Section> SECTIONS = {
        {"Moving and playing",
            {{"Move the cursor", {Pad::DPad}, "Arrows", "move it"}, {"Build / play here", {Pad::LB, Pad::Up}, "Tab", "-"},
                {"Pause, save, clear", {Pad::Start}, "Esc", "-"}}},
        {"Painting",
            {{"Paint", {Pad::A}, "Enter", "left button"}, {"Erase", {Pad::B}, "Delete", "right button"},
                {"Straight line", {}, "-", "Shift + drag"}, {"Next tool", {Pad::LB, Pad::Y}, "T", "click a tool"},
                {"Next layer (round)", {Pad::Y}, "Shift", "click Layer"},
                {"Layer up / down", {Pad::Y, Pad::Up, Pad::Down}, "Shift+Up/Dn", "Ctrl+wheel", 2}}},
        {"Parts",
            {{"Parts palette", {Pad::X}, "Space", "middle button"}, {"Palette tab", {Pad::LT, Pad::RT}, "PgUp, PgDn", "click a tab", 1},
                {"Recent part", {Pad::LB, Pad::Left, Pad::Right}, "Q, E, 2-8", "wheel, click", 2},
                {"Copy what's here", {Pad::LB, Pad::Down}, "R", "Ctrl + left"}, {"Pick up to move", {Pad::LB, Pad::B}, "G", "Ctrl + right"}}},
        {"Undo and more",
            {{"Undo (hold: more)", {Pad::RB}, "Bksp, Ctrl+Z", "back button"}, {"Redo (hold: more)", {Pad::LB, Pad::RB}, "Ctrl+Y", "fwd button"},
                {"Screenshot", {}, "F12", "-"}}},
    };
    const SDL_Color head {0, 40, 104, 255}, dark {8, 16, 48, 255};
    const int x = 20, y = 12, w = 600, h = 456;
    menupanel::box(x, y, w, h);
    rm->menu_font_large.drawCentered(App::screenWidth / 2, y + 10, "Map Maker controls");
    const int colWhat = x + 18, colPad = x + 206, colKeys = x + 330, colMouse = x + 460;
    int ry = y + 40;
    prompts::fill(x + 14, ry, w - 28, 16, dark);
    rm->menu_font_small.draw(colPad, ry + 1, "Controller");
    rm->menu_font_small.draw(colKeys, ry + 1, "Keyboard");
    rm->menu_font_small.draw(colMouse, ry + 1, "Mouse");
    ry += 20;
    for (const Section& section : SECTIONS) {
        prompts::fill(x + 14, ry, w - 28, 16, head);
        rm->menu_font_small.draw(colWhat, ry + 1, section.title);
        ry += 18;
        for (const Row& row : section.rows) {
            rm->menu_font_small.draw(colWhat + 6, ry + 1, row.what);
            int px = colPad;
            if (row.pads.empty())
                rm->menu_font_small.draw(px, ry + 1, "-");
            for (size_t k = 0; k < row.pads.size(); k++) {
                if (k > 0) {
                    const char* join = static_cast<int>(k) >= row.orFrom ? "/" : "+";
                    rm->menu_font_small.draw(px + 1, ry + 1, join);
                    px += rm->menu_font_small.getWidth(join) + 4;
                }
                px += prompts::drawPad(px, ry, row.pads[k]) + 1;
            }
            int kx = colKeys;
            std::string keys = row.keys;
            if (keys == "-") {
                rm->menu_font_small.draw(kx, ry + 1, "-");
            } else {
                for (size_t from = 0; from <= keys.size();) {
                    size_t to = keys.find(", ", from);
                    if (to == std::string::npos)
                        to = keys.size();
                    kx += prompts::drawKey(kx, ry, keys.substr(from, to - from)) + 4;
                    from = to + 2;
                }
            }
            rm->menu_font_small.draw(colMouse, ry + 1, row.mouse);
            ry += 17;    //(17: room for every row over the close prompt)
        }
        ry += 2;
    }
    prompts::drawPrompts(App::screenWidth / 2, y + h - 26, {{{prompts::Pad::B}, {"F1"}, "close"}}, 14);
}

void drawPauseMenu()
{
    syncWantedRights();
    const CGM_MapMaker* m = mode();
    const bool host = isHostHere();
    const int x = 90, y = 40, w = 460, h = 400;
    menupanel::box(x, y, w, h);
    const SDL_Color dark {8, 16, 48, 255};
    const SDL_Color light {248, 248, 248, 255};

    //The title: the mode's hammer, its name, the map's; paused
    std::string mapName = game_values.mapmaker.blank ? std::string("A new map") : maplist ? maplist->currentShortmapname() : std::string();
    rm->menu_mode_small.draw(x + 22, y + 15, {23 * 16, 0, 16, 16});
    rm->menu_font_large.draw(x + 46, y + 12, "Map Maker");
    rm->menu_font_large.drawRightJustified(x + w - 22, y + 12, "Paused");
    rm->menu_font_small.draw(x + 46 + rm->menu_font_large.getWidth("Map Maker") + 12, y + 16, mapName.c_str());
    prompts::fill(x + 18, y + 40, w - 36, 2, light);
    prompts::fill(x + 18, y + 42, w - 36, 1, {0, 40, 104, 255});

    //The rows
    const int rx = x + 20, rw = w - 40, rh = 34;
    auto rowY = [&](int row) { return y + 54 + row * (rh + 6); };
    std::string saveName = game_values.mapmaker.blank ? std::string("new map") : maplist ? maplist->currentShortmapname() : std::string("map");
    if (saveName.size() < 5 || saveName.compare(saveName.size() - 5, 5, " made") != 0)
        saveName += " made";
    const bool justSaved = !s_savedNote.empty() && SDL_GetTicks() - s_savedAt < 4000;
    for (int row = 0; row < PAUSE_ROWS; row++) {
        const int ry = rowY(row);
        const bool usable = pauseRowUsable(row);
        menupanel::row(rx, ry, rw, rh, row == s_menuRow, !usable);
        s_pauseRowRect[row] = {rx, ry, rw, rh};
        const char* names[PAUSE_ROWS] = {"Resume", "Who builds", "Save map", "Clear map", "Controls", "Quit"};
        rm->menu_font_large.draw(rx + 14, ry + 7, names[row]);
        if (row == RowRights) {
            //Each player: its color, a hammer if it may build; faded if it may not; a CPU's gray "CPU"
            //(CPUs don't build); the one the host is on framed
            const int cell = 54;
            const int cx0 = rx + rw - 10 - cell * SLOTS;
            for (int slot = 0; slot < SLOTS; slot++) {
                const int cx = cx0 + slot * cell;
                s_pauseChipRect[slot] = {cx + 3, ry + 4, cell - 6, rh - 8};
                const bool person = game_values.playercontrol[slot] == ControlHuman && GetPlayerFromGlobalID(slot);
                const bool cpu = game_values.playercontrol[slot] == ControlCpu;
                const bool may = person && m && (host ? shownRight(*m, slot) : m->rights[slot]);
                SDL_Color ink = person ? slotColor(slot) : SDL_Color {70, 76, 92, 255};
                if (person && !may)
                    ink = theme::shade(ink, 45);
                prompts::fill(cx + 3, ry + 4, cell - 6, rh - 8, ink);
                const std::string label = person ? "P" + std::to_string(slot + 1) : cpu ? "CPU" : "-";
                rm->menu_font_small.draw(cx + 7, ry + 10, label.c_str());
                if (may)
                    rm->menu_mode_small.draw(cx + cell - 23, ry + 9, {23 * 16, 0, 16, 16});
                if (host && s_menuRow == RowRights && slot == s_rightsSlot)
                    cellFrame(cx + 1, ry + 2, cell - 2, rh - 4, light);
            }
        } else if (row == RowClear && s_clearArmed) {
            const int sw = rm->menu_font_small.getWidth("Press again") + 16;
            prompts::fill(rx + rw - 12 - sw, ry + 8, sw, 18, {184, 48, 40, 255});
            rm->menu_font_small.drawRightJustified(rx + rw - 20, ry + 10, "Press again");
        } else if (row == RowSave) {
            //(saved a moment ago: a green "Saved"; else the file's name)
            if (justSaved) {
                const int sw = rm->menu_font_small.getWidth("Saved!") + 16;
                prompts::fill(rx + rw - 12 - sw, ry + 8, sw, 18, {48, 152, 64, 255});
                rm->menu_font_small.drawRightJustified(rx + rw - 20, ry + 10, "Saved!");
            } else {
                rm->menu_font_small.drawRightJustified(rx + rw - 14, ry + 11, (saveName + ".map").c_str());
            }
        }
    }

    //What the chosen row does, in a box under them
    std::string line1, line2;
    switch (s_menuRow) {
    case RowResume:
        line1 = "Back to the match.";
        line2 = prompts::lastDevice() == prompts::Device::Keyboard ? "(Esc or a right click does too, from any row.)" : "(B or Start does too, from any row.)";
        break;
    case RowRights:
        line1 = host ? "Pick a player to let them build, or stop them." : "Who may build. The host chooses.";
        line2 = "Hammer = may build. The host always may.";
        break;
    case RowSave:
        line1 = justSaved ? "Saved as \"" + saveName + "\"." : "Saves the map as it is now, as \"" + saveName + "\".";
        line2 = "It's in the map list from then on.";
        break;
    case RowClear:
        line1 = !host ? "Empties the whole map. The host chooses." : s_clearArmed ? "Sure? Press again to empty the whole map."
                                                                             : "Empties the whole map, to start over.";
        line2 = "Changed your mind? Undo brings it all back.";
        break;
    case RowControls:
        line1 = "Every button, key and mouse control, on one page.";
        line2 = "While building, F1 opens it too.";
        break;
    default:
        line1 = "Ends the match: back to the map and the rules.";
        line2 = s_savedThisPause ? "Your map is saved." : m && m->edited ? "Save first to keep what you built." : "Nothing's been built yet.";
        break;
    }
    const int boxY = rowY(PAUSE_ROWS) + 2;
    prompts::fill(rx, boxY, rw, 46, dark);
    rm->menu_font_small.drawCentered(App::screenWidth / 2, boxY + 7, line1.c_str());
    rm->menu_font_small.drawCentered(App::screenWidth / 2, boxY + 25, line2.c_str());

    using prompts::Pad;
    using prompts::menuKey;

    //What the buttons do here
    prompts::fill(x + 18, y + h - 44, w - 36, 1, {0, 40, 104, 255});
    const bool rights = s_menuRow == RowRights && host;
    std::vector<prompts::Prompt> row {{{Pad::Up, Pad::Down}, {menuKey(prompts::MENU_UP), menuKey(prompts::MENU_DOWN)}, "choose"}};
    if (rights)
        row.push_back({{Pad::Left, Pad::Right}, {menuKey(prompts::MENU_LEFT), menuKey(prompts::MENU_RIGHT)}, "player"});
    row.push_back({{Pad::A}, {menuKey(prompts::MENU_SELECT)}, rights ? "allow / stop" : s_menuRow == RowSave ? "save" : s_menuRow == RowClear ? (s_clearArmed ? "clear it" : "clear") : s_menuRow == RowControls ? "open" : s_menuRow == RowQuit ? "quit" : "resume"});
    if (s_menuRow != RowResume && !rights)
        row.push_back({{Pad::B}, {menuKey(prompts::MENU_CANCEL)}, "resume"});
    //(too wide (the keys' names): "choose" left out)
    prompts::setLargeLabels(false);
    if (prompts::promptsWidth(row, 14) > w - 24)
        row.erase(row.begin());
    prompts::drawPromptsLarge(App::screenWidth / 2, y + h - 34, row, 14, w - 24);
    if (s_helpOpen)
        drawControlsSheet();
}

void drawPauseRights(int y, bool withSave)
{
    syncWantedRights();
    const CGM_MapMaker* m = mode();
    const bool host = isHostHere();
    //The players' right to build: theirs marked +, the one the host is on framed
    const int cell = 56;
    const int x0 = App::screenWidth / 2 - cell * 2;
    for (int slot = 0; slot < SLOTS; slot++) {
        const int x = x0 + slot * cell;
        const bool present = game_values.playercontrol[slot] == ControlHuman && GetPlayerFromGlobalID(slot);
        const SDL_Color ink = present ? slotColor(slot) : SDL_Color {90, 96, 110, 255};
        prompts::fill(x + 6, y, cell - 12, 24, ink);
        const bool may = m && (host ? shownRight(*m, slot) : m->rights[slot]);
        const std::string label = "P" + std::to_string(slot + 1) + (may && present ? "+" : "");
        rm->menu_font_small.drawCentered(x + cell / 2, y + 6, label.c_str());
        if (host && s_pauseRow == 0 && slot == s_rightsSlot)
            cellFrame(x + 4, y - 2, cell - 8, 28, SDL_Color {255, 255, 255, 255});
    }
    if (withSave && host) {
        //The Save and Clear map buttons under them (or what the last one did)
        const int by = y + 30, bw = 130;
        for (int k = 0; k < 2; k++) {
            const int bx = App::screenWidth / 2 + (k == 0 ? -bw - 6 : 6);
            prompts::fill(bx, by, bw, 22, k == 0 ? SDL_Color {40, 120, 40, 255} : SDL_Color {160, 48, 40, 255});
            const char* label = k == 0 ? "Save map" : s_clearArmed ? "Press again" : "Clear map";
            rm->menu_font_small.drawCentered(bx + bw / 2, by + 5, label);
            if (s_pauseRow == 1 + k)
                cellFrame(bx - 2, by - 2, bw + 4, 26, SDL_Color {255, 255, 255, 255});
        }
    }
    const bool note = !s_savedNote.empty() && SDL_GetTicks() - s_savedAt < 4000;
    const int noteY = withSave && host ? y + 56 : y + 30;
    rm->menu_font_small.drawCentered(App::screenWidth / 2, noteY,
        note ? s_savedNote.c_str() : host ? "+ : may build" : "+ : may build (the host chooses)");
}

} // namespace matchedit
