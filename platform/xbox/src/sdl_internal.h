// Shared between the Xbox SDL3 compatibility layer's source files.
// Must not include Xbox headers (included by TUs that don't use them).
#pragma once

#include <SDL3/SDL.h>

// Events (sdl_events.cpp)
void sdlx_events_init();
void sdlx_events_quit();
void sdlx_push_event(const SDL_Event& event);

// Audio (sdl_mixer.cpp): delivers the "track stopped" callbacks of tracks that
// finished on the mixer thread, on the game's thread
void sdlx_mixer_dispatch_callbacks();

// Audio stopped for good (sdl_mixer.cpp): the mixer thread ended, the stream and DirectSound
// released, so the sound chip isn't left playing into memory the next program (the dashboard) uses
void sdlx_audio_shutdown();

// Video (sdl_video.cpp)
void sdlx_video_quit();
// The GPU's queued work finished and the last frame kept on screen: nothing left for it to do
// when the next program starts
void sdlx_video_shutdown();

// Leaving for the dashboard (sdl_core.cpp): the audio, the GPU and the network put to rest first
// (once), then XLaunchNewImage; an in-game reset's (Back + Start + both triggers, sdl_events.cpp)
// as well as the game's own exit
[[noreturn]] void sdlx_leave_to_dashboard();
// The back buffers wanted: 1 (double buffering), 2 (triple); the disc's --xbox-buffers N (sdl_main_xbox.cpp)
extern int g_sdlx_wanted_back_buffers;
// The highest video mode wanted (the disc's --xbox-video 480 / 720 / 1080; 0: the highest the dashboard
// allows, on a TV it says is widescreen). The game draws 640 x 480 either way: 480 lines show it unscaled,
// 720p 1.5 times, 1080i 2.25 times, 4:3 in the middle
extern int g_sdlx_video_mode;
extern bool g_sdlx_video_forced;    // --xbox-video given: the settings' mode (SDL_XboxSetVideoMode) doesn't change it
extern bool g_sdlx_no_audio;
extern bool g_sdlx_fresh_cache;    // --xbox-fresh-cache: the cache drive formatted at the start (a first boot; tests)    // --xbox-no-audio: no DirectSound, no mixer thread (tests)

// The debug overlay (sdl_overlay.cpp): a frame begins presenting (the game's work is done), the
// present's own time (cycles), and the overlay drawn into the frame's pixels (when it's on)
extern char g_sdlx_video_desc[96];
void sdlx_overlay_frame();
// After a present: the screen refreshes since the last one (1: every refresh had a new frame; 2: one
// was shown twice, a dropped frame). The test stage's counts are by these
void sdlx_overlay_vblanks(unsigned refreshes);
void sdlx_overlay_presented(Uint64 cycles);
// (`bpp`: the pixels' size: 4 for X8R8G8B8, 2 for the screen's ARGB1555)
void sdlx_overlay_draw(Uint8* pixels, int pitch, int bpp);

// Time (sdl_core.cpp)
Uint64 sdlx_ticks_ns();

// Files read and written with the system's calls, in big blocks (sdl_core.cpp). The C library's stdio
// goes through a 512-byte buffer: a big file read with fread is thousands of small reads, about
// 2 MB/s from the hard disk (the image cache: 32 MB at startup, 15 seconds). A file is nullptr if
// it can't be opened; reads and writes are all of `bytes` or false.
void* sdlx_open(const char* path, bool write);
Sint64 sdlx_size(void* file);
bool sdlx_read(void* file, void* dst, Uint64 bytes);
bool sdlx_write(void* file, const void* src, Uint64 bytes);
void sdlx_close(void* file);

// Load stats (SDL_XboxTakeLoadStats): the images' (sdl_image.cpp) and the sounds' (sdl_mixer.cpp)
extern SDL_XboxLoadStats g_sdlx_image_stats;
extern SDL_XboxLoadStats g_sdlx_sound_stats;

// Sets the x87 FPU to 53-bit (double) precision, so double maths gives the same
// results every time (game replays and rollback need that); floats use SSE.
// Called at startup and every frame, in case a library changed it.
void sdlx_set_fpu_precision();

// Debug output: the debugger/xbWatson log, and stdout
void sdlx_log(const char* fmt, ...);
// The log's last lines, oldest first (the crash screen shows them): up to `count`; returns how many
int sdlx_log_tail(const char** lines, int count);

