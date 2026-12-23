// Drives the whole app without a console: scripted button presses on a fake
// set of folders. Saves a screenshot of every state for a person to look at.
#include "rig.h"

int g_failed = 0, g_checks = 0;

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    std::string samples = argv[1], root = argv[2], photos = argc > 4 ? argv[4] : samples;
    Services s = testServices(root);

    Rig r;
    r.shots = argv[3];
    // Names in other alphabets come from the console's fonts, when present.
    const char* other = "/usr/share/fonts/truetype/freefont/FreeSans.ttf";
    if (access(other, R_OK) == 0) {
        auto shape = [&](Fonts& f, const char* s) { return f.layout(Face::Text, 30, s)->items[0].g->a; };
        Fonts plain;
        CHECK(shape(plain, "\xD0\x96") == shape(plain, "\xD0\x94"));  // both are the missing-character box
        r.fonts.setFallbacks({"/no/such/font.ttf", samples + "/photo.jpg", other});
        CHECK(shape(r.fonts, "\xD0\x96") != shape(r.fonts, "\xD0\x94"));
    }
    r.app.reset(new App(s, r.fonts, r.pool));
    using Screen = App::Screen;
    using Sheet = App::Sheet;

    // Nothing sent yet.
    r.settle();
    r.shot("01-inbox-empty");
    r.press(kCross); r.press(kSquare);
    CHECK(r.app->screen() == Screen::Browse && !r.app->toast().empty());
    r.press(kR1);
    r.shot("02-usb-empty");

    // A drive with pictures appears while the app is looking.
    makeFolders(root + "/mnt/usb0/Holiday");
    makeFolders(root + "/mnt/usb0/Pets");
    int n = 0;
    for (const char* f : {"p01.jpg", "p02.jpg", "p03.jpg", "p04.jpg", "p05.jpg", "p06.jpg", "p07.jpg", "p08.jpg", "p09.jpg", "p10.jpg", "p11.jpg"})
        if (access((photos + "/" + f).c_str(), R_OK) == 0) { copyFile(photos + "/" + f, root + "/mnt/usb0/" + f); n++; }
    if (!n) for (const char* f : {"photo.jpg", "alpha.png", "photo.webp", "phone24mp.jpg", "progressive.jpg", "gray.jpg"}) copyFile(samples + "/" + f, root + "/mnt/usb0/" + f);
    copyFile(samples + "/cut.jpg", root + "/mnt/usb0/zz broken.jpg");
    r.settle(150);
    CHECK(r.app->entries().size() >= 9);
    r.press(kRight); r.press(kRight);
    r.shot("03-usb-grid");
    CHECK(r.app->selected() == 2);

    // Down past the end, onto the broken file.
    for (int i = 0; i < 6; i++) r.press(kDown);
    CHECK(r.app->entries()[size_t(r.app->selected())].name == "zz broken.jpg");
    r.shot("04-usb-scrolled-broken");
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Browse && r.app->toast().find("damaged") != std::string::npos);
    r.shot("05-broken-message");

    // Open a picture.
    for (int i = 0; i < 6; i++) r.press(kUp);
    r.press(kRight);
    if (r.app->entries()[size_t(r.app->selected())].folder) r.press(kDown);
    r.press(kLeft); r.press(kRight);
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit);
    r.shot("06-edit");
    Edit start = r.app->edit();

    // Sticks move and zoom; one gesture is one undo step.
    Pad stick; stick.ry = -0.8f; stick.lx = 0.4f;
    r.hold(stick, 50);
    CHECK(r.app->edit().zoom > start.zoom * 1.3);
    r.press(kSquare);
    CHECK(r.app->edit() == start);
    r.hold(stick, 40);
    // On a slow machine the moving picture is a draft, sharpened at rest.
    r.settle();
    Image sharp = *r.app->view();
    r.app->draftAbove = -1;
    Pad nudge; nudge.lx = 0.5f;
    r.step(nudge); r.step(nudge);
    CHECK(r.app->viewDraft());
    r.press(kSquare);
    CHECK(!r.app->viewDraft() && r.app->view()->px == sharp.px);
    r.app->draftAbove = 11;
    r.press(kDown); r.press(kDown); r.press(kRight); r.press(kRight);
    CHECK(r.app->edit().brightness == 10);
    r.press(kDown);
    Pad right; right.held = kRight;
    r.hold(right, 60);
    CHECK(r.app->edit().contrast >= 25);
    r.shot("07-edit-contrast");
    r.press(kSquare);
    CHECK(r.app->edit().contrast == 0 && r.app->edit().brightness == 10);
    for (int i = 0; i < 3; i++) r.press(kDown);
    r.press(kRight); r.press(kRight);
    CHECK(r.app->edit().shape == Shape::Circle);
    r.press(kDown); r.press(kDown);
    for (int i = 0; i < 6; i++) r.press(kRight);
    CHECK(r.app->edit().backdrop == 6);
    r.press(kUp); r.press(kUp);  // X on a row that opens nothing goes to the preview
    Pad out; out.ry = 1;
    r.hold(out, 150);
    r.settle();
    r.shot("08-edit-circle-background");
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Preview);
    r.shot("09-preview");
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Done);
    r.shot("10-done");
    CHECK(access((root + "/profile/0x10000002/avatar440.dds").c_str(), F_OK) == 0);
    CHECK(access((root + "/profile/0x10000001/avatar440.dds").c_str(), F_OK) != 0);
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Browse);
    r.shot("11-browse-after");

    r.press(kTriangle);
    CHECK(r.app->sheet() == Sheet::Profiles);
    r.shot("12-profiles");
    r.press(kCircle);
    r.press(kSquare);
    CHECK(r.app->sheet() == Sheet::Restore);
    r.shot("13-restore");
    r.press(kCross);
    CHECK(r.app->sheet() == Sheet::None && access((root + "/profile/0x10000002/avatar440.dds").c_str(), F_OK) != 0);
    r.press(kOptions);
    r.shot("14-more");
    r.press(kCross);
    r.shot("15-more-report");
    r.press(kCircle);

    // A second drive goes in while the first is open: Back leads to the choice.
    r.press(kR1);
    r.press(kL1);
    while (r.app->entries().size() < 9) r.press(kCircle);  // to the top of the drive
    r.press(kCircle);
    CHECK(r.app->entries().size() >= 9);  // with a single drive there is nothing above it
    copyFile(samples + "/photo.jpg", root + "/mnt/usb1/second.jpg");
    r.settle(150);
    r.press(kCircle);
    CHECK(r.app->entries().size() == 2 && r.app->entries()[1].name == "USB drive 2");
    r.press(kCross);
    CHECK(r.app->entries().size() >= 9);
    CHECK(system(("rm '" + root + "/mnt/usb1/second.jpg'").c_str()) == 0);

    // The drive is pulled out.
    CHECK(system(("rm -rf '" + root + "/mnt/usb0' && mkdir '" + root + "/mnt/usb0'").c_str()) == 0);
    r.settle(150);
    CHECK(r.app->entries().empty() && r.app->screen() == Screen::Browse);
    CHECK(r.app->toast().find("removed") != std::string::npos);
    // It goes into the other port.
    copyFile(samples + "/photo.jpg", root + "/mnt/usb1/again.jpg");
    r.settle(150);
    CHECK(r.app->entries().size() == 1 && r.app->entries()[0].name == "again.jpg");

    // An upload arrives in the inbox piece by piece.
    r.press(kL1);
    std::ifstream in(samples + "/photo.jpg", std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(in)), {});
    std::ofstream up(root + "/data/avatars/From my phone.jpg", std::ios::binary);
    for (size_t i = 0; i < 8; i++) {  // several pieces a second
        size_t a = data.size() * i / 8, b = data.size() * (i + 1) / 8;
        up.write(data.data() + a, long(b - a));
        up.flush();
        r.settle(30);
        if (i > 3) CHECK(r.app->entries().size() == 1 && r.app->entries()[0].arriving);
    }
    r.shot("16-receiving");
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Browse);
    up.close();
    r.settle(150);
    CHECK(!r.app->entries()[0].arriving);
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit);
    r.press(kCircle);
    r.press(kR1); r.press(kR1);
    r.shot("17-internal");

    // Mash every button for a while; nothing may crash or hang.
    srand(3);
    for (int i = 0; i < 1500; i++) {
        Pad p;
        p.held = rand() % 3 ? 1u << (rand() % 13) : 0;
        p.lx = float(rand() % 200 - 100) / 100; p.ly = float(rand() % 200 - 100) / 100; p.ry = float(rand() % 200 - 100) / 100;
        r.step(p);
        if (i % 40 == 0) usleep(3000);
    }
    r.settle();
    printf("frames: %d, average %.2f ms, worst %.2f ms (update %.2f, describe %.2f, paint %.2f for %zu tiles)\n", r.frames,
           r.total / r.frames, r.worst, r.worstTick, r.worstDraw, r.worstPaint, r.worstTiles);

    // No GoldHEN.
    s.access = false;
    r.app.reset(new App(s, r.fonts, r.pool));
    r.settle();
    r.shot("18-no-goldhen");
    r.app.reset();
    printf("ui: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
