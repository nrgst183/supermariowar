#include "GSGameplay.h"

#include "CmdArgs.h"
#include "Game.h"
#include "GlobalConstants.h"
#include "GameMode.h"
#include "GameValues.h"
#include "ResourceManager.h"
#include "gfx.h"
#include "joystick.h"
#include "GSGameplayInternal.h"
#include "rollback/NetGame.h"
#include "rollback/Replay.h"
#include "ui/InputPrompts.h"
#include "ui/MI_MenuPanel.h"

#include <SDL3/SDL_timer.h>

#include <cstdint>
#include <format>
#include <string>
#include <vector>

// CONTROLLERS UNPLUGGED DURING A MATCH
//
// Offline, the match waits: a human player's controller that comes loose (JoystickManager::padMissing)
// stops it, a dialog says whose, and it goes on once each of them has it back and has pressed A or
// Start (so nobody is caught off guard). Online the match can't wait for one machine: it goes on, and
// the player's portrait on the score panels fades to an unplugged controller and back, on every
// machine (NetGame::setLocalPadsMissing tells the others). Offline the portrait does the same.

namespace {

uint8_t g_padWait = 0;    // the players the offline match waits for (unplugged, or not pressed A yet)

bool waitsHere()
{
    return !rollback::NetGame::instance().inMatch() && !replay::playing() && !cmd::g_autotest.enabled &&
        !(game_values.gamemode && game_values.gamemode->gameover);
}

// An unplugged controller (16 x 16, drawn doubled over a 32 x 32 portrait): a controller struck through
const std::vector<const char*>& unpluggedArt()
{
    static const std::vector<const char*> ART = {
        ".kkkkkkkkkkkkkk.",
        "kbbbbbbbbbbbbbbk",
        "kbbbbbbwwbbbrrbk",
        "kbbbbbbwwbbrrbbk",
        "kbbbbbbwwbrrbbbk",
        "kbbwwwwwwrrwwbbk",
        "kbwwgwwwrrwgwwbk",
        "kbwgggwrrwgwgwbk",
        "kbwwgwrrwwwgwwbk",
        "kbwwwrrwwwwwwwbk",
        "kbwwrrbbbbwwwwbk",
        "kbbrrbbbbbbwwbbk",
        "kbrrbbbbbbbbbbbk",
        "krrbbbbbbbbbbbbk",
        "kbbbbbbbbbbbbbbk",
        ".kkkkkkkkkkkkkk.",
    };
    return ART;
}

const std::vector<prompts::Ink>& unpluggedInks()
{
    static const std::vector<prompts::Ink> INKS = {
        {'k', {0, 0, 0, 255}},
        {'b', {24, 32, 64, 255}},
        {'w', {248, 248, 248, 255}},
        {'g', {120, 120, 136, 255}},
        {'r', {248, 56, 32, 255}},
    };
    return INKS;
}

} // namespace

void resetPadWatch()
{
    g_padWait = 0;
    JoystickManager::instance().watchPads();
}

bool padWaiting()
{
    return g_padWait != 0;
}

bool updatePadWait()
{
    if (!waitsHere()) {
        g_padWait = 0;
        return false;
    }

    //(not while the match fades in or out: the fade only moves on with the match, and the frozen match
    //under the dialog would stay dark; the wait begins once the picture is clear)
    if (!g_padWait && game_values.screenfade > 0)
        return false;

    JoystickManager& pads = JoystickManager::instance();
    const uint8_t before = g_padWait;
    for (short p = 0; p < MAX_PLAYERS; p++) {
        const uint8_t bit = static_cast<uint8_t>(1u << p);
        if (game_values.playercontrol[p] != ControlHuman) {
            g_padWait &= static_cast<uint8_t>(~bit);
            continue;
        }
        if (pads.padMissing(p)) {
            g_padWait |= bit;
            continue;
        }
        //(back: the player says they're ready)
        const COutputControl& keys = game_values.playerInput.outputControls[p];
        if ((g_padWait & bit) && (keys.menu_select.fPressed || keys.game_start.fPressed || keys.game_jump.fPressed))
            g_padWait &= static_cast<uint8_t>(~bit);
    }

    if (g_padWait && !before) {
        if (rm->sfx_flyingsound.isPlaying())
            rm->sfx_flyingsound.stop();
        ifSoundOnPlay(rm->sfx_pause);
    } else if (!g_padWait && before) {
        //(the button that said so doesn't also jump)
        game_values.playerInput.ResetKeys();
        ifSoundOnPlay(rm->sfx_pause);
    }
    return g_padWait != 0;
}

void drawPadWaitDialog()
{
    int lines = 0;
    for (short p = 0; p < MAX_PLAYERS; p++)
        lines += (g_padWait >> p) & 1;
    const int h = 72 + 22 * lines;
    menupanel::dialogBox(150, 172, 340, h);
    rm->menu_font_large.drawCentered(App::screenWidth / 2, 190, "Controller unplugged");

    int y = 226;
    for (short p = 0; p < MAX_PLAYERS; p++) {
        if (!((g_padWait >> p) & 1))
            continue;
        std::string line;
        if (JoystickManager::instance().padMissing(p)) {
            line = std::format("Player {}", p + 1);
        } else {
            line = std::format("Player {}: press A or Start", p + 1);
        }
        rm->menu_font_small.drawCentered(App::screenWidth / 2, y, line.c_str());
        y += 22;
    }
}

void drawPadMissing(short slot, int x, int y)
{
    bool missing = false;
    rollback::NetGame& net = rollback::NetGame::instance();
    if (net.inMatch())
        missing = net.padsMissing() & (1u << slot);
    else if (!replay::playing() && game_values.playercontrol[slot] == ControlHuman)
        missing = JoystickManager::instance().padMissing(slot);
    if (!missing)
        return;

    //Over 2.4 seconds: fades in, stays, fades out, the portrait shows a while
    const float t = static_cast<float>(SDL_GetTicks() % 2400) / 2400.0f;
    float a;
    if (t < 0.2f)
        a = t / 0.2f;
    else if (t < 0.6f)
        a = 1.0f;
    else if (t < 0.8f)
        a = 1.0f - (t - 0.6f) / 0.2f;
    else
        a = 0.0f;
    const auto alpha = static_cast<Uint8>(a * 255.0f + 0.5f);
    if (alpha)
        prompts::art(x + x_shake, y + y_shake, unpluggedArt(), unpluggedInks(), 2, alpha);
}
