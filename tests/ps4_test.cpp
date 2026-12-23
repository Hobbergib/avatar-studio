// Runs the PS4 program's own main() on this computer. The PS4 system calls
// are replaced by the small stand-ins below, so this checks our side of the
// conversation, not Sony's.
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <pthread.h>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <orbis/Sysmodule.h>
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/Pad.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

#include "../src/core/decode.h"
#include "../src/core/dds.h"
#include "../src/core/file_info.h"
#include "../src/core/store.h"
#include "../src/ps4/menu_report.h"
#include "../src/ps4/network.h"
#include "../src/ps4/video.h"
#include "../src/ui/layout.h"
#include "check.h"
#include "sockets.h"

using namespace av;
int g_failed = 0, g_checks = 0;
int ps4_main();

// As in the PS4 program, where these are linked in and use src/ps4/heap.cpp.
void* operator new(size_t n) { void* p = malloc(n ? n : 1); if (!p) abort(); return p; }
void* operator new[](size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { free(p); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }

static const std::string kRoot = AV_TEST_FOLDER;
static std::string g_shots;
static std::atomic<int64_t> g_direct{0};
static bool g_noDirect = false;
static std::atomic<int> g_directCalls{0}, g_unmaps{0}, g_looks{0};  // looks: questions about one file
static std::map<std::string, int> g_opened;  // files and folders, and how often
static pthread_mutex_t g_openedLock = PTHREAD_MUTEX_INITIALIZER;
static std::atomic<double> g_lastOpened{0};
static double seconds() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return double(t.tv_sec) + double(t.tv_nsec) / 1e9; }
static void opened(const char* path) {
    pthread_mutex_lock(&g_openedLock);
    g_opened[path]++;
    pthread_mutex_unlock(&g_openedLock);
    if (strstr(path, ".jpg")) g_lastOpened = seconds();
}
static Pixel* g_buffers[2];
static int64_t g_submitted = 0, g_shown = 0;
static int g_lastBuffer = -1, g_prios = 0, g_videoError = 0;
static std::string g_popUps;
static uint64_t g_micros = 5000000;
static bool g_running = false, g_splash = true;
static void onFlip(int buffer);

// The PS4's file info, byte for byte: 2-byte mode and link count, size at byte 72.
static int32_t consoleInfo(int failed, const struct stat& s, void* out) {
    if (failed) return int32_t(0x80020002);
    unsigned char b[120] = {};
    auto put = [&](size_t at, auto v) { memcpy(b + at, &v, sizeof v); };
    put(0, uint32_t(s.st_dev)); put(4, uint32_t(s.st_ino)); put(8, uint16_t(s.st_mode)); put(10, uint16_t(s.st_nlink));
    put(24, s.st_atim); put(40, s.st_mtim); put(56, s.st_ctim);
    put(72, int64_t(s.st_size)); put(80, int64_t(s.st_blocks)); put(88, uint32_t(s.st_blksize));
    memcpy(out, b, sizeof b);
    return 0;
}

