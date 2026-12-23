#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include <ctime>

#include "../src/core/dds.h"
#include "../src/core/decode.h"
#include "../src/core/edit.h"
#include "../src/core/files.h"
#include "../src/core/menu_names.h"
#include "../src/core/store.h"
#include "check.h"

using namespace av;
int g_failed = 0, g_checks = 0;
static std::string S;  // samples
static std::string T;  // scratch

static bool near(Pixel p, int r, int g, int b, int tol) {
    return abs(redOf(p) - r) <= tol && abs(greenOf(p) - g) <= tol && abs(blueOf(p) - b) <= tol;
}
static Image load(const char* n, int side = 2048) {
    Image im;
    DecodeError e = decodeFile(S + "/" + n, side, im);
    if (e != DecodeError::None) printf("  %s: %s\n", n, describe(e));
    CHECK(e == DecodeError::None);
    return im;
}
static void corners(const Image& im, int tol, const char* n) {
    bool ok = !im.empty() && near(im.row(im.h / 20)[im.w / 30], 255, 0, 0, tol) &&
              near(im.row(im.h / 20)[im.w - 1 - im.w / 30], 0, 255, 0, tol) &&
              near(im.row(im.h - 1 - im.h / 20)[im.w / 30], 0, 0, 255, tol) &&
              near(im.row(im.h / 2)[im.w / 2], 250, 220, 90, tol);
    if (!ok) printf("  corners wrong in %s\n", n);
    CHECK(ok);
}

// The most memory, in MB, that is in use while several threads read a picture.
[[maybe_unused]] static double mostMemory(const char* name, int threads) {
    const auto now = [] {
        long all = 0, used = 0;
        std::ifstream("/proc/self/statm") >> all >> used;
        return double(used) * double(sysconf(_SC_PAGESIZE)) / 1e6;
    };
    struct Side { const char* name; std::atomic<int> left, failed{0}; } side{name, {threads}};
    const auto read = [](void* p) -> void* {
        Side& s = *static_cast<Side*>(p);
        Image im;
        s.failed += decodeFile(S + "/" + s.name, 512, im) != DecodeError::None || im.w != 512;
        s.left--;
        return nullptr;
    };
    const double before = now();
    double most = 0;
    std::vector<pthread_t> all(static_cast<size_t>(threads));
    for (pthread_t& t : all) pthread_create(&t, nullptr, read, &side);
    for (; side.left; usleep(300)) most = std::max(most, now() - before);
    for (pthread_t& t : all) pthread_join(t, nullptr);
    CHECK(side.failed == 0);
    return most;
}

