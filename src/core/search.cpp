#include "search.h"

#include <cstring>
#include <deque>
#include "json.h"
#include "pool.h"

namespace av {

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

std::string searchUrl(const std::string& words, int page) {
    return "https://wallhaven.cc/api/v1/search?categories=111&purity=100&sorting=relevance&q=" + urlEncode(words) + "&page=" + std::to_string(page);
}

bool readAnswer(const std::string& body, int page, std::vector<Found>& out, bool& more) {
    more = false;
    Json j;
    if (!Json::parse(body, j) || j["data"].kind != Json::Kind::List || j["meta"].kind != Json::Kind::Object) return false;
    const Json& last = j["meta"]["last_page"];
    more = last.kind == Json::Kind::Number && last.number > page;
    const auto web = [](const std::string& url) { return url.compare(0, 8, "https://") == 0; };
    for (const Json& p : j["data"].items) {
        Found f{p["id"].text, p["thumbs"]["large"].text, p["path"].text};
        if (p["purity"].text == "sfw" && web(f.small) && web(f.full)) out.push_back(std::move(f));
    }
    return true;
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