extern "C" {
int __real_open(const char*, int, ...);
int __wrap_open(const char* path, int flags, ...) { opened(path); return __real_open(path, flags, 0777); }
DIR* __real_opendir(const char*);
DIR* __wrap_opendir(const char* path) { opened(path); return __real_opendir(path); }
int32_t sceKernelStat(const char* path, OrbisKernelStat* out) { g_looks++; struct stat s; int bad = stat(path, &s); return consoleInfo(bad, s, out); }
int32_t sceKernelFstat(int32_t f, OrbisKernelStat* out) { struct stat s; int bad = fstat(f, &s); return consoleInfo(bad, s, out); }
size_t sceKernelGetDirectMemorySize() { return size_t(5) << 30; }
int32_t sceKernelAllocateDirectMemory(off_t, off_t, size_t n, size_t align, int32_t, off_t* out) {
    static std::atomic<int64_t> next{0};
    CHECK(n % 0x4000 == 0 && align % 0x4000 == 0);
    if (g_noDirect) return int32_t(0x80020023);
    *out = next.fetch_add(int64_t(n)) + 0x4000;
    g_direct += int64_t(n);
    g_directCalls++;
    return 0;
}
int32_t sceKernelMapDirectMemory(void** at, size_t n, int32_t, int32_t, off_t, size_t align) {
    char* p = static_cast<char*>(mmap(nullptr, n + align, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    if (p == MAP_FAILED) return -1;
    char* a = reinterpret_cast<char*>((reinterpret_cast<uintptr_t>(p) + align - 1) & ~(align - 1));
    if (a > p) munmap(p, size_t(a - p));
    munmap(a + n, size_t(p + align - a));
    *at = a;
    return 0;
}
int32_t sceKernelMunmap(void* p, size_t n) { g_unmaps++; return munmap(p, n); }
int32_t sceKernelReleaseDirectMemory(off_t, size_t n) { g_direct -= int64_t(n); return 0; }
uint64_t sceKernelGetProcessTime(void) { return g_micros; }
int32_t sceKernelCreateEqueue(OrbisKernelEqueue* q, const char*) { *q = 7; return 0; }
int32_t sceKernelWaitEqueue(OrbisKernelEqueue q, OrbisKernelEvent*, int32_t, int32_t* n, OrbisKernelUseconds*) {
    CHECK(q == 7);
    usleep(300);
    g_shown = g_submitted;  // the TV refreshed
    *n = 1;
    return 0;
}
// The app only waits like this when it can't go on: it has to have said why.
int32_t sceKernelUsleep(OrbisKernelUseconds t) {
    if (t < 1000000) return usleep(t);
    CHECK(g_popUps == "Avatar Studio can't use the display: sceVideoOutOpen 0x80290009\n");
    _exit(g_failed ? 1 : 0);
}
int32_t sceKernelSendNotificationRequest(int32_t device, OrbisNotificationRequest* r, size_t n, int32_t) {
    CHECK(device == 0 && n == 0xC30 && r->type == NotificationRequest);
    g_popUps += std::string(r->message) + "\n";
    return 0;
}
int32_t sceKernelGetSystemSwVersion(OrbisKernelSwVersion* v) { strcpy(v->VersionString, "14.020.001"); return 0; }
int scePthreadSetprio(pthread_t, int p) { CHECK(p > 700 && p <= 767); g_prios++; return 0; }
// The console loads system libraries by itself for games only. In an app like
// this one, the first call into a library it hasn't loaded ends the app.
static std::map<int, bool> g_loaded;
static uint32_t g_loadError = 0;
uint32_t sceSysmoduleLoadModuleInternal(OrbisSysModuleInternal m) { if (g_loadError) return g_loadError; g_loaded[int(m)] = true; return 0; }
static void uses(int m) { if (!g_loaded[m]) { g_loaded[m] = true; printf("a call into library 0x%08x, which is not loaded\n", unsigned(m)); CHECK(!"library loaded"); } }
int32_t sceVideoOutOpen(OrbisUserServiceUserId, int32_t, int32_t, const void*) { uses(int(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT)); return g_videoError ? g_videoError : 3; }
int32_t sceVideoOutAddFlipEvent(OrbisKernelEqueue, int32_t, void*) { uses(int(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT)); return 0; }
void sceVideoOutSetBufferAttribute(void*, uint32_t, uint32_t, uint32_t, uint32_t w, uint32_t h, uint32_t pitch) { uses(int(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT)); CHECK(w == 1920 && h == 1080 && pitch == 1920); }
int32_t sceVideoOutRegisterBuffers(int32_t, int32_t, void* const* b, int32_t n, const OrbisVideoOutBufferAttribute*) { uses(int(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT));
    CHECK(n == 2);
    for (int i = 0; i < 2; i++) { g_buffers[i] = static_cast<Pixel*>(b[i]); CHECK(reinterpret_cast<uintptr_t>(b[i]) % (2 << 20) == 0); }
    return 0;
}
int32_t sceVideoOutSetFlipRate(int32_t, int32_t) { uses(int(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT)); return 0; }
int32_t sceVideoOutGetFlipStatus(int32_t, OrbisVideoOutFlipStatus* s) { uses(int(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT)); memset(s, 0, sizeof *s); s->flipArg = g_shown ? g_shown : -1; return 0; }
int32_t sceVideoOutSubmitFlip(int32_t h, int32_t b, uint32_t mode, int64_t arg) { uses(int(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT));
    CHECK(h == 3 && mode == 1 && b != g_lastBuffer && arg == g_submitted + 1);
    CHECK(g_shown == g_submitted);  // never draws on a buffer that is on screen
    g_lastBuffer = b;
    g_submitted = arg;
    g_micros += 16667;
    if (g_running) onFlip(b);
    return 0;
}

// The network. Names lead to made-up addresses, and those to
// tests/web_server.py. Errors are the console's: 0x80410100 and a BSD number.
static bool g_online = true, g_noSysctl = false, g_noDevice = false, g_hollow = false;
static std::atomic<int> g_sockets{0}, g_resolvers{0};
static int g_doors[4];  // the ports behind 203.0.113.0 to .3
static bool g_netReady = false;
static int32_t netError() { return int32_t(0x80410100u | (errno == EAGAIN ? 35u : errno == ECONNREFUSED ? 61u : errno == ECONNRESET ? 54u : unsigned(errno))); }
int32_t sceNetInit() { uses(int(ORBIS_SYSMODULE_INTERNAL_NET)); g_netReady = true; return 0; }
int32_t sceNetPoolCreate(const char* name, int32_t size, int32_t flags) { uses(int(ORBIS_SYSMODULE_INTERNAL_NET)); CHECK(g_netReady && strlen(name) < 32 && size >= 4096 && size % 4096 == 0 && flags == 0); return 5; }
OrbisNetId sceNetResolverCreate(const char* name, int32_t pool, int32_t flags) { uses(int(ORBIS_SYSMODULE_INTERNAL_NET)); CHECK(strlen(name) < 32 && pool == 5 && flags == 0); g_resolvers++; return 40; }
int32_t sceNetResolverDestroy(OrbisNetId r) { CHECK(r == 40); g_resolvers--; return 0; }
int32_t sceNetResolverStartNtoa(OrbisNetId r, const char* host, OrbisNetInAddr* a, int32_t, int32_t, int32_t flags) {
    CHECK(r == 40 && flags == 0);
    const std::string h = host;
    if (h == "nowhere.test") return int32_t(0x804101E6);
    const uint32_t last = h == "mute.test" ? 1 : h == "refused.test" ? 2 : 0;
    a->s_addr = h == "blocked.test" ? 0 : h == "home.test" ? 0x0100007Fu : 203u | 113u << 16 | last << 24;
    return 0;
}
OrbisNetId sceNetSocket(const char* name, int32_t family, int32_t type, int) {
    CHECK(strlen(name) < 32 && family == 2 && type == 1);
    g_sockets++;
    return socket(AF_INET, SOCK_STREAM, 0);
}
int32_t sceNetSocketClose(OrbisNetId s) { g_sockets--; return close(s) ? netError() : 0; }
int32_t sceNetSetsockopt(OrbisNetId, int32_t level, int32_t name, const void* v, OrbisNetSocklen_t n) {
    int value;
    memcpy(&value, v, 4);
    CHECK(n == 4 && ((level == 0xFFFF && name == 0x1109 && value >= 3000000 && value <= 20000000) || (level == 6 && name == 1 && value == 1)));
    return 0;
}
int32_t sceNetConnect(OrbisNetId s, const OrbisNetSockaddr* a, OrbisNetSocklen_t n) {
    uint8_t b[16];
    memcpy(b, a, 16);  // length, family, port and address with the high byte first
    CHECK(n == 16 && b[0] == 16 && b[1] == 2 && b[2] == 1 && b[3] == 187 && b[4] == 203 && b[6] == 113 && b[7] < 4);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(uint16_t(g_doors[b[7]]));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return connect(s, reinterpret_cast<sockaddr*>(&to), sizeof to) ? netError() : 0;
}
// 0x80: come back at once if there is nothing.
int32_t sceNetSend(OrbisNetId s, const void* p, size_t n, int flags) { CHECK(flags == 0x80); const ssize_t k = send(s, p, n, MSG_DONTWAIT | MSG_NOSIGNAL); return k < 0 ? netError() : int32_t(k); }
int32_t sceNetRecv(OrbisNetId s, void* p, size_t n, int flags) { CHECK(flags == 0x80); const ssize_t k = recv(s, p, n, MSG_DONTWAIT); return k < 0 ? netError() : int32_t(k); }
int32_t fakeClock(int32_t which, timespec* t) asm("sceKernelClockGettime");
int32_t fakeClock(int32_t which, timespec* t) { CHECK(which == 0); return clock_gettime(CLOCK_REALTIME, t); }
int sysctl(const int* name, unsigned words, void* p, size_t* n, const void* set, size_t size) {
    CHECK(words == 2 && name[0] == 1 && name[1] == 37 && !set && !size && *n <= 256);  // kern.arandom
    if (g_hollow) return 0;  // says it worked, and leaves nothing: what the emulator does
    return g_noSysctl || getentropy(p, *n) ? -1 : 0;
}
int32_t sceKernelOpen(const char* path, int32_t flags, OrbisKernelMode) { CHECK(!strcmp(path, "/dev/urandom") && flags == 0); return g_noDevice ? int32_t(0x80020002) : open(path, O_RDONLY); }
size_t sceKernelRead(int32_t f, void* p, size_t n) { return size_t(read(f, p, n)); }
int32_t sceKernelClose(int32_t f) { return close(f); }

int32_t sceNetCtlInit() { uses(int(ORBIS_SYSMODULE_INTERNAL_NETCTL)); return 0; }
int32_t sceNetCtlGetInfo(int32_t what, OrbisNetCtlInfo* i) { uses(int(ORBIS_SYSMODULE_INTERNAL_NETCTL)); CHECK(what == 14); if (!g_online) return int32_t(0x80412108); strcpy(i->ip_address, "192.168.1.20"); return 0; }
int32_t sceUserServiceInitialize(void*) { uses(int(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE)); return 0; }
int32_t sceUserServiceGetInitialUser(int32_t* u) { uses(int(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE)); *u = 0x10000001; return 0; }
int32_t sceUserServiceGetForegroundUser(int32_t* u) { uses(int(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE)); *u = 0x10000001; return 0; }
int32_t sceSystemServiceHideSplashScreen(void) { uses(int(ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE)); CHECK(g_submitted == 1); g_splash = false; return 0; }
int32_t scePadInit(void) { uses(int(ORBIS_SYSMODULE_INTERNAL_PAD)); return 0; }
int32_t scePadOpen(int32_t u, int32_t, int32_t, void*) { uses(int(ORBIS_SYSMODULE_INTERNAL_PAD)); CHECK(u == 0x10000001); return 9; }

// What the person does, by frame. Frames are about 1 ms apart here, so the
// waits leave room for work in the background.
struct Act { int frame; uint32_t buttons; uint8_t ry; };
static const Act kScript[] = {
    {300, 0x80000000u | ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_CROSS, 128},  // a system menu is in front: ignored
    {600, ORBIS_PAD_BUTTON_CROSS, 128},     // open the picture
    {1200, 0, 20}, {1210, 0, 20}, {1220, 0, 20},  // zoom in
    {1250, ORBIS_PAD_BUTTON_DOWN, 128}, {1260, ORBIS_PAD_BUTTON_DOWN, 128}, {1270, ORBIS_PAD_BUTTON_DOWN, 128},
    {1280, ORBIS_PAD_BUTTON_DOWN, 128}, {1290, ORBIS_PAD_BUTTON_DOWN, 128}, {1300, ORBIS_PAD_BUTTON_DOWN, 128},
    {1310, ORBIS_PAD_BUTTON_DOWN, 128}, {1320, ORBIS_PAD_BUTTON_DOWN, 128}, {1330, ORBIS_PAD_BUTTON_DOWN, 128},
    {1350, ORBIS_PAD_BUTTON_CROSS, 128},    // advanced options
    {1370, ORBIS_PAD_BUTTON_DOWN, 128}, {1390, ORBIS_PAD_BUTTON_CROSS, 128},  // draw: see below
    {1600, ORBIS_PAD_BUTTON_CIRCLE, 128},
    {1620, ORBIS_PAD_BUTTON_UP, 128}, {1630, ORBIS_PAD_BUTTON_UP, 128}, {1640, ORBIS_PAD_BUTTON_UP, 128}, {1650, ORBIS_PAD_BUTTON_UP, 128},
    {1750, ORBIS_PAD_BUTTON_CROSS, 128},    // preview
    {2300, ORBIS_PAD_BUTTON_CROSS, 128},    // set
};
static bool g_folderRun = false;
static uint32_t folderButtons();
int32_t scePadReadState(int32_t h, OrbisPadData* d) { uses(int(ORBIS_SYSMODULE_INTERNAL_PAD));
    CHECK(h == 9);
    d->connected = 1;
    d->leftStick = {130, 124};  // a slightly worn stick
    d->rightStick = {127, 128};
    if (g_folderRun) { d->buttons = folderButtons(); return 0; }
    for (const Act& a : kScript)
        if (g_submitted >= a.frame && g_submitted < a.frame + 4) { d->buttons = a.buttons; d->rightStick.y = a.ry; }
    // A finger on the touchpad draws with R2 to the right, then with the pad pressed down.
    const int t = int(g_submitted) - 1450;
    if (t >= 0 && t < 110) {
        d->touch.fingers = 1;
        d->touch.touch[0].x = uint16_t(600 + std::min(t, 50) * 12);
        d->touch.touch[0].y = uint16_t(300 + std::max(t - 55, 0) * 8);
        d->buttons = t >= 5 && t < 50 ? ORBIS_PAD_BUTTON_R2 : t >= 60 && t < 105 ? ORBIS_PAD_BUTTON_TOUCH_PAD : 0;
    }
    return 0;
}
}

static void shot(int b, const char* name) {
    Image im(kScreenW, kScreenH);
    memcpy(im.px.data(), g_buffers[b], im.px.size() * 4);
    auto png = encodePng(im);
    std::ofstream(g_shots + "/" + name, std::ios::binary).write(reinterpret_cast<char*>(png.data()), long(png.size()));
}

// Goes into a folder of screenshots and looks through all of it. A PS4
// switched itself off here, so this has to leave the console's system alone:
// no taking and giving back of memory, and no file touched more than needed.
constexpr int kShots = 90;
static const std::string kShotFolder = kRoot + "/shots/CUSA00001";
static uint32_t folderButtons() {
    static const uint32_t steps[] = {ORBIS_PAD_BUTTON_R1, ORBIS_PAD_BUTTON_R1, ORBIS_PAD_BUTTON_RIGHT, ORBIS_PAD_BUTTON_CROSS, ORBIS_PAD_BUTTON_CROSS};
    static size_t step = 0;
    static int64_t since = 0;
    static int direct = 0, unmaps = 0, looks = 0;
    const int64_t wait = g_submitted - since;
    const bool quiet = seconds() - g_lastOpened > 0.4;
    if (step < 5) {
        if (wait < 100) return 0;
        if (wait == 100) { direct = g_directCalls; unmaps = g_unmaps; looks = g_looks; pthread_mutex_lock(&g_openedLock); g_opened.clear(); pthread_mutex_unlock(&g_openedLock); }
        if (wait < 104) return steps[step];
        step++;
        since = g_submitted;
        return 0;
    }
    // Hold Down to the end, then let it settle.
    if (wait < 1500) return wait > 300 ? uint32_t(ORBIS_PAD_BUTTON_DOWN) : 0;
    if (!quiet) return 0;
    pthread_mutex_lock(&g_openedLock);
    int files = 0, most = 0;
    for (const auto& o : g_opened) if (o.first.find(".jpg") != std::string::npos) { files++; most = std::max(most, o.second); }
    printf("ps4: a folder of %d screenshots: %d opened (at most %d times each), folder read %d times, %d questions about files, memory taken %d and given back %d times\n",
           kShots, files, most, g_opened[kShotFolder], g_looks - looks, g_directCalls - direct, g_unmaps - unmaps);
    CHECK(files > 8 && most == 1);
    CHECK(g_opened[kShotFolder] == 1);
    CHECK(g_looks - looks <= files);
    CHECK(g_directCalls == direct && g_unmaps == unmaps);
    pthread_mutex_unlock(&g_openedLock);
    shot(g_lastBuffer, "ps4-5-folder.png");
    fflush(stdout);
    _exit(g_failed ? 1 : 0);
}

static void onFlip(int b) {
    usleep(700);
    if (g_folderRun) return;
    if (g_submitted == 550) shot(b, "ps4-1-browse.png");
    if (g_submitted == 1580) shot(b, "ps4-2-draw.png");
    if (g_submitted == 2250) shot(b, "ps4-3-preview.png");
    if (g_submitted < 3200) return;
    shot(b, "ps4-4-done.png");
    CHECK(!g_splash && g_prios >= 2);
    for (int size : {64, 128, 260, 440}) {
        std::vector<uint8_t> dds;
        Image im;
        CHECK(readFile(kRoot + "/profile/0x10000001/avatar" + std::to_string(size) + ".dds", dds, 1 << 20) && decodeDds(dds, im) && im.w == size);
        if (size < 440) continue;
        // Both lines are in the picture, and nothing beside them.
        const auto inked = [&](float x, float y) {
            const Pixel p = im.px[size_t(int(y * float(size)) * size + int(x * float(size)))], ink = kPenColors[6];
            int far = 0;
            for (int s = 0; s < 24; s += 8) far = std::max(far, std::abs(int(p >> s & 255) - int(ink >> s & 255)));
            return far < 24;
        };
        CHECK(inked(0.87f, 0.5f) && inked(0.922f, 0.65f) && !inked(0.87f, 0.65f));
    }
    // Nothing but the app itself: no messages, and no files left behind.
    CHECK(g_popUps.empty());
    CHECK(access((kRoot + "/usb0/avatar-studio-log.txt").c_str(), F_OK) != 0 && access((kRoot + "/avatars/start-log.txt").c_str(), F_OK) != 0);
    printf("ps4: %d checks, %d failed\n", g_checks, g_failed);
    fflush(stdout);
    _exit(g_failed ? 1 : 0);  // the app never ends by itself
}

// Many threads allocating at once, small and large.
static void* churn(void* seed) {
    unsigned r = unsigned(reinterpret_cast<uintptr_t>(seed));
    struct Block { uint8_t* p; size_t n; uint8_t mark; } held[24] = {};
    for (int i = 0; i < 4000; i++) {
        Block& b = held[rand_r(&r) % 24];
        size_t n = rand_r(&r) % 40 ? size_t(rand_r(&r) % 5000 + 1) : size_t(rand_r(&r) % 3000000 + 900000);
        auto intact = [&](size_t upto) { return b.p[0] == b.mark && b.p[upto / 2] == b.mark && b.p[upto - 1] == b.mark; };
        if (b.p && rand_r(&r) % 3 == 0) {
            auto* q = static_cast<uint8_t*>(realloc(b.p, n));
            b.p = q;
            CHECK(q && intact(std::min(n, b.n)));
        } else {
            if (b.p) { if (!intact(b.n)) CHECK(!"block changed"); free(b.p); }
            b.p = static_cast<uint8_t*>(i & 1 ? malloc(n) : calloc(1, n));
            if (!(i & 1) && (b.p[0] || b.p[n - 1])) CHECK(!"calloc is zeroed");
        }
        b.n = n;
        b.mark = uint8_t(i);
        memset(b.p, b.mark, n);
    }
    for (Block& b : held) free(b.p);
    return nullptr;
}

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    g_shots = argv[2];
    {
        // Everything large comes out of one piece, taken once and kept: going
        // to the console for each block is what this is there to avoid.
        void* first = malloc(1 << 20);
        CHECK(g_directCalls == 1 && reinterpret_cast<uintptr_t>(first) % 64 == 0);
        const int64_t piece = g_direct;
        for (int round = 0; round < 2; round++) {
            pthread_t t[6];
            for (uintptr_t i = 0; i < 6; i++) pthread_create(&t[i], nullptr, churn, reinterpret_cast<void*>(i + 1));
            for (pthread_t x : t) pthread_join(x, nullptr);
        }
        free(first);
        CHECK(g_directCalls == 1 && g_unmaps == 0);
        // With all of it free again, it is one whole.
        void* volatile most = malloc(size_t(piece) - 4096);
        CHECK(most && g_directCalls == 1);
        // More than is left: another piece, which is kept as well.
        for (int round = 0; round < 3; round++) {
            void* volatile more = malloc(size_t(700) << 20);
            CHECK(more && g_directCalls == 2);
            free(more);
        }
        free(most);
        CHECK(g_unmaps == 0);
        // Growing and shrinking keeps what is in it.
        auto* r = static_cast<uint8_t*>(malloc(1000));
        for (int i = 0; i < 1000; i++) r[i] = uint8_t(i);
        for (size_t n : {200000u, 5000000u, 4999000u, 300u}) {
            r = static_cast<uint8_t*>(realloc(r, n));
            for (int i = 0; i < 300; i++) if (r[i] != uint8_t(i)) { CHECK(!"kept by realloc"); break; }
        }
        free(r);
        volatile size_t huge = size_t(1) << 60;  // volatile: or the compiler skips the call
        void* volatile none = malloc(huge);
        CHECK(none == nullptr);
        // Without direct memory there is still the ordinary kind.
        g_noDirect = true;
        void* volatile other = malloc(size_t(1500) << 20);
        CHECK(other != nullptr);
        free(other);
        g_noDirect = false;
    }
    {  // Whatever changed between frames, the shown buffer matches the canvas.
        Pool pool(3);
        Video v;
        CHECK(v.open());
        std::vector<Pixel> canvas(size_t(kScreenW) * kScreenH, 0xFF102030);
        unsigned r = 4;
        for (int i = 0; i < 60; i++) {
            std::vector<int> changed;
            for (int k = i ? int(rand_r(&r) % 6) : 0; k > 0; k--) {
                int t = int(rand_r(&r)) % (Renderer::kCols * Renderer::kRows);
                Rect q = Renderer::tileRect(t);
                for (int y = q.y; y < q.bottom(); y++) for (int x = q.x; x < q.right(); x++) canvas[size_t(y) * kScreenW + size_t(x)] = rand_r(&r);
                changed.push_back(t);
            }
            v.show(canvas.data(), changed, pool);
            CHECK(!memcmp(g_buffers[g_lastBuffer], canvas.data(), canvas.size() * 4));
        }
    }
    {  // Which display call failed, and with what.
        Video v;
        std::string problem;
        g_videoError = int(0x80290009);
        CHECK(!v.open(&problem) && problem == "sceVideoOutOpen 0x80290009");
        g_videoError = 0;
        g_loadError = 0x80020002;
        CHECK(!v.open(&problem) && problem == "loading libSceVideoOut 0x80020002");
        g_loadError = 0;
    }
    {  // File info in the console's layout.
        makeFolders(kRoot);
        const std::string path = kRoot + "/info.bin";
        std::ofstream(path, std::ios::binary) << std::string(70001, 'x');
        struct stat real;
        FileInfo i;
        std::vector<uint8_t> all;
        CHECK(stat(path.c_str(), &real) == 0 && fileInfo(path, i));
        CHECK(i.st_size == 70001 && i.st_mtime == real.st_mtime && S_ISREG(i.st_mode));
        CHECK(readFile(path, all, 1 << 20) && all.size() == 70001);
        CHECK(fileInfo(kRoot, i) && S_ISDIR(i.st_mode) && !fileInfo(kRoot + "/none", i));
    }
    {  // The internet, with the console's own calls.
        sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
        sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NETCTL);
        makeFolders(kRoot + "/web");
        const TestServer server(argv[3], kRoot + "/web");
        g_doors[0] = server.port;
        g_doors[1] = server.mute;
        g_doors[2] = 1;  // nobody is there
        sceNetInit();
        const auto ask = [](Web& w, const std::string& url) { Request q; q.url = url; q.limit = 8 << 20; return w.get(q); };
        const auto says = [&](Web& w, const char* url, const char* why) {
            const Reply r = ask(w, url);
            const bool ok = r.status == 0 && r.problem.find(why) != std::string::npos;
            if (!ok) printf("%s: %d \"%s\"\n", url, r.status, r.problem.c_str());
            return ok;
        };
        ConsoleSockets net;
        CHECK(std::abs(double(net.clock() - time(nullptr))) < 2 && net.millis() == double(g_micros) / 1000);
        {
            Web w(net, server.roots.data(), server.roots.size());
            const Reply r = ask(w, "https://good.test/hello");
            CHECK(r.status == 200 && std::string(r.body.begin(), r.body.end()) == "hello");
            CHECK(ask(w, "https://good.test/big").body.size() == 3000000);
            CHECK(says(w, "https://nowhere.test/", "DNS") && says(w, "https://blocked.test/", "DNS") && says(w, "https://home.test/", "DNS"));
            CHECK(says(w, "https://refused.test/", "refused.test can't be reached"));
            CHECK(says(w, "https://self.test/hello", "isn't secure"));
            g_online = false;
            CHECK(says(w, "https://other.test/", "isn't connected to the internet"));
            g_online = true;
            // Nobody is told about this server by the list that comes with the app.
            Request q;
            q.url = "https://good.test/hello";
            q.limit = 100;
            CHECK(fetchOnline(q).problem.find("isn't secure") != std::string::npos);
        }
        CHECK(g_sockets == 0 && g_resolvers == 0);
        // Either source of random numbers will do, but there has to be one.
        uint8_t a[128], b[128];
        for (int k = 0; k < 4; k++) {
            g_noSysctl = k & 1;
            g_noDevice = k & 2;
            memset(a, 0, 128);
            memset(b, 0, 128);
            CHECK(net.random(a, 128) == (k < 3) && (k == 3 || (net.random(b, 128) && memcmp(a, b, 128))));
        }
        g_noSysctl = g_noDevice = false;
        // A call that claims to have worked and gave nothing doesn't count.
        g_hollow = true;
        memset(a, 0, 128);
        memset(b, 0, 128);
        CHECK(net.random(a, 128) && net.random(b, 128) && memcmp(a, b, 128));
        g_noDevice = true;
        memset(a, 0, 128);
        CHECK(!net.random(a, 128));
        g_hollow = g_noDevice = false;
        g_loaded.clear();
    }
    // The menu files don't exist here: the report has to say so.
    makeFolders(kRoot + "/avatars");
    CHECK(writeMenuReport(kRoot + "/avatars/menu-report.txt").find("could not be read") != std::string::npos);
    std::vector<uint8_t> text;
    CHECK(readFile(kRoot + "/avatars/menu-report.txt", text, 1 << 20));
    CHECK(std::string(text.begin(), text.end()).find("14.020.001") != std::string::npos);

    makeFolders(kRoot + "/home/10000001");
    makeFolders(kRoot + "/profile/0x10000001");
    std::ofstream(kRoot + "/home/10000001/username.dat") << "RiverStone";
    std::ifstream in(std::string(argv[1]), std::ios::binary);
    std::ofstream(kRoot + "/avatars/picture.jpg", std::ios::binary) << in.rdbuf();
    makeFolders(kRoot + "/usb0");
    makeFolders(kRoot + "/usb1");
    std::ofstream(kRoot + "/usb0/holiday.txt") << "a drive with something on it";
    g_submitted = g_shown = 0;
    g_lastBuffer = -1;
    if (const pid_t child = fork()) {  // without a display it says so and stays open
        int status = 0;
        waitpid(child, &status, 0);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    } else {
        g_videoError = int(0x80290009);
        g_failed = 0;
        return ps4_main();
    }
    g_running = true;
    if (const pid_t child = fork()) {
        int status = 0;
        waitpid(child, &status, 0);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    } else {
        makeFolders(kShotFolder);
        std::vector<uint8_t> file;
        CHECK(readFile(argv[4], file, 8 << 20));
        for (int i = 0; i < kShots; i++) std::ofstream(kShotFolder + "/shot" + std::to_string(i) + ".jpg", std::ios::binary).write(reinterpret_cast<const char*>(file.data()), long(file.size()));
        g_failed = 0;
        g_folderRun = true;
        return ps4_main();
    }
    return ps4_main();
}
