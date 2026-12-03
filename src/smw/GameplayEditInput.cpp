// The Map Maker (GameplayEdit.cpp): this machine's keys, pads and mouse made into the builders' input
// bytes (matchedit::inputByte)

#include "GSGameplay.h"

#include "rollback/NetGame.h"

#include "GSGameplayInternal.h"
#include "GameplayEditInternal.h"

#include <algorithm>
#include <cmath>

using namespace mapmaker;

namespace matchedit {

// The mouse's events (in the screen's pixels): kept for the next tick; its pointer shows while it's used
void mouseEvent(const SDL_Event& event)
{
    const bool someone = mouseSlot() >= 0 || game_values.flags.pausegame;
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
        s_mouse.x = static_cast<int>(event.motion.x);
        s_mouse.y = static_cast<int>(event.motion.y);
        if (std::fabs(event.motion.xrel) + std::fabs(event.motion.yrel) > 0.5f) {
            s_mouse.moved = s_mouse.active = true;
            s_pauseMoved = true;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        s_mouse.x = static_cast<int>(event.button.x);
        s_mouse.y = static_cast<int>(event.button.y);
        s_mouse.active = true;
        if (event.button.button == SDL_BUTTON_LEFT && down && (SDL_GetModState() & SDL_KMOD_CTRL)) {
            s_mouse.pick = true;    //(Ctrl+click: the eyedropper, not paint)
        } else if (event.button.button == SDL_BUTTON_LEFT) {
            s_mouse.left = down;
            s_mouse.leftClick = s_mouse.leftClick || down;
            if (down) {
                s_pauseClick = true;
                s_pauseClickX = s_mouse.x;
                s_pauseClickY = s_mouse.y;
            }
        } else if (event.button.button == SDL_BUTTON_RIGHT && down && (SDL_GetModState() & SDL_KMOD_CTRL)) {
            s_mouse.grab = true;    //(Ctrl+right click: pick up, not erase)
        } else if (event.button.button == SDL_BUTTON_RIGHT) {
            s_mouse.right = down;
            s_mouse.rightClick = s_mouse.rightClick || down;
            s_pauseRightClick = s_pauseRightClick || down;
        } else if (event.button.button == SDL_BUTTON_X1 && down) {
            s_mouse.back = true;
        } else if (event.button.button == SDL_BUTTON_X2 && down) {
            s_mouse.forward = true;
        } else if (event.button.button == SDL_BUTTON_MIDDLE && down) {
            s_mouse.middleClick = true;
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        s_mouse.active = true;
        s_mouse.wheel += event.wheel.y > 0 ? -1 : event.wheel.y < 0 ? 1 : 0;
        s_mouse.ctrlWheel = (SDL_GetModState() & SDL_KMOD_CTRL) != 0;
        break;
    case SDL_EVENT_KEY_DOWN:
        //(the keys: the mouse's not used, but for its Shift and Ctrl)
        if (event.key.key != SDLK_LSHIFT && event.key.key != SDLK_RSHIFT && event.key.key != SDLK_LCTRL && event.key.key != SDLK_RCTRL)
            s_mouse.active = false;
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        s_mouse.active = false;
        break;
    default:
        return;
    }
    const bool show = s_mouse.active && someone;
    if (show != s_cursorShown) {
        s_cursorShown = show;
        if (show)
            SDL_ShowCursor();
        else
            SDL_HideCursor();
    }
}

void noteEvent(const SDL_Event& event)
{
    s_menuKeys.Update(event, 1);
    mouseEvent(event);
    //The triggers: the palette's tab before and after (pressed in past halfway; again once let go);
    //the keyboard's Page Up and Page Down
    if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
        (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
        const int side = event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER ? 1 : 0;
        forDevice(event.gaxis.which, [&](int device) {
            if (event.gaxis.value > 16000 && !s_triggerHeld[device][side]) {
                s_triggerHeld[device][side] = true;
                s_tabStep[device] = side ? 1 : -1;
            } else if (event.gaxis.value < 8000) {
                s_triggerHeld[device][side] = false;
            }
        });
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && (event.key.key == SDLK_PAGEUP || event.key.key == SDLK_PAGEDOWN)) {
        forDevice(DEVICE_KEYBOARD_ID, [&](int device) { s_tabStep[device] = event.key.key == SDLK_PAGEDOWN ? 1 : -1; });
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && (event.key.key == SDLK_Q || event.key.key == SDLK_E)) {
        //(Q, E: the recent brushes; R: the eyedropper)
        forDevice(DEVICE_KEYBOARD_ID, [&](int device) { s_recentStep[device] = event.key.key == SDLK_E ? 1 : -1; });
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_R) {
        forDevice(DEVICE_KEYBOARD_ID, [&](int device) { s_pickPressed[device] = true; });
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_G) {
        forDevice(DEVICE_KEYBOARD_ID, [&](int device) { s_grabPressed[device] = true; });
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F1) {
        s_helpToggle = true;
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_T) {
        forDevice(DEVICE_KEYBOARD_ID, [&](int device) { s_toolPressed[device] = true; });
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key >= SDLK_1 && event.key.key <= SDLK_8
               && !(event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) {
        //(1: the brush in hand; 2..8: the strip's recent ones, as numbered)
        const int on = static_cast<int>(event.key.key - SDLK_1);
        forDevice(DEVICE_KEYBOARD_ID, [&](int device) { s_recentJump[device] = on; });
    } else if (event.type == SDL_EVENT_KEY_DOWN && (event.key.mod & SDL_KMOD_CTRL)
               && (event.key.key == SDLK_Y || (event.key.key == SDLK_Z && (event.key.mod & SDL_KMOD_SHIFT)))) {
        //(Ctrl+Y, Ctrl+Shift+Z: redo; the key's own repeat, again)
        forDevice(DEVICE_KEYBOARD_ID, [&](int device) { s_redoPressed[device] = true; });
    }
    //The undo button held (RB, Backspace): it undoes again and again
    if ((event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) &&
        event.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {
        //(LB held: redo instead)
        const bool down = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        forDevice(event.gbutton.which, [&](int device) {
            if (down && s_lbHeld[device]) {
                s_redoPressed[device] = s_redoHeld[device] = true;
            } else if (down) {
                s_undoPressed[device] = s_undoHeld[device] = true;
            } else {
                s_undoHeld[device] = s_redoHeld[device] = false;
            }
        });
    } else if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) && !event.key.repeat &&
               event.key.key == SDLK_BACKSPACE) {
        forDevice(DEVICE_KEYBOARD_ID, [&](int device) { s_undoHeld[device] = event.type == SDL_EVENT_KEY_DOWN; });
    }
    if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
        const bool down = event.type == SDL_EVENT_KEY_DOWN;
        if (event.key.key == SDLK_ESCAPE)
            s_escHeld = down;
        if (event.key.key == SDLK_DELETE)
            s_deleteHeld = down;
    }
    //A pad's LB (held: L+Up switches building and playing) and RB (undo); the keyboard's Tab (the
    //switch), Backspace or Ctrl+Z (undo). Each for the players of its device.
    SDL_JoystickID from = 0;
    bool* flags = nullptr;
    bool on = true;
    if ((event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP)
        && event.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) {
        from = event.gbutton.which;
        flags = s_lbHeld;
        on = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
        from = event.gbutton.which;
        flags = s_pausePressed;
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_ESCAPE) {
        from = DEVICE_KEYBOARD_ID;
        flags = s_escPressed;
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_TAB) {
        from = DEVICE_KEYBOARD_ID;
        flags = s_switchPressed;
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
        && (event.key.key == SDLK_BACKSPACE || (event.key.key == SDLK_Z && (event.key.mod & SDL_KMOD_CTRL) && !(event.key.mod & SDL_KMOD_SHIFT)))) {
        from = DEVICE_KEYBOARD_ID;
        flags = s_undoPressed;
    }
    if (!flags)
        return;
    for (int device = 0; device < SLOTS; device++) {
        const CInputPlayerControl* control = game_values.playerInput.inputControls[device];
        if (control && control->iDevice == from)
            flags[device] = on;
    }
}

// The mouse's builder's byte this tick (`used`: else the keys'): a press waiting; a step to where the
// mouse is, A or B held there
uint8_t mouseByte(int slot, const CGM_MapMaker& m, bool& used)
{
    used = false;
    MouseState& ms = s_mouse;
    const MapMakerBuilder& now = m.builders[slot];
    rollback::NetGame& net = rollback::NetGame::instance();
    const int late = net.inMatch() ? net.inputDelay() : 0;
    //(a press waiting, and its let go, first)
    if (!ms.queue.empty()) {
        const uint8_t byte = ms.queue.front();
        ms.queue.erase(ms.queue.begin());
        used = true;
        ms.idle = 0;
        return byte;
    }
    //(what the match will have: its own once it's had every step, or after what can't be foreseen)
    if (ms.wait > 0) {
        ms.wait--;
        return 0;
    }
    if (!ms.predValid || ms.idle > late + 1) {
        ms.pred = now;
        ms.predValid = true;
    }
    ms.idle++;
    auto unforeseen = [&]() {
        ms.predValid = false;
        ms.wait = late + 2;
        ms.take = false;
        ms.aimX = -1;
    };
    MapMakerBuilder& b = ms.pred;
    const SDL_Point at {ms.x, ms.y};
    const bool overStrip = b.palette && inRect(at, s_stripRect);
    if (ms.active) {
        //The palette: the middle button; a tab, a cell clicked (the cursor there, then A); wheeled, a row or
        //(a row alone) a column on; off the strip, back. The right button: back
        if ((ms.back || ms.forward) && ms.queue.empty()) {
            //(the side buttons: undo, redo; in the palette too)
            ms.queue = {ms.back ? B_UNDO : commandByte(CMD_REDO), 0};
            ms.back = ms.forward = false;
            unforeseen();
        } else if (ms.middleClick && ms.queue.empty()) {
            ms.queue = {B_PALETTE, 0};
            unforeseen();
        } else if (b.palette && b.adjusting) {
            if (ms.wheel != 0)
                ms.queue = {ms.wheel > 0 ? B_RIGHT : B_LEFT, 0};
            if (ms.leftClick || ms.rightClick) {
                ms.queue = {B_PAINT, 0};
                unforeseen();
            }
        } else if (b.palette) {
            const PaletteHit* hit = nullptr;
            bool tabsRow = false;
            for (const PaletteHit& h : s_paletteHits) {
                if (!inRect(at, h.r))
                    continue;
                if (h.tab == TAB_WHEEL)
                    tabsRow = true;
                else if (!hit || h.r.w < hit->r.w)
                    hit = &h;    //(the arrows over the tabs: the smaller)
            }
            if (tabsRow && ms.wheel != 0 && !ms.leftClick) {
                const int tab = std::clamp(tabOfPage(b.page) + ms.wheel, 0, CYCLE_TABS - 1);
                ms.queue = {mouseTabByte(tab)};
                openTab(b, tab);
                ms.aimX = -1;
                ms.wheel = 0;
            }
            if (ms.rightClick || (ms.leftClick && !overStrip)) {
                ms.queue = {B_ERASE, 0};
                unforeseen();
            } else if (hit && hit->tab >= 0 && ms.leftClick) {
                ms.queue = {mouseTabByte(hit->tab)};
                openTab(b, hit->tab);
                ms.aimX = -1;
            } else if (hit && hit->tab < 0 && (ms.moved || ms.leftClick)) {
                ms.aimX = hit->px;
                ms.aimY = hit->py;
                ms.take = ms.take || ms.leftClick;
            } else if (ms.wheel != 0 && !tabsRow) {
                int w = 1, h = 1;
                pageSize(b, w, h);
                ms.aimX = h > 1 ? b.px : std::clamp(b.px + ms.wheel, 0, w - 1);
                ms.aimY = h > 1 ? std::clamp(b.py + ms.wheel, 0, h - 1) : b.py;
            }
        } else if (ms.wheel != 0 && ms.ctrlWheel) {
            //The map: Ctrl+wheel, the layer (tiles)
            ms.queue = {B_LAYER, 0};
            unforeseen();
        } else if (ms.wheel != 0) {
            //The map: the wheel, the recent brushes
            ms.queue = {commandByte(ms.wheel > 0 ? CMD_RECENT_NEXT : CMD_RECENT_PREV)};
            unforeseen();
        } else if ((ms.leftClick || ms.rightClick) && inRect(at, s_toolbarRect)) {
            //(the toolbar clicked: a recent part, a tool, a layer; not painting or erasing the map under it)
            for (int k = 1; k < s_recentShown && ms.leftClick; k++) {
                if (!inRect(at, s_recentRect[k]))
                    continue;
                for (int n = 0; n < k; n++)
                    ms.queue.insert(ms.queue.end(), {commandByte(CMD_RECENT_NEXT), 0});
            }
            for (int t = 0; t < TOOLS && ms.leftClick; t++)
                if (inRect(at, s_toolRect[t]))
                    ms.queue = {jumpTo(JUMP_TOOL_AT + t), 0};
            for (int l = 0; l < MAPLAYERS && ms.leftClick; l++)
                if (inRect(at, s_layerRect[l]))
                    ms.queue = {jumpTo(JUMP_LAYER_AT + l), 0};
            ms.left = ms.right = false;
            unforeseen();
        }
    }
    if (b.palette)
        ms.pick = ms.grab = false;
    ms.moved = ms.leftClick = ms.rightClick = ms.middleClick = false;
    ms.wheel = 0;
    if (!ms.queue.empty()) {
        const uint8_t byte = ms.queue.front();
        ms.queue.erase(ms.queue.begin());
        used = true;
        ms.idle = 0;
        return byte;
    }
    if (!ms.active || !ms.predValid)
        return 0;
    if (b.palette) {
        if (ms.aimX < 0 || b.adjusting)
            return 0;
        const int dx = (ms.aimX > b.px) - (ms.aimX < b.px), dy = (ms.aimY > b.py) - (ms.aimY < b.py);
        used = true;
        ms.idle = 0;
        if (dx == 0 && dy == 0) {
            ms.aimX = -1;
            if (!ms.take) {
                used = false;
                return 0;
            }
            ms.queue = {0};
            unforeseen();
            return mouseStepByte(0, 0, true, false);    //(A there)
        }
        const int x = b.px, y = b.py;
        mouseMove(b, dx, dy);
        if (b.px == x && b.py == y) {
            ms.aimX = -1;    //(not to be got to: a row shorter)
            ms.take = false;
        }
        return mouseStepByte(dx, dy, false, false);
    }
    //The map: the cursor to the cell under the mouse; a button held there, painting (or erasing) on the
    //way after
    //(over the toolbar: the cursor stays where it is)
    if (inRect(at, s_toolbarRect) && !ms.left && !ms.right)
        return 0;
    int cx = std::clamp(ms.x / TILESIZE, 0, MAPWIDTH - 1), cy = std::clamp(ms.y / TILESIZE, 0, MAPHEIGHT - 1);
    //(Shift held as a stroke begins: it keeps to that row or column, whichever the mouse goes along more)
    if (!ms.left && !ms.right) {
        ms.lineX = -1;
    } else if (ms.lineX < 0) {
        ms.lineX = cx;
        ms.lineY = cy;
        ms.lineShift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
    }
    if (ms.lineShift && ms.lineX >= 0) {
        if (std::abs(cx - ms.lineX) >= std::abs(cy - ms.lineY))
            cy = ms.lineY;
        else
            cx = ms.lineX;
    }
    const int dx = (cx > b.cx) - (cx < b.cx), dy = (cy > b.cy) - (cy < b.cy);
    if ((ms.pick || ms.grab) && dx == 0 && dy == 0) {
        const bool grab = ms.grab && !ms.pick;
        ms.pick = ms.grab = false;
        used = true;
        ms.idle = 0;
        unforeseen();
        return commandByte(grab ? CMD_GRAB : CMD_PICK);
    }
    if (!ms.left && !ms.right)
        ms.stroke = false;
    else if (dx == 0 && dy == 0)
        ms.stroke = true;
    if (dx == 0 && dy == 0 && !ms.stroke)
        return 0;
    //(not painting: straight to the mouse's cell, a column then a row; painting, a cell a tick, every
    //cell on the way)
    if (!ms.stroke) {
        used = true;
        ms.idle = 0;
        if (cx != b.cx) {
            b.cx = static_cast<short>(cx);
            return jumpTo(cx);
        }
        b.cy = static_cast<short>(cy);
        return jumpTo(JUMP_ROWS_AT + cy);
    }
    mouseMove(b, dx, dy);
    used = true;
    ms.idle = 0;
    return mouseStepByte(dx, dy, ms.stroke && ms.left, ms.stroke && ms.right && !ms.left);
}

uint8_t inputByte(int slot, int device, uint8_t gameByte)
{
    CGM_MapMaker* m = mode();
    if (!m || !allowed() || slot < 0 || slot >= SLOTS)
        return gameByte;
    //(the controls sheet up: this machine's builders still)
    if (s_helpOpen && building(slot))
        return 0;
    //The host's rights commands first (one a tick, until the match has them)
    if (slot == m->hostSlot) {
        syncWantedRights();
        for (int s = 0; s < SLOTS; s++) {
            if (s != m->hostSlot && s_wantPending[s] && s_wantRights[s] != m->rights[s])
                return static_cast<uint8_t>(RIGHTS_CMD | (s_wantRights[s] ? 4 : 0) | s);
        }
    }
    //The host's Clear map (its pause menu), building or not
    if (slot == m->hostSlot && s_clearPending) {
        s_clearPending = false;
        return commandByte(CMD_CLEAR);
    }
    //The switch: Tab, or L+Up (as it's pressed)
    const COutputControl& keys = s_menuKeys.outputControls[device & 3];
    const bool chord = s_lbHeld[device & 3] && keys.menu_up.fDown;
    //LB with Left / Right: the recent brush before / after; with Down: the eyedropper; with B: pick up
    //(each as pressed)
    {
        const bool lb = s_lbHeld[device & 3];
        const bool now[5] = {lb && keys.menu_left.fDown, lb && keys.menu_right.fDown, lb && keys.menu_down.fDown,
            lb && keys.menu_cancel.fDown, lb && keys.menu_scrollfast.fDown};
        bool* was = s_lbChord[device & 3];
        if (now[0] && !was[0])
            s_recentStep[device & 3] = -1;
        if (now[1] && !was[1])
            s_recentStep[device & 3] = 1;
        if (now[2] && !was[2])
            s_pickPressed[device & 3] = true;
        if (now[3] && !was[3])
            s_grabPressed[device & 3] = true;
        if (now[4] && !was[4])
            s_toolPressed[device & 3] = true;
        for (int k = 0; k < 5; k++)
            was[k] = now[k];
    }
    const bool flip = s_switchPressed[device & 3] || (chord && !s_chordHeld[device & 3]);
    s_chordHeld[device & 3] = chord;
    s_switchPressed[device & 3] = false;
    const bool undo = s_undoPressed[device & 3];
    s_undoPressed[device & 3] = false;
    if (undo && building(slot)) {
        s_undoHeldTicks[device & 3] = 0;
        return B_UNDO;
    }
    //(held: again after a moment, then about ten a second; a tick between, the undo's a press)
    if (s_undoHeld[device & 3] && building(slot)) {
        const int held = ++s_undoHeldTicks[device & 3];
        if (held > 24 && (held - 24) % 6 == 0)
            return B_UNDO;
    } else {
        s_undoHeldTicks[device & 3] = 0;
    }
    //Redo, as undo (held: again and again)
    const bool redoNow = s_redoPressed[device & 3];
    s_redoPressed[device & 3] = false;
    if (redoNow && building(slot)) {
        s_redoHeldTicks[device & 3] = 0;
        return commandByte(CMD_REDO);
    }
    if (s_redoHeld[device & 3] && building(slot)) {
        const int held = ++s_redoHeldTicks[device & 3];
        if (held > 24 && (held - 24) % 6 == 0)
            return commandByte(CMD_REDO);
    } else {
        s_redoHeldTicks[device & 3] = 0;
    }
    if (flip && building(slot))
        return B_DONE;
    //The eyedropper, the recent brushes (on the map, not in the palette)
    if (building(slot) && !m->builders[slot].palette) {
        if (s_pickPressed[device & 3]) {
            s_pickPressed[device & 3] = false;
            return commandByte(CMD_PICK);
        }
        if (s_grabPressed[device & 3]) {
            s_grabPressed[device & 3] = false;
            return commandByte(CMD_GRAB);
        }
        if (s_toolPressed[device & 3]) {
            s_toolPressed[device & 3] = false;
            return commandByte(CMD_TOOL);
        }
        //(a number: that many nexts, a tick between each (a press each))
        if (s_recentJump[device & 3] > 0) {
            s_recentJumpGap[device & 3] = !s_recentJumpGap[device & 3];
            if (!s_recentJumpGap[device & 3])
                return 0;
            s_recentJump[device & 3]--;
            return commandByte(CMD_RECENT_NEXT);
        }
        if (s_recentStep[device & 3] != 0) {
            const int step = s_recentStep[device & 3];
            s_recentStep[device & 3] = 0;
            return commandByte(step > 0 ? CMD_RECENT_NEXT : CMD_RECENT_PREV);
        }
    } else {
        s_pickPressed[device & 3] = false;
        s_grabPressed[device & 3] = false;
        s_toolPressed[device & 3] = false;
        s_recentJump[device & 3] = 0;
        s_recentStep[device & 3] = 0;
    }
    //The triggers: the palette's tab before or after (the palette shut: it opens)
    if (s_tabStep[device & 3] != 0 && building(slot)) {
        const int step = s_tabStep[device & 3];
        s_tabStep[device & 3] = 0;
        s_mouse.predValid = false;
        const MapMakerBuilder& b = m->builders[slot];
        if (!b.palette)
            return B_PALETTE;
        if (!b.adjusting)
            return mouseTabByte((tabOfPage(b.page) + step + CYCLE_TABS) % CYCLE_TABS);
    }
    if (s_scriptByte[slot] >= 0) {
        const uint8_t byte = static_cast<uint8_t>(s_scriptByte[slot]);
        s_scriptByte[slot] = -1;
        return byte;
    }
    if (!building(slot)) {
        if (slot == mouseSlot() || mouseSlot() < 0)
            s_mouse.predValid = false;
        return flip && m->rights[slot] ? static_cast<uint8_t>(gameByte | B_PALETTE) : gameByte;
    }
    {
        const int owner = paletteOwner(*m);
        const MapMakerBuilder& mine = m->builders[slot];
        if (owner >= 0 && owner != slot && mine.palette && !mine.adjusting && m->builders[owner].page != mine.page) {
            const int d = device & 3;
            if ((s_windowStepGap[d] ^= 1) == 0)
                return 0;
            const MapMakerBuilder& window = m->builders[owner];
            if (tabOfPage(window.page) != tabOfPage(mine.page))
                return mouseTabByte(tabOfPage(window.page));
            return B_LAYER;    //(the tiles: the next tileset, on to the window's)
        }
    }
    if (slot == mouseSlot()) {
        bool used = false;
        const uint8_t byte = mouseByte(slot, *m, used);
        if (used)
            return byte;
    }
    uint8_t byte = 0;
    //(LB held: the arrows are its chords, not the cursor's)
    if (!s_lbHeld[device & 3]) {
        byte |= keys.menu_left.fDown ? B_LEFT : 0;
        byte |= keys.menu_right.fDown ? B_RIGHT : 0;
        byte |= keys.menu_up.fDown ? B_UP : 0;
        byte |= keys.menu_down.fDown ? B_DOWN : 0;
    }
    //(the keyboard's: Delete erases, Escape is the pause (the palette's back); a keyboard player's cancel
    //key erases if it isn't Escape)
    const CInputPlayerControl* control = game_values.playerInput.inputControls[device & 3];
    if (control && control->iDevice == DEVICE_KEYBOARD_ID) {
        const bool escCancels = control->inputGameControls[1].keys[5] == SDLK_ESCAPE;
        byte |= (keys.menu_cancel.fDown && !escCancels) || s_deleteHeld || (s_escHeld && m->builders[slot].palette) ? B_ERASE : 0;
    } else {
        byte |= keys.menu_cancel.fDown && !s_lbHeld[device & 3] ? B_ERASE : 0;    //(LB+B: pick up, not erase)
    }
    byte |= keys.menu_select.fDown ? B_PAINT : 0;
    //(X: the parts window open; in it, shut (as B), the button that opened it; held on, not again)
    const int dx = device & 3;
    if (!keys.menu_random.fDown)
        s_xClosed[dx] = false;
    if (keys.menu_random.fDown && m->builders[slot].palette && !m->builders[slot].adjusting) {
        byte |= B_ERASE;
        s_xClosed[dx] = true;
    } else if (keys.menu_random.fDown && !s_xClosed[dx]) {
        byte |= B_PALETTE;
    }
    const bool layerKey = keys.menu_scrollfast.fDown && !(s_mouse.active && slot == mouseSlot()) && !s_lbHeld[device & 3];
    const MapMakerBuilder& here = m->builders[slot];
    const int d = device & 3;
    if (here.palette) {
        //(the palette's: Y as it was (its pages))
        s_layerHeld[d] = false;
        byte |= layerKey ? B_LAYER : 0;
    } else if (layerKey) {
        //(on the map, held: Up/Down the layer up or down (1 to 4, no wrapping round), the cursor still)
        if (!s_layerHeld[d]) {
            s_layerHeld[d] = true;
            s_layerStepped[d] = false;
            s_layerDir[d][0] = keys.menu_up.fDown;
            s_layerDir[d][1] = keys.menu_down.fDown;
        }
        const bool up = keys.menu_up.fDown, down = keys.menu_down.fDown;
        const int step = up && !s_layerDir[d][0] ? 1 : down && !s_layerDir[d][1] ? -1 : 0;
        s_layerDir[d][0] = up;
        s_layerDir[d][1] = down;
        byte &= ~(B_LEFT | B_RIGHT | B_UP | B_DOWN);
        if (step != 0) {
            s_layerStepped[d] = true;
            const int to = std::clamp(here.layer + step, 0, MAPLAYERS - 1);
            if (to != here.layer)
                return jumpTo(JUMP_LAYER_AT + to);
        }
    } else if (s_layerHeld[d]) {
        //(let go: a tap (no step on the way), the next layer, round from 4 to 1)
        s_layerHeld[d] = false;
        if (!s_layerStepped[d])
            byte |= B_LAYER;
    }
    if (byte == B_DONE)
        byte = B_PALETTE;    //(X and Y together alone: not "done")
    if ((byte & (B_LEFT | B_RIGHT)) == (B_LEFT | B_RIGHT))
        byte &= ~(B_LEFT | B_RIGHT);    //(left and right at once: neither; not the undo button, not the mouse's)
    if ((byte & (B_UP | B_DOWN)) == (B_UP | B_DOWN))
        byte &= ~(B_UP | B_DOWN);       //(up and down too: the mouse's jumps)
    return byte;
}

} // namespace matchedit
