#include "web.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/platform.h>
#include <mbedtls/platform_time.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

// The library asks for the time and for random numbers through these.
static av::Sockets* g_sockets;
extern "C" int mbedtls_hardware_poll(void*, unsigned char* out, size_t n, size_t* got) {
    *got = n;
    return g_sockets->random(out, n) ? 0 : MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
}
extern "C" mbedtls_ms_time_t mbedtls_ms_time() { return mbedtls_ms_time_t(g_sockets->millis()); }
static mbedtls_time_t clockNow(mbedtls_time_t* t) {
    const auto now = mbedtls_time_t(g_sockets->clock());
    if (t) *t = now;
    return now;
}

namespace av {
namespace {

constexpr double kIdleFor = 20000;  // servers hang up on quiet connections sooner or later
constexpr size_t kIdleLines = 12, kHeader = 65536;

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}
// A whole number and nothing else; -1 otherwise.
int64_t number(const std::string& s, int base) {
    if (s.empty() || s.size() > 15) return -1;
    char* end = nullptr;
    const int64_t v = isxdigit(static_cast<unsigned char>(s[0])) ? strtoll(s.c_str(), &end, base) : -1;
    return end && !*end ? v : -1;
}

}  // namespace

struct Web::Shared {
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_x509_crt roots;
    mbedtls_ssl_config config;
    int count = 0;
    bool ready;

    Shared(const uint8_t* p, size_t size) {
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&random);
        mbedtls_x509_crt_init(&roots);
        mbedtls_ssl_config_init(&config);
        ready = psa_crypto_init() == PSA_SUCCESS && mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0) == 0;
        for (const uint8_t* end = p + size; end - p > 4;) {
            uint32_t n;
            memcpy(&n, p, 4);
            p += 4;
            if (n > size_t(end - p)) break;
            count += mbedtls_x509_crt_parse_der_nocopy(&roots, p, n) == 0;
            p += n;
        }
        mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
        mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&config, &roots, nullptr);
        mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &random);
    }
    ~Shared() {
        mbedtls_ssl_config_free(&config);
        mbedtls_x509_crt_free(&roots);
        mbedtls_ctr_drbg_free(&random);
        mbedtls_entropy_free(&entropy);
    }
};

// A connection. It stays open for the next request to the same server.
struct Web::Line {
    Sockets& sockets;
    const int socket;
    const std::string host;
    const int port;
    mbedtls_ssl_context tls;
    bool ready;
    double used = 0, began = 0;
    std::vector<uint8_t> held = std::vector<uint8_t>(16384);  // received, from `at` to `end` not looked at yet
    size_t at = 0, end = 0;

    Line(Sockets& s, int socket_, const Address& a, const Shared& shared) : sockets(s), socket(socket_), host(a.host), port(a.port) {
        mbedtls_ssl_init(&tls);
        ready = mbedtls_ssl_setup(&tls, &shared.config) == 0 && mbedtls_ssl_set_hostname(&tls, host.c_str()) == 0;
        mbedtls_ssl_set_bio(&tls, this, put, take, nullptr);
    }
    ~Line() {
        mbedtls_ssl_free(&tls);
        sockets.close(socket);
    }
    static int put(void* self, const unsigned char* p, size_t n) {
        const Line& l = *static_cast<Line*>(self);
        const int k = l.sockets.send(l.socket, p, n);
        return k > 0 ? k : k == 0 ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_CONN_RESET;
    }
    static int take(void* self, unsigned char* p, size_t n) {
        const Line& l = *static_cast<Line*>(self);
        const int k = l.sockets.receive(l.socket, p, n);
        return k > 0 ? k : k == 0 ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_CONN_RESET;
    }
};

Web::Web(Sockets& sockets, const uint8_t* roots, size_t rootsSize) : sockets_(sockets) {
    g_sockets = &sockets;
    mbedtls_platform_set_time(clockNow);
    shared_.reset(new Shared(roots, rootsSize));
}
Web::~Web() { idle_.clear(); }
int Web::trusted() const { return shared_->count; }