// A crash (the exception filter, sdl_main_xbox.cpp; an error message box, the game's last catch):
// the error on the screen, with what the game was doing (SDL_XboxSetCrashContext), the memory
// and the log's last lines, until a controller's button; then the dashboard (sdl_video.cpp)
[[noreturn]] void sdlx_fatal(const char* title, const char* message);
// The crash screen's picture (sdl_overlay.cpp) and the game's last context (sdl_core.cpp)
void sdlx_fatal_draw(Uint8* pixels, int pitch, int bpp, const char* title, const char* message);
const char* sdlx_crash_context();
// An error reported (SDL_SetError): onto the test strip's log, if a test shows it
void sdlx_test_note_error(const char* text);
// The 32-bit images drawn onto the 16-bit screen since the last call, the costliest first, as lines
int sdlx_take_slow32(char* out, int size, double nsPerMillionCycles);
// Waits for a controller's button to be pressed, after all were released (sdl_events.cpp)
void sdlx_wait_for_button();

// Memory: the surfaces' pixels (sdl_surface.cpp) and the sounds' samples (sdl_mixer.cpp), in bytes,
// and the lowest free memory seen (sampled at each present and log line: sdl_core.cpp)
extern Uint64 g_sdlx_surface_bytes;
// Big blocks (64 KB or more) in pages of their own, given back when freed (sdl_memory.cpp: the C
// library's heap only grows, and fragments); C++'s new and delete use them too
extern "C" {
void* sdlx_malloc(size_t size);
void* sdlx_calloc(size_t count, size_t size);
void* sdlx_realloc(void* block, size_t size);
void sdlx_free(void* block);
// A block made smaller where it is: a big one's pages past `size` given back (true); a small one
// can't be (false: it stays as it was)
bool sdlx_shrink(void* block, size_t size);
}
// The live surfaces, named (an image's file; "blank WxH" otherwise): the crash and report screens
// list the biggest, to see where the memory is
void sdlx_surface_name(SDL_Surface* surface, const char* name);
// The `count` biggest, as "1200K name" lines; returns how many
int sdlx_biggest_surfaces(char (*lines)[64], int count);
// The images by folder (a name's first part: "skins", "tilesets", "blank" for the made ones), the
// biggest first: "skins 3.1 MB (40), ..." (the test's report: where the memory was at its lowest)
int sdlx_surface_groups(char* out, int size);
// An ARGB8888 surface of these pixels (from sdlx_malloc) (malloc'ed, w * 4 bytes a row), which it takes over (and frees)
SDL_Surface* sdlx_adopt_pixels(int w, int h, void* pixels);
extern Uint64 g_sdlx_sound_bytes;
void sdlx_memory_sample();
// An error reported (SDL_SetError): counted for the test report, its first time logged
void sdlx_note_error(const char* text);
// The lowest free memory seen (bytes), for the readout
Uint64 sdlx_memory_lowest();
// The crash screen's picture with another heading (a report: the memory test's)
void sdlx_report_draw(Uint8* pixels, int pitch, int bpp, const char* heading, Uint32 color, const char* title, const char* message);
// A report too long for one screen, in pages: where each starts (up to max), and one page drawn
int sdlx_report_pages(const char* message, const char** starts, int max);
void sdlx_report_page_draw(Uint8* pixels, int pitch, int bpp, const char* heading, Uint32 color, const char* title, const char* page,
                           int number, int pages);
// sdlx_wait_for_button, giving up after this many milliseconds (false: no button)
bool sdlx_wait_for_button_ms(int ms);

// Profiler: where the frame time goes, shown on screen (Back + White + Black toggle it).
// Times are CPU cycles (rdtsc), summed until the overlay takes them each second.
struct SdlxProfile {
    volatile Uint64 blit = 0;      // SDL_BlitSurface / SDL_BlitSurfaceScaled
    volatile Uint64 fill = 0;      // SDL_FillSurfaceRect
    volatile Uint64 copy = 0;      // frame copy into the back buffer
    volatile Uint64 swap = 0;      // D3D swap (includes the wait for the vertical blank)
    volatile Uint64 mixer = 0;     // audio mixing (mixer thread, above the game's)
    volatile Uint64 decode = 0;    // the music's decoding (its own thread, below the game's)
    volatile Uint32 blits = 0;
    volatile Uint32 blit_pixels = 0;
};
extern SdlxProfile g_sdlx_profile;
extern bool g_sdlx_overlay;
// The blits' time and pixels by the way they went (sdl_surface.cpp; a test's perf dump shows them)
constexpr int k_blit_paths = 8;
extern volatile Uint64 g_sdlx_blit_path_cycles[k_blit_paths];
extern volatile Uint32 g_sdlx_blit_path_px[k_blit_paths];
extern const char* const g_sdlx_blit_path_names[k_blit_paths];

// The game's own thread (main's: sdlx_note_main_thread). The profile counts its blits and fills
// only: the others' would mix in time that isn't the frame's, and adding to a 64-bit count from two
// threads loses or garbles it (the overlay showed millions of ms)
void sdlx_note_main_thread();
bool sdlx_on_main_thread();

inline Uint64 sdlx_cycles()
{
    return __builtin_ia32_rdtsc();
}
