// --autotest --at-match shots (MenuAutoTest.cpp): the online roles: the Online menu, the host and the
// joiner of a lobby, the lobby fuzzed, the errors

#include "GSMenu.h"

#include "GameValues.h"
#include "GSGameplay.h"
#ifdef SMW_HAS_EDITORS
#include "editors/CoEdit.h"
#endif
#ifdef SMW_HAS_EDITORS
#include "editors/EditorInput.h"
#include "editors/EditorLauncher.h"
#endif
#include "MapList.h"
#include "gamemodes/MiniPipe.h"
#include "ui/MI_MapField.h"
#include "ui/MI_SelectField.h"

#include "menu/GameSettingsMenu.h"

#include "menu/OnlineMenu.h"

#include <random>
#include <string>

#include "MenuAutoTestInternal.h"

// The online roles: the host (--at-role host), the joiner (the rest)
MenuCodeEnum MenuState::ShotsOnlineRoles(ShotsRun& run)
{
    [[maybe_unused]] const cmd::AutoTestArgs& at = run.at;
    [[maybe_unused]] rollback::NetGame& net = run.net;
    using Phase [[maybe_unused]] = rollback::NetLobby::Phase;
    [[maybe_unused]] int& menuFrames = run.menuFrames;
    [[maybe_unused]] int& step = run.step;
    [[maybe_unused]] int& t = run.t;
    [[maybe_unused]] bool& shotTaken = run.shotTaken;
    [[maybe_unused]] const std::string& nick = run.nick;
    [[maybe_unused]] rollback::NetLobby* lobby = run.lobby;
    [[maybe_unused]] auto next = [&run]() { run.next(); };
    [[maybe_unused]] auto shot = [&run](const char* name) { run.shot(name); };
    [[maybe_unused]] auto exitSoon = [&run]() { return run.exitSoon(); };
    [[maybe_unused]] auto timedOut = [&run](int limit, const char* what) { return run.timedOut(limit, what); };

    if (step == 1) {
        if (t == 1) {
            game_values.onlinename = nick;
            if (at.shotsRole == "join")
                game_values.onlineaddress = at.shotsAddr;
            if (at.shotsRole == "host" && !at.shotsAddr.empty())
                game_values.onlineport = at.shotsAddr;
            return MENU_CODE_TO_ONLINE_MENU;
        }
        if (t == 15)
            shot(at.shotsRole == "join" ? "13_online_menu_join_filled" : "02_online_menu");
        if (t == 18)
            next();
        return MENU_CODE_NONE;
    }

    if (at.shotsRole == "fuzz") {
        //Random keys in the lobby of a host (with a second process joining it, if there is one): must not crash
        static std::mt19937 rng(777);
        if (step == 2) {
            if (t == 1)
                return MENU_CODE_ONLINE_HOST;
            if (lobby && lobby->phase() == Phase::Lobby && t > 20)
                next();
            timedOut(60 * 20, "the lobby");
            return MENU_CODE_NONE;
        }
        if (step == 3 && lobby && lobby->phase() != Phase::Closed && mCurrentMenu != mOnlineMenu.get()) {
            COutputControl& keys = game_values.playerInput.outputControls[rng() % 2];
            if (rng() % 3 == 0) {
                switch (rng() % 8) {
                    case 0: keys.menu_up.fPressed = true; break;
                    case 1: keys.menu_down.fPressed = true; break;
                    case 2: keys.menu_left.fPressed = true; break;
                    case 3: keys.menu_right.fPressed = true; break;
                    case 4:
                    case 5: keys.menu_select.fPressed = true; break;
                    case 6: keys.menu_random.fPressed = true; break;
                    default: if (rng() % 4 == 0) keys.menu_cancel.fPressed = true; break;
                }
            }
            if (t % 600 == 0 && lobby)
                lobby->setCpuCount(static_cast<int>(rng() % 4));
            return MENU_CODE_NONE;
        }
        if (step == 3 && t > 30)
            return exitSoon();
        return MENU_CODE_NONE;
    }

    if (at.shotsRole == "orig") {
        //The original offline screens the lobby borrows from: match selection, team select, game settings
        switch (step) {
            case 2:
                if (t == 1)
                    return MENU_CODE_TO_MATCH_SELECTION_MENU;
                if (t == 20)
                    shot("o1_match_selection");
                if (t == 23)
                    next();
                return MENU_CODE_NONE;
            case 3:
                if (t == 1) {
                    for (int k = 0; k < 4; k++)
                        game_values.playercontrol[k] = k < 2 ? 1 : 2;
                    return MENU_CODE_MATCH_SELECTION_START;
                }
                if (t == 30)
                    shot("o2_team_select");
                if (t == 33)
                    next();
                return MENU_CODE_NONE;
            case 4:
                if (t == 1) {
                    game_values.matchtype = MatchType::SingleGame;
                    const short mode = static_cast<short>(at.mode >= 0 ? at.mode : 0);
                    mGameSettingsMenu->GameModeChanged(mode);
                    game_values.gamemode = gamemodes[mGameSettingsMenu->GetCurrentGameModeID()];
                    currentgamemode = mode;
                    return MENU_CODE_TO_GAME_SETUP_MENU;
                }
                if (t == 30)
                    shot("o3_game_settings");
                if (t == 33)
                    next();
                return MENU_CODE_NONE;
            default:
                return exitSoon();
        }
    }

    if (at.shotsRole == "errors") {
        //The messages of the Online menu: nothing entered, a bad address, a port in use (--at-addr), nobody there
        switch (step) {
            case 2:
                if (t == 1) {
                    game_values.onlineaddress.clear();
                    return MENU_CODE_ONLINE_JOIN;
                }
                if (t == 8)
                    shot("20_error_no_address");
                if (t == 11)
                    next();
                return MENU_CODE_NONE;
            case 3:
                if (t == 1) {
                    game_values.onlineaddress = "127.0.0.1:99999";
                    return MENU_CODE_ONLINE_JOIN;
                }
                if (t == 8)
                    shot("21_error_bad_address");
                if (t == 11)
                    next();
                return MENU_CODE_NONE;
            case 4:
                if (t == 1) {
                    game_values.onlineport = at.shotsAddr;
                    return MENU_CODE_ONLINE_HOST;
                }
                if (t == 8)
                    shot("22_error_port_in_use");
                if (t == 11)
                    next();
                return MENU_CODE_NONE;
            case 5:
                if (t == 1) {
                    game_values.onlineaddress = "127.0.0.1:1";
                    return MENU_CODE_ONLINE_JOIN;
                }
                if (t == 6)
                    shot("23_joining");
                if (mCurrentMenu == mOnlineMenu.get() && t > 10) {
                    next();
                    return MENU_CODE_NONE;
                }
                timedOut(60 * 40, "the connection to fail");
                return MENU_CODE_NONE;
            case 6:
                if (t == 8)
                    shot("24_error_cannot_connect");
                if (t == 12)
                    return exitSoon();
                return MENU_CODE_NONE;
            default:
                return exitSoon();
        }
    }

    //(the keys pressed here are read by the menu right after this)
    COutputControl& keys0 = game_values.playerInput.outputControls[0];

    if (at.shotsRole == "host") {
        switch (step) {
            case 2: {
                if (t == 1)
                    return MENU_CODE_ONLINE_HOST;
                if (mCurrentMenu == mOnlineMenu.get() && t > 20) {
                    shot("zz_host_failed");
                    step = 1000;
                    t = 0;
                    return MENU_CODE_NONE;
                }
                //(once the router has answered, if UPnP is on: the line says how friends join)
                bool routerAnswered = true;
                if (lobby) {
                    bool good = false;
                    routerAnswered = rollback::NetGame::instance().routerNote(good).rfind("Opening", 0) != 0 || t > 5000;
                }
                if (lobby && lobby->phase() == Phase::Lobby && t > 20 && routerAnswered) {
                    shot("03_team_host_alone");
                    next();
                }
                return MENU_CODE_NONE;
            }

            case 3:    //a joiner and a CPU player
                if (lobby && lobby->peer(1).present && lobby->pingsMeasured() && lobby->peer(1).localPlayers == 2 && t > 30) {
                    lobby->addCpu();
                    next();
                }
                timedOut(60 * 90, "a joiner");
                return MENU_CODE_NONE;

            case 4:    //the joiner is not ready yet
                if (t == 40)
                    shot("04_team_host_joiner_and_cpu");
                if (t == 44) {
                    //The host is ready too (the first player's select key): the buttons come into focus
                    keys0.menu_select.fPressed = true;
                }
                if (t > 50 && lobby && lobby->peer(1).ready)
                    next();
                timedOut(60 * 60, "the joiner to be ready");
                return MENU_CODE_NONE;

            case 5:
                //Everyone on a team of their own
                if (t == 2 && lobby) {
                    for (int slot = 0; slot < 4; slot++)
                        lobby->setSlotTeam(slot, slot);
                }
                if (t == 10)
                    shot("05_team_host_everyone_ready");
                if (t == 12) {
                    //The options page
                    return MENU_CODE_ONLINE_OPTIONS;
                }
                if (t == 24)
                    shot("05b_options_host");
                if (t == 26)
                    return MENU_CODE_ONLINE_OPTIONS_BACK;
                if (t == 30)
                    next();
                return MENU_CODE_NONE;

            case 6:    //the match menus
                if (t == 1)
                    return MENU_CODE_ONLINE_MATCH_SETTINGS;
                if (t == 20)
                    shot("06_match_type_menu");
                if (t == 23)
                    next();
                return MENU_CODE_NONE;

            case 7:
                if (t == 1)
                    return MENU_CODE_MATCH_SELECTION_START;
                if (t == 2 && lobby)
                    lobby->setInputDelay(3);    //(the joiner takes this for its cue)
                if (t == 60)
                    shot("07_host_game_settings");
                if (t == 63)
                    next();
                return MENU_CODE_NONE;

            case 8:    //the joiner looks at the settings, then may change them
                if (t == 300 && lobby)
                    lobby->setSettingsEveryone(true);
                if (t == 440 && lobby)
                    printf("shots: the host's goal after the joiner's change: %d (%s)\n", lobby->goal(), lobby->goalName().c_str());
                if (t == 480) {
                    //pick mode, goal and map
                    const short mode = static_cast<short>((at.mode >= 0 ? at.mode : 0) % GAMEMODE_LAST);
                    mGameSettingsMenu->GameModeChanged(mode);
                    game_values.gamemode = gamemodes[mGameSettingsMenu->GetCurrentGameModeID()];
                    currentgamemode = mode;
                    SModeOption* options = game_values.gamemode->GetOptions();
                    game_values.gamemode->goal = options[1].iValue;
                    mGameSettingsMenu->miGoalField[mode]->setCurrentValue(game_values.gamemode->goal);
                    if (!at.map.empty()) {
                        maplist->findexact(at.map.c_str(), false);
                        mGameSettingsMenu->miMapField->LoadCurrentMap();
                        szCurrentMapName = mGameSettingsMenu->miMapField->GetMapName();
                    }
                }
                if (t == 560)
                    shot("08_host_game_settings_map_picked");
                if (t == 700)
                    next();
                return MENU_CODE_NONE;

            case 9: {
                //Everyone on a team of their own (once the joiner has made its choices)
                if (t == 1 && lobby) {
                    for (int slot = 0; slot < 4; slot++)
                        lobby->setSlotTeam(slot, slot);
                }
                if (t < 10)
                    return MENU_CODE_NONE;
                std::string why;
                //(a joiner lacks the map, and won't download it: Start takes the host back to the lobby,
                //which says who; then the shot, and the end)
                if (lobby && lobby->peerLacksMap(1)) {
                    if (t == 20) {
                        lobby->canStart(why);
                        printf("shots: can't start: %s\n", why.c_str());
                        return MENU_CODE_START_GAME;
                    }
                    if (t == 80)
                        shot("09_host_lobby_joiner_lacks_map");
                    if (t == 90) {
                        step = 1000;
                        t = 0;
                    }
                    return MENU_CODE_NONE;
                }
                if (lobby && lobby->canStart(why)) {
                    next();
                    return MENU_CODE_START_GAME;
                }
                timedOut(60 * 20, "canStart");
                return MENU_CODE_NONE;
            }

            case 10:    //the match starts (the map is sent), is played, and ends
                if (lobby && lobby->mapTransfer().active && !shotTaken) {
                    shotTaken = true;
                    shot("09_host_map_upload");
                }
                //(a single game over: back on the match settings, then to the lobby)
                if (g_autoTestMatchesDone >= 1 && lobby && lobby->phase() == Phase::Lobby && mCurrentMenu == mGameSettingsMenu.get() && t > 40) {
                    shot("10_host_settings_after_match");
                    next();
                }
                timedOut(60 * 60, "the match to end");
                return MENU_CODE_NONE;

            case 11:
                if (t == 2 && mCurrentMenu == mGameSettingsMenu.get())
                    ReturnToOnlineLobby();    //(the screenshot taken: to the lobby)
                if (t == 4)
                    return MENU_CODE_ONLINE_LEAVE;
                if (t == 12)
                    shot("11_leave_dialog_host");
                if (t == 16)
                    return MENU_CODE_ONLINE_LEAVE_YES;
                if (t == 40)
                    return exitSoon();
                return MENU_CODE_NONE;

            default:
                return exitSoon();
        }
    }

    //The joiner
    switch (step) {
        case 2:
            if (t == 1)
                return MENU_CODE_ONLINE_JOIN;
            if (t == 4 && lobby && lobby->phase() == Phase::Joining)
                shot("14_joining");
            if (lobby && lobby->phase() == Phase::Lobby && t > 10) {
                lobby->setLocalPlayers(2);
                next();
            }
            if (mCurrentMenu == mOnlineMenu.get() && t > 20) {
                shot("zz_join_failed");
                step = 1000;
                t = 0;
            }
            timedOut(60 * 40, "the lobby");
            return MENU_CODE_NONE;

        case 3: {
            bool cpu = false;
            for (int s = 0; lobby && s < rollback::LOBBY_SLOTS; s++)
                cpu |= lobby->slot(s).kind == rollback::SlotKind::Cpu;
            if (cpu && t > 40) {
                shot("15_team_joiner_others_locked");
                next();
            }
            timedOut(60 * 90, "the host's CPU player");
            return MENU_CODE_NONE;
        }

        case 4:    //the joiner picks another character (up/down), then is ready (select)
            if (t >= 4 && t <= 40 && (t % 4) == 0)
                keys0.menu_down.fPressed = true;    //(nine skins further)
            if (t == 4 + 36 + 4)
                keys0.menu_right.fPressed = true;   //(and another team)
            if (t == 70)
                shot("15b_team_joiner_changes_skin");
            if (t == 80)
                keys0.menu_select.fPressed = true;
            if (t == 120) {
                shot("16_team_joiner_ready");
                next();
            }
            return MENU_CODE_NONE;

        case 5:    //the host opens the settings (and sets the input delay as a sign): a look at them
            if (lobby && !lobby->inputDelayIsAuto() && lobby->inputDelay() == 3) {
                next();
                return MENU_CODE_ONLINE_VIEW_SETTINGS;
            }
            timedOut(60 * 90, "the host's settings");
            return MENU_CODE_NONE;

        case 6:
            if (t == 80)
                shot("17_joiner_settings_host_only");
            if (lobby && lobby->settingsEveryone() && t > 90) {
                next();
            }
            timedOut(60 * 60, "the host to let everyone change the settings");
            return MENU_CODE_NONE;

        case 7:    //everyone may change them: the joiner changes the goal, which the host takes over
            if (t == 20)
                shot("18_joiner_settings_everyone");
            //(the focus is on Back: two downs reach the goal field, select and right raise it)
            if (t == 30 || t == 34)
                keys0.menu_down.fPressed = true;
            if (t == 38 || t == 46)
                keys0.menu_select.fPressed = true;
            if (t == 42)
                keys0.menu_right.fPressed = true;
            if (t == 70)
                shot("18b_joiner_settings_edited_goal");
            if (!at.map.empty() && lobby && lobby->mapName() == at.map && t > 30) {
                next();
            }
            timedOut(60 * 60, "the host's map");
            return MENU_CODE_NONE;

        case 8: {    //the map is not here: the start downloads it
            if (t == 40)
                shot("19_joiner_settings_map_missing");
            const rollback::MapTransferInfo tr = lobby ? lobby->mapTransfer() : rollback::MapTransferInfo {};
            if (tr.active && !shotTaken && tr.bytesDone > 0) {
                shotTaken = true;
                shot("20_joiner_map_download");
            }
            //(a single game over: the host's match settings shown)
            if (g_autoTestMatchesDone >= 1 && lobby && lobby->phase() == Phase::Lobby && mCurrentMenu == mGameSettingsMenu.get() && mOnlineView && t > 40) {
                shot("21_joiner_settings_after_match");
                next();
            }
            timedOut(60 * 60, "the match to end");
            return MENU_CODE_NONE;
        }

        case 9:    //the host leaves: the lobby is closed
            if (mCurrentMenu == mOnlineMenu.get() && t > 12) {
                shot("22_online_menu_lobby_closed");
                next();
            }
            timedOut(60 * 60, "the host to close the lobby");
            return MENU_CODE_NONE;

        default:
            return t > 6 ? exitSoon() : MENU_CODE_NONE;
    }
}
