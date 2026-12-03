// THE THEATER (GameplayTheater.cpp): drawing the bar, its buttons and icons, the help, the zoom on a
// followed player, the overlay

#include "GSGameplay.h"

#include "CmdArgs.h"
#include "GameMode.h"
#include "GameValues.h"
#include "GSGameplayInternal.h"
#include "MatchHistory.h"
#include "ResourceManager.h"
#include "SimulationState.h"
#include "rollback/NetGame.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

#include "GameplayTheaterInternal.h"

using namespace theater;

namespace theater {

bool inside(const SDL_Rect& r, float x, float y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

bool barShown()
{
    const Theater& th = g_theater;
    return !th.hidden && (th.paused || th.help || replay::playbackStatus().finished || th.uiFrames > 0);
}

// The buttons' padding: as roomy as fits (the keys' caps are wider than a controller's buttons)
int g_buttonPad = 10;

// The width of a button: its icon, (the speed,) and its controller button or key inside it
int buttonWidth(Control c, int pad)
{
    const ControlInfo& info = CONTROLS[static_cast<size_t>(c)];
    //(the speed: its name instead of an icon, as wide as the widest)
    const int icon = c == SPEED ? theme::font().getWidth("1/4x") : BUTTON_ICON;
    return pad + icon + pad / 2 + 2 + prompts::promptWidth(info.pad, info.key, "") + pad;
}

// Lays out the buttons: the play controls on the left, the others on the right
void layout()
{
    Theater& th = g_theater;
    //(the padding: the most that lets both groups fit side by side)
    g_buttonPad = 4;
    for (int pad = 10; pad > 4; pad--) {
        int total = 14 + 14 + 6 * 8 + 16;
        for (int c = 0; c < CONTROL_COUNT; c++)
            total += buttonWidth(static_cast<Control>(c), pad);
        if (total <= App::screenWidth) {
            g_buttonPad = pad;
            break;
        }
    }
    int x = 14;
    for (int c = BACK5; c <= SPEED; c++) {
        const int w = buttonWidth(static_cast<Control>(c));
        th.rects[static_cast<size_t>(c)] = {x, BUTTON_Y, w, BUTTON_H};
        x += w + 8;
    }
    x = App::screenWidth - 14;
    for (int c = LEAVE; c >= FOLLOW; c--) {
        const int w = buttonWidth(static_cast<Control>(c));
        x -= w;
        th.rects[static_cast<size_t>(c)] = {x, BUTTON_Y, w, BUTTON_H};
        x -= 8;
    }
}

void iconBack(int x, int y)
{
    prompts::art(x - 2, y, {
        "...##...##",
        "..#l#..#l#",
        ".#lg#.#lg#",
        "#lgg##lgg#",
        "#ggg##ggg#",
        ".#gg#.#gg#",
        "..#g#..#g#",
        "...##...##",
    }, GOLD_INKS);
}

void iconForward(int x, int y)
{
    prompts::art(x - 2, y, {
        "##...##...",
        "#l#..#l#..",
        "#lg#.#lg#.",
        "#lgg##lgg#",
        "#ggg##ggg#",
        "#gg#.#gg#.",
        "#g#..#g#..",
        "##...##...",
    }, GOLD_INKS);
}

void iconPlay(int x, int y)
{
    prompts::art(x + 1, y, {
        "##.....",
        "#l##...",
        "#lgg#..",
        "#lggg##",
        "#gggg##",
        "#ggg#..",
        "#g##...",
        "##.....",
    }, GOLD_INKS);
}

void iconPause(int x, int y)
{
    prompts::art(x + 1, y, {
        "###.###",
        "#l#.#l#",
        "#l#.#l#",
        "#g#.#g#",
        "#g#.#g#",
        "#g#.#g#",
        "#g#.#g#",
        "###.###",
    }, GOLD_INKS);
}

void iconCamera(int x, int y, SDL_Color lens)
{
    prompts::art(x, y, {
        ".###....",
        "########",
        "#ww##ww#",
        "#w#ll#w#",
        "#w#lL#w#",
        "#ww##ww#",
        "#wwwwww#",
        "########",
    }, {{'#', BLACK}, {'w', PAPER}, {'l', lens}, {'L', theme::shade(lens, 150)}});
}

void iconEye(int x, int y)
{
    prompts::art(x, y + 1, {
        "..####..",
        ".#wwww#.",
        "#ww##ww#",
        "#w#bB#w#",
        "#ww##ww#",
        ".#wwww#.",
        "..####..",
    }, {{'#', BLACK}, {'w', PAPER}, {'b', {40, 112, 232, 255}}, {'B', WHITE}});
}

void drawIcon(Control c, int x, int y)
{
    const Theater& th = g_theater;
    switch (c) {
        case BACK5: iconBack(x, y); break;
        case FORWARD5: iconForward(x, y); break;
        case PLAY:
            if (th.paused || replay::playbackStatus().finished)
                iconPlay(x, y);
            else
                iconPause(x, y);
            break;
        case SPEED: theme::icon(x, y, theme::Icon::Clock); break;
        case FOLLOW: iconCamera(x, y, th.follow >= 0 ? slotColor(th.follow) : SDL_Color {120, 120, 140, 255}); break;
        case HIDE: iconEye(x, y); break;
        case HELP: theme::icon(x, y, theme::Icon::QuestionBlock); break;
        case LEAVE: theme::modeIcon(x, y, 25); break;    //(a warp pipe: out)
        default: break;
    }
}

// The playhead: a gold knob (20 x 20, in doubled pixels); lighter while it is dragged
void drawPlayhead(int cx, int cy, bool held)
{
    const SDL_Color gold = held ? GOLD_LIGHT : GOLD;
    prompts::art(cx - 10, cy - 10, {
        "...####...",
        ".##llgg##.",
        ".#lllggg#.",
        "#llgggggg#",
        "#lggggggd#",
        "#ggggggdd#",
        "#gggggddd#",
        ".#gggddd#.",
        ".##dddd##.",
        "...####...",
    }, {{'#', BLACK}, {'l', GOLD_LIGHT}, {'g', gold}, {'d', {200, 136, 0, 255}}});
}

// A button's icon, half again as big (24 pixels: x, y its top left)
void drawIconBigger(Control c, int x, int y)
{
    //(room around the 16 pixels: some icons reach past them)
    drawBigger({x - 12, y - 12, 48, 48}, [c] { drawIcon(c, 8, 8); });
}

// Watching the host's replay together, not hosting it: the host's controls are only the host's
bool following()
{
    const rollback::NetGame& net = rollback::NetGame::instance();
    return net.watchingTheater() && !net.isHost();
}

// The controls only the host has, watching together (play, the jumps, the speed)
bool hostsControl(Control c)
{
    return c == BACK5 || c == PLAY || c == FORWARD5 || c == SPEED;
}

void drawButton(Control c, const SDL_Rect& r, bool hover, bool active)
{
    const Theater& th = g_theater;
    //Following the host: its controls grayed out, as the menus' locked fields, "Host" for the button
    const bool locked = following() && hostsControl(c);
    //Like the menus' fields: gray, green when selected (here: under the mouse, or switched on)
    theme::block(r.x, r.y, r.w, r.h, locked ? theme::Tone::Dark : hover ? theme::Tone::Green : active ? theme::Tone::Gold : theme::Tone::Gray);
    //(the icon at the left, the button or key that does it at the right)
    const int iy = r.y + (r.h - 16) / 2;
    if (c == SPEED)
        theme::font().drawCentered(r.x + g_buttonPad + theme::font().getWidth("1/4x") / 2, r.y + (r.h - theme::font().getHeight()) / 2, SPEED_NAMES[th.speed]);
    else
        drawIconBigger(c, r.x + g_buttonPad, r.y + (r.h - BUTTON_ICON) / 2);
    const ControlInfo& info = CONTROLS[static_cast<size_t>(c)];
    if (locked) {
        //(dimmed: every other row darkened, over the icon too)
        for (int y = r.y + 3; y < r.y + r.h - 3; y += 2)
            prompts::fill(r.x + 3, y, r.w - 6, 1, SDL_Color {38, 42, 54, 255});
        //("Host" where it fits beside the icon: the narrow buttons are dimmed only)
        const int iconW = c == SPEED ? theme::font().getWidth("1/4x") : BUTTON_ICON;
        if (r.w - 2 * g_buttonPad >= iconW + 6 + theme::font().getWidth("Host"))
            theme::font().drawRightJustified(r.x + r.w - g_buttonPad, r.y + (r.h - theme::font().getHeight()) / 2, "Host");
        return;
    }
    prompts::drawPrompt(r.x + r.w - g_buttonPad - prompts::promptWidth(info.pad, info.key, ""), iy, info.pad, info.key, "");
}

void drawHelp()
{
    const int w = 580;
    const int h = 376;
    const int x = (App::screenWidth - w) / 2;
    const int y = 46;
    theme::panel(x, y, w, h);
    //(its title: an announcement, like the match's)
    theme::announce(App::screenWidth / 2, y - 26, "Theater", [](int ix, int iy) { theme::clapperboard(ix, iy); });
    const int padX = x + 272;
    const int keyX = x + 394;
    theme::heading(padX - 6, y + 40, 116, prompts::style() == prompts::Style::OriginalXbox ? "Xbox (orig.)" : "Controller");
    theme::heading(keyX - 6, y + 40, 168, "Keyboard");
    struct Row {
        Control icon;
        const char* what;
        std::vector<Pad> pads;
        std::vector<std::string> keys;
    };
    const Row rows[] = {
        {PLAY, "Play / pause", {Pad::A}, {"Space"}},
        {FORWARD5, "Back / forward 5 s", {Pad::LB, Pad::RB}, {"Left", "Right"}},
        {CONTROL_COUNT, "  paused: one frame", {Pad::LB, Pad::RB}, {"Left", "Right"}},
        {CONTROL_COUNT, "Previous / next moment", {Pad::Left, Pad::Right}, {"PgUp", "PgDn"}},
        {BACK5, "Rewind / fast fwd (hold)", {Pad::LT, Pad::RT}, {"Shift", "Left", "Right"}},
        {SPEED, "Slower / faster", {Pad::Down, Pad::Up}, {"Down", "Up"}},
        {FOLLOW, "Follow a player", {Pad::X}, {"F"}},
        {HIDE, "Hide the bar", {Pad::Y}, {"H"}},
        {CONTROL_COUNT, "Screenshot (no bar)", {}, {"F12"}},
        {HELP, "These controls", {Pad::Back}, {"F1"}},
        {LEAVE, "Leave", {Pad::B}, {"Esc"}},
        {CONTROL_COUNT, "Jump in the replay", {Pad::LStick}, {}},
    };
    int ry = y + 64;
    bool odd = false;
    for (const Row& row : rows) {
        if (odd)
            prompts::fill(x + 14, ry - 2, w - 34, 22, theme::scheme().stripe);
        odd = !odd;
        if (row.icon != CONTROL_COUNT)
            drawIcon(row.icon, x + 20, ry + 1);
        else if (row.keys.empty())
            drawPlayhead(x + 28, ry + 9, false);
        theme::font().draw(x + 44, ry + 1, row.what);
        int px = padX;
        for (Pad p : row.pads)
            px += prompts::drawPad(px, ry + 1, p) + 3;
        int kx = keyX;
        for (const std::string& k : row.keys)
            kx += prompts::drawKey(kx, ry + 1, k) + 3;
        if (row.keys.empty()) {
            prompts::drawMouse(keyX, ry + 1, true, false);
            theme::font().draw(keyX + 22, ry + 2, "drag the meter");
        }
        ry += 22;
    }
    theme::font().drawCentered(App::screenWidth / 2, y + h - 32, "A moment: a kill, a point or the end (jumps just before it)");
}

// "Leave the replay?" (a controller's B: a press too many shouldn't end it)
void drawConfirmLeave()
{
    const std::vector<prompts::Prompt> row = {{{Pad::A}, {}, "leave"}, {{Pad::B}, {}, "keep watching"}};
    //(large: read from a couch)
    prompts::setLargeLabels(true);
    const int w = std::max(theme::bigFont().getWidth("Leave the replay?") + 60, prompts::promptsWidth(row, 16) + 48);
    const int h = 86;
    const int x = (App::screenWidth - w) / 2;
    const int y = 150;
    theme::panel(x, y, w, h);
    theme::bigFont().drawCentered(App::screenWidth / 2, y + 16, "Leave the replay?");
    prompts::drawPrompts(App::screenWidth / 2, y + 52, row, 16);
    prompts::setLargeLabels(false);
}

void showUi()
{
    g_theater.uiFrames = UI_SHOW_FRAMES;
}

bool padPressed(prompts::Button b)
{
    return g_theater.pad.buttons[b] && !g_theater.lastPad.buttons[b];
}

} // namespace theater

namespace {
constexpr float FOLLOW_ZOOM = 2.0f;    // how close the view comes to a followed player
constexpr float ZOOM_EASE = 0.12f;     // (a frame's part of the way: the zoom and the view's middle)

// The match's picture zoomed in on the followed player (the theater's own drawing comes after, on top,
// not zoomed): the part around them stretched over the screen
// A player's place as drawn this frame (its tick's when it wasn't noted)
SDL_Point drawnAt(const Theater& th, const CPlayer& player)
{
    const int id = player.getGlobalID();
    if (id >= 0 && id < 4 && th.drawnValid[id])
        return th.drawn[id];
    return {player.leftX(), player.topY()};
}

void zoomOnFollowed(Theater& th)
{
    const CPlayer* followed = nullptr;
    for (const CPlayer* player : g_sim.players)
        if (player->getGlobalID() == th.follow)
            followed = player;
    const float wanted = th.follow >= 0 && followed ? FOLLOW_ZOOM : 1.0f;
    th.zoom += (wanted - th.zoom) * ZOOM_EASE;
    if (std::fabs(th.zoom - wanted) < 0.01f)
        th.zoom = wanted;
    if (followed) {
        const SDL_Point at = drawnAt(th, *followed);
        th.viewX += (at.x + 16 - th.viewX) * ZOOM_EASE * 2;
        th.viewY += (at.y + 16 - th.viewY) * ZOOM_EASE * 2;
    }
    const int w = static_cast<int>(App::screenWidth / th.zoom + 0.5f), h = static_cast<int>(App::screenHeight / th.zoom + 0.5f);
    th.viewArea = {std::clamp(static_cast<int>(th.viewX) - w / 2, 0, App::screenWidth - w),
        std::clamp(static_cast<int>(th.viewY) - h / 2, 0, App::screenHeight - h), w, h};
    if (th.zoom <= 1.0f) {
        th.viewArea = {0, 0, App::screenWidth, App::screenHeight};
        th.zoomCopy.reset();    //(not zoomed: its memory back)
        return;
    }
    //(the part copied first: stretching it in place would draw over what's still to be read)
    SDL_Surface* screenNow = blitdest;
    if (!th.zoomCopy || th.zoomCopy->format != screenNow->format)
        th.zoomCopy = SdlSurfacePtr(SDL_CreateSurface(App::screenWidth, App::screenHeight, screenNow->format));
    if (!th.zoomCopy)
        return;
    SDL_Rect at {0, 0, w, h};
    SDL_BlitSurface(screenNow, &th.viewArea, th.zoomCopy.get(), &at);
    SDL_BlitSurfaceScaled(th.zoomCopy.get(), &at, screenNow, nullptr, SDL_SCALEMODE_NEAREST);
}

// A point of the match where the zoomed view shows it
SDL_Point inView(const Theater& th, int x, int y)
{
    return {(x - th.viewArea.x) * App::screenWidth / th.viewArea.w, (y - th.viewArea.y) * App::screenHeight / th.viewArea.h};
}
} // namespace

void GameplayState::drawReplayOverlay()
{
    if (!replay::playing())
        return;
    Theater& th = g_theater;
    const replay::PlaybackStatus& status = replay::playbackStatus();
    const bool finished = status.finished;
    layout();
    zoomOnFollowed(th);
    //(the scores as they are, over the zoomed picture: not zoomed with it)
    if (th.scoresAfterZoom)
        drawScoreboard(iScoreTextOffset);
    //A screenshot: the match as shown (zoomed, its scores), not the theater's bar and buttons
    if (th.shot) {
        th.shot = false;
        const std::string path = gfx_take_screenshot();
        th.toast = path.empty() ? "The screenshot couldn't be saved" : "Screenshot saved";
        th.toastFrames = 90;
        showUi();
    }

    //The followed player: their name over them, an arrow in their color (where the zoomed view has them)
    if (th.follow >= 0) {
        for (const CPlayer* player : g_sim.players) {
            if (player->getGlobalID() != th.follow)
                continue;
            //(with the screen's shake, like the player under it)
            const SDL_Point drawnHere = drawnAt(th, *player);
            const SDL_Point head = inView(th, drawnHere.x + 16 + x_shake, drawnHere.y + y_shake);
            const int cx = head.x;
            const SDL_Color c = slotColor(th.follow);
            const int ay = std::max(22, head.y - 14);
            prompts::art(cx - 8, ay, {
                "########",
                "#cccccc#",
                ".#cCcc#.",
                "..#cc#..",
                "...##...",
            }, {{'#', BLACK}, {'c', c}, {'C', theme::shade(c, 150)}});
            theme::font().drawCentered(cx - x_shake, std::max(0, ay - 18) - y_shake, followName(th.follow));
        }
    }

    //The theater stays still when the game's screen shakes (a POW block, a thwomp...)
    struct NoShake {
        short x = x_shake;
        short y = y_shake;
        NoShake() { x_shake = y_shake = 0; }
        ~NoShake() { x_shake = x; y_shake = y; }
    } noShake;

    if (!barShown()) {
        //Just a reminder
        const int w = prompts::promptWidth(Pad::Back, "F1", "Replay") + 14;
        theme::strip(App::screenWidth - w - 4, App::screenHeight - 30, w, 28);
        prompts::drawPrompt(App::screenWidth - w + 3, App::screenHeight - 24, Pad::Back, "F1", "Replay");
        if (th.help)
            drawHelp();
        if (th.confirmLeave)
            drawConfirmLeave();
        if (!g_theaterShot.empty()) {
            gfx_save_screenshot(cmd::g_autotest.shotsDir + "/" + g_theaterShot + ".png");
            g_theaterShot.clear();
        }
        return;
    }

    //The dock: a panel along the bottom (its edges off the screen)
    theme::panel(-6, DOCK_Y, App::screenWidth + 12, App::screenHeight - DOCK_Y + 20);

    //The timeline: a line, white as far as the replay is; the score changes
    //are flags in the scoring team's color, the end a checkered flag; the
    //playhead a gold knob
    const int total = std::max(1, status.total);
    const int tick = std::clamp(g_sim.tick, 0, total);
    const int done = TRACK_W * tick / total;
    const std::string now = history::formatDuration(g_sim.tick);
    const std::string end = history::formatDuration(status.total);
    drawBigger({0, TIMELINE_Y, App::screenWidth, TIMELINE_H}, [&] {
        //(in the row's coordinates: two thirds of the screen's)
        const int tx = TRACK_X * 2 / 3;
        const int tw = TRACK_W * 2 / 3;
        const int ty = (TRACK_Y - TIMELINE_Y) * 2 / 3;    //(the line's middle: ty + 8)
        theme::progressLine(tx - 4, ty, tw + 8, static_cast<float>(tick) / static_cast<float>(total));
        //(in a long match the kills would be a fence: then they're small marks, further apart)
        int kills = 0;
        for (const replay::Marker& m : replay::markers())
            kills += m.delta < 0 ? 1 : 0;
        const bool crowded = kills * 10 > tw;
        int lastFlag = -100;
        int lastKill = -100;
        for (const replay::Marker& m : replay::markers()) {
            const int mx = tx + tw * m.tick / total;
            //(one flag in 10 pixels, one kill mark in 8: in some modes the score changes all the time)
            if (m.delta > 0 && mx - lastFlag < 10)
                continue;
            if (m.delta < 0 && mx - lastKill < (crowded ? 6 : 8))
                continue;
            if (m.delta == 0) {
                theme::modeIcon(mx - 3, ty - 18, 13);
            } else if (m.delta > 0) {
                lastFlag = mx;
                theme::flag(mx - 1, ty - 14, teamColor(m.team));
            } else {
                //A kill: an outlined post in the team's color, standing on the line
                lastKill = mx;
                const SDL_Color c = teamColor(m.team);
                if (crowded) {
                    //(a dot on the line)
                    prompts::art(mx - 2, ty + 3, {
                        "##",
                        "##",
                    }, {{'#', c}}, 1);
                    continue;
                }
                prompts::art(mx - 3, ty - 8, {
                    "###",
                    "#l#",
                    "#c#",
                    "#c#",
                    "#c#",
                    "###",
                }, {{'#', {0, 0, 0, 255}}, {'c', c}, {'l', theme::shade(c, 150)}});
            }
        }
        drawPlayhead(tx + tw * tick / total, ty + 8, th.dragging || th.scrubbing);
        //(the times: the status bar's timer)
        //(clear of the playhead, at either end)
        theme::font().draw(tx - 14 - theme::font().getWidth(now), ty, now);
        theme::font().draw(tx + tw + 14, ty, end);
    });
    //(the moment jumped to, or the time while scrubbing: over the playhead)
    if (th.scrubbing)
        theme::tooltip(std::clamp(TRACK_X + done, 60, App::screenWidth - 60), DOCK_Y - 12, history::formatDuration(g_sim.tick));
    else if (th.toastFrames > 0 && !th.toast.empty())
        theme::tooltip(std::clamp(TRACK_X + done, 40 + theme::font().getWidth(th.toast) / 2, App::screenWidth - 40 - theme::font().getWidth(th.toast) / 2),
            th.paused || finished ? DOCK_Y - 50 : DOCK_Y - 12, th.toast);    //(over the paused banner)

    //The buttons, each with its controller button or key
    int hovered = -1;
    for (int c = 0; c < CONTROL_COUNT; c++) {
        const SDL_Rect& r = th.rects[static_cast<size_t>(c)];
        const bool hover = prompts::lastDevice() == prompts::Device::Keyboard && inside(r, th.mouseX, th.mouseY);
        if (hover)
            hovered = c;
        const bool active = (c == FOLLOW && th.follow >= 0) || (c == HELP && th.help);
        drawButton(static_cast<Control>(c), r, hover, active);
    }

    //(the mouse over the timeline: the time there)
    if (prompts::lastDevice() == prompts::Device::Keyboard && th.mouseY >= TRACK_Y - 10 && th.mouseY < TRACK_Y + TRACK_H + 6 &&
            th.mouseX >= TRACK_X && th.mouseX < TRACK_X + TRACK_W)
        theme::tooltip(static_cast<int>(th.mouseX), DOCK_Y - 12, history::formatDuration(tickAt(th.mouseX)));

    //Paused, or the end: a banner over the dock (the mode, the map, when)
    const bool titled = th.paused || finished;
    if (titled) {
        std::string title = (game_values.gamemode ? game_values.gamemode->GetModeName() : std::string("Replay"));
        if (!replay::mapName().empty())
            title += "  -  " + replay::mapName();
        const std::string when = history::formatTime(replay::startTime());
        const char* state = finished ? "The end" : "Paused";
        const int stateW = theme::font().getWidth(state) + 34;
        const int w = stateW + theme::font().getWidth(title) + theme::font().getWidth(when) + 96;
        const int x = (App::screenWidth - w) / 2;
        const int y = DOCK_Y - 46;
        //(a status bar, SMB3's)
        theme::strip(x, y, w, 46);
        theme::block(x + 12, y + 14, stateW, 18, finished ? theme::Tone::Gold : theme::Tone::Red);
        if (finished)
            theme::modeIcon(x + 15, y + 15, 13);
        else
            prompts::art(x + 17, y + 17, {"##.##", "##.##", "##.##", "##.##", "##.##", "##.##"}, {{'#', WHITE}});
        theme::font().draw(x + 36, y + 14, state);
        const int tx = x + 12 + stateW + 12;
        const short modeIndex = game_values.gamemode ? GetModeIconIndexFromMode(game_values.gamemode->gamemode) : -1;
        if (modeIndex >= 0)
            theme::modeIcon(tx, y + 15, modeIndex);
        theme::font().draw(tx + 22, y + 14, title);
        theme::font().drawRightJustified(x + w - 16, y + 14, when);
    }

    //The followed player's buttons
    if (th.follow >= 0) {
        const COutputControl& held = g_sim.playerKeys[static_cast<size_t>(th.follow)];
        const std::array<const CKeyState*, 6> pressed = {&held.game_left, &held.game_right, &held.game_jump, &held.game_down, &held.game_turbo, &held.game_powerup};
        const char* labels[] = {"<", ">", "J", "v", "R", "P"};
        const int panelW = 6 * 18 + 50 + theme::font().getWidth(followName(th.follow));
        const int panelX = App::screenWidth - panelW - 4;
        const int panelY = DOCK_Y - (titled ? 82 : 32);
        theme::strip(panelX, panelY - 2, panelW, 30);
        //(the player, as on the score panels)
        if (rm->spr_player[th.follow][PGFX_STANDING_R])
            rm->spr_player[th.follow][PGFX_STANDING_R].draw(panelX + 6, panelY - 6, {0, 0, 32, 32});
        theme::font().draw(panelX + 42, panelY + 4, followName(th.follow));
        int x = panelX + panelW - 6 * 18 - 4;
        for (int k = 0; k < 6; k++) {
            theme::block(x, panelY + 4, 16, 18, pressed[static_cast<size_t>(k)]->fDown ? slotTone(th.follow) : theme::Tone::Gray);
            theme::font().drawCentered(x + 8, panelY + 4, labels[k]);
            x += 18;
        }
    }

    //The tooltip of the button under the mouse
    if (hovered >= 0) {
        const SDL_Rect& r = th.rects[static_cast<size_t>(hovered)];
        theme::tooltip(r.x + r.w / 2, BUTTON_Y - 2, CONTROLS[static_cast<size_t>(hovered)].label);
    }
    if (status.diverged) {
        const char* warning = "This replay plays differently in this version of the game";
        const int w = theme::font().getWidth(warning) + 16;
        theme::block((App::screenWidth - w) / 2, 4, w, 22, theme::Tone::Red);
        theme::font().drawCentered(App::screenWidth / 2, 7, warning);
    }
    if (th.help)
        drawHelp();
    if (th.confirmLeave)
        drawConfirmLeave();

    if (!g_theaterShot.empty()) {
        gfx_save_screenshot(cmd::g_autotest.shotsDir + "/" + g_theaterShot + ".png");
        g_theaterShot.clear();
    }
}
