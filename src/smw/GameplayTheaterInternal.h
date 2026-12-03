#pragma once

// THE THEATER (GameplayTheater*.cpp), what its files share: its state, the bar's controls. See
// GameplayTheater.cpp for what it is.

#include "Game.h"
#include "gfx.h"
#include "rollback/Replay.h"
#include "ui/InputPrompts.h"
#include "ui/SmwTheme.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

using prompts::Pad;

namespace theater {

// ---- GameplayTheater.cpp: the replay's place, speed and the followed player; the moments

constexpr std::array<float, 6> SPEEDS = {0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f};
constexpr const char* SPEED_NAMES[] = {"1/4x", "1/2x", "1x", "2x", "4x", "8x"};
constexpr int NORMAL_SPEED = 2;
constexpr int SKIP_TICKS = 313;        // 5 seconds
constexpr int UI_SHOW_FRAMES = 200;    // after the last input

// The layout (screen coordinates): the dock (the game's green dialog) at the
// bottom, the timeline (a line) in it, the buttons under it
// (the timeline is drawn half again as big, like the buttons' icons: TIMELINE_*
// are its row's place on the screen, TRACK_* the line's)
constexpr int DOCK_Y = 364;
constexpr int TIMELINE_Y = 370;
constexpr int TIMELINE_H = 60;
constexpr int TRACK_X = 105;
constexpr int TRACK_W = 429;
constexpr int TRACK_Y = 400;    //(the line's middle: TRACK_Y + 12)
constexpr int TRACK_H = 24;
constexpr int BUTTON_Y = 432;
constexpr int BUTTON_H = 36;

constexpr SDL_Color WHITE {255, 255, 255, 255};
constexpr SDL_Color BLACK {0, 0, 0, 255};
constexpr SDL_Color GOLD {248, 200, 40, 255};
constexpr SDL_Color GOLD_LIGHT {255, 240, 144, 255};
constexpr SDL_Color PAPER {236, 236, 244, 255};

// The bar's buttons
enum Control { BACK5, PLAY, FORWARD5, SPEED, FOLLOW, HIDE, HELP, LEAVE, CONTROL_COUNT };

struct ControlInfo {
    Pad pad;
    const char* key;      // the key cap
    const char* label;    // the tooltip and the help
};
const std::array<ControlInfo, CONTROL_COUNT> CONTROLS = {{
    {Pad::LB, "<", "Back 5 seconds (paused: a frame)"},
    {Pad::A, "Spc", "Play / pause"},
    {Pad::RB, ">", "Forward 5 seconds (paused: a frame)"},
    {Pad::DPad, "Up", "Speed (right click: slower)"},
    {Pad::X, "F", "Follow a player"},
    {Pad::Y, "H", "Hide the bar"},
    {Pad::Back, "F1", "The controls"},
    {Pad::B, "Esc", "Leave the replay"},
}};

struct Theater {
    bool paused = false;
    int speed = NORMAL_SPEED;
    float carry = 0;           // fractions of a tick (slow speeds)
    float speedNow = 0;        // the ticks per update of the latest update (0: paused)
    int smoothTick = -1;       // the tick the smooth motion's previous positions lead to (-1: none, after a jump)
    int uiFrames = UI_SHOW_FRAMES;
    bool hidden = false;
    bool help = false;
    int follow = -1;           // the followed slot, -1: nobody
    //The view zoomed in on the followed player: how far (1 none, eased toward 2 while following), its
    //middle (eased after the player), and the picture of the match it's made from
    //Where each player was drawn this frame (the smooth motion's place between ticks, not the tick's):
    //the zoom's camera and the followed player's name follow that, not jumping a tick at a time
    SDL_Point drawn[4] {};
    bool drawnValid[4] {};
    float zoom = 1.0f;
    float viewX = App::screenWidth / 2.0f;
    float viewY = App::screenHeight / 2.0f;
    SDL_Rect viewArea {0, 0, App::screenWidth, App::screenHeight};    // the part of the match shown (this frame)
    SdlSurfacePtr zoomCopy;
    bool scoresAfterZoom = false;    // the scoreboard left out of the match's picture, drawn over the zoom (not zoomed)
    bool shot = false;               // a screenshot asked for: taken this frame, before the bar's drawn
    int holdBack = 0;
    int holdForward = 0;
    bool dragging = false;
    int endFrames = 0;
    float mouseX = -1;
    float mouseY = -1;
    std::array<SDL_Rect, CONTROL_COUNT> rects {};

