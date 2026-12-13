// The gameplay state's --autotest harness (GSGameplay.h): the made-up humans' input, the lag test,
// the match's frame limit, the series matches the limit ended

#include "CpuDriver.h"
#include "GSGameplay.h"

#include "CmdArgs.h"
#include "Determinism.h"
#include "NetSimPass.h"
#include "Platform.h"
#include "path.h"
#include "GameValues.h"
#include "GSMenu.h"
#include "map.h"
#include "MapList.h"
#include "ResourceManager.h"
#include "SimulationState.h"
#ifndef NETWORK_DISABLED
#include "rollback/EnetTransport.h"
#endif
#include "rollback/StateChecksum.h"
#include "rollback/SyncTest.h"
#include "gamemodes/Tag.h"

#include <format>
#include <string>
#include <algorithm>

#include "GSGameplayInternal.h"

namespace perfstats {
void reset();
void report(const std::string& map, int mode);
}

static int autoTestFrames = 0;
static int autoTestOverFrames = 0;

namespace {
// --at-humans: random but plausible input for the "human" players, made
// outside the simulation the way a netplay peer's input would arrive.
struct HumanBot {
    uint8_t direction = 0;
    int directionTicks = 0;
    bool turbo = false;
    int jumpTicks = 0;
    int downTicks = 0;

    // `next(max)` is a random number below max
    template <typename Next>
    uint8_t step(Next&& next)
    {
        if (--directionTicks <= 0) {
            const int r = next(10);
            direction = r < 4 ? InputBit::Right : (r < 8 ? InputBit::Left : 0);
            directionTicks = 10 + next(80);
            turbo = next(3) != 0;
        }

        if (jumpTicks > 0)
            --jumpTicks;
        else if (next(25) == 0)
            jumpTicks = 1 + next(30);

        if (downTicks > 0)
            --downTicks;
        else if (next(150) == 0)
            downTicks = 5 + next(40);

        uint8_t byte = direction;
        if (turbo)
            byte |= InputBit::Turbo;
        if (jumpTicks > 0)
            byte |= InputBit::Jump;
        if (downTicks > 0)
            byte |= InputBit::Down;
        if (next(120) == 0)
            byte |= InputBit::Powerup;
        return byte;
    }
};

//xorshift32
int nextRandom(uint32_t& state, int max)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<int>(state % static_cast<uint32_t>(max));
}

// Offline: one generator for all human players, seeded from --at-seed
// The Map Maker: an auto-play human builds a while now and then (its random buttons paint, erase,
// page the palette), so that the sync tests, the online tests and replays go through the building too
template <typename Next>
uint8_t mapMakerBotByte(int slot, uint8_t byte, Next&& next)
{
    if (!game_values.gamemode || game_values.gamemode->gamemode != game_mode_mapmaker)
        return byte;
    //(the host gives everyone the right to build first, by its commands: 0xF8 | on | slot)
    const int host = matchedit::hostSlot();
    if (slot == host && g_sim.tick >= 20 && g_sim.tick < 24) {
        const int target = g_sim.tick - 20;
        if (target != host && game_values.playercontrol[target] == ControlHuman)
            return static_cast<uint8_t>(0xF8 | 4 | target);
    }
    const int phase = (g_sim.tick + slot * 37) % 300;
    if (matchedit::building(slot)) {
        if (phase == 250)
            return 0xC0;    //(done)
        byte = static_cast<uint8_t>(byte | (next(3) == 0 ? 0x20 : 0) | (next(16) == 0 ? 0x40 : 0) | (next(16) == 1 ? 0x80 : 0));
        return byte == 0xC0 ? 0x40 : byte;
    }
    return phase == 100 ? static_cast<uint8_t>(byte | 0x40) : byte;    //(Back: building)
}

} // namespace

InputFrame autoTestHumanInput()
{
    static HumanBot bots[4];
    static uint32_t state = 0x9e3779b9u ^ static_cast<uint32_t>(cmd::g_autotest.seed);
    auto next = [](int max) { return nextRandom(state, max); };

    InputFrame input;
    for (int i = 0; i < INPUT_MAX_PLAYERS; i++) {
        if (game_values.playercontrol[i] != ControlHuman)
            continue;
        input.players[i] = mapMakerBotByte(i, bots[i].step(next), next);
    }
    return input;
}

