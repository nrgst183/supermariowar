#include "GSGameplay.h"

#include "Platform.h"
#include "CmdArgs.h"
#include "GameValues.h"
#include "ResourceManager.h"
#include "SimulationState.h"
#include "gfx.h"
#include "rollback/NetGame.h"
#include "gamemodes/Tag.h"
#include "ui/InputPrompts.h"
#include "ui/MI_MenuPanel.h"

#include <format>
#include <string>
#include <algorithm>
#include <cmath>
#include <cassert>
#include <cstring>

#include "GSGameplayInternal.h"

void drawExitPauseDialog()
{
    //(the dialog stays still: an online match goes on, shaking, behind it)
    const short shakeX = x_shake;
    const short shakeY = y_shake;
    x_shake = 0;
    y_shake = 0;
    struct Restore {
        short x, y;
        ~Restore() { x_shake = x; y_shake = y; }
    } restore {shakeX, shakeY};

    const bool pausedByHost = rollback::NetGame::instance().inMatch() && !rollback::NetGame::instance().isHost();
    if (game_values.flags.pausegame && matchedit::allowed() && !pausedByHost) {
        //(the Map Maker: its own pause menu)
        matchedit::drawPauseMenu();
    } else if (game_values.flags.pausegame && pausedByHost) {
        //(online, paused by the host: everyone stands still until the host goes on)
        rollback::NetGame& net = rollback::NetGame::instance();
        menupanel::dialogBox(170, 172, 300, 128);
        rm->menu_font_large.drawCentered(App::screenWidth / 2, 194, "Paused");
        const std::string host = net.lobby() ? net.lobby()->peer(0).name : std::string();
        rm->menu_font_small.drawCentered(App::screenWidth / 2, 232, (host.empty() ? std::string("by the host") : "by " + host).c_str());
        rm->menu_font_small.drawCentered(App::screenWidth / 2, 256, "The host resumes the match");
    } else if (game_values.flags.pausegame) {
        const bool mapMaker = false;
        menupanel::dialogBox(mapMaker ? 130 : 190, 172, mapMaker ? 380 : 260, mapMaker ? 196 : 128);
        rm->menu_font_large.drawCentered(App::screenWidth/2, 194, "Pause");

        short iMode = GetModeIconIndexFromMode(game_values.gamemode->gamemode);

        rm->menu_mode_large.draw(304, 224, {iMode << 5, 0, 32, 32});

        std::string szGoal = game_values.gamemode->GetGoalName() + ": ";

        if (game_values.gamemode->goal == -1)
            szGoal += "Unlimited";
        else
            szGoal += std::to_string(game_values.gamemode->goal);

        if (mapMaker)
            matchedit::drawPauseRights(264, true);
        else
            rm->menu_font_large.drawCentered(App::screenWidth/2, 264, szGoal.c_str());
    }

    if (padWaiting() && !game_values.flags.pausegame && !game_values.flags.exitinggame)
        drawPadWaitDialog();

    if (game_values.flags.exitinggame) {
        menupanel::dialogBox(170, 172, 300, 128);
        if (rollback::NetGame::instance().inMatch() && rollback::NetGame::instance().isHost()) {
            //The host: the match ends for everyone, all back to the lobby's team and character selection
            rm->menu_font_large.drawCentered(App::screenWidth / 2, 192, "End the match?");
            rm->menu_font_small.drawCentered(App::screenWidth / 2, 222, "Everyone goes back to the lobby");
        } else if (rollback::NetGame::instance().inMatch()) {
            //Leaving disconnects us from the others: the match ends for everyone
            rm->menu_font_large.drawCentered(App::screenWidth / 2, 192, "Leave the match?");
            rm->menu_font_small.drawCentered(App::screenWidth / 2, 222, "It ends for everyone");
        } else {
            rm->menu_font_large.drawCentered(App::screenWidth * 0.5f, App::screenHeight*0.46f - (rm->menu_font_large.getHeight() >> 1), "Quit the match?");
        }

        menupanel::dialogChoice(App::screenWidth / 2, 252, "Yes", "No", game_values.flags.exityes);
    }
}

