// Memory for the PS4. Three things the toolchain's malloc needs help with:
//  - It only locks itself for threads it started, and the PS4 starts them.
//  - It draws from a pool of about 448 MB, while the console has far more
//    "direct" memory. Large blocks come from there instead.
//  - It asks the console for every large block and gives it back afterwards,
//    hundreds of times while a folder of pictures loads. So the memory for
//    large blocks is taken in one big piece, kept for as long as the app
//    runs, and shared out here.
// The linker sends every malloc, calloc, realloc and free here (--wrap).
#include <algorithm>
#include <atomic>
#include <cstring>
#include <pthread.h>
#include <orbis/libkernel.h>

extern "C" {
void* __real_malloc(size_t);
void* __real_realloc(void*, size_t);
void __real_free(void*);
size_t malloc_usable_size(void*);
}

namespace {

// From 224 KB on, malloc would go to the console every time; stay below that.
constexpr size_t kLarge = 128 << 10;
constexpr size_t kPiece = size_t(512) << 20, kAlign = 2 << 20;
constexpr uint64_t kMagic = 0x4176537475446F21ull;

struct Block {  // in front of every large block
    uint64_t magic;
    size_t size;             // with this head
    size_t asked;            // 0: free
    Block *before, *after;   // its neighbours in memory
    Block *last, *next;      // the other free ones
    uint64_t spare;
};
constexpr size_t kHead = sizeof(Block);
static_assert(kHead == 64, "keeps blocks on 64-byte boundaries");

pthread_mutex_t g_small = PTHREAD_MUTEX_INITIALIZER, g_large = PTHREAD_MUTEX_INITIALIZER;
struct Hold {
    explicit Hold(pthread_mutex_t& m) : m_(m) { pthread_mutex_lock(&m_); }
    ~Hold() { pthread_mutex_unlock(&m_); }
    pthread_mutex_t& m_;
};

struct Piece { char *begin, *end; };
Piece g_pieces[32];
std::atomic<int> g_count{0};
Block* g_free = nullptr;

void link(Block* b) {
    b->asked = 0;
    b->last = nullptr;
    b->next = g_free;
    if (g_free) g_free->last = b;
    g_free = b;
}
void unlink(Block* b) {
    (b->last ? b->last->next : g_free) = b->next;
    if (b->next) b->next->last = b->last;
}

// One more piece from the console, at least this large.
bool grow(size_t need) {
    const int n = g_count;
    if (n == int(sizeof g_pieces / sizeof *g_pieces)) return false;
    const size_t least = (need + kAlign - 1) & ~(kAlign - 1);
    for (size_t size = std::max(kPiece, least);; size = std::max(size / 2, least)) {
        off_t physical = 0;
        void* at = nullptr;
        if (sceKernelAllocateDirectMemory(0, off_t(sceKernelGetDirectMemorySize()), size, kAlign, 0 /* cached */, &physical) == 0) {
            if (sceKernelMapDirectMemory(&at, size, 0x3 /* read, write */, 0, physical, kAlign) == 0) {
                auto* b = static_cast<Block*>(at);
                *b = {kMagic, size, 0, nullptr, nullptr, nullptr, nullptr, 0};
                link(b);
                g_pieces[n] = {static_cast<char*>(at), static_cast<char*>(at) + size};
                g_count = n + 1;
                return true;
            }
            sceKernelReleaseDirectMemory(physical, size);
        }
        if (size == least) return false;
    }
}

Block* smallestFor(size_t need) {
    Block* best = nullptr;
    for (Block* b = g_free; b; b = b->next)
        if (b->size >= need && (!best || b->size < best->size)) best = b;
    return best;
}

void* newLarge(size_t n) {
    if (n > (size_t(1) << 32)) return nullptr;
    const size_t need = (n + kHead + kHead - 1) & ~(kHead - 1);
    Hold hold(g_large);
    Block* b = smallestFor(need);
    if (!b) b = grow(need) ? smallestFor(need) : nullptr;
    if (!b) return nullptr;
    unlink(b);
    if (b->size - need >= kLarge / 2) {  // leave the rest to others
        auto* rest = reinterpret_cast<Block*>(reinterpret_cast<char*>(b) + need);
        *rest = {kMagic, b->size - need, 0, b, b->after, nullptr, nullptr, 0};
        if (b->after) b->after->before = rest;
        b->after = rest;
        b->size = need;
        link(rest);
    }
    b->asked = n;
    return b + 1;
}

// The head of a large block, or null for any other pointer.
Block* asLarge(void* p) {
    for (int i = g_count; i-- > 0;)
        if (p >= g_pieces[i].begin && p < g_pieces[i].end) {
            auto* b = static_cast<Block*>(p) - 1;
            if (b->magic != kMagic || !b->asked) __builtin_trap();  // freed twice, or overwritten
            return b;
        }
    return nullptr;
}

void freeLarge(Block* b) {
    const auto join = [](Block* a, Block* gone) {  // `gone` follows a
        gone->magic = 0;
        a->size += gone->size;
        a->after = gone->after;
        if (a->after) a->after->before = a;
    };
    Hold hold(g_large);
    if (b->after && !b->after->asked) { unlink(b->after); join(b, b->after); }
    if (b->before && !b->before->asked) { Block* a = b->before; unlink(a); join(a, b); b = a; }
    link(b);
}

}  // namespace

extern "C" {

#ifndef AV_TEST_FOLDER
// malloc's advice that the console may have the pages of a freed block back.
// They will be needed again: keep them.
int __madvise(void*, size_t, int) { return 0; }
#endif

void* __wrap_malloc(size_t n) {
    if (n >= kLarge)
        if (void* p = newLarge(n)) return p;
    Hold hold(g_small);
    return __real_malloc(n);
}

void __wrap_free(void* p) {
    if (!p) return;
    if (Block* b = asLarge(p)) { freeLarge(b); return; }
    Hold hold(g_small);
    __real_free(p);
}

void* __wrap_calloc(size_t a, size_t b) {
    size_t n;
    if (__builtin_mul_overflow(a, b, &n)) return nullptr;
    void* p = __wrap_malloc(n);
    if (p) memset(p, 0, n);
    return p;
}

void* __wrap_realloc(void* p, size_t n) {
    if (!p) return __wrap_malloc(n);
    Block* b = asLarge(p);
    if (!b && n < kLarge) {
        Hold hold(g_small);
        return __real_realloc(p, n);
    }
    if (b && n >= kLarge && n <= b->size - kHead) { b->asked = n; return p; }
    const size_t had = b ? b->asked : malloc_usable_size(p);
    void* q = __wrap_malloc(n);
    if (!q) return nullptr;
    memcpy(q, p, std::min(had, n));
    __wrap_free(p);
    return q;
}

}  // extern "C"
