// Xbox SDL3 compatibility layer: big allocations in pages of their own.
//
// The C library's malloc (picolibc's) keeps one contiguous heap that grows (sbrk) and never gives
// memory back. In 64 MB, the game's big blocks (images, 1-4 MB each; a map's layers) came and went
// between small ones that stayed: after a few, the heap had 10 MB free in pieces and no piece for
// the next 3 MB image. So a block of 64 KB or more gets pages of its own from the system
// (VirtualAlloc), given back when it's freed: any free pages make the next one, wherever they are.
//
// C++'s new and delete go through here (the vectors, the strings, the game's objects), and so do
// the surfaces' pixels and stb_image's buffers (sdlx_malloc). Each block starts with a header
// saying which kind it is, so a free of either kind finds its way.

#include <xtl.h>

#include "sdl_internal.h"

#include <cstdlib>
#include <cstring>
#include <new>

// ALLOCATION TRACKING (SMW_XBOX_ALLOC_TRACK, a CMake option, off by default): every live block is
// in a list, and counted under its "site", where it was allocated: the return address of the
// call that asked for it, and up to 3 more found on the stack (words that point just after a call
// instruction in the title's code: the build keeps no frame pointers to walk). The header grows to
// 32 bytes for it. SDL_XboxDumpAllocations writes them all out (tools: platform/xbox/alloc_dump.py
// turns the addresses into the game's functions and lines).
#include <cstdio>

