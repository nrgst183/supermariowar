/* This file is part of SMW.

    SMW is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 2 of the License, or
    (at your option) any later version.

    SMW is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with SMW.  If not, see <http://www.gnu.org/licenses/>. */

#include "CmdArgs.h"
#ifdef SMW_DISCORD
#include "ActivityControls.h"
#endif
#include "DebugProfile.h"
#include "Determinism.h"
#include "eyecandy.h"
#include "FileList.h"
#include "LoadLog.h"
#include "GameMode.h"
#include "GameValues.h"
#include "GSGameplay.h"
#include "GSMenu.h"
#include "ui/InputPrompts.h"
#include "map.h"
#include "MapList.h"
#include "path.h"
#include "Platform.h"
#include "player.h"
#include "RandomNumberGenerator.h"
#include "ui/SmwTheme.h"
#include "ResourceManager.h"
#include "sfx.h"
#include "SimulationState.h"
#include "TilesetManager.h"
#include "rollback/NetGame.h"
#include "rollback/Snapshot.h"
#include "gamemodes/BonusHouse.h"
#include "gamemodes/CaptureTheFlag.h"
#include "gamemodes/CardCollection.h"
#include "gamemodes/Chase.h"
#include "gamemodes/Chicken.h"
#include "gamemodes/Classic.h"
#include "gamemodes/Coins.h"
#include "gamemodes/Domination.h"
#include "gamemodes/Eggs.h"
#include "gamemodes/Frag.h"
#include "gamemodes/Frenzy.h"
#include "gamemodes/Greed.h"
#include "gamemodes/Health.h"
#include "gamemodes/Jail.h"
#include "gamemodes/KingOfTheHill.h"
#include "gamemodes/MiniBoss.h"
#include "gamemodes/MiniBoxes.h"
#include "gamemodes/MiniPipe.h"
#include "gamemodes/MapMaker.h"
#include "gamemodes/Owned.h"
#include "gamemodes/Race.h"
#include "gamemodes/ShyGuyTag.h"
#include "gamemodes/Star.h"
#include "gamemodes/Stomp.h"
#include "gamemodes/Survival.h"
#include "gamemodes/Tag.h"
#include "gamemodes/TimeLimit.h"

#include "FPSLimiter.h"
#include "GSSplashScreen.h"
#include "joystick.h"

#include <algorithm>
#include <format>
#include <memory>
#include <string>
#include <ctime>
#include <cmath>
#if defined(__linux__)
#include <dlfcn.h>
#include <time.h>
#endif
#include <cstdlib>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#ifdef _MSC_VER
#if _MSC_VER >= 1400
    #include <stdio.h>
    FILE _iob[] = {*stdin, *stdout, *stderr};
    extern "C" FILE * __cdecl __iob_func(void) { return _iob; }
#endif
#endif

#include <SDL3/SDL_main.h>
#include "CrashReport.h"

//now it's really time for an "engine" (aka resource manager)

//------ system stuff ------
SDL_Surface		*screen = nullptr;		//for gfx (maybe the gfx system should be improved -> resource manager)
SDL_Surface		*blitdest = nullptr;	//the destination surface for all drawing (can be swapped from screen to another surface)

short			x_shake = 0;
short			y_shake = 0;

//------ game relevant stuff ------
// (the simulation state, g_sim, is defined in GSGameplay.cpp)

//Locations for swirl spawn effects
short g_iSwirlSpawnLocations[4][2][25];

// Non-owning views; the objects are owned by ownedGameModes below
CGameMode			*gamemodes[GAMEMODE_LAST];
CGM_Bonus			*bonushousemode = nullptr;
CGM_Pipe_MiniGame	*pipegamemode = nullptr;
CGM_Boss_MiniGame	*bossgamemode = nullptr;
CGM_Boxes_MiniGame	*boxesgamemode = nullptr;

