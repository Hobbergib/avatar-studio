#include "start_log.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

#include <orbis/libkernel.h>

#include "../core/store.h"
#include "../ui/pool.h"
#include "signals.h"
#include "video.h"

namespace av {
namespace {

// Fixed memory throughout: after a crash, asking for more could crash again.
char g_text[8192];
size_t g_used = 0;
constexpr size_t kForCrash = 1024;  // room kept for a crash report
char g_files[9][256];
Places g_places;
Video* g_tv = nullptr;
bool g_starting = true;

void add(const char* line, size_t limit) {
    const size_t n = std::min(strlen(line), limit > g_used + 1 ? limit - g_used - 1 : 0);
    memcpy(g_text + g_used, line, n);
    g_used += n;
    if (n) g_text[g_used++] = '\n';
    g_text[g_used] = 0;
}

void save() {
    for (const char* path : g_files) {
        if (!*path) continue;
        const int f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
        if (f < 0) continue;
        if (write(f, g_text, g_used) >= 0) fsync(f);  // onto the drive now, in case the next step is the last
        close(f);
    }
}

// Looked up at every step: some places only open up after the sandbox step.
void findFiles() {
    makeFolders(g_places.inbox);
    snprintf(g_files[0], sizeof g_files[0], "%s/start-log.txt", g_places.inbox.c_str());
    for (int i = 0; i < 8; i++) {
        const std::string drive = g_places.usbPrefix + std::to_string(i);
        g_files[i + 1][0] = 0;
        if (usbPresent(drive, g_places.usbParent)) snprintf(g_files[i + 1], sizeof g_files[0], "%s/avatar-studio-log.txt", drive.c_str());
    }
}

void notify(const char* title, const char* message) {
    static OrbisNotificationRequest r;  // 3 KB
    memset(&r, 0, sizeof r);
    r.type = NotificationRequest;
    r.targetId = -1;
    snprintf(r.message, sizeof r.message, "%s: %s", title, message);
    sceKernelSendNotificationRequest(0, &r, sizeof r, 0);
}

// Adds to out at n, like snprintf, but returns the length that fitted.
size_t put(char* out, size_t room, size_t n, const char* format, ...) {
    va_list a;
    va_start(a, format);
    const int wanted = vsnprintf(out + n, room - n, format, a);
    va_end(a);
    return wanted < 0 ? n : std::min(n + size_t(wanted), room - 1);
}

// FreeBSD's layout on x86-64: the registers start 64 bytes into the context.
constexpr size_t kInstruction = 0x40 + 160, kStack = 0x40 + 184, kAddress = 24;
uint64_t read64(const void* from, size_t at) {
    uint64_t v;
    memcpy(&v, static_cast<const char*>(from) + at, 8);
    return v;
}

// Whether the instruction just before this one is a call.
bool afterCall(uintptr_t at, uintptr_t begin) {
    const auto* p = reinterpret_cast<const uint8_t*>(at);
    if (at < begin + 7) return false;
    return p[-5] == 0xE8 || (p[-2] == 0xFF && (p[-1] & 0xF8) == 0xD0) || (p[-3] == 0xFF && (p[-2] & 0xF8) == 0x50) ||
           (p[-6] == 0xFF && (p[-5] == 0x15 || (p[-5] & 0xF8) == 0x90));
}

}  // namespace

void startLog(const Places& places) { g_places = places; }
void showStartLogOn(Video* tv) { g_tv = tv; }
void startLogDone() { g_starting = false; }

void reached(const std::string& step) {
    add(step.c_str(), sizeof g_text - kForCrash);
    sceKernelDebugOutText(0, ("Avatar Studio: " + step + "\n").c_str());
    findFiles();
    save();
    if (!g_tv || !g_starting) return;
    g_tv->showText(g_text);
#ifndef AV_TEST_FOLDER
    sceKernelUsleep(400000);  // long enough to film: a crash clears the screen
#endif
}

void popUp(const std::string& message) { notify("Avatar Studio", message.c_str()); }

size_t describeCrash(char* out, size_t room, int signal, const void* info, const void* context, uintptr_t begin, uintptr_t end) {
    const uint64_t at = read64(context, kInstruction);
    const size_t n = put(out, room, 0, "CRASHED: signal %d at address 0x%llx, ", signal, static_cast<unsigned long long>(read64(info, kAddress)));
    const bool ours = at >= begin && at < end;
    return put(out, room, n, ours ? "program +0x%llx" : "outside the program at 0x%llx", static_cast<unsigned long long>(ours ? at - begin : at));
}

size_t describeCallers(char* out, size_t room, const void* context, uintptr_t begin, uintptr_t end) {
    size_t n = put(out, room, 0, "called from");
    const auto* stack = reinterpret_cast<const uint64_t*>(read64(context, kStack) & ~uint64_t(7));
    for (int i = 0, found = 0; i < 512 && found < 10; i++) {
        if (stack[i] < begin || stack[i] >= end || !afterCall(stack[i], begin)) continue;
        n = put(out, room, n, " +0x%llx", static_cast<unsigned long long>(stack[i] - begin));
        found++;
    }
    return n;
}

#ifndef AV_TEST_FOLDER
extern "C" char __text_start[], __eh_frame_start[];  // from the toolchain's link.x

static std::atomic<bool> g_crashed{false};

static void onCrash(int signal, void* info, void* context) {
    static std::atomic<int> times{0};
    if (times++ == 0) {
        const auto begin = reinterpret_cast<uintptr_t>(__text_start), end = reinterpret_cast<uintptr_t>(__eh_frame_start);
        static char line[400];
        describeCrash(line, sizeof line, signal, info, context, begin, end);
        add(line, sizeof g_text);
        save();
        sceKernelDebugOutText(0, "Avatar Studio: ");
        sceKernelDebugOutText(0, line);
        notify("Avatar Studio crashed", line);
        g_crashed = true;
        describeCallers(line, sizeof line, context, begin, end);  // last: a damaged stack crashes this too
        add(line, sizeof g_text);
        add("\nPlease take a photo of this. Then press the PS button and close the app.", sizeof g_text);
        save();
    }
    for (;;) sceKernelUsleep(1000000);
}

// Draws the report from a thread of its own, so that it doesn't depend on the
// one that crashed.
static void* standBy(void*) {
    for (;;) {
        if (g_crashed && g_tv) g_tv->drawOver(g_text);
        sceKernelUsleep(200000);
    }
}

void watchForCrashes() {
    // Bad instruction, trap, abort, bad arithmetic, two kinds of bad memory, unknown system call.
    for (int s : {4, 5, 6, 8, 10, 11, kSigsys}) {
        const BsdSigaction a = {reinterpret_cast<void*>(onCrash), kSaSiginfo | kSaNodefer, {}};
        if (bsdSigaction(s, &a, nullptr) != 0) reached("cannot watch for signal " + std::to_string(s));
    }
    pthread_t t;
    if (!startThread(&t, standBy, nullptr)) reached("cannot show crashes on the TV");
}
#else
void watchForCrashes() {}  // tests keep the computer's own handling
#endif

}  // namespace av
