// Memory for the PS4. Two things the toolchain's malloc needs help with:
//  - It only locks itself for threads it started, and the PS4 starts them.
//  - It draws from a pool of about 448 MB, while the console has far more
//    "direct" memory. Large blocks come from there instead.
// The linker sends every malloc, calloc, realloc and free here (--wrap).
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

pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
constexpr size_t kLarge = 1 << 20, kPage = 0x10000, kHead = 64;
constexpr uint64_t kMagic = 0x4176537475446F21ull;

struct Large {
    uint64_t magic;
    Large* self;
    off_t physical;
    size_t total, asked;
};

// Large blocks always start 64 bytes into a page.
Large* asLarge(void* p) {
    if ((reinterpret_cast<uintptr_t>(p) & 0x3FFF) != kHead) return nullptr;
    auto* l = reinterpret_cast<Large*>(static_cast<char*>(p) - kHead);
    return l->magic == kMagic && l->self == l ? l : nullptr;
}

void* newLarge(size_t n) {
    if (n > (size_t(1) << 32)) return nullptr;
    size_t total = (n + kHead + kPage - 1) & ~(kPage - 1);
    off_t physical = 0;
    if (sceKernelAllocateDirectMemory(0, off_t(sceKernelGetDirectMemorySize()), total, kPage, 0 /* cached */, &physical) != 0) return nullptr;
    void* at = nullptr;
    if (sceKernelMapDirectMemory(&at, total, 0x3 /* read, write */, 0, physical, kPage) != 0) {
        sceKernelReleaseDirectMemory(physical, total);
        return nullptr;
    }
    auto* l = static_cast<Large*>(at);
    *l = {kMagic, l, physical, total, n};
    return static_cast<char*>(at) + kHead;
}

void freeLarge(Large* l) {
    Large copy = *l;
    l->magic = 0;
    sceKernelMunmap(l, copy.total);
    sceKernelReleaseDirectMemory(copy.physical, copy.total);
}

}  // namespace

extern "C" {

void* __wrap_malloc(size_t n) {
    if (n >= kLarge)
        if (void* p = newLarge(n)) return p;
    pthread_mutex_lock(&g_lock);
    void* p = __real_malloc(n);
    pthread_mutex_unlock(&g_lock);
    return p;
}

void __wrap_free(void* p) {
    if (!p) return;
    if (Large* l = asLarge(p)) { freeLarge(l); return; }
    pthread_mutex_lock(&g_lock);
    __real_free(p);
    pthread_mutex_unlock(&g_lock);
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
    Large* l = asLarge(p);
    if (!l && n < kLarge) {
        pthread_mutex_lock(&g_lock);
        void* q = __real_realloc(p, n);
        pthread_mutex_unlock(&g_lock);
        return q;
    }
    size_t had = l ? l->asked : malloc_usable_size(p);
    void* q = __wrap_malloc(n);
    if (!q) return nullptr;
    memcpy(q, p, had < n ? had : n);
    __wrap_free(p);
    return q;
}

}  // extern "C"
