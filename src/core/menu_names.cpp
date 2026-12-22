#include "menu_names.h"

#include <algorithm>
#include <cstring>
#include <set>

namespace av {
namespace {

constexpr size_t kMostText = 1 << 20;

bool mentions(std::string s, const std::vector<std::string>& words) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    for (const std::string& w : words) if (s.find(w) != std::string::npos) return true;
    return false;
}

// Bounds-checked little-endian reads; anything outside reads as zero.
struct Bytes {
    const uint8_t* d = nullptr;
    size_t n = 0;
    uint32_t u(size_t at, int bytes) const {
        uint32_t v = 0;
        for (int i = 0; i < bytes; i++) if (at + size_t(i) < n) v |= uint32_t(d[at + size_t(i)]) << (8 * i);
        return v;
    }
    Bytes part(size_t at, size_t len) const {
        if (at >= n) return {};
        return {d + at, std::min(len, n - at)};
    }
    std::string text(size_t at) const {
        std::string s;
        while (at < n && d[at] && s.size() < 300) s.push_back(char(d[at++]));
        return s;
    }
    // Length prefix used by the .NET heaps; returns the size of the prefix.
    size_t length(size_t at, size_t& len) const {
        uint32_t a = u(at, 1);
        if (!(a & 0x80)) { len = a; return 1; }
        if (!(a & 0x40)) { len = ((a & 0x3F) << 8) | u(at + 1, 1); return 2; }
        len = ((a & 0x1F) << 24) | (u(at + 1, 1) << 16) | (u(at + 2, 1) << 8) | u(at + 3, 1);
        return 4;
    }
};

// One .NET metadata block (ECMA-335, partition II, section 24).
// Returns its size, or 0 when this isn't one.
size_t readAssembly(const Bytes& all, const std::vector<std::string>& words, std::string& out) {
    size_t p = 12;
    uint32_t vlen = all.u(p, 4);
    if (vlen > 256) return 0;
    p += 4 + ((vlen + 3) & ~3u) + 2;
    uint32_t count = all.u(p, 2);
    p += 2;
    if (!count || count > 16) return 0;
    Bytes tables, names, blobs, literals;
    size_t end = p;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t off = all.u(p, 4), len = all.u(p + 4, 4);
        std::string name = all.text(p + 8);
        if (name.size() > 32) return 0;
        p += 8 + ((name.size() + 4) & ~size_t(3));
        Bytes part = all.part(off, len);
        end = std::max(end, off + part.n);
        if (name == "#~" || name == "#-") tables = part;
        else if (name == "#Strings") names = part;
        else if (name == "#Blob") blobs = part;
        else if (name == "#US") literals = part;
    }
    if (!tables.n || !names.n) return 0;

    const uint32_t heaps = tables.u(6, 1);
    const int S = heaps & 1 ? 4 : 2, G = heaps & 2 ? 4 : 2, B = heaps & 4 ? 4 : 2;
    const uint64_t valid = tables.u(8, 4) | uint64_t(tables.u(12, 4)) << 32;
    uint32_t rows[64] = {};
    size_t at = 24;
    for (int t = 0; t < 64; t++)
        if (valid >> t & 1) { rows[t] = tables.u(at, 4); at += 4; }
    if (heaps & 0x40) at += 4;
    auto index = [&](int t) { return rows[t] > 0xFFFF ? 4 : 2; };
    auto coded = [&](std::initializer_list<int> ts, int bits) {
        uint32_t most = 0;
        for (int t : ts) most = std::max(most, rows[t]);
        return most >= (1u << (16 - bits)) ? 4 : 2;
    };
    const int typeRow = 4 + 2 * S + coded({2, 1, 27}, 2) + index(4) + index(6);
    const int methodRow = 8 + S + B + index(8);
    const size_t types = at + size_t(rows[0]) * size_t(2 + S + 3 * G) +
                         size_t(rows[1]) * size_t(coded({0, 26, 35, 1}, 2) + 2 * S);
    const size_t methods = types + size_t(rows[2]) * size_t(typeRow) + size_t(rows[3]) * size_t(index(4)) +
                           size_t(rows[4]) * size_t(2 + S + B) + size_t(rows[5]) * size_t(index(6));
    if (methods > tables.n || rows[2] > tables.n / size_t(typeRow) || rows[6] > tables.n / size_t(methodRow)) return end;

