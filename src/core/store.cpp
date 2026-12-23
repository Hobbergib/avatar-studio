#include "store.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <iterator>
#include <sys/stat.h>
#include <unistd.h>

#include "dds.h"
#include "decode.h"
#include "file_info.h"

namespace av {
namespace {

const int kSizes[] = {64, 128, 260, 440};
const char* const kNames[] = {
    "avatar64.dds",  "avatar128.dds",  "avatar260.dds",  "avatar440.dds",  "avatar440.png",
    "picture64.dds", "picture128.dds", "picture260.dds", "picture440.dds", "picture.png",
};
constexpr size_t kMaxAvatarFile = 8u << 20;
const char kDoneMark[] = "complete";
const char kOursMark[] = "applied";

bool exists(const std::string& p) {
    FileInfo st;
    return fileInfo(p, st);
}

uint64_t fingerprint(const std::vector<uint8_t>& d) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : d) h = (h ^ b) * 1099511628211ull;
    return h;
}

bool isHex(const char* s, size_t n) {
    if (strlen(s) != n) return false;
    for (size_t i = 0; i < n; i++)
        if (!strchr("0123456789abcdefABCDEF", s[i])) return false;
    return true;
}

void removeFolder(const std::string& p) {
    if (DIR* d = opendir(p.c_str())) {
        std::vector<std::string> names;
        while (dirent* e = readdir(d))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
        closedir(d);
        for (auto& n : names) unlink((p + "/" + n).c_str());
        rmdir(p.c_str());
    }
}

}  // namespace

bool makeFolders(const std::string& path) {
    for (size_t i = 1; i <= path.size(); i++)
        if (i == path.size() || path[i] == '/') {
            std::string part = path.substr(0, i);
            if (!exists(part) && mkdir(part.c_str(), 0777) != 0 && errno != EEXIST) return false;
        }
    return true;
}

const char* describe(StoreError e) {
    switch (e) {
        case StoreError::None: return "";
        case StoreError::CannotEncode: return "The avatar could not be made from this picture. Nothing was changed.";
        case StoreError::BackupFailed: return "Your current avatar could not be backed up, so nothing was changed. Free some space and try again.";
        case StoreError::NoSpace: return "The console's storage is full. Nothing was changed.";
        case StoreError::WriteFailed: return "The console refused the new files. Restart it, load GoldHEN and try again.";
        case StoreError::NoBackup: return "There is no backup for this profile yet.";
    }
    return "";
}

std::string Store::backupFolder(const Profile& p) const {
    char b[16];
    snprintf(b, sizeof b, "0x%08X", p.id);
    return paths_.backups + "/" + b;
}

// If the last backup was cut short while taking the old one's place, the old
// one is still there under its other name.
void Store::recoverBackup(const Profile& p) const {
    const std::string dir = backupFolder(p), old = dir + ".old";
    if (!exists(dir) && exists(old + "/" + kDoneMark)) rename(old.c_str(), dir.c_str());
}

std::vector<Profile> Store::profiles() const {
    std::vector<Profile> out;
    // Accounts on this console.
    if (DIR* d = opendir(paths_.homes.c_str())) {
        while (dirent* e = readdir(d)) {
            if (!isHex(e->d_name, 8)) continue;
            Profile p;
            p.id = uint32_t(strtoul(e->d_name, nullptr, 16));
            std::vector<uint8_t> raw;
            if (readFile(paths_.homes + "/" + e->d_name + "/username.dat", raw, 4096)) {
                raw.push_back(0);
                p.name = reinterpret_cast<const char*>(raw.data());
            }
            out.push_back(p);
        }
        closedir(d);
    }
    bool knowAccounts = !out.empty();
    // Their avatar folders, however the console spelled the name.
    if (DIR* d = opendir(paths_.profiles.c_str())) {
        while (dirent* e = readdir(d)) {
            if (strncmp(e->d_name, "0x", 2) || !isHex(e->d_name + 2, 8)) continue;
            uint32_t id = uint32_t(strtoul(e->d_name + 2, nullptr, 16));
            auto it = std::find_if(out.begin(), out.end(), [&](const Profile& p) { return p.id == id; });
            if (it == out.end()) {
                if (knowAccounts) continue;  // left over from a deleted account
                Profile p;
                p.id = id;
                out.push_back(p);
                it = out.end() - 1;
            }
            it->folder = paths_.profiles + "/" + e->d_name;
        }
        closedir(d);
    }
    for (Profile& p : out) {
        char b[24];
        snprintf(b, sizeof b, "0x%08X", p.id);
        if (p.folder.empty()) p.folder = paths_.profiles + "/" + b;
        if (p.name.empty()) p.name = std::string("Profile ") + b;
        recoverBackup(p);
        p.canRestore = exists(backupFolder(p) + "/" + kDoneMark) && exists(backupFolder(p) + "/" + kOursMark);
    }
    std::sort(out.begin(), out.end(), [](const Profile& a, const Profile& b) { return a.id < b.id; });
    return out;
}

