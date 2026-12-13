// THE THEATER: watching a replay (rollback/Replay.h)
//
// Like a film viewer: play and pause, slower and faster, skip back and
// forward, step frame by frame, rewind and fast forward, jump anywhere on the
// timeline (its markers are the score changes and the end of the match), and
// follow one player (their name over them, and the buttons they hold).
//
// Everything works with a controller (any connected one), the keyboard or the
// mouse; the bar's buttons show the controller button or the key that does
// the same (whichever was used last, see ui/InputPrompts.h). The look is the
// game's and SMB3's (ui/SmwTheme.h): the dock is a status bar, the timeline a line in its colors.
//
//                       controller        keyboard      mouse
//   play / pause        A (or Start)      Space         the play button
//   back / forward 5 s  LB / RB           Left / Right  the arrow buttons
//     (paused: 1 frame)  (d-pad < >)
//   rewind / fast fwd   LT / RT (hold)    Shift+Left / Shift+Right (hold)
//   speed               d-pad up / down   Up / Down     the clock button (right click: slower)
//   follow a player     X                 F             the camera button  (the view zooms in on them)
//   hide the bar        Y                 H             the eye button
//   screenshot          -                 F12, Insert   (the picture without the bar: in "screenshots";
//                                                          on the Xbox, Cerbios's own takes them)
//   the controls        Back              F1            the ? block
//   leave               B                 Escape        the pipe
//   jump                                  Home / End    click / drag on the timeline
//
// The bar hides itself while the replay plays; any input shows it again.

#include "GSGameplay.h"

#include "CmdArgs.h"
#include "GameValues.h"
#include "GSGameplayInternal.h"
#include "GSMenu.h"
#include "SimulationState.h"
#include "rollback/NetGame.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "GameplayTheaterInternal.h"

using namespace theater;

namespace theater {

Theater g_theater;

// Every jump: the smooth motion starts again from the next tick
void seekTo(int tick)
{
    g_theater.smoothTick = -1;
    replay::seek(tick);
}
std::string g_theaterShot;    // --at-role theater: a screenshot of this frame

// The colors of the players' color ids (red, green, yellow, blue)
SDL_Color slotColor(int slot)
{
    static const SDL_Color colors[] = {{232, 56, 40, 255}, {40, 184, 56, 255}, {248, 200, 24, 255}, {48, 112, 232, 255}};
    const short id = slot >= 0 && slot < 4 ? game_values.colorids[slot] : 0;
    return colors[std::clamp<int>(id, 0, 3)];
}

SDL_Color teamColor(int team)
{
    if (team >= 0 && team < 4 && game_values.teamcounts[team] > 0)
        return slotColor(game_values.teamids[team][0]);
    return WHITE;
}

// The theme's tone nearest to a player's color
theme::Tone slotTone(int slot)
{
    const short id = slot >= 0 && slot < 4 ? game_values.colorids[slot] : 0;
    static const theme::Tone tones[] = {theme::Tone::Red, theme::Tone::Green, theme::Tone::Gold, theme::Tone::Blue};
    return tones[std::clamp<int>(id, 0, 3)];
}

int tickAt(float mouseX)
{
    const int total = replay::playbackStatus().total;
    const float f = std::clamp((mouseX - TRACK_X) / static_cast<float>(TRACK_W), 0.0f, 1.0f);
    return static_cast<int>(std::lround(f * total));
}

std::string followName(int slot)
{
    const std::string& name = replay::playerName(slot);
    return name.empty() ? "Player " + std::to_string(slot + 1) : name;
}

// The next slot with a player (after `slot`), or -1 after the last
int nextFollow(int slot)
{
    for (int k = slot + 1; k < 4; k++) {
        if (game_values.playercontrol[k] != ControlNone)
            return k;
    }
    return -1;
}

std::string teamName(int team)
{
    static const char* colors[] = {"Red", "Green", "Yellow", "Blue"};
    if (team < 0 || team >= 4 || game_values.teamcounts[team] <= 0)
        return "Team " + std::to_string(team + 1);
    if (game_values.teamcounts[team] == 1)
        return followName(game_values.teamids[team][0]);
    const short id = game_values.colorids[game_values.teamids[team][0]];
    return std::string(colors[std::clamp<int>(id, 0, 3)]) + " team";
}

std::string momentLabel(const replay::Marker& m)
{
    if (m.delta == 0)
        return "The match is decided";
    if (m.delta < 0)
        return "A kill: " + teamName(m.team);
    return teamName(m.team) + (m.delta == 1 ? " scores" : " scores " + std::to_string(m.delta));
}

void jumpToMoment(int direction)
{
    Theater& th = g_theater;
    const int now = g_sim.tick;
    const int total = replay::playbackStatus().total;
    //(one in 1 second: some modes score all the time)
    std::vector<const replay::Marker*> moments;
    for (const replay::Marker& m : replay::markers()) {
        if (moments.empty() || m.tick - moments.back()->tick >= 62)
            moments.push_back(&m);
    }
    const replay::Marker* chosen = nullptr;
    if (direction > 0) {
        for (const replay::Marker* m : moments) {
            if (std::max(0, m->tick - MOMENT_LEAD) > now + 5) {
                chosen = m;
                break;
            }
        }
    } else {
        for (auto it = moments.rbegin(); it != moments.rend(); ++it) {
            //(just after jumping to one: the one before it)
            if (std::max(0, (*it)->tick - MOMENT_LEAD) < now - 40) {
                chosen = *it;
                break;
            }
        }
    }
    if (chosen) {
        seekTo(std::max(0, chosen->tick - MOMENT_LEAD));
        th.toast = momentLabel(*chosen);
    } else {
        seekTo(direction > 0 ? total : 0);
        th.toast = direction > 0 ? "The end" : "The start";
    }
    th.toastFrames = 75;
}

} // namespace theater

