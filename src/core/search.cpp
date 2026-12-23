#include "search.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <deque>
#include "json.h"
#include "pool.h"

namespace av {

const char* serviceName(Service s) {
    switch (s) {
        case Service::Wallhaven: return "Wallhaven";
        case Service::Commons: return "Wikimedia Commons";
        case Service::Openverse: return "Openverse";
        case Service::PsnAvatars: return "psnavatar.com";
        case Service::Count: break;
    }
    return "";
}

std::string urlEncode(const std::string& s) {
    std::string out;
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (isalnum(c) && c < 128) out += ch;
        else if (strchr("-_.~", ch) && ch) out += ch;
        else { out += '%'; out += "0123456789ABCDEF"[c >> 4]; out += "0123456789ABCDEF"[c & 15]; }
    }
    return out;
}

std::string searchUrl(Service s, const std::string& words, int page) {
    const std::string q = urlEncode(words);
    switch (s) {
        case Service::Wallhaven:
            return "https://wallhaven.cc/api/v1/search?categories=111&purity=100&sorting=relevance&q=" + q + "&page=" + std::to_string(page);
        case Service::Commons:
            return "https://commons.wikimedia.org/w/api.php?action=query&format=json&formatversion=2&generator=search&gsrnamespace=6&gsrlimit=20"
                   "&prop=imageinfo&iiprop=url%7Cmime%7Csize%7Cextmetadata&iiextmetadatafilter=Artist%7CLicenseShortName&iiurlwidth=330"
                   "&gsroffset=" + std::to_string((page - 1) * 20) + "&gsrsearch=filetype%3Abitmap%20" + q;
        case Service::Openverse: return "https://api.openverse.org/v1/images/?page_size=20&q=" + q + "&page=" + std::to_string(page);
        case Service::PsnAvatars:  // the ones that cost nothing on the store
            return "https://psnavatar.com/gallery?region=en-US&pricePreset=free&searchString=" + q + "&pageNumber=" + std::to_string(page - 1);
        case Service::Count: break;
    }
    return "";
}

std::string plainText(const std::string& s) {
    std::string out;
    bool space = false;
    const auto add = [&](const std::string& t) {
        if (space && !out.empty()) out += ' ';
        space = false;
        out += t;
    };
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '<') {
            const size_t end = s.find('>', i);
            if (end == std::string::npos) break;
            i = end;
        } else if (s[i] == '&') {
            const size_t end = s.find(';', i);
            if (end == std::string::npos || end - i > 10) { add("&"); continue; }
            const std::string name = s.substr(i + 1, end - i - 1);
            static const char* const known[][2] = {{"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}};
            const char* is = nullptr;
            for (auto& k : known) if (name == k[0]) is = k[1];
            if (name == "nbsp") { space = true; i = end; continue; }
            if (!is && name.size() > 1 && name[0] == '#') {
                const bool hex = name[1] == 'x' || name[1] == 'X';
                const long v = strtol(name.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10);
                Json j;  // knows how to write a character
                char escaped[24];
                if (v >= 32 && v < 0x10000) snprintf(escaped, sizeof escaped, "\"\\u%04lx\"", v);
                else if (v >= 0x10000 && v < 0x110000) snprintf(escaped, sizeof escaped, "\"\\u%04lx\\u%04lx\"", 0xD800 + ((v - 0x10000) >> 10), 0xDC00 + ((v - 0x10000) & 0x3FF));
                else { i = end; continue; }
                if (Json::parse(escaped, j)) add(j.text);
                i = end;
                continue;
            }
            if (!is) { add("&"); continue; }
            add(is);
            i = end;
        } else if (strchr(" \t\r\n", s[i])) {
            space = true;
        } else {
            add(std::string(1, s[i]));
        }
    }
    return out;
}