// Online: each local human player has its own generator, seeded from
// --at-seed and the slot, so that the players of different peers differ
uint8_t autoTestNetHumanInput(int slot)
{
    static HumanBot bots[4];
    static uint32_t states[4] = {};
    uint32_t& state = states[slot];
    if (state == 0)
        state = (0x9e3779b9u ^ static_cast<uint32_t>(cmd::g_autotest.seed + 1 + slot) * 2654435761u) | 1u;
    auto next = [&state](int max) { return nextRandom(state, max); };
    return mapMakerBotByte(slot, bots[slot].step(next), next);
}

// --at-lagtest: the first local player's input: still until it's stood on the ground a while, then
// jump held; lagTestCheck (after the frame's ticks and run-ahead: the state drawn) counts the frames
// until the player is seen going up
struct LagTest {
    int frame = 0;          // update()s
    int phase = 0;          // 0 standing still, 1 jump pressed (waiting to see it), 2 resting after
    int still = 0, rest = 0;
    int pressFrame = 0;
    Uint64 pressNs = 0;
    float baseY = 0;
    int samples = 0, sumFrames = 0, minFrames = 1000, maxFrames = 0;
    double sumMs = 0;
    int slot = -1;
};
LagTest s_lag;

uint8_t lagTestInput(int slot)
{
    LagTest& lt = s_lag;
    if (lt.slot < 0)
        lt.slot = slot;
    if (slot != lt.slot)
        return 0;
    lt.frame++;
    CPlayer* player = GetPlayerFromGlobalID(slot);
    if (lt.samples >= cmd::g_autotest.lagtest || !player)
        return 0;
    if (lt.phase == 2) {
        if (++lt.rest > 40)
            lt.phase = 0;
        return 0;
    }
    if (lt.phase == 0) {
        //(on the ground: ready, and not moved up or down a while)
        const float y = player->renderPosition().fy;
        lt.still = player->isready() && y == lt.baseY ? lt.still + 1 : 0;
        lt.baseY = y;
        if (lt.still < 30)
            return 0;
        lt.phase = 1;
        lt.pressFrame = lt.frame;
        lt.pressNs = SDL_GetTicksNS();
        lt.baseY = player->renderPosition().fy;
    }
    return InputBit::Jump;
}

void lagTestCheck(int inputDelay, int runAhead)
{
    LagTest& lt = s_lag;
    if (lt.phase != 1 || lt.slot < 0)
        return;
    CPlayer* player = GetPlayerFromGlobalID(lt.slot);
    const int frames = lt.frame - lt.pressFrame;
    if (!player || frames > 60) {
        lt.phase = 2;    //(it couldn't jump: not counted)
        lt.rest = 0;
        return;
    }
    if (player->renderPosition().fy > lt.baseY - 0.5f)
        return;
    const double ms = static_cast<double>(SDL_GetTicksNS() - lt.pressNs) / 1e6;
    lt.samples++;
    lt.sumFrames += frames;
    lt.sumMs += ms;
    lt.minFrames = std::min(lt.minFrames, frames);
    lt.maxFrames = std::max(lt.maxFrames, frames);
    printf("lagtest: jump %d seen %d frames after the press (%.1f ms) | input delay %d, run-ahead %d\n", lt.samples, frames, ms,
        inputDelay, runAhead);
    if (lt.samples == cmd::g_autotest.lagtest)
        printf("lagtest: average %.2f frames (%.1f ms), %d to %d, over %d jumps | input delay %d, run-ahead %d\n",
            static_cast<double>(lt.sumFrames) / lt.samples, lt.sumMs / lt.samples, lt.minFrames, lt.maxFrames, lt.samples, inputDelay, runAhead);
    lt.phase = 2;
    lt.rest = 0;
}

namespace {

// Cheap FNV-1a checksum of the simulation state the --autotest harness prints
// ("atsum:" lines), so that two runs can be compared beyond the match results
uint32_t autoTestChecksum()
{
    uint32_t hash = 2166136261u;
    auto mix = [&hash](const void* data, size_t size) {
        const auto* bytes = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < size; i++)
            hash = (hash ^ bytes[i]) * 16777619u;
    };
    auto mixInt = [&mix](int value) { mix(&value, sizeof(value)); };
    auto mixFloat = [&mix](float value) { mix(&value, sizeof(value)); };