bool Store::currentAvatar(const Profile& p, Image& out) const {
    for (const char* n : {"avatar440.dds", "picture440.dds", "avatar260.dds", "avatar128.dds"}) {
        std::vector<uint8_t> f;
        if (readFile(p.folder + "/" + n, f, kMaxAvatarFile) && decodeDds(f, out)) return true;
    }
    for (const char* n : {"avatar440.png", "picture.png", "avatar.png"})
        if (decodeFile(p.folder + "/" + n, 440, out) == DecodeError::None) return true;
    return false;
}

bool Store::writeWhole(const std::string& path, const std::vector<uint8_t>& data) {
    if (failWriteAfter == 0) { errno = ENOSPC; return false; }
    if (failWriteAfter > 0) failWriteAfter--;
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0777);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < data.size()) {
        ssize_t n = write(fd, data.data() + done, data.size() - done);
        if (n <= 0) { int e = errno; close(fd); errno = e; return false; }
        done += size_t(n);
    }
    bool ok = fsync(fd) == 0 || errno == EINVAL;
    int e = errno;
    ok = close(fd) == 0 && ok;
    if (!ok) { errno = e; return false; }
    chmod(path.c_str(), 0777);
    FileInfo st;
    return fileInfo(path, st) && size_t(st.st_size) == data.size();
}

// Writes every file next to its destination first, and only swaps them in
// once all of them are safely on disk.
StoreError Store::replaceFiles(const std::string& folder, const std::vector<File>& files) {
    auto temp = [&](const File& f) { return folder + "/" + f.first + ".new"; };
    for (const File& f : files)
        if (!writeWhole(temp(f), f.second)) {
            StoreError e = errno == ENOSPC || errno == EDQUOT ? StoreError::NoSpace : StoreError::WriteFailed;
            for (const File& g : files) unlink(temp(g).c_str());
            return e;
        }
    bool ok = true;
    for (const File& f : files)
        if (rename(temp(f).c_str(), (folder + "/" + f.first).c_str()) != 0) {
            ok = false;
            unlink(temp(f).c_str());
        }
    return ok ? StoreError::None : StoreError::WriteFailed;
}

// What is in the profile now, told apart by who wrote it.
struct Store::Look {
    struct Item { std::vector<uint8_t> data; bool there = false, ours = false; };
    Item item[std::size(kNames)];
    bool kept = false;                    // there is a finished backup
    bool ours = false, others = false;    // some files are ours; some are not
    std::vector<uint8_t> marks;           // fingerprints of what we wrote, 8 bytes each
};

bool Store::look(const Profile& p, Look& l) const {
    const std::string dir = backupFolder(p);
    l.kept = exists(dir + "/" + kDoneMark);
    if (l.kept && exists(dir + "/" + kOursMark) && !readFile(dir + "/" + kOursMark, l.marks, 4096)) return false;
    auto marked = [&](const std::vector<uint8_t>& data) {
        const uint64_t want = fingerprint(data);
        for (size_t i = 0; i + 8 <= l.marks.size(); i += 8)
            if (!memcmp(l.marks.data() + i, &want, 8)) return true;
        return false;
    };
    // Test versions up to 1.05 noted only avatar440.dds, so there it speaks for all.
    const bool old = !l.marks.empty() && l.marks.size() <= 16;
    bool oldOurs = old;
    for (size_t i = 0; i < std::size(kNames); i++) {
        const std::string from = p.folder + "/" + kNames[i];
        Look::Item& it = l.item[i];
        it.there = exists(from);
        if (!it.there) continue;
        if (!readFile(from, it.data, kMaxAvatarFile)) return false;
        it.ours = marked(it.data);
        if (old && !strcmp(kNames[i], "avatar440.dds")) oldOurs = it.ours;
    }
    for (Look::Item& it : l.item) {
        if (!it.there) continue;
        if (old) it.ours = oldOurs;
        (it.ours ? l.ours : l.others) = true;
    }
    return true;
}

// Whether the backup holds the original of everything in the profile. An
// emptied profile is no reason to throw a backup away.
bool Store::backupIsCurrent(const Look& l) const { return l.kept && !l.others; }

