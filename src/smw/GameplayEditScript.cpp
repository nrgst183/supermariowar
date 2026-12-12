// The Map Maker (GameplayEdit.cpp): --at-role matchedit's script, the autotest's builder

#include "GSGameplay.h"

#include "CmdArgs.h"
#include "ui/MI_MenuPanel.h"

#include "GSGameplayInternal.h"
#include "GameplayEditInternal.h"

#include <algorithm>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

using namespace mapmaker;

namespace {

// --at-role matchedit's script (autoTestEditScript): a step is the builder's input byte (0..255), or
// one of these: a screenshot, the computer's keys and mouse as their events would be, a check printed
enum ScriptOp : int {
    ScriptShot = 256,               // + n: screenshot e<n> (a name after it for some)
    ScriptBackspacePress = 512,     // Backspace down, ...
    ScriptBackspaceRelease = 513,   // ... up
    ScriptKeyEnter = 514,           // Enter, P, Escape: pressed and let go
    ScriptKeyP = 515,
    ScriptKeyEscape = 516,
    ScriptPrintKeys = 517,          // keytest: paused, quitting, building
    ScriptCheckAllUndone = 518,     // undotest: undone all the way, the map as it began
    ScriptMarkRecent = 519,         // the brush and the map, kept for the checks after
    ScriptCheckRecent = 520,        // recenttest: the brush as it was
    ScriptMarkPick = 521,           // (as ScriptMarkRecent)
    ScriptCheckPicked = 522,        // picktest: the eyedropper's brush painted again, the map unchanged
    ScriptPrintCleared = 523,       // cleartest: what's left on the map after Clear map
    ScriptCheckClearUndone = 524,   // cleartest: Clear map undone, the map as before
    ScriptPanelRights = 525,        // the host's panel: its rights row, pressed
    ScriptPanelClose = 526,         // the host's panel closed
    ScriptCheckGrabbed = 528,       // grabtest: the part picked up, gone from its cell
    ScriptCheckGrabUndone = 529,    // grabtest: the map as before
    ScriptPause = 530,              // the pause menu: opened, ...
    ScriptPauseRowPress = 531,      // ... its row pressed, ...
    ScriptPauseRowDown = 532,       // ... a row down
    ScriptMarkBuilt = 533,          // the map as built, kept for ...
    ScriptCheckRedone = 534,        // ... redotest: redone all the way, the map as built
    ScriptPcMark = 535,             // the computer's keys and mouse (pctest): the map kept, ...
    ScriptPcCheckUndoRedo = 536,    // ... undone and redone: as it was
    ScriptPcMarkTool = 537,         // the tool kept, ...
    ScriptPcCheckTool = 538,        // ... T: the next tool
    ScriptPcMarkFourth = 539,       // the strip's fourth part kept, ...
    ScriptPcCtrlY = 540,            // Ctrl+Y (redo)
    ScriptPcKeyT = 541,             // T (the next tool)
    ScriptPcKey4 = 542,             // 4 (the strip's fourth part)
    ScriptPcMouseBack = 543,        // the mouse's back button (undo), ...
    ScriptPcMouseForward = 544,     // ... its forward button (redo)
    ScriptPcCheckFourth = 545,      // ... the brush: the strip's fourth
    ScriptPcCheckUndone = 546,      // undone: the map changed
    ScriptCheckJump = 548,          // jumptest: the cursor where the mouse jumped it
    ScriptPrintToolLayer = 549,     // tooltest: the tool and the layer
    ScriptClickRectangleTool = 550, // the toolbar's rectangle tool clicked, ...
    ScriptCheckRectangleTool = 551, // ... toolbartest: the tool, the map unchanged
    ScriptShotBuilding = 560,       // the README's screenshots: building, ...
    ScriptShotPalette = 561,        // ... the palette, ...
    ScriptOpenControls = 562,       // ... the controls sheet opened, ...
    ScriptShotControls = 563,       // ... shot, ...
    ScriptCloseControls = 564,      // ... shut
    ScriptShiftPress = 570,         // the layer keys' test: Left Shift down, ...
    ScriptShiftRelease = 571,       // ... up; Up, Down the same
    ScriptUpPress = 572,
    ScriptUpRelease = 573,
    ScriptDownPress = 574,
    ScriptDownRelease = 575,
    ScriptPrintLayerKeys = 576,     // layerkeys: the layer
    ScriptNothing = 577,            // (nothing: the builder's keys read as a person's)
    ScriptMouseToCell = 600,        // + a cell (x + y * MAPWIDTH): the mouse moved over it
    ScriptMouseLeftPress = 900,     // the mouse's left button down, up; the right's
    ScriptMouseLeftRelease = 901,
    ScriptMouseRightPress = 902,
    ScriptMouseRightRelease = 903,
    ScriptMouseMiddleClick = 904,   // the middle button clicked (the palette)
    ScriptMouseStill = 906,         // the mouse left where it is (a frame of nothing)
    ScriptPrintLayer = 907,         // layertest: the layer
    ScriptMouseToLayerButton = 908, // + a layer: the mouse onto the toolbar's layer button
    ScriptClickTab = 920,           // + a tab: the palette's tab clicked
    ScriptClickPaletteCell = 950,   // + n: the palette's n-th cell clicked
    ScriptMouseEnd = 1000,          // (the mouse's ops: ScriptMouseToCell up to here)
};

// The script's Tab: a key event, as the keyboard sends it (building starts or ends)
void pressTab()
{
    for (const bool down : {true, false}) {
        SDL_Event key {};
        key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        key.key.key = SDLK_TAB;
        key.key.down = down;
        SDL_PushEvent(&key);
    }
}

} // namespace

// --at-match everything (the memory test): a Map Maker match, player 1 building at random (any of its
// input bytes: the cursor, painting, erasing, the palette and its pages, the tools, undo and redo, Clear
// map), back to building now and then if a byte switched it to playing
void GameplayState::autoTestRandomBuild(int f)
{
    static std::mt19937 bytes(4242);
    if (!mode() || !matchedit::allowed())
        return;
    if (!building(0)) {
        if (f % 120 == 30)
            pressTab();
        return;
    }
    if (f % 2 == 0)
        s_scriptByte[0] = static_cast<int>(bytes() & 0xFF);
}

