#include "Platform.h"

#include <cstdio>

namespace platform {

namespace {
#ifdef SMW_XBOX
bool g_lowMemory = true;
#else
bool g_lowMemory = false;
#endif
} // namespace

bool lowMemory()
{
    return g_lowMemory;
}

void setLowMemory(bool on)
{
    g_lowMemory = on;
}

#ifdef SMW_XBOX

SDL_PixelFormat screenFormat()
{
    return SDL_PIXELFORMAT_ARGB1555;
}

SDL_Surface* compactSurface(SDL_Surface* surface)
{
    return SDL_XboxCompactSurface(surface);
}

bool keyToAlphaInPlace(SDL_Surface* surface)
{
    return SDL_XboxKeyToAlpha(surface);
}

void setCrashContext(const std::string& what)
{
    SDL_XboxSetCrashContext(what.c_str());
}

void log(const std::string& line)
{
    SDL_XboxLog(line.c_str());
}

uint64_t freeMemory()
{
    return SDL_XboxFreeMemory(nullptr);
}

bool dumpAllocations(const std::string& path, const std::string& label)
{
    return SDL_XboxDumpAllocations(path.c_str(), label.c_str());
}

uint64_t imageBytes()
{
    return SDL_XboxImageBytes();
}

bool settleFpu(unsigned short* x87Found, unsigned int* mxcsrFound)
{
    SDL_XboxSettleFpu(x87Found, mxcsrFound);
    return true;
}

bool peekFpu(unsigned short* x87, unsigned int* mxcsr)
{
    SDL_XboxPeekFpu(x87, mxcsr);
    return true;
}

StageStats takeStageStats()
{
    StageStats s;
    s.known = true;
    s.lowestFreeMb = static_cast<double>(SDL_XboxTakeStageLowest()) / (1024.0 * 1024.0);
    SDL_XboxTakeFrameStats(&s.frames, &s.averageMs, &s.worstMs, &s.slowFrames);
    SDL_XboxTakeImageCounts(&s.decoded, &s.cached);
    char late[1024];
    SDL_XboxTakeSlowFrames(late, sizeof(late));
    s.lateFrames = late;
    return s;
}

void perfNote(const std::string& line)
{
    SDL_XboxPerfNote(line.c_str());
}

void setVideoMode(int lines)
{
    SDL_XboxSetVideoMode(lines);
}

void perfFlush(const std::string& heading)
{
    SDL_XboxPerfDumpFlush(heading.c_str());
}

void setTestStatus(const std::string& line)
{
    SDL_XboxSetTestStatus(line.c_str());
}

void testLog(const std::string& line)
{
    SDL_XboxTestLog(line.c_str());
}

void setMemoryHud(bool on, const std::string& label)
{
    SDL_XboxSetMemoryHud(on, label.c_str());
}

std::string memoryReport()
{
    char text[1400];
    SDL_XboxMemoryReport(text, sizeof(text));
    return text;
}

std::string errorReport()
{
    char text[1600];
    SDL_XboxErrorReport(text, sizeof(text));
    return text;
}

void showReport(const std::string& heading, const std::string& title, const std::string& text)
{
    SDL_XboxShowReport(heading.c_str(), title.c_str(), text.c_str());
}

bool resultsStayOnScreen()
{
    return true;
}

#else

SDL_PixelFormat screenFormat()
{
    return SDL_PIXELFORMAT_ARGB8888;
}

SDL_Surface* compactSurface(SDL_Surface*)
{
    return nullptr;
}

bool keyToAlphaInPlace(SDL_Surface*)
{
    return false;
}

void setCrashContext(const std::string&) {}

void log(const std::string& line)
{
    fprintf(stderr, "%s\n", line.c_str());
}

uint64_t freeMemory()
{
    return 0;
}

bool dumpAllocations(const std::string&, const std::string&)
{
    return false;
}

uint64_t imageBytes()
{
    return 0;
}

bool settleFpu(unsigned short*, unsigned int*)
{
    return false;
}

bool peekFpu(unsigned short*, unsigned int*)
{
    return false;
}

StageStats takeStageStats()
{
    return {};
}

void perfNote(const std::string&) {}
void setVideoMode(int) {}
void perfFlush(const std::string&) {}

void setMemoryHud(bool, const std::string&) {}
void setTestStatus(const std::string&) {}

void testLog(const std::string& line)
{
    fprintf(stderr, "test: %s\n", line.c_str());
}

std::string memoryReport()
{
    return {};
}

std::string errorReport()
{
    return {};
}

void showReport(const std::string& heading, const std::string& title, const std::string& text)
{
    printf("\n%s: %s\n%s\n", heading.c_str(), title.c_str(), text.c_str());
}

bool resultsStayOnScreen()
{
    return false;
}

#endif

} // namespace platform
