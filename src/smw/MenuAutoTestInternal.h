#pragma once

// --autotest --at-match shots, shared between its files (MenuAutoTest*.cpp): a run's state, as each
// role's script sees it

#include "GSMenu.h"
#include "CmdArgs.h"
#include "rollback/NetGame.h"

#include <string>

// main.cpp: --at-perf
namespace perfstats {
void reset();
void report(const std::string& map, int mode);
}

// The script's run (MenuState::ShotsMenuUpdate): its step, the ticks in it, its screenshots
struct MenuState::ShotsRun {
    const cmd::AutoTestArgs& at;
    rollback::NetGame& net;
    int& menuFrames;      // the menus' ticks, all the run
    int& step;            // the script's step (1000: done, quitting)
    int& t;               // ticks since the step began
    bool& shotTaken;
    std::string nick = {};    // this player's name online
    rollback::NetLobby* lobby = nullptr;

    static std::string pendingShot;    // a screenshot's name: taken after this frame's drawn (AutoTestAfterDraw)
    static const int* stepNow;         // `step` (for the editors' test drivers: plain functions)

    void next();                         // the next step
    void shot(const char* name);         // a screenshot, after this frame's drawn (<shots dir>/name.png)
    MenuCodeEnum exitSoon();             // the lobby left, the game quits
    // A step that gives up after a while: a screenshot of what's on the screen, and it quits
    bool timedOut(int limit, const char* what);
};
