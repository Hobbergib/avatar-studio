#include "json.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace av {
namespace {

void addUtf8(std::string& s, uint32_t c) {
    if (c < 0x80) { s += char(c); return; }
    if (c < 0x800) { s += char(0xC0 | c >> 6); s += char(0x80 | (c & 63)); return; }
    if (c < 0x10000) { s += char(0xE0 | c >> 12); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); return; }
    s += char(0xF0 | c >> 18); s += char(0x80 | (c >> 12 & 63)); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63));
}

struct Reader {
    const char *p, *end;

    void space() { while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
    bool take(char c) { space(); if (p >= end || *p != c) return false; p++; return true; }
    bool word(const char* w) {
        const size_t n = strlen(w);
        if (size_t(end - p) < n || memcmp(p, w, n)) return false;
        p += n;
        return true;
    }
    bool hex(uint32_t& v) {
        if (end - p < 4) return false;
        v = 0;
        for (int i = 0; i < 4; i++) {
            const char c = *p++;
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0) return false;
            v = v * 16 + uint32_t(d);
        }
        return true;
    }
    bool string(std::string& s) {
        if (!take('"')) return false;
        s.clear();
        while (p < end) {
            const char* from = p;
            while (p < end && *p != '"' && *p != '\\') p++;
            s.append(from, p);
            if (p >= end) return false;
            if (*p++ == '"') return true;
            if (p >= end) return false;
            switch (const char c = *p++; c) {
                case '"': case '\\': case '/': s += c; break;
                case 'b': s += '\b'; break;
                case 'f': s += '\f'; break;
                case 'n': s += '\n'; break;
                case 'r': s += '\r'; break;
                case 't': s += '\t'; break;
                case 'u': {
                    uint32_t v, low;
                    if (!hex(v)) return false;
                    if (v >= 0xD800 && v < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        const char* back = p;
                        p += 2;
                        if (!hex(low)) return false;
                        if (low >= 0xDC00 && low < 0xE000) v = 0x10000 + ((v - 0xD800) << 10) + (low - 0xDC00);
                        else p = back;
                    }
                    addUtf8(s, v >= 0xD800 && v < 0xE000 ? 0xFFFD : v);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool number(double& v) {
        const char* from = p;
        while (p < end && ((*p >= '0' && *p <= '9') || *p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E')) p++;
        const std::string s(from, p);
        char* stop = nullptr;
        v = strtod(s.c_str(), &stop);
        return !s.empty() && stop && !*stop && std::isfinite(v);
    }
    bool value(Json& j, int depth) {
        if (depth > 40) return false;
        space();
        if (p >= end) return false;
        using Kind = Json::Kind;
        switch (*p) {
            case '{':
                p++;
                j.kind = Kind::Object;
                if (take('}')) return true;
                do {
                    j.keys.emplace_back();
                    j.items.emplace_back();
                    if (!string(j.keys.back()) || !take(':') || !value(j.items.back(), depth + 1)) return false;
                } while (take(','));
                return take('}');
            case '[':
                p++;
                j.kind = Kind::List;
                if (take(']')) return true;
                do {
                    j.items.emplace_back();
                    if (!value(j.items.back(), depth + 1)) return false;
                } while (take(','));
                return take(']');
            case '"': j.kind = Kind::Text; return string(j.text);
            case 't': j.kind = Kind::Bool; j.number = 1; return word("true");
            case 'f': j.kind = Kind::Bool; return word("false");
            case 'n': return word("null");
            default: j.kind = Kind::Number; return number(j.number);
        }
    }
};

const Json kNothing;

}  // namespace

bool Json::parse(const std::string& s, Json& out) {
    out = Json();
    Reader r{s.data(), s.data() + s.size()};
    const bool ok = r.value(out, 0);
    r.space();
    if (ok && r.p == r.end) return true;
    out = Json();
    return false;
}

const Json& Json::operator[](const char* key) const {
    for (size_t i = 0; kind == Kind::Object && i < keys.size(); i++) if (keys[i] == key) return items[i];
    return kNothing;
}
const Json& Json::operator[](size_t i) const { return kind == Kind::List && i < items.size() ? items[i] : kNothing; }

}  // namespace av