namespace {
// Owns every game mode object, in creation order.
std::vector<std::unique_ptr<CGameMode>> ownedGameModes;

template<typename T>
T* createGameMode()
{
    auto mode = std::make_unique<T>();
    T* view = mode.get();
    ownedGameModes.push_back(std::move(mode));
    rollback::registerGameMode(view, sizeof(T));  // its match state is part of rollback snapshots
    return view;
}

// --at-shot-every: a PNG of the screen every N drawn frames of a match
// (for reviewing overlays and CPU behaviour; the files are numbered)
void autoScreenshot()
{
    static int drawn = 0;
    static int saved = 0;
    if (cmd::g_autotest.shotEvery <= 0 || cmd::g_autotest.shotDir.empty() || game_values.appstate != AppState::Game)
        return;
    if (cmd::g_autotest.shotTicks) {
        // Every N simulation ticks, on the first frame drawn after that tick (for comparing
        // frame rate modes: the same tick must look the same however often we draw)
        static int lastTick = -1;
        if (g_sim.tick == lastTick || g_sim.tick % cmd::g_autotest.shotEvery != 0)
            return;
        lastTick = g_sim.tick;
        gfx_save_screenshot(std::format("{}/tick_{:06d}.png", cmd::g_autotest.shotDir, g_sim.tick));
        return;
    }
    if (++drawn % cmd::g_autotest.shotEvery != 0)
        return;
    gfx_save_screenshot(std::format("{}/shot_{:04d}.png", cmd::g_autotest.shotDir, saved++));
}

void destroyGameModes()
{
    // Destroy in creation order
    for (std::unique_ptr<CGameMode>& mode : ownedGameModes)
        mode.reset();
    ownedGameModes.clear();

    std::fill(std::begin(gamemodes), std::end(gamemodes), nullptr);
    bonushousemode = nullptr;
    pipegamemode = nullptr;
    bossgamemode = nullptr;
    boxesgamemode = nullptr;
}
} // namespace

short currentgamemode = 0;

//*************************************
//  MAIN LOOP
//*************************************

// --at-perf: what the matches cost, the ticks and the frames (drawing, then showing it), in this
// thread's CPU time where there is one (runs side by side don't count each other's)
namespace perfstats {
namespace {
struct Part {
    double total = 0, worst = 0;
    long count = 0;
    void add(double ns)
    {
        total += ns;
        worst = ns > worst ? ns : worst;
        count++;
    }
};
Part s_tick, s_draw, s_flip;
unsigned long long s_pixels0 = 0, s_fills0 = 0, s_blits0 = 0;

double nowNs()
{
#if defined(__linux__)
    timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e9 + static_cast<double>(ts.tv_nsec);
#else
    return static_cast<double>(SDL_GetTicksNS());
#endif
}

// The pixel counts of work/perf/blitcount.so, when it's preloaded
unsigned long long counter(const char* name)
{
#if defined(__linux__)
    const auto* p = static_cast<const unsigned long long*>(dlsym(RTLD_DEFAULT, name));
    return p ? *p : 0;
#else
    (void)name;
    return 0;
#endif
}
} // namespace

bool inMatch()
{
    //(the menus too, for --at-role menuperf, which reports a screen at a time; otherwise the match
    //alone: its loading, in the menu, is not the match)
    const GameState* state = GameStateManager::instance().currentState;
    const bool menus = cmd::g_autotest.shotsRole == "menuperf" || cmd::g_autotest.shotsRole == "modeperf";
    return cmd::g_autotest.enabled && cmd::g_autotest.perf && (state == &GameplayState::instance() || (menus && state == &MenuState::instance()));
}

void reset()
{
    s_tick = s_draw = s_flip = Part();
    s_pixels0 = counter("smw_blit_pixels");
    s_fills0 = counter("smw_fill_pixels");
    s_blits0 = counter("smw_blits");
}

void report(const std::string& map, int mode)
{
    if (!cmd::g_autotest.perf)
        return;
    const long frames = s_draw.count > 0 ? s_draw.count : 1;
    printf("perf: mode %d ticks %ld tick_avg_us %.1f tick_max_us %.1f frames %ld draw_avg_us %.1f draw_max_us %.1f flip_avg_us %.1f "
           "blit_px_per_frame %.0f fill_px_per_frame %.0f blits_per_frame %.1f map %s\n",
        mode, s_tick.count, s_tick.count ? s_tick.total / s_tick.count / 1e3 : 0.0, s_tick.worst / 1e3, s_draw.count,
        s_draw.total / frames / 1e3, s_draw.worst / 1e3, s_flip.count ? s_flip.total / s_flip.count / 1e3 : 0.0,
        static_cast<double>(counter("smw_blit_pixels") - s_pixels0) / frames, static_cast<double>(counter("smw_fill_pixels") - s_fills0) / frames,
        static_cast<double>(counter("smw_blits") - s_blits0) / frames, map.c_str());
    fflush(stdout);
    reset();
}
} // namespace perfstats

#ifdef __EMSCRIPTEN__
void gameloop_frame();
#endif

