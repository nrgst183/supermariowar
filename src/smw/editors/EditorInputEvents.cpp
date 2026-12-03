#include "EditorInputInternal.h"

#include "ui/InputPrompts.h"
#include "joystick.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

extern CResourceManager* rm;

// The editors' input (EditorInput.h): what the editors read through it (events, the keyboard's and the
// mouse's state), the test drivers, the text entry dialog

namespace editors::input {

using namespace detail;

void setTestDriver(TestDriver driver, std::string shotDir, int pointers)
{
    g_testDriver = std::move(driver);
    g_testShotDir = std::move(shotDir);
    g_testPointers = std::max(1, pointers);
    g_testFrame = 0;
}

void begin(Editor editor)
{
    g_testFrame = 0;
    s = State();
    s.active = true;
    s.editor = editor;
    s.category = editor == Editor::Level ? LevelPageBlocks : 0;    //(the world editor's: its first group)
    s.controllers.open();
    s.startMs = SDL_GetTicks();
    s.cursorWasVisible = SDL_CursorVisible();
    SDL_HideCursor();
    float mx = 0;
    float my = 0;
    gfx_mousestate(&mx, &my);
    s.cx = std::clamp(mx, 0.0f, SCREEN_W - 1.0f);
    s.cy = std::clamp(my, 0.0f, SCREEN_H - 1.0f);
}

void end()
{
    SDL_CaptureMouse(false);
    coedit::detach();
    s.controllers.close();
    if (s.frame)
        SDL_DestroySurface(s.frame);
    if (s.worldPicture)
        SDL_DestroySurface(s.worldPicture);
    if (s.cursorWasVisible)
        SDL_ShowCursor();
    s = State();
}

bool pollEvent(SDL_Event* event)
{
    if (!s.active) {
        if (!SDL_PollEvent(event))
            return false;
        gfx_eventtoscreen(event);
        return true;
    }
    if (s.cycleStart) {
        s.cycleStart = false;
        update();
    }
    for (;;) {
        if (!s.queue.empty()) {
            *event = s.queue.front();
            s.queue.pop_front();
            //(joiners: the host's keys)
            if (event->type == SDL_EVENT_KEY_DOWN && coedit::blockedKey(event->key.key, event->key.mod))
                continue;
            return true;
        }
        if (!SDL_PollEvent(event))
            break;
        //The mouse in the screen's pixels (the window may be any size, or fullscreen), on the screen
        gfx_eventtoscreen(event);
        if (event->type == SDL_EVENT_MOUSE_MOTION) {
            event->motion.x = std::clamp(event->motion.x, 0.0f, SCREEN_W - 1.0f);
            event->motion.y = std::clamp(event->motion.y, 0.0f, SCREEN_H - 1.0f);
        } else if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP) {
            event->button.x = std::clamp(event->button.x, 0.0f, SCREEN_W - 1.0f);
            event->button.y = std::clamp(event->button.y, 0.0f, SCREEN_H - 1.0f);
            //(painting keeps going when the mouse leaves the window while held)
            if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                SDL_CaptureMouse(true);
            else if (gfx_mousestate(nullptr, nullptr) == 0)
                SDL_CaptureMouse(false);
        }
        prompts::note(*event);
        //The window: Tab or Esc closes it; the mouse over it is the window's
        if (s.overlay == Overlay::Window) {
            if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat && (event->key.key == SDLK_TAB || event->key.key == SDLK_ESCAPE)) {
                closeWindow();
                continue;
            }
            if (event->type == SDL_EVENT_KEY_UP && (event->key.key == SDLK_TAB || event->key.key == SDLK_ESCAPE))
                continue;
            const bool motion = event->type == SDL_EVENT_MOUSE_MOTION;
            const bool button = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP;
            const float mx = motion ? event->motion.x : event->button.x;
            const float my = motion ? event->motion.y : event->button.y;
            if ((motion || button) && inWindow(mx, my)) {
                s.cx = mx;
                s.cy = my;
                s.owner = -1;
                s.mouseUsed = true;
                s.mouseX = mx;
                s.mouseY = my;
                if (motion) {
                    s.nav = false;
                    hoverAt(mx, my);
                }
                else if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT)
                    clickAt(mx, my);
                s.overlayDirty = true;
                continue;
            }
            if (motion && s.hover >= 0) {
                s.hover = -1;
                s.overlayDirty = true;
            }
        }
        if (s.overlay == Overlay::Window && event->type == SDL_EVENT_MOUSE_WHEEL && inWindow(s.cx, s.cy)) {
            s.scroll = std::clamp(s.scroll - static_cast<int>(event->wheel.y * 36.0f), 0, s.scrollMax);
            s.overlayDirty = true;
            continue;
        }
        //Tab: the window, for the keyboard and the mouse
        if (s.overlay == Overlay::None && event->type == SDL_EVENT_KEY_DOWN && event->key.key == SDLK_TAB && !event->key.repeat) {
            openWindow(-1);
            continue;
        }
        //Ctrl+Z, Ctrl+Y (Ctrl+Shift+Z): undo, redo
        if (event->type == SDL_EVENT_KEY_DOWN && s.textEntries == 0 && (event->key.mod & SDL_KMOD_CTRL) &&
            (event->key.key == SDLK_Z || event->key.key == SDLK_Y)) {
            undoApply(event->key.key == SDLK_Y || (event->key.mod & SDL_KMOD_SHIFT));
            continue;
        }
        //Ctrl+C, Ctrl+V: copy an area, paste it (the tools)
        if (event->type == SDL_EVENT_KEY_DOWN && s.textEntries == 0 && (event->key.mod & SDL_KMOD_CTRL) && levelMap() &&
            s.overlay == Overlay::None && (event->key.key == SDLK_C || event->key.key == SDLK_V)) {
            chooseTool(event->key.key == SDLK_C ? T_COPY : T_PASTE);
            continue;
        }
        //The tools: the middle button opens them; with them open, the mouse picks one
        if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_MIDDLE && mapShown() &&
            (s.overlay == Overlay::None || s.overlay == Overlay::Tools)) {
            if (s.overlay == Overlay::Tools) {
                closeTools();
            } else {
                s.cx = event->button.x;
                s.cy = event->button.y;
                openTools(-1);
            }
            continue;
        }
        if (s.overlay == Overlay::Tools && (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_MOTION)) {
            const float mx = event->type == SDL_EVENT_MOUSE_MOTION ? event->motion.x : event->button.x;
            const float my = event->type == SDL_EVENT_MOUSE_MOTION ? event->motion.y : event->button.y;
            s.cx = mx;
            s.cy = my;
            s.owner = -1;
            s.mouseUsed = true;
            s.mouseX = mx;
            s.mouseY = my;
            int at = -1;
            for (int k = 0; k < toolsCount(); k++) {
                const SDL_Rect r = toolsItemRect(k);
                if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h)
                    at = k;
            }
            if (at >= 0)
                s.toolsIndex = at;
            if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                if (at >= 0 && event->button.button == SDL_BUTTON_LEFT)
                    chooseTool(at);
                else
                    closeTools();
            }
            s.overlayDirty = true;
            continue;
        }
        if (s.overlay == Overlay::Tools && event->type == SDL_EVENT_MOUSE_BUTTON_UP)
            continue;
        //The map with the mouse: the wheel steps through what was used lately (with Ctrl: the layers),
        //Alt and a click picks up the cell, Shift and a drag fills a rectangle (the right button: clears it)
        if (levelMap() && s.overlay == Overlay::None && s.armed == Armed::None) {
            namespace sh = leveleditor::shell;
            if (event->type == SDL_EVENT_MOUSE_WHEEL && event->wheel.y != 0 && !inWindow(s.cx, s.cy)) {
                const int dir = event->wheel.y > 0 ? -1 : 1;
                if (SDL_GetModState() & SDL_KMOD_CTRL)
                    sh::setLayer((sh::layer() + 4 + dir) % 4);    //(down: the next layer)
                else
                    recentStep(dir);
                s.overlayDirty = true;
                continue;
            }
            if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && (event->button.button == SDL_BUTTON_LEFT || event->button.button == SDL_BUTTON_RIGHT) &&
                !inWindow(event->button.x, event->button.y)) {
                const SDL_Keymod mod = SDL_GetModState();
                const int col = std::clamp(static_cast<int>(event->button.x) / TILE, 0, sh::MAP_COLS - 1);
                const int row = std::clamp(static_cast<int>(event->button.y) / TILE, 0, sh::MAP_ROWS - 1);
                if ((mod & SDL_KMOD_ALT) && event->button.button == SDL_BUTTON_LEFT) {
                    sh::pick(col, row);
                    setTool(TOOL_PAINT);
                    s.pickRelease = true;
                    s.overlayDirty = true;
                    continue;
                }
                if ((mod & SDL_KMOD_SHIFT) && sh::paintsCells() && currentTool() != TOOL_PICK) {
                    s.mouseRect = true;
                    s.mouseRectErase = event->button.button == SDL_BUTTON_RIGHT || currentTool() == TOOL_ERASE;
                    s.mouseDragCol = col;
                    s.mouseDragRow = row;
                    s.overlayDirty = true;
                    continue;
                }
            }
        }
        if (s.mouseRect) {
            if (event->type == SDL_EVENT_MOUSE_BUTTON_UP) {
                namespace sh = leveleditor::shell;
                const int col = std::clamp(static_cast<int>(event->button.x) / TILE, 0, sh::MAP_COLS - 1);
                const int row = std::clamp(static_cast<int>(event->button.y) / TILE, 0, sh::MAP_ROWS - 1);
                sh::fillRect(s.mouseDragCol, s.mouseDragRow, col, row, s.mouseRectErase);
                s.mouseRect = false;
                s.overlayDirty = true;
                continue;
            }
            //(the button held while it's drawn isn't painting)
            if (event->type == SDL_EVENT_MOUSE_MOTION) {
                event->motion.state = 0;
                s.overlayDirty = true;
            }
        }
        //An armed tool: the mouse uses it on the map (the right button puts it away)
        if (levelMap() && s.armed != Armed::None && s.overlay != Overlay::Keyboard &&
            (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP) && !inWindow(event->button.x, event->button.y)) {
            namespace sh = leveleditor::shell;
            const int col = std::clamp(static_cast<int>(event->button.x) / TILE, 0, sh::MAP_COLS - 1);
            const int row = std::clamp(static_cast<int>(event->button.y) / TILE, 0, sh::MAP_ROWS - 1);
            const bool down = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            if (down && event->button.button == SDL_BUTTON_RIGHT) {
                s.armed = Armed::None;
                s.mouseDrag = false;
                toast("Stopped");
            } else if (event->button.button == SDL_BUTTON_LEFT) {
                if (s.armed == Armed::Properties && down) {
                    if (sh::hasProperties(col, row)) {
                        //(the editor's mouse is there: K opens the block's screen)
                        s.armed = Armed::None;
                        tapKey(SDLK_K);
                    } else {
                        toast("That isn't a ? block. Click one, or right-click to stop");
                    }
                } else if (s.armed == Armed::Paste && down) {
                    sh::paste(col, row);
                } else if (s.armed == Armed::Fill && down) {
                    sh::floodFill(col, row);
                    s.armed = Armed::None;
                } else if (s.armed == Armed::Copy && down) {
                    s.mouseDrag = true;
                    s.mouseDragCol = col;
                    s.mouseDragRow = row;
                } else if (s.armed == Armed::Copy && s.mouseDrag) {
                    sh::copyArea(s.mouseDragCol, s.mouseDragRow, col, row);
                    s.mouseDrag = false;
                    s.armed = Armed::None;
                    int w = 0, h = 0;
                    sh::clipboard(&w, &h);
                    toast("Copied " + std::to_string(w) + " x " + std::to_string(h) + ". Paste it from the tools");
                }
            }
            s.overlayDirty = true;
            continue;
        }
        //The level editor's tools on the map: erase is the right button, pick takes the cell
        if (levelMap() && s.overlay != Overlay::Keyboard && (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP) &&
            event->button.button == SDL_BUTTON_LEFT) {
            const int tool = currentTool();
            if (tool == TOOL_PICK) {
                if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                    leveleditor::shell::pick(static_cast<int>(event->button.x) / TILE, static_cast<int>(event->button.y) / TILE);
                    setTool(TOOL_PAINT);
                    s.pickRelease = true;
                }
                continue;
            }
            if (s.pickRelease && event->type == SDL_EVENT_MOUSE_BUTTON_UP) {
                s.pickRelease = false;
                continue;
            }
            if (tool == TOOL_ERASE)
                event->button.button = SDL_BUTTON_RIGHT;
        }
        //(an armed tool: the mouse held down isn't painting)
        if (levelMap() && s.armed != Armed::None && event->type == SDL_EVENT_MOUSE_MOTION)
            event->motion.state = 0;
        if (levelMap() && currentTool() == TOOL_ERASE && event->type == SDL_EVENT_MOUSE_MOTION && (event->motion.state & SDL_BUTTON_LMASK))
            event->motion.state = (event->motion.state & ~SDL_BUTTON_LMASK) | SDL_BUTTON_RMASK;
        //The on-screen keyboard: the mouse clicks its keys (typing goes to the editor as always)
        if (s.overlay == Overlay::Keyboard) {
            if (event->type == SDL_EVENT_MOUSE_MOTION) {
                const int key = oskKeyAt(event->motion.x, event->motion.y);
                if (key != s.hoverKey) {
                    s.hoverKey = key;
                    s.overlayDirty = true;
                }
            } else if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT) {
                const int key = oskKeyAt(event->button.x, event->button.y);
                if (key >= 0) {
                    oskPress(key);
                    continue;
                }
            }
        }
        switch (event->type) {
            case SDL_EVENT_JOYSTICK_ADDED:
            case SDL_EVENT_JOYSTICK_REMOVED:
                //(the game's controller list too)
                JoystickManager::instance().handleEvent(*event);
                s.controllers.open();
                continue;
            case SDL_EVENT_GAMEPAD_ADDED:
            case SDL_EVENT_GAMEPAD_REMOVED:
            case SDL_EVENT_GAMEPAD_REMAPPED:
                s.controllers.open();
                continue;
            case SDL_EVENT_MOUSE_MOTION:
                //The mouse again: its own cursor
                s.cx = std::clamp(event->motion.x, 0.0f, SCREEN_W - 1.0f);
                s.cy = std::clamp(event->motion.y, 0.0f, SCREEN_H - 1.0f);
                s.owner = -1;
                s.mouseUsed = true;
                s.mouseX = s.cx;
                s.mouseY = s.cy;
                s.overlayDirty = true;
                return true;
            case SDL_EVENT_KEY_DOWN:
                if (coedit::blockedKey(event->key.key, event->key.mod))
                    continue;
                if (s.textEntries > 0) {
                    s.oskTyped = true;    //(the dialog's text: from now on what is typed)
                    const SDL_Keycode k = event->key.key;
                    if (k == SDLK_BACKSPACE)
                        oskShowPressed(OSK_BACKSPACE);
                    else if (k == SDLK_RETURN || k == SDLK_KP_ENTER)
                        oskShowPressed(OSK_ENTER);
                    else if (k == SDLK_SPACE)
                        oskShowPressed(OSK_SPACE);
                    else if (k == SDLK_LSHIFT || k == SDLK_RSHIFT)
                        oskShowPressed(OSK_SHIFT);
                    else if (k < 128)
                        oskShowPressed(OSK_CHAR, static_cast<char>(k));
                }
                return true;
            default:
                if (event->type >= SDL_EVENT_JOYSTICK_AXIS_MOTION && event->type < SDL_EVENT_FINGER_DOWN)
                    continue;    //(raw controller input: read above)
                return true;
        }
    }
    s.cycleStart = true;
    return false;
}