// Whether the theater zooms this frame: then the match's scoreboard is drawn after the zoom (not
// zoomed with the match), not with the match
bool GameplayState::theaterDrawsScores()
{
    Theater& th = g_theater;
    th.scoresAfterZoom = replay::playing() && (th.follow >= 0 || th.zoom > 1.0f);
    return th.scoresAfterZoom;
}

void GameplayState::resetTheater()
{
    g_theater = Theater();
    if (replay::playing())
        g_theater.pads.open();
}

void GameplayState::theaterEvent(const SDL_Event& event)
{
    Theater& th = g_theater;
    prompts::note(event);
    switch (event.type) {
        case SDL_EVENT_KEY_DOWN: {
            showUi();
            const SDL_Keycode key = event.key.key;
            const bool shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
            if (key == SDLK_SPACE || key == SDLK_K)
                th.playPause = true;
            else if ((key == SDLK_LEFT || key == SDLK_J) && !shift)
                th.skip = -1;
            else if ((key == SDLK_RIGHT || key == SDLK_L) && !shift)
                th.skip = 1;
            else if (key == SDLK_UP)
                th.speedChange = 1;
            else if (key == SDLK_DOWN)
                th.speedChange = -1;
            else if (key == SDLK_F)
                th.followNext = true;
            else if (key == SDLK_H)
                th.toggleHide = true;
            else if (key == SDLK_F12 || key == SDLK_INSERT)
                th.shot = true;
            else if (key == SDLK_F1 || key == SDLK_SLASH)
                th.toggleHelp = true;
            else if (key == SDLK_ESCAPE || key == SDLK_BACKSPACE)
                th.leave = true;
            else if (key == SDLK_PAGEUP || key == SDLK_COMMA)
                th.moment = -1;
            else if (key == SDLK_PAGEDOWN || key == SDLK_PERIOD)
                th.moment = 1;
            else if (key == SDLK_HOME) {
                if (!following())
                    seekTo(0);
            } else if (key == SDLK_END) {
                if (!following())
                    seekTo(replay::playbackStatus().total);
            }
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            showUi();
            const float x = event.button.x;
            const float y = event.button.y;
            if (th.help) {
                th.toggleHelp = true;
                break;
            }
            if (!barShown())
                break;
            if (event.button.button == SDL_BUTTON_LEFT && !following() && y >= TRACK_Y - 10 && y < TRACK_Y + TRACK_H + 6 && x >= TRACK_X - 8 &&
                    x < TRACK_X + TRACK_W + 8) {
                th.dragging = true;
                seekTo(tickAt(x));
                lastUpdateTicked = false;
                break;
            }
            for (int c = 0; c < CONTROL_COUNT; c++) {
                if (!inside(th.rects[static_cast<size_t>(c)], x, y))
                    continue;
                const bool right = event.button.button == SDL_BUTTON_RIGHT;
                switch (c) {
                    case BACK5: th.skip = -1; break;
                    case PLAY: th.playPause = true; break;
                    case FORWARD5: th.skip = 1; break;
                    case SPEED: th.speedChange = right ? -1 : 1; break;
                    case FOLLOW: th.followNext = true; break;
                    case HIDE: th.toggleHide = true; break;
                    case HELP: th.toggleHelp = true; break;
                    case LEAVE: th.leave = true; break;
                    default: break;
                }
            }
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            th.mouseX = event.motion.x;
            th.mouseY = event.motion.y;
            if (th.dragging && (event.motion.state & SDL_BUTTON_LMASK)) {
                seekTo(tickAt(event.motion.x));
                lastUpdateTicked = false;
            }
            showUi();
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            th.dragging = false;
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
        case SDL_EVENT_JOYSTICK_ADDED:
        case SDL_EVENT_JOYSTICK_REMOVED:
            th.pads.open();
            break;
        default:
            break;
    }
}

namespace {

// The controller's buttons this frame, as the same requests as the keys and the mouse (in the leave
// dialog: A leaves, B stays). True: the dialog said leave
bool readController(Theater& th)
{
    th.lastPad = th.pad;
    th.pad = th.pads.any() ? th.pads.merged() : prompts::PadState();
    bool controller = false;
    for (int b = 0; b < prompts::BUTTON_COUNT; b++)
        controller = controller || padPressed(static_cast<prompts::Button>(b));
    if (controller || th.pad.lt > 0.3f || th.pad.rt > 0.3f) {
        prompts::setLastDevice(prompts::Device::Controller);
        showUi();
    }
    if (th.confirmLeave) {
        //"Leave the replay?": A leaves, B (or Back) stays
        if (padPressed(prompts::A) || padPressed(prompts::START))
            th.leave = true;
        else if (padPressed(prompts::B) || padPressed(prompts::BACK))
            th.confirmLeave = false;
        th.playPause = th.followNext = th.toggleHide = th.toggleHelp = false;
        th.skip = th.speedChange = th.moment = 0;
        return th.leave;
    }
    if (padPressed(prompts::A) || padPressed(prompts::START))
        th.playPause = true;
    //(B asks first, unless the replay is over or the help is open)
    if (padPressed(prompts::B)) {
        if (th.help || replay::playbackStatus().finished)
            th.leave = true;
        else
            th.confirmLeave = true;
    }
    if (padPressed(prompts::X))
        th.followNext = true;
    if (padPressed(prompts::Y))
        th.toggleHide = true;
    if (padPressed(prompts::BACK))
        th.toggleHelp = true;
    if (padPressed(prompts::UP))
        th.speedChange = 1;
    if (padPressed(prompts::DOWN))
        th.speedChange = -1;
    return false;
}

// The help and leaving: the help's button closes it (and so do B and Escape: they don't leave then).
// True: leave
bool settleLeave(Theater& th)
{
    if (th.confirmLeave && th.leave && !padPressed(prompts::A) && !padPressed(prompts::START)) {
        th.leave = false;
        th.confirmLeave = false;
    }
    if (th.help && th.leave) {
        th.leave = false;
        th.toggleHelp = true;
    }
    if (th.toggleHelp)
        th.help = !th.help;
    return th.leave;
}

// --net-theater: the host's part of the test: pause, play on at 4x, a jump, 1x, 1/2x, then leave.
// True: leave
bool netTheaterScript(Theater& th)
{
    if (cmd::g_net.theater.empty() || !rollback::NetGame::instance().hostingTheater())
        return false;
    static int script = 0;
    ++script;
    if (script == 180) th.playPause = true;                       //pause
    if (script == 300) { th.playPause = true; th.speed = 4; }    //play on, 4x
    if (script == 420) seekTo(2500);                               //a jump
    if (script == 480) th.speed = 2;                               //1x
    if (script == 600) th.speed = 1;                               //1/2x
    if (script == 720) th.leave = true;                            //leave: everyone back
    return th.leave;
}

// Play / pause, the speed, whom to follow, the bar hidden or not
void applyRequests(Theater& th, const replay::PlaybackStatus& status)
{
    if (th.playPause) {
        if (status.finished) {
            seekTo(0);    //(from the start again)
            th.paused = false;
        } else {
            th.paused = !th.paused;
        }
    }
    if (th.speedChange) {
        th.speed = std::clamp(th.speed + th.speedChange, 0, static_cast<int>(SPEEDS.size()) - 1);
        th.carry = 0;
    }
    if (th.followNext)
        th.follow = nextFollow(th.follow);
    if (th.toggleHide)
        th.hidden = !th.hidden;
}

// A held button: true on its first frame, then repeating after a while
bool repeatHeld(int& held, bool down)
{
    if (!down) {
        held = 0;
        return false;
    }
    ++held;
    return held == 1 || (held > 18 && held % 5 == 0);
}

// How far LT / RT (or Shift+Left / Shift+Right) are held: rewinding and fast forwarding
struct Winding {
    float rewind = 0.0f;
    float fastForward = 0.0f;
};

// The jumps: back / forward, the moments, scrubbing with the stick, rewinding (following the host:
// none of our own)
Winding seekControls(Theater& th, bool follower)
{
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const bool shift = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
    const bool asking = th.confirmLeave || follower;

    //Back / forward: LB / RB, the d-pad, the arrow keys (held: repeats)
    const bool back = repeatHeld(th.holdBack, !asking && th.pad.buttons[prompts::LB]) || th.skip < 0;
    const bool forward = repeatHeld(th.holdForward, !asking && th.pad.buttons[prompts::RB]) || th.skip > 0;
    if (back || forward) {
        const int amount = th.paused ? 1 : SKIP_TICKS;
        seekTo(g_sim.tick + (forward ? amount : -amount));
        showUi();
    }

    //The moments: the d-pad's left / right (held: repeats), PgUp / PgDn
    const bool prevMoment = repeatHeld(th.holdPrev, !asking && th.pad.buttons[prompts::LEFT]) || th.moment < 0;
    const bool nextMoment = repeatHeld(th.holdNext, !asking && th.pad.buttons[prompts::RIGHT]) || th.moment > 0;
    if (prevMoment || nextMoment) {
        jumpToMoment(nextMoment ? 1 : -1);
        showUi();
    }

    //Scrubbing: the left stick moves the playhead (across the whole match in about 2 seconds, pushed all the way)
    th.scrubbing = false;
    if (!asking && std::fabs(th.pad.lx) > 0.0f) {
        const int total = std::max(1, replay::playbackStatus().total);
        const float push = th.pad.lx * std::fabs(th.pad.lx);
        const int step = static_cast<int>(std::lround(push * std::max(4.0f, total / 120.0f)));
        if (step != 0)
            seekTo(std::clamp(g_sim.tick + step, 0, total));
        th.scrubbing = true;
        showUi();
    }

    //Rewind (LT, Shift+Left held): backwards, faster the further it's pressed
    Winding w;
    if (!follower) {
        w.rewind = std::max(th.pad.lt, shift && keys[SDL_SCANCODE_LEFT] ? 1.0f : 0.0f);
        w.fastForward = std::max(th.pad.rt, shift && keys[SDL_SCANCODE_RIGHT] ? 1.0f : 0.0f);
    }
    if (w.rewind > 0.05f) {
        seekTo(g_sim.tick - static_cast<int>(2 + 6 * w.rewind));
        showUi();
    }
    return w;
}

// Following the host: its pause and speed, and its place (a jump there when we're more than a fifth
// of a second off: it jumped, or we fell behind)
void followHost(Theater& th, rollback::NetGame& net, const replay::PlaybackStatus& status)
{
    int hostTick = 0, hostSpeed = NORMAL_SPEED;
    bool hostPaused = false;
    if (!net.theaterHostPlace(hostTick, hostPaused, hostSpeed)) {
        th.paused = true;    //(waiting for the host's word)
        return;
    }
    th.paused = hostPaused;
    th.speed = std::clamp(hostSpeed, 0, static_cast<int>(SPEEDS.size()) - 1);
    hostTick = std::clamp(hostTick, 0, std::max(0, status.total));
    //(paused: exactly the host's frame; playing: within a fifth of a second)
    if (hostPaused ? g_sim.tick != hostTick : std::abs(g_sim.tick - hostTick) > 12)
        seekTo(hostTick);
}

// The replay's ticks for this frame, at its speed (fast forward: faster). True: one or more ran
bool play(Theater& th, const replay::PlaybackStatus& status, const Winding& w)
{
    th.speedNow = 0;
    if (th.paused || status.finished || w.rewind > 0.05f || th.scrubbing)
        return false;
    const float base = SPEEDS[static_cast<size_t>(th.speed)];
    const float speed = w.fastForward > 0.05f ? std::max(base, 2.0f + 6.0f * w.fastForward) : base;
    th.speedNow = speed;
    th.carry += speed;
    int ticks = static_cast<int>(th.carry);
    th.carry -= static_cast<float>(ticks);
    bool ticked = false;
    while (ticks-- > 0) {
        if (!replay::step())
            break;
        ticked = true;
        th.smoothTick = g_sim.tick;
        //A fade to the end of the match: the transition comes first
        if (game_values.screenfade == 255)
            break;
    }
    return ticked;
}

// The test scripts (--autotest): the theater's screenshots, random seeks, the "everything" run's
// history stage. True: leave
bool testScripts(Theater& th, const replay::PlaybackStatus& status)
{
    if (!cmd::g_autotest.enabled)
        return false;

    //--at-role theater (screenshots): the middle of the match, follow, pause, the help, jump near the end
    if (cmd::g_autotest.kind == cmd::AutoTestArgs::Kind::Shots && cmd::g_autotest.shotsRole == "theater") {
        static int demo = 0;
        ++demo;
        if (demo == 10) { seekTo(status.total * 2 / 5); showUi(); }
        if (demo == 55)
            showUi();
        if (demo == 70) { th.follow = nextFollow(-1); showUi(); }
        if (demo == 96)
            th.shot = true;    //(the screenshot button: the picture saved without the bar)
        if (demo == 108) { prompts::setLastDevice(prompts::Device::Controller); jumpToMoment(1); showUi(); }
        if (demo == 172) { th.confirmLeave = true; prompts::setLastDevice(prompts::Device::Controller); }
        if (demo == 177) { th.confirmLeave = false; prompts::setLastDevice(prompts::Device::Keyboard); }
        if (demo == 140) { th.paused = true; prompts::setLastDevice(prompts::Device::Controller); }
        if (demo == 155) th.help = true;
        if (demo == 165) { th.help = false; prompts::setLastDevice(prompts::Device::Keyboard); }
        if (demo == 180) { seekTo(status.total - 90); th.paused = false; th.speed = 3; showUi(); }
        g_theaterShot = demo == 60 ? "t0_playing" : demo == 100 ? "t1_playing_following" : demo == 114 ? "t1b_next_moment" : demo == 150 ? "t2_paused_controller" :
                        demo == 160 ? "t4_help" : demo == 170 ? "t5_paused_keyboard" : demo == 175 ? "t6_leave_asks" : "";
    }

    //--at-replay-seeks N: a random jump every N frames (the checksums after it must match)
    if (cmd::g_autotest.replaySeeks > 0 && !replay::playbackStatus().finished) {
        static uint32_t rng = 12345;
        static int frames = 0;
        static int seeks = 0;
        if (++frames % cmd::g_autotest.replaySeeks == 0 && seeks < 40) {
            rng = rng * 1664525u + 1013904223u;
            const int target = static_cast<int>((rng >> 8) % static_cast<uint32_t>(std::max(1, replay::playbackStatus().total)));
            printf("replay: seek from %d to %d\n", g_sim.tick, target);
            seekTo(target);
            seeks++;
        }
    }

    //--at-match everything, its history stage: the speeds and seeks, then back to the history
    if (cmd::g_autotest.everything && cmd::g_autotest.kind == cmd::AutoTestArgs::Kind::History) {
        static int frames = 0;
        static uint32_t rng = 777;
        //(each replay from its start: one that ended by itself left its count behind, and the next was cut short)
        static int playback = -1;
        if (playback != replay::playbacksStarted()) {
            playback = replay::playbacksStarted();
            frames = 0;
        }
        ++frames;
        if (frames % 90 == 0)
            th.speedChange = (frames / 90) % 3 == 0 ? -1 : 1;
        if (frames % 140 == 0) {
            rng = rng * 1664525u + 1013904223u;
            seekTo(static_cast<int>((rng >> 8) % static_cast<uint32_t>(std::max(1, replay::playbackStatus().total))));
        }
        if (frames >= cmd::g_autotest.frames) {
            frames = 0;
            ++g_autoTestMatchesDone;
            return true;
        }
    }
    return false;
}

// This frame's requests used up; the toast and the bar count down
void endFrame(Theater& th)
{
    th.playPause = false;
    th.moment = 0;
    if (th.toastFrames > 0)
        th.toastFrames--;
    th.skip = 0;
    th.speedChange = 0;
    th.followNext = false;
    th.toggleHide = false;
    th.toggleHelp = false;
    if (th.uiFrames > 0 && !th.paused)
        th.uiFrames--;
}

} // namespace

void GameplayState::updateReplay()
{
    lastUpdateTicked = false;
    Theater& th = g_theater;
    handleInput();    //(the keyboard and mouse: theaterEvent)
    if (game_values.appstate == AppState::Quit)
        return;
    //(the game's pause and exit dialogs aren't used here)
    game_values.flags.pausegame = false;
    game_values.flags.exitinggame = false;
    if (updateMatchTransition())
        return;

    if (readController(th) || settleLeave(th) || netTheaterScript(th)) {
        leaveReplay();
        return;
    }

    //Watching the host's replay together (NetGame's THEATER): the host plays, pauses, jumps and sets
    //the speed; following, ours do nothing of that (the camera, the help and leaving are ours). The
    //host left it: back to the lobby
    rollback::NetGame& net = rollback::NetGame::instance();
    const bool follower = net.watchingTheater() && !net.isHost();
    if (follower) {
        if (net.takeTheaterStopped()) {
            leaveReplay();
            return;
        }
        th.playPause = false;
        th.speedChange = 0;
        th.skip = 0;
        th.moment = 0;
    }

    const replay::PlaybackStatus& status = replay::playbackStatus();
    applyRequests(th, status);
    const Winding winding = seekControls(th, follower);
    if (follower)
        followHost(th, net, status);
    lastUpdateTicked = play(th, status, winding);

    //Hosting it: where we are, for the others
    if (net.hostingTheater())
        net.theaterPlace(g_sim.tick, th.paused || status.finished, th.speed);

    //The song recorded for this moment (after playing on, or a jump)
    replay::syncMusic();

    if (testScripts(th, status)) {
        leaveReplay();
        return;
    }
    endFrame(th);

    //The end: the theater stays (seek back, or leave); --autotest --replay leaves
    if (replay::playbackStatus().finished) {
        th.paused = true;
        if (cmd::g_autotest.enabled && cmd::g_autotest.shotsRole == "theater" && th.endFrames == 5)
            g_theaterShot = "t3_end";
        if (cmd::g_autotest.enabled && ++th.endFrames > 10) {
            leaveReplay();
            return;
        }
    }
    playMusic();
}

// Smooth motion in the theater, at every speed: how far between the previous
// tick and the latest one to draw. At 1/4x a tick comes every 4th update, so
// the way there is the fraction of a tick played since (carry), plus the time
// since the update at this speed; and as at full speed it doesn't depend on
// the frame rate. False: draw the latest tick as it is (paused, just jumped).
void GameplayState::theaterNoteDrawn()
{
    Theater& th = g_theater;
    for (bool& valid : th.drawnValid)
        valid = false;
    if (!replay::playing())
        return;
    for (const CPlayer* player : g_sim.players) {
        const int id = player ? player->getGlobalID() : -1;
        if (id < 0 || id >= 4)
            continue;
        th.drawn[id] = {player->leftX(), player->topY()};
        th.drawnValid[id] = true;
    }
}

bool GameplayState::theaterAlpha(float& alpha) const
{
    const Theater& th = g_theater;
    if (th.smoothTick != g_sim.tick || th.speedNow <= 0)
        return false;
    alpha = std::clamp(th.carry + alpha * std::min(th.speedNow, 1.0f), 0.0f, 1.0f);
    return alpha < 1.0f;
}

void GameplayState::leaveReplay()
{
    CleanUp();
    g_theater.pads.close();
    g_theater = Theater();
    game_values.flags.exitinggame = false;
    game_values.flags.pausegame = false;
    game_values.appstate = AppState::Menu;
    game_values.screenfadespeed = -8;
    GameStateManager::instance().changeStateTo(&MenuState::instance());
}