void gameloop()
{
    SplashScreenState::instance().init();
    GameStateManager::instance().currentState = &SplashScreenState::instance();

#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop(gameloop_frame, 0, 1);
}


void gameloop_frame()
#else
    while (game_values.appstate != AppState::Quit)
#endif
    {
        // Fixed timestep: run the ticks that are due, then render once
        FPSLimiter& limiter = FPSLimiter::instance();
        int ticks = limiter.frameStart();
        //(--at-speed: a match's ticks several at a time, drawn once)
        //(the everything test's menus too: its stages are mostly menus between matches)
        if (cmd::g_autotest.enabled && cmd::g_autotest.speed > 1 && ticks > 0 &&
            (GameStateManager::instance().currentState == &GameplayState::instance() ||
             (cmd::g_autotest.everything && GameStateManager::instance().currentState == &MenuState::instance())))
            ticks *= cmd::g_autotest.speed;

        // Rollback netplay (--net-*): starts once everything is loaded, then
        // handles the network every iteration
        rollback::NetGame& net = rollback::NetGame::instance();
        if (cmd::g_net.enabled() && !net.active() && GameStateManager::instance().currentState == &MenuState::instance()) {
            if (!net.init(cmd::g_net))
                game_values.appstate = AppState::Quit;
        }
        net.pump();

        for (int i = 0; i < ticks && game_values.appstate != AppState::Quit; i++) {
            const bool measured = perfstats::inMatch();
            const double t0 = measured ? perfstats::nowNs() : 0;
            prof::Scope profile(prof::Section::Update);
            GameState* const ticking = GameStateManager::instance().currentState;
            ticking->setDrawsThisTick(i + 1 == ticks);
            ticking->update();
            ticking->setDrawsThisTick(true);
            if (measured && perfstats::inMatch())
                perfstats::s_tick.add(perfstats::nowNs() - t0);
        }
        if (prof::on()) {
            prof::count(prof::Counter::Ticks, ticks);
            size_t objects = g_sim.noncolcontainer.list().size();
            for (const CObjectContainer& container : g_sim.objectcontainer)
                objects += container.list().size();
            prof::count(prof::Counter::Objects, static_cast<int>(objects));
            size_t candy = 0;
            for (const CEyecandyContainer& container : eyecandy)
                candy += container.count();
            prof::count(prof::Counter::Eyecandy, static_cast<int>(candy));
        }

        GameState* state = GameStateManager::instance().currentState;
        if (cmd::g_autotest.enabled && cmd::g_autotest.norender) {
            // Headless test runs: skip drawing entirely (and wait for the next tick when paced)
            limiter.idle();
        } else if (limiter.shouldRender(ticks, state->rendersBetweenTicks())) {
            const bool measured = perfstats::inMatch();
            double t0 = measured ? perfstats::nowNs() : 0;
            if (state->rendersBetweenTicks()) {
                prof::Scope profile(prof::Section::Draw);
                state->render(limiter.alpha());
            }
            if (measured) {
                const double t1 = perfstats::nowNs();
                perfstats::s_draw.add(t1 - t0);
                t0 = t1;
            }

            limiter.beforeFlip();
            autoScreenshot();
            gfx_flipscreen();
            if (measured)
                perfstats::s_flip.add(perfstats::nowNs() - t0);
            limiter.afterFlip();
        } else {
            limiter.idle();
        }
    }

#ifndef __EMSCRIPTEN__
}
#endif

void create_globals()
{
    // this instance will contain the other relevant objects
    rm = new CResourceManager();
    theme::init(rm);
    // delete these or use boost GC shared_ptr

    g_map = new CMap();

    filterslist = new FiltersList();
    loadlog::mark("start");
    maplist = new MapList(false);
    loadlog::mark("map list");

    if (maplist->isEmpty()) {
        throw "Empty map directory!";
    }

    skinlist = new SkinList();
    musiclist = new MusicList();
    worldmusiclist = new WorldMusicList();
    soundpacklist = new SoundsList();
    announcerlist = new AnnouncerList();
    tourlist = new TourList();
    worldlist = new WorldList();
    loadlog::mark("skin, music, sound, announcer, tour and world lists");

    menugraphicspacklist = new GraphicsList();
    worldgraphicspacklist = new GraphicsList();
    gamegraphicspacklist = new GraphicsList();

    //(the announcer: its list's default, the Unreal one: AnnouncerList)
    musiclist->setCurrent(0);
    worldmusiclist->setCurrent(0);
    menugraphicspacklist->setCurrentIndex(0);
    worldgraphicspacklist->setCurrentIndex(0);
    gamegraphicspacklist->setCurrentIndex(0);
    soundpacklist->setCurrentIndex(0);

    g_sim.players.reserve(4);

    try {
        UpdateMusicWithOverrides(*musiclist, *worldmusiclist);
    } catch (const std::exception& ex) {
        throw std::format("ERROR: Could not load music overrides: {}", ex.what());
    }
    loadlog::mark("graphics pack lists, music overrides");
}