namespace {

int64_t whole(const Json& j) { return j.kind == Json::Kind::Number && j.number > 0 && j.number < 9e15 ? int64_t(j.number) : 0; }
int side(const Json& j) { return int(std::min<int64_t>(whole(j), 1000000)); }
bool web(const std::string& url) { return url.compare(0, 8, "https://") == 0; }

bool wallhaven(const Json& j, int page, std::vector<Found>& out, bool& more) {
    if (j["data"].kind != Json::Kind::List || j["meta"].kind != Json::Kind::Object) return false;
    more = whole(j["meta"]["last_page"]) > page;
    for (const Json& p : j["data"].items) {
        Found f;
        f.id = "wallhaven/" + p["id"].text;
        f.small = f.medium = p["thumbs"]["large"].text;
        f.full = p["path"].text;
        f.credit = serviceName(Service::Wallhaven);
        f.rough = true;
        f.w = side(p["dimension_x"]);
        f.h = side(p["dimension_y"]);
        f.bytes = whole(p["file_size"]);
        if (p["purity"].text == "sfw" && web(f.small) && web(f.full)) out.push_back(f);
    }
    return true;
}

// Wikimedia keeps copies in certain widths; this names another one.
std::string copyOfWidth(const std::string& thumb, int width) {
    const size_t at = thumb.rfind("330px-");
    return at == std::string::npos ? thumb : thumb.substr(0, at) + std::to_string(width) + thumb.substr(at + 3);
}

bool commons(const Json& j, std::vector<Found>& out, bool& more) {
    if (j["query"].kind != Json::Kind::Object && j["batchcomplete"].kind != Json::Kind::Bool) return false;
    more = j["continue"]["gsroffset"].kind == Json::Kind::Number;
    std::vector<const Json*> pages;
    for (const Json& p : j["query"]["pages"].items) pages.push_back(&p);
    std::stable_sort(pages.begin(), pages.end(), [](const Json* a, const Json* b) { return (*a)["index"].number < (*b)["index"].number; });
    for (const Json* p : pages) {
        const Json& i = (*p)["imageinfo"][size_t(0)];
        Found f;
        f.id = "commons/" + std::to_string(whole((*p)["pageid"]));
        f.title = (*p)["title"].text;
        if (f.title.compare(0, 5, "File:") == 0) f.title.erase(0, 5);
        if (const size_t dot = f.title.rfind('.'); dot != std::string::npos && dot) f.title.resize(dot);
        f.w = side(i["width"]);
        f.h = side(i["height"]);
        f.small = i["thumburl"].text;
        f.medium = f.w > 960 ? copyOfWidth(f.small, 960) : f.small;
        f.full = i["url"].text;
        f.bytes = whole(i["size"]);
        const std::string& mime = i["mime"].text;
        const bool opens = mime == "image/jpeg" || mime == "image/png" || mime == "image/webp" || mime == "image/gif";
        if (!opens || f.bytes > (20 << 20)) {  // a large copy instead of the file itself
            f.full = copyOfWidth(f.small, f.w > 1920 ? 1920 : 960);
            f.bytes = 0;
        }
        const std::string who = plainText(i["extmetadata"]["Artist"]["value"].text), under = plainText(i["extmetadata"]["LicenseShortName"]["value"].text);
        if (!who.empty()) f.credit = who + ", ";
        if (!under.empty()) f.credit += under + ", ";
        f.credit += serviceName(Service::Commons);
        if (web(f.small) && web(f.full)) out.push_back(f);
    }
    return true;
}

std::string license(const std::string& name, const std::string& version) {
    if (name.empty()) return "";
    if (name == "pdm") return "Public domain";
    std::string s = name;
    for (char& c : s) c = char(toupper(static_cast<unsigned char>(c)));
    if (name != "cc0") s = "CC " + s;
    return version.empty() ? s : s + " " + version;
}

bool openverse(const Json& j, int page, std::vector<Found>& out, bool& more) {
    if (j["results"].kind != Json::Kind::List) return false;
    more = whole(j["page_count"]) > page;
    for (const Json& p : j["results"].items) {
        Found f;
        f.id = "openverse/" + p["id"].text;
        f.title = p["title"].text;
        f.small = f.medium = p["thumbnail"].text;
        f.full = p["url"].text;
        f.w = side(p["width"]);
        f.h = side(p["height"]);
        f.bytes = whole(p["filesize"]);
        const std::string under = license(p["license"].text, p["license_version"].text);
        if (!p["creator"].text.empty()) f.credit = p["creator"].text + ", ";
        if (!under.empty()) f.credit += under + ", ";
        f.credit += serviceName(Service::Openverse);
        if (p["mature"].number == 0 && web(f.small) && web(f.full)) out.push_back(f);
    }
    return true;
}

// A web page: every result has a button that carries its details.
bool psnAvatars(const std::string& page, std::vector<Found>& out, bool& more) {
    if (page.find("id=\"avatar-grid\"") == std::string::npos) return false;
    const auto tagAt = [&](size_t at, size_t& from, size_t& to) {
        from = page.rfind('<', at);
        to = page.find('>', at);
        return from != std::string::npos && to != std::string::npos;
    };
    size_t from, to;
    const size_t next = page.find("aria-label=\"Next page\"");
    more = next != std::string::npos && tagAt(next, from, to) && page.substr(from, to - from).find("pointer-events-none") == std::string::npos;
    for (size_t at = page.find("data-price=\""); at != std::string::npos; at = page.find("data-price=\"", at + 1)) {
        if (!tagAt(at, from, to)) break;
        const std::string tag = page.substr(from, to - from);
        const auto value = [&](const char* name) {
            const std::string key = std::string(" ") + name + "=\"";
            std::string flat = tag;
            std::replace(flat.begin(), flat.end(), '\n', ' ');
            const size_t a = flat.find(key), b = a == std::string::npos ? a : flat.find('"', a + key.size());
            return b == std::string::npos ? std::string() : flat.substr(a + key.size(), b - a - key.size());
        };
        const std::string price = value("data-price");
        Found f;
        f.id = "psn/" + value("data-id");
        f.title = plainText(value("data-title"));
        f.full = plainText(value("data-image"));
        if (f.full.compare(0, 7, "http://") == 0) f.full.insert(4, "s");
        const size_t host = f.full.find("/", 8);
        const std::string where = host == std::string::npos ? "" : f.full.substr(8, host - 8), sony = ".playstation.net";
        if (price.empty() || strtod(price.c_str(), nullptr) != 0 || !web(f.full) || where.size() <= sony.size() || where.compare(where.size() - sony.size(), sony.size(), sony)) continue;
        f.small = f.medium = f.full;
        f.credit = "Free on PlayStation Store, found by psnavatar.com";
        out.push_back(f);
    }
    return true;
}

}  // namespace