// ---- The online panel (the pause button online: the match can't wait, so it goes on behind it)

namespace {
bool s_onlinePanel = false;
int s_onlineRow = 0;
bool s_pendingPanelShot = false;    // the Map Maker's host: 0 Run-Ahead, 1 the players' rights, 2 Save

// The run-ahead setting, left/right: Auto (-1), Off (0), then 1 to RUN_AHEAD_MAX frames
void changeRunAhead(int direction)
{
    game_values.runahead = static_cast<short>(std::clamp(game_values.runahead + direction, -1, RUN_AHEAD_MAX));
}

std::string framesText(int frames)
{
    return frames == 1 ? "1 frame" : std::to_string(frames) + " frames";
}
} // namespace

bool onlinePanelOpen()
{
    //(auto-play: open by --at-online-panel, for its screenshots)
    if (cmd::g_autotest.enabled && cmd::g_autotest.onlinePanel && rollback::NetGame::instance().inMatch())
        s_onlinePanel = true;
    return s_onlinePanel;
}

void closeOnlinePanel()
{
    if (s_onlinePanel)
        game_values.WriteConfig();    //(the run-ahead chosen: next time too)
    s_onlinePanel = false;
    if (matchedit::allowed())
        matchedit::setPanelRow(-1);    //(Clear map's "press again": gone with the panel)
}

void drawOnlinePanel()
{
    rollback::NetGame& net = rollback::NetGame::instance();
    //(a desync, panel or not: the games on the machines differ from that frame on)
    if (net.inMatch() && net.desyncFrame() >= 0) {
        const std::string text = "Out of sync with player " + std::to_string(net.desyncPeer() + 1) + "'s machine since frame "
            + std::to_string(net.desyncFrame());
        rm->menu_font_small.drawCentered(320, 466, text);
    }
    if (!onlinePanelOpen() || !net.inMatch())
        return;

    //The worst connection: the others' inputs come that late (rollback hides it, the input delay too)
    int ping = -1;
    for (int peer = 0; peer < rollback::net::MAX_PEERS; peer++)
        ping = std::max(ping, net.peerPingMs(peer));
    const int delay = net.inputDelay();
    //(never past the input delay: GameplayState::runAheadFrames)
    const int wanted = runAheadSetting(game_values.runahead, delay);
    const int ahead = std::min(wanted, std::max(0, delay));
    const int late = std::max(0, delay - ahead);

    //(the Map Maker: its rows under the run-ahead's, the players' right to build and the host's Save)
    const bool mapMaker = matchedit::allowed();
    const int x = 60, y = mapMaker ? 80 : 116, w = 520, h = mapMaker ? 290 : 204;
    menupanel::box(x, y, w, h);
    rm->menu_font_large.drawCentered(320, y + 10, "Online");

    //From the ping: how late the others' moves come (half the round trip; rollback corrects them)
    std::string lag = "Ping -";
    if (ping >= 0) {
        const int othersLate = (ping / 2 + 15) / 16;
        lag = "Ping " + std::to_string(ping) + " ms: the others are " + (othersLate == 0 ? "in time" : framesText(othersLate) + " behind");
    }
    rm->menu_font_small.drawCentered(320, y + 40, lag);

    //The setting, with its arrows
    const std::string setting = game_values.runahead < 0 ? "Auto (" + std::to_string(ahead) + ")" : game_values.runahead == 0 ? "Off" : framesText(game_values.runahead);
    menupanel::row(x + 20, y + 62, w - 40, 36, !mapMaker || !matchedit::isHostHere() || s_onlineRow == 0);    //(the host's chosen row)
    rm->menu_font_large.draw(x + 34, y + 70, "Run-Ahead");
    rm->menu_font_large.drawRightJustified(x + w - 34, y + 70, "< " + setting + " >");

    //Ours: the input delay holds them back, the run-ahead wins that back
    const std::string own = "Input delay " + std::to_string(delay) + ": your buttons answer " + (late == 0 ? "at once" : framesText(late) + " late");
    rm->menu_font_small.drawCentered(320, y + 112, own);
    const char* note = delay <= 0 && game_values.runahead != 0 ? "No input delay to hide: it waits until there is some"
        : wanted > ahead ? "Only as far as the input delay: past it, it would only guess"
        : game_values.runahead < 0 ? "Auto: as much run-ahead as input delay"
        : "Each frame of it costs one more tick of work";
    rm->menu_font_small.drawCentered(320, y + 132, note);

    using prompts::Pad;
    using prompts::menuKey;
    if (mapMaker)
        matchedit::drawPauseRights(y + 160, true);
    //(--at-online-panel with --at-shots: a screenshot of it, once the match runs)
    static bool s_panelShot = false;
    if (cmd::g_autotest.onlinePanel && !cmd::g_autotest.shotsDir.empty() && !s_panelShot && g_sim.tick > 120) {
        s_panelShot = true;
        s_pendingPanelShot = true;
    }
    if (mapMaker && matchedit::isHostHere())
        prompts::drawPromptsLarge(320, y + h - 40, {{{Pad::Up, Pad::Down}, {menuKey(prompts::MENU_UP), menuKey(prompts::MENU_DOWN)}, "row"},
            {{Pad::Left, Pad::Right}, {menuKey(prompts::MENU_LEFT), menuKey(prompts::MENU_RIGHT)}, "change"},
            {{Pad::A}, {menuKey(prompts::MENU_SELECT)}, "select"}, {{Pad::B}, {menuKey(prompts::MENU_CANCEL)}, "close"}}, 14, 500);
    else
        prompts::drawPromptsLarge(320, y + h - 40, {{{Pad::Left, Pad::Right}, {menuKey(prompts::MENU_LEFT), menuKey(prompts::MENU_RIGHT)}, "change"},
            {{Pad::B}, {menuKey(prompts::MENU_CANCEL)}, "close"}}, 14, 400);
    if (s_pendingPanelShot) {
        s_pendingPanelShot = false;
        gfx_save_screenshot(cmd::g_autotest.shotsDir + "/online_panel_p" + std::to_string(net.localPeer()) + ".png");
    }
}

