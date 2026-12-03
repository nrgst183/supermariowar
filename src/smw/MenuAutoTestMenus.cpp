// --autotest --at-match shots (MenuAutoTest.cpp): the menus' roles: the lobbies, the mouse, the
// audits of the controls, the screenshots of every screen, the options

#include "GSMenu.h"

#include "GameValues.h"
#include "menu/EditorsMenu.h"
#ifdef SMW_HAS_EDITORS
#include "editors/CoEdit.h"
#endif
#ifdef SMW_HAS_EDITORS
#include "editors/EditorInput.h"
#include "editors/EditorLauncher.h"
#endif
#include "MapFavorites.h"
#include "MapList.h"
#include "SimulationState.h"
#include "ui/MenuPad.h"
#include "ui/MI_Button.h"
#include "ui/MI_PacksField.h"
#include "ui/MI_TextField.h"

#include "menu/GameSettingsMenu.h"
#include "menu/MatchHistoryMenu.h"
#include "menu/ModeOptionsMenu.h"

#include "menu/OnlineLobbyMenu.h"

#include "MenuAutoTestInternal.h"

#include <typeinfo>
#include <string>
#include <cstdlib> // atoi()

// The menus' roles (nothing: not one of them)
std::optional<MenuCodeEnum> MenuState::ShotsMenuRoles(ShotsRun& run)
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

    //--at-role controls: the controls menu (its "Button Prompts" option)
    if (at.shotsRole == "controls" && step == 1) {
        if (t == 1)
            return MENU_CODE_TO_CONTROLS_MENU;
        if (t == 20)
            shot("c1_controls_menu");
        //(then player 1's: the keys and the device)
        if (t == 24)
            game_values.playerInput.outputControls[0].menu_select.fPressed = true;
        if (t == 44) {
            shot("c2_player_controls");
            step = 1000;
            t = 0;
        }
        return MENU_CODE_NONE;
    }

    //--at-role locallobby: Start (the lobby of a local game), its options, a CPU, Continue to the local
    //match menus, back to the lobby (as it was), others let in (LAN), then a local match
    if (at.shotsRole == "locallobby" && step == 1) {
        rollback::NetGame& net = rollback::NetGame::instance();
        switch (t) {
            case 1: return MENU_CODE_TO_LOCAL_LOBBY;
            case 20: shot("l1_lobby"); break;
            case 25: return MENU_CODE_ONLINE_OPTIONS;
            case 30:
                if (net.lobby())
                    net.lobby()->setCpuCount(2);
                break;
            case 45: shot("l2_options"); break;
            case 50: return MENU_CODE_ONLINE_OPTIONS_BACK;
            case 65: shot("l3_lobby_cpus"); break;
            case 70: return MENU_CODE_ONLINE_MATCH_SETTINGS;
            case 85: shot("l4_match_type"); break;
            case 90: return MENU_CODE_MATCH_SELECTION_START;
            case 105: shot("l5_game_settings"); break;
            case 110: return MENU_CODE_BACK_TEAM_SELECT_MENU;
            case 125: shot("l6_back_match_type"); break;
            case 130: return MENU_CODE_TO_MAIN_MENU;
            case 145: shot("l7_lobby_again"); break;
            case 150: {
                std::string error;
                if (!net.setAccess(rollback::LobbyAccess::Lan, error))
                    printf("shots: can't open the lobby: %s\n", error.c_str());
                break;
            }
            case 170: shot("l8_lobby_lan"); break;
            case 175: {
                std::string error;
                net.setAccess(rollback::LobbyAccess::Nobody, error);
                break;
            }
            case 180: return MENU_CODE_ONLINE_MATCH_SETTINGS;
            case 190: return MENU_CODE_MATCH_SELECTION_START;
            case 200:
                printf("shots: local game: %d teams, players %d %d %d %d, lobby open: %d\n", g_sim.score_cnt, game_values.playercontrol[0],
                    game_values.playercontrol[1], game_values.playercontrol[2], game_values.playercontrol[3], net.active() ? 1 : 0);
                step = 1000;
                t = 0;
                return MENU_CODE_START_GAME;
        }
        return MENU_CODE_NONE;
    }

    //--at-role lobbyup: Start's lobby with this machine's player and two CPUs: A (ready, down to the
    //buttons), up (the CPUs' skins: the first), down (its next skin), A (the next CPU), A (ready again)
    if (at.shotsRole == "lobbyup" && step == 1) {
        rollback::NetGame& net = rollback::NetGame::instance();
        COutputControl& keys = game_values.playerInput.outputControls[0];
        switch (t) {
            case 1: return MENU_CODE_TO_LOCAL_LOBBY;
            case 20:
                if (net.lobby())
                    net.lobby()->setCpuCount(2);
                break;
            case 40: shot("u1_lobby"); break;
            case 42: keys.menu_select.fPressed = true; break;
            case 55: shot("u2_ready_down"); break;
            case 57: keys.menu_up.fPressed = true; break;
            case 70: shot("u3_up_cpu1"); break;
            case 72: keys.menu_down.fPressed = true; break;
            case 85: shot("u4_cpu1_skin"); break;
            case 87: keys.menu_select.fPressed = true; break;
            case 100: shot("u5_cpu2"); break;
            case 102: keys.menu_select.fPressed = true; break;
            case 115: shot("u6_ready_again"); break;
            case 120:
                step = 1000;
                t = 0;
                break;
        }
        return MENU_CODE_NONE;
    }

    //--at-role cpulobby: Start's lobby with no players of this machine's and four CPUs, then their match
    if (at.shotsRole == "cpulobby" && step == 1) {
        rollback::NetGame& net = rollback::NetGame::instance();
        switch (t) {
            case 1: return MENU_CODE_TO_LOCAL_LOBBY;
            case 20:
                if (net.lobby()) {
                    net.lobby()->setLocalPlayers(0);
                    net.lobby()->setCpuCount(4);
                }
                break;
            case 40: shot("c1_lobby_cpus_only"); break;
            //(A: on to the CPUs' skins; down: CPU 1's next skin; A: CPU 2)
            case 42: game_values.playerInput.outputControls[0].menu_select.fPressed = true; break;
            case 46: game_values.playerInput.outputControls[0].menu_down.fPressed = true; break;
            case 60: shot("c2_cpu_skin"); break;
            case 62: game_values.playerInput.outputControls[0].menu_select.fPressed = true; break;
            case 75: shot("c3_next_cpu"); break;
            case 85: return MENU_CODE_ONLINE_MATCH_SETTINGS;
            case 100: return MENU_CODE_MATCH_SELECTION_START;
            case 115:
                printf("shots: CPUs only: %d teams, players %d %d %d %d\n", g_sim.score_cnt, game_values.playercontrol[0],
                    game_values.playercontrol[1], game_values.playercontrol[2], game_values.playercontrol[3]);
                step = 1000;
                t = 0;
                return MENU_CODE_START_GAME;
        }
        return MENU_CODE_NONE;
    }

    //--at-role syslink: the LAN games (system link) menu, searching and then with what it found, then
    //A (scripts/menu-screenshots.sh runs hosts on the network for it: it joins the second; with no
    //hosts, it hosts a game from the menu)
    if (at.shotsRole == "syslink" && step == 1) {
        if (t == 1)
            return MENU_CODE_TO_SYSTEM_LINK_MENU;
        if (t == 15)
            shot("s1_searching");
        if (t == 260)
            shot("s2_found");
        if (t == 275)
            game_values.playerInput.outputControls[0].menu_down.fPressed = true;
        if (t == 290)
            shot("s3_second_game");
        //(and A: it joins that game, or with none found, the Host button hosts one)
        if (t == 300)
            game_values.playerInput.outputControls[0].menu_select.fPressed = true;
        if (t == 480) {
            shot("s4_lobby");
            step = 1000;
            t = 0;
        }
        return MENU_CODE_NONE;
    }

    //--at-role osk (with --at-pad 1): a text field's on-screen keyboard (Join by address's): opened
    //with A, two letters typed, B for done
    if (at.shotsRole == "osk" && step == 1) {
        COutputControl& keys = game_values.playerInput.outputControls[0];
        switch (t) {
            case 1: return MENU_CODE_TO_ONLINE_MENU;
            case 10: keys.menu_select.fPressed = true; break;
            case 20: shot("k1_keyboard"); break;
            case 24: keys.menu_select.fPressed = true; break;    //(q)
            case 28: keys.menu_down.fPressed = true; break;
            case 32: keys.menu_right.fPressed = true; break;
            case 36: keys.menu_select.fPressed = true; break;    //(s)
            case 46: shot("k2_typed"); break;
            case 50: keys.menu_cancel.fPressed = true; break;
            case 60: shot("k3_done"); step = 1000; t = 0; break;
        }
        return MENU_CODE_NONE;
    }

    //--at-role mouse: the menus with the mouse (SDL's events, as a real one sends): pointing, clicking,
    //the wheel and the right button
    if (at.shotsRole == "mouse" && step == 1) {
        auto move = [](float x, float y) {
            SDL_Event e {};
            e.type = SDL_EVENT_MOUSE_MOTION;
            e.motion.x = x;
            e.motion.y = y;
            SDL_PushEvent(&e);
        };
        auto click = [](float x, float y, Uint8 button) {
            SDL_Event e {};
            e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.button = button;
            e.button.down = true;
            e.button.x = x;
            e.button.y = y;
            SDL_PushEvent(&e);
        };
        auto wheel = [](float dy) {
            SDL_Event e {};
            e.type = SDL_EVENT_MOUSE_WHEEL;
            e.wheel.y = dy;
            SDL_PushEvent(&e);
        };
        switch (t) {
            case 5: move(220, 350); break;                          //(main menu: Options)
            case 15: shot("p1_hover_options"); break;
            case 20: click(220, 350, SDL_BUTTON_LEFT); break;
            case 35: move(450, 211); break;                         //(Weapon Use Limits)
            case 45: shot("p2_options_hover_grid"); break;
            case 50: click(200, 95, SDL_BUTTON_LEFT); break;        //(Gameplay)
            case 65: move(300, 120); break;                         //(a value row)
            case 70: wheel(1); break;
            case 75: wheel(1); break;
            case 85: shot("p3_gameplay_wheel"); break;
            case 90: click(300, 120, SDL_BUTTON_LEFT); break;
            case 100: shot("p4_gameplay_clicked"); break;
            case 105: click(300, 120, SDL_BUTTON_RIGHT); break;
            case 120: shot("p5_back_to_options"); break;
            case 125: click(300, 120, SDL_BUTTON_RIGHT); break;
            case 140: move(400, 270); break;                        //(the main menu's players)
            case 145: click(416, 270, SDL_BUTTON_LEFT); break;      //(player 3: the next kind)
            case 160: shot("p6_main_players_clicked"); step = 1000; t = 0; break;
        }
        return MENU_CODE_NONE;
    }

    //--at-role recplay: a quick game, then its replay played in the same run (memory used by the match
    //before: a replay must play the same as in a fresh run)
    //(recplay2: two quick games, then the second's replay: its recording made after another match too)
    if (at.shotsRole == "recplay" || at.shotsRole == "recplay2") {
        switch (step) {
            case 1:
                next();
                if (at.shotsRole == "recplay2")
                    step = 10;
                return MENU_CODE_QUICK_GAME_START;
            case 10:
                //(back from the first match: the second)
                if (t == 10) {
                    step = 2;
                    t = 0;
                    return MENU_CODE_QUICK_GAME_START;
                }
                return MENU_CODE_NONE;
            case 2:
                //(back in the menus after the match)
                if (t == 1)
                    return MENU_CODE_TO_HISTORY_MENU;
                if (t == 20) {
                    next();
                    return MENU_CODE_HISTORY_PLAY_REPLAY;
                }
                return MENU_CODE_NONE;
            case 3:
                if (mCurrentMenu == mMatchHistoryMenu.get() && t > 5) {
                    step = 1000;
                    t = 0;
                }
                timedOut(60 * 120, "the end of the replay");
                return MENU_CODE_NONE;
        }
    }

    //--at-role go: the main menu's Go! (a random game right away; --at-shot-every for its screens)
    //--at-role matchedit: a single game of the Map Maker, as a person starts one: Editors > Map Maker >
    //This computer, its lobby, Continue (its map and rules; Back to the lobby and on again), Start. Its
    //script then: GameplayState::autoTestEditScript
    if (at.shotsRole == "matchedit" && step == 1) {
        switch (t) {
            case 1: return MENU_CODE_TO_EDITORS_MENU;
            case 6: shot("m0_editors"); break;
            case 10:
                mEditorsMenu->Want(UI_EditorsMenu::Action::MapMaker);
                return MENU_CODE_EDITORS_ACTION;
            case 20: shot("m1_editors_mapmaker"); break;
            case 25:
                mEditorsMenu->Want(UI_EditorsMenu::Action::Start);
                return MENU_CODE_EDITORS_ACTION;
            case 45: shot("m2_lobby"); break;
            case 50: return MENU_CODE_ONLINE_MATCH_SETTINGS;
            case 65: shot("m3_settings"); break;
            case 70: return MENU_CODE_TO_MODE_SETTINGS_MENU;
            case 80: shot("m4_rules"); break;
            case 85: return MENU_CODE_BACK_TO_GAME_SETUP_MENU_FROM_MODE_SETTINGS;
            case 90: return MENU_CODE_BACK_TEAM_SELECT_MENU;
            case 105: shot("m5_back_to_lobby"); break;
            case 110: return MENU_CODE_ONLINE_MATCH_SETTINGS;
            case 120:
                //(the README's screenshots, --at-mm-demo 2: two CPUs playing on the map too)
                if (cmd::g_autotest.mmDemo == 2)
                    for (int k = 2; k < 4; k++)
                        game_values.playercontrol[k] = ControlCpu;
                break;
            case 125:
                printf("shots: map maker: mode %d, session %d, %d teams\n", mGameSettingsMenu->GetCurrentGameModeID(),
                    mGameSettingsMenu->MapMakerSession() ? 1 : 0, g_sim.score_cnt);
                step = 1000;
                t = 0;
                return MENU_CODE_START_GAME;
        }
        return MENU_CODE_NONE;
    }
    if (at.shotsRole == "go" && step == 1) {
        step = 1000;
        t = 0;
        return MENU_CODE_QUICK_GAME_START;
    }

    //--at-role anim: the menus' motion, frame by frame: the focus frame gliding down a row, a value
    //sliding in after right (gameplay options)
    if (at.shotsRole == "anim" && step == 1) {
        COutputControl& keys = game_values.playerInput.outputControls[0];
        char name[32];
        switch (t) {
            case 1: return MENU_CODE_TO_OPTIONS_MENU;
            case 12: return MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU;
            case 40: keys.menu_down.fPressed = true; break;
            case 70: keys.menu_select.fPressed = true; break;
            case 90: keys.menu_right.fPressed = true; break;
            case 130:
                step = 1000;
                t = 0;
                return MENU_CODE_NONE;
        }
        if ((t > 40 && t <= 46) || (t > 90 && t <= 96)) {
            snprintf(name, sizeof(name), "a%03d", t);
            shot(name);
        }
        return MENU_CODE_NONE;
    }

    //--at-role ctlaudit: on each menu, every control in turn (down until it comes round): a shot of it
    //focused, after A (being changed; not on buttons and text fields), after right, then A again;
    //"audit:" lines give each shot's control box (scripts crop the shots to it)
    if (at.shotsRole == "ctlaudit" && step == 1) {
        struct Target {
            const char* name;
            std::vector<MenuCodeEnum> codes;    // returned one after another to get there
            int modeMenu;                        // or a game mode's options menu (-1: none; GAMEMODE_LAST: the bosses')
        };
        static const std::vector<Target> TARGETS = {
            {"gameplay", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU}, -1},
            {"team", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_TEAM_OPTIONS_MENU}, -1},
            {"itemsel", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_POWERUP_SELECTION_MENU}, -1},
            {"itemset", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_POWERUP_SETTINGS_MENU}, -1},
            {"weapons", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_PROJECTILES_OPTIONS_MENU}, -1},
            {"weaplim", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_PROJECTILES_LIMITS_MENU}, -1},
            {"graphics", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_GRAPHICS_OPTIONS_MENU}, -1},
            {"eyecandy", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_EYECANDY_OPTIONS_MENU}, -1},
            {"sound", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_SOUND_OPTIONS_MENU}, -1},
            {"online", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_ONLINE_OPTIONS_MENU}, -1},
            {"options", {MENU_CODE_TO_MAIN_MENU, MENU_CODE_TO_OPTIONS_MENU}, -1},
            {"main", {MENU_CODE_TO_MAIN_MENU}, -1},
            {"mode00", {}, 0}, {"mode01", {}, 1}, {"mode02", {}, 2}, {"mode03", {}, 3}, {"mode04", {}, 4},
            {"mode05", {}, 5}, {"mode06", {}, 6}, {"mode07", {}, 7}, {"mode08", {}, 8}, {"mode09", {}, 9},
            {"mode10", {}, 10}, {"mode11", {}, 11}, {"mode12", {}, 12}, {"mode13", {}, 13}, {"mode14", {}, 14},
            {"mode15", {}, 15}, {"mode16", {}, 16}, {"mode17", {}, 17}, {"mode18", {}, 18}, {"mode19", {}, 19},
            {"mode20", {}, 20}, {"mode21", {}, 21}, {"mode22", {}, 22}, {"bosses", {}, GAMEMODE_LAST},
            {"lobby", {MENU_CODE_TO_MAIN_MENU, MENU_CODE_TO_LOCAL_LOBBY}, -1},
            {"lobbyopts", {MENU_CODE_ONLINE_OPTIONS}, -1},
            {"settings", {MENU_CODE_ONLINE_OPTIONS_BACK, MENU_CODE_ONLINE_MATCH_SETTINGS, MENU_CODE_MATCH_SELECTION_START}, -1},
        };
        static size_t target = 0;
        static int phase = 0;    // 0: getting there, 1: walking
        static int phaseT = 0;
        static int row = 0;
        static UI_Menu* menu = nullptr;
        static std::vector<const UI_Control*> seen;
        COutputControl& keys = game_values.playerInput.outputControls[0];
        if (target >= TARGETS.size()) {
            step = 1000;
            t = 0;
            return MENU_CODE_NONE;
        }
        const Target& tg = TARGETS[target];
        ++phaseT;
        if (phase == 0) {
            //(a code every 12 frames, or the mode's menu at once; then the walk)
            const int k = (phaseT - 1) / 12;
            if (tg.modeMenu >= 0 && phaseT == 1) {
                if (tg.modeMenu > GAMEMODE_LAST)
                    return MENU_CODE_NONE;
                mCurrentMenu = tg.modeMenu < GAMEMODE_LAST ? mModeOptionsMenu->GetOptionsMenu(static_cast<short>(tg.modeMenu)) : mModeOptionsMenu->GetBossOptionsMenu();
                mCurrentMenu->ResetMenu();
            } else if (tg.modeMenu < 0 && (phaseT - 1) % 12 == 0 && k < static_cast<int>(tg.codes.size())) {
                return tg.codes[static_cast<size_t>(k)];
            }
            const int ready = tg.modeMenu >= 0 ? 12 : static_cast<int>(tg.codes.size()) * 12 + 12;
            if (phaseT >= ready) {
                phase = 1;
                phaseT = 0;
                row = 0;
                menu = mCurrentMenu;
                seen.clear();
            }
            return MENU_CODE_NONE;
        }
        //The walk: 16 frames a control
        const int f = phaseT - 1;
        UI_Control* focus = menu ? menu->currentFocus() : nullptr;
        const bool button = dynamic_cast<MI_Button*>(focus) != nullptr;
        const bool text = dynamic_cast<MI_TextField*>(focus) != nullptr;
        //(not the graphics packs: they would change the look of the rest)
        const bool pack = dynamic_cast<MI_PacksField*>(focus) != nullptr;
        char name[64];
        auto shotHere = [&](char which) {
            snprintf(name, sizeof(name), "%s_%02d%c", tg.name, row, which);
            const UI_Control::Box b = focus ? focus->FocusBox() : UI_Control::Box {};
            printf("audit: %s box %d %d %d %d\n", name, b.x, b.y, b.w, b.h);
            shot(name);
        };
        if (f == 0) {
            if (!focus || std::find(seen.begin(), seen.end(), focus) != seen.end() || row >= 24) {
                target++;
                phase = 0;
                phaseT = 0;
                return MENU_CODE_NONE;
            }
            seen.push_back(focus);
        }
        if (f == 3)
            shotHere('a');
        if (!button && !text && !pack) {
            if (f == 4)
                keys.menu_select.fPressed = true;
            if (f == 7)
                shotHere('b');
            if (f == 8)
                keys.menu_right.fPressed = true;
            if (f == 11)
                shotHere('c');
            if (f == 12 && menu->IsModifying())
                keys.menu_select.fPressed = true;
        }
        //(A took it elsewhere: back to the menu)
        if (f == 13 && mCurrentMenu != menu)
            mCurrentMenu = menu;
        if (f == 14)
            keys.menu_down.fPressed = true;
        if (f == 15) {
            phaseT = 0;
            row++;
        }
        return MENU_CODE_NONE;
    }

    //--at-role mouseaudit: on each menu screen, every control the keys can get to: whether the mouse can
    //too (it has a box on the screen, and nothing else is on top of the middle of it); "mouseaudit:"
    //lines for those it can't, and a screenshot of each screen
    if (at.shotsRole == "mouseaudit" && step == 1) {
        struct Screen {
            const char* name;
            std::vector<MenuCodeEnum> codes;
            int modeMenu = -1;
        };
        static const std::vector<Screen> SCREENS = {
            {"main", {MENU_CODE_TO_MAIN_MENU}},
            {"options", {MENU_CODE_TO_OPTIONS_MENU}},
            {"gameplay", {MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU}},
            {"team", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_TEAM_OPTIONS_MENU}},
            {"itemsel", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_POWERUP_SELECTION_MENU}},
            {"itemset", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_POWERUP_SETTINGS_MENU}},
            {"weapons", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_PROJECTILES_OPTIONS_MENU}},
            {"weaplim", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_PROJECTILES_LIMITS_MENU}},
            {"graphics", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_GRAPHICS_OPTIONS_MENU}},
            {"eyecandy", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_EYECANDY_OPTIONS_MENU}},
            {"sound", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_SOUND_OPTIONS_MENU}},
            {"online", {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_ONLINE_OPTIONS_MENU}},
            {"controls", {MENU_CODE_TO_MAIN_MENU, MENU_CODE_TO_CONTROLS_MENU}},
            {"history", {MENU_CODE_TO_MAIN_MENU, MENU_CODE_TO_HISTORY_MENU}},
            {"editors", {MENU_CODE_TO_MAIN_MENU, MENU_CODE_TO_EDITORS_MENU}},
            {"join", {MENU_CODE_TO_MAIN_MENU, MENU_CODE_TO_SYSTEM_LINK_MENU}},
            {"lobby", {MENU_CODE_TO_MAIN_MENU, MENU_CODE_TO_LOCAL_LOBBY}},
            {"lobbyopts", {MENU_CODE_ONLINE_OPTIONS}},
            {"matchtype", {MENU_CODE_ONLINE_OPTIONS_BACK, MENU_CODE_ONLINE_MATCH_SETTINGS}},
            {"settings", {MENU_CODE_MATCH_SELECTION_START}},
            {"modesettings", {MENU_CODE_TO_MODE_SETTINGS_MENU}},
            {"thumbnails", {MENU_CODE_BACK_TO_GAME_SETUP_MENU_FROM_MODE_SETTINGS, MENU_CODE_TO_MAP_BROWSER_THUMBNAILS}},
            {"filters", {MENU_CODE_MAP_BROWSER_EXIT, MENU_CODE_TO_MAP_FILTERS}},
            {"filteredit", {MENU_CODE_TO_MAP_FILTER_EDIT}},
            {"teamselect", {MENU_CODE_TO_MAIN_MENU, MENU_CODE_TO_TEAM_SELECT_MENU}},
            {"mode00", {}, 0}, {"mode01", {}, 1}, {"mode02", {}, 2}, {"mode03", {}, 3}, {"mode04", {}, 4},
            {"mode05", {}, 5}, {"mode06", {}, 6}, {"mode07", {}, 7}, {"mode08", {}, 8}, {"mode09", {}, 9},
            {"mode10", {}, 10}, {"mode11", {}, 11}, {"mode12", {}, 12}, {"mode13", {}, 13}, {"mode14", {}, 14},
            {"mode15", {}, 15}, {"mode16", {}, 16}, {"mode17", {}, 17}, {"mode18", {}, 18}, {"mode19", {}, 19},
            {"mode20", {}, 20}, {"mode21", {}, 21}, {"mode22", {}, 22}, {"bosses", {}, GAMEMODE_LAST},
        };
        static size_t screen = 0;
        static int st = 0;
        if (screen >= SCREENS.size()) {
            step = 1000;
            t = 0;
            return MENU_CODE_NONE;
        }
        const Screen& sc = SCREENS[screen];
        ++st;
        const int k = (st - 1) / 14;
        if (sc.modeMenu >= 0 && st == 1) {
            mCurrentMenu = sc.modeMenu < GAMEMODE_LAST ? mModeOptionsMenu->GetOptionsMenu(static_cast<short>(sc.modeMenu)) : mModeOptionsMenu->GetBossOptionsMenu();
            mCurrentMenu->ResetMenu();
        } else if (sc.modeMenu < 0 && (st - 1) % 14 == 0 && k < static_cast<int>(sc.codes.size())) {
            return sc.codes[static_cast<size_t>(k)];
        }
        const int ready = sc.modeMenu >= 0 ? 14 : static_cast<int>(sc.codes.size()) * 14 + 14;
        if (st == ready) {
            shot((std::string("ma_") + sc.name).c_str());
            UI_Menu* menu = mCurrentMenu;
            const auto& controls = menu->Controls();
            //(the controls the keys get to: the focused one, and every one some other one leads to)
            std::vector<const UI_Control*> reachable;
            if (menu->currentFocus())
                reachable.push_back(menu->currentFocus());
            for (const auto& c : controls)
                for (int d = 0; d < 4; d++)
                    if (const UI_Control* n = c->neighbor(static_cast<MenuNavDirection>(d)))
                        reachable.push_back(n);
            int bad = 0, total = 0;
            for (size_t i = 0; i < controls.size(); i++) {
                const UI_Control* c = controls[i].get();
                if (!c->IsVisible() || c->IsDisabled() || std::find(reachable.begin(), reachable.end(), c) == reachable.end())
                    continue;
                //(behind a popup that has the focus: out of the mouse's reach on purpose)
                const UI_Control::Box cb = c->FocusBox();
                const short mx = static_cast<short>(cb.x + cb.w / 2), my = static_cast<short>(cb.y + cb.h / 2);
                const UI_Control* target = cb.w > 0 ? menu->PointerTarget(mx, my) : nullptr;
                if (cb.w > 0 && c != menu->currentFocus() && ((!target && menu->ControlUnder(mx, my) == c) || target == menu->currentFocus()))
                    continue;
                total++;
                const UI_Control::Box b = c->FocusBox();
                std::string problem;
                if (b.w <= 0) {
                    problem = "no box";
                } else {
                    const UI_Control* top = menu->PointerTarget(static_cast<short>(b.x + b.w / 2), static_cast<short>(b.y + b.h / 2));
                    if (top != c)
                        problem = std::string("covered by ") + (top ? typeid(*top).name() : "nothing");
                }
                if (!problem.empty()) {
                    bad++;
                    printf("mouseaudit: %s #%zu %s (box %d %d %d %d): %s\n", sc.name, i, typeid(*c).name(), b.x, b.y, b.w, b.h, problem.c_str());
                }
            }
            printf("mouseaudit: %s: %d of %d controls the mouse can't get to\n", sc.name, bad, total);
            //(clicks that should do what A does, on the screens with lists and grids of their own)
            const std::string nm = sc.name;
            if (nm == "lobby" && rollback::NetGame::instance().lobby()) {
                const rollback::NetLobby* lobby = rollback::NetGame::instance().lobby();
                int mine = -1;
                for (int s = 0; s < 4; s++)
                    if (lobby->slot(s).kind == rollback::SlotKind::Human && lobby->slot(s).peer == lobby->localPeer() && lobby->slot(s).localIndex == 0)
                        mine = s;
                const int before = mine >= 0 ? lobby->slot(mine).team : -1;
                const int target = (before + 2) & 3;
                menu->PointerMove(static_cast<short>(112 + 25 + target * 96 + 40), 150);
                menu->PointerClick(static_cast<short>(112 + 25 + target * 96 + 40), 150, false);
                printf("mouseclick: lobby: clicked team %d's column, my player's team %d -> %d\n", target + 1, before + 1,
                    mine >= 0 ? lobby->slot(mine).team + 1 : 0);
            } else if (nm == "thumbnails") {
                const std::string before = maplist->currentShortmapname();
                menu->PointerMove(240 + 80, 42 + 134 + 60);
                const MenuCodeEnum code = menu->PointerClick(240 + 80, 42 + 134 + 60, false);
                printf("mouseclick: thumbnails: clicked the middle map: code %d (exit %d), map %s -> %s\n", code, MENU_CODE_MAP_BROWSER_EXIT,
                    before.c_str(), maplist->currentShortmapname().c_str());
            } else if (nm == "filters") {
                const bool before = game_values.pfFilters[1];
                menu->PointerMove(320, 72 + 32 + 32 + 16);
                menu->PointerClick(320, 72 + 32 + 32 + 16, false);
                printf("mouseclick: filters: clicked the second filter: on %d -> %d\n", before ? 1 : 0, game_values.pfFilters[1] ? 1 : 0);
                menu->PointerClick(320, 72 + 32 + 32 + 16, false);    //(back as it was)
            } else if (nm == "itemsel" || nm == "mode15") {
                //(the first slider, clicked: its next value; the weights change)
                const bool frenzy = nm == "mode15";
                auto weights = [&]() {
                    std::vector<int> w;
                    for (int k = 0; k < (frenzy ? NUMFRENZYCARDS : NUM_POWERUPS); k++)
                        w.push_back(frenzy ? game_values.gamemodemenusettings.frenzy.powerupweight[k] : game_values.powerupweights[k]);
                    return w;
                };
                const std::vector<int> before = weights();
                const short sy = frenzy ? 184 : 144;
                menu->PointerMove(150, sy);
                menu->PointerClick(150, sy, false);
                const std::vector<int> middle = weights();
                if (middle == before)
                    menu->PointerClick(240, sy, false);    //(the value there was the one it had: the far end)
                const std::vector<int> after = weights();
                int changed = 0;
                for (size_t k = 0; k < before.size(); k++)
                    changed += before[k] != after[k];
                printf("mouseclick: %s: clicked the first slider: %d weight(s) changed\n", nm.c_str(), changed);
            }
            screen++;
            st = 0;
        }
        return MENU_CODE_NONE;
    }

    //--at-role menutour: a screenshot of each menu screen in turn (for looking over the menus)
    if (at.shotsRole == "menutour" && step == 1) {
        struct Screen { MenuCodeEnum code; const char* name; };
        static const Screen SCREENS[] = {{MENU_CODE_TO_OPTIONS_MENU, "t01_options"},
            {MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU, "t02_gameplay"}, {MENU_CODE_NONE, "t02b_gameplay_down"},
            {MENU_CODE_NONE, "!t02c_gameplay_changing"}, {MENU_CODE_NONE, ">t02d_gameplay_changed"}, {MENU_CODE_NONE, "!"}, {MENU_CODE_TO_OPTIONS_MENU, ""},
            {MENU_CODE_TO_TEAM_OPTIONS_MENU, "t03_team"}, {MENU_CODE_TO_OPTIONS_MENU, ""},
            {MENU_CODE_TO_POWERUP_SELECTION_MENU, "t04_item_selection"}, {MENU_CODE_TO_OPTIONS_MENU, ""},
            {MENU_CODE_TO_POWERUP_SETTINGS_MENU, "t05_item_settings"}, {MENU_CODE_TO_OPTIONS_MENU, ""},
            {MENU_CODE_TO_PROJECTILES_OPTIONS_MENU, "t06_weapons"}, {MENU_CODE_TO_OPTIONS_MENU, ""},
            {MENU_CODE_TO_PROJECTILES_LIMITS_MENU, "t07_weapon_limits"}, {MENU_CODE_TO_OPTIONS_MENU, ""},
            {MENU_CODE_TO_GRAPHICS_OPTIONS_MENU, "t08_graphics"}, {MENU_CODE_TO_OPTIONS_MENU, ""},
            {MENU_CODE_TO_EYECANDY_OPTIONS_MENU, "t09_eyecandy"}, {MENU_CODE_TO_OPTIONS_MENU, ""},
            {MENU_CODE_TO_SOUND_OPTIONS_MENU, "t10_sound"}, {MENU_CODE_NONE, "!t10b_sound_changing"}, {MENU_CODE_NONE, "!"}, {MENU_CODE_TO_OPTIONS_MENU, ""},
            {MENU_CODE_TO_ONLINE_OPTIONS_MENU, "t11_online_options"}, {MENU_CODE_TO_MAIN_MENU, ""},
            {MENU_CODE_TO_CONTROLS_MENU, "t12_controls"}, {MENU_CODE_TO_MAIN_MENU, ""},
            {MENU_CODE_TO_HISTORY_MENU, "t13_history"}, {MENU_CODE_TO_MAIN_MENU, ""},
            {MENU_CODE_TO_EDITORS_MENU, "t14_editors"}, {MENU_CODE_TO_MAIN_MENU, ""},
            {MENU_CODE_TO_SYSTEM_LINK_MENU, "t15_join"}, {MENU_CODE_TO_MAIN_MENU, ""},
            {MENU_CODE_TO_LOCAL_LOBBY, "t16_lobby"}, {MENU_CODE_ONLINE_OPTIONS, "t17_lobby_options"},
            {MENU_CODE_ONLINE_OPTIONS_BACK, ""}, {MENU_CODE_ONLINE_MATCH_SETTINGS, "t18_match_type"},
            {MENU_CODE_MATCH_SELECTION_START, "t19_game_settings"}, {MENU_CODE_NONE, "t19b_map_field"},
            {MENU_CODE_NONE, "!t19c_map_changing"}, {MENU_CODE_NONE, "!"}, {MENU_CODE_TO_MODE_SETTINGS_MENU, "t20_mode_settings"},
            {MENU_CODE_BACK_TO_GAME_SETUP_MENU_FROM_MODE_SETTINGS, ""}, {MENU_CODE_TO_MAP_BROWSER_THUMBNAILS, "t21_map_thumbnails"}};
        constexpr int HOLD = 20;
        const int index = (t - 1) / HOLD;
        const int frame = (t - 1) % HOLD;
        if (index >= static_cast<int>(sizeof(SCREENS) / sizeof(SCREENS[0]))) {
            step = 1000;
            t = 0;
            return MENU_CODE_NONE;
        }
        if (frame == 0 && SCREENS[index].code != MENU_CODE_NONE)
            return SCREENS[index].code;
        //(no menu code: down three rows on the same screen; a name with a "!": A on the field, to change
        //it; with a ">": right, its next value)
        const bool pressA = SCREENS[index].name[0] == '!';
        const bool pressRight = SCREENS[index].name[0] == '>';
        if (pressA && frame == 0)
            game_values.playerInput.outputControls[0].menu_select.fPressed = true;
        if (pressRight && frame == 0)
            game_values.playerInput.outputControls[0].menu_right.fPressed = true;
        if (SCREENS[index].code == MENU_CODE_NONE && !pressA && !pressRight && frame < 6 && frame % 2 == 0)
            game_values.playerInput.outputControls[0].menu_down.fPressed = true;
        const char* name = SCREENS[index].name + (pressA || pressRight ? 1 : 0);
        if (frame == HOLD - 2 && name[0])
            shot(name);
        return MENU_CODE_NONE;
    }

    //--at-role pages: the options screens, from Gameplay on, turned with Page Down (as RB) all the
    //way round, a screenshot of each
    if (at.shotsRole == "pages" && step == 1) {
        constexpr int HOLD = 20;
        constexpr int PAGES = 10;
        const int index = (t - 1) / HOLD;
        const int frame = (t - 1) % HOLD;
        if (index >= PAGES) {
            step = 1000;
            t = 0;
            return MENU_CODE_NONE;
        }
        if (frame == 0 && index == 0)
            return MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU;
        if (frame == 0)
            menupad::noteKey(SDLK_PAGEDOWN);
        if (frame == HOLD - 2) {
            char name[32];
            snprintf(name, sizeof(name), "pg%02d", index);
            ShotsRun::pendingShot = name;
        }
        return MENU_CODE_NONE;
    }

    //--at-role menuperf (with --at-perf 1): each menu screen in turn, its drawing measured over 240
    //ticks ("perf:" lines, the map: menu:<screen>)
    if (at.shotsRole == "menuperf" && step == 1) {
        struct Screen { MenuCodeEnum code; const char* name; };
        static const Screen SCREENS[] = {{MENU_CODE_NONE, "main"}, {MENU_CODE_TO_OPTIONS_MENU, "options"},
            {MENU_CODE_TO_ONLINE_OPTIONS_MENU, "online_options"}, {MENU_CODE_TO_GRAPHICS_OPTIONS_MENU, "graphics_options"},
            {MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU, "gameplay_options"}, {MENU_CODE_TO_POWERUP_SELECTION_MENU, "item_selection"},
            {MENU_CODE_TO_MAIN_MENU, "main_again"}, {MENU_CODE_TO_SYSTEM_LINK_MENU, "games_list"},
            {MENU_CODE_TO_ONLINE_MENU, "join_by_address"}, {MENU_CODE_TO_MAIN_MENU, "main_3"},
            {MENU_CODE_TO_HISTORY_MENU, "history"}, {MENU_CODE_TO_MAIN_MENU, "main_4"},
            {MENU_CODE_TO_CONTROLS_MENU, "controls"}, {MENU_CODE_TO_MAIN_MENU, "main_5"},
            {MENU_CODE_TO_LOCAL_LOBBY, "lobby"}, {MENU_CODE_ONLINE_OPTIONS, "lobby_options"},
            {MENU_CODE_ONLINE_OPTIONS_BACK, "lobby_cpus"}, {MENU_CODE_ONLINE_MATCH_SETTINGS, "match_type"},
            {MENU_CODE_MATCH_SELECTION_START, "game_settings"}};
        constexpr int HOLD = 260;
        const int index = (t - 1) / HOLD;
        const int at = (t - 1) % HOLD;
        if (index >= static_cast<int>(sizeof(SCREENS) / sizeof(SCREENS[0]))) {
            step = 1000;
            t = 0;
            return MENU_CODE_NONE;
        }
        if (at == 0)
            return SCREENS[index].code;
        if (at == 1 && SCREENS[index].code == MENU_CODE_ONLINE_OPTIONS && rollback::NetGame::instance().lobby())
            rollback::NetGame::instance().lobby()->setCpuCount(2);
        if (at == 20)
            perfstats::reset();
        if (at == HOLD - 1)
            perfstats::report(std::string("menu:") + SCREENS[index].name, -1);
#if defined(__linux__)
        //(work/perf/blitwho counts while BLITWHO_ON is set: MENUPERF_SCREEN=<name> counts that screen alone)
        if (const char* only = getenv("MENUPERF_SCREEN")) {
            if (at == 20 && std::string(only) == SCREENS[index].name)
                setenv("BLITWHO_ON", "1", 1);
            if (at == HOLD - 1)
                unsetenv("BLITWHO_ON");
        }
#endif
        return MENU_CODE_NONE;
    }

    //--at-role options: the options menu, and its Online page
    if (at.shotsRole == "options" && step == 1) {
        switch (t) {
            case 1: return MENU_CODE_TO_OPTIONS_MENU;
            case 20: shot("p1_options_menu"); break;
            case 25: return MENU_CODE_TO_ONLINE_OPTIONS_MENU;
            case 45:
                shot("p2_online_options");
                step = 1000;
                t = 0;
                break;
        }
        return MENU_CODE_NONE;
    }

    //--at-role vote: the lobby's "Play again?" box after a match (REMATCH VOTE), before and after voting
    //(--at-role votelive: only opens it, then leaves the game to whoever plays it)
    if ((at.shotsRole == "vote" || at.shotsRole == "votelive") && step == 1) {
        rollback::NetGame& net = rollback::NetGame::instance();
        if (at.shotsRole == "votelive" && t > 30)
            return MENU_CODE_NONE;
        switch (t) {
            case 1: return MENU_CODE_TO_LOCAL_LOBBY;
            case 20:
                if (net.lobby()) {
                    net.lobby()->setCpuCount(2);
                    net.lobby()->setRound(1);    //(as after a match)
                }
                break;
            case 30: mOnlineLobbyMenu->OpenVote(); break;
            case 45: shot("v1_vote"); break;
            case 50: return MENU_CODE_ONLINE_VOTE_NEXT_MAP;
            case 65:
                shot("v2_voted");
                printf("shots: vote: %d, status: %s\n", net.lobby() ? net.lobby()->vote(0) : -1, mOnlineLobbyMenu->statusLine().c_str());
                step = 1000;
                t = 0;
                break;
        }
        return MENU_CODE_NONE;
    }

    //--at-role graphics: the graphics options menu
    if (at.shotsRole == "graphics" && step == 1) {
        if (t == 1)
            return MENU_CODE_BACK_TO_GRAPHIC_OPTIONS_MENU;
        if (t == 20) {
            shot("g1_graphics_menu");
            step = 1000;
            t = 0;
        }
        return MENU_CODE_NONE;
    }

    //--at-role modeopts: every game mode's settings menu (and the boss minigame's), the d-pad
    //going down through all of it
    if (at.shotsRole == "modeopts" && step == 1) {
        const int mode = (t - 1) / 40;
        const int phase = (t - 1) % 40;
        if (mode > GAMEMODE_LAST) {
            step = 1000;
            t = 0;
            return MENU_CODE_NONE;
        }
        if (phase == 0) {
            mCurrentMenu = mode < GAMEMODE_LAST ? mModeOptionsMenu->GetOptionsMenu(mode) : mModeOptionsMenu->GetBossOptionsMenu();
            mCurrentMenu->ResetMenu();
        }
        if (phase >= 3 && phase % 3 == 0)
            game_values.playerInput.outputControls[0].menu_down.fPressed = true;
        if (phase >= 2 && phase % 3 == 2) {
            char name[32];
            snprintf(name, sizeof(name), "m%02d_%02d", mode, phase / 3);
            ShotsRun::pendingShot = name;
        }
        return MENU_CODE_NONE;
    }

    //--at-role favs: the favorite maps: the game settings; the favorites (none yet); the map starred
    //(Favorite), the settings and the favorites again; Thumbs, the next map starred with X, its
    //star; the favorites, two now ("favs:" lines)
    if (at.shotsRole == "favs" && step == 1) {
        switch (t) {
            case 1: return MENU_CODE_TO_LOCAL_LOBBY;
            case 20: return MENU_CODE_ONLINE_MATCH_SETTINGS;
            case 40: return MENU_CODE_MATCH_SELECTION_START;
            case 60: shot("f1_settings"); break;
            case 65: return MENU_CODE_TO_MAP_BROWSER_FAVORITES;
            case 80: shot("f2_favorites_none"); break;
            case 85: return MENU_CODE_MAP_BROWSER_EXIT;
            case 100: return MENU_CODE_TOGGLE_MAP_FAVORITE;
            case 110: shot("f3_settings_starred"); break;
            case 115: return MENU_CODE_TO_MAP_BROWSER_FAVORITES;
            case 130: shot("f4_favorites_one"); break;
            case 135: return MENU_CODE_MAP_BROWSER_EXIT;
            case 150: return MENU_CODE_TO_MAP_BROWSER_THUMBNAILS;
            case 165: game_values.playerInput.outputControls[0].menu_right.fPressed = true; break;
            case 175: game_values.playerInput.outputControls[0].menu_random.fPressed = true; break;
            case 190: shot("f5_thumbs_starred"); break;
            case 195: return MENU_CODE_MAP_BROWSER_EXIT;
            case 210: return MENU_CODE_TO_MAP_BROWSER_FAVORITES;
            case 225:
                shot("f6_favorites_two");
                printf("favs: %d favorites\n", static_cast<int>(mapfavorites::count()));
                break;
            case 240:
                step = 1000;
                t = 0;
                break;
            default: break;
        }
        return MENU_CODE_NONE;
    }

    //--at-role modeperf (with --at-perf 1): a mode's options page measured over 240 ticks while the
    //cursor goes down it a row at a time (Classic's, then Item Frenzy's long one; "perf:" lines, the
    //map: menu:mode<k>)
    if (at.shotsRole == "modeperf" && step == 1) {
        static const int MODES[] = {game_mode_classic, game_mode_frenzy};
        constexpr int HOLD = 260;
        const int index = (t - 1) / HOLD;
        const int phase = (t - 1) % HOLD;
        if (index >= static_cast<int>(sizeof(MODES) / sizeof(MODES[0]))) {
            step = 1000;
            t = 0;
            return MENU_CODE_NONE;
        }
        if (phase == 0) {
            mCurrentMenu = mModeOptionsMenu->GetOptionsMenu(MODES[index]);
            mCurrentMenu->ResetMenu();
        }
        if (phase >= 20 && phase % 12 == 0)
            game_values.playerInput.outputControls[0].menu_down.fPressed = true;
        if (phase == 20)
            perfstats::reset();
        if (phase == HOLD - 1)
            perfstats::report("menu:mode" + std::to_string(MODES[index]), -1);
        return MENU_CODE_NONE;
    }

    //--at-role optmenus: the options menus, the online menu, the team selection
    if (at.shotsRole == "optmenus" && step == 1) {
        static const MenuCodeEnum MENUS[] = {MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU, MENU_CODE_TO_TEAM_OPTIONS_MENU,
            MENU_CODE_TO_POWERUP_SELECTION_MENU, MENU_CODE_TO_POWERUP_SETTINGS_MENU, MENU_CODE_TO_PROJECTILES_OPTIONS_MENU,
            MENU_CODE_TO_PROJECTILES_LIMITS_MENU, MENU_CODE_TO_GRAPHICS_OPTIONS_MENU, MENU_CODE_TO_EYECANDY_OPTIONS_MENU,
            MENU_CODE_TO_SOUND_OPTIONS_MENU, MENU_CODE_TO_CONTROLS_MENU, MENU_CODE_TO_ONLINE_MENU, MENU_CODE_TO_MATCH_SELECTION_MENU};
        const int k = (t - 1) / 20;
        if (k >= static_cast<int>(sizeof(MENUS) / sizeof(MENUS[0]))) {
            step = 1000;
            t = 0;
            return MENU_CODE_NONE;
        }
        if ((t - 1) % 20 == 0)
            return MENUS[k];
        if ((t - 1) % 20 == 15) {
            char name[32];
            snprintf(name, sizeof(name), "o%02d", k);
            ShotsRun::pendingShot = name;
        }
        return MENU_CODE_NONE;
    }

    //--at-role history: the match history screen and a replay of its newest match
    if (at.shotsRole == "history" || at.shotsRole == "theater") {
        switch (step) {
            case 1:
                if (t == 1)
                    return MENU_CODE_TO_HISTORY_MENU;
                if (t == 90)    //(its map's picture drawn by then)
                    shot("h1_history");
                //(later: long names partway and all the way through their scrolling)
                if (t == 700)
                    shot("h1b_history_scrolling");
                if (t == 1100)
                    shot("h1c_history_scrolled");
                if (t == 1104)
                    next();
                return MENU_CODE_NONE;
            case 2:
                if (t == 1) {
                    next();
                    return MENU_CODE_HISTORY_PLAY_REPLAY;
                }
                return MENU_CODE_NONE;
            case 3:
                //(the replay runs in the gameplay state; back here afterwards)
                if (mCurrentMenu == mMatchHistoryMenu.get() && t > 5) {
                    shot("h3_history_after_replay");
                    step = 1000;
                    t = 0;
                }
                timedOut(60 * 120, "the end of the replay");
                return MENU_CODE_NONE;
        }
    }

    return std::nullopt;
}
