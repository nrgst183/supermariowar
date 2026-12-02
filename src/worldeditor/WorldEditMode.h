#pragma once

// What the world editor's mouse does on the map (edit_mode): the screen that chose it
enum WorldEditMode : int {
    WorldModeBackground = 0,     // the background tiles: land, water's edges (editor_edit)
    WorldModeForeground = 1,     // the foreground: stage objects, bridges (editor_stage with no stages)
    WorldModeConnection = 2,     // the paths' connections (editor_path)
    WorldModeStartDoor = 3,      // the start and the doors (editor_type)
    WorldModePathSprite = 4,     // the paths' pictures (editor_pathsprite)
    WorldModeVehicle = 5,        // the vehicles (editor_vehicles)
    WorldModeWarp = 6,           // the warps (editor_warp)
    WorldModeWater = 7,          // the water (editor_water)
    WorldModeBoundary = 8,       // the vehicles' bounds (editor_boundary)
    WorldModeStage = 9,          // the stages (editor_stage)
};
