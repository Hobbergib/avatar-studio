// Watches every frame while the menus change. Nothing may blink: text and
// pictures never drop away on the way from one state to the next, and no
// single frame makes most of the change, whether things slide or fade.
#include <atomic>
#include <iterator>
#include "rig.h"

int g_failed = 0, g_checks = 0;

// What happened in one part of the screen: how much of its contents was left
// at the lowest point, how much of the way the largest single frame made, and
// how much of what is the same before and after moved or faded in between.
struct Change { double least, jump, stirred; };

static std::vector<Change> watch(Rig& r, Image& room, uint32_t button, const std::vector<Rect>& areas) {
    struct Part { std::vector<Pixel> back, first, last; std::vector<uint8_t> most; double before, least, step = 0, way = 0; };
    const auto cut = [](const Pixel* px, const Rect& a) {
        const int every = a.w * a.h > 300000 ? 3 : 1;  // enough to see text move
        std::vector<Pixel> v;
        for (int y = a.y; y < a.bottom(); y += every) for (int x = a.x; x < a.right(); x += every) v.push_back(px[y * kScreenW + x]);
        return v;
    };
    const auto one = [](Pixel a, Pixel b) { return abs(redOf(a) - redOf(b)) + abs(greenOf(a) - greenOf(b)) + abs(blueOf(a) - blueOf(b)); };
    const auto apart = [&](const std::vector<Pixel>& a, const std::vector<Pixel>& b) {
        double sum = 0;
        for (size_t i = 0; i < a.size(); i++) sum += one(a[i], b[i]);
        return sum;
    };
    std::vector<Part> parts;
    for (const Rect& a : areas) {
        Part p;
        p.back = cut(room.row(0), a);
        p.first = p.last = cut(r.renderer.canvas(), a);
        p.before = p.least = apart(p.first, p.back);
        p.most.resize(p.first.size());
        parts.push_back(std::move(p));
    }
    Pad pad;
    for (int i = 0; i < 60; i++) {
        pad.held = i < 2 ? button : 0;
        r.step(pad);
        usleep(1500);
        for (size_t k = 0; k < parts.size(); k++) {
            Part& p = parts[k];
            auto now = cut(r.renderer.canvas(), areas[k]);
            p.least = std::min(p.least, apart(now, p.back));
            const double moved = apart(now, p.last);
            p.step = std::max(p.step, moved);
            p.way += moved;
            for (size_t j = 0; j < now.size(); j++) p.most[j] = uint8_t(std::max(int(p.most[j]), std::min(255, one(now[j], p.first[j]))));
            p.last.swap(now);
        }
    }
    std::vector<Change> out;
    for (Part& p : parts) {
        double same = 0, stirred = 0;
        for (size_t j = 0; j < p.first.size(); j++)
            if (one(p.first[j], p.last[j]) < 6 && one(p.first[j], p.back[j]) > 60) { same++; stirred += p.most[j] > 24; }
        const double after = apart(p.last, p.back), less = std::min(p.before, after), more = std::max(p.before, after);
        out.push_back({less < std::max(1000.0, more * 0.05) ? 1 : p.least / std::max(1.0, less), p.step / std::max(1.0, p.way), same > 0 ? stirred / same : 0});
    }
    return out;
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string samples = argv[1], root = argv[2];
    Services s = testServices(root);
    makeFolders(root + "/mnt/usb0/Holiday");
    makeFolders(root + "/mnt/usb0/Pets");
    for (const char* f : {"photo.jpg", "photo.webp", "progressive.jpg", "gray.jpg", "photo.png", "photo.bmp"}) copyFile(samples + "/" + f, root + "/mnt/usb0/" + f);
    for (const char* f : {"one", "two", "three"}) copyFile(samples + "/photo.jpg", root + "/data/avatars/" + f + ".jpg");
    std::atomic<bool> waiting{false};
    s.fetch = [&](const Request& q) {
        while (waiting) usleep(1000);
        std::string body;
        if (q.url.find("/api/") != std::string::npos) {
            for (int i = 0; i < 24; i++) body += (i ? "," : "") + std::string("{\"id\":\"") + std::to_string(i) + "\",\"purity\":\"sfw\",\"dimension_x\":640,\"dimension_y\":480,\"file_size\":9000,\"path\":\"https://w.wallhaven.cc/full/" +
                                                 std::to_string(i) + ".jpg\",\"thumbs\":{\"large\":\"https://th.wallhaven.cc/lg/" + std::to_string(i) + ".jpg\"}}";
            body = "{\"data\":[" + body + "],\"meta\":{\"last_page\":1}}";
        } else {
            std::ifstream f(samples + (q.url.find("/lg/") != std::string::npos ? "/photo.webp" : "/photo.jpg"), std::ios::binary);
            body.assign(std::istreambuf_iterator<char>(f), {});
        }
        Reply a;
        a.status = 200;
        a.body.assign(body.begin(), body.end());
        return a;
    };

    Rig r;
    r.app.reset(new App(s, r.fonts, r.pool));
    r.settle(120);
    Image room = *paintRoom(r.pool);
    const Rect screen{0, 0, kScreenW, kScreenH}, footer{kLeft_, kFooterY - 24, 1000, 48}, tabs{1000, kTabsY - 26, kRight_ - 1000, 64};
    const Rect labels{kPanelX, kViewY, 300, kRowH * 8}, grid{kLeft_, kGridY, kRight_ - kLeft_, 540};
    const Rect heading{kPanelX, 80, kRight_ - kPanelX, 70}, panel{kPanelX - 8, kViewY - 8, kRight_ - kPanelX + 16, kView + 16}, box{360, 180, 1200, 720}, top{kLeft_, 40, kRight_ - kLeft_, 120};
    // Within a menu, what stays the same has to stand still, too. `least` and
    // `jump` are how much has to be left, and how large a step may be.
    const auto smooth = [&](const char* what, uint32_t button, const std::vector<Rect>& areas, bool within = false, double least = 0.7, double jump = 0.35) {
        const std::vector<Change> all = watch(r, room, button, areas);
        printf("  %-32s", what);
        bool ok = true;
        for (size_t i = 0; i < all.size(); i++) {
            const Change& c = all[i];
            // Hints that make room for a longer word move only a few pixels.
            const bool fine = c.least >= least && c.jump <= (areas[i].h < 60 ? 0.5 : jump) && (!within || i == 2 || c.stirred <= 0.1);
            printf(" | keeps %3.0f%%, step %2.0f%%, stirred %3.0f%%%s", c.least * 100, c.jump * 100, c.stirred * 100, fine ? "" : "  <- blinks");
            ok &= fine;
        }
        printf("\n");
        CHECK(ok);
        if (!waiting) r.settle(30);
    };
    smooth("switching tabs: the tab names", kR1, {tabs});
    r.press(kL1);
    smooth("switching tabs: the pictures", kR1, {grid});
    smooth("folder to folder: the hints", kRight, {footer});
    smooth("folder to picture: the hints", kRight, {footer});
    smooth("next picture", kRight, {screen, footer}, true);
    smooth("opening a picture", kCross, {screen});
    smooth("next row in the editor", kDown, {labels}, true);
    smooth("next row again", kDown, {labels}, true);
    smooth("to the preview", kCross, {screen});
    smooth("back to the editor", kCircle, {screen});
    // Every panel of the editor.
    const auto row = [&](EditRow want) { while (r.app->row() != int(want)) r.press(r.app->row() < int(want) ? kDown : kUp, false); r.settle(30); };
    const std::vector<Rect> side = {heading, panel, footer};
    row(EditRow::Backdrop);
    smooth("next background, from the row", kRight, {panel, footer}, true);
    smooth("and the next", kRight, {panel, footer}, true);
    smooth("to the backgrounds", kCross, side);
    smooth("next background", kRight, side, true);
    smooth("next line of backgrounds", kDown, side, true);
    smooth("back from the backgrounds", kCircle, side);
    row(EditRow::Advanced);
    smooth("advanced options on", kCross, side);
    row(EditRow::Draw);
    smooth("to drawing", kCross, side);
    smooth("next pen", kRight, side, true);
    smooth("to the colours", kDown, side, true);
    smooth("next colour", kRight, side, true);
    smooth("back from drawing", kCircle, side);
    row(EditRow::Sticker);
    smooth("to choosing a sticker", kCross, {screen, footer});
    smooth("a sticker chosen", kCross, {screen, footer});
    smooth("next row of the sticker", kDown, side, true);
    r.press(kDown);
    smooth("sticker mirrored", kRight, side, true);
    smooth("back from the sticker", kCircle, side);
    row(EditRow::Layers);
    smooth("to the layers", kCross, side);
    smooth("next layer", kDown, side, true);
    smooth("layer to the front", kR1, side);
    smooth("next layer again", kDown, side, true);
    smooth("to one layer", kCross, side);
    smooth("back to the layers", kCircle, side);
    smooth("layer removed", kTriangle, side);
    smooth("and back again", kSquare, side);
    smooth("back from the layers", kCircle, side);
    row(EditRow::Advanced);
    smooth("advanced options off", kCross, side);
    smooth("back to the pictures", kCircle, {screen});
    smooth("opening the profiles", kTriangle, {screen});
    smooth("next profile", kDown, {{kScreenW / 2 - 300, 300, 600, 560}});
    smooth("closing the profiles", kCircle, {screen});
    r.press(kCross);
    smooth("to the preview again", kOptions, {screen});
    smooth("setting the avatar", kCross, {screen});
    smooth("and on", kCross, {screen});
    CHECK(r.app->screen() == App::Screen::Browse);
    // The options, and deleting.
    smooth("opening the options", kOptions, {screen});
    smooth("next option", kDown, {{kScreenW / 2 - 300, 400, 600, 300}}, true);
    smooth("closing the options", kCircle, {screen});
    r.press(kOptions);
    smooth("asking before restoring", kCross, {screen});
    r.press(kCircle);
    r.press(kL1);
    smooth("asking before deleting", kSquare, {screen});
    smooth("not deleting after all", kCircle, {screen});
    r.press(kSquare);
    smooth("deleting", kCross, {screen});
    CHECK(r.app->entries().size() == 2);
    r.press(kR1);
    // Searching online.
    for (int i = 0; i < 3; i++) r.press(kR1);
    smooth("to the keyboard", kCross, {screen, box});
    smooth("next key", kRight, {box}, true);
    smooth("typing a letter", kCross, {box}, true, 0.7, 1);  // appears at once, but nothing else moves
    waiting = true;  // the answer takes longer than the keyboard needs to go
    smooth("starting a search", kOptions, {screen, top});
    waiting = false;
    smooth("the answer arrives", 0, {screen, top});
    r.settle(60);
    smooth("next result", kRight, {grid, footer});
    smooth("opening a result", kCross, {screen});
    smooth("back to the results", kCircle, {screen});
    smooth("another search", kSquare, {screen, box});
    smooth("closing the keyboard", kCircle, {screen, box});
    printf("motion: %d checks, %d failed\n", g_checks, g_failed);
    r.app.reset();
    return g_failed ? 1 : 0;
}