// --at-role matchedit: a Map Maker match (started from the menus: MenuAutoTest); player 1 builds (Back) while the others play: a row
// of tiles, a tile from the palette, ? blocks, a spring; done (Back), it plays; the pause screen, Save.
// It plays the builder's input bytes (s_scriptByte), as a person's would be. Screenshots e0..e7.
bool GameplayState::autoTestEditScript(int f)
{
    static uint64_t s_startHash = 0;    // the map as the building begins (the undo test's)
    static uint64_t s_markHash = 0;     // the map at a mark (the eyedropper's and Clear map's tests)
    static MapMakerRecent s_markRecent {};
    static uint64_t s_builtHash = 0;    // the map built, before it's all undone (the redo test's)
    auto shot = [](const char* name) {
        if (!cmd::g_autotest.norender)
            gfx_save_screenshot(cmd::g_autotest.shotsDir + "/" + name + ".png");
    };
    CGM_MapMaker* m = mode();
    if (!m || !matchedit::allowed())
        return false;
    //The builder's input, a byte a frame, as a person's would be: a row of tiles; the palette, a tile two
    //rows down taken and painted; the palette paged to the blocks, a ? block taken, a row of them; the
    //items' page, a spring. (ScriptShot + k: screenshot k there.)
    static std::vector<int> steps;
    static size_t step = 0;
    //(--at-pace N: each byte held N frames, a person's pace to watch; the pause and Save then follow
    //the building's end, slower too)
    const int pace = std::max(1, cmd::g_autotest.pace);
    static int hold = 0, held = 0, doneAt = -1;
    if (f == 70) {
        hold = 0;
        held = 0;
        doneAt = -1;
        s_startHash = builtMapHash(*m);
        if (!building(0))
            pressTab();    //(the rules: building from the start; else the switch)
        steps.clear();
        step = 0;
        auto add = [&](std::initializer_list<int> bytes, int times = 1) {
            for (int t = 0; t < times; t++)
                steps.insert(steps.end(), bytes);
        };
        add({0}, 18);
        if (cmd::g_autotest.mmDemo == 3) {
            //(--at-mm-demo 3, the layer button: the mouse onto it (ScriptMouseToLayerButton), its tooltip read, clicked (ScriptPrintLayer prints
            //the layer), a tile painted on it a row down; four times round)
            add({0}, 170);    //(the "Map Maker" title gone first)
            for (int k = 0; k < MAPLAYERS; k++) {
                add({ScriptMouseToLayerButton + k});
                add({ScriptMouseStill}, 60);
                if (k == 0)
                    add({ScriptShotBuilding});    //(a shot: the layer view, on the layer it started on)
                add({ScriptMouseLeftPress, ScriptMouseStill, ScriptMouseStill, ScriptMouseLeftRelease, ScriptMouseStill, ScriptPrintLayer});
                add({ScriptMouseStill}, 60);
                add({ScriptMouseToCell + 6 + k * 2 + 12 * MAPWIDTH});
                add({ScriptMouseStill}, 20);
                add({ScriptMouseLeftPress, ScriptMouseStill, ScriptMouseStill, ScriptMouseLeftRelease});
                add({ScriptMouseStill}, 40);
            }
            add({0}, 60);
            return false;
        }
        if (cmd::g_autotest.mmDemo == 2) {
            //(--at-mm-demo 2, the README's: each part put on its cell (the cursor's jumps; the palette's tabs
            //straight): a spring on the wooden block, a fire bar between the big blocks (its length changed
            //in the palette: ScriptShotPalette, the shot), a row of ? blocks in the sky; the cursor resting on one, its name
            //over it (ScriptShotBuilding); the controls sheet (ScriptShotControls))
            auto at = [&](int x, int y) { add({jumpTo(x), 0, jumpTo(JUMP_ROWS_AT + y), 0}); };
            add({0}, 170);    //(the "Map Maker" title gone first)
            add({B_PALETTE, 0, mouseTabByte(PageItems + 1), 0, B_PAINT, 0});
            at(1, 6);
            add({B_PAINT, 0});
            add({B_PALETTE, 0, mouseTabByte(PageHazards + 1), 0, B_DOWN, 0, B_PAINT, 0, B_LEFT, 0});
            add({0}, 50);
            add({ScriptShotPalette, B_PAINT, 0, B_UP, 0, B_ERASE, 0});
            at(11, 6);
            add({B_PAINT, 0});
            add({B_PALETTE, 0, mouseTabByte(PageBlocks + 1), 0, B_RIGHT, 0, B_PAINT, 0});
            at(9, 2);
            add({B_PAINT | B_RIGHT, B_PAINT}, 3);
            add({B_PAINT, 0});
            at(11, 2);
            add({0}, 70);
            add({ScriptShotBuilding});
            add({0}, 4);
            add({ScriptOpenControls});
            add({0}, 6);
            add({ScriptShotControls, ScriptCloseControls});
            add({0}, 30);
            return false;
        }
        if (cmd::g_autotest.mmDemo) {
            //(--at-mm-demo: a few things painted, so there are recent parts; on through them and back; the
            //eyedropper; the pause menu's Clear map, pressed twice; one undo: the map back. ScriptPause pauses, ScriptPauseRowDown
            //the row below, ScriptPauseRowPress presses it)
            add({B_DOWN, 0}, 3);
            add({B_PAINT | B_RIGHT, B_PAINT}, 6);
            add({B_PALETTE, 0, B_DOWN, 0, B_DOWN, 0, B_PAINT, 0});
            add({B_UP, 0}, 3);
            add({B_PAINT | B_RIGHT, B_PAINT}, 3);
            add({B_PALETTE, 0, B_PALETTE, 0, B_RIGHT, 0, B_PAINT, 0});
            add({B_UP, 0}, 3);
            add({B_PAINT | B_LEFT, B_PAINT, B_PAINT}, 4);
            add({B_PALETTE, 0, B_PALETTE, 0, B_PALETTE, 0, B_PAINT, 0});
            add({B_RIGHT, 0}, 6);
            add({B_PAINT, 0});
            add({0}, 8);
            for (const int dir : {CMD_RECENT_NEXT, CMD_RECENT_NEXT, CMD_RECENT_NEXT, CMD_RECENT_PREV, CMD_RECENT_PREV, CMD_RECENT_PREV}) {
                add({commandByte(dir), 0});
                add({0}, 5);
            }
            add({B_LEFT, 0}, 5);
            add({0}, 4);
            add({commandByte(CMD_PICK), 0});
            add({0}, 6);
            add({B_DOWN, 0}, 2);
            add({B_PAINT | B_RIGHT, B_PAINT}, 4);
            add({0}, 8);
            //(the last one picked up, carried up and over, put down)
            add({commandByte(CMD_GRAB), 0});
            add({0}, 4);
            add({B_UP, 0}, 3);
            add({B_RIGHT, 0}, 3);
            add({B_PAINT, 0});
            add({0}, 8);
            add({ScriptPause});
            add({0}, 6);
            add({ScriptPauseRowDown, 0, 0, ScriptPauseRowDown, 0, 0, ScriptPauseRowDown});
            add({0}, 6);
            add({ScriptPauseRowPress});
            add({0}, 12);
            add({ScriptPauseRowPress});
            add({0}, 16);
            add({B_UNDO, 0});
            add({0}, 20);
            return false;
        }
        //(the keyboard's keys while building: Enter doesn't pause, Escape does, and goes back)
        add({ScriptKeyEnter, 0, 0, ScriptPrintKeys, ScriptKeyEscape, 0, 0, ScriptPrintKeys, ScriptKeyEscape, 0, 0, ScriptPrintKeys});
        add({ScriptShot + 1});
        add({B_DOWN, 0}, 3);
        add({B_PAINT | B_RIGHT, B_PAINT}, 10);
        add({ScriptShot + 2});
        add({B_PALETTE, 0, B_DOWN, 0, B_DOWN, 0});
        add({ScriptShot + 3});
        add({B_PAINT, 0});
        add({B_UP, 0}, 3);
        add({B_PAINT, B_PAINT, 0});
        //(the palette opens on the brush's tileset: the blocks are the page after the last tileset)
        const int tilesets = static_cast<int>(g_tilesetmanager->count());
        const int page = m->builders[0].tile.iID >= 0 ? m->builders[0].tile.iID : 0;
        //(the tools, the last page: from the brush's tileset, the pages after it. Four cells up, a
        //rectangle of the tile 3 by 3 (A held across it); then the fill, B in it: it's erased; the undo
        //button: it's back; the pencil again, the cursor where it was)
        //(the tools: the toolbar's, clicked)
        add({B_UP, 0}, 4);
        add({jumpTo(JUMP_TOOL_AT + 1), 0, ScriptShot + 27});
        add({B_PAINT, B_PAINT | B_RIGHT, B_PAINT, B_PAINT | B_RIGHT, B_PAINT, B_PAINT | B_DOWN, B_PAINT, B_PAINT | B_DOWN, B_PAINT, 0, ScriptShot + 17});
        add({jumpTo(JUMP_TOOL_AT + 2), 0, B_ERASE, 0, ScriptShot + 18});
        add({ScriptBackspacePress, ScriptBackspaceRelease, 0, 0, ScriptShot + 19});
        add({jumpTo(JUMP_TOOL_AT), 0, B_LEFT, 0, B_LEFT, 0, B_DOWN, 0, B_DOWN, 0});
        add({B_DOWN, 0}, 2);
        //(the old level editor's: each page as a person would use it. The palette opens on the brush's
        //page; X goes on through the pages, round)
        int open = page;
        auto go = [&](int target) {
            add({B_PALETTE, 0});
            add({B_PALETTE, 0}, (tabOfPage(target) - tabOfPage(open) + CYCLE_TABS) % CYCLE_TABS);
        };
        auto extra = [&](int pageOfExtra) { return tilesets + pageOfExtra; };
        //(a type set apart: death, two cells; a no-spawn zone, team 1's, two cells)
        go(extra(PageTypes));
        add({B_RIGHT, 0}, 4);
        add({B_PAINT, 0});
        open = extra(PageTypes);
        add({B_PAINT, B_PAINT | B_RIGHT, B_PAINT, 0, ScriptShot + 20});
        go(extra(PageSpawns));
        add({B_RIGHT, 0, B_PAINT, 0});
        open = extra(PageSpawns);
        add({B_DOWN, 0, B_PAINT, B_PAINT | B_LEFT, B_PAINT, 0, ScriptShot + 21});
        //(an animated tile; snow in the middle layer)
        go(extra(PageAnimated));
        add({B_RIGHT, 0, B_RIGHT, 0, B_DOWN, 0, B_PAINT, 0});
        open = extra(PageAnimated);
        add({B_DOWN, 0, B_PAINT, 0, ScriptShot + 22});
        go(extra(PageWeather));
        add({B_RIGHT, 0}, 3);
        add({B_DOWN, 0, B_PAINT, 0, ScriptShot + 23, B_ERASE, 0});
        //(race goal 1 placed)
        go(extra(PageModeObjects));
        add({B_PAINT, 0});
        open = extra(PageModeObjects);
        add({B_UP, 0, B_PAINT, 0});
        //(a red on/off block that starts off; a hidden ? block (Y on the page))
        go(extra(PageBlocks));
        add({B_DOWN, 0, B_DOWN, 0, B_PAINT, 0});
        open = extra(PageBlocks);
        add({B_RIGHT, 0, B_PAINT, 0});
        go(extra(PageBlocks));
        add({B_UP, 0, B_UP, 0, B_RIGHT, 0, B_LAYER, 0, B_PAINT, 0});
        add({B_RIGHT, 0, B_PAINT, 0, ScriptShot + 24});
        //(a platform of the map's tiles there, two tall: Height, then Made of; taken; made two cells up)
        go(extra(PagePlatforms));
        open = extra(PagePlatforms);
        add({B_DOWN, 0, B_DOWN, 0, B_PAINT, 0, B_RIGHT, 0, B_PAINT, 0});
        add({B_DOWN, 0, B_PAINT, 0, B_RIGHT, 0, B_PAINT, 0});
        add({B_UP, 0, B_UP, 0, B_UP, 0, B_PAINT, 0});
        add({B_UP, 0}, 2);
        add({B_PAINT, 0});
        //(copy, 3 by 2; paste, four cells on; the undo button: the paste gone)
        add({jumpTo(JUMP_TOOL_AT + 3), 0});
        add({B_PAINT, B_PAINT | B_RIGHT, B_PAINT, B_PAINT | B_RIGHT, B_PAINT, B_PAINT | B_DOWN, B_PAINT, 0});
        add({jumpTo(JUMP_TOOL_AT + 4), 0});
        add({B_RIGHT, 0}, 4);
        add({B_PAINT, 0, ScriptShot + 25});
        add({ScriptBackspacePress, ScriptBackspaceRelease, 0, 0, ScriptShot + 26});
        //(back: the pencil; a tile of the brush's tileset, its first: the next steps open there)
        add({jumpTo(JUMP_TOOL_AT), 0});
        go(page);
        add({B_PAINT, 0});
        open = page;
        add({B_PALETTE, 0});
        add({B_PALETTE, 0}, 1);    //(the tiles' tab, then the blocks')
        add({B_RIGHT, 0, B_PAINT, 0});    //(the second block: the ? block)
        add({B_UP, 0}, 3);
        add({B_PAINT | B_LEFT, B_PAINT, B_PAINT}, 4);
        //(the ? block's page: the third powerup there, a ? block of it a row down)
        add({B_PALETTE, 0, B_PALETTE, 0, B_DOWN, 0});
        add({B_RIGHT, 0}, 2);
        add({B_PAINT, 0, ScriptShot + 9, B_ERASE, 0});
        add({B_DOWN, 0, B_PAINT, 0, B_UP, 0});
        add({B_PALETTE, 0, B_PALETTE, 0, B_PALETTE, 0, B_PAINT, 0});    //(the palette on the blocks; past the ? block's page: the items; the spring)
        add({B_DOWN, 0}, 2);
        add({B_PAINT, 0});
        //(the warps' page after the items: a warp two wide, its other end further along)
        add({B_PALETTE, 0, B_PALETTE, 0, ScriptShot + 11, B_PAINT, 0});
        add({B_UP, 0}, 2);
        add({B_PAINT | B_RIGHT, B_PAINT}, 2);
        add({B_RIGHT, 0}, 6);
        add({B_PAINT | B_RIGHT, B_PAINT}, 2);
        add({ScriptShot + 10});
        //(the hazards' page after the warps: the fire bar, its length (A, right twice: 7, A), painted; two
        //cells down, a flame cannon facing up (its facing: A, right twice, A))
        add({B_PALETTE, 0, B_PALETTE, 0, B_DOWN, 0, B_PAINT, 0, B_RIGHT, 0, B_RIGHT, 0, ScriptShot + 12, B_PAINT, 0, B_ERASE, 0});
        add({B_PAINT, 0});
        //(the brush's settings set back to the fire bar's first; the eyedropper on it: its length (7) again,
        //painted, the same fire bar (ScriptCheckPicked))
        add({ScriptMarkPick, B_PALETTE, 0, B_DOWN, 0, B_PAINT, 0, B_LEFT, 0, B_LEFT, 0, B_PAINT, 0, B_ERASE, 0});
        add({commandByte(CMD_PICK), 0, B_PAINT, 0, 0, ScriptCheckPicked});
        add({B_DOWN, 0}, 2);
        add({B_LEFT, 0}, 4);
        add({B_PALETTE, 0, B_RIGHT, 0, B_RIGHT, 0, B_RIGHT, 0, B_DOWN, 0, B_DOWN, 0, B_PAINT, 0, B_RIGHT, 0, B_RIGHT, 0, B_PAINT, 0, B_ERASE, 0});
        add({B_PAINT, 0});
        //(the platforms' page after them: back and forth, as it starts (3 wide, right 4), of the tile brush's
        //tile, mid-map up high; then six cells on, one in a circle 2 tiles across)
        add({B_LEFT, 0}, 11);
        add({B_UP, 0}, 2);
        add({B_PALETTE, 0, B_PALETTE, 0, ScriptShot + 13, B_PAINT, 0, B_PAINT, 0});
        add({B_RIGHT, 0}, 6);
        add({B_PALETTE, 0, B_RIGHT, 0, B_RIGHT, 0, B_DOWN, 0, B_DOWN, 0, B_PAINT, 0, B_LEFT, 0, B_PAINT, 0, B_UP, 0, B_UP, 0, B_PAINT, 0});
        add({B_PAINT, 0});
        add({0}, 30);
        add({ScriptShot + 14});
        //(the undo button, Backspace (a real key event), twice: the two platforms taken back)
        add({ScriptBackspacePress, ScriptBackspaceRelease, 0, 0, ScriptShot + 15, ScriptBackspacePress, ScriptBackspaceRelease, 0, 0});
        add({0}, 4);
        add({ScriptShot + 16});
        //(the palette again, on the platforms: the next page, the backgrounds, the fourth taken; then the
        //music's page, the third category)
        add({B_PALETTE, 0, B_PALETTE, 0});
        add({B_RIGHT, 0}, 3);
        add({B_PAINT, 0});
        add({B_PALETTE, 0, B_PALETTE, 0, B_PALETTE, 0});    //(it opens on the platforms: the backgrounds, the music)
        add({B_RIGHT, 0}, 2);
        add({ScriptShot + 8});
        add({B_PAINT, 0});
        add({ScriptShot + 4});
        //(the mouse (ScriptMouseToCell + a cell: it moves there; ScriptMouseLeftPress/Release, the right's,
        //ScriptMouseMiddleClick; ScriptMouseStill, a tick of it alone): dragged, a row of the brush; the right button
        //dragged, a gap in it; the middle button, the palette; a tab clicked, a cell; the right button)
        add({0, 0, ScriptMouseMiddleClick});
        add({ScriptMouseStill}, 8);
        add({ScriptClickTab, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptClickTab, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptClickTab, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptClickPaletteCell + 2});    //(the tiles' tab (its arrow, till it's seen), a tile)
        add({ScriptMouseStill}, 10);
        add({ScriptMouseToCell + 3 + 11 * MAPWIDTH});
        add({ScriptMouseStill}, 24);
        add({ScriptMouseLeftPress, ScriptMouseStill, ScriptMouseStill, ScriptMouseToCell + 9 + 11 * MAPWIDTH});
        add({ScriptMouseStill}, 10);
        add({ScriptMouseLeftRelease, ScriptMouseStill, ScriptMouseStill, ScriptMouseToCell + 5 + 11 * MAPWIDTH});
        add({ScriptMouseStill}, 6);
        add({ScriptMouseRightPress, ScriptMouseStill, ScriptMouseStill, ScriptMouseToCell + 6 + 11 * MAPWIDTH});
        add({ScriptMouseStill}, 4);
        add({ScriptMouseRightRelease, ScriptMouseStill, ScriptMouseStill, ScriptShot + 28, ScriptMouseMiddleClick});
        add({ScriptMouseStill}, 8);
        add({ScriptClickTab + PageItems + 1, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptShot + 29, ScriptClickPaletteCell + 2});
        add({ScriptMouseStill}, 10);
        add({ScriptMouseToCell + 12 + 9 * MAPWIDTH});
        add({ScriptMouseStill}, 12);
        add({ScriptMouseLeftPress, ScriptMouseStill, ScriptMouseStill, ScriptMouseLeftRelease, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptShot + 30});
        //(the recent brushes: on one and back, the brush as it was (ScriptMarkRecent, ScriptCheckRecent); the eyedropper where the
        //cursor is, painted there again: the map as it was (ScriptMarkPick, ScriptCheckPicked); the host's Clear map (the online
        //panel's, pressed twice: ScriptPanelRights), the map empty (ScriptPrintCleared); undone once, all back (ScriptCheckClearUndone))
        add({0, 0, ScriptMarkRecent, ScriptShot + 32, commandByte(CMD_RECENT_NEXT), 0, ScriptShot + 33, commandByte(CMD_RECENT_PREV), 0, ScriptCheckRecent});
        add({B_LEFT, 0}, 3);
        add({ScriptMarkPick, commandByte(CMD_PICK), 0, ScriptShot + 34, B_PAINT, 0, 0, ScriptCheckPicked});
        //(Clear map first: the picking up after it changes the map, so the clear's redo goes)
        add({ScriptPanelRights, ScriptPanelRights, 0, 0, 0, ScriptPrintCleared, ScriptShot + 35, B_UNDO, 0, 0, ScriptCheckClearUndone, ScriptShot + 36, ScriptPanelClose});
        //(picked up (to move it): gone from there, two cells on (ScriptCheckGrabbed); back, put down: as it was; undone
        //twice (the putting down, the picking up), as it was too (ScriptCheckGrabUndone))
        add({ScriptMarkPick, commandByte(CMD_GRAB), 0, B_RIGHT, 0, B_RIGHT, 0, ScriptCheckGrabbed, B_LEFT, 0, B_LEFT, 0, B_PAINT, 0, 0, ScriptCheckGrabUndone});
        add({B_UNDO, 0, 0, B_UNDO, 0, 0, ScriptCheckGrabUndone});
        //(the computer's keys and buttons, as real events: Backspace undoes, Ctrl+Y redoes; the mouse's
        //back button undoes, its forward redoes (ScriptPcCheckUndoRedo: the map as it was, each); T the next tool (ScriptPcCheckTool); 4,
        //the strip's fourth (ScriptPcMarkFourth, ScriptPcCheckFourth))
        add({ScriptPcMark, ScriptBackspacePress, ScriptBackspaceRelease, 0, 0, 0, ScriptPcCheckUndone, ScriptPcCtrlY, 0, 0, 0, ScriptPcCheckUndoRedo});
        add({ScriptPcMouseBack, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptPcCheckUndone, ScriptPcMouseForward, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptPcCheckUndoRedo});
        //(the mouse across the map, no button: the cursor there at once, a tick a column then a row (ScriptCheckJump))
        add({ScriptMouseToCell + 2 + 13 * MAPWIDTH, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill});
        add({ScriptMouseToCell + 18 + 1 * MAPWIDTH, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptCheckJump});
        add({ScriptPcMarkTool, ScriptPcKeyT, 0, 0, 0, ScriptPcCheckTool, ScriptPcKeyT, ScriptPcKeyT, 0, 0});
        add({ScriptPcMarkFourth, ScriptPcKey4, 0, 0, 0, 0, 0, 0, 0, 0, ScriptPcCheckFourth});
        add({jumpTo(JUMP_TOOL_AT + 2), 0, jumpTo(JUMP_LAYER_AT + 3), 0, 0, ScriptPrintToolLayer, jumpTo(JUMP_TOOL_AT), 0, jumpTo(JUMP_LAYER_AT + 1), 0});
        //(the layer key, as real key events (ScriptShiftPress..ScriptDownRelease): held, Up twice, Up at
        //the top (no wrapping), Down: 2 to 3; let go, no "next" (it stepped); tapped twice: 4, then 1 round
        //(ScriptPrintLayerKeys prints it; ScriptNothing: a tick with no scripted byte, the keys read as a person's))
        add({0, ScriptShiftPress, ScriptNothing, ScriptNothing, ScriptUpPress, ScriptNothing, ScriptUpRelease, ScriptNothing, ScriptUpPress, ScriptNothing, ScriptUpRelease, ScriptNothing, ScriptUpPress, ScriptNothing, ScriptUpRelease, ScriptNothing, ScriptDownPress, ScriptNothing, ScriptDownRelease, ScriptNothing, ScriptShiftRelease, ScriptNothing, ScriptNothing, ScriptPrintLayerKeys});
        add({ScriptShiftPress, ScriptNothing, ScriptNothing, ScriptShiftRelease, ScriptNothing, ScriptNothing, ScriptPrintLayerKeys, ScriptShiftPress, ScriptNothing, ScriptNothing, ScriptShiftRelease, ScriptNothing, ScriptNothing, ScriptPrintLayerKeys});
        add({ScriptClickRectangleTool, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptMouseStill, ScriptCheckRectangleTool});
        //(undo, again and again, past everything built: the map as it began, ScriptCheckAllUndone checks)
        add({0, 0, ScriptMarkBuilt});
        add({B_UNDO, 0}, 250);
        add({ScriptCheckAllUndone, ScriptShot + 31});
        //(redo, again and again: the map as it was built (ScriptCheckRedone); undone all the way again (ScriptCheckAllUndone))
        add({commandByte(CMD_REDO), 0}, 250);
        add({ScriptCheckRedone});
        add({B_UNDO, 0}, 250);
        add({ScriptCheckAllUndone});
    }
    if (f > 70 && (step < steps.size() || hold > 0)) {
        if (hold > 0) {
            hold--;
            if (building(0))
                s_scriptByte[0] = held;
            if (hold == 0 && step == steps.size()) {
                pressTab();    //(the switch: playing)
                doneAt = f;
            }
            return false;
        }
        int byte = steps[step++];
        if (byte >= ScriptMouseToCell && byte < ScriptMouseEnd) {
            //(the mouse: as its events would be, in the screen's pixels; the builder's byte not the script's)
            static int mx = 0, my = 0;
            auto send = [&](SDL_EventType type, Uint8 button) {
                SDL_Event e {};
                e.type = type;
                if (type == SDL_EVENT_MOUSE_MOTION) {
                    e.motion.x = static_cast<float>(mx);
                    e.motion.y = static_cast<float>(my);
                    e.motion.xrel = 4;
                } else {
                    e.button.x = static_cast<float>(mx);
                    e.button.y = static_cast<float>(my);
                    e.button.button = button;
                    e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                }
                matchedit::mouseEvent(e);
                prompts::setLastDevice(prompts::Device::Keyboard);    //(the keys' and the mouse's prompts)
            };
            auto clickHit = [&](bool tab, int k) {
                int n = 0;
                const bool seen = std::any_of(s_paletteHits.begin(), s_paletteHits.end(), [&](const PaletteHit& h) { return h.tab == k && h.r.w > 12; });
                for (const PaletteHit& h : s_paletteHits) {
                    if (h.tab == TAB_WHEEL || (h.tab >= 0) != tab || (tab ? h.tab != k && (seen || h.r.x != 0) : n++ != k))
                        continue;
                    mx = h.r.x + h.r.w / 2;
                    my = h.r.y + h.r.h / 2;
                    send(SDL_EVENT_MOUSE_MOTION, 0);
                    send(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT);
                    send(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT);
                    break;
                }
            };
            if (byte >= ScriptMouseToLayerButton && byte < ScriptMouseToLayerButton + MAPLAYERS) {
                //(the mouse onto the toolbar's layer button: its rectangle, the next layer's)
                for (const SDL_Rect& r : s_layerRect) {
                    if (r.w > 0) {
                        mx = r.x + r.w / 2;
                        my = r.y + r.h / 2;
                    }
                }
                send(SDL_EVENT_MOUSE_MOTION, 0);
            } else if (byte == ScriptPrintLayer) {
                printf("layertest: layer %d\n", m->builders[0].layer + 1);
            } else if (byte < ScriptMouseLeftPress) {
                mx = ((byte - ScriptMouseToCell) % MAPWIDTH) * TILESIZE + TILESIZE / 2;
                my = ((byte - ScriptMouseToCell) / MAPWIDTH) * TILESIZE + TILESIZE / 2;
                send(SDL_EVENT_MOUSE_MOTION, 0);
            } else if (byte <= ScriptMouseRightRelease) {
                send(byte % 2 == 0 ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP, byte < ScriptMouseRightPress ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT);
            } else if (byte == ScriptMouseMiddleClick) {
                send(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_MIDDLE);
                send(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_MIDDLE);
            } else if (byte >= ScriptClickPaletteCell) {
                clickHit(false, byte - ScriptClickPaletteCell);
            } else if (byte >= ScriptClickTab) {
                clickHit(true, byte - ScriptClickTab);
            }
            byte = -1;
        } else if (byte >= ScriptShotBuilding && byte <= ScriptCloseControls) {
            //(the README's screenshots: building, the palette; the controls sheet opened, shot, shut)
            if (byte == ScriptShotBuilding)
                shot("s1_building");
            else if (byte == ScriptShotPalette)
                shot("s2_palette");
            else if (byte == ScriptOpenControls)
                s_helpOpen = true;
            else if (byte == ScriptShotControls)
                shot("s3_controls");
            else
                s_helpOpen = false;
            byte = -1;
        } else if (byte >= ScriptPause && byte <= ScriptPauseRowDown) {
            //(the demo's pause menu: paused; a row down; that row pressed)
            if (byte == ScriptPause)
                game_values.flags.pausegame = true;
            else if (byte == ScriptPauseRowDown)
                s_menuRow = std::min(s_menuRow + 1, static_cast<int>(matchedit::RowQuit));
            else
                matchedit::pauseMenuPress(s_menuRow);
            byte = -1;
        } else if (byte == ScriptPanelClose) {
            matchedit::setPanelRow(-1);
            byte = 0;
        } else if (byte == ScriptPanelRights) {
            matchedit::setPanelRow(2);
            matchedit::hostPanelInput(false, false, false, true);
            byte = 0;
        } else if (byte == ScriptCheckGrabbed || byte == ScriptCheckGrabUndone) {
            const MapMakerBuilder& b = m->builders[0];
            if (byte == ScriptCheckGrabbed) {
                MapMakerBuilder here = b;
                here.cx = static_cast<short>(b.cx - 2);
                const bool still = pickBrush(*m, here) && sameRecent(recentOf(here), recentOf(b));
                printf("grabtest: picked up brush %d: %s, the map %s\n", b.brush, still ? "STILL there" : "gone from there",
                    builtMapHash(*m) == s_markHash ? "UNCHANGED" : "changed");
            } else {
                printf("grabtest: the map %s as before\n", builtMapHash(*m) == s_markHash ? "is" : "is NOT");
            }
            byte = 0;
        } else if (byte >= ScriptMarkRecent && byte <= ScriptCheckClearUndone) {
            const MapMakerBuilder& b = m->builders[0];
            if (byte == ScriptMarkRecent || byte == ScriptMarkPick) {
                s_markRecent = b.recent[0];
                s_markHash = builtMapHash(*m);
            } else if (byte == ScriptCheckRecent) {
                printf("recenttest: %d recent, the brush %s as it was\n", b.recentCount, sameRecent(b.recent[0], s_markRecent) ? "is" : "is NOT");
            } else if (byte == ScriptCheckPicked) {
                printf("picktest: picked brush %d, painted again: the map %s\n", b.brush, builtMapHash(*m) == s_markHash ? "unchanged" : "CHANGED");
                s_markHash = builtMapHash(*m);
            } else if (byte == ScriptPrintCleared) {
                int cells = 0;
                for (int x = 0; x < MAPWIDTH; x++)
                    for (int y = 0; y < MAPHEIGHT; y++)
                        for (int l = 0; l < MAPLAYERS; l++)
                            cells += (g_map->tileAt(x, y, l)->iID != TILESETNONE ? 1 : 0) + (g_map->blockat(x, y)->iType >= 0 && l == 0 ? 1 : 0);
                int live = 0;
                for (int k = 0; k < m->platformCount; k++)
                    live += m->platforms[k].live ? 1 : 0;
                printf("cleartest: tiles %d, items %d, hazards %d, platforms %d\n", cells, m->itemCount, m->hazardCount, live);
            } else {
                printf("cleartest: undone, the map %s as before\n", builtMapHash(*m) == s_markHash ? "is" : "is NOT");
            }
            byte = 0;
        } else if (byte >= ScriptPcMark && byte <= ScriptPcCheckUndone) {
            //(the computer's keys and mouse buttons: as their events would be)
            const MapMakerBuilder& b = m->builders[0];
            static short toolBefore = 0;
            static MapMakerRecent fourth {};
            auto key = [](SDL_Keycode k, SDL_Keymod mod) {
                for (const bool down : {true, false}) {
                    SDL_Event e {};
                    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                    e.key.key = k;
                    e.key.mod = mod;
                    e.key.down = down;
                    SDL_PushEvent(&e);
                }
            };
            auto button = [](Uint8 which) {
                for (const bool down : {true, false}) {
                    SDL_Event e {};
                    e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                    e.button.button = which;
                    e.button.down = down;
                    e.button.x = static_cast<float>(s_mouse.x);
                    e.button.y = static_cast<float>(s_mouse.y);
                    SDL_PushEvent(&e);
                }
            };
            if (byte == ScriptPcMark) {
                s_markHash = builtMapHash(*m);
            } else if (byte == ScriptPcCheckUndoRedo) {
                printf("pctest: undone and redone, the map %s as it was\n", builtMapHash(*m) == s_markHash ? "is" : "is NOT");
            } else if (byte == ScriptPcCheckUndone) {
                printf("pctest: undone, the map %s\n", builtMapHash(*m) != s_markHash ? "changed" : "NOT changed");
            } else if (byte == ScriptPcMarkTool) {
                toolBefore = b.tool;
            } else if (byte == ScriptPcCheckTool) {
                printf("pctest: T, the tool %d to %d\n", toolBefore, b.tool);
            } else if (byte == ScriptPcMarkFourth) {
                fourth = b.recent[3];
            } else if (byte == ScriptPcCheckFourth) {
                printf("pctest: 4, the brush %s the strip's fourth\n", sameRecent(b.recent[0], fourth) ? "is" : "is NOT");
            } else if (byte == ScriptPcCtrlY) {
                key(SDLK_Y, SDL_KMOD_LCTRL);
            } else if (byte == ScriptPcKeyT) {
                key(SDLK_T, SDL_KMOD_NONE);
            } else if (byte == ScriptPcKey4) {
                key(SDLK_4, SDL_KMOD_NONE);
            } else if (byte == ScriptPcMouseBack || byte == ScriptPcMouseForward) {
                button(byte == ScriptPcMouseBack ? SDL_BUTTON_X1 : SDL_BUTTON_X2);
            }
            byte = byte == ScriptPcKeyT || byte == ScriptPcKey4 || byte == ScriptPcCtrlY || byte == ScriptPcMouseBack || byte == ScriptPcMouseForward ? -1 : 0;
        } else if (byte == ScriptPrintToolLayer) {
            const MapMakerBuilder& b = m->builders[0];
            printf("tooltest: the tool %d (fill: 2), the layer %d (4: 3)\n", b.tool, b.layer);
            byte = 0;
        } else if (byte == ScriptClickRectangleTool || byte == ScriptCheckRectangleTool) {
            //(the toolbar's rectangle tool clicked, as the mouse's events: if the toolbar's drawn)
            static bool clicked = false;
            const SDL_Rect r = s_toolRect[1];
            if (byte == ScriptClickRectangleTool) {
                clicked = r.w > 0;
                for (const SDL_EventType type : {SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP}) {
                    if (!clicked)
                        break;
                    SDL_Event e {};
                    e.type = type;
                    if (type == SDL_EVENT_MOUSE_MOTION) {
                        e.motion.x = static_cast<float>(r.x + r.w / 2);
                        e.motion.y = static_cast<float>(r.y + r.h / 2);
                    } else {
                        e.button.x = static_cast<float>(r.x + r.w / 2);
                        e.button.y = static_cast<float>(r.y + r.h / 2);
                        e.button.button = SDL_BUTTON_LEFT;
                        e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                    }
                    SDL_PushEvent(&e);
                }
                byte = -1;
            } else {
                const MapMakerBuilder& b = m->builders[0];
                if (clicked)
                    printf("toolbartest: the rectangle clicked, the tool %d (1), the map %s\n", b.tool, builtMapHash(*m) == s_markHash ? "unchanged" : "CHANGED");
                else
                    printf("toolbartest: skipped (the toolbar wasn't drawn: --at-norender)\n");
                byte = 0;
            }
        } else if (byte == ScriptCheckJump) {
            const MapMakerBuilder& b = m->builders[0];
            printf("jumptest: the mouse to (18, 1), 3 ticks on the cursor's at (%d, %d): %s\n", b.cx, b.cy,
                b.cx == 18 && b.cy == 1 ? "there" : "NOT there");
            byte = 0;
        } else if (byte == ScriptMarkBuilt) {
            s_builtHash = builtMapHash(*m);
            byte = 0;
        } else if (byte == ScriptCheckRedone) {
            printf("redotest: redone all the way, the map %s as it was built (redo %zu bytes)\n",
                builtMapHash(*m) == s_builtHash ? "is" : "is NOT", m->redo.size());
            byte = 0;
        } else if (byte == ScriptCheckAllUndone) {
            printf("undotest: undone all the way, the map %s as it began (history %zu bytes)\n",
                builtMapHash(*m) == s_startHash ? "is" : "is NOT", m->history.size());
            byte = 0;
        } else if (byte == ScriptPrintKeys) {
            printf("keytest: paused %d, quitting %d, building %d\n", game_values.flags.pausegame ? 1 : 0, game_values.flags.exitinggame ? 1 : 0, building(0) ? 1 : 0);
            byte = 0;
        } else if (byte >= ScriptShiftPress && byte <= ScriptNothing) {
            if (byte == ScriptNothing) {
            } else if (byte == ScriptPrintLayerKeys) {
                printf("layerkeys: the layer %d\n", m->builders[0].layer + 1);
            } else {
                static const SDL_Keycode KEYS[3] = {SDLK_LSHIFT, SDLK_UP, SDLK_DOWN};
                SDL_Event key {};
                const bool down = (byte - ScriptShiftPress) % 2 == 0;
                key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                key.key.key = KEYS[(byte - ScriptShiftPress) / 2];
                key.key.down = down;
                SDL_PushEvent(&key);
            }
            byte = -1;
        } else if (byte >= ScriptKeyEnter) {
            const SDL_Keycode keys[3] = {SDLK_RETURN, SDLK_P, SDLK_ESCAPE};
            for (const bool down : {true, false}) {
                SDL_Event key {};
                key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                key.key.key = keys[byte - ScriptKeyEnter];
                key.key.down = down;
                SDL_PushEvent(&key);
            }
            byte = 0;
        } else if (byte >= ScriptBackspacePress) {
            SDL_Event key {};
            key.type = byte == ScriptBackspacePress ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            key.key.key = SDLK_BACKSPACE;
            key.key.down = byte == ScriptBackspacePress;
            SDL_PushEvent(&key);
            byte = 0;
        } else if (byte >= ScriptShot) {
            shot(("e" + std::to_string(byte - ScriptShot) + (byte == ScriptShot + 1 ? "_building" : byte == ScriptShot + 2 ? "_painted" : byte == ScriptShot + 3 ? "_palette" : byte == ScriptShot + 8 ? "_music_page" : byte == ScriptShot + 9 ? "_contents_page" : byte == ScriptShot + 10 ? "_warps" : byte == ScriptShot + 11 ? "_warps_page" : byte == ScriptShot + 12 ? "_hazards_page" : byte == ScriptShot + 13 ? "_platforms_page" : byte == ScriptShot + 14 ? "_hazards_platforms" : byte == ScriptShot + 15 ? "_undo_once" : byte == ScriptShot + 16 ? "_undone" : byte == ScriptShot + 17 ? "_rect" : byte == ScriptShot + 18 ? "_fill_erased" : byte == ScriptShot + 19 ? "_rect_undone" : byte == ScriptShot + 20 ? "_types" : byte == ScriptShot + 21 ? "_spawns" : byte == ScriptShot + 22 ? "_animated" : byte == ScriptShot + 23 ? "_weather_page" : byte == ScriptShot + 24 ? "_blocks_hidden_off" : byte == ScriptShot + 25 ? "_paste" : byte == ScriptShot + 26 ? "_paste_undone" : byte == ScriptShot + 27 ? "_rectangle" : byte == ScriptShot + 28 ? "_mouse_drawn" : byte == ScriptShot + 29 ? "_mouse_palette" : byte == ScriptShot + 30 ? "_mouse_item" : byte == ScriptShot + 31 ? "_all_undone" : byte == ScriptShot + 32 ? "_recent" : byte == ScriptShot + 33 ? "_recent_next" : byte == ScriptShot + 34 ? "_picked" : byte == ScriptShot + 35 ? "_cleared" : byte == ScriptShot + 36 ? "_clear_undone" : "_blocks")).c_str());
            byte = 0;
        }
        if (building(0) && byte >= 0)
            s_scriptByte[0] = byte;
        held = byte;
        hold = pace - 1;
        if (hold == 0 && step == steps.size()) {
            pressTab();    //(the switch: playing)
            doneAt = f;
        }
    }
    if (f == 60)
        shot("e0_playing");
    //(at a person's pace: from the building's end, a second's play, then the pause screen a while)
    const int slow = pace > 1 ? 6 : 1;
    const int end = doneAt < 0 ? -100000 : doneAt + (pace > 1 ? 60 : 20);
    if (f == end)
        shot("e5_played");
    //The pause screen: who may build; Save
    if (f == end + 10 * slow)
        game_values.flags.pausegame = true;
    if (f == end + 16 * slow)
        s_menuRow = matchedit::RowRights;
    if (f == end + 22 * slow)
        shot("e6_pause_rights");
    if (f == end + 26 * slow) {
        matchedit::pauseMenuPress(2);    //(Save)
    }
    if (pace > 1 && f == end + 60 * slow)
        game_values.flags.pausegame = false;    //(and on playing)
    if (f == end + 36 * slow) {
        shot("e7_saved");
        //(the test's map not left in the maps)
        if (!s_savedPath.empty())
            std::remove(s_savedPath.c_str());
    }
    if (f == end + 37 * slow)
        matchedit::pauseMenuPress(matchedit::RowClear);    //(Clear map, pressed once: "Press again")
    if (f == end + 39 * slow)
        shot("e7a_pause_clear_armed");
    if (f == end + 40 * slow)
        matchedit::pauseMenuPress(matchedit::RowControls);    //(the controls sheet, over the pause menu)
    if (f == end + 41 * slow)
        shot("e7c_controls");
    if (f == end + 42 * slow)
        s_helpOpen = false;
    if (f == end + 43 * slow)
        s_menuRow = matchedit::RowQuit;
    if (f == end + 44 * slow)
        shot("e7b_pause_quit");
    if (f == end + 48 * slow) {
        //(the mouse on the pause menu: Resume clicked)
        const SDL_Rect& row = s_pauseRowRect[matchedit::RowResume];
        for (const SDL_EventType type : {SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP}) {
            SDL_Event e {};
            e.type = type;
            e.button.x = e.motion.x = static_cast<float>(row.x + row.w / 2);
            e.button.y = e.motion.y = static_cast<float>(row.y + row.h / 2);
            if (type == SDL_EVENT_MOUSE_MOTION)
                e.motion.xrel = 4;
            else
                e.button.button = SDL_BUTTON_LEFT;
            matchedit::mouseEvent(e);
        }
    }
    if (f == end + 50 * slow)
        printf("mousetest: %s\n", s_pauseRowRect[matchedit::RowResume].w == 0 ? "skipped (the pause menu wasn't drawn: --at-norender)"
            : game_values.flags.pausegame ? "paused 1 after Resume clicked (FAILED)" : "paused 0 after Resume clicked");
    return false;    //(the match goes on: the others play while it builds)
}