std::string Web::sentence(End end, const std::string& host) {
    switch (end) {
        case End::Fine: case End::Finished: break;
        case End::Stopped: return "Stopped.";
        case End::Gone: return "The connection to " + host + " was interrupted.";
        case End::Silent: return host + " isn't answering.";
        case End::Insecure: return "The connection to " + host + " isn't secure, so nothing was downloaded.";
        case End::WrongDate: return "The date and time of this PS4 look wrong, so " + host + " can't be checked. Set them in the PS4's settings.";
        case End::TooLarge: return "This is too large to download.";
        case End::Nonsense: return "The answer from " + host + " can't be understood.";
    }
    return "";
}

bool Web::parse(const std::string& url, Address& a) {
    if (url.compare(0, 8, "https://") != 0) return false;
    const size_t slash = url.find_first_of("/?#", 8);
    a.host = url.substr(8, slash == std::string::npos ? slash : slash - 8);
    a.port = 443;
    if (const size_t colon = a.host.find(':'); colon != std::string::npos) {
        a.port = int(number(a.host.substr(colon + 1), 10));
        a.host.resize(colon);
    }
    if (a.host.empty() || a.host.size() > 253 || a.port < 1 || a.port > 65535) return false;
    for (const char c : a.host) if (!isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '.' && c != '_') return false;
    std::string rest = slash == std::string::npos ? "" : url.substr(slash);
    rest.resize(std::min(rest.size(), rest.find('#')));
    a.path = rest.empty() || rest[0] != '/' ? "/" : "";
    for (const char ch : rest) {
        const auto c = static_cast<unsigned char>(ch);
        if (c > 32 && c < 127) a.path += ch;
        else { a.path += '%'; a.path += "0123456789ABCDEF"[c >> 4]; a.path += "0123456789ABCDEF"[c & 15]; }
    }
    return true;
}

std::unique_ptr<Web::Line> Web::idleLine(const Address& a) {
    Lock l(mutex_);
    const double now = sockets_.millis();
    std::unique_ptr<Line> found;
    for (size_t i = idle_.size(); i-- > 0;) {
        if (now - idle_[i]->used > kIdleFor) idle_.erase(idle_.begin() + long(i));
        else if (!found && idle_[i]->host == a.host && idle_[i]->port == a.port) {
            found = std::move(idle_[i]);
            idle_.erase(idle_.begin() + long(i));
        }
    }
    return found;
}

// Agrees on a secure connection.
Web::End Web::greet(Line& l, const Request& q) {
    if (!l.ready) return End::Gone;
    for (const double since = sockets_.millis();;) {
        if (q.stop && *q.stop) return End::Stopped;
        const int rc = mbedtls_ssl_handshake(&l.tls);
        if (rc == 0) return End::Fine;
        if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if (sockets_.millis() - since > patience) return End::Silent;
            continue;
        }
        if (rc == MBEDTLS_ERR_NET_CONN_RESET || rc == MBEDTLS_ERR_SSL_CONN_EOF) return End::Gone;
        const uint32_t wrong = rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED ? mbedtls_ssl_get_verify_result(&l.tls) : 0;
        constexpr uint32_t date = MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE;
        return wrong && !(wrong & ~date) ? End::WrongDate : End::Insecure;
    }
}

Web::End Web::ask(Line& l, const Address& a, const Request& q) {
    const std::string s = "GET " + a.path + " HTTP/1.1\r\nHost: " + a.host + (a.port == 443 ? "" : ":" + std::to_string(a.port)) +
                          "\r\nUser-Agent: PictureSearch/1.0 (PS4 homebrew)\r\nAccept: */*\r\nConnection: keep-alive\r\n\r\n";
    l.at = l.end = 0;
    l.began = sockets_.millis();
    for (size_t sent = 0; sent < s.size();) {
        if (q.stop && *q.stop) return End::Stopped;
        const int n = mbedtls_ssl_write(&l.tls, reinterpret_cast<const uint8_t*>(s.data()) + sent, s.size() - sent);
        if (n > 0) sent += size_t(n);
        else if (n != MBEDTLS_ERR_SSL_WANT_READ && n != MBEDTLS_ERR_SSL_WANT_WRITE) return End::Gone;
        else if (sockets_.millis() - l.began > patience) return End::Silent;
    }
    return End::Fine;
}

