// Runs the PS4 program's own main() on this computer. The PS4 system calls
// are replaced by the small stand-ins below, so this checks our side of the
// conversation, not Sony's.
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <orbis/Sysmodule.h>
#include <orbis/NetCtl.h>
#include <orbis/Pad.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

#include "../src/core/decode.h"
#include "../src/core/dds.h"
#include "../src/core/file_info.h"
#include "../src/core/store.h"
#include "../src/ps4/menu_report.h"
#include "../src/ps4/start_log.h"
#include "../src/ps4/video.h"
#include "../src/ui/layout.h"
#include "check.h"

using namespace av;
int g_failed = 0, g_checks = 0;
int ps4_main();

static const std::string kRoot = AV_TEST_FOLDER;
static std::string g_shots;
static std::atomic<int64_t> g_direct{0};
static std::atomic<int> g_directCalls{0};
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
int32_t sceKernelStat(const char* path, OrbisKernelStat* out) { struct stat s; int bad = stat(path, &s); return consoleInfo(bad, s, out); }
int32_t sceKernelFstat(int32_t f, OrbisKernelStat* out) { struct stat s; int bad = fstat(f, &s); return consoleInfo(bad, s, out); }
size_t sceKernelGetDirectMemorySize() { return size_t(5) << 30; }
int32_t sceKernelAllocateDirectMemory(off_t, off_t, size_t n, size_t align, int32_t, off_t* out) {
    static std::atomic<int64_t> next{0};
    CHECK(n % 0x4000 == 0 && align % 0x4000 == 0);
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
int32_t sceKernelMunmap(void* p, size_t n) { return munmap(p, n); }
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
int32_t sceKernelDebugOutText(int32_t, const char*, ...) { return 0; }
int32_t sceKernelUsleep(OrbisKernelUseconds n) { return usleep(n); }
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
int32_t sceNetInit() { uses(int(ORBIS_SYSMODULE_INTERNAL_NET)); return 0; }
int32_t sceNetCtlInit() { uses(int(ORBIS_SYSMODULE_INTERNAL_NETCTL)); return 0; }
int32_t sceNetCtlGetInfo(int32_t what, OrbisNetCtlInfo* i) { uses(int(ORBIS_SYSMODULE_INTERNAL_NETCTL)); CHECK(what == 14); strcpy(i->ip_address, "192.168.1.20"); return 0; }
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
    {1500, ORBIS_PAD_BUTTON_CROSS, 128},    // preview
    {2100, ORBIS_PAD_BUTTON_CROSS, 128},    // set
};
int32_t scePadReadState(int32_t h, OrbisPadData* d) { uses(int(ORBIS_SYSMODULE_INTERNAL_PAD));
    CHECK(h == 9);
    d->connected = 1;
    d->leftStick = {130, 124};  // a slightly worn stick
    d->rightStick = {127, 128};
    for (const Act& a : kScript)
        if (g_submitted >= a.frame && g_submitted < a.frame + 4) { d->buttons = a.buttons; d->rightStick.y = a.ry; }
    return 0;
}
}

static void shot(int b, const char* name) {
    Image im(kScreenW, kScreenH);
    memcpy(im.px.data(), g_buffers[b], im.px.size() * 4);
    auto png = encodePng(im);
    std::ofstream(g_shots + "/" + name, std::ios::binary).write(reinterpret_cast<char*>(png.data()), long(png.size()));
}

static std::string textOf(const std::string& path) {
    std::vector<uint8_t> t;
    return readFile(path, t, 1 << 16) ? std::string(t.begin(), t.end()) : "";
}
// Light pixels in one line of plain text, counted from the top.
static int inked(const Pixel* p, int line) {
    int n = 0;
    for (int y = 60 + line * 36; y < 60 + line * 36 + 30; y++) for (int x = 0; x < kScreenW; x++) n += p[size_t(y) * kScreenW + size_t(x)] == kPaper;
    return n;
}