bool IsPauseAllowed()
{
    //Online, the match can't wait for one player; nor in the Discord Activity ( friends come
    //and go, the match goes on)
    //(nor while the match waits for a controller: its Start says the player's ready)
    return !game_values.flags.noexit && !rollback::NetGame::instance().inMatch() && !platform::discordActivity && !padWaiting();
}

bool IsExitAllowed()
{
    if (!game_values.flags.noexit || g_sim.players.empty())
        return true;

    for (CPlayer* player : g_sim.players) {
        if (game_values.playercontrol[player->getGlobalID()] == ControlHuman)
            return false;
    }

    return true;
}

bool updateExitPauseDialog(short iCountDownState) // true on exit
{
    //The world map's force exit timer that used to run here is simulation (see simulateTick)
    if (game_values.screenfade == 0 && iCountDownState <= COUNTDOWN_START_INDEX) {
        for (int iPlayer = 0; iPlayer < 4; iPlayer++) {
            COutputControl * playerKeys = &game_values.playerInput.outputControls[iPlayer];

            //Online: the pause button opens the online panel (and while it's up, it has the keys)
            if (rollback::NetGame::instance().inMatch() && !game_values.gamemode->gameover) {
                if (s_onlinePanel) {
                    //(the panel reads the menus' keys: B closes it, as the menus' back)
                    if (playerKeys->menu_cancel.fPressed) {
                        closeOnlinePanel();
                        ifSoundOnPlay(rm->sfx_pause);
                        game_values.playerInput.ResetKeys();
                        break;
                    }
                    //(the Map Maker's host: down to its rows, the players' rights, Save and Clear map)
                    if (matchedit::allowed() && matchedit::isHostHere()) {
                        if (playerKeys->menu_down.fPressed)
                            s_onlineRow = (s_onlineRow + 1) % 4;
                        if (playerKeys->menu_up.fPressed)
                            s_onlineRow = (s_onlineRow + 3) % 4;
                        matchedit::setPanelRow(s_onlineRow - 1);
                        if (s_onlineRow > 0) {
                            matchedit::hostPanelInput(playerKeys->menu_left.fPressed, playerKeys->menu_right.fPressed, false, playerKeys->menu_select.fPressed);
                            continue;
                        }
                    }
                    if (playerKeys->menu_left.fPressed)
                        changeRunAhead(-1);
                    else if (playerKeys->menu_right.fPressed)
                        changeRunAhead(1);
                    continue;
                }
                //(the host: Start pauses everyone, and again goes on; the Map Maker's host has its own pause menu)
                if (playerKeys->game_start.fPressed && rollback::NetGame::instance().isHost() && !matchedit::allowed() &&
                    !platform::discordActivity &&
                    !game_values.flags.exitinggame && !game_values.flags.showscoreboard) {
                    game_values.flags.pausegame = !game_values.flags.pausegame;
                    if (game_values.flags.pausegame && rm->sfx_flyingsound.isPlaying())
                        rm->sfx_flyingsound.stop();
                    ifSoundOnPlay(rm->sfx_pause);
                    continue;
                }
                if (playerKeys->game_start.fPressed && !game_values.flags.pausegame && !game_values.flags.exitinggame &&
                    !game_values.flags.showscoreboard) {
                    s_onlinePanel = true;
                    ifSoundOnPlay(rm->sfx_pause);
                    continue;
                }
            }

            //If the start key is pressed (pause key)
            if (playerKeys->game_start.fPressed && IsPauseAllowed()) {
                if (!game_values.flags.showscoreboard && !game_values.flags.exitinggame) {
                    game_values.flags.pausegame = !game_values.flags.pausegame;

                    if (game_values.flags.pausegame) {
                        //Stop the pwings sound if it is on
                        if (rm->sfx_flyingsound.isPlaying())
                            rm->sfx_flyingsound.stop();
                    }

                    ifSoundOnPlay(rm->sfx_pause);
                }
            }

            if ((playerKeys->game_cancel.fPressed || (playerKeys->game_start.fPressed && game_values.gamemode->gameover)) && IsExitAllowed()) {
                if (game_values.gamemode->gameover) {
                    if (game_values.matchtype == MatchType::Tour || game_values.matchtype == MatchType::Tournament)
                        UpdateScoreBoard();

                    CleanUp();
                    game_values.appstate = AppState::Menu;

                    return true;
                } else {
                    if (!game_values.flags.pausegame && !game_values.flags.exitinggame) {
                        game_values.flags.exitinggame = true;

                        //Reset the keys each time we switch from menu to game and back
                        game_values.playerInput.ResetKeys();
                    }
                }
            }

            //Deal with input to game exit dialog box
            if (game_values.flags.exitinggame) {
                if (playerKeys->menu_left.fPressed)
                    game_values.flags.exityes = true;
                else if (playerKeys->menu_right.fPressed)
                    game_values.flags.exityes = false;

                if (playerKeys->menu_select.fPressed) {
                    //(the online host: the match ends for everyone at a frame they all agree on, then the lobby)
                    if (game_values.flags.exityes && rollback::NetGame::instance().inMatch() && rollback::NetGame::instance().isHost()) {
                        rollback::NetGame::instance().endMatchForEveryone();
                        game_values.flags.exitinggame = false;
                        game_values.flags.exityes = false;
                        game_values.flags.pausegame = false;
                        game_values.playerInput.ResetKeys();
                        break;
                    }
                    if (game_values.flags.exityes) {
                        CleanUp();
                        game_values.flags.exitinggame = false;
                        game_values.flags.exityes = false;
                        game_values.appstate = AppState::Menu;
                        return true;
                    } else {
                        game_values.flags.exitinggame = false;

                        //Reset the keys each time we switch from menu to game and back
                        game_values.playerInput.ResetKeys();
                    }
                }
            }
        }
    }

    return false;
}
