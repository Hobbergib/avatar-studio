// Fetching over HTTPS, against tests/web_server.py on this computer.
#include "check.h"
#include "sockets.h"

int g_failed = 0, g_checks = 0;
using namespace av;

struct Local : HostSockets {
    const TestServer& at;
    std::atomic<int> opened{0}, open_{0};
    explicit Local(const TestServer& s) : at(s) {}
    int open(const std::string& host, int p, const std::atomic<bool>*, std::string& problem) override {
        if (p != 443 || host == "nowhere.test") { problem = "No such place."; return -1; }
        opened++;
        const int s = dial("127.0.0.1", host == "mute.test" ? at.mute : host == "old.test" ? at.old : host == "new.test" ? at.modern : at.port, problem);
        if (s >= 0) open_++;
        return s;
    }
    void close(int s) override { open_--; HostSockets::close(s); }
};

static std::string text(const Reply& r) { return std::string(r.body.begin(), r.body.end()); }
static bool isPattern(const std::vector<uint8_t>& b, size_t n) {
    if (b.size() != n) return false;
    for (size_t i = 0; i < n; i++) if (b[i] != uint8_t(i % 251 * 7 % 251)) return false;
    return true;
}
static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    alarm(100);
    const TestServer server(argv[2], argv[1]);
    const std::vector<uint8_t>& roots = server.roots;
    Local net(server);
    // Without random numbers there are no secrets: it doesn't even try.
    net.noRandom = true;
    {
        Web w(net, roots.data(), roots.size());
        Request q;
        q.url = "https://good.test/hello";
        q.limit = 100;
        const Reply r = w.get(q);
        CHECK(r.status == 0 && has(r.problem, "secure connection") && net.opened == 0);
    }
    net.noRandom = false;

    auto web = std::make_unique<Web>(net, roots.data(), roots.size());
    web->patience = 700;
    CHECK(web->trusted() == 1);
    const auto get = [&](const std::string& path, size_t limit = 8 << 20) {
        Request q;
        q.url = path[0] == '/' ? "https://good.test" + path : path;
        q.limit = limit;
        return web->get(q);
    };

    // The list that comes with the app can be read to the end.
    {
        std::ifstream f(argv[3], std::ios::binary);
        const std::string all((std::istreambuf_iterator<char>(f)), {});
        int entries = 0;
        for (size_t at = 0; at + 4 < all.size(); entries++) { uint32_t n; memcpy(&n, &all[at], 4); at += 4 + n; }
        CHECK(entries > 100 && Web(net, reinterpret_cast<const uint8_t*>(all.data()), all.size()).trusted() == entries);
    }

    // The simple case, and what is sent.
    {
        Request q;
        q.url = "https://good.test/hello";
        q.limit = 100;
        q.percent = std::make_shared<std::atomic<int>>(-1);
        const Reply r = web->get(q);
        CHECK(r.status == 200 && text(r) == "hello" && r.problem.empty() && *q.percent == 100);
    }
    const std::string sent = text(get("/head"));
    CHECK(sent.find("GET /head HTTP/1.1\r\nHost: good.test\r\n") == 0 && has(sent, "User-Agent: PictureSearch/1.0"));
    CHECK(has(text(get("https://good.test/he llo\r\nX: 1?a=\xC3\xA9#part")), "?"));  // nothing slips into the header
    CHECK(get("/missing").status == 404 && text(get("/missing")) == "nothing here");
    CHECK(text(get("/early")) == "after hints");

    // One connection does for many requests, unless the server closes it.
    const std::string first = text(get("/connection"));
    CHECK(text(get("/connection")) == first && text(get("/missing")) == "nothing here" && text(get("/connection")) == first);
    CHECK(text(get("/close")) == first);
    const std::string second = text(get("/connection"));
    CHECK(second != first);
    CHECK(text(get("/hangup")) == second);
    CHECK(text(get("/hello")) == "hello");  // it noticed only when asking again

    // Bodies of every kind.
    CHECK(isPattern(get("/chunked").body, 300000));
    CHECK(text(get("/hello")) == "hello");  // the connection is still in step
    CHECK(isPattern(get("/big").body, 3000000));
    CHECK(isPattern(get("/until-the-end").body, 50000));
    for (const char* p : {"/big", "/chunked-long", "/until-the-end"}) {
        const Reply r = get(p, 40000);
        CHECK(r.status == 0 && r.body.empty() && has(r.problem, "too large"));
    }

    // Moved elsewhere.
    CHECK(text(get("/redirect")) == "hello");
    CHECK(has(text(get("/away")), "GET /head HTTP/1.1\r\nHost: other.test\r\n"));
    CHECK(get("/sideways/a").status == 404);  // asked for /sideways/b
    CHECK(get("/loop").status == 0 && !get("/loop").problem.empty());

    // Older and newer servers.
    CHECK(text(get("https://old.test/version")) == "TLSv1.2" && text(get("https://new.test/version")) == "TLSv1.3");

    // Trouble.
    const auto fails = [&](const std::string& url, const char* why) {
        const double t = nowMs();
        const Reply r = get(url);
        const bool ok = r.status == 0 && r.body.empty() && has(r.problem, why) && nowMs() - t < 4000;
        if (!ok) printf("%s: %d \"%s\", %.0f ms\n", url.c_str(), r.status, r.problem.c_str(), nowMs() - t);
        return ok;
    };
    CHECK(fails("/silent", "isn't answering"));
    CHECK(fails("https://mute.test/hello", "isn't answering"));
    CHECK(fails("/drop", "interrupted"));
    CHECK(text(get("/hello")) == "hello");
    CHECK(fails("/nonsense", "good.test"));
    CHECK(fails("/flood", "good.test"));
    CHECK(fails("/bad-chunk", "good.test"));
    CHECK(fails("/bad-length", ""));
    CHECK(fails("https://nowhere.test/", "No such place."));
    CHECK(fails("http://good.test/hello", ""));
    CHECK(fails("ftp://good.test/hello", ""));
    CHECK(fails("https:///hello", ""));
    CHECK(fails("", ""));

    // Servers that aren't who they say they are, and a wrong clock.
    CHECK(fails("https://self.test/hello", "isn't secure"));
    CHECK(fails("https://wrong.test/hello", "isn't secure"));
    for (const int64_t years : {-20, 20}) {
        net.offset = years * 365 * 86400;
        web = std::make_unique<Web>(net, roots.data(), roots.size());
        CHECK(fails("https://good.test/hello", "date and time"));
    }
    net.offset = 0;
    web = std::make_unique<Web>(net, roots.data(), roots.size() - 1);  // damaged list: nobody is trusted
    CHECK(web->trusted() == 0 && fails("https://good.test/hello", "isn't secure"));
    web = std::make_unique<Web>(net, roots.data(), roots.size());
    CHECK(text(get("/hello")) == "hello");

    // Stopped by the person.
    {
        Request q;
        q.url = "https://good.test/slow";
        q.limit = 5000;
        q.stop = std::make_shared<std::atomic<bool>>(false);
        q.percent = std::make_shared<std::atomic<int>>(-1);
        struct Late { std::shared_ptr<std::atomic<bool>> stop; } late{q.stop};
        pthread_t t;
        pthread_create(&t, nullptr, [](void* p) -> void* { usleep(400000); *static_cast<Late*>(p)->stop = true; return nullptr; }, &late);
        const double from = nowMs();
        const Reply r = web->get(q);
        CHECK(r.status == 0 && r.body.empty() && !r.problem.empty() && nowMs() - from < 700);
        CHECK(*q.percent > 0 && *q.percent < 50);
        pthread_join(t, nullptr);
        CHECK(web->get(q).status == 0);  // stopped before it begins
    }
    // A download that breaks off is started again once.
    {
        Reply r = get("/drop-once");
        CHECK(r.status == 0 || text(r) == "second time");
        CHECK(text(get("/drop-once")) == "second time");
    }

    // From several threads at once, and no more connections than needed.
    {
        struct Side { Web* web; std::atomic<int> wrong{0}; } side;
        side.web = web.get();
        const int before = net.opened;
        const auto busy = [](void* p) -> void* {
            Side& s = *static_cast<Side*>(p);
            for (int i = 0; i < 50; i++) {
                Request q;
                q.limit = 8 << 20;
                q.url = i % 5 == 0 ? "https://good.test/chunked" : i % 5 == 1 ? "https://new.test/head" : i % 5 == 2 ? "https://old.test/hello" : "https://good.test/hello";
                const Reply r = s.web->get(q);
                if (r.status != 200 || (i % 5 == 0 ? !isPattern(r.body, 300000) : i % 5 == 1 ? !has(text(r), "Host: new.test") : text(r) != "hello")) s.wrong++;
            }
            return nullptr;
        };
        const double from = nowMs();
        pthread_t t[4];  // as many as the app has
        for (auto& k : t) pthread_create(&k, nullptr, busy, &side);
        for (auto& k : t) pthread_join(k, nullptr);
        CHECK(side.wrong == 0 && net.opened - before <= 12);
        printf("web: 200 requests from 4 threads in %.0f ms over %d connections\n", nowMs() - from, net.opened - before);
    }
    web.reset();
    CHECK(net.open_ == 0);  // nothing is left open
    printf("web: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
