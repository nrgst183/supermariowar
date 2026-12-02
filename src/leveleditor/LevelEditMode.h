#pragma once

// What the level editor's mouse does on the map (edit_mode; leveleditor::shell::mode())
enum LevelEditMode : int {
    LevelModeBlocks = 0,         // the blocks
    LevelModeTiles = 1,          // the tiles
    LevelModeWarps = 2,          // the warps
    LevelModeMove = 3,           // selecting and moving what's on the map
    LevelModeNoPlayerSpawn = 4,  // the zones players don't spawn in
    LevelModeNoItemSpawn = 5,    // the zones items don't spawn in
    LevelModeTileTypes = 6,      // the tile types set apart from the tiles
    LevelModeMapItems = 7,       // the map items (springs, spikes...)
    LevelModeAnimatedTiles = 8,  // the animated tiles
};