// A change that was cut short leaves some files ours and some not. Those that
// aren't are saved; for the rest, the copies in the last backup stay.
bool Store::takeBackup(const Profile& p, const Look& l) {
    std::string dir = backupFolder(p), fresh = dir + ".new", old = dir + ".old";
    removeFolder(fresh);
    if (!makeFolders(fresh)) return false;
    auto fail = [&] { removeFolder(fresh); return false; };
    for (size_t i = 0; i < std::size(kNames); i++) {
        const Look::Item& it = l.item[i];
        const std::string to = fresh + "/" + kNames[i], before = dir + "/" + kNames[i];
        std::vector<uint8_t> f;
        if (it.there && !it.ours) {
            if (!writeWhole(to, it.data)) return fail();
        } else if (l.ours && exists(before)) {
            if (!readFile(before, f, kMaxAvatarFile) || !writeWhole(to, f)) return fail();
        }
    }
    if (l.ours && !writeWhole(fresh + "/" + kOursMark, l.marks)) return fail();
    if (!writeWhole(fresh + "/" + kDoneMark, {})) return fail();
    removeFolder(old);
    bool had = exists(dir);
    if (had && rename(dir.c_str(), old.c_str()) != 0) return fail();
    if (rename(fresh.c_str(), dir.c_str()) != 0) {
        if (had) rename(old.c_str(), dir.c_str());
        return false;
    }
    removeFolder(old);
    return true;
}

// Rewriting online.json with the very same bytes makes the console look at
// the profile again. Its contents never change.
void Store::nudge(const Profile& p) {
    std::string path = p.folder + "/online.json";
    std::vector<uint8_t> f;
    if (!readFile(path, f, 1u << 20) || f.empty()) return;
    int fd = open(path.c_str(), O_WRONLY);
    if (fd < 0) return;
    size_t done = 0;
    while (done < f.size()) {
        ssize_t n = write(fd, f.data() + done, f.size() - done);
        if (n <= 0) break;
        done += size_t(n);
    }
    close(fd);
}

StoreError Store::apply(const Profile& p, const Mips& picture, const Edit& edit) {
    std::vector<File> files;
    const std::vector<Image> made = renderAvatars(picture, edit, std::vector<int>(std::begin(kSizes), std::end(kSizes)));
    for (const Image& im : made) {
        const int s = im.w;
        std::vector<uint8_t> dds = encodeDds(im);
        if (s == 440) {
            std::vector<uint8_t> png = encodePng(im);
            if (png.empty()) return StoreError::CannotEncode;
            files.push_back({"avatar440.png", png});
            files.push_back({"picture.png", png});
        }
        std::string n = std::to_string(s) + ".dds";
        files.push_back({"avatar" + n, dds});
        files.push_back({"picture" + n, dds});
    }
    if (!makeFolders(p.folder)) return StoreError::WriteFailed;
    recoverBackup(p);
    Look l;
    if (!look(p, l) || (!backupIsCurrent(l) && !takeBackup(p, l))) return StoreError::BackupFailed;

    // Note what we are about to write, next to what of ours is there now,
    // before touching the profile. However far the swap below gets, the next
    // change then knows our own files apart from an original.
    std::vector<uint8_t> m;
    auto note = [&](const std::vector<uint8_t>& data) {
        const uint64_t h = fingerprint(data);
        m.insert(m.end(), reinterpret_cast<const uint8_t*>(&h), reinterpret_cast<const uint8_t*>(&h) + 8);
    };
    for (const File& f : files) note(f.second);
    for (const Look::Item& it : l.item) if (it.ours) note(it.data);
    StoreError e = replaceFiles(backupFolder(p), {{kOursMark, m}});
    if (e != StoreError::None) return e;
    e = replaceFiles(p.folder, files);
    if (e != StoreError::None) return e;
    nudge(p);
    return StoreError::None;
}

StoreError Store::restore(const Profile& p) {
    recoverBackup(p);
    std::string dir = backupFolder(p);
    if (!exists(dir + "/" + kDoneMark)) return StoreError::NoBackup;
    std::vector<File> files;
    std::vector<std::string> extra;
    for (const char* n : kNames) {
        std::vector<uint8_t> f;
        if (!exists(dir + "/" + n)) extra.push_back(n);
        else if (readFile(dir + "/" + n, f, kMaxAvatarFile)) files.push_back({n, std::move(f)});
        else return StoreError::WriteFailed;
    }
    if (!makeFolders(p.folder)) return StoreError::WriteFailed;
    StoreError e = replaceFiles(p.folder, files);
    if (e != StoreError::None) return e;
    for (const std::string& n : extra) unlink((p.folder + "/" + n).c_str());
    unlink((dir + "/" + kOursMark).c_str());  // the next change takes a fresh backup
    nudge(p);
    return StoreError::None;
}

}  // namespace av