static void decoding() {
    for (const char* n : {"photo.jpg", "progressive.jpg", "photo.png", "photo.bmp", "photo.webp", "mislabelled.jpg"}) {
        Image im = load(n);
        CHECK(im.w == 1200 && im.h == 800 && im.opaque);
        corners(im, 12, n);
    }
    corners(load("cmyk.jpg"), 30, "cmyk.jpg");
    corners(load("palette.png"), 40, "palette.png");
    CHECK(load("gray.jpg").w == 1200);
    for (int o = 1; o <= 8; o++) {
        std::string n = "exif" + std::to_string(o) + ".jpg";
        Image im = load(n.c_str());
        CHECK(im.w == 1200 && im.h == 800);
        corners(im, 12, n.c_str());
    }
    for (const char* n : {"alpha.png", "alpha.webp"}) {
        Image im = load(n);
        CHECK(!im.opaque && alphaOf(im.px[0]) == 0 && alphaOf(im.row(400)[600]) == 255);
    }
    for (const char* n : {"anim.webp", "anim.gif"}) corners(load(n), 40, n);
    Image big = load("phone24mp.jpg");
    CHECK(big.w == 2048 && big.h == 1365);
    corners(big, 12, "phone24mp.jpg");
    Image thumb = load("phone24mp.jpg", 300);
    CHECK(thumb.w == 300 && thumb.h == 200);
    CHECK(load("photo.webp", 300).w == 300);
    CHECK(load("huge-lossy.webp", 300).h == 225);  // read piece by piece, so its size does no harm
    CHECK(load("one.png").w == 1);
    CHECK(load("strip.png", 300).h >= 1);

    auto fails = [](const char* n, DecodeError want) {
        Image im;
        DecodeError e = decodeFile(S + "/" + n, 2048, im);
        if (e != want) printf("  %s gave %d\n", n, int(e));
        CHECK(e == want);
    };
    fails("cut.jpg", DecodeError::Damaged);
    fails("cut.png", DecodeError::Damaged);
    fails("cut.webp", DecodeError::Damaged);
    fails("text.jpg", DecodeError::NotAnImage);
    {  // A small file can claim a huge canvas.
        std::ifstream in(S + "/anim.webp", std::ios::binary);
        std::string w((std::istreambuf_iterator<char>(in)), {});
        CHECK(w.compare(12, 4, "VP8X") == 0);
        for (size_t at : {24, 27}) { w[at] = char(8999 & 255); w[at + 1] = char(8999 >> 8); w[at + 2] = 0; }
        Image im;
        CHECK(decodeMemory(reinterpret_cast<const uint8_t*>(w.data()), w.size(), 300, im) == DecodeError::TooLarge);
    }
    fails("huge-lossless.webp", DecodeError::TooLarge);
#if !__has_feature(address_sanitizer)  // which holds on to memory that was given back
    // Large pictures that have to be in memory whole are read one after another.
    for (const char* n : {"big-progressive.jpg", "big-lossless.webp"}) {
        const double one = mostMemory(n, 1), four = mostMemory(n, 4);
        printf("decoding: %s takes %.0f MB, four at once %.0f MB\n", n, one, four);
        CHECK(one > 60 && four < one * 2);
    }
#endif
    fails("empty.jpg", DecodeError::NotAnImage);
    fails("gone.jpg", DecodeError::CannotRead);
    {  // Too large a file is told apart from one that can't be read.
        std::vector<uint8_t> f;
        bool tooLarge = false;
        CHECK(!readFile(S + "/photo.jpg", f, 1000, &tooLarge) && tooLarge);
        tooLarge = false;
        CHECK(!readFile(S + "/gone.jpg", f, 1000, &tooLarge) && !tooLarge && !readFile(S, f, 1 << 20, &tooLarge) && !tooLarge);
    }
    Image im;
    CHECK(decodeFile(S + "/bomb.png", 2048, im) != DecodeError::None);
    decodeFile(S + "/half.jpg", 2048, im);  // may show the top half; must not crash

    // Random damage must never crash the decoders.
    for (const char* n : {"photo.jpg", "progressive.jpg", "exif6.jpg", "alpha.webp", "photo.webp", "anim.gif", "anim.webp", "palette.png", "photo.bmp"}) {
        std::vector<uint8_t> f;
        CHECK(readFile(S + "/" + n, f, 1 << 24));
        srand(7);
        for (int i = 0; i < 40; i++) {
            auto g = f;
            for (int k = 0; k < 12; k++) g[size_t(rand()) % (k < 6 ? std::min<size_t>(g.size(), 600) : g.size())] = uint8_t(rand());
            Image o;
            decodeMemory(g.data(), g.size(), 256, o);
        }
    }
}

