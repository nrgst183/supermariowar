#pragma once

// The game's timings for the Xbox debug overlay (L3 + R3: see platform/xbox/src/sdl_overlay.cpp):
// sections of each frame and counters. Measured only while the overlay is up; elsewhere (and on
// the other platforms) nothing is.

#include <cstdint>

namespace prof {

enum class Section : int {
    // The frame's parts (they don't overlap: the overlay's chart stacks them)
    Update,      // the ticks run this frame (the simulation, menus, the theater)
    Draw,        // drawing the frame
    // Inside those
    Ai,          // the CPU players' thinking
    NavBuild,    // the CPU players' path graph built again (a match starts, a block breaks)
    Seek,        // the theater jumping (a snapshot loaded and ticks run quietly)
    Checksum,    // a replay's or the network's state checksum
    SaveState,   // a rollback snapshot taken
    LoadState,   // a rollback snapshot loaded
    Music,       // a song loaded
    WorldDraw,   // the world map's picture drawn (a part each tick, or all of it)
    WorldAi,     // the world map: a computer team's next move looked for
    WorldUpdate, // the world map's update (its moves, its picture's part, the popups)
    PreviewWait, // the menus waiting for a map preview loading in the background
    Players,     // a match tick: the players' moves (their map collisions)
    Objects,     // a match tick: the objects' updates and the collisions between everything
    Effects,     // a match tick: the eyecandy, the mode's own thinking, the map's animation
    MenuInput,   // the menus: the current menu's buttons (and the autotest's)
    MenuUpdate,  // the menus: the current menu's controls updated
    MenuDraw,    // the menus: the current menu drawn (the menus draw in their tick)
    MenuEvents,  // the menus: the events and controllers read
    MenuOnline,  // the menus: the online lobby's and series' handling, the theater, the editors' lobby
    WorldBlit,   // the world map: its picture copied to the screen
    WorldSprites,// the world map: its players, vehicles and popups drawn
    MenuPreview, // the menus: a map preview drawn (the game's settings, a tour's stop)
    MenuFocus,   // the menus: the focused control's frame (and a value being changed)
    MenuHints,   // the menus: the title bar's hints and the footer's prompts
    MenuShade,   // the menus: the fade to or from black
    FocusRing,   // the focus frame's rings
    FocusEdges,  // a value being changed: its part pressed in, its edges shaded
    Count
};

enum class Counter : int {
    Ticks,       // the ticks run this frame
    Objects,
    Eyecandy,
    // The menus' last map preview loaded in the background, in ms (its worker: ui/MI_MapPreview.cpp)
    PreviewTotal,   // from start to done (the worker runs only when the menu waits: on one core, the
                    // rest went to the menu)
    PreviewMap,     // the map file
    PreviewBg,      // its background image
    PreviewDraw,    // the layers drawn
    PreviewTiles,   // of those, the tilesets' images loaded
    Count
};

#ifdef SMW_XBOX
bool on();
void add(Section section, uint64_t ns);
void count(Counter counter, int value);
uint64_t nowNs();

class Scope {
public:
    explicit Scope(Section section)
        : m_section(section)
        , m_start(on() ? nowNs() : 0)
    {}
    ~Scope()
    {
        if (m_start)
            add(m_section, nowNs() - m_start);
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    Section m_section;
    uint64_t m_start;
};
#else
inline bool on() { return false; }
inline void add(Section, uint64_t) {}
inline void count(Counter, int) {}
inline uint64_t nowNs() { return 0; }

class Scope {
public:
    explicit Scope(Section) {}
};
#endif

} // namespace prof
