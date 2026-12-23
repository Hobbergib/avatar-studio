// Drives the whole app without a console: scripted button presses on a fake
// set of folders. Saves a screenshot of every state for a person to look at.
#include <atomic>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include "rig.h"

int g_failed = 0, g_checks = 0;

// While g_broken is set, the first USB drive is there but can't be read.
static std::atomic<bool> g_broken{false};
static std::atomic<int> g_tries{0};
extern "C" DIR* opendir(const char* path) {
    const size_t n = strlen(path);
    if (g_broken && n > 9 && !strcmp(path + n - 9, "/mnt/usb0")) { g_tries++; errno = EIO; return nullptr; }
    const int folder = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    return folder < 0 ? nullptr : fdopendir(folder);
}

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
    {   // The backdrop is an even light: towards it every tone only rises, never back and forth.
        const Image room = *paintRoom(r.pool);
        int most[3] = {}, x0 = 0, y0 = 0, rough = 0, both = 0;
        const auto tone = [&](int x, int y, int c) { return int(room.row(y)[x] >> c * 8 & 255); };
        for (int c = 0; c < 3; c++) for (Pixel p : room.px) most[c] = std::max(most[c], int(p >> c * 8 & 255));
        for (int y = kScreenH - 1; y >= 0; y--) for (int x = kScreenW - 1; x >= 0; x--) if (tone(x, y, 0) == most[0] && tone(x, y, 1) == most[1] && tone(x, y, 2) == most[2]) { x0 = x; y0 = y; }
        for (int y = 0; y < kScreenH; y++)
            for (int x = 0; x < kScreenW; x++) {
                int steps = 0;
                for (int c = 0; c < 3; c++) {
                    if (x) { const int d = tone(x, y, c) - tone(x - 1, y, c); rough += (d < 0 && x <= x0 - 8) || (d > 0 && x >= 700) || abs(d) > 1; steps += d != 0; }
                    if (y) { const int d = tone(x, y, c) - tone(x, y - 1, c); rough += (d < 0 && y <= y0 - 8) || (d > 0 && y >= 700) || abs(d) > 1; }
                }
                both += steps > 1;
            }
        if (rough || both > 9000) printf("backdrop: %d places back and forth, %d where several tones step at once\n", rough, both);
        CHECK(!rough);
        CHECK(both < 9000);  // or the bands of light would get an edge
    }
    r.app.reset(new App(s, r.fonts, r.pool));
    using Screen = App::Screen;
    using Sheet = App::Sheet;

    // Nothing sent yet.
    r.settle();
    r.shot("01-inbox-empty");
    r.press(kCross); r.press(kSquare);
    CHECK(r.app->screen() == Screen::Browse && r.app->sheet() == Sheet::None && r.app->toast().empty());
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
    {   // Not made of blocks: neighbours differ within a pair as they do between pairs.
        const Image& v = *r.app->view();
        int within = 0, beyond = 0;
        for (int y = 0; y < kView; y++) for (int x = 0; x < kView - 2; x += 2) { within += v.row(y)[x] != v.row(y)[x + 1]; beyond += v.row(y)[x + 1] != v.row(y)[x + 2]; }
        CHECK(beyond > 1000 && within > beyond / 2);
    }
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
    r.press(kOptions);
    CHECK(r.app->sheet() == Sheet::More);
    r.shot("13-options");
    r.press(kCross);
    CHECK(r.app->sheet() == Sheet::Restore);
    r.shot("14-restore");
    r.press(kCircle);
    CHECK(r.app->sheet() == Sheet::None && access((root + "/profile/0x10000002/avatar440.dds").c_str(), F_OK) == 0);
    r.press(kOptions); r.press(kCross); r.press(kCross);
    CHECK(r.app->sheet() == Sheet::None && access((root + "/profile/0x10000002/avatar440.dds").c_str(), F_OK) != 0);
    r.press(kOptions);  // with the original back, only the report is left
    r.shot("15-options-original");
    r.press(kCross);
    CHECK(r.app->sheet() == Sheet::None && r.app->toast().find("menu-report.txt") != std::string::npos);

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
    // A drive that can't be read is shown, but not opened over and over.
    const std::string port = root + "/mnt/usb0";
    CHECK(rmdir(port.c_str()) == 0);
    g_broken = true;
    CHECK(symlink("/proc", port.c_str()) == 0);  // from another device, like a drive
    r.settle(150);
    CHECK(r.app->entries().size() == 1 && r.app->entries()[0].name == "USB drive 1");
    CHECK(r.app->toast().find("can't be read") != std::string::npos);
    const int tries = g_tries;
    r.settle(150);
    CHECK(g_tries == tries);
    r.press(kCross);  // only when the person wants to
    CHECK(g_tries == tries + 1 && r.app->entries().size() == 1);
    g_broken = false;
    r.press(kCross);
    CHECK(r.app->entries().size() > 1);
    CHECK(unlink(port.c_str()) == 0 && mkdir(port.c_str(), 0777) == 0);
    r.settle(150);
    CHECK(r.app->entries().empty() && r.app->toast().find("removed") != std::string::npos);
    // It goes into the other port.
    copyFile(samples + "/photo.jpg", root + "/mnt/usb1/again.jpg");
    r.settle(150);
    CHECK(r.app->entries().size() == 1 && r.app->entries()[0].name == "again.jpg");
    // The small copies follow when a file changes or can be opened after all.
    const auto middle = [&] { return r.renderer.canvas()[(kGridY + kTile / 2) * kScreenW + kLeft_ + kTile / 2]; };
    const auto becomes = [&](const char* sample, int64_t age) {
        r.press(kL1);
        copyFile(samples + sample, root + "/mnt/usb1/again.jpg", age);
        r.press(kR1);
        r.settle(60);
        return middle();
    };
    const Pixel colour = middle(), gray = becomes("/gray.jpg", 100), broken = becomes("/cut.jpg", 200), repaired = becomes("/photo.jpg", 300);
    CHECK(redOf(colour) > blueOf(colour) + 60 && redOf(gray) == blueOf(gray) && redOf(gray) > 150 && redOf(broken) < 100 && repaired == colour);
    // Only the inbox is read again and again. Elsewhere, a new picture shows up the next time.
    copyFile(samples + "/photo.jpg", root + "/mnt/usb1/b.jpg");
    r.settle(150);
    CHECK(r.app->entries().size() == 1);
    r.press(kL1); r.press(kR1);
    CHECK(r.app->entries().size() == 2 && r.app->entries()[1].name == "b.jpg");

    // A picture opens as it was left, but not another one that now has its name.
    r.press(kCross);
    r.press(kRight);
    const Edit turned = r.app->edit();
    CHECK(r.app->screen() == Screen::Edit && turned.turns == 1);
    r.press(kCircle); r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit && r.app->edit() == turned);
    r.press(kCircle);
    copyFile(samples + "/gray.jpg", root + "/mnt/usb1/again.jpg", 400);
    r.press(kCross);
    const Pixel shown = r.app->view()->row(kView / 2)[kView / 2];
    CHECK(r.app->screen() == Screen::Edit && r.app->edit().turns == 0 && redOf(shown) == blueOf(shown));
    r.press(kCircle);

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
    r.shot("16-inbox-receiving");
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Browse);
    up.close();
    r.settle(150);
    CHECK(!r.app->entries()[0].arriving);
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit);
    r.press(kCircle);

    // Pictures in the Inbox can be deleted, and only those.
    const auto there = [](const std::string& p) { return access(p.c_str(), F_OK) == 0; };
    const std::string box = root + "/data/avatars/";
    copyFile(samples + "/photo.webp", box + "b.webp", 2000);
    copyFile(samples + "/alpha.png", box + "c.png", 3000);
    copyFile(samples + "/cut.jpg", box + "d broken.jpg", 4000);
    makeFolders(box + "Trip");
    copyFile(samples + "/photo.png", box + "Trip/e.png", 5000);
    copyFile(samples + "/photo.png", root + "/shots/f.png", 5000);
    r.settle(150);
    const auto on = [&] { return r.app->entries().empty() ? std::string() : r.app->entries()[size_t(r.app->selected())].name; };
    for (int i = 0; i < 5; i++) r.press(kLeft);
    CHECK(on() == "Trip" && r.app->entries().size() == 5);
    r.press(kSquare);
    CHECK(r.app->sheet() == Sheet::None);  // not a whole folder
    r.press(kRight); r.press(kRight);
    CHECK(on() == "b.webp");
    r.shot("16-inbox");
    r.press(kSquare);
    CHECK(r.app->sheet() == Sheet::Delete && there(box + "b.webp"));
    r.shot("17-delete");
    r.press(kCircle);
    CHECK(r.app->sheet() == Sheet::None && there(box + "b.webp"));
    r.press(kSquare);
    // Another picture arrives meanwhile: what was asked about is what goes.
    copyFile(samples + "/photo.jpg", box + "a new one.jpg", 10);
    r.settle(150);
    r.press(kCross);
    CHECK(r.app->sheet() == Sheet::None && !there(box + "b.webp") && there(box + "a new one.jpg") && there(box + "c.png") && there(box + "From my phone.jpg"));
    CHECK(r.app->entries().size() == 5 && on() == "c.png" && r.app->toast().find("deleted") == std::string::npos);  // on to the next one
    r.press(kRight);
    CHECK(on() == "d broken.jpg");  // one that can't be opened goes as well
    r.press(kSquare); r.press(kCross);
    CHECK(!there(box + "d broken.jpg") && on() == "c.png");  // it was the last
    // Gone already: that is what was wanted.
    r.press(kSquare);
    unlink((box + "c.png").c_str());
    r.press(kCross);
    CHECK(r.app->entries().size() == 3 && r.app->toast().find("deleted") == std::string::npos);
    // A file that won't go away stays, and the person is told.
    CHECK(on() == "From my phone.jpg" || on() == "a new one.jpg");
    const std::string stubborn = box + on();
    r.press(kSquare);
    unlink(stubborn.c_str());
    makeFolders(stubborn + "/inside");
    r.press(kCross);
    CHECK(r.app->sheet() == Sheet::None && there(stubborn) && r.app->toast().find("can't be deleted") != std::string::npos);
    CHECK(system(("rm -r '" + stubborn + "'").c_str()) == 0);
    r.settle(150);
    for (int i = 0; i < 5; i++) r.press(kLeft);
    r.press(kCross);
    CHECK(on() == "e.png");
    r.press(kSquare); r.press(kCross);
    CHECK(!there(box + "Trip/e.png") && r.app->entries().empty());
    r.shot("18-folder-empty");
    r.press(kCircle);
    for (int tab = 0; tab < 2; tab++) {  // nothing is deleted anywhere else
        r.press(kR1);
        if (tab) { r.press(kRight); r.press(kCross); CHECK(on() == "f.png"); }
        r.press(kSquare);
        CHECK(r.app->sheet() == Sheet::None);
    }
    r.shot("19-screenshots");

    // A long folder, gone through faster than its pictures can be read. Once it
    // stands still, all that are on screen appear, and stay.
    makeFolders(root + "/shots/many");
    for (int i = 0; i < 500; i++) CHECK(link((samples + "/phone24mp.jpg").c_str(), (root + "/shots/many/" + std::to_string(i) + ".jpg").c_str()) == 0);
    r.press(kL1); r.press(kR1);
    r.press(kLeft); r.press(kCross);
    CHECK(r.app->entries().size() == 500);
    Pad down; down.held = kDown;
    r.hold(down, 420);
    CHECK(r.app->selected() == 498);  // the first in the last row
    r.settle(60);
    r.shot("20-long-folder");
    const std::vector<Pixel> still(r.renderer.canvas(), r.renderer.canvas() + kScreenW * kScreenH);
    for (int line = 0; line < 2; line++)  // from the bottom; every picture has a yellow disc in its middle
        CHECK(redOf(still[size_t((kGridY + kGridH - 40 - kTile / 2 - line * kPitch) * kScreenW + kLeft_ + kTile / 2)]) > 200);
    int changed = 0;
    for (int i = 0; i < 90; i++) { r.step(); usleep(1000); changed += memcmp(still.data(), r.renderer.canvas(), still.size() * sizeof(Pixel)) != 0; }
    CHECK(changed == 0);
    r.press(kCircle);
    CHECK(system(("rm -r '" + root + "/shots/many'").c_str()) == 0);
    r.press(kL1); r.press(kR1);
    CHECK(r.app->entries().size() == 1);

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
    CHECK(there(root + "/mnt/usb1/again.jpg") && there(root + "/shots/f.png") && there(box + "Trip"));
    printf("frames: %d, average %.2f ms, worst %.2f ms (update %.2f, describe %.2f, paint %.2f for %zu tiles)\n", r.frames,
           r.total / r.frames, r.worst, r.worstTick, r.worstDraw, r.worstPaint, r.worstTiles);

    // No GoldHEN.
    s.access = false;
    r.app.reset(new App(s, r.fonts, r.pool));
    r.settle();
    r.shot("21-no-goldhen");
    r.app.reset();
    printf("ui: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