    const RandomNumberGenerator::State& rng = g_sim.rng.state();
    mix(rng.words.data(), sizeof(rng.words));
    mixInt(rng.index);

    for (const CPlayer* player : g_sim.players) {
        mixInt(player->getGlobalID());
        mixInt(player->leftX());
        mixInt(player->topY());
        mixFloat(player->getVelX());
        mixFloat(player->getVelY());
        mixInt(player->isdead());
    }

    for (short i = 0; i < g_sim.score_cnt; i++) {
        mixInt(g_sim.score[i].score);
        for (short subscore : g_sim.score[i].subscore)
            mixInt(subscore);
    }

    for (const CObjectContainer* container : {&g_sim.noncolcontainer, &g_sim.objectcontainer[0], &g_sim.objectcontainer[1], &g_sim.objectcontainer[2]}) {
        mixInt(static_cast<int>(container->list().size()));
        for (const std::unique_ptr<CObject>& obj : container->list()) {
            mixInt(obj->x());
            mixInt(obj->y());
        }
    }

    mixFloat(game_values.flags.gamewindx);
    mixInt(game_values.screenfade);
    mixInt(g_sim.countdownState);
    return hash;
}
} // namespace

// A match starts: its frame counts from 0
void resetAutoTestFrames()
{
    autoTestFrames = 0;
    autoTestOverFrames = 0;
    if (determinism::networkPass(g_autoTestMatchesDone))
        netsim::start(determinism::recordedInputs(g_autoTestMatchesDone));
    else
        netsim::stop();
}