Web::End Web::hear(Line& l, const Request& q) {
    l.at = l.end = 0;
    for (const double since = sockets_.millis();;) {
        if (q.stop && *q.stop) return End::Stopped;
        const int n = mbedtls_ssl_read(&l.tls, l.held.data(), l.held.size());
        const double now = sockets_.millis();
        // Nobody can stop some requests by hand, so those may not drip on forever.
        if (!q.stop && now - l.began > patience * 5) return End::Silent;
        if (n > 0) { l.end = size_t(n); return End::Fine; }
        if (n == 0 || n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return End::Finished;
        if (n != MBEDTLS_ERR_SSL_WANT_READ && n != MBEDTLS_ERR_SSL_WANT_WRITE && n != MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) return End::Gone;
        if (now - since > patience) return End::Silent;
    }
}

// The next line of text; `room` is how many bytes there may be in all.
Web::End Web::text(Line& l, const Request& q, std::string& s, size_t& room) {
    s.clear();
    for (;;) {
        for (; l.at < l.end; l.at++) {
            const char c = char(l.held[l.at]);
            if (room-- == 0) return End::Nonsense;
            if (c == '\n') {
                l.at++;
                if (!s.empty() && s.back() == '\r') s.pop_back();
                return End::Fine;
            }
            s += c;
        }
        if (const End e = hear(l, q); e != End::Fine) return e == End::Finished ? End::Gone : e;
    }
}

Web::End Web::body(Line& l, const Request& q, int64_t length, std::vector<uint8_t>& to) {
    while (length > 0) {
        if (l.at == l.end)
            if (const End e = hear(l, q); e != End::Fine) return e == End::Finished ? End::Gone : e;
        const size_t n = size_t(std::min(length, int64_t(l.end - l.at)));
        to.insert(to.end(), l.held.begin() + long(l.at), l.held.begin() + long(l.at + n));
        l.at += n;
        length -= int64_t(n);
        if (q.percent && to.capacity() > 0) *q.percent = int(to.size() * 100 / (to.size() + size_t(length)));
    }
    return End::Fine;
}

Web::End Web::answer(Line& l, const Request& q, Reply& r, std::string& moved, bool& keep, bool& begun) {
    size_t room = kHeader;
    std::string s;
    int64_t length;
    bool chunked;
    do {
        if (const End e = text(l, q, s, room); e != End::Fine) return e;
        begun = true;
        if (s.size() < 12 || s.compare(0, 7, "HTTP/1.") != 0 || s[8] != ' ') return End::Nonsense;
        r.status = int(number(s.substr(9, 3), 10));
        if (r.status < 100) return End::Nonsense;
        keep = s[7] != '0';
        length = -1;
        chunked = false;
        for (;;) {
            if (const End e = text(l, q, s, room); e != End::Fine) return e;
            if (s.empty()) break;
            const size_t colon = s.find(':');
            if (colon == std::string::npos) continue;
            const std::string name = lower(s.substr(0, colon));
            const size_t a = s.find_first_not_of(" \t", colon + 1), b = s.find_last_not_of(" \t");
            const std::string value = a == std::string::npos ? "" : s.substr(a, b - a + 1), plain = lower(value);
            if (name == "content-length" && (length = number(value, 10)) < 0) return End::TooLarge;
            if (name == "transfer-encoding") chunked = plain.find("chunked") != std::string::npos;
            if (name == "connection") keep = plain.find("close") == std::string::npos && (keep || plain.find("keep-alive") != std::string::npos);
            if (name == "location") moved = value;
        }
    } while (r.status < 200);  // hints that come before the answer
    if (r.status != 301 && r.status != 302 && r.status != 303 && r.status != 307 && r.status != 308) moved.clear();
    if (r.status == 204 || r.status == 304) return End::Fine;

    Request quiet = q;
    if (chunked) {
        quiet.percent = nullptr;  // nobody knows how much there is
        for (;;) {
            size_t few = 1024;
            if (const End e = text(l, q, s, few); e != End::Fine) return e;
            const int64_t n = number(s.substr(0, s.find_first_of("; \t")), 16);
            if (n < 0) return End::Nonsense;
            if (uint64_t(n) > q.limit - r.body.size()) return End::TooLarge;
            if (n)
                if (const End e = body(l, quiet, n, r.body); e != End::Fine) return e;
            do {
                if (const End e = text(l, q, s, room); e != End::Fine) return e;
                if (n && !s.empty()) return End::Nonsense;
            } while (!s.empty());  // what may follow the last part
            if (!n) return End::Fine;
        }
    }
    if (length >= 0) {
        if (uint64_t(length) > q.limit) return End::TooLarge;
        r.body.reserve(size_t(length));
        return body(l, q, length, r.body);
    }
    keep = false;
    for (;;) {
        r.body.insert(r.body.end(), l.held.begin() + long(l.at), l.held.begin() + long(l.end));
        if (r.body.size() > q.limit) return End::TooLarge;
        if (const End e = hear(l, q); e != End::Fine) return e == End::Finished ? End::Fine : e;
    }
}

Reply Web::get(const Request& q) {
    const auto failed = [](const std::string& why) { Reply r; r.problem = why; return r; };
    if (!shared_->ready) return failed("This PS4 can't make a secure connection right now.");
    std::string url = q.url;
    for (int hop = 0; hop < 6; hop++) {
        Address a;
        if (!parse(url, a)) return failed("This address can't be used.");
        std::string moved;
        for (bool again = true; moved.empty();) {
            if (q.stop && *q.stop) return failed(sentence(End::Stopped, a.host));
            Reply r;
            End end = End::Fine;
            std::unique_ptr<Line> l = idleLine(a);
            const bool old = l != nullptr;
            if (!old) {
                std::string why;
                const int s = sockets_.open(a.host, a.port, q.stop.get(), why);
                if (s < 0) return failed(why);
                l.reset(new Line(sockets_, s, a, *shared_));
                end = greet(*l, q);
            }
            bool keep = false, begun = false;
            if (end == End::Fine) end = ask(*l, a, q);
            if (end == End::Fine) end = answer(*l, q, r, moved, keep, begun);
            if (end == End::Fine) {
                if (keep && l->at == l->end) {
                    l->used = sockets_.millis();
                    Lock lock(mutex_);
                    idle_.push_back(std::move(l));
                    if (idle_.size() > kIdleLines) idle_.erase(idle_.begin());
                }
                if (moved.empty()) return r;
                break;
            }
            moved.clear();
            if (end == End::Gone && old && !begun) continue;  // the server had hung up in the meantime
            if (end == End::Gone && again) { again = false; continue; }
            return failed(sentence(end, a.host));
        }
        // The new place may be given in part only.
        const std::string here = "https://" + a.host + (a.port == 443 ? "" : ":" + std::to_string(a.port));
        if (moved.compare(0, 7, "http://") == 0) url = "https://" + moved.substr(7);
        else if (moved.compare(0, 2, "//") == 0) url = "https:" + moved;
        else if (moved[0] == '/') url = here + moved;
        else if (moved.find("://") != std::string::npos) url = moved;
        else url = here + a.path.substr(0, a.path.substr(0, a.path.find('?')).rfind('/') + 1) + moved;
    }
    return failed("This address leads nowhere.");
}

}  // namespace av
