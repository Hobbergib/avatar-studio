// Searching Wallhaven, with a stand-in for its servers.
#include <iterator>
#include "rig.h"

int g_failed = 0, g_checks = 0;
using Screen = App::Screen;
using Sheet = App::Sheet;

struct Internet {
    std::string samples;
    std::atomic<int> mode{0};  // 1: no network, 2: it refuses, 3: pictures come in slowly
    Mutex mutex;
    std::vector<std::string> asked;

    int count(const std::string& part) {
        Lock l(mutex);
        int n = 0;
        for (auto& a : asked) n += a.find(part) != std::string::npos;
        return n;
    }
    static Reply text(const std::string& s) {
        Reply r;
        r.status = 200;
        r.body.assign(s.begin(), s.end());
        return r;
    }
    Reply file(const std::string& name) {
        std::ifstream f(samples + "/" + name, std::ios::binary);
        return text(std::string((std::istreambuf_iterator<char>(f)), {}));
    }
    Reply get(const Request& q) {
        { Lock l(mutex); asked.push_back(q.url); }
        Reply bad;
        if (mode == 1) { bad.problem = "This PS4 isn't connected to the internet."; return bad; }
        const std::string& u = q.url;
        const auto has = [&](const char* s) { return u.find(s) != std::string::npos; };
        if (has("wallhaven.cc/api")) {
            if (mode == 2) { bad.status = 429; return bad; }
            if (has("q=nothing")) return text("{\"data\":[],\"meta\":{\"last_page\":1}}");
            const int page = has("page=2") ? 2 : 1, n = page == 1 ? 24 : 6;
            std::string s = "{\"data\":[";
            for (int i = 0; i < n; i++) {
                const std::string id = std::to_string(page * 100 + i);
                s += (i ? "," : "") + std::string("{\"id\":\"") + id + "\",\"purity\":\"sfw\",\"dimension_x\":1920,\"dimension_y\":1080,\"file_size\":1363876,\"path\":\"https://w.wallhaven.cc/full/" + id +
                     ".jpg\",\"thumbs\":{\"large\":\"https://th.wallhaven.cc/lg/" + id + ".jpg\"}}";
            }
            return text(s + "],\"meta\":{\"last_page\":2}}");
        }
        if (mode == 3 && !has("/lg/")) {
            for (int i = 0; i < 100 && !(q.stop && *q.stop); i++) { if (q.percent) *q.percent = i; usleep(20000); }
            if (q.stop && *q.stop) { bad.problem = "Stopped."; return bad; }
        }
        if (has("/lg/105.jpg")) { bad.status = 404; return bad; }
        return file(has("/lg/") ? "photo.webp" : "photo.jpg");
    }
};

