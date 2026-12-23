// What the picture services are asked, and how their answers are read.
// The answers in tests/answers are made up, in the services' real format.
#include <fstream>
#include <iterator>

#include "../src/core/json.h"
#include "../src/core/search.h"
#include "check.h"

int g_failed = 0, g_checks = 0;
using namespace av;

static std::string load(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), {});
}

static void json() {
    Json j;
    CHECK(Json::parse(" { \"a\" : [1, -2.5e2, true, false, null], \"b\":{\"c\":\"x\\\"\\u00e9\\ud83d\\ude00\\/\\n\"} } ", j));
    CHECK(j["a"].items.size() == 5 && j["a"][1].number == -250 && j["a"][2].number == 1 && j["a"][4].kind == Json::Kind::Null);
    CHECK(j["b"]["c"].text == "x\"\xC3\xA9\xF0\x9F\x98\x80/\n");
    CHECK(j["nothing"]["at"]["all"].kind == Json::Kind::Null && j["a"][99].kind == Json::Kind::Null);
    for (const char* bad : {"", "{", "[1,]", "{\"a\"}", "{\"a\":1,}", "\"\\u12\"", "\"open", "tru", "[1] x", "{\"a\":1 \"b\":2}", "nul", "-", "[1 2]", "\"\\x\""}) CHECK(!Json::parse(bad, j));
    CHECK(!Json::parse(std::string(100000, '['), j));  // too deep, and must not crash
    // Cut off anywhere, it is refused, not half read.
    const std::string whole = "{\"a\":[{\"b\":\"\\u00e9\"},2]}";
    CHECK(Json::parse(whole, j));
    for (size_t n = 0; n < whole.size(); n++) CHECK(!Json::parse(whole.substr(0, n), j));
}

static void urls() {
    CHECK(urlEncode("caf\xC3\xA9 & 100%/x-y_z.~") == "caf%C3%A9%20%26%20100%25%2Fx-y_z.~");
    const std::string w = searchUrl(Service::Wallhaven, "red panda", 3);
    CHECK(w.find("https://wallhaven.cc/api/v1/search?") == 0 && w.find("q=red%20panda") != std::string::npos && w.find("page=3") != std::string::npos);
    CHECK(w.find("purity=100") != std::string::npos);  // safe for work only
    const std::string c = searchUrl(Service::Commons, "a b", 2);
    CHECK(c.find("https://commons.wikimedia.org/w/api.php?") == 0 && c.find("a%20b") != std::string::npos && c.find("gsroffset=20") != std::string::npos);
    CHECK(searchUrl(Service::Openverse, "x", 1).find("https://api.openverse.org/v1/images/?") == 0);
    const std::string p = searchUrl(Service::PsnAvatars, "god of war", 1);
    CHECK(p.find("https://psnavatar.com/gallery?") == 0 && p.find("god%20of%20war") != std::string::npos);
    CHECK(p.find("pricePreset=free") != std::string::npos && p.find("pageNumber=0") != std::string::npos);
    for (Service s : {Service::Wallhaven, Service::Commons, Service::Openverse, Service::PsnAvatars}) CHECK(serviceName(s)[0]);
}