// Opt-in --autotest harness: ends the match after a frame limit (or shortly
// after it is over). Returns true if it ended the match.
bool GameplayState::updateAutoTest()
{
    if (!cmd::g_autotest.enabled)
        return false;

    ++autoTestFrames;
    if (game_values.gamemode->gameover)
        ++autoTestOverFrames;
    //(--at-alloc-dump: the allocations written out 10 s into the first match)
    if (cmd::g_autotest.allocDump && g_autoTestMatchesDone == 0 && autoTestFrames == 600)
        platform::dumpAllocations(writablePath("alloc_dump_game.txt"), "game");
    //(--at-role matchedit: the editor in the match, worked by a script; it has the frame while editing)
    if (cmd::g_autotest.kind == cmd::AutoTestArgs::Kind::Shots && cmd::g_autotest.shotsRole == "matchedit" && autoTestEditScript(autoTestFrames))
        return true;
    //(the memory test's editors: the Map Maker built at random while it plays)
    if (cmd::g_autotest.everything && cmd::g_autotest.kind == cmd::AutoTestArgs::Kind::Editors)
        autoTestRandomBuild(autoTestFrames);
    if (cmd::g_autotest.everything && cmd::g_autotest.kind == cmd::AutoTestArgs::Kind::Single && !determinism::active()) {
        if (autoTestFrames == 240)
            game_values.flags.pausegame = true;
        if (autoTestFrames == 300)
            game_values.flags.pausegame = false;
    }

    //(--at-role testplay: the editor's map being played, on the screen)
    if (cmd::g_autotest.kind == cmd::AutoTestArgs::Kind::Shots && cmd::g_autotest.shotsRole == "testplay" && autoTestFrames == 90 &&
            !cmd::g_autotest.norender)
        gfx_save_screenshot(cmd::g_autotest.shotsDir + "/p2_playing.png");
    //(the determinism test's network pass: when every recorded tick is confirmed)
    const bool netPass = determinism::networkPass(g_autoTestMatchesDone);
    const bool autoTestEnd = netPass ? netsim::finished() : (autoTestFrames >= cmd::g_autotest.frames || autoTestOverFrames >= 120);
    if (autoTestEnd || autoTestFrames % 250 == 0)
        printf("atsum: frame %d %08x\n", autoTestFrames, autoTestChecksum());
    //(the state after g_sim.tick ticks: the network pass's confirmed frames are counted so too)
    if (!netPass)
        determinism::sample(g_autoTestMatchesDone, g_sim.tick, rollback::peerChecksum());
    //(the determinism test run without drawing, fast: how far it is, on a plain screen, now and then)
    //(any test run without drawing: the same, its match, map and mode; the screen kept the splash otherwise)
    if (cmd::g_autotest.norender && autoTestFrames % 300 == 1 && screen) {
        SDL_FillSurfaceRect(screen, nullptr, SDL_MapSurfaceRGB(screen, 0, 40, 104));
        //(as the test strip says it: the pass, and the match in it)
        const std::string line = determinism::active()
            ? determinism::describe(g_autoTestMatchesDone)
            : std::format("Match {} of {}", g_autoTestMatchesDone + 1, cmd::g_autotest.matches);
        rm->menu_font_large.drawCentered(320, 210, line.c_str());
        const std::string what = std::format("{}, {}", maplist ? maplist->currentShortmapname() : "",
            game_values.gamemode ? game_values.gamemode->GetModeName() : "");
        rm->menu_font_small.drawCentered(320, 240, what.c_str());
        rm->menu_font_small.drawCentered(320, 262, "Running without drawing, as fast as it goes");
        gfx_flipscreen();
    }
    if (cmd::g_autotest.peersum > 0 && (autoTestEnd || autoTestFrames % cmd::g_autotest.peersum == 0))
        printf("peersum: frame %d %016llx\n", autoTestFrames, static_cast<unsigned long long>(rollback::peerChecksum()));

    if (!autoTestEnd)
        return false;

    if (syncTest) {
        const rollback::SyncTest::Stats& st = syncTest->stats();
        auto us = [](double seconds, int64_t count) { return count > 0 ? seconds * 1e6 / static_cast<double>(count) : 0.0; };
        printf("synctest: match %d: %lld ticks, %lld re-simulated, %lld mismatches\n", g_autoTestMatchesDone + 1,
            static_cast<long long>(st.ticks), static_cast<long long>(st.resimulatedTicks), static_cast<long long>(st.mismatches));
        printf("synctest: save %.1f us, load %.1f us, hash %.1f us, peer checksum %.1f us; snapshot up to %zu bytes (arena %zu)\n",
            us(st.saveSeconds, st.saves), us(st.loadSeconds, st.loads), us(st.hashSeconds, st.hashes), us(st.peerChecksumSeconds, st.ticks),
            st.maxSnapshotBytes, st.maxArenaBytes);
        syncTest->resetStats();
    }

    if (game_values.gamemode->gameover && (game_values.matchtype == MatchType::Tour || game_values.matchtype == MatchType::Tournament))
        UpdateScoreBoard();

    if (cmd::g_autotest.aiBench)
        aibench::print();
    if (cmd::g_autotest.perf)
        perfstats::report(g_map->szLoadedFile, game_values.gamemode ? game_values.gamemode->gamemode : -1);

    netsim::stop();
    CleanUp();
    game_values.flags.exitinggame = false;
    game_values.flags.pausegame = false;
    game_values.appstate = AppState::Menu;
    ++g_autoTestMatchesDone;
    printf("autotest: match %d ended after %d frames\n", g_autoTestMatchesDone, autoTestFrames);
    GameStateManager::instance().changeStateTo(&MenuState::instance());
    return true;
}

// --autotest online, in a tournament, tour or world: a match that the frame limit ended without a
// winner is won by the leading team (the first of them if tied), so that the series goes on. The
// state is the confirmed final one: every peer decides the same.
void GameplayState::autoTestDecideSeriesMatch()
{
    CGameMode* mode = game_values.gamemode;
    if (mode->gameover || mode->gamemode == game_mode_bonus || g_sim.score_cnt < 1)
        return;
    short leader = 0;
    bool tied = false;
    for (short t = 1; t < g_sim.score_cnt; t++) {
        if (g_sim.score[t].score > g_sim.score[leader].score) {
            leader = t;
            tied = false;
        } else if (g_sim.score[t].score == g_sim.score[leader].score) {
            tied = true;
        }
    }
    if (tied)
        g_sim.score[leader].score++;
    mode->gameover = true;
    mode->winningteam = leader;
    SetupScoreBoard(false);
    printf("autotest: the frame limit ended the match: team %d wins\n", leader);
}
