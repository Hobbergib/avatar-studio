// Removing a background in the app, by button presses.
#include <cmath>
#include "../src/core/decode.h"
#include "../src/ui/backdrops.h"
#include "rig.h"

int g_failed = 0, g_checks = 0;
using Screen = App::Screen;
using Panel = App::Panel;

// A shaded ball on a pale wall.
static Image ball(int w, int h, double radius) {
    Image im(w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const double dx = x - w / 2.0, dy = y - h / 2.0, in = std::min(1.0, std::max(0.0, radius - std::hypot(dx, dy)));
            const double light = std::max(0.25, 1 - std::hypot(dx + radius * 0.35, dy + radius * 0.4) / (radius * 1.8)), wall = 200;
            im.row(y)[x] = argb(255, int(235 * light * in + wall * 0.8 * (1 - in)), int(45 * light * in + wall * (1 - in)), int(30 * light * in + wall * 1.1 * (1 - in)));
        }
    return im;
}
static void savePng(const Image& im, const std::string& path, int age) {
    const std::vector<uint8_t> png = encodePng(im);
    { std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), long(png.size())); }
    utimbuf t{time(nullptr) - age, time(nullptr) - age};
    utime(path.c_str(), &t);
}

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    alarm(170);
    const std::string root = argv[2];
    Services s = testServices(root);
    const std::string inbox = s.places.inbox;
    savePng(ball(640, 480, 170), inbox + "/ball.png", 1000);
    savePng(Image(300, 200, 0xFF88AACC), inbox + "/plain.png", 2000);

    Rig r;
    r.shots = argv[3];
    r.app.reset(new App(s, r.fonts, r.pool));
    r.settle(120);
    const auto& edit = [&]() -> const Edit& { return r.app->edit(); };
    const auto row = [&](EditRow want) {
        for (int i = 0; i < 20 && r.app->row() != int(want); i++) r.press(r.app->row() < int(want) ? kDown : kUp, false);
        CHECK(r.app->row() == int(want));
        r.settle(20);
    };
    const auto corner = [&] { return r.app->view()->px[size_t(12 * kView + 12)]; };

    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit);
    const Pixel wall = corner();
    row(EditRow::CutOut);
    r.press(kCross, false);
    for (int i = 0; i < 12; i++) { r.step(); usleep(20000); }
    r.shot("70-removing");
    CHECK(!r.app->idle() && !edit().cut);
    r.settle(150);
    CHECK(edit().cut && corner() != wall);
    CHECK(r.app->toast().find("ball-cutout.png") != std::string::npos);
    r.shot("71-removed");
    // The file really is see-through, and has the picture's own size.
    Image file;
    CHECK(decodeFile(inbox + "/ball-cutout.png", 2048, file) == DecodeError::None);
    CHECK(file.w == 640 && file.h == 480 && !file.opaque);
    if (file.w == 640) CHECK(alphaOf(file.row(5)[5]) == 0 && alphaOf(file.row(240)[320]) == 255 && redOf(file.row(200)[290]) > 150);

    // Now a background shows behind it.
    row(EditRow::Backdrop);
    r.press(kCross); r.press(kDown);
    r.shot("72-new-background");
    r.press(kCross);
    CHECK(edit().scene && edit().cut);
    const Pixel sky = corner();
    row(EditRow::CutOut);
    r.press(kCross);  // off again, and on, without waiting
    CHECK(!edit().cut && corner() == wall);
    r.press(kCross, false);
    CHECK(edit().cut);
    r.settle();
    CHECK(corner() == sky);
    CHECK(access((inbox + "/ball-cutout-2.png").c_str(), F_OK) != 0);  // no second copy
    r.press(kSquare);
    CHECK(!edit().cut);
    r.press(kSquare);
    CHECK(edit().cut);
    r.press(kOptions);
    CHECK(r.app->screen() == Screen::Preview);
    r.shot("73-preview");
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Done);

    // The copy is in the Inbox right away, not a moment after the screen has
    // come in, and a picture without a subject says so.
    r.press(kCross, false);
    r.settle(0);
    CHECK(r.app->screen() == Screen::Browse && r.app->entries().size() == 3 && r.app->entries()[0].name == "ball-cutout.png");
    for (int i = 0; i < 2; i++) r.press(kRight);
    CHECK(r.app->entries()[size_t(r.app->selected())].name == "plain.png");
    r.press(kCross);
    row(EditRow::CutOut);
    r.press(kCross);
    CHECK(!edit().cut && r.app->toast().find("No clear subject") != std::string::npos);

    // Stopped, and started again at once, a few times over.
    r.press(kCircle);
    r.press(kLeft);
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit);
    row(EditRow::CutOut);
    for (int i = 0; i < 5; i++) {
        r.press(kCross, false);
        for (int k = 0; k < 3 + i * 2; k++) { r.step(); usleep(10000); }
        r.press(kCross, false);
        CHECK(!edit().cut);
    }
    // Starting over stops it as well, also when nothing else was changed.
    const Edit start = edit();
    for (int more = 0; more < 2; more++) {
        if (more) { row(EditRow::Turn); r.press(kRight); row(EditRow::CutOut); }
        r.press(kCross, false);
        for (int k = 0; k < 5; k++) { r.step(); usleep(10000); }
        CHECK(!r.app->idle());
        r.press(kTriangle);
        CHECK(edit() == start);
    }
    r.press(kCross);
    CHECK(edit().cut != nullptr);
    r.press(kCross);

    // From the backgrounds, when the picture covers them.
    row(EditRow::Backdrop);
    r.press(kCross); r.press(kDown); r.press(kRight);
    const EditRow at = EditRow::Backdrop;
    r.press(kTriangle);
    CHECK(r.app->panel() == Panel::Backdrops && edit().cut && edit().scene);
    r.shot("74-removed-from-backgrounds");
    r.press(kCircle);
    CHECK(edit().cut && !edit().scene && r.app->row() == int(at));

    // A sticker without its background.
    row(EditRow::Advanced);
    r.press(kCross);
    row(EditRow::Sticker);
    r.press(kCross); r.press(kRight);
    CHECK(r.app->entries()[size_t(r.app->selected())].name == "plain.png");
    r.press(kLeft);
    r.press(kCross);
    CHECK(r.app->panel() == Panel::Layer && edit().layers.size() == 1);
    for (int i = 0; i < int(LayerRow::CutOut); i++) r.press(kDown);
    r.press(kCross);
    CHECK(edit().layers.size() == 1 && edit().layers[0].cut);
    r.shot("75-sticker-without-background");
    // Leaving while it works is fine.
    r.press(kCircle);
    r.press(kTriangle);
    row(EditRow::CutOut);
    r.press(kCross, false);
    r.step();
    r.app.reset();
    printf("remover: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
