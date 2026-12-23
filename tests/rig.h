// The whole app on this computer: button presses in, frames out.
#pragma once
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

#include "../src/core/dds.h"
#include "../src/ui/app.h"
#include "../src/ui/layout.h"
#include "check.h"

using namespace av;

inline double nowMs() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6; }
inline void copyFile(const std::string& a, const std::string& b, int age = 1000) {
    std::ifstream i(a, std::ios::binary);
    { std::ofstream o(b, std::ios::binary); o << i.rdbuf(); }
    utimbuf t{time(nullptr) - age, time(nullptr) - age};
    utime(b.c_str(), &t);
}

struct Rig {
    Pool pool{3};
    Fonts fonts;
    Frame frame{fonts};
    Renderer renderer{pool};
    std::unique_ptr<App> app;
    std::string shots;
    double worst = 0, total = 0, worstTick = 0, worstDraw = 0, worstPaint = 0;
    size_t worstTiles = 0;
    int frames = 0;

    void step(const Pad& p = Pad()) {
        double a = nowMs();
        app->tick(1 / 60.0f, p);
        double b = nowMs();
        app->draw(frame);
        double c = nowMs();
        size_t tiles = renderer.paint(frame).size();
        double e = nowMs();
        if (e - a > worst) { worstTick = b - a; worstDraw = c - b; worstPaint = e - c; worstTiles = tiles; }
        fonts.endFrame();
        double d = nowMs() - a;
        worst = std::max(worst, d); total += d; frames++;
    }
    // Lets work finish and motion come to rest. The limit is far more than
    // any of it takes, also on a busy computer or in a checked build.
    void settle(int extra = 40) {
        for (const double from = nowMs(); nowMs() - from < 60000;) {
            step();
            usleep(500);
            if (app->idle() && extra-- <= 0) return;
        }
        CHECK(!"settled");
    }
    void press(uint32_t b, bool wait = true) {
        Pad p; p.held = b;
        step(p); step();
        if (wait) settle();
    }
    void hold(const Pad& p, int n) { for (int i = 0; i < n; i++) step(p); step(); }
    void shot(const std::string& name) {
        Image im(kScreenW, kScreenH);
        memcpy(im.px.data(), renderer.canvas(), im.px.size() * 4);
        im.touch();
        auto png = encodePng(im);
        std::ofstream(shots + "/" + name + ".png", std::ios::binary).write(reinterpret_cast<char*>(png.data()), long(png.size()));
        // Painting only what changed must look the same as painting everything.
        Renderer fresh(pool);
        fresh.paint(frame);
        CHECK(!memcmp(fresh.canvas(), renderer.canvas(), im.px.size() * 4));
    }
};

// Folders of a console with three profiles, and the services the app asks for.
inline Services testServices(const std::string& root) {
    Services s;
    s.places = {root + "/data/avatars", root + "/mnt/usb", root + "/mnt", root + "/data", root + "/shots"};
    s.store = {root + "/profile", root + "/home", root + "/data/avatars/backup"};
    s.user = 0x10000002;
    s.millis = nowMs;
    s.address = [] { return std::string("192.168.1.20"); };
    s.menuReport = [] { return std::string("Saved to /data/avatars/menu-report.txt."); };
    for (const char* d : {"/data/avatars", "/mnt/usb0", "/mnt/usb1", "/shots", "/profile/0x10000001", "/profile/0x10000002", "/home/10000001", "/home/10000002", "/home/10000003"}) makeFolders(root + d);
    std::ofstream(root + "/home/10000001/username.dat") << "Mika";
    std::ofstream(root + "/home/10000002/username.dat") << "RiverStone";
    std::ofstream(root + "/home/10000003/username.dat") << "Couch guest";
    return s;
}