namespace {
constexpr size_t k_big = 64 * 1024;
constexpr Uint32 k_small_magic = 0x534D4C31;    // "SML1"
constexpr Uint32 k_big_magic = 0x42494731;      // "BIG1"

#ifdef SMW_XBOX_ALLOC_TRACK
// 32 bytes, so the block after it stays 16-aligned
struct Header {
    Uint32 magic;
    Uint32 site;      // its g_sites index
    size_t size;
    Uint32 seq;       // the how-manyth allocation it was
    Header* prev;     // the live blocks' list
    Header* next;
    Uint32 pad[2];
};
constexpr size_t k_header = 32;
#else
// 16 bytes, so the block after it stays 16-aligned
struct Header {
    Uint32 magic;
    Uint32 pad;
    size_t size;
    size_t pad2;
};
constexpr size_t k_header = 16;
#endif
static_assert(sizeof(Header) <= k_header, "the header fits");

Header* headerOf(void* block)
{
    return reinterpret_cast<Header*>(static_cast<Uint8*>(block) - k_header);
}

#ifdef SMW_XBOX_ALLOC_TRACK
constexpr int k_depth = 6;
constexpr int k_sites = 8192;    // the last one: everything once the others are taken
struct Site {
    Uint32 pc[k_depth];
    Uint32 count;     // live blocks
    Uint32 bytes;     // their bytes
    Uint32 peak;      // the most bytes it had live
    Uint32 total;     // blocks it ever allocated
};
Site g_sites[k_sites];
int g_siteCount = 0;
Header* g_live = nullptr;
Uint32 g_seq = 0;

// A lock the same thread can take again (a dump's own file writes allocate): a critical section, not
// a spin. The map preview's worker runs at a low priority on the one core: the game's thread spinning
// on a lock it held never let it run to give it back (the menu froze)
CRITICAL_SECTION& trackLock()
{
    static struct Section {
        CRITICAL_SECTION section;
        Section() { InitializeCriticalSection(&section); }
    } s;
    return s.section;
}
void lock()
{
    EnterCriticalSection(&trackLock());
}
void unlock()
{
    LeaveCriticalSection(&trackLock());
}

// The title's code (the XBE's executable sections, all loaded at start): where a return address can be
struct Range {
    Uint32 lo, hi;
};
Range g_code[24];
int g_codeCount = -1;
void findCode()
{
    g_codeCount = 0;
    const Uint8* base = reinterpret_cast<const Uint8*>(0x10000);
    if (std::memcmp(base, "XBEH", 4) != 0)
        return;
    Uint32 count, headers;
    std::memcpy(&count, base + 0x11C, 4);
    std::memcpy(&headers, base + 0x120, 4);
    for (Uint32 k = 0; k < count && g_codeCount < 24; k++) {
        const Uint8* s = reinterpret_cast<const Uint8*>(headers + k * 0x38);
        Uint32 flags, va, vs;
        std::memcpy(&flags, s, 4);
        std::memcpy(&va, s + 4, 4);
        std::memcpy(&vs, s + 8, 4);
        if ((flags & 4) && (flags & 2))    //(executable, preloaded)
            g_code[g_codeCount++] = {va, va + vs};
    }
}
bool inCode(Uint32 a)
{
    for (int k = 0; k < g_codeCount; k++)
        if (a >= g_code[k].lo + 8 && a < g_code[k].hi)
            return true;
    return false;
}
// Just after a call: E8 rel32, or FF /2 (call r/m) in its 2, 3, 6 or 7 byte forms
bool afterCall(Uint32 a)
{
    if (!inCode(a))
        return false;
    const Uint8* p = reinterpret_cast<const Uint8*>(a);
    if (p[-5] == 0xE8)
        return true;
    static const int k_lengths[] = {2, 3, 6, 7};
    for (int len : k_lengths)
        if (p[-len] == 0xFF && ((p[-len + 1] >> 3) & 7) == 2)
            return true;
    return false;
}

Uint32 siteOf(Uint32 caller)
{
    Uint32 pc[k_depth] = {caller};
    //(the stack above: return addresses of the calls that led here, each once (an old copy of one
    //lies around too), from the caller's own up)
    Uint32 sp, top;
    __asm__ volatile("movl %%esp, %0" : "=r"(sp));
    __asm__ volatile("movl %%fs:4, %0" : "=r"(top));    //(the thread's stack base, NT_TIB.StackBase)
    Uint32 words = 256;
    if (top > sp && (top - sp) / 4 < words)
        words = (top - sp) / 4;
    const Uint32* stack = reinterpret_cast<const Uint32*>(sp);
    int found = 1;
    bool pastCaller = false;
    for (Uint32 k = 0; k < words && found < k_depth; k++) {
        const Uint32 a = stack[k];
        if (a == caller) {
            pastCaller = true;
            continue;
        }
        if (!pastCaller || !afterCall(a))
            continue;
        bool seen = false;
        for (int j = 1; j < found; j++)
            seen = seen || pc[j] == a;
        if (!seen)
            pc[found++] = a;
    }
    Uint32 h = 2166136261u;
    for (Uint32 a : pc)
        h = (h ^ a) * 16777619u;
    for (int probe = 0; probe < 64; probe++) {
        const int k = static_cast<int>((h + static_cast<Uint32>(probe)) % (k_sites - 1));
        Site& s = g_sites[k];
        if (s.total == 0) {
            std::memcpy(s.pc, pc, sizeof(pc));
            g_siteCount++;
            return static_cast<Uint32>(k);
        }
        if (std::memcmp(s.pc, pc, sizeof(pc)) == 0)
            return static_cast<Uint32>(k);
    }
    return k_sites - 1;
}

void track(Header* header, size_t size, Uint32 caller)
{
    lock();
    if (g_codeCount < 0)
        findCode();
    const Uint32 k = siteOf(caller);
    Site& s = g_sites[k];
    s.count++;
    s.bytes += static_cast<Uint32>(size);
    s.total++;
    if (s.bytes > s.peak)
        s.peak = s.bytes;
    header->site = k;
    header->seq = ++g_seq;
    header->prev = nullptr;
    header->next = g_live;
    if (g_live)
        g_live->prev = header;
    g_live = header;
    unlock();
}

void untrack(Header* header)
{
    lock();
    Site& s = g_sites[header->site < static_cast<Uint32>(k_sites) ? header->site : k_sites - 1];
    s.count--;
    s.bytes -= static_cast<Uint32>(header->size);
    if (header->prev)
        header->prev->next = header->next;
    else
        g_live = header->next;
    if (header->next)
        header->next->prev = header->prev;
    unlock();
}
#endif

void* allocate(size_t size, Uint32 caller)
{
    (void)caller;
    Header* header;
    if (size >= k_big) {
        void* pages = VirtualAlloc(NULL, size + k_header, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!pages)
            return nullptr;
        header = static_cast<Header*>(pages);
        header->magic = k_big_magic;
    } else {
        void* block = malloc(size + k_header);
        if (!block)
            return nullptr;
        header = static_cast<Header*>(block);
        header->magic = k_small_magic;
    }
    header->size = size;
#ifdef SMW_XBOX_ALLOC_TRACK
    track(header, size, caller);
#endif
    return reinterpret_cast<Uint8*>(header) + k_header;
}

void release(void* block)
{
    if (!block)
        return;
    Header* header = headerOf(block);
#ifdef SMW_XBOX_ALLOC_TRACK
    if (header->magic == k_big_magic || header->magic == k_small_magic)
        untrack(header);
#endif
    if (header->magic == k_big_magic) {
        header->magic = 0;
        VirtualFree(header, 0, MEM_RELEASE);
    } else {
        header->magic = 0;
        free(header);
    }
}

Uint32 callerOf(void* returnAddress)
{
    return static_cast<Uint32>(reinterpret_cast<uintptr_t>(returnAddress));
}
} // namespace