void create_gamemodes()
{
    //set game modes
    gamemodes[0] = createGameMode<CGM_Classic>();
    gamemodes[1] = createGameMode<CGM_Frag>();
    gamemodes[2] = createGameMode<CGM_TimeLimit>();
    gamemodes[3] = createGameMode<CGM_Jail>();
    gamemodes[4] = createGameMode<CGM_Coins>();
    gamemodes[5] = createGameMode<CGM_Stomp>();
    gamemodes[6] = createGameMode<CGM_Eggs>();
    gamemodes[7] = createGameMode<CGM_CaptureTheFlag>();
    gamemodes[8] = createGameMode<CGM_Chicken>();
    gamemodes[9] = createGameMode<CGM_Tag>();
    gamemodes[10] = createGameMode<CGM_Star>();
    gamemodes[11] = createGameMode<CGM_Domination>();
    gamemodes[12] = createGameMode<CGM_KingOfTheHill>();
    gamemodes[13] = createGameMode<CGM_Race>();
    gamemodes[14] = createGameMode<CGM_Owned>();
    gamemodes[15] = createGameMode<CGM_Frenzy>();
    gamemodes[16] = createGameMode<CGM_Survival>();
    gamemodes[17] = createGameMode<CGM_Greed>();
    gamemodes[18] = createGameMode<CGM_Health>();
    gamemodes[19] = createGameMode<CGM_Collection>();
    gamemodes[20] = createGameMode<CGM_Chase>();
    gamemodes[21] = createGameMode<CGM_ShyGuyTag>();
    gamemodes[22] = createGameMode<CGM_MapMaker>();

    currentgamemode = 0;
    game_values.gamemode = gamemodes[currentgamemode];

    //Special modes
    bonushousemode = createGameMode<CGM_Bonus>();
    pipegamemode = createGameMode<CGM_Pipe_MiniGame>();
    bossgamemode = createGameMode<CGM_Boss_MiniGame>();
    boxesgamemode = createGameMode<CGM_Boxes_MiniGame>();
}

void init_spawnlocations()
{
        //Calculate the swirl spawn effect locations
    float spawnradius = 100.0f;
    float spawnangle = 0.0f;

    for (short i = 0; i < 25; i++) {
        g_iSwirlSpawnLocations[0][0][i] = static_cast<short>(spawnradius * cos(spawnangle));
        g_iSwirlSpawnLocations[0][1][i] = static_cast<short>(spawnradius * sin(spawnangle));

        float angle = spawnangle + HALF_PI;
        g_iSwirlSpawnLocations[1][0][i] = static_cast<short>(spawnradius * cos(angle));
        g_iSwirlSpawnLocations[1][1][i] = static_cast<short>(spawnradius * sin(angle));

        angle = spawnangle + PI;
        g_iSwirlSpawnLocations[2][0][i] = static_cast<short>(spawnradius * cos(angle));
        g_iSwirlSpawnLocations[2][1][i] = static_cast<short>(spawnradius * sin(angle));

        angle = spawnangle + THREE_HALF_PI;
        g_iSwirlSpawnLocations[3][0][i] = static_cast<short>(spawnradius * cos(angle));
        g_iSwirlSpawnLocations[3][1][i] = static_cast<short>(spawnradius * sin(angle));

        spawnradius -= 4.0f;
        spawnangle += 0.1f;
    }
}

//*************************************
//  PROGRAM ENTRY POINT
//*************************************

void main_game();