bool readAnswer(Service s, const std::string& body, int page, std::vector<Found>& out, bool& more) {
    more = false;
    if (s == Service::PsnAvatars) return psnAvatars(body, out, more);
    Json j;
    if (!Json::parse(body, j)) return false;
    switch (s) {
        case Service::Wallhaven: return wallhaven(j, page, out, more);
        case Service::Commons: return commons(j, out, more);
        case Service::Openverse: return openverse(j, page, out, more);
        default: return false;
    }
}

Fetch remembering(Fetch fetch, size_t bytes) {
    struct Kept { Mutex mutex; std::deque<std::pair<std::string, Reply>> replies; size_t size = 0; };
    auto kept = std::make_shared<Kept>();
    return [=](const Request& q) {
        {
            Lock l(kept->mutex);
            for (auto it = kept->replies.begin(); it != kept->replies.end(); ++it) {
                if (it->first != q.url) continue;
                auto found = std::move(*it);
                kept->replies.erase(it);
                kept->replies.push_front(std::move(found));
                return kept->replies.front().second;
            }
        }
        Reply r = fetch(q);
        if (r.status != 200 || r.body.size() > bytes / 2) return r;
        Lock l(kept->mutex);
        kept->replies.push_front({q.url, r});
        kept->size += r.body.size();
        while (kept->size > bytes) {
            kept->size -= kept->replies.back().second.body.size();
            kept->replies.pop_back();
        }
        return r;
    };
}

}  // namespace av