static void editing() {
    Image im = load("photo.png");
    Mips m = buildMips(im);
    Edit e;
    clampView(m, e);
    CHECK_NEAR(minZoom(m), 800.0 / 1200, 1e-9);

    // Default crop: the middle 800 x 800.
    Image a = renderAvatar(m, e, 440);
    CHECK(a.w == 440 && a.opaque);
    CHECK(near(a.row(220)[220], 250, 220, 90, 3));
    Pixel want = im.row(400)[210];
    CHECK(near(a.row(220)[5], redOf(want), greenOf(want), blueOf(want), 6));

    // Pan all the way left shows the red corner, and never leaves the picture.
    pan(m, e, -50, 0);
    CHECK_NEAR(e.cx, 400.0 / 1200, 1e-9);
    CHECK(near(renderAvatar(m, e, 128).row(5)[5], 255, 0, 0, 3));

    // Four right turns are a full circle, also when mirrored; left undoes right.
    for (bool mirrored : {false, true}) {
        Edit s;
        s.zoom = 2; s.cx = 0.3; s.cy = 0.6;
        if (mirrored) flip(s);
        Edit t = s;
        for (int i = 0; i < 4; i++) turnRight(m, t);
        CHECK(t.turns == s.turns);
        CHECK_NEAR(t.cx, s.cx, 1e-9);
        CHECK_NEAR(t.cy, s.cy, 1e-9);
        turnRight(m, t); turnLeft(m, t);
        CHECK(t.turns == s.turns);
        CHECK_NEAR(t.cx, s.cx, 1e-9);
        // What is on screen really turns clockwise: top left goes to top right.
        Edit w;
        w.zoom = minZoom(m);
        if (mirrored) flip(w);
        Image before = renderAvatar(m, w, 120);
        turnRight(m, w);
        Image after = renderAvatar(m, w, 120);
        int bad = 0;
        for (int y = 2; y < 118; y++)
            for (int x = 2; x < 118; x++) {
                Pixel p = before.row(y)[x], q = after.row(x)[119 - y];
                if (alphaOf(p) == 255 && alphaOf(q) == 255 && !near(q, redOf(p), greenOf(p), blueOf(p), 24)) bad++;
            }
        CHECK(bad < 120);
    }

    // Zoomed out: nothing beside the picture, or the chosen backdrop.
    Edit z;
    zoomBy(m, z, 0.0001);
    CHECK_NEAR(z.zoom, minZoom(m), 1e-9);
    Image fit = renderAvatar(m, z, 128);
    CHECK(alphaOf(fit.row(2)[64]) == 0 && alphaOf(fit.row(64)[64]) == 255);
    z.backdrop = 1;
    CHECK(renderAvatar(m, z, 128).row(2)[64] == 0xFFFFFFFF);
    zoomBy(m, z, 1e9);
    CHECK_NEAR(z.zoom, kMaxZoom, 1e-9);

    // Shapes.
    Edit c;
    c.shape = Shape::Circle;
    Image ci = renderAvatar(m, c, 260);
    CHECK(!ci.opaque && alphaOf(ci.row(3)[3]) == 0 && alphaOf(ci.row(130)[1]) > 200 && alphaOf(ci.row(130)[130]) == 255);
    int64_t area = 0;
    for (Pixel p : ci.px) area += alphaOf(p);
    CHECK_NEAR(double(area) / 255 / (260 * 260), M_PI / 4, 0.003);
    c.shape = Shape::Rounded;
    CHECK(alphaOf(renderAvatar(m, c, 128).row(1)[1]) == 0);

    // Colour.
    Edit g;
    g.blackWhite = true;
    for (Pixel p : renderAvatar(m, g, 64).px) CHECK(abs(redOf(p) - blueOf(p)) <= 1 && abs(redOf(p) - greenOf(p)) <= 1);
    Edit br;
    br.brightness = 100;
    CHECK(redOf(renderAvatar(m, br, 64).row(32)[10]) > redOf(renderAvatar(m, Edit(), 64).row(32)[10]) + 60);
    br.brightness = 0; br.contrast = -100;
    CHECK(near(renderAvatar(m, br, 64).row(32)[32], 128, 128, 128, 40));

    // The editor view agrees with the result.
    Edit v;
    v.zoom = 1.7; v.cx = 0.4; v.contrast = 30; v.turns = 1;
    clampView(m, v);
    std::vector<Pixel> view(440 * 440);
    renderEditing(m, v, 440, {0, 0, 440, 200}, view.data(), 440);
    renderEditing(m, v, 440, {0, 200, 440, 240}, view.data() + 200 * 440, 440);
    Image fin = renderAvatar(m, v, 440);
    double diff = 0;
    for (size_t i = 0; i < view.size(); i++) diff += abs(greenOf(view[i]) - greenOf(fin.px[i]));
    CHECK(diff / double(view.size()) < 1.5);

    for (const char* n : {"one.png", "strip.png"}) {
        Mips t = buildMips(load(n));
        Edit q;
        clampView(t, q);
        zoomBy(t, q, 0.5); pan(t, q, 1, 1); turnRight(t, q); zoomBy(t, q, 99);
        CHECK(renderAvatar(t, q, 440).w == 440);
    }
}