int main(int argc, char *argv[])
{
    installCrashReport();    //(a crash: its stack trace in the log)
    const cmd::Args cmd = cmd::parse_args(argc, argv);
    if (!cmd.success) {
        return 1;
    }
    if (cmd.show_help) {
        cmd::print_help(TITLESTRING, GIT_REVISION);
        return 0;
    }
    if (cmd.debug) {
        cmd::show_windows_console();
    }
    if (!cmd.data_root.empty())
        RootDataDirectory = cmd.data_root;
    if (cmd.lowMemory)
        platform::setLowMemory(true);
    //(the all-checks run, --at-match everything with it: the determinism test after the stages)
    //(--at-all-maps: every map and mode first, the determinism test after them, see MenuAutoTest)
    if (!cmd::g_autotest.everything && !cmd::g_autotest.allMaps)
        determinism::configure();

    try {
        main_game();
    }
    catch (const char* what) {
        gfx_show_catched_error(what);
        return 1;
    }
    catch (const std::string& ex) {
        gfx_show_catched_error(ex);
        return 1;
    }
    catch (const std::exception& ex) {
        gfx_show_catched_error(ex.what());
        return 1;
    }
    catch (...) {
        gfx_show_catched_error({});
        return 1;
    }

    //(an auto-play run's report: the stages (--at-match everything), the memory and the errors; in
    //smw_test_report.txt in the settings folder, and shown (the Xbox: until a button, no console))
    if (cmd::g_autotest.enabled && !determinism::active() && !g_autoTestStageReport.empty()) {
        const std::string report = g_autoTestStageReport + platform::memoryReport() + "\n" + platform::errorReport();
        const std::string file = writablePath("smw_test_report.txt");
        if (FILE* out = fopen(file.c_str(), "wb")) {
            fwrite(report.data(), 1, report.size(), out);
            fclose(out);
        }
        platform::showReport("Auto-play done", "The test's report (also in " + file + ")", report);
    }
    //(the determinism test: 0 only if every checksum matched)
    if (determinism::active())
        return determinism::finished() && determinism::passed() ? 0 : 2;
    if (cmd::g_autotest.everything && cmd::g_autotest.determinism > 0)
        return determinism::passed() ? 0 : 2;
    return 0;
}