    out += "\n.NET code, " + std::to_string(rows[2]) + " types, " + std::to_string(rows[6]) + " methods\n";
    auto method = [&](uint32_t i, std::string& name) {
        size_t r = methods + size_t(i - 1) * size_t(methodRow);
        name = names.text(tables.u(r + 8, S));
        size_t sig = tables.u(r + 8 + size_t(S), B), len = 0;
        sig += blobs.length(sig, len);
        uint32_t kind = blobs.u(sig, 1);
        size_t params = 0, skip = 1;
        if (kind & 0x10) { size_t g; skip += blobs.length(sig + 1, g); }  // generic
        blobs.length(sig + skip, params);
        return name + "(" + std::to_string(params) + ")" + (kind & 0x20 ? "" : " static");
    };
    for (uint32_t t = 1; t <= rows[2] && out.size() < kMostText; t++) {
        size_t r = types + size_t(t - 1) * size_t(typeRow);
        std::string space = names.text(tables.u(r + 4 + size_t(S), S));
        std::string type = (space.empty() ? "" : space + ".") + names.text(tables.u(r + 4, S));
        uint32_t first = tables.u(r + size_t(typeRow) - size_t(index(6)), index(6));
        uint32_t last = t < rows[2] ? tables.u(r + 2 * size_t(typeRow) - size_t(index(6)), index(6)) : rows[6] + 1;
        last = std::min(last, rows[6] + 1);
        const bool whole = mentions(type, words);
        std::string lines, name;
        for (uint32_t m = std::max(first, 1u); m < last && lines.size() < 16384; m++) {
            std::string line = method(m, name);
            if (whole || mentions(name, words)) lines += "    " + line + "\n";
        }
        if (whole || !lines.empty()) out += "  " + type + "\n" + lines;
    }

    // Text literals are stored as UTF-16.
    std::string found;
    for (size_t i = 1; i < literals.n && found.size() < 65536;) {
        size_t len = 0;
        i += literals.length(i, len);
        if (len > literals.n - std::min(i, literals.n)) break;
        std::string s;
        for (size_t k = 0; k + 1 < len && s.size() < 300; k += 2) {
            uint32_t c = literals.u(i + k, 2);
            s.push_back(c >= 32 && c < 127 ? char(c) : '?');
        }
        if (mentions(s, words)) found += "  \"" + s + "\"\n";
        i += len;
    }
    if (!found.empty()) out += "Text in this code\n" + found;
    return end;
}

}  // namespace

void listMenuNames(const uint8_t* d, size_t n, const std::vector<std::string>& words, std::string& out) {
    std::vector<std::pair<size_t, size_t>> code;
    for (size_t i = 0; i + 32 < n; i++) {
        const void* hit = memchr(d + i, 'B', n - i - 32);
        if (!hit) break;
        i = size_t(static_cast<const uint8_t*>(hit) - d);
        if (memcmp(d + i, "BSJB", 4)) continue;
        size_t len = readAssembly({d + i, n - i}, words, out);
        if (len) { code.push_back({i, i + len}); i += len - 1; }
    }
    // Readable text outside the code, such as the settings pages.
    std::set<std::string> seen;
    std::string found, run;
    size_t skip = 0;
    for (size_t i = 0; i <= n && found.size() < 262144; i++) {
        if (skip < code.size() && i == code[skip].first) { i = code[skip++].second; run.clear(); if (i > n) break; }
        uint8_t c = i < n ? d[i] : 0;
        if (c >= 32 && c < 127 && run.size() < 400) { run.push_back(char(c)); continue; }
        if (run.size() > 5 && mentions(run, words) && seen.insert(run).second) found += "  " + run + "\n";
        run.clear();
    }
    if (!found.empty()) out += "\nOther text\n" + found;
}

}  // namespace av
