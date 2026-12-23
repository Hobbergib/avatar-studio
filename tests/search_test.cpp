// What Wallhaven is asked, and how its answers are read. The answer in
// tests/answers is made up, in the real format.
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
    const std::string w = searchUrl("red panda", 3);
    CHECK(w.find("https://wallhaven.cc/api/v1/search?") == 0 && w.find("q=red%20panda") != std::string::npos && w.find("page=3") != std::string::npos);
    CHECK(w.find("purity=100") != std::string::npos);  // safe for work only
}

static void answers(const std::string& dir) {
    const std::string whole = load(dir + "/wallhaven.json");
    std::vector<Found> f;
    bool more = false;
    CHECK(readAnswer(whole, 1, f, more));
    CHECK(more && f.size() == 2);  // the "sketchy" one is left out
    if (f.size() == 2) {
        CHECK(f[0].full == "https://w.wallhaven.cc/full/ab/wallhaven-ab12cd.png" && f[0].small == "https://th.wallhaven.cc/lg/ab/ab12cd.jpg");
        CHECK(f[0].id != f[1].id && !f[0].id.empty());
    }
    f.clear();
    CHECK(readAnswer(whole, 4, f, more) && !more);
    // Anything that isn't an answer is refused.
    for (const char* bad : {"", "<html>Just a moment...</html>", "{\"error\":\"no\"}", "[]", "{\"detail\":\"Request was throttled.\"}"}) {
        f.clear();
        CHECK(!readAnswer(bad, 1, f, more) && f.empty() && !more);
    }
    // No results is an answer too.
    CHECK(readAnswer("{\"data\":[],\"meta\":{\"current_page\":1,\"last_page\":1}}", 1, f, more) && f.empty() && !more);
    // Damaged answers must not crash.
    srand(5);
    for (int i = 0; i < 400; i++) {
        std::string s = whole.substr(0, size_t(rand()) % whole.size());
        for (int k = 0; k < 6 && !s.empty(); k++) s[size_t(rand()) % s.size()] = char(rand());
        readAnswer(s, 1, f, more);
        f.clear();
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