static void answers(const std::string& dir) {
    std::vector<Found> f;
    bool more = false;
    CHECK(readAnswer(Service::Wallhaven, load(dir + "/wallhaven.json"), 1, f, more));
    CHECK(more && f.size() == 2);  // the "sketchy" one is left out
    if (f.size() == 2) {
        CHECK(f[0].full == "https://w.wallhaven.cc/full/ab/wallhaven-ab12cd.png" && f[0].small == "https://th.wallhaven.cc/lg/ab/ab12cd.jpg");
        CHECK(f[0].w == 1920 && f[0].h == 1080 && f[0].bytes == 1363876 && f[0].credit == "Wallhaven");
        CHECK(f[0].id != f[1].id && f[0].title.empty());
    }
    f.clear();
    CHECK(readAnswer(Service::Wallhaven, load(dir + "/wallhaven.json"), 4, f, more) && !more);

    f.clear();
    CHECK(readAnswer(Service::Commons, load(dir + "/commons.json"), 1, f, more));
    CHECK(more && f.size() == 3);
    if (f.size() == 3) {
        CHECK(f[0].title == "Cat on a wall (caf\xC3\xA9)");  // best match first
        CHECK(f[0].credit == "Jo & Example, CC BY-SA 4.0, Wikimedia Commons");
        CHECK(f[0].small == "https://upload.wikimedia.org/wikipedia/commons/thumb/a/aa/Cat_on_a_wall.jpg/330px-Cat_on_a_wall.jpg");
        CHECK(f[0].medium == "https://upload.wikimedia.org/wikipedia/commons/thumb/a/aa/Cat_on_a_wall.jpg/960px-Cat_on_a_wall.jpg");
        CHECK(f[0].full == "https://upload.wikimedia.org/wikipedia/commons/a/aa/Cat_on_a_wall.jpg" && f[0].bytes == 2400000);
        // A format the app can't open, or a huge file: a large copy instead.
        CHECK(f[1].full == "https://upload.wikimedia.org/wikipedia/commons/thumb/b/bb/Second_result.tif/lossy-page1-1920px-Second_result.tif.jpg" && f[1].bytes == 0);
        CHECK(f[2].full.find("/960px-Drawing.svg.png") != std::string::npos || f[2].full.find("/1920px-Drawing.svg.png") != std::string::npos);
        CHECK(f[2].credit == "Wikimedia Commons");
    }

    f.clear();
    CHECK(readAnswer(Service::Openverse, load(dir + "/openverse.json"), 1, f, more));
    CHECK(more && f.size() == 1);  // the "mature" one is left out
    if (!f.empty()) {
        CHECK(f[0].title == "Sleepy cat" && f[0].credit == "A. Person, CC BY-SA 2.0, Openverse");
        CHECK(f[0].small == "https://api.openverse.org/v1/images/11111111-2222-3333-4444-555555555555/thumb/" && f[0].full == "https://live.staticflickr.com/1/1_b.jpg");
    }

    f.clear();
    CHECK(readAnswer(Service::PsnAvatars, load(dir + "/psnavatar.html"), 1, f, more));
    CHECK(more && f.size() == 1);  // not the paid one, nor the one from somewhere else
    if (!f.empty()) {
        CHECK(f[0].title == "Example Hero\xE2\x84\xA2 & Friends Avatar");
        CHECK(f[0].full == "https://apollo2.dl.playstation.net/cdn/XX0000/TEST00001_00/one.png" && f[0].small == f[0].full);
        CHECK(f[0].credit == "Free on PlayStation Store, found by psnavatar.com");
    }

    // Anything that isn't an answer is refused.
    for (Service s : {Service::Wallhaven, Service::Commons, Service::Openverse, Service::PsnAvatars})
        for (const char* bad : {"", "<html>Just a moment...</html>", "{\"error\":\"no\"}", "[]", "{\"detail\":\"Request was throttled.\"}"}) {
            f.clear();
            CHECK(!readAnswer(s, bad, 1, f, more) && f.empty());
        }
    // No results is an answer too.
    f.clear();
    CHECK(readAnswer(Service::Wallhaven, "{\"data\":[],\"meta\":{\"current_page\":1,\"last_page\":1}}", 1, f, more) && f.empty() && !more);
    CHECK(readAnswer(Service::Commons, "{\"batchcomplete\":true}", 1, f, more) && f.empty() && !more);
    CHECK(readAnswer(Service::Openverse, "{\"result_count\":0,\"page_count\":0,\"results\":[]}", 1, f, more) && f.empty() && !more);
    CHECK(readAnswer(Service::PsnAvatars, "<html><div id=\"avatar-grid\" class=\"grid\"></div></html>", 1, f, more) && f.empty() && !more);

    // Damaged answers must not crash.
    for (const char* name : {"/wallhaven.json", "/commons.json", "/openverse.json", "/psnavatar.html"}) {
        const std::string whole = load(dir + name);
        srand(5);
        for (int i = 0; i < 400; i++) {
            std::string s = whole.substr(0, size_t(rand()) % whole.size());
            for (int k = 0; k < 6 && !s.empty(); k++) s[size_t(rand()) % s.size()] = char(rand());
            for (int k = 0; k < int(Service::Count); k++) readAnswer(Service(k), s, 1, f, more);
            f.clear();
        }
    }
}

static void memory() {
    int asked = 0;
    const Fetch f = remembering([&](const Request& q) {
        asked++;
        Reply r;
        r.status = q.url == "gone" ? 404 : 200;
        r.body.assign(q.url == "big" ? 700 : 300, uint8_t(q.url[0]));
        return r;
    }, 1000);
    const auto get = [&](const char* u) { Request q; q.url = u; return f(q); };
    CHECK(get("a").body.size() == 300 && get("a").body[0] == 'a' && asked == 1);
    get("b"); get("c"); get("a");  // a was used last, b not for longest
    CHECK(asked == 3);
    get("d");
    get("a"); get("c"); get("d");
    CHECK(asked == 4);
    get("b");
    CHECK(asked == 5);
    get("gone"); get("gone"); get("big"); get("big");  // failures and very large answers aren't kept
    CHECK(asked == 9);
}

int main(int argc, char** argv) {
    memory();
    json();
    urls();
    answers(argc > 1 ? argv[1] : "tests/answers");
    printf("search: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