void main_game()
{
    printf("-------------------------------------------------------------------------------\n");
    printf(" %s %s %s\n", TITLESTRING, GIT_REVISION, GIT_DATE);
    printf("-------------------------------------------------------------------------------\n");
    printf("\n---------------- startup ----------------\n");

    // All gameplay randomness comes from the simulation state's generator
    RandomNumberGenerator::bindGameplay(&g_sim.rng);

    App::registerSdlMetadata(TITLESTRING);
    ensureSettingsDir();
    create_globals();

    gfx_init(App::screenWidth, App::screenHeight, false);		//initialize the graphics (SDL)
    blitdest = screen;
    loadlog::mark("graphics init");

#if	0
    //Comment this in to performance test the preview map loading
    MI_MapField * miMapField = new MI_MapField(&rm->spr_selectfield, 70, 165, "Map", 500, 120);

    for (int k = 0; k < 100; k++) {
        game_values.playerInput.outputControls[3].menu_right.fPressed = true;
        miMapField->SendInput(&game_values.playerInput);
    }

    return 0;
#endif

    sfx_init();                     //init the sound system
    JoystickManager::instance().init();
    loadlog::mark("sound and controllers init");

    //currently this only sets the title, not the icon.
    //setting the icon isn't implemented in sdl ->  i'll ask on the mailing list
    gfx_settitle(std::format("{} {} {}", TITLESTRING, GIT_REVISION, GIT_DATE).c_str());
    SDL_HideCursor();

    printf("\n---------------- loading ----------------\n");

    game_values.init();

    create_gamemodes();

    //(the determinism test: the default settings, the same on every machine; the all-checks run's too,
    //whose determinism test comes after its other stages)
    const bool allChecks = cmd::g_autotest.everything && cmd::g_autotest.determinism > 0;
    if (!determinism::active() && !allChecks)
        game_values.ReadConfig();
#ifdef SMW_DISCORD
    discord::setUpControls();    //(the Activity's keys and the player's Discord name)
#endif
    loadlog::mark("game values, modes, settings");
    //(an auto-play run: the last run's reports gone, so what's there after it is this run's own; the
    //Xbox's crash report is in the same folder, T:)
    if (cmd::g_autotest.enabled) {
        for (const char* old : {"smw_test_report.txt", "determinism_checksums.txt", "determinism_result.txt", "crash_report.txt",
                 "alloc_dump_menu.txt", "alloc_dump_game.txt", "alloc_dump_menu_after.txt"})
            std::remove(writablePath(old).c_str());
    }
    if (cmd::g_autotest.enabled && cmd::g_autotest.prompts >= 0)
        game_values.buttonprompts = static_cast<short>(cmd::g_autotest.prompts);
    if (cmd::g_autotest.enabled && cmd::g_autotest.mmStart >= 0)
        game_values.mapmaker.start = static_cast<short>(cmd::g_autotest.mmStart);
    if (cmd::g_autotest.enabled && cmd::g_autotest.mmBlank >= 0)
        game_values.mapmaker.blank = static_cast<short>(cmd::g_autotest.mmBlank);
    if (cmd::g_autotest.enabled && cmd::g_autotest.itemRespawn >= 0)
        game_values.itemrespawntime = static_cast<short>(cmd::g_autotest.itemRespawn);
    if (cmd::g_autotest.enabled && cmd::g_autotest.pad)
        prompts::setLastDevice(prompts::Device::Controller);
    if (cmd::g_autotest.enabled && cmd::g_autotest.colors >= 0)
        game_values.overlaycolors = static_cast<short>(cmd::g_autotest.colors);

    // Online, every peer must run at the normal speed: pace --autotest runs
    if (cmd::g_net.enabled() && cmd::g_autotest.enabled && cmd::g_autotest.realtime == 0)
        cmd::g_autotest.realtime = 3;

    // The --autotest harness runs unthrottled (see FPSLimiter), unless measuring the frame pacing
    if (cmd::g_autotest.realtime > 0) {
        //(2: Uncapped; 1, and 3 (once 62.5 FPS), VSync)
        const FrameRateMode mode = cmd::g_autotest.realtime == 2 ? FrameRateMode::Uncapped : FrameRateMode::VSync;
        game_values.framelimiter = static_cast<short>(mode);
    }

    //Assign the powerup weights to the selected preset
    for (short iPowerup = 0; iPowerup < NUM_POWERUPS; iPowerup++) {
        game_values.powerupweights[iPowerup] = game_values.allPowerupPresets[game_values.poweruppreset][iPowerup];
    }

    //(a TV's overscan: the picture smaller, as the Graphics options say)
    //(the Xbox: the Resolution option's, if it isn't the best; the determinism test's run: 480 lines, the
    //least for each frame to scale and send out)
    platform::setVideoMode(determinism::active() ? 480 : game_values.videomode);
    gfx_setpicturesize(game_values.screensize, game_values.screenx, game_values.screeny, game_values.screenw, game_values.screenh);
    if (game_values.fullscreen) {
        gfx_changefullscreen(true);
        blitdest = screen;
    }
    //(the window's size, unless a test run keeps it small; and the mouse pointer)
    if (!cmd::g_autotest.enabled)
        gfx_setwindowsize(game_values.windowsize);
    gfx_setcursorstyle(game_values.cursorstyle);

    init_spawnlocations();

    //Load the gfx color palette
    try {
        gfx_loadpalette(convertPath("gfx/packs/palette.png", gamegraphicspacklist->currentPath()));
    } catch (const std::string& err) {
        printf("\nwarning: %s -> falling back to BMP\n", err.c_str());
        gfx_loadpalette(convertPath("gfx/packs/palette.bmp", gamegraphicspacklist->currentPath()));
    }

    // Gameplay randomness is seeded from the clock (netplay reseeds it with a
    // shared seed before each match); cosmetic randomness seeds itself.
    RandomNumberGenerator::gameplay().seedFromTime();

    if (cmd::g_autotest.enabled && cmd::g_autotest.seed != 0) {
        RandomNumberGenerator::gameplay().seed(static_cast<uint32_t>(cmd::g_autotest.seed));
        //(the cosmetic one too: a test run looks the same every time, screenshots included)
        RandomNumberGenerator::cosmetic().seed(static_cast<uint32_t>(cmd::g_autotest.seed) ^ 0x5bd1e995u);
    }

    if (cmd::g_autotest.enabled) {
        // Debug builds turn suicide kills off by default (see GameValues.cpp);
        // use the release value so Debug and Release test runs are comparable
        game_values.suicidetime = 310;
        if (cmd::g_autotest.cpuLevel >= 0 && cmd::g_autotest.cpuLevel <= 4)
            game_values.cpudifficulty = static_cast<short>(cmd::g_autotest.cpuLevel);
    }

    //**********************************************************

    gameloop(); // all the game logic happens here

    //**********************************************************

    printf("\n---------------- shutdown ----------------\n");

    rollback::NetGame::instance().shutdown();

    destroyGameModes();

    JoystickManager::instance().shutdown();
    sfx_close();
    gfx_close();

    // release all resources
    delete rm;
}
