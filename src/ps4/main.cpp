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
#include "menu_report.h"
#include "sandbox.h"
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

// A message at the top of the screen, for when the app can't draw.
static void notify(const std::string& message) {
    static OrbisNotificationRequest r;  // 3 KB
    r.type = NotificationRequest;
    r.targetId = -1;
    snprintf(r.message, sizeof r.message, "%s", message.c_str());
    sceKernelSendNotificationRequest(0, &r, sizeof r, 0);
}

int main() {
    Services s;
#ifdef AV_TEST_FOLDER  // tests/ps4_test.cpp
    const std::string root = AV_TEST_FOLDER;
    s.places = {root + "/avatars", root + "/usb", root, root + "/data", root + "/shots"};
    s.store = {root + "/profile", root + "/home", root + "/avatars/backup"};
#endif
    // The PS4 loads these by itself for games only; see Video::open.
    for (OrbisSysModuleInternal m : {ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE, ORBIS_SYSMODULE_INTERNAL_USER_SERVICE, ORBIS_SYSMODULE_INTERNAL_PAD,
                                     ORBIS_SYSMODULE_INTERNAL_NET, ORBIS_SYSMODULE_INTERNAL_NETCTL})
        sceSysmoduleLoadModuleInternal(m);

    auto* video = new Video;
    std::string problem;
    if (!video->open(&problem)) {
        notify("Avatar Studio can't use the display: " + problem);
        for (;;) sceKernelUsleep(1000000);  // leaving main may look like a crash
    }

    sceNetInit();
    sceNetCtlInit();
    sceUserServiceInitialize(nullptr);
    int32_t user = 0;
    if (sceUserServiceGetInitialUser(&user) != 0) sceUserServiceGetForegroundUser(&user);
    scePadInit();
    const int pad = scePadOpen(user, ORBIS_PAD_PORT_TYPE_STANDARD, 0, nullptr);

#ifndef AV_TEST_FOLDER
    s.access = leaveSandbox();  // before any thread that needs the folders
#endif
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
    double last = millis();
    for (bool first = true;; first = false) {
        const double now = millis();
        app->tick(float(now - last) / 1000, readPad(pad));
        last = now;
        app->draw(*frame);
        video->show(renderer->canvas(), renderer->paint(*frame), *pool);
        fonts->endFrame();
        if (first) sceSystemServiceHideSplashScreen();
    }
}