    prompts::Gamepads pads;
    prompts::PadState pad;
    prompts::PadState lastPad;

    //The controller's extras: the moments (d-pad), scrubbing (left stick), leaving (asks first)
    int holdPrev = 0;
    int holdNext = 0;
    bool scrubbing = false;
    bool confirmLeave = false;
    std::string toast;         // what was jumped to (over the playhead)
    int toastFrames = 0;

    //This frame's commands (keyboard and mouse events, then the controller)
    int moment = 0;            // -1 the previous moment, +1 the next
    bool playPause = false;
    int skip = 0;              // -1 back, +1 forward
    int speedChange = 0;
    bool followNext = false;
    bool toggleHide = false;
    bool toggleHelp = false;
    bool leave = false;
};
extern Theater g_theater;
void seekTo(int tick);
extern std::string g_theaterShot;
SDL_Color slotColor(int slot);
SDL_Color teamColor(int team);
theme::Tone slotTone(int slot);
int tickAt(float mouseX);
std::string followName(int slot);
int nextFollow(int slot);

// ---- the moments: the kills, the points and the end of the match, to jump to (a little before)

constexpr int MOMENT_LEAD = 94;    // 1.5 seconds before it happens
std::string teamName(int team);
std::string momentLabel(const replay::Marker& m);
void jumpToMoment(int direction);

// ---- GameplayTheaterDraw.cpp: the bar's layout, its icons and buttons, the help, the leave dialog

bool inside(const SDL_Rect& r, float x, float y);
bool barShown();

// The buttons' icons: the 16 pixel icons, half again as big
constexpr int BUTTON_ICON = 24;
extern int g_buttonPad;
int buttonWidth(Control c, int pad = g_buttonPad);
void layout();

// The icons (8x8, in doubled pixels: 16x16)
const std::vector<prompts::Ink> GOLD_INKS = {{'#', BLACK}, {'g', GOLD}, {'l', GOLD_LIGHT}};
void iconBack(int x, int y);
void iconForward(int x, int y);
void iconPlay(int x, int y);
void iconPause(int x, int y);
void iconCamera(int x, int y, SDL_Color lens);
void iconEye(int x, int y);
void drawIcon(Control c, int x, int y);
void drawPlayhead(int cx, int cy, bool held);

// Some drawing, half again as big: drawn at its size on the side (in the area's
// coordinates, divided by 1.5), then scaled up as pixel art
template <typename Draw>
void drawBigger(const SDL_Rect& area, Draw draw)
{
    const int w = (area.w * 2 + 2) / 3;
    const int h = (area.h * 2 + 2) / 3;
    static SDL_Surface* canvas = nullptr;
    if (!canvas || canvas->w < w || canvas->h < h) {
        SDL_DestroySurface(canvas);
        canvas = SDL_CreateSurface(std::max(w, App::screenWidth), std::max(h, 64), SDL_PIXELFORMAT_ARGB8888);
        if (!canvas)
            return;
        SDL_SetSurfaceBlendMode(canvas, SDL_BLENDMODE_BLEND);
    }
    const SDL_Rect src {0, 0, w, h};
    SDL_FillSurfaceRect(canvas, &src, SDL_MapSurfaceRGBA(canvas, 0, 0, 0, 0));
    SDL_Surface* screen = blitdest;
    blitdest = canvas;
    SDL_SetSurfaceClipRect(canvas, &src);
    draw();
    SDL_SetSurfaceClipRect(canvas, nullptr);
    blitdest = screen;
    const SDL_Rect dst {area.x, area.y, w * 3 / 2, h * 3 / 2};
    SDL_BlitSurfaceScaled(canvas, &src, blitdest, &dst, SDL_SCALEMODE_PIXELART);
}
void drawIconBigger(Control c, int x, int y);
bool following();
bool hostsControl(Control c);
void drawButton(Control c, const SDL_Rect& r, bool hover, bool active);
void drawHelp();
void drawConfirmLeave();
void showUi();
bool padPressed(prompts::Button b);

} // namespace theater