const bool* keyboardState(int* numkeys)
{
    int count = 0;
    const bool* real = SDL_GetKeyboardState(&count);
    static std::array<bool, SDL_SCANCODE_COUNT> merged {};
    for (int k = 0; k < SDL_SCANCODE_COUNT; k++)
        merged[static_cast<size_t>(k)] = (k < count && real[k]) || (s.active && s.keys[static_cast<size_t>(k)]);
    if (numkeys)
        *numkeys = SDL_SCANCODE_COUNT;
    return merged.data();
}

SDL_Keymod modState()
{
    SDL_Keymod mod = SDL_GetModState();
    if (s.active && s.keys[SDL_SCANCODE_LSHIFT])
        mod |= SDL_KMOD_LSHIFT;
    if (s.active && s.keys[SDL_SCANCODE_LCTRL])
        mod |= SDL_KMOD_LCTRL;
    return mod;
}

SDL_MouseButtonFlags mouseState(float* x, float* y)
{
    float mx = 0;
    float my = 0;
    SDL_MouseButtonFlags buttons = gfx_mousestate(&mx, &my);
    if (s.active && levelMap() && currentTool() == TOOL_ERASE && (buttons & SDL_BUTTON_LMASK))
        buttons = (buttons & ~SDL_BUTTON_LMASK) | SDL_BUTTON_RMASK;
    if (s.active && (s.overlay == Overlay::Window && inWindow(s.cx, s.cy)))
        buttons &= ~(SDL_BUTTON_LMASK | SDL_BUTTON_RMASK);    //(clicks in the window aren't the editor's)
    if (s.active) {
        for (const Pointer& p : s.pointers)
            buttons |= p.buttons;
        mx = s.cx;
        my = s.cy;
    }
    if (x)
        *x = mx;
    if (y)
        *y = my;
    return buttons;
}