#define SDLX_CALLER callerOf(__builtin_return_address(0))

// ---- The dump -----------------------------------------------------------------------------------

extern "C" bool SDL_XboxDumpAllocations(const char* path, const char* label)
{
    FILE* out = fopen(path, "wb");
    if (!out)
        return false;
    Uint64 total = 0;
    const Uint64 free = SDL_XboxFreeMemory(&total);
    fprintf(out, "# smw allocation dump: %s\n", label);
    fprintf(out, "memory free %llu of %llu\n", static_cast<unsigned long long>(free), static_cast<unsigned long long>(total));
#ifndef SMW_XBOX_ALLOC_TRACK
    fprintf(out, "tracking off (build with SMW_XBOX_ALLOC_TRACK=ON)\n");
#else
    lock();
    //(the live blocks: totals, a size histogram (powers of 2), the largest ones)
    constexpr int k_largest = 100;
    struct Big {
        Uint32 size, site, seq, kind;
    };
    static Big largest[k_largest];
    int nLargest = 0;
    Uint32 histCount[32] = {}, histBytes[32] = {};
    Uint64 smallBytes = 0, bigBytes = 0;
    Uint32 smallCount = 0, bigCount = 0;
    uintptr_t lowest = ~uintptr_t(0), highest = 0;    //(the small blocks' span: the heap they hold open)
    for (Header* h = g_live; h; h = h->next) {
        if (h->magic != k_big_magic) {
            const uintptr_t at = reinterpret_cast<uintptr_t>(h);
            lowest = at < lowest ? at : lowest;
            highest = at + k_header + h->size > highest ? at + k_header + h->size : highest;
        }
        const Uint32 size = static_cast<Uint32>(h->size);
        const bool big = h->magic == k_big_magic;
        (big ? bigBytes : smallBytes) += size;
        (big ? bigCount : smallCount)++;
        int b = 0;
        while (b < 31 && (1u << (b + 1)) <= size)
            b++;
        histCount[b]++;
        histBytes[b] += size;
        if (nLargest < k_largest || size > largest[nLargest - 1].size) {
            int k = nLargest < k_largest ? nLargest++ : k_largest - 1;
            while (k > 0 && largest[k - 1].size < size) {
                largest[k] = largest[k - 1];
                k--;
            }
            largest[k] = {size, h->site, h->seq, big ? 1u : 0u};
        }
    }
    fprintf(out, "live small %u blocks %llu bytes, big (own pages) %u blocks %llu bytes, headers %u bytes\n", smallCount,
        static_cast<unsigned long long>(smallBytes), bigCount, static_cast<unsigned long long>(bigBytes),
        static_cast<unsigned>((smallCount + bigCount) * k_header));
    if (highest > lowest)
        fprintf(out, "heap span %08x-%08x %u bytes (live small blocks and headers in it: %llu)\n", static_cast<unsigned>(lowest),
            static_cast<unsigned>(highest), static_cast<unsigned>(highest - lowest),
            static_cast<unsigned long long>(smallBytes + smallCount * k_header));
    fprintf(out, "allocations so far %u, sites %d of %d\n", g_seq, g_siteCount, k_sites);
    for (int b = 0; b < 32; b++)
        if (histCount[b])
            fprintf(out, "hist %u %u %u\n", 1u << b, histCount[b], histBytes[b]);
    for (int k = 0; k < nLargest; k++)
        fprintf(out, "largest %u %s site %u seq %u\n", largest[k].size, largest[k].kind ? "big" : "small", largest[k].site,
            largest[k].seq);
    //(every site with blocks live, or that ever had any: its call stack, live count and bytes, peak, total)
    for (int k = 0; k < k_sites; k++) {
        const Site& s = g_sites[k];
        if (!s.total)
            continue;
        fprintf(out, "site %d live %u bytes %u peak %u total %u pc", k, s.count, s.bytes, s.peak, s.total);
        for (int d = 0; d < k_depth; d++)
            fprintf(out, " %08x", s.pc[d]);
        fprintf(out, "\n");
    }
    unlock();
#endif
    fprintf(out, "# end\n");
    fclose(out);
    return true;
}