// Types on the on-screen keyboard, one key press at a time.
struct Typist {
    Rig& r;
    int row = 1, col = 0;
    void type(const std::string& s) {
        static const char* const rows[4] = {"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm-&."};
        for (char c : s) {
            if (c == ' ') { r.press(kTriangle, false); continue; }
            for (int y = 0; y < 4; y++)
                if (const char* at = strchr(rows[y], c)) {
                    for (; row < y; row++) r.press(kDown, false);
                    for (; row > y; row--) r.press(kUp, false);
                    for (; col < at - rows[y]; col++) r.press(kRight, false);
                    for (; col > at - rows[y]; col--) r.press(kLeft, false);
                }
            r.press(kCross, false);
        }
        r.settle(10);
    }
};

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    Services s = testServices(argv[2]);
    Internet net;
    net.samples = argv[1];
    s.fetch = [&](const Request& q) { return net.get(q); };
    Rig r;
    r.shots = argv[3];
    r.app.reset(new App(s, r.fonts, r.pool));
    r.settle();
    for (int i = 0; i < 3; i++) r.press(kR1);
    r.shot("50-wallhaven");
    CHECK(net.asked.empty());  // nothing goes out before the person asks for something
    r.press(kCross);
    CHECK(r.app->sheet() == Sheet::Keyboard);
    r.shot("51-keyboard-empty");
    Typist{r}.type("red cats");
    CHECK(r.app->typed() == "red cats");
    r.shot("51-keyboard");
    r.press(kSquare);
    CHECK(r.app->typed() == "red cat");
    r.press(kOptions);
    CHECK(r.app->sheet() == Sheet::None && r.app->entries().size() == 24);
    CHECK(net.count("q=red%20cat&page=1") == 1 && net.count("page=2") == 0);
    r.press(kRight);
    r.settle(60);
    r.shot("52-results");
    CHECK(net.count("/lg/") >= 18 && net.count("/full/") == 0);  // looking takes the small copies only
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit && net.count("/full/101.jpg") == 1);
    r.press(kCircle);
    CHECK(r.app->screen() == Screen::Browse && r.app->selected() == 1);
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit && net.count("/full/") == 1);  // it is still open
    r.press(kCircle);

    // Further down there are more.
    for (int i = 0; i < 3; i++) r.press(kDown);
    CHECK(r.app->entries().size() == 30 && net.count("page=2") == 1);
    for (int i = 0; i < 4; i++) r.press(kDown);
    CHECK(r.app->entries().size() == 30 && r.app->selected() == 25);
    r.shot("53-results-end");
    const size_t before = net.asked.size();
    for (int i = 0; i < 6; i++) r.press(kUp);
    for (int i = 0; i < 6; i++) r.press(kDown);
    CHECK(net.asked.size() == before);  // looking back and forth isn't downloaded again
    // The tab keeps its results while the person looks elsewhere.
    r.press(kL1); r.press(kR1);
    CHECK(r.app->entries().size() == 30 && r.app->selected() == 25);

    // Nothing found.
    const auto search = [&](const std::string& words) {
        r.press(r.app->entries().empty() ? kCross : kSquare);
        CHECK(r.app->sheet() == Sheet::Keyboard);
        for (int i = 0; i < 20 && !r.app->typed().empty(); i++) r.press(kSquare, false);
        Typist{r}.type(words);
        r.press(kOptions);
    };
    const int asked = net.count("/api/");
    search("nothing");
    CHECK(r.app->entries().empty() && net.count("/api/") == asked + 1);
    r.shot("57-nothing-found");
    // No network, and a service that refuses.
    net.mode = 1;
    search("dogs");
    CHECK(r.app->entries().empty());
    r.shot("58-no-network");
    net.mode = 2;
    search("birds");
    CHECK(r.app->entries().empty());
    r.shot("59-refused");
    net.mode = 0;
    r.press(kCross);
    r.press(kOptions);  // the same words again
    CHECK(r.app->entries().size() == 24);

    // A slow picture can be called off.
    net.mode = 3;
    search("trains");
    CHECK(r.app->entries().size() == 24);
    for (int i = 0; i < 3; i++) r.press(kRight, false);
    Pad p; p.held = kCross;
    r.step(p);
    for (int i = 0; i < 40; i++) { r.step(); usleep(10000); }
    CHECK(r.app->screen() == Screen::Browse && !r.app->idle());
    r.shot("60-downloading");
    r.press(kCircle);
    CHECK(r.app->screen() == Screen::Browse && r.app->idle());
    net.mode = 0;
    r.press(kCross);
    CHECK(r.app->screen() == Screen::Edit);

    // Buttons at random.
    srand(7);
    for (int i = 0; i < 3000; i++) {
        Pad q;
        q.held = rand() % 3 ? 1u << (rand() % 13) : 0;
        if (i % 400 == 0) net.mode = rand() % 3;
        r.step(q);
        if (i % 30 == 0) usleep(2000);
    }
    net.mode = 0;
    r.settle();
    r.app.reset();
    for (const std::string& u : net.asked) if (u.find("https://wallhaven.cc/") && u.find("https://w.wallhaven.cc/") && u.find("https://th.wallhaven.cc/")) { CHECK(!"only Wallhaven"); break; }
    printf("online: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