static void textures() {
    Mips m = buildMips(load("alpha.png"));
    Edit e;
    e.shape = Shape::Circle;
    for (int s : {64, 128, 260, 440}) {
        Image im = renderAvatar(m, e, s), back;
        auto f = encodeDds(im);
        CHECK(f.size() == size_t(128 + s * s));
        CHECK(decodeDds(f, back) && back.w == s && back.h == s);
        double d = 0; int n = 0;
        for (size_t i = 0; i < im.px.size(); i++) {
            CHECK(abs(alphaOf(im.px[i]) - alphaOf(back.px[i])) < 40);
            if (alphaOf(im.px[i]) == 255) { d += abs(redOf(im.px[i]) - redOf(back.px[i])); n++; }
        }
        CHECK(d / n < 5);
        std::ofstream(T + "/out" + std::to_string(s) + ".dds", std::ios::binary).write(reinterpret_cast<char*>(f.data()), long(f.size()));
        auto p = encodePng(im);
        std::ofstream(T + "/out" + std::to_string(s) + ".png", std::ios::binary).write(reinterpret_cast<char*>(p.data()), long(p.size()));
        Image q;
        CHECK(decodeMemory(p.data(), p.size(), 2048, q) == DecodeError::None && q.px == im.px);
    }
    Image x;
    CHECK(!decodeDds({}, x));
    CHECK(!decodeDds(std::vector<uint8_t>(200, 'D'), x));
}

