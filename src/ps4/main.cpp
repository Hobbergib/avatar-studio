#include <cmath>
#include <cstdio>
#include <cstring>

#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>

#include "../ui/app.h"
#include "../ui/layout.h"
#include "menu_report.h"
#include "sandbox.h"
#include "start_log.h"
#include "video.h"

using namespace av;

static double millis() { return double(sceKernelGetProcessTime()) / 1000; }

static std::string address() {
    OrbisNetCtlInfo info;
    memset(&info, 0, sizeof info);
    if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) != 0) return "";
    return std::string(info.ip_address, strnlen(info.ip_address, sizeof info.ip_address));
}

static float axis(uint8_t v) {
    float f = (float(v) - 127.5f) / 127.5f, a = std::fabs(f);
    constexpr float kDead = 0.16f;  // worn sticks rest off-centre
    return a < kDead ? 0 : std::copysign(std::min(1.0f, (a - kDead) / (0.98f - kDead)), f);
}

static Pad readPad(int handle) {
    Pad p;
    OrbisPadData d;
    memset(&d, 0, sizeof d);
    // The top bit means a system menu is in front and has the controller.
    if (handle < 0 || scePadReadState(handle, &d) != 0 || !d.connected || d.buttons & 0x80000000u) return p;
    static const struct { uint32_t from, to; } map[] = {
        {ORBIS_PAD_BUTTON_UP, kUp}, {ORBIS_PAD_BUTTON_DOWN, kDown}, {ORBIS_PAD_BUTTON_LEFT, kLeft}, {ORBIS_PAD_BUTTON_RIGHT, kRight},
        {ORBIS_PAD_BUTTON_CROSS, kCross}, {ORBIS_PAD_BUTTON_CIRCLE, kCircle}, {ORBIS_PAD_BUTTON_SQUARE, kSquare},
        {ORBIS_PAD_BUTTON_TRIANGLE, kTriangle}, {ORBIS_PAD_BUTTON_L1, kL1}, {ORBIS_PAD_BUTTON_R1, kR1}, {ORBIS_PAD_BUTTON_OPTIONS, kOptions}};
    for (auto& m : map) if (d.buttons & m.from) p.held |= m.to;
    p.lx = axis(d.leftStick.x); p.ly = axis(d.leftStick.y);
    p.rx = axis(d.rightStick.x); p.ry = axis(d.rightStick.y);
    return p;
}

// What the console answered, for the start-up log.
static std::string code(int32_t c) {
    char s[16];
    snprintf(s, sizeof s, c < 0 ? "0x%08x" : "%d", c);
    return s;
}

int main() {
    // Each step says how the last one went and what comes next, so the last
    // one seen is what the app was doing when it stopped.
    reached(std::string("Avatar Studio version ") + kVersion + " started. Next: crash watch");
    watchForCrashes();
    reached("crash watch on. Next: folders");

    Services s;
#ifdef AV_TEST_FOLDER  // tests/ps4_test.cpp
    const std::string root = AV_TEST_FOLDER;
    s.places = {root + "/avatars", root + "/usb", root, root + "/data", root + "/shots"};
    s.store = {root + "/profile", root + "/home", root + "/avatars/backup"};
#endif
    const int saved = saveStartLogIn(s.places);
    reached("log saved in " + std::to_string(saved) + " places. Next: system parts");

    std::string loaded;
    for (OrbisSysModuleInternal m : {ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE, ORBIS_SYSMODULE_INTERNAL_USER_SERVICE, ORBIS_SYSMODULE_INTERNAL_PAD,
                       ORBIS_SYSMODULE_INTERNAL_NET, ORBIS_SYSMODULE_INTERNAL_NETCTL})
        loaded += " " + code(int32_t(sceSysmoduleLoadModuleInternal(m)));
    reached("system parts:" + loaded + ". Next: display library");

    auto* video = new Video;
    std::string problem;
    if (!video->open(&problem, reached)) {
        reached("could not open the display: " + problem);
        for (;;) sceKernelUsleep(1000000);  // leaving main may look like a crash
    }
    reached("display set up. Next: first text on the TV");
    showStartLogOn(video);
    sceSystemServiceHideSplashScreen();
    reached("text on the TV. Next: network");

    const int32_t net = sceNetInit(), control = sceNetCtlInit();
    reached("network: " + code(net) + " " + code(control) + ". Next: user");
    sceUserServiceInitialize(nullptr);
    int32_t user = 0;
    int32_t found = sceUserServiceGetInitialUser(&user);
    if (found != 0) found = sceUserServiceGetForegroundUser(&user);
    reached("user: " + code(found) + ". Next: controller");
    const int32_t padReady = scePadInit();
    const int pad = scePadOpen(user, ORBIS_PAD_PORT_TYPE_STANDARD, 0, nullptr);
    reached("controller: " + code(padReady) + " " + code(pad) + ". Next: access to the console folders");

#ifndef AV_TEST_FOLDER
    s.access = leaveSandbox([](const std::string& m) { reached(m); });  // before any thread that needs the folders
#endif
    reached(std::string(s.access ? "console folders open" : "no access to the console folders") + ". Next: fonts and profiles");

    // Everything below lives as long as the app; the PS4 closes it for us.
    auto* pool = new Pool(4);
    auto* renderer = new Renderer(*pool);
    auto* fonts = new Fonts;
    auto* frame = new Frame(*fonts);
    s.user = uint32_t(user);
    s.millis = millis;
    s.address = address;
    const std::string report = s.places.inbox + "/menu-report.txt";
    s.menuReport = [report] { return writeMenuReport(report); };
    const std::string font = "/preinst/common/font/";
    fonts->setFallbacks({font + "SST-Roman.otf", font + "SSTJpPro-Regular.otf", font + "DFHEI5-SONY.ttf", font + "e046323ms.ttf"});

    auto* app = new App(s, *fonts, *pool);
    reached("profiles read. Next: first screen");
    double last = millis();
    for (bool first = true;; first = false) {
        const double now = millis();
        app->tick(float(now - last) / 1000, readPad(pad));
        last = now;
        app->draw(*frame);
        video->show(renderer->canvas(), renderer->paint(*frame), *pool);
        fonts->endFrame();
        if (!first) continue;
        startLogDone();
        reached("first screen shown, start-up finished");
    }
}
