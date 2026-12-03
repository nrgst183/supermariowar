// --autotest --at-match shots (MenuAutoTest.cpp): the editors' roles, played with scripted controllers,
// the mouse and two games editing together

#include "GSMenu.h"

#include "GameValues.h"
#include "GSGameplay.h"
#include "menu/EditorsMenu.h"
#ifdef SMW_HAS_EDITORS
#include "editors/CoEdit.h"
#endif
#ifdef SMW_HAS_EDITORS
#include "editors/EditorInput.h"
#include "editors/EditorLauncher.h"
#endif
#include "gamemodes/MiniPipe.h"
#include "ui/MI_MapField.h"

#include "menu/GameSettingsMenu.h"
#include "menu/TeamSelectMenu.h"

#include "MenuAutoTestInternal.h"

#include <string>

#ifdef SMW_HAS_EDITORS

// The editors' roles (nothing: not one of them)
std::optional<MenuCodeEnum> MenuState::ShotsEditorRoles(ShotsRun& run)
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

    //--at-role editors: the editors, played with a scripted controller (EditorInput.h), then a match
    if (at.shotsRole == "editors") {
        using editors::input::TestInput;
        //A button held for two frames from `from`
        auto tap = [](int f, int from) { return f >= from && f < from + 2; };
        auto levelScript = [tap](editors::Editor, int f, int pointer) {
            TestInput t;
            //Players 2 and 3 (local editing together): their reticles on the map
            if (pointer > 0) {
                if (f >= 5) {
                    t.px = pointer == 1 ? 420 : 520;
                    t.py = pointer == 1 ? 120 : 300;
                }
                return t;
            }
            if (f == 10) t.shot = "e1_level_start";
            if (f >= 20 && f < 45) { t.lx = 0.8f; t.ly = 0.5f; }
            t.a = (f >= 50 && f < 75);              //paint a stroke
            if (f >= 55 && f < 75) t.lx = 1.0f;
            if (f == 52) t.shot = "e2a_level_painting";    //(the glove pressing)
            if (f == 80) t.shot = "e2_level_painted";
            //The editor window (it opens at the left: the pointer is at the right), with the d-pad
            t.start = tap(f, 90);
            if (f == 100) t.shot = "e3_level_window";
            t.right = tap(f, 104);
            t.down = tap(f, 108) || tap(f, 111) || tap(f, 114) || tap(f, 117) || tap(f, 120) || tap(f, 123);    //(the page scrolls)
            if (f == 127) t.shot = "e3a_level_window_hover";
            t.a = t.a || tap(f, 130);                            //(takes it, back to the map)
            t.start = t.start || tap(f, 138);
            t.lb = tap(f, 142);                                  //(Terrain)
            if (f == 148) t.shot = "e3b_level_terrain";
            t.rb = tap(f, 152) || tap(f, 156) || tap(f, 160);    //(Types)
            if (f == 166) t.shot = "e3c_level_types";
            //The pointer into the window: it clicks there
            if (f >= 170 && f < 184) { t.px = 264; t.py = 22; }  //(to the other side)
            t.a = t.a || tap(f, 172);
            if (f == 178) t.shot = "e3d_level_window_right";
            t.start = t.start || tap(f, 182);
            //A block on the map, the next one (RB), then the chip
            if (f >= 188 && f < 202) { t.px = 176; t.py = 336; }
            t.a = t.a || tap(f, 192);
            t.rb = t.rb || tap(f, 198);
            if (f == 204) t.shot = "e3e_level_chip";
            //"Save as...": Shift (LT) and S
            t.lt = f >= 208 && f < 220;
            if (f == 212) t.key = SDLK_S;
            if (f == 245) t.shot = "e5_level_keyboard";
            t.down = t.down || tap(f, 250);
            t.right = t.right || tap(f, 255) || tap(f, 259);
            t.a = t.a || tap(f, 265) || tap(f, 269);
            if (f == 280) t.shot = "e6_level_typed";
            t.back = tap(f, 285);
            if (f == 305) t.shot = "e7_level_back_in_editor";
            t.back = t.back || tap(f, 315) || tap(f, 321);    //(the first only leaves block mode)
            if (f == 330) t.shot = "e8_level_exit_prompt";
            if (f >= 335) { t.px = 282; t.py = 266; }
            t.a = t.a || tap(f, 340);
            //(still here: try again)
            if (f > 370 && f % 40 == 0) t.back = true;
            if (f > 370 && f % 40 == 20) t.a = true;
            return t;
        };
        auto worldScript = [tap](editors::Editor, int f, int) {
            TestInput t;
            if (f == 10) t.shot = "w1_world_start";
            if (f >= 20 && f < 50) t.ry = 1.0f;     //scrolls the world (arrow keys)
            if (f >= 20 && f < 35) t.rx = 1.0f;
            if (f == 55) t.shot = "w2_world_scrolled";
            t.start = tap(f, 60) || tap(f, 74);    //(the window, open and closed)
            if (f == 70) t.shot = "w3_world_actions";
            //"Edit stages" (E), then a click on stage 1
            if (f == 80) t.key = SDLK_E;
            if (f >= 140 && f < 150) { t.px = 16; t.py = 16; }
            t.b = tap(f, 150);    //(right click: edit the stage)
            if (f == 170) t.shot = "w5_world_stage_menu";
            t.back = tap(f, 180) || tap(f, 195) || tap(f, 210);
            if (f == 225) t.shot = "w4_world_exit_prompt";
            if (f >= 228) { t.px = 282; t.py = 266; }
            t.a = t.a || tap(f, 232);
            if (f > 260 && f % 40 == 0) t.back = true;
            if (f > 260 && f % 40 == 20) t.a = true;
            return t;
        };
        switch (step) {
            case 1:
                if (t == 1)
                    return MENU_CODE_TO_EDITORS_MENU;
                if (t == 15)
                    shot("e0_editors_menu");
                //Maps: on this computer or online (joining an address), then back
                if (t == 18) {
                    mEditorsMenu->Want(UI_EditorsMenu::Action::Maps);
                    return MENU_CODE_EDITORS_ACTION;
                }
                if (t == 26)
                    shot("e0a_editors_maps");
                if (t == 28) {
                    mEditorsMenu->Want(UI_EditorsMenu::Action::Online);
                    return MENU_CODE_EDITORS_ACTION;
                }
                if (t == 30) {
                    mEditorsMenu->Want(UI_EditorsMenu::Action::Join);
                    return MENU_CODE_EDITORS_ACTION;
                }
                if (t == 38)
                    shot("e0b_editors_online");
                if (t == 40)
                    return MENU_CODE_EDITORS_ACTION;    //(back)
                if (t == 44)
                    next();
                return MENU_CODE_NONE;
            case 2:
                if (t == 1) {
                    editors::input::setTestDriver(levelScript, at.shotsDir, 3);
                    return MENU_CODE_RUN_LEVEL_EDITOR;
                }
                if (t == 6)
                    shot("e9_menu_after_level_editor");
                if (t == 8)
                    next();
                return MENU_CODE_NONE;
            case 3:
                if (t == 1) {
                    editors::input::setTestDriver(worldScript, at.shotsDir);
                    return MENU_CODE_RUN_WORLD_EDITOR;
                }
                if (t == 6) {
                    editors::input::setTestDriver(nullptr, {});
                    shot("w9_menu_after_world_editor");
                }
                if (t == 8) {
                    //Both again: a second session starts over
                    static int rounds = 0;
                    if (++rounds < 2) {
                        step = 2;
                        t = 0;
                        return MENU_CODE_NONE;
                    }
                    next();
                }
                return MENU_CODE_NONE;
            case 4:
                //The game still plays (its graphics and settings came back)
                if (t == 1)
                    return MENU_CODE_EDITORS_EXIT;
                if (t == 5)
                    shot("g0_main_menu_after_editors");
                if (t == 8) {
                    //Two CPU players, a single game on the current map
                    for (int k = 0; k < 4; k++)
                        game_values.playercontrol[k] = k < 2 ? 2 : 0;
                    game_values.matchtype = MatchType::SingleGame;
                    mTeamSelectMenu->ResetTeamSelect();
                    game_values.tournamentcontrolteam = -1;
                    SetControllingTeamForSettingsMenu(game_values.tournamentcontrolteam, false);
                    return MENU_CODE_TO_GAME_SETUP_MENU;
                }
                if (t == 10) {
                    mGameSettingsMenu->GameModeChanged(0);
                    game_values.gamemode = gamemodes[mGameSettingsMenu->GetCurrentGameModeID()];
                    currentgamemode = 0;
                    mGameSettingsMenu->miMapField->LoadCurrentMap();
                    next();
                    return MENU_CODE_START_GAME;
                }
                return MENU_CODE_NONE;
            case 5:
                //(back from the match: it ran in the gameplay state)
                if (g_autoTestMatchesDone >= 1 && t > 3) {
                    shot("g9_menu_after_match");
                    step = 1000;
                    t = 0;
                }
                timedOut(60 * 60, "the match after the editors");
                return MENU_CODE_NONE;
        }
    }

    //--at-role edtools: the editors' controller tools (rectangles, undo, copy, paste, fill, the
    //last things picked, the whole map, the tileset screen)
    if (at.shotsRole == "edtools") {
        using editors::input::TestInput;
        auto tap = [](int f, int from) { return f >= from && f < from + 2; };
        auto levelScript = [tap](editors::Editor, int f, int) {
            TestInput t;
            //A rectangle of the ground's tile (taken with X): A held from one cell to another
            if (f < 5) { t.px = 16; t.py = 464; }
            t.x = f >= 2 && f < 4;
            if (f >= 5 && f < 26) { t.px = 80; t.py = 240; }
            t.a = f >= 20 && f < 45;
            if (f >= 26 && f < 45) { t.px = 240; t.py = 304; }
            if (f == 38) t.shot = "x1_rect_drag";
            if (f == 50) t.shot = "x2_rect_filled";
            //The tools: undo (the menu stays), then redo
            t.rs = tap(f, 55);
            if (f == 62) t.shot = "x3_tools";
            t.a = t.a || tap(f, 66);
            if (f == 72) t.shot = "x4_undone";
            t.down = tap(f, 76);
            t.a = t.a || tap(f, 80);
            t.b = tap(f, 86);
            //Copy an area
            t.rs = t.rs || tap(f, 92);
            t.down = t.down || tap(f, 96) || tap(f, 100);
            t.a = t.a || tap(f, 104);
            if (f >= 108 && f < 118) { t.px = 80; t.py = 240; }
            t.a = t.a || (f >= 112 && f < 128);
            if (f >= 118 && f < 128) { t.px = 176; t.py = 272; }
            if (f == 124) t.shot = "x5_copy_drag";
            //Paste it
            t.rs = t.rs || tap(f, 134);
            t.down = t.down || tap(f, 138) || tap(f, 142) || tap(f, 146);
            t.a = t.a || tap(f, 150);
            if (f >= 154 && f < 176) { t.px = 400; t.py = 96; }
            if (f == 160) t.shot = "x6_paste_preview";
            t.a = t.a || tap(f, 164);
            t.b = t.b || tap(f, 170);
            if (f == 178) t.shot = "x7_pasted";
            //The ground's tile taken (X), then the rectangle's tiles filled with it
            if (f >= 180 && f < 188) { t.px = 16; t.py = 464; }
            t.x = t.x || tap(f, 183);
            t.rs = t.rs || tap(f, 188);
            t.down = t.down || tap(f, 192) || tap(f, 196) || tap(f, 200) || tap(f, 204);
            t.a = t.a || tap(f, 208);
            if (f >= 212 && f < 230) { t.px = 112; t.py = 272; }
            if (f == 216) t.shot = "x8_fill_ready";
            t.a = t.a || tap(f, 220);
            if (f == 228) t.shot = "x9_filled";
            //The last things picked: LB and RB go through them
            t.rb = t.rb || tap(f, 234);
            t.lb = tap(f, 240);
            if (f >= 236 && f < 250) { t.px = 560; t.py = 160; }
            if (f == 246) t.shot = "x10_recents";
            //The whole map (the left stick held), with the window open
            t.start = tap(f, 252);
            t.ls = f >= 262 && f < 276;
            if (f == 270) t.shot = "x11_whole_map";
            if (f == 280) t.shot = "x12_window";
            t.start = t.start || tap(f, 286);
            //The tileset screen: the d-pad tile by tile, the tileset scrolls at the edge
            if (f == 292) t.key = SDLK_T;
            if (f >= 298 && f < 302) { t.px = 48; t.py = 48; }
            t.down = t.down || tap(f, 304) || tap(f, 308);
            if (f == 314) t.shot = "x13_tile_picker";
            for (int k = 0; k < 24; k++)
                t.right = t.right || tap(f, 318 + k * 4);
            if (f == 418) t.shot = "x14_tile_picker_scrolled";
            t.a = t.a || tap(f, 422);
            //Out
            t.back = tap(f, 440) || tap(f, 450) || tap(f, 460);
            if (f >= 470) { t.px = 282; t.py = 266; }
            t.a = t.a || tap(f, 474);
            if (f > 490 && f % 40 == 0) t.back = true;
            if (f > 490 && f % 40 == 20) t.a = true;
            return t;
        };
        auto worldScript = [tap](editors::Editor, int f, int) {
            TestInput t;
            if (f >= 5 && f < 10) { t.px = 300; t.py = 200; }
            t.ls = f >= 12 && f < 30;
            if (f == 22) t.shot = "x15_whole_world";
            t.back = tap(f, 40) || tap(f, 55) || tap(f, 70);
            if (f >= 80) { t.px = 282; t.py = 266; }
            t.a = tap(f, 84);
            if (f > 100 && f % 40 == 0) t.back = true;
            if (f > 100 && f % 40 == 20) t.a = true;
            return t;
        };
        switch (step) {
            case 1:
                if (t == 1) {
                    editors::input::setTestDriver(levelScript, at.shotsDir);
                    return MENU_CODE_RUN_LEVEL_EDITOR;
                }
                if (t == 8)
                    next();
                return MENU_CODE_NONE;
            case 2:
                if (t == 1) {
                    editors::input::setTestDriver(worldScript, at.shotsDir);
                    return MENU_CODE_RUN_WORLD_EDITOR;
                }
                if (t == 8) {
                    editors::input::setTestDriver(nullptr, {});
                    step = 1000;
                    t = 0;
                }
                return MENU_CODE_NONE;
        }
    }

    //--at-role testplay: "Play this map" with a controller only: a tile painted in the air, the tools
    //(Start) and their first entry (A); the match (its screenshot, GameplayState::updateAutoTest) ends at
    //--at-frames; the editor opens again on the map, the tile still there; then out
    if (at.shotsRole == "testplay") {
        using editors::input::TestInput;
        static int sessions = 0;
        auto tap = [](int f, int from) { return f >= from && f < from + 2; };
        auto script = [tap](editors::Editor, int f, int) {
            if (f == 0)
                ++sessions;
            TestInput t;
            if (sessions == 1) {
                //The ground's tile taken (X), then painted in the air (A)
                if (f < 6) { t.px = 16; t.py = 464; }
                t.x = f >= 2 && f < 4;
                if (f >= 6 && f < 30) { t.px = 304; t.py = 208; }
                t.a = f >= 12 && f < 18;
                if (f == 24) t.shot = "p0_painted";
                //The window (Start), its play button (in the title strip, left of the window's own)
                t.start = tap(f, 30);
                if (f >= 36 && f < 60) { t.px = 560; t.py = 26; }
                if (f == 42) t.shot = "p1_tools";
                t.a = t.a || tap(f, 48);
            } else {
                if (f == 20) t.shot = "p3_back_in_editor";
                t.back = tap(f, 40) || tap(f, 55) || tap(f, 70);
                if (f >= 80) { t.px = 282; t.py = 266; }
                t.a = tap(f, 84);
                if (f > 100 && f % 40 == 0) t.back = true;
                if (f > 100 && f % 40 == 20) t.a = true;
            }
            return t;
        };
        if (step == 1) {
            if (t == 1) {
                editors::input::setTestDriver(script, at.shotsDir);
                return MENU_CODE_RUN_LEVEL_EDITOR;
            }
            //(the match and the editor again run inside here's updates' gaps: done once the second closed)
            if (sessions >= 2 && t > 20) {
                editors::input::setTestDriver(nullptr, {});
                printf("shots: test play done, %d editor sessions\n", sessions);
                step = 1000;
                t = 0;
            }
            return MENU_CODE_NONE;
        }
    }

    //--at-role edopen: the editor opened as a player does, with the menus' buttons (main menu: down to
    //Editors, A; Maps, A; Start, A); a screenshot from inside it, then out
    if (at.shotsRole == "edopen" && step == 1) {
        COutputControl& keys = game_values.playerInput.outputControls[0];
        if (t == 2) {
            using editors::input::TestInput;
            editors::input::setTestDriver([](editors::Editor, int f, int) {
                TestInput in;
                if (f == 20) in.shot = "o4_in_the_editor";
                if (f > 30 && f % 40 == 0) in.back = true;
                if (f > 30 && f % 40 == 20) { in.px = 282; in.py = 266; in.a = true; }
                return in;
            }, at.shotsDir);
        }
        //(down four rows: Players, Join a Game, Options, History; right: Editors)
        if (t == 10 || t == 14 || t == 18 || t == 22)
            keys.menu_down.fPressed = true;
        if (t == 26)
            keys.menu_right.fPressed = true;
        if (t == 30)
            shot("o1_main_on_editors");
        if (t == 34)
            keys.menu_select.fPressed = true;
        if (t == 50)
            shot("o2_editors_menu");
        if (t == 54)
            keys.menu_select.fPressed = true;
        if (t == 70)
            shot("o3_editors_setup");
        if (t == 74)
            keys.menu_select.fPressed = true;
        if (t == 200) {
            printf("shots: still in the menus 125 frames after Start (the editor didn't open)\n");
            shot("o9_still_in_menus");
            editors::input::setTestDriver(nullptr, {});
            step = 1000;
            t = 0;
        }
        return MENU_CODE_NONE;
    }

    //--at-role edtwice: the level editor opened twice in a row (its graphics kept between: the log
    //has one "loading graphics")
    if (at.shotsRole == "edtwice" && (step == 1 || step == 2)) {
        using editors::input::TestInput;
        auto leave = [](editors::Editor, int f, int) {
            TestInput in;
            if (f == 10) in.shot = *ShotsRun::stepNow == 1 ? "w1_first" : "w2_second";
            if (f > 20 && f % 40 == 0) in.back = true;
            if (f > 20 && f % 40 == 20) { in.px = 282; in.py = 266; in.a = true; }
            return in;
        };
        if (t == 1) {
            editors::input::setTestDriver(leave, at.shotsDir);
            return MENU_CODE_RUN_LEVEL_EDITOR;
        }
        if (t == 8) {
            if (step == 2) {
                editors::input::setTestDriver(nullptr, {});
                step = 1000;
                t = 0;
            } else {
                next();
            }
        }
        return MENU_CODE_NONE;
    }

    //--at-role edux: the level editor's screens with a controller: a ? block's contents, the zones page,
    //B on the tileset screen, and the exit prompt (B stays; left and A leave)
    if (at.shotsRole == "edux") {
        using editors::input::TestInput;
        auto tap = [](int f, int from) { return f >= from && f < from + 2; };
        auto levelScript = [tap](editors::Editor, int f, int) {
            TestInput t;
            if (f >= 5 && f < 10) { t.px = 496; t.py = 80; }    //(the map's ? block)
            if (f == 12) t.key = SDLK_K;
            if (f == 25) t.shot = "u1_block_contents";
            t.back = tap(f, 30);
            if (f == 40) t.shot = "u2_back_on_map";
            if (f == 41) t.key = SDLK_F1;
            if (f == 43) t.shot = "u2b_help";
            t.a = tap(f, 44);
            if (f == 47) t.key = SDLK_X;
            t.start = tap(f, 50);
            t.rb = tap(f, 54) || tap(f, 57) || tap(f, 60);    //(blocks, items, types, zones)
            if (f == 64) t.shot = "u3_zones_page";
            t.b = tap(f, 68);
            if (f == 75) t.key = SDLK_T;
            if (f == 85) t.shot = "u4_tile_picker";
            t.b = t.b || tap(f, 90);
            if (f == 100) t.shot = "u5_after_picker_b";
            //Move mode: its commands in the tools
            if (f == 102) t.key = SDLK_M;
            t.rs = tap(f, 106);
            if (f == 112) t.shot = "u5b_move_tools";
            t.b = t.b || tap(f, 116);
            t.back = t.back || tap(f, 150);
            if (f == 160) t.shot = "u6_exit_prompt";
            t.b = t.b || tap(f, 165);
            if (f == 175) t.shot = "u7_stayed";
            t.back = t.back || tap(f, 180);
            t.left = tap(f, 190);
            if (f == 196) t.shot = "u8_yes_chosen";
            t.a = t.a || tap(f, 200);
            if (f > 230 && f % 40 == 0) t.back = true;
            if (f > 230 && f % 40 == 20) t.a = true;
            return t;
        };
        if (step == 1) {
            if (t == 1) {
                editors::input::setTestDriver(levelScript, at.shotsDir);
                return MENU_CODE_RUN_LEVEL_EDITOR;
            }
            if (t == 8) {
                editors::input::setTestDriver(nullptr, {});
                step = 1000;
                t = 0;
            }
            return MENU_CODE_NONE;
        }
    }

    //--at-role edmouse: the level editor with the mouse (SDL's events, as a real one sends): Alt and a
    //click picks up a cell, Shift and a drag fills a rectangle, Ctrl and the wheel change the layer,
    //Ctrl+C copies
    if (at.shotsRole == "edmouse") {
        using editors::input::TestInput;
        auto levelScript = [](editors::Editor, int f, int) {
            auto button = [](float x, float y, Uint8 b, bool down) {
                SDL_Event e {};
                e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                e.button.button = b;
                e.button.down = down;
                e.button.x = x;
                e.button.y = y;
                SDL_PushEvent(&e);
            };
            auto move = [](float x, float y, Uint32 state) {
                SDL_Event e {};
                e.type = SDL_EVENT_MOUSE_MOTION;
                e.motion.x = x;
                e.motion.y = y;
                e.motion.state = state;
                SDL_PushEvent(&e);
            };
            TestInput t;
            switch (f) {
                case 5: move(16, 464, 0); break;
                case 8: SDL_SetModState(SDL_KMOD_LALT); button(16, 464, SDL_BUTTON_LEFT, true); break;    //(the ground's tile)
                case 10: button(16, 464, SDL_BUTTON_LEFT, false); SDL_SetModState(SDL_KMOD_NONE); break;
                case 14: move(80, 240, 0); break;
                case 16: SDL_SetModState(SDL_KMOD_LSHIFT); button(80, 240, SDL_BUTTON_LEFT, true); break;
                case 20: move(160, 272, SDL_BUTTON_LMASK); break;
                case 24: move(240, 304, SDL_BUTTON_LMASK); break;
                case 28: t.shot = "m1_shift_drag"; break;
                case 32: button(240, 304, SDL_BUTTON_LEFT, false); SDL_SetModState(SDL_KMOD_NONE); break;
                case 40: t.shot = "m2_rect_filled"; break;
                case 44: {
                    SDL_SetModState(SDL_KMOD_LCTRL);
                    SDL_Event e {};
                    e.type = SDL_EVENT_MOUSE_WHEEL;
                    e.wheel.y = -1;
                    SDL_PushEvent(&e);
                    break;
                }
                case 46: SDL_SetModState(SDL_KMOD_NONE); break;
                case 52: t.shot = "m3_ctrl_wheel_layer"; break;
                case 56: {
                    SDL_Event e {};
                    e.type = SDL_EVENT_KEY_DOWN;
                    e.key.key = SDLK_C;
                    e.key.mod = SDL_KMOD_LCTRL;
                    e.key.down = true;
                    SDL_PushEvent(&e);
                    break;
                }
                case 62: t.shot = "m4_ctrl_c"; break;
                case 64: button(300, 300, SDL_BUTTON_RIGHT, true); break;    //(the copy put away)
                case 65: button(300, 300, SDL_BUTTON_RIGHT, false); break;
                default: break;
            }
            if (f > 90 && f % 40 == 0) t.back = true;
            if (f > 90 && f % 40 == 20) { t.px = 282; t.py = 266; t.a = true; }
            return t;
        };
        if (step == 1) {
            if (t == 1) {
                editors::input::setTestDriver(levelScript, at.shotsDir);
                return MENU_CODE_RUN_LEVEL_EDITOR;
            }
            if (t == 8) {
                editors::input::setTestDriver(nullptr, {});
                step = 1000;
                t = 0;
            }
            return MENU_CODE_NONE;
        }
    }

    //--at-role colocal: two controllers in one level editor, painting at the same time
    if (at.shotsRole == "colocal") {
        auto script = [](editors::Editor, int f, int pointer) {
            editors::input::TestInput t;
            //(controller 1 picks a tile first)
            if (pointer == 0 && f == 10)
                t.key = SDLK_T;
            if (pointer == 0 && f >= 16 && f < 24) {
                t.px = 80;
                t.py = 48;
                t.a = f >= 18 && f < 21;
            }
            //Both paint: controller 1 places a row, controller 2 removes another, at once
            if (f >= 40 && f < 90) {
                t.px = 40.0f + static_cast<float>(f - 40) * 11.0f;
                t.py = pointer == 0 ? 96.0f : 288.0f;
                t.a = true;
            }
            if (f == 100)
                t.shot = "local_two_cursors";
            if (f > 120) {
                const int k = f % 40;
                t.back = pointer == 0 && k < 2;
                if (k >= 10 && pointer == 0) {
                    t.px = 282;
                    t.py = 266;
                }
                t.a = pointer == 0 && k >= 14 && k < 16;
            }
            return t;
        };
        if (step == 1) {
            if (t == 1) {
                editors::input::setTestDriver(script, at.shotsDir, 2);
                return MENU_CODE_RUN_LEVEL_EDITOR;
            }
            if (t == 4) {
                step = 1000;
                t = 0;
            }
            return MENU_CODE_NONE;
        }
    }

    //--at-role cohost / cojoin (--at-addr): two games edit one map together, with scripted controllers
    //(--at-shotmap 1: the world editor). Both print their document's hash: they must match.
    if (at.shotsRole == "cohost" || at.shotsRole == "cojoin") {
        const bool hostRole = at.shotsRole == "cohost";
        const bool world = at.shotsMap == 1;
        static int start = -1;    //(the frame the other one was there)
        auto script = [hostRole](editors::Editor, int f, int pointer) {
            using editors::input::TestInput;
            TestInput t;
            if (pointer != 0)
                return t;
            //The host: another map/world first (the joiner must get it), then wait for the joiner
            if (hostRole && f == 5)
                t.key = SDLK_PAGEDOWN;
            //The level editor's host picks a tile to paint with (the tile mode's palette)
            if (hostRole && f == 10)
                t.key = SDLK_T;
            if (hostRole && f >= 16 && f < 24) {
                t.px = 80;
                t.py = 48;
                t.a = f >= 18 && f < 21;
            }
            const bool together = editors::coedit::people().size() >= 2;
            if (start < 0 && together)
                start = f;
            if (start < 0)
                return t;
            const int g = f - start;
            if (g == 20)
                t.shot = hostRole ? "co_host_start" : "co_join_start";
            //Paint: the host a row at y 96, the joiner one at y 320; both the row at y 224 (place against remove)
            if (g >= 30 && g < 80) {
                const float x = 40.0f + static_cast<float>(g - 30) * 11.0f;
                t.px = x;
                t.py = hostRole ? 96.0f : 320.0f;
                t.a = hostRole;
                t.b = !hostRole;
            }
            if (g >= 90 && g < 140) {
                t.px = 40.0f + static_cast<float>(g - 90) * 11.0f + (hostRole ? 0.0f : 3.0f);
                t.py = 224.0f;
                t.a = hostRole;
                t.b = !hostRole;
            }
            if (g == 150)
                t.shot = hostRole ? "co_host_painted" : "co_join_painted";
            //A joiner's Save: only the host saves the shared file
            if (!hostRole && g == 170)
                t.key = SDLK_S;
            if (g == 200 || g == 260) {
                const editors::coedit::Stats& st = editors::coedit::stats();
                printf("cotest: %s frame %d hash %016llx sent %llu applied %llu skipped %llu\n", hostRole ? "host" : "join", g,
                    static_cast<unsigned long long>(editors::coedit::documentHash()), static_cast<unsigned long long>(st.opsSent),
                    static_cast<unsigned long long>(st.opsApplied), static_cast<unsigned long long>(st.opsSkipped));
            }
            //Leave: the joiner first, then the host once alone
            const bool leave = hostRole ? (g > 300 && !together) || g > 900 : g > 280;
            if (leave) {
                const int k = f % 40;
                t.back = k < 2;
                if (k >= 10) {
                    t.px = 282;
                    t.py = 266;
                }
                t.a = k >= 14 && k < 16;
            }
            return t;
        };
        switch (step) {
            case 1:
                if (t == 1) {
                    game_values.onlinename = hostRole ? "Mario" : "Luigi";
                    editors::input::setTestDriver(script, at.shotsDir);
                    if (hostRole)
                        return world ? MENU_CODE_HOST_WORLD_EDITOR : MENU_CODE_HOST_LEVEL_EDITOR;
                    mEditorsMenu->joinAddressRef() = at.shotsAddr;
                    return MENU_CODE_JOIN_EDITOR;
                }
                //(the joiner: back here once its editor closed)
                if (t > 2 && editors::coedit::state() == editors::coedit::State::Off) {
                    step = 1000;
                    t = 0;
                }
                timedOut(60 * 60, "the editing session");
                return MENU_CODE_NONE;
        }
    }

    return std::nullopt;
}

#endif // SMW_HAS_EDITORS