static void put(const std::string& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
static std::string get(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
static bool has(const std::string& p) { return access(p.c_str(), F_OK) == 0; }

static void storing() {
    std::string r = T + "/ps4";
    StorePaths sp{r + "/profile", r + "/home", r + "/backup"};
    for (const char* d : {"/profile/0x10000000", "/profile/0x1000000A", "/profile/0xDEADBEEF", "/profile/junk", "/home/10000000", "/home/1000000a", "/home/10000003"})
        CHECK(makeFolders(r + d));
    put(r + "/home/10000000/username.dat", std::string("Player One\0\0\0\0", 14));
    std::string dir = r + "/profile/0x10000000";
    put(dir + "/online.json", "{\"firstName\":\"x\"}");
    put(dir + "/version.json", "{\"v\":1}");
    put(dir + "/avatar440.dds", "ORIGINAL");
    put(dir + "/avatar.png", "UNRELATED");

    Store st(sp);
    auto ps = st.profiles();
    CHECK(ps.size() == 3);  // 0xDEADBEEF has no account any more
    CHECK(ps[0].id == 0x10000000 && ps[0].name == "Player One" && !ps[0].canRestore);
    CHECK(ps[1].folder == r + "/profile/0x10000003" && ps[1].name == "Profile 0x10000003");
    CHECK(ps[2].id == 0x1000000A && ps[2].folder == r + "/profile/0x1000000A");
    CHECK(st.restore(ps[0]) == StoreError::NoBackup);

    Mips m = buildMips(load("photo.jpg"));
    Edit e;
    // Any write failing leaves the profile exactly as it was.
    for (int n = 0; n < 13; n++) {
        st.failWriteAfter = n;
        CHECK(st.apply(ps[0], m, e) != StoreError::None);
        CHECK(get(dir + "/avatar440.dds") == "ORIGINAL" && !has(dir + "/avatar64.dds") && !has(dir + "/avatar64.dds.new") && !has(dir + "/avatar440.png.new"));
    }
    st.failWriteAfter = -1;
    CHECK(st.apply(ps[0], m, e) == StoreError::None);
    for (const char* n : {"avatar64.dds", "avatar128.dds", "avatar260.dds", "avatar440.dds", "avatar440.png", "picture64.dds", "picture128.dds", "picture260.dds", "picture440.dds", "picture.png"})
        CHECK(has(dir + "/" + n) && !has(dir + "/" + n + ".new"));
    CHECK(get(dir + "/online.json") == "{\"firstName\":\"x\"}" && get(dir + "/version.json") == "{\"v\":1}" && get(dir + "/avatar.png") == "UNRELATED");
    Image cur;
    CHECK(st.currentAvatar(ps[0], cur) && cur.w == 440);
    CHECK(st.profiles()[0].canRestore);

    // More changes, including failed ones, keep the first original.
    std::string first = get(dir + "/avatar440.dds");
    e.mirror = true;
    for (int n = 0; n < 11; n++) {  // one note and ten files
        st.failWriteAfter = n;
        CHECK(st.apply(ps[0], m, e) != StoreError::None);
        CHECK(get(dir + "/avatar440.dds") == first);
    }
    st.failWriteAfter = -1;
    CHECK(st.apply(ps[0], m, e) == StoreError::None && get(dir + "/avatar440.dds") != first);
    CHECK(st.restore(ps[0]) == StoreError::None);
    CHECK(get(dir + "/avatar440.dds") == "ORIGINAL" && !has(dir + "/avatar64.dds") && !has(dir + "/picture.png"));

    // If the console changes the avatar itself, that one becomes the original.
    CHECK(st.apply(ps[0], m, e) == StoreError::None);
    put(dir + "/avatar440.dds", "FROM PSN");
    CHECK(st.apply(ps[0], m, Edit()) == StoreError::None);
    CHECK(st.restore(ps[0]) == StoreError::None && get(dir + "/avatar440.dds") == "FROM PSN");

    // Power lost half way through the first change: some files are ours, the
    // rest still the original's. The next change must not take ours for it.
    const char* const both[] = {"avatar64.dds", "avatar440.dds"};
    for (const char* n : both) put(dir + "/" + n, std::string("FIRST ") + n);
    CHECK(st.apply(ps[0], m, e) == StoreError::None);
    put(dir + "/avatar440.dds", "FIRST avatar440.dds");
    CHECK(st.apply(ps[0], m, Edit()) == StoreError::None);
    CHECK(st.apply(ps[0], m, e) == StoreError::None && st.restore(ps[0]) == StoreError::None);
    for (const char* n : both) CHECK(get(dir + "/" + n) == std::string("FIRST ") + n);
    // The same, with a failure at every point of the change after it.
    for (int k = 0; k < 16; k++) {
        CHECK(st.apply(ps[0], m, e) == StoreError::None);
        put(dir + "/avatar440.dds", "FIRST avatar440.dds");
        st.failWriteAfter = k;
        st.apply(ps[0], m, Edit());
        st.failWriteAfter = -1;
        CHECK(st.apply(ps[0], m, e) == StoreError::None && st.restore(ps[0]) == StoreError::None);
        for (const char* n : both) CHECK(get(dir + "/" + n) == std::string("FIRST ") + n);
    }
    // Files that went missing don't make the original worthless.
    for (int all = 0; all < 2; all++) {
        CHECK(st.apply(ps[0], m, e) == StoreError::None);
        for (const char* n : {"avatar440.dds", "avatar64.dds", "avatar128.dds", "avatar260.dds", "avatar440.png", "picture64.dds", "picture128.dds", "picture260.dds", "picture440.dds", "picture.png"}) {
            unlink((dir + "/" + n).c_str());
            if (!all) break;
        }
        CHECK(st.apply(ps[0], m, Edit()) == StoreError::None && st.restore(ps[0]) == StoreError::None);
        for (const char* n : both) CHECK(get(dir + "/" + n) == std::string("FIRST ") + n);
    }
    // Nor does it when the console empties a profile that has its original back.
    CHECK(st.apply(ps[0], m, e) == StoreError::None && st.restore(ps[0]) == StoreError::None);
    for (const char* n : both) unlink((dir + "/" + n).c_str());
    CHECK(st.apply(ps[0], m, e) == StoreError::None && st.restore(ps[0]) == StoreError::None);
    for (const char* n : both) CHECK(get(dir + "/" + n) == std::string("FIRST ") + n);
    // Power lost while a new backup was taking the old one's place. Whatever
    // comes next finds the old one.
    for (int next = 0; next < 3; next++) {
        CHECK(st.apply(ps[0], m, e) == StoreError::None);
        CHECK(rename((r + "/backup/0x10000000").c_str(), (r + "/backup/0x10000000.old").c_str()) == 0);
        if (next == 0) CHECK(st.apply(ps[0], m, Edit()) == StoreError::None);
        if (next == 1) CHECK(st.profiles()[0].canRestore);
        CHECK(st.restore(ps[0]) == StoreError::None);
        for (const char* n : both) CHECK(get(dir + "/" + n) == std::string("FIRST ") + n);
    }
    // Test versions up to 1.05 noted only avatar440.dds, in 8 or 16 bytes.
    CHECK(st.apply(ps[0], m, e) == StoreError::None);
    uint64_t h = 1469598103934665603ull;
    for (char c : get(dir + "/avatar440.dds")) h = (h ^ uint8_t(c)) * 1099511628211ull;
    put(r + "/backup/0x10000000/applied", std::string(reinterpret_cast<char*>(&h), 8));
    CHECK(st.apply(ps[0], m, Edit()) == StoreError::None && st.restore(ps[0]) == StoreError::None);
    for (const char* n : both) CHECK(get(dir + "/" + n) == std::string("FIRST ") + n);

    // A profile that never had an avatar folder.
    CHECK(!st.currentAvatar(ps[1], cur));
    CHECK(st.apply(ps[1], m, e) == StoreError::None && has(ps[1].folder + "/avatar440.dds"));
    CHECK(st.restore(ps[1]) == StoreError::None && !has(ps[1].folder + "/avatar440.dds"));
    // The original comes back even if the console has removed the folder.
    CHECK(st.apply(ps[0], m, e) == StoreError::None && system(("rm -r '" + dir + "'").c_str()) == 0);
    CHECK(st.restore(ps[0]) == StoreError::None);
    for (const char* n : both) CHECK(get(dir + "/" + n) == std::string("FIRST ") + n);
}

static void listing() {
    std::string r = T + "/src";
    Places pl{r + "/inbox", r + "/mnt/usb", r + "/mnt", r + "/data", r + "/shots"};
    for (const char* d : {"/inbox/backup", "/inbox/Trip", "/mnt/usb0", "/mnt/usb1/pics", "/data"}) makeFolders(r + d);
    Lister l(pl);
    auto old = [&](const std::string& p) { utimbuf t{time(nullptr) - 100, time(nullptr) - 100}; utime(p.c_str(), &t); };
    for (const char* n : {"img10.jpg", "img2.JPG", "._img2.jpg", "notes.txt", "cat.webp"}) { put(r + "/mnt/usb1/pics/" + n, "x"); old(r + "/mnt/usb1/pics/" + n); }

    auto top = l.list(Source::Usb, "");
    CHECK(top.entries.size() == 1 && top.entries[0].name == "USB drive 2");
    auto pics = l.list(Source::Usb, r + "/mnt/usb1/pics");
    CHECK(pics.entries.size() == 3 && pics.entries[0].name == "cat.webp" && pics.entries[1].name == "img2.JPG" && pics.entries[2].name == "img10.jpg");
    // Outside the inbox nothing is asked about the single files.
    for (const Entry& e : pics.entries) CHECK(!e.arriving && !e.folder && !e.size && !e.modified);
    makeFolders(r + "/mnt/usb1/pics/Beach");
    symlink("img2.JPG", (r + "/mnt/usb1/pics/linked.jpg").c_str());  // a kind the folder doesn't name: looked up
    pics = l.list(Source::Usb, r + "/mnt/usb1/pics");
    CHECK(pics.entries.size() == 5 && pics.entries[0].folder && pics.entries[0].name == "Beach" && pics.entries[4].name == "linked.jpg");
    // Whether a folder's drive is still there, and how many there are.
    CHECK(l.drivesFor(r + "/mnt/usb1/pics").readable && l.drivesFor(r + "/mnt/usb1/pics").drives == 1);
    CHECK(!l.drivesFor(r + "/mnt/usb0/pics").readable && !l.drivesFor(r + "/mnt/usb5").readable);
    CHECK(!l.list(Source::Usb, r + "/mnt/usb5").readable);  // unplugged
    CHECK(!l.list(Source::Usb, r + "/mnt/usb0").readable);  // unplugged, but the console keeps the empty folder
    CHECK(l.list(Source::Usb, r + "/mnt/usb1").readable);
    CHECK(l.list(Source::Internal, "").entries.size() == 1);

    // An upload in progress.
    CHECK(l.list(Source::Inbox, "").entries.size() == 1);  // "backup" is hidden, "Trip" is not
    put(r + "/inbox/Trip/dog.png", "four");
    CHECK(l.list(Source::Inbox, r + "/inbox/Trip").entries.at(0).size == 4 && l.list(Source::Inbox, r + "/inbox/Trip").entries.at(0).modified > 0);
    std::string up = r + "/inbox/new.jpg";
    put(up, "");
    CHECK(l.list(Source::Inbox, "").entries.at(1).arriving);
    put(up, "part");
    CHECK(l.list(Source::Inbox, "").entries.at(1).arriving);
    put(up, "part and more");
    CHECK(l.list(Source::Inbox, "").entries.at(1).arriving);
    CHECK(!l.list(Source::Inbox, "").entries.at(1).arriving);  // came to rest
}

// The PS4 menus can't be tested here, but the toolchain's own .NET program can.
static void naming() {
    std::ifstream f("toolchain/bin/linux/PkgTool.Core", std::ios::binary);
    std::string all((std::istreambuf_iterator<char>(f)), {});
    size_t at = all.find("PkgWriter");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    size_t from = at > (1u << 20) ? at - (1u << 20) : 0;
    std::vector<uint8_t> part(all.begin() + long(from), all.begin() + long(std::min(all.size(), from + (3u << 20))));
    std::string out;
    listMenuNames(part.data(), part.size(), {"pkgwriter", "passcode"}, out);
    std::ofstream(T + "/names.txt") << out;
    CHECK(out.find("  LibOrbisPkg.PKG.PkgWriter\n") != std::string::npos);
    CHECK(out.find("    .ctor(1)\n") != std::string::npos);
    CHECK(out.find("Text in this code") != std::string::npos);
    // Damage anywhere must be harmless.
    srand(5);
    size_t code = 0;
    while (memcmp(part.data() + code, "BSJB", 4)) code++;
    std::vector<uint8_t> small(part.begin() + long(code), part.begin() + long(std::min(part.size(), code + (300u << 10))));
    for (int i = 0; i < 300; i++) {
        std::vector<uint8_t> bad(small.begin(), small.begin() + 64 + rand() % long(small.size() - 64));
        for (int k = 0; k < 40; k++) bad[size_t(rand()) % std::min<size_t>(bad.size(), k & 1 ? 400 : bad.size())] = uint8_t(rand());
        memcpy(bad.data(), "BSJB", 4);
        std::string o;
        listMenuNames(bad.data(), bad.size(), {"pkg"}, o);
        CHECK(o.size() < (3u << 20));
    }
}

int main(int argc, char** argv) {  // samples, scratch, suite
    if (argc < 4) return 2;
    S = argv[1];
    T = argv[2];
    std::string suite = argv[3];
    if (suite == "decoding") decoding();
    else if (suite == "editing") editing();
    else if (suite == "textures") textures();
    else if (suite == "storing") storing();
    else if (suite == "listing") listing();
    else if (suite == "naming") naming();
    else return 2;
    printf("%s: %d checks, %d failed\n", argv[3], g_checks, g_failed);
    return g_failed ? 1 : 0;
}