extern "C" {

void* sdlx_malloc(size_t size)
{
    return allocate(size, SDLX_CALLER);
}

void* sdlx_calloc(size_t count, size_t size)
{
    const size_t bytes = count * size;
    if (size && bytes / size != count)
        return nullptr;
    void* block = allocate(bytes, SDLX_CALLER);
    //(new pages are zero already)
    if (block && bytes < k_big)
        memset(block, 0, bytes);
    return block;
}

void* sdlx_realloc(void* block, size_t size)
{
    if (!block)
        return allocate(size, SDLX_CALLER);
    if (!size) {
        release(block);
        return nullptr;
    }
    const size_t old = headerOf(block)->size;
    if (size <= old && (old < k_big || size >= old / 2))
        return block;
    void* bigger = allocate(size, SDLX_CALLER);
    if (!bigger)
        return nullptr;
    memcpy(bigger, block, old < size ? old : size);
    release(block);
    return bigger;
}

void sdlx_free(void* block)
{
    release(block);
}

bool sdlx_shrink(void* block, size_t size)
{
    if (!block)
        return false;
    Header* header = headerOf(block);
    if (header->magic != k_big_magic || size >= header->size)
        return false;
    //(the whole pages past the block's new end: decommitted, the region kept; its release frees it all)
    constexpr uintptr_t page = 4096;
    const uintptr_t end = reinterpret_cast<uintptr_t>(block) + size;
    const uintptr_t from = (end + page - 1) & ~(page - 1);
    const uintptr_t to = reinterpret_cast<uintptr_t>(block) + header->size;
    if (to > from && !VirtualFree(reinterpret_cast<void*>(from), to - from, MEM_DECOMMIT))
        return false;
#ifdef SMW_XBOX_ALLOC_TRACK
    lock();
    Site& s = g_sites[header->site < static_cast<Uint32>(k_sites) ? header->site : k_sites - 1];
    s.bytes -= static_cast<Uint32>(header->size - size);
    unlock();
#endif
    header->size = size;
    return true;
}

} // extern "C"


/* ---- C++ ------------------------------------------------------------------ */

void* operator new(size_t size)
{
    if (void* block = allocate(size ? size : 1, SDLX_CALLER))
        return block;
    throw std::bad_alloc();
}

void* operator new[](size_t size)
{
    if (void* block = allocate(size ? size : 1, SDLX_CALLER))
        return block;
    throw std::bad_alloc();
}

void* operator new(size_t size, const std::nothrow_t&) noexcept
{
    return allocate(size ? size : 1, SDLX_CALLER);
}

void* operator new[](size_t size, const std::nothrow_t&) noexcept
{
    return allocate(size ? size : 1, SDLX_CALLER);
}

void operator delete(void* block) noexcept { release(block); }
void operator delete[](void* block) noexcept { release(block); }
void operator delete(void* block, size_t) noexcept { release(block); }
void operator delete[](void* block, size_t) noexcept { release(block); }
void operator delete(void* block, const std::nothrow_t&) noexcept { release(block); }
void operator delete[](void* block, const std::nothrow_t&) noexcept { release(block); }

// Over-aligned (alignas above 16): rare; the block is over-allocated and aligned inside, with its
// start kept just before it
void* operator new(size_t size, std::align_val_t align)
{
    const size_t a = static_cast<size_t>(align);
    void* raw = allocate(size + a + sizeof(void*), SDLX_CALLER);
    if (!raw)
        throw std::bad_alloc();
    const uintptr_t start = reinterpret_cast<uintptr_t>(raw) + sizeof(void*);
    void* aligned = reinterpret_cast<void*>((start + a - 1) & ~(a - 1));
    reinterpret_cast<void**>(aligned)[-1] = raw;
    return aligned;
}

void* operator new[](size_t size, std::align_val_t align)
{
    return operator new(size, align);
}

void operator delete(void* block, std::align_val_t) noexcept
{
    if (block)
        release(reinterpret_cast<void**>(block)[-1]);
}

void operator delete[](void* block, std::align_val_t align) noexcept
{
    operator delete(block, align);
}

void operator delete(void* block, size_t, std::align_val_t align) noexcept
{
    operator delete(block, align);
}

void operator delete[](void* block, size_t, std::align_val_t align) noexcept
{
    operator delete(block, align);
}
