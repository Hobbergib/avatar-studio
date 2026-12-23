// The editor's newer parts, by button presses: backgrounds, drawing,
// stickers and layers.
#include <cmath>
#include "../src/core/decode.h"
#include "../src/ui/backdrops.h"
#include "rig.h"

int g_failed = 0, g_checks = 0;
using Screen = App::Screen;
using Panel = App::Panel;

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string samples = argv[1], root = argv[2];
    Services s = testServices(root);
    const std::string inbox = s.places.inbox;
    copyFile(samples + "/photo.jpg", inbox + "/one.jpg", 1000);
    copyFile(samples + "/alpha.png", inbox + "/two.png", 2000);
    copyFile(samples + "/photo.webp", inbox + "/three.webp", 3000);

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
    Image im;
    CHECK(decodeFile(inbox + "/one.jpg", 2048, im) == DecodeError::None);
    const Mips whole = buildMips(im);
    // What is on screen is what drawing everything afresh gives.
    const auto exact = [&] {
        std::vector<Pixel> px(size_t(kView) * kView);
        renderEditing(whole, edit(), kView, {0, 0, kView, kView}, px.data(), kView);
        return r.app->view() && !r.app->viewDraft() && r.app->view()->px == px;
    };
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit && edit().layers.empty());
    CHECK(exact());

    // Backgrounds: left and right step through them, X opens them all.
    row(EditRow::Backdrop);
    for (int i = 0; i < 3; i++) r.press(kRight);
    CHECK(edit().backdrop == 3 && !edit().scene);
    r.press(kLeft);
    CHECK(edit().backdrop == 2);
    const Edit plain = edit();
    r.press(kCross);
    CHECK(r.app->panel() == Panel::Backdrops);
    r.shot("30-backgrounds-hidden");  // the picture covers them: it says so
    r.press(kDown);
    CHECK(edit().scene && edit().backdrop >= kBackdropCount);
    r.press(kDown); r.press(kDown); r.press(kRight);
    CHECK(edit().backdrop >= kBackdropCount + kLandscapes);
    r.press(kCircle);
    CHECK(r.app->panel() == Panel::Main && edit() == plain);
    // Zoomed out, the background shows.
    Pad out; out.ry = 1;
    r.hold(out, 90);
    r.settle();
    const Edit small = edit();
    r.press(kCross); r.press(kDown); r.press(kRight);
    r.shot("31-backgrounds");
    r.press(kCross);
    CHECK(edit().scene && r.app->panel() == Panel::Main && exact());
    r.shot("32-background-chosen");
    r.press(kSquare);
    CHECK(edit() == small);  // however long they looked around, it is one step
    r.press(kRight); r.press(kLeft);
    // Every one of them opens.
    r.press(kCross);
    for (int i = 0; i < 2; i++) r.press(kUp);
    for (int i = 0; i < 9; i++) r.press(kLeft);
    for (int line = 0; line < 4; line++) {
        r.press(kDown);
        for (int i = 0; i < 5; i++) { r.press(line % 2 ? kLeft : kRight); CHECK(edit().scene && edit().scene->w() >= 512); }
    }
    r.press(kCircle);
    CHECK(edit() == small);
    // A painted one takes a moment to read. After starting over it isn't wanted.
    r.press(kTriangle);
    const Edit start = edit();
    CHECK(!start.scene && start.backdrop == 0);
    for (int i = 0; i < kBackdropCount; i++) r.press(kRight, false);
    r.press(kTriangle);
    CHECK(edit() == start);
    r.press(kCross); r.press(kDown);
    r.press(kRight, false); r.press(kCross, false);
    r.press(kTriangle);
    CHECK(r.app->panel() == Panel::Main && edit() == start);
    // Past many of them in no time: only what is still wanted is read, and the
    // preview waits for it. Every picture made has a number.
    const auto number = [] { return Image(1, 1).id; };
    uint64_t from = number();
    CHECK(decodeScene(0, im) && !buildMips(im).level.empty());
    const uint64_t each = number() - from;
    r.hold(out, 90);
    for (int i = 1; i < kBackdropCount; i++) r.press(kRight);
    from = number();
    for (int i = 0; i < kSceneCount * 2; i++) { Pad p; p.held = i % 2 ? 0 : kRight; r.app->tick(1 / 60.0f, p); }
    r.press(kOptions);
    const uint64_t all = number() - from;
    printf("editor: %.1f of %d backgrounds read\n", double(all) / double(each), kSceneCount);
    CHECK(all < each * kSceneCount / 2);
    CHECK(r.app->screen() == Screen::Preview && edit().scene && edit().backdrop == kBackdropCount + kSceneCount - 1);
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Done);
    {   // The avatar has it, too.
        std::vector<uint8_t> file;
        CHECK(readFile(root + "/profile/0x10000002/avatar440.dds", file, 1 << 22));
        CHECK(file == encodeDds(renderAvatars(whole, edit(), {64, 128, 260, 440})[3]));
    }
    r.press(kCross); r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit);

    // The advanced rows are away until they are wanted.
    row(EditRow::Advanced);
    r.press(kDown);
    CHECK(r.app->row() == int(EditRow::Advanced));
    r.press(kCross);
    r.press(kDown);
    CHECK(r.app->row() == int(EditRow::Draw));
    r.shot("33-advanced");
    CHECK(access((inbox + "/.advanced").c_str(), F_OK) == 0);

    // Drawing. Moving the cursor alone leaves nothing behind.
    r.press(kCross);
    CHECK(r.app->panel() == Panel::Draw);
    Pad move; move.lx = -0.8f; move.ly = -0.4f;
    r.hold(move, 25);
    CHECK(edit().layers.empty());
    Pad pen; pen.held = kCross; pen.lx = 0.9f; pen.ly = 0.5f;
    for (int i = 0; i < 30; i++) r.step(pen);
    CHECK(edit().layers.size() == 1 && edit().layers[0].ink && !edit().layers[0].ink->empty());
    CHECK(exact());  // only the line's surroundings were repainted, with the same result
    r.settle();
    CHECK(exact());
    r.shot("34-draw");
    // The next line goes into the same drawing; undo takes back one line at a time.
    const Edit one = edit();
    pen.held = kR2; pen.lx = -0.9f;
    for (int i = 0; i < 20; i++) r.step(pen);
    r.settle();
    CHECK(edit().layers.size() == 1 && edit() != one);
    r.press(kSquare);
    CHECK(edit() == one);
    r.press(kSquare);
    CHECK(edit().layers.empty() && exact());
    // Nothing to rub out yet.
    for (int i = 0; i < 5; i++) r.press(kRight);
    r.press(kCross);
    CHECK(edit().layers.empty() && r.app->toast().find("rub out") != std::string::npos);
    for (int i = 0; i < 2; i++) r.press(kLeft);  // neon
    r.press(kDown); r.press(kRight); r.press(kDown); r.press(kLeft);
    // A finger on the touchpad moves the cursor, pressing it draws.
    Pad touch; touch.touching = true; touch.tx = 0.2f; touch.ty = 0.2f;
    r.step(touch);
    touch.held = kTouch;
    for (int i = 0; i < 20; i++) { touch.tx += 0.02f; touch.ty += 0.03f; r.step(touch); }
    r.settle();
    CHECK(edit().layers.size() == 1 && exact());
    r.press(kR1); r.press(kR1); r.press(kR1);
    r.press(kDown);
    r.shot("35-draw-size");
    r.press(kTriangle);  // clears the drawing
    CHECK(edit().layers.empty());
    r.press(kSquare);
    CHECK(edit().layers.size() == 1);
    r.press(kCircle);
    CHECK(r.app->panel() == Panel::Main);

    // A sticker, picked in the same browser as always.
    row(EditRow::Sticker);
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Browse && r.app->picking());
    r.press(kRight);
    CHECK(r.app->entries()[size_t(r.app->selected())].name == "two.png");
    r.shot("36-choose-sticker");
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit && r.app->panel() == Panel::Layer && !r.app->picking());
    CHECK(edit().layers.size() == 2 && edit().layers[1].photo && edit().layers[1].name == "two.png");
    const Layer fresh = edit().layers[1];
    Pad stick; stick.lx = 0.8f; stick.ly = -0.6f;
    r.hold(stick, 25);
    CHECK(edit().layers[1].x > fresh.x + 0.05 && edit().layers[1].y < fresh.y - 0.02 && edit().layers[1].size == fresh.size);
    stick = Pad(); stick.ry = -0.9f;
    r.hold(stick, 20);
    CHECK(edit().layers[1].size > fresh.size * 1.2 && edit().layers[1].angle == 0);
    stick = Pad(); stick.rx = 0.7f;
    r.hold(stick, 20);
    CHECK(edit().layers[1].angle > 5);
    r.settle();
    CHECK(exact());
    r.shot("37-sticker");
    r.press(kRight);
    CHECK(edit().layers[1].size > fresh.size);
    r.press(kDown); r.press(kLeft);
    CHECK(std::fabs(std::remainder(edit().layers[1].angle, 5)) < 1e-6);
    r.press(kDown); r.press(kRight);
    CHECK(edit().layers[1].mirror);
    r.press(kDown);
    for (int i = 0; i < 4; i++) r.press(kLeft);
    CHECK(edit().layers[1].strength == 80);
    r.press(kDown); r.press(kDown);
    r.press(kLeft);  // back by one: behind the drawing
    CHECK(edit().layers[0].photo && edit().layers[1].ink && edit().depth == 0);
    r.press(kLeft);  // and behind the picture
    CHECK(edit().layers[0].photo && edit().depth == 1 && exact());
    r.press(kLeft);  // it can't go further
    CHECK(edit().depth == 1);
    r.press(kCircle);
    CHECK(r.app->panel() == Panel::Main);

    // The list of layers.
    row(EditRow::Layers);
    r.press(kCross);
    CHECK(r.app->panel() == Panel::Layers);
    r.shot("38-layers");
    r.press(kR1); r.press(kR1);
    CHECK(edit().layers[1].photo && edit().depth == 0);
    r.press(kDown); r.press(kDown); r.press(kDown);  // the main picture, at the back
    r.press(kTriangle);
    CHECK(edit().layers.size() == 2);  // that one can't be removed
    r.press(kR1);
    CHECK(edit().depth == 1);
    r.press(kUp);
    r.press(kTriangle);
    CHECK(edit().layers.size() == 1);
    r.press(kSquare);
    CHECK(edit().layers.size() == 2);
    r.press(kUp); r.press(kUp);
    r.press(kCross);
    CHECK(r.app->panel() == Panel::Layer);
    r.press(kCircle);
    CHECK(r.app->panel() == Panel::Layers);
    r.press(kCircle);

    // What was made survives going back for another look at the pictures.
    const Edit made = edit();
    r.press(kCircle);
    CHECK(r.app->screen() == Screen::Browse && !r.app->picking());
    r.press(kLeft); r.press(kLeft);
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit && edit() == made);
    r.press(kOptions);
    CHECK(r.app->screen() == Screen::Preview);
    r.shot("39-preview-layers");
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Done && access((root + "/profile/0x10000002/avatar440.dds").c_str(), F_OK) == 0);
    r.press(kCross);
    // Choosing a sticker can be called off.
    r.press(kCross);
    row(EditRow::Sticker);
    r.press(kCross);
    CHECK(r.app->picking());
    r.press(kCircle);
    CHECK(r.app->screen() == Screen::Edit && !r.app->picking() && edit() == made);
    r.press(kTriangle);
    CHECK(edit().layers.empty() && !edit().scene);

    // Buttons at random, with everything switched on.
    srand(11);
    for (int i = 0; i < 4000; i++) {
        Pad p;
        const int k = rand() % 14;
        p.held = rand() % 3 ? 1u << (k < 13 ? k : 0) : 0;
        if (p.held == kCircle && rand() % 3) p.held = 0;  // stay a while
        p.lx = float(rand() % 200 - 100) / 100; p.ly = float(rand() % 200 - 100) / 100;
        p.rx = float(rand() % 200 - 100) / 100; p.ry = float(rand() % 200 - 100) / 100;
        p.touching = rand() % 2; p.tx = float(rand() % 100) / 100; p.ty = float(rand() % 100) / 100;
        r.step(p);
        if (i % 40 == 0) usleep(2000);
    }
    r.settle();
    r.shot("40-after-mashing");
    printf("editor: frames %d, average %.2f ms, worst %.2f ms (update %.2f, describe %.2f, paint %.2f)\n", r.frames, r.total / r.frames, r.worst, r.worstTick, r.worstDraw, r.worstPaint);

    // Advanced options are remembered. (Those buttons may have deleted the pictures.)
    copyFile(samples + "/photo.jpg", inbox + "/one.jpg", 1000);
    r.app.reset(new App(s, r.fonts, r.pool));
    r.settle(60);
    r.press(kCross);
    if (access((inbox + "/.advanced").c_str(), F_OK) == 0) row(EditRow::Layers);
    r.app.reset();
    printf("editor: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