static void onFlip(int b) {
    usleep(700);
    if (g_submitted == 3) {  // start-up steps are on the TV, one more line each time
        shot(b, "ps4-0-steps.png");
        CHECK(!g_splash && inked(g_buffers[b], 0) > 300 && inked(g_buffers[b], 3) > 300 && inked(g_buffers[b], 20) == 0);
        CHECK(textOf(kRoot + "/usb0/avatar-studio-log.txt").find("display open") != std::string::npos);
    }
    if (g_submitted == 550) shot(b, "ps4-1-browse.png");
    if (g_submitted == 1450) shot(b, "ps4-2-edit.png");
    if (g_submitted == 2050) shot(b, "ps4-3-preview.png");
    if (g_submitted < 3000) return;
    shot(b, "ps4-4-done.png");
    CHECK(!g_splash && g_prios >= 2);
    for (int size : {64, 128, 260, 440}) {
        std::vector<uint8_t> dds;
        Image im;
        CHECK(readFile(kRoot + "/profile/0x10000001/avatar" + std::to_string(size) + ".dds", dds, 1 << 20) && decodeDds(dds, im) && im.w == size);
    }
    // The log is on the USB drive and in the inbox, but not in an empty USB folder.
    const std::string log = textOf(kRoot + "/usb0/avatar-studio-log.txt");
    CHECK(log.find("version 1.") != std::string::npos && log.find("first screen shown") != std::string::npos);
    CHECK(textOf(kRoot + "/avatars/start-log.txt") == log);
    CHECK(access((kRoot + "/usb1/avatar-studio-log.txt").c_str(), F_OK) != 0);
    // Every step is also a numbered notification, which gets through when the files and the TV don't.
    CHECK(g_popUps == log && g_popUps.rfind("1. Avatar Studio version 1.", 0) == 0);
    int steps = 0;
    std::istringstream each(g_popUps);
    for (std::string line; std::getline(each, line);) CHECK(line.rfind(std::to_string(++steps) + ". ", 0) == 0 && line.size() < 120);
    CHECK(steps >= 9 && g_popUps.find("log saved in 2 places") != std::string::npos);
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
    if (argc < 3) return 2;
    g_shots = argv[2];
    {
        int64_t before = g_direct;
        pthread_t t[6];
        for (uintptr_t i = 0; i < 6; i++) pthread_create(&t[i], nullptr, churn, reinterpret_cast<void*>(i + 1));
        for (pthread_t x : t) pthread_join(x, nullptr);
        CHECK(g_directCalls > 100);
        CHECK(g_direct == before);  // everything was given back
        volatile size_t huge = size_t(1) << 60;  // volatile: or the compiler skips the call
        void* volatile none = malloc(huge);
        CHECK(none == nullptr);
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
        // A crash report replaces both buffers at once and stays.
        const int64_t flips = g_submitted;
        v.drawOver("It crashed\n\nthird line");
        for (Pixel* b : g_buffers) CHECK(inked(b, 0) > 100 && inked(b, 1) == 0 && inked(b, 2) > 100);
        v.show(canvas.data(), {0, 1, 2}, pool);
        CHECK(g_submitted == flips && inked(g_buffers[0], 0) > 100 && inked(g_buffers[1], 0) > 100);
        // The newest lines are the ones that matter when they don't all fit.
        std::string many;
        for (int i = 0; i < 60; i++) many += i < 59 ? "\n" : "last";
        v.drawOver(many.c_str());
        CHECK(inked(g_buffers[0], 25) > 100);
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
        v.drawOver("nothing to draw on");  // must not touch missing buffers
    }
    {  // What the console hands a crashed program, in its own layout.
        uint8_t info[80] = {}, context[0x500] = {}, code[64] = {};
        uint64_t stack[600] = {};
        const auto at = [](const void* p) { return uint64_t(reinterpret_cast<uintptr_t>(p)); };
        const auto put = [](uint8_t* to, size_t where, uint64_t v) { memcpy(to + where, &v, 8); };
        code[10] = 0xE8;                  // a call: the next instruction is at 15
        code[30] = 0xFF, code[31] = 0xD0;  // a call through a register: next at 32
        stack[3] = at(code + 15);
        stack[4] = at(code + 20);  // points into the program, but no call leads there
        stack[9] = at(code + 32);
        put(info, 24, 0x10);
        put(context, 0x40 + 160, at(code + 40));
        put(context, 0x40 + 184, at(stack));
        char out[400];
        CHECK(describeCrash(out, sizeof out, 11, info, context, at(code), at(code + 64)) > 0);
        CHECK(std::string(out) == "CRASHED: signal 11 at address 0x10, program +0x28");
        CHECK(describeCallers(out, sizeof out, context, at(code), at(code + 64)) > 0);
        CHECK(std::string(out) == "called from +0xf +0x20");
        put(context, 0x40 + 160, 0x9000);  // in one of the console's own modules
        describeCrash(out, sizeof out, 6, info, context, at(code), at(code + 64));
        CHECK(std::string(out) == "CRASHED: signal 6 at address 0x10, outside the program at 0x9000");
        char small[12];
        CHECK(describeCrash(small, sizeof small, 11, info, context, at(code), at(code + 64)) == 11 && strlen(small) == 11);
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
    g_running = true;
    return ps4_main();
}