void flip()
{
    if (!s.active) {
        gfx_flipscreen();
        return;
    }
    //What changed this frame: an undo
    undoTrack();
    //Editing together: this frame's changes go out, with everyone's pointer here (the first
    //controller's is ours; each other one that was used is someone else here, "P2"...)
    std::vector<coedit::LocalCursor> locals;
    for (size_t k = 1; k < s.pointers.size() && k < 8; k++) {
        if (s.pointers[k].shown)
            locals.push_back({static_cast<uint8_t>(k), s.pointers[k].x, s.pointers[k].y});
    }
    const bool first = !s.pointers.empty() && s.pointers[0].shown && s.owner >= 0;
    coedit::afterFrame(first ? s.pointers[0].x : s.cx, first ? s.pointers[0].y : s.cy, true, locals);
    present();
}

TextEntry::TextEntry(const char* title, const char* prompt, const char* text)
{
    s.textEntries++;
    s.oskTitle = title;
    s.oskPrompt = prompt;
    s.oskText = text;
    s.oskTyped = false;
    s.oskShift = false;
    s.oskCaps = false;
    //(the highlight starts on the a, the dashboard's way)
    const std::vector<OskKey>& keys = oskKeys();
    for (size_t i = 0; i < keys.size(); i++) {
        if (keys[i].kind == OSK_CHAR && keys[i].ch == 'a')
            s.oskKey = static_cast<int>(i);
    }
}

TextEntry::~TextEntry()
{
    s.textEntries = std::max(0, s.textEntries - 1);
    s.oskTitle = s.oskPrompt = s.oskText = nullptr;
}

} // namespace editors::input
