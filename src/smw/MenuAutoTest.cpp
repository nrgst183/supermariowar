#include "GSMenu.h"

#include "Determinism.h"
#include "FileList.h"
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
#include "SimulationState.h"
#include "gamemodes/MiniPipe.h"
#include "ui/InputPrompts.h"
#include "ui/MI_MapField.h"
#include "ui/MI_SelectField.h"

#include "menu/GameSettingsMenu.h"
#include "menu/MainMenu.h"
#include "menu/MatchSelectionMenu.h"
#include "menu/TeamSelectMenu.h"
#include "menu/PlayerControlsMenu.h"
#include "menu/PlayerControlsSelectMenu.h"

#include "LoadLog.h"
#include "Platform.h"
#include "path.h"
#include "map.h"

#include <SDL3_image/SDL_image.h>

#include <random>
#include <set>
#include <format>
#include <string>
#include <cstdlib> // atoi()
#include <sstream>
#include <ctime>
#include <deque>

#include "MenuAutoTestInternal.h"

// --autotest online: matches the host plays after it took over a lobby whose host left (RECONNECTING)
static int g_autoTestMigratedMatches = 0;

namespace {
// --at-maps: a map at random from the list (the busiest), seeded by the time: each run differs
void pickListedMap(const std::string& mapsFile)
{
    static std::vector<std::string> names;
    static std::mt19937 pick(static_cast<uint32_t>(std::time(nullptr)) ^ static_cast<uint32_t>(SDL_GetTicksNS()));
    if (names.empty()) {
        if (FILE* file = fopen(mapsFile.c_str(), "rb")) {
            std::string text;
            char buf[512];
            size_t n = 0;
            while ((n = fread(buf, 1, sizeof(buf), file)) > 0)
                text.append(buf, n);
            fclose(file);
            std::istringstream lines(text);
            std::string line;
            while (std::getline(lines, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                    line.pop_back();
                if (!line.empty())
                    names.push_back(line);
            }
        }
        printf("autotest: %d maps from %s\n", static_cast<int>(names.size()), mapsFile.c_str());
    }
    if (!names.empty())
        maplist->findexact(names[pick() % names.size()].c_str(), false);
}
} // namespace

// Opt-in --autotest harness (see cmd::AutoTestArgs): drives the menus without human input.
// Returns a menu code to use instead of the current menu's own input, or MENU_CODE_NONE.
MenuCodeEnum MenuState::AutoTestMenuUpdate()
{
    using Kind = cmd::AutoTestArgs::Kind;
    const cmd::AutoTestArgs& at = cmd::g_autotest;

    static std::mt19937 rng(12345 + cmd::g_autotest.start);    // not the game RNG, so gameplay RNG order is untouched
    static int menuFrames = 0;
    static int phase = 0;              // 0 idle in main menu, 1 waiting for settings menu, 2 match running
    static int timer = 0;
    static int scenario = 0;
    static int lastMatchesDone = 0;
    static int startedWith = -1;    // the matches done when this one was started (it's done when that grows)

    if (game_values.appstate != AppState::Menu)
        return MENU_CODE_NONE;

    ++menuFrames;

    //(--at-alloc-dump: the allocations written out in the menu, settled (120 frames), before the first
    //match and after it; the menu waits for it)
    if (at.allocDump && g_autoTestMatchesDone <= 1) {
        static int dumpedFor = -1, since = 0, sinceFor = -1;
        if (sinceFor != g_autoTestMatchesDone) {
            sinceFor = g_autoTestMatchesDone;
            since = 0;
        }
        if (dumpedFor != g_autoTestMatchesDone) {
            if (++since < 120)
                return MENU_CODE_NONE;
            dumpedFor = g_autoTestMatchesDone;
            const std::string label = g_autoTestMatchesDone == 0 ? "menu" : "menu_after";
            const bool ok = platform::dumpAllocations(writablePath("alloc_dump_" + label + ".txt"), label);
            printf("autotest: allocation dump (%s): %s\n", label.c_str(), ok ? "written" : "not on this platform");
        }
    }

    if (at.kind == Kind::Shots)
        return ShotsMenuUpdate();

    //--at-rank-maps: the busiest maps (the memory test's list), then quit (here: everything is loaded)
    if (!at.rankMapsFile.empty()) {
        std::vector<std::pair<int, std::string>> ranked;
        for (size_t k = 0; k < maplist->count(); k++) {
            maplist->next(false);
            try {
                g_map->loadMap(maplist->currentFilename(), read_type_full);
            } catch (...) {
                continue;
            }
            ranked.emplace_back(g_map->busyScore(), maplist->currentShortmapname());
        }
        std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if (FILE* out = fopen(at.rankMapsFile.c_str(), "wb")) {
            for (size_t k = 0; k < ranked.size() && k < 80; k++)
                fprintf(out, "%s\n", ranked[k].second.c_str());
            fclose(out);
        }
        for (size_t k = 0; k < ranked.size() && k < 15; k++)
            printf("rank-maps: %4d %s\n", ranked[k].first, ranked[k].second.c_str());
        return MENU_CODE_EXIT_APPLICATION;
    }

    //(the all-checks run: --at-determinism with --at-match everything: the stages (memory, frame rate,
    //everything played), then the determinism test's matches, its result the report's last lines)
    static bool afterDeterminism = false;    // (its result in the report: on to the last stage, the menus)
    if (at.everything && determinism::active() && g_autoTestMatchesDone >= at.matches) {
        determinism::finish();
        determinism::detach();
        for (const std::string& line : determinism::report())
            g_autoTestStageReport += (line == determinism::report().front() ? "" : "   ") + line + "\n";
        afterDeterminism = true;
    }

    //--at-match everything: one kind after another, each until it's done (the memory test)
    if (at.everything && !determinism::active()) {
        struct Stage {
            Kind kind;
            int matches;
            int frames;
            const char* name;
            int speed = 0;     // ticks per drawn frame, the menus' and the matches' (1: normal speed, as played; 0: the run's --at-speed)
        };
        static const Stage stages[] = {
            {Kind::History, 4, 900, "the history and the theater"},
            {Kind::Editors, 4, 900, "the Map Maker and the world editor"},
            {Kind::Single, 4, 1800, "matches at normal speed (the frame rate as played)", 1},
            {Kind::Single, GAMEMODE_LAST, 700, "every mode, the busiest maps"},
            {Kind::Screens, 23, 0, "every screen (normal speed: its frames timed)", 1},
            {Kind::Minigame, 5, 900, "minigames"},
            {Kind::Tournament, 2, 700, "a tournament (normal speed)", 1},
            {Kind::Tour, 4, 900, "a tour (normal speed)", 1},
            {Kind::World, 4, 900, "a world (normal speed)", 1},
            {Kind::Single, 6, 700, "more matches, the busiest maps"},
            {Kind::Menus, 0, 2400, "the menus"},
        };
        constexpr int STAGES = static_cast<int>(sizeof(stages) / sizeof(stages[0]));
        static int stage = -1;
        static int stageStart = 0;
        //(a stage's matches done: its end, wherever the menus are: a tournament, a tour or a world
        //goes on to its next game by itself, and never back to the main menu)
        const bool stageDone = stage < 0 ||
            (at.kind == Kind::Menus || (at.kind == Kind::World && at.worldMapOnly) ? menuFrames - stageStart >= at.frames
                                                                                  : g_autoTestMatchesDone >= at.matches);
        if (stageDone) {
            if (stage >= 0 && !afterDeterminism) {
                const platform::StageStats st = platform::takeStageStats();
                platform::perfFlush(std::format("{}. {}", stage + 1, stages[stage].name));
                g_autoTestStageReport += std::format("{}. {}: {} done", stage + 1, stages[stage].name,
                    stages[stage].kind == Kind::Menus ? at.frames : g_autoTestMatchesDone);
                //(a line a stage, to fit the Xbox's screen: its memory and frame rate, its slowest load)
                if (st.known)
                    g_autoTestStageReport += std::format(", lowest {:.1f} MB free, {:.0f} fps", st.lowestFreeMb,
                        st.averageMs > 0 ? 1000.0 / st.averageMs : 0.0);
                if (g_autoTestSlowestLoadMs > 0)
                    g_autoTestStageReport += std::format(", slowest load {:.1f} s ({})", g_autoTestSlowestLoadMs / 1000.0, g_autoTestSlowestLoadMap);
                g_autoTestStageReport += "\n";
                //(the frames' refreshes: the stages played at normal speed only; the others draw a frame
                //for several ticks)
                if (st.known && !st.lateFrames.empty() && cmd::g_autotest.speed == 1)
                    g_autoTestStageReport += "   frames: " + st.lateFrames + "\n";
                g_autoTestSlowestLoadMs = 0;
            }
            else {
                platform::takeStageStats();    //(the stages' count from the first)
            }
            afterDeterminism = false;
            //(--at-stage N[,M...]: those only)
            do
                ++stage;
            while (at.onlyStages && stage < STAGES && !(at.onlyStages & (1u << stage)));
            if (stage >= STAGES)
                return MENU_CODE_EXIT_APPLICATION;
            //(the all-checks run: before the last stage (the menus' random keys, which may quit), the
            //determinism test: its matches as fast as they go, nothing drawn)
            static bool determinismRan = false;
            if (stage == STAGES - 1 && at.determinism > 0 && !determinismRan && determinism::configure()) {
                determinismRan = true;
                stage--;
                printf("autotest: the stages done; the determinism test\n");
                platform::setTestStatus("The determinism test");
                platform::setVideoMode(480);    //(its matches as fast as they go: the least to send out)
                platform::setMemoryHud(false, "");
                cmd::g_autotest.norender = true;
                g_autoTestMatchesDone = 0;
                lastMatchesDone = 0;
                scenario = 0;
                phase = 0;
                timer = 0;
                mCurrentMenu = mMainMenu.get();
                mCurrentMenu->ResetMenu();
                return MENU_CODE_NONE;
            }
            const Stage& next = stages[stage];
            cmd::g_autotest.kind = next.kind;
            cmd::g_autotest.matches = next.matches;
            cmd::g_autotest.frames = next.frames;
            if (next.kind == Kind::World && at.worldMapOnly)
                cmd::g_autotest.frames = 600;    //(--at-world-map-only: ten seconds of its turns)
            static const int runSpeed = at.speed > 0 ? at.speed : 1;    //(the command line's, as the run began)
            cmd::g_autotest.speed = next.speed > 0 ? next.speed : runSpeed;
            g_autoTestMatchesDone = 0;
            phase = 0;
            timer = 0;
            stageStart = menuFrames;
            if (!at.mapsFile.empty())
                pickListedMap(at.mapsFile);
            mCurrentMenu = mMainMenu.get();
            mCurrentMenu->ResetMenu();
            const std::string label = std::format("Memory test {}/{}: {}", stage + 1, STAGES, next.name);
            printf("autotest: %s\n", label.c_str());
            loadlog::mark(label.c_str());
            platform::setMemoryHud(true, label);
            platform::setTestStatus(label);
        }
    }

    auto pressRandomKey = [&](bool allowCancel) {
        COutputControl& keys = game_values.playerInput.outputControls[0];
        switch (rng() % (allowCancel ? 7 : 6)) {
            case 0: keys.menu_up.fPressed = true; break;
            case 1: keys.menu_down.fPressed = true; break;
            case 2: keys.menu_left.fPressed = true; break;
            case 3: keys.menu_right.fPressed = true; break;
            case 4:
            case 5: keys.menu_select.fPressed = true; break;
            default: keys.menu_cancel.fPressed = true; break;
        }
    };

    //The everything test's own stages: every screen, the history and theater, the editors
    if (at.kind == Kind::Screens) {
        static const MenuCodeEnum screens[] = {
            MENU_CODE_TO_OPTIONS_MENU, MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU, MENU_CODE_TO_TEAM_OPTIONS_MENU,
            MENU_CODE_TO_POWERUP_SELECTION_MENU, MENU_CODE_TO_POWERUP_SETTINGS_MENU, MENU_CODE_TO_PROJECTILES_OPTIONS_MENU,
            MENU_CODE_TO_PROJECTILES_LIMITS_MENU, MENU_CODE_TO_GRAPHICS_OPTIONS_MENU, MENU_CODE_TO_EYECANDY_OPTIONS_MENU,
            MENU_CODE_TO_SOUND_OPTIONS_MENU, MENU_CODE_TO_ONLINE_OPTIONS_MENU, MENU_CODE_TO_SCREEN_SETTINGS,
            MENU_CODE_TO_GAME_SETUP_MENU, MENU_CODE_TO_TEAM_SELECT_MENU, MENU_CODE_TO_MODE_SETTINGS_MENU,
            MENU_CODE_TO_MAP_FILTERS, MENU_CODE_TO_MAP_BROWSER_THUMBNAILS, MENU_CODE_TO_MATCH_SELECTION_MENU,
            MENU_CODE_TO_ONLINE_MENU, MENU_CODE_TO_SYSTEM_LINK_MENU, MENU_CODE_TO_HISTORY_MENU, MENU_CODE_TO_EDITORS_MENU,
            MENU_CODE_TO_LOCAL_LOBBY,
        };
        constexpr int SCREENS = static_cast<int>(sizeof(screens) / sizeof(screens[0]));
        static int frames = 0;
        ++frames;
        if (frames == 1) {
            printf("autotest: screen %d\n", g_autoTestMatchesDone);
            return screens[g_autoTestMatchesDone % SCREENS];
        }
        //(moved around in: up and down, not into anything)
        if (frames < 70 && frames % 9 == 0) {
            COutputControl& keys = game_values.playerInput.outputControls[0];
            (rng() % 2 ? keys.menu_down : keys.menu_up).fPressed = true;
        }
        if (frames >= 80) {
            //(the lobby: left as a person leaves it)
            if (screens[g_autoTestMatchesDone % SCREENS] == MENU_CODE_TO_LOCAL_LOBBY) {
                LeaveLobbyQuietly();
                LeaveOnlineLobby({});
                rollback::NetGame::instance().shutdown();    //(its lobby gone: not an online run's end)
            }
            frames = 0;
            ++g_autoTestMatchesDone;
            mCurrentMenu = mMainMenu.get();
            mCurrentMenu->ResetMenu();
        }
        return MENU_CODE_NONE;
    }
    if (at.kind == Kind::History) {
        //(the theater counts a replay done when it leaves it; one that won't play counts too)
        static int frames = 0;
        static int asked = -1;
        static int startedBefore = 0;
        if (asked >= 0 && asked == g_autoTestMatchesDone && game_values.appstate == AppState::Menu && frames > 40) {
            ++g_autoTestMatchesDone;
            //(one shorter than the stage's frames ran to its end and came back by itself: done too)
            if (replay::playbacksStarted() == startedBefore) {
                printf("autotest: a replay didn't play\n");
                platform::testLog("The theater: a replay didn't play");
            }
        }
        if (asked >= 0 && asked != g_autoTestMatchesDone) {
            asked = -1;
            frames = 0;
        }
        ++frames;
        if (frames == 1)
            return MENU_CODE_TO_HISTORY_MENU;
        if (frames < 40 && frames % 6 == 0 && rng() % 2)
            game_values.playerInput.outputControls[0].menu_down.fPressed = true;
        if (frames == 40) {
            asked = g_autoTestMatchesDone;
            startedBefore = replay::playbacksStarted();
            return MENU_CODE_HISTORY_PLAY_REPLAY;
        }
        return MENU_CODE_NONE;
    }
#ifdef SMW_HAS_EDITORS
    if (at.kind == Kind::Editors) {
        static bool driverSet = false;
        if (!driverSet) {
            driverSet = true;
            editors::input::setTestDriver([](editors::Editor, int frame, int pointer) {
                editors::input::TestInput t;
                static std::mt19937 keys(4242);
                if (pointer > 0)
                    return t;
                if (frame > cmd::g_autotest.frames) {
                    editors::requestClose();
                    return t;
                }
                if (frame % 3 != 0)
                    return t;
                switch (keys() % 14) {
                    case 0: t.a = true; break;
                    case 1: t.x = true; break;
                    case 2: t.y = true; break;
                    case 3: t.lb = true; break;
                    case 4: t.rb = true; break;
                    case 5: t.up = true; break;
                    case 6: t.down = true; break;
                    case 7: t.left = true; break;
                    case 8: t.right = true; break;
                    case 9: t.lt = true; break;
                    case 10: t.rt = true; break;
                    default:
                        t.lx = static_cast<float>(static_cast<int>(keys() % 201) - 100) / 100.0f;
                        t.ly = static_cast<float>(static_cast<int>(keys() % 201) - 100) / 100.0f;
                        break;
                }
                return t;
            }, "", 1);
        }
        static int frames = 0;
        static int started = -1;    // the Map Maker's: the matches done as it started (it's over when that grows)
        ++frames;
        if (g_autoTestMatchesDone % 2 == 0 || started >= 0) {
            //The Map Maker, as a person starts it: Editors > Map Maker, here (its lobby), its settings,
            //Start; its match built at random (GameplayState::autoTestRandomBuild) until the stage's
            //frames, then back from its lobby
            if (started >= 0 && g_autoTestMatchesDone != started) {
                started = -1;
                frames = 0;
                LeaveLobbyQuietly();
                LeaveOnlineLobby({});
                rollback::NetGame::instance().shutdown();    //(its lobby gone: not an online run's end)
                mCurrentMenu = mMainMenu.get();
                mCurrentMenu->ResetMenu();
                return MENU_CODE_NONE;
            }
            if (frames == 1)
                return MENU_CODE_TO_EDITORS_MENU;
            if (frames == 5)
                return MENU_CODE_MAPMAKER_LOCAL;
            if (frames == 15)
                return MENU_CODE_ONLINE_MATCH_SETTINGS;
            if (frames == 30) {
                started = g_autoTestMatchesDone;
                return MENU_CODE_START_GAME;
            }
            if (started >= 0 && frames > 600) {
                //(no match came of it: on to the next)
                printf("autotest: the Map Maker didn't start\n");
                ++g_autoTestMatchesDone;
            }
            return MENU_CODE_NONE;
        }
        //The world editor: a session of random editing (its test driver), closed after the stage's
        //frames; it runs in the call that opens it, so the frame after is its end
        if (frames == 1)
            return MENU_CODE_RUN_WORLD_EDITOR;
        frames = 0;
        ++g_autoTestMatchesDone;
        mCurrentMenu = mMainMenu.get();
        mCurrentMenu->ResetMenu();
        return MENU_CODE_NONE;
    }
#endif

    if (at.kind == Kind::Menus) {
        if (!at.everything && menuFrames >= at.frames)
            return MENU_CODE_EXIT_APPLICATION;

        //(not the controls' screens: a binding waits for a real button, and the run with it)
        if (mCurrentMenu == mPlayerControlsMenu.get() || mCurrentMenu == mPlayerControlsSelectMenu.get()) {
            mCurrentMenu = mMainMenu.get();
            mCurrentMenu->ResetMenu();
            return MENU_CODE_NONE;
        }

        if (rng() % 3 == 0)
            pressRandomKey(mCurrentMenu != mMainMenu.get());
        return MENU_CODE_NONE;
    }

    //Online (--net-*): the host picks the matches; the joiners are ready for them
    rollback::NetGame& net = rollback::NetGame::instance();
    static bool sawSeries = false;
    if (net.active() || net.finished()) {
        //(a series that ended runs its last world map ticks first)
        if (net.finished() && !net.seriesActive())
            return net.canQuit() ? MENU_CODE_EXIT_APPLICATION : MENU_CODE_NONE;
        if (net.seriesActive()) {
            //A tournament, tour or world: its screens (the host ends it after --at-matches matches)
            sawSeries = true;
            if (net.isHost() && g_autoTestMatchesDone >= at.matches) {
                net.endSeries("autotest: " + std::to_string(at.matches) + " matches played");
                OnlineSeriesEnded("");
                return MENU_CODE_NONE;
            }
            return AutoTestSeriesUpdate();
        }
        if (!net.isHost()) {
            if (net.lobby()->phase() == rollback::NetLobby::Phase::Lobby && !net.lobby()->peer(net.localPeer()).ready)
                net.lobby()->setReady(true);
            //(--at-late-join: a match being played: join it)
            if (at.lateJoin && net.lobby()->matchBeingPlayed() && !net.joiningMatch() && !net.inMatch())
                net.joinMatchInProgress();
            return MENU_CODE_NONE;
        }
        //(the host is gone and we host the lobby now: --at-migrated-matches more, with the others who came along)
        int& migratedMatches = g_autoTestMigratedMatches;
        if (net.hostedAfterMigration() && migratedMatches == 0 && at.migratedMatches > 0) {
            migratedMatches = at.migratedMatches;
            printf("autotest: hosting after the host left: %d more match(es), with %d others\n", migratedMatches, net.migratedMembers() - 1);
        }
        if (g_autoTestMatchesDone >= at.matches + migratedMatches || (!net.lastMatchError().empty() && migratedMatches == 0) || sawSeries) {
            //Done, or a peer is gone (disconnect tests): close the lobby (a lobby we host because its host
            //left: once the others came along, or after 10 seconds, so that they hear of it too)
            static int migratedWait = 0;
            if (net.hostedAfterMigration() && net.lobby() && net.lobby()->memberCount() < net.migratedMembers() && ++migratedWait < 625)
                return MENU_CODE_NONE;
            if (net.matchDrained())
                net.endSession(net.lastMatchError().empty() ? "autotest done" : "autotest: a match was aborted");
            return MENU_CODE_NONE;
        }
        if (phase == 0 && !net.readyForMatch())
            return MENU_CODE_NONE;
    }

    //(--at-all-maps with --at-determinism: every map and mode done, the determinism test (its network
    //pass too) right after, without drawing, at 480 lines, as the all-checks run has it)
    static bool allMapsDeterminism = false;
    if (at.allMaps && at.determinism > 0 && !allMapsDeterminism && !determinism::active() &&
            g_autoTestMatchesDone >= at.matches + g_autoTestMigratedMatches) {
        allMapsDeterminism = true;
        if (determinism::configure()) {
            printf("autotest: every map and mode done; the determinism test\n");
            platform::setTestStatus("The determinism test");
            platform::setVideoMode(480);
            cmd::g_autotest.norender = true;
            g_autoTestMatchesDone = 0;
            lastMatchesDone = 0;
            scenario = 0;
            phase = 0;
            timer = 0;
            mCurrentMenu = mMainMenu.get();
            mCurrentMenu->ResetMenu();
            return MENU_CODE_NONE;
        }
    }

    if (g_autoTestMatchesDone >= at.matches + g_autoTestMigratedMatches && !at.everything) {
        //The determinism test: its result; the Xbox shows it until a button is pressed (no console)
        if (determinism::active()) {
            determinism::finish();
#ifdef SMW_XBOX
            return MENU_CODE_NONE;
#endif
        }
        return MENU_CODE_EXIT_APPLICATION;
    }

    if (lastMatchesDone != g_autoTestMatchesDone) {
        lastMatchesDone = g_autoTestMatchesDone;
        timer = 0;
    }

    const bool oneShot = at.kind == Kind::Single || at.kind == Kind::Minigame;

    switch (phase) {
        case 0: {
            if (mCurrentMenu != mMainMenu.get()) {
                mCurrentMenu = mMainMenu.get();
                mCurrentMenu->ResetMenu();
            }

            if (++timer < 20)
                return MENU_CODE_NONE;
            timer = 0;

            const int idx = at.start + scenario++;
            const int players = at.players > 0 ? at.players : 2 + idx % 3;
            //CPU players (2), or "humans" (1) driven by GameplayState's random input
            for (int k = 0; k < 4; k++)
                game_values.playercontrol[k] = k < players ? (k < at.humans ? 1 : 2) : 0;
            if (net.active()) {
                //Online the lobby has the players: the peers', then CPU players
                int humans = 0;
                for (int k = 0; k < 4; k++)
                    humans += net.lobby()->slot(k).kind == rollback::SlotKind::Human;
                net.lobby()->setCpuCount(players - humans);
            }

            switch (at.kind) {
                case Kind::Minigame: {
                    static const Minigame minigames[] = {Minigame::PipeCoin, Minigame::HammerBoss, Minigame::BombBoss, Minigame::FireBoss, Minigame::Boxes};
                    game_values.matchtype = MatchType::MiniGame;
                    mMatchSelectionMenu->SetMinigame(minigames[(at.mode >= 0 ? at.mode : idx) % 5]);
                    break;
                }
                case Kind::Tour:
                    game_values.matchtype = MatchType::Tour;
                    game_values.tourindex = static_cast<short>(idx % tourlist->count());
                    //--at-map: a tour by its file name
                    for (size_t i = 0; !at.map.empty() && i < tourlist->count(); i++) {
                        if (tourlist->at(i).stem().string() == at.map)
                            game_values.tourindex = static_cast<short>(i);
                    }
                    break;
                case Kind::World:
                    game_values.matchtype = MatchType::World;
                    game_values.worldindex = static_cast<short>(idx % worldlist->count());
                    for (size_t i = 0; !at.map.empty() && i < worldlist->count(); i++) {
                        if (worldlist->at(i).stem().string() == at.map)
                            game_values.worldindex = static_cast<short>(i);
                    }
                    break;
                case Kind::Tournament:
                    game_values.matchtype = MatchType::Tournament;
                    game_values.tournamentgames = 2;
                    break;
                default:
                    game_values.matchtype = MatchType::SingleGame;
                    break;
            }

            mTeamSelectMenu->ResetTeamSelect();
            game_values.tournamentcontrolteam = -1;
            SetControllingTeamForSettingsMenu(game_values.tournamentcontrolteam, false);

            phase = at.kind == Kind::Single ? 1 : 2;
            startedWith = g_autoTestMatchesDone;
            return MENU_CODE_TO_GAME_SETUP_MENU;
        }

        case 1: {
            //Single game: pick mode, goal and map in the game settings menu, then start
            const int idx = at.start + scenario - 1;
            const bool suite = determinism::active();
            const short mode = static_cast<short>((suite ? determinism::modeOf(idx) : at.mode >= 0 ? at.mode : idx) % GAMEMODE_LAST);

            mGameSettingsMenu->GameModeChanged(mode);
            game_values.gamemode = gamemodes[mGameSettingsMenu->GetCurrentGameModeID()];
            currentgamemode = mode;

            //Choose a small goal so the match can end by itself
            SModeOption* options = game_values.gamemode->GetOptions();
            game_values.gamemode->goal = options[1].iValue;
            mGameSettingsMenu->miGoalField[mode]->setCurrentValue(game_values.gamemode->goal);

            //Select the requested map, or advance the map list to cycle through all maps
            if (suite) {
                maplist->findexact(determinism::mapOf(idx).c_str(), false);
            } else if (!at.mapsFile.empty()) {
                pickListedMap(at.mapsFile);
            } else if (!at.map.empty()) {
                maplist->findexact(at.map.c_str(), false);
            } else {
                //(--at-all-maps: a map's every mode, then the next map (the first one first); else five
                //maps on each match, the modes and maps changing together)
                const int step = at.allMaps ? (scenario > 1 && idx % GAMEMODE_LAST == 0 ? 1 : 0) : 5;
                //(every mode on every map, unless --at-matches says otherwise)
                if (at.allMaps && scenario == 1 && cmd::g_autotest.matches <= 1)
                    cmd::g_autotest.matches = static_cast<int>(maplist->count()) * GAMEMODE_LAST;
                for (int k = 0; k < step; k++)
                    maplist->next(false);
            }
            mGameSettingsMenu->miMapField->LoadCurrentMap();

            printf("autotest: match %d, mode %d, map %s, %d players\n", scenario, mode, maplist->currentShortmapname().c_str(), g_sim.score_cnt);
            perfstats::reset();
            if (suite)
                determinism::matchStarting(idx);

            phase = 2;
            timer = 0;
            startedWith = g_autoTestMatchesDone;
            return MENU_CODE_START_GAME;
        }

        default: {
            if (oneShot) {
                //Back in the menu after the match (not before it: the fade into it is still the
                //menus', and with --at-speed it takes many of their ticks)
                if (g_autoTestMatchesDone == startedWith && ++timer < 6000)
                    return MENU_CODE_NONE;
                phase = 0;
                timer = 0;
                return MENU_CODE_NONE;
            }

            //Tour / world: press random menu keys until a stage starts or the main menu is reached
            if (mCurrentMenu == mMainMenu.get()) {
                phase = 0;
                timer = 0;
                return MENU_CODE_NONE;
            }

            //Tournament: its screens, deterministically
            if (at.kind == Kind::Tournament)
                return AutoTestSeriesUpdate();

            if (++timer > 6000) {
                //Stuck (e.g. unreadable tour/world file): go back to the main menu
                mCurrentMenu = mMainMenu.get();
                mCurrentMenu->ResetMenu();
                return MENU_CODE_NONE;
            }

            if (timer % 4 == 0)
                pressRandomKey(false);
            return MENU_CODE_NONE;
        }
    }
}

//---------------------------------------------------------------
// --autotest --at-match shots: screenshots of the online menus
//---------------------------------------------------------------
// A scripted walk through the main menu, the Online menu and the lobby, saving PNGs of the screen
// (see scripts/menu-screenshots.sh, which runs a host and a joiner at once). Every step waits for
// what it needs (the other peer, the match...) and times out, so a broken run still ends.

std::string MenuState::ShotsRun::pendingShot;
const int* MenuState::ShotsRun::stepNow = nullptr;

// --at-role pad: a controller played live from a file (<shots dir>/pad.txt), a command a line, read
// as lines are added to it: what a person with a controller would do, to try the menus and the
// editors with nothing else (no pointer put anywhere, no keys). In the menus, players 1 and 2's:
// the d-pad, A, B and X; in the editors, every button and both sticks (EditorInput.h's TestInput).
//   a, down*5          a press (two frames, then two let go), five of them
//   a:30               held for 30 frames
//   +a, -a             held down from now / let go (held through what follows: A and the d-pad)
//   stick l|r X Y N    a stick pushed to X, Y (-1..1) for N frames
//   wait N             N frames of nothing
//   shot NAME          a screenshot (NAME.png in the shots dir)
//   quit               the game quits (from the menus)
//   2:COMMAND          the second controller's (in the editors: someone else on this computer)
// Each command printed as it starts ("pad: <line>"), and "pad: idle" once there are none left.
namespace padscript {
struct Command {
    std::string what;
    int frames = 0;    // the press (or stick, or wait) lasts this long
    int gap = 0;       // then this long let go
    float x = 0, y = 0;
};

// A controller's commands, played in turn
struct Controller {
    std::deque<Command> queue;
    Command current;
    int left = 0;    // frames of `current` still to come (press, then gap)
    bool idle = true;
    std::set<std::string> held;
};

struct State {
    std::string path;
    long offset = 0;
    std::string partial;
    Controller controllers[2];
};
State g;

void start(const std::string& dir)
{
    g = State {};
    g.path = dir + "/pad.txt";
    if (FILE* f = fopen(g.path.c_str(), "rb")) {
        //(what's in it already is from before: only what's added counts)
        fseek(f, 0, SEEK_END);
        g.offset = ftell(f);
        fclose(f);
    }
}

void parse(std::string line)
{
    //(the second controller's)
    Controller& ctl = g.controllers[line.rfind("2:", 0) == 0 ? 1 : 0];
    if (&ctl == &g.controllers[1])
        line.erase(0, 2);
    std::istringstream in(line);
    std::string word;
    if (!(in >> word) || word[0] == '#')
        return;
    Command c;
    if (word == "wait") {
        in >> c.frames;
        c.what = "wait";
    } else if (word == "shot") {
        std::string name;
        in >> name;
        c.what = "shot " + name;
        c.frames = 1;
    } else if (word == "quit") {
        c.what = word;
        c.frames = 1;
    } else if (word == "stick") {
        std::string which;
        in >> which >> c.x >> c.y >> c.frames;
        c.what = "stick " + which;
        c.gap = 2;
    } else if (word[0] == '+' || word[0] == '-') {
        c.what = word;
        c.frames = 1;
    } else {
        int times = 1;
        c.frames = 2;
        if (const size_t star = word.find('*'); star != std::string::npos) {
            times = std::max(1, atoi(word.c_str() + star + 1));
            word.resize(star);
        }
        if (const size_t colon = word.find(':'); colon != std::string::npos) {
            c.frames = std::max(1, atoi(word.c_str() + colon + 1));
            word.resize(colon);
        }
        c.what = word;
        c.gap = 2;
        for (int k = 0; k < times; k++)
            ctl.queue.push_back(c);
        return;
    }
    ctl.queue.push_back(c);
}

void poll()
{
    FILE* f = fopen(g.path.c_str(), "rb");
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    const long end = ftell(f);
    if (end > g.offset) {
        std::string text(static_cast<size_t>(end - g.offset), '\0');
        fseek(f, g.offset, SEEK_SET);
        text.resize(fread(text.data(), 1, text.size(), f));
        g.offset += static_cast<long>(text.size());
        g.partial += text;
        size_t eol;
        while ((eol = g.partial.find('\n')) != std::string::npos) {
            std::string line = g.partial.substr(0, eol);
            g.partial.erase(0, eol + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            parse(line);
        }
    } else if (end < g.offset) {
        g.offset = end;    //(the file started over)
    }
    fclose(f);
}

// One frame: what's pressed (the buttons' names, and the sticks), and a screenshot or quit
struct Frame {
    std::set<std::string> down;
    bool pressedNow = false;    // the first frame of a command (the menus want presses)
    float lx = 0, ly = 0, rx = 0, ry = 0;
    std::string shot;
    bool quit = false;
};

Frame step(int which = 0)
{
    if (which == 0)
        poll();
    Controller& g = padscript::g.controllers[which];
    const char* tag = which == 1 ? "2:" : "";
    Frame out;
    if (g.left <= 0) {
        if (g.queue.empty()) {
            if (!g.idle) {
                printf("pad: %sidle\n", tag);
                fflush(stdout);
            }
            g.idle = true;
            out.down = g.held;
            return out;
        }
        g.idle = false;
        g.current = g.queue.front();
        g.queue.pop_front();
        g.left = g.current.frames + g.current.gap;
        printf("pad: %s%s\n", tag, g.current.what.c_str());
        fflush(stdout);
        out.pressedNow = true;
    }
    const Command& c = g.current;
    const bool pressing = g.left > c.gap;
    g.left--;
    if (c.what[0] == '+' && out.pressedNow)
        g.held.insert(c.what.substr(1));
    else if (c.what[0] == '-' && out.pressedNow)
        g.held.erase(c.what.substr(1));
    out.down = g.held;
    if (c.what.rfind("shot ", 0) == 0) {
        if (out.pressedNow)
            out.shot = c.what.substr(5);
    } else if (c.what == "quit") {
        out.quit = true;
    } else if (c.what.rfind("stick ", 0) == 0) {
        if (pressing) {
            (c.what == "stick r" ? out.rx : out.lx) = c.x;
            (c.what == "stick r" ? out.ry : out.ly) = c.y;
        }
    } else if (c.what != "wait" && c.what[0] != '+' && c.what[0] != '-' && pressing) {
        out.down.insert(c.what);
    }
    return out;
}

#ifdef SMW_HAS_EDITORS
editors::input::TestInput editorInput(editors::Editor, int, int pointer)
{
    editors::input::TestInput t;
    if (pointer > 1)
        return t;
    const Frame f = step(pointer);
    auto on = [&](const char* name) { return f.down.count(name) > 0; };
    t.a = on("a"), t.b = on("b"), t.x = on("x"), t.y = on("y");
    t.lb = on("lb"), t.rb = on("rb"), t.back = on("back"), t.start = on("start");
    t.up = on("up"), t.down = on("down"), t.left = on("left"), t.right = on("right");
    t.lt = on("lt"), t.rt = on("rt"), t.ls = on("ls"), t.rs = on("rs");
    t.lx = f.lx, t.ly = f.ly, t.rx = f.rx, t.ry = f.ry;
    t.shot = f.shot;
    return t;
}
#endif
} // namespace padscript

void MenuState::AutoTestAfterDraw()
{
    if (ShotsRun::pendingShot.empty())
        return;

    const std::string path = cmd::g_autotest.shotsDir + "/" + ShotsRun::pendingShot + ".png";
    ShotsRun::pendingShot.clear();
    if (IMG_SavePNG(screen, path.c_str()))
        printf("shots: saved %s\n", path.c_str());
    else
        printf("shots: couldn't save %s: %s\n", path.c_str(), SDL_GetError());
}

MenuCodeEnum MenuState::ShotsMenuUpdate()
{
    const cmd::AutoTestArgs& at = cmd::g_autotest;
    rollback::NetGame& net = rollback::NetGame::instance();

    static int menuFrames = 0;
    static int step = 0;
    static int t = 0;
    static bool shotTaken = false;
    ++menuFrames;
    ++t;
    //(--at-pad 1: the controller's prompts throughout, whatever the window's mouse does)
    if (at.pad)
        prompts::setLastDevice(prompts::Device::Controller);

    ShotsRun run {at, net, menuFrames, step, t, shotTaken};
    ShotsRun::stepNow = &step;
    auto next = [&run]() { run.next(); };
    auto shot = [&run](const char* name) { run.shot(name); };
    auto exitSoon = [&run]() { return run.exitSoon(); };

    if (step == 1000)
        return t > 3 ? exitSoon() : MENU_CODE_NONE;
    if (menuFrames >= at.frames)
        return exitSoon();

    run.nick = at.shotsName.empty() ? (at.shotsRole == "join" ? "Luigi" : "Mario") : at.shotsName;
    run.lobby = net.lobby();

    //--at-role pad: a controller played live from <shots dir>/pad.txt (padscript, above)
    if (at.shotsRole == "pad") {
        if (step == 0) {
            padscript::start(at.shotsDir);
#ifdef SMW_HAS_EDITORS
            editors::input::setTestDriver(padscript::editorInput, at.shotsDir, 2);
#endif
            printf("pad: reading %s/pad.txt\n", at.shotsDir.c_str());
            fflush(stdout);
            step = 1;
        }
        prompts::setLastDevice(prompts::Device::Controller);
        const padscript::Frame f = padscript::step();
        if (f.quit)
            return exitSoon();
        if (!f.shot.empty())
            shot(f.shot.c_str());
        //(players 1 and 2: the second's commands start with "2:"; X is the menus' random)
        auto press = [](const padscript::Frame& frame, COutputControl& keys) {
            if (!frame.pressedNow)
                return;
            keys.menu_up.fPressed = frame.down.count("up") > 0;
            keys.menu_down.fPressed = frame.down.count("down") > 0;
            keys.menu_left.fPressed = frame.down.count("left") > 0;
            keys.menu_right.fPressed = frame.down.count("right") > 0;
            keys.menu_select.fPressed = frame.down.count("a") > 0;
            keys.menu_cancel.fPressed = frame.down.count("b") > 0;
            keys.menu_random.fPressed = frame.down.count("x") > 0;
        };
        press(f, game_values.playerInput.outputControls[0]);
        press(padscript::step(1), game_values.playerInput.outputControls[1]);
        return MENU_CODE_NONE;
    }

    //The main menu, then the Online menu: the same start for every role
    if (step == 0) {
        if (t == 25)
            shot("01_main_menu");
        if (t == 28)
            next();
        return MENU_CODE_NONE;
    }

    //Each role's script (MenuAutoTestEditors.cpp, MenuAutoTestMenus.cpp; the host and the joiner:
    //MenuAutoTestOnline.cpp)
#ifdef SMW_HAS_EDITORS
    if (const std::optional<MenuCodeEnum> code = ShotsEditorRoles(run))
        return *code;
#endif
    if (const std::optional<MenuCodeEnum> code = ShotsMenuRoles(run))
        return *code;
    return ShotsOnlineRoles(run);
}

// ---- ShotsRun: the script's steps

void MenuState::ShotsRun::next()
{
    ++step;
    t = 0;
    shotTaken = false;
}

void MenuState::ShotsRun::shot(const char* name)
{
    printf("shots: %s\n", name);
    ShotsRun::pendingShot = name;
}

MenuCodeEnum MenuState::ShotsRun::exitSoon()
{
    //Leave the lobby tidily, then quit
    if (net.active())
        net.leave();
    return MENU_CODE_EXIT_APPLICATION;
}

bool MenuState::ShotsRun::timedOut(int limit, const char* what)
{
    if (t < limit)
        return false;
    printf("shots: timed out waiting for %s (step %d)\n", what, step);
    shot("zz_timeout");
    step = 1000;
    t = 0;
    return true;
}
