#include "menu_report.h"

#include <algorithm>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <orbis/libkernel.h>
#include "../core/menu_names.h"

namespace av {
namespace {

const std::vector<std::string> kWords = {"avatar", "editprofile", "edit_profile", "profileedit", "profile_edit", "profilepic",
                                         "profile_pic", "profileimage", "edituser", "edit_user", "useredit", "user_edit"};

// Copies memory that may turn out to be unreadable: handing it to the kernel
// gives an error, where touching it would close the app.
class Copier {
public:
    Copier() { ok_ = pipe(ends_) == 0; }
    ~Copier() { if (ok_) { close(ends_[0]); close(ends_[1]); } }
    bool copy(const uint8_t* from, uint8_t* to, size_t n) {
        while (ok_ && n) {
            ssize_t put = write(ends_[1], from, std::min<size_t>(n, 4096));
            if (put <= 0) return false;
            for (ssize_t got = 0; got < put;) {
                ssize_t g = read(ends_[0], to + got, size_t(put - got));
                if (g <= 0) return false;
                got += g;
            }
            from += put; to += put; n -= size_t(put);
        }
        return ok_;
    }
private:
    int ends_[2] = {};
    bool ok_;
};

// System programs are encrypted on disk. With GoldHEN loaded, the PS4 hands
// out a decrypted view of each part when a file is mapped with this flag.
constexpr int kMapProgram = 0x80000;

bool searchProgram(const std::string& path, std::string& out) {
    int f = open(path.c_str(), O_RDONLY);
    if (f < 0) return false;
    uint8_t head[4096] = {};
    ssize_t n = read(f, head, sizeof head);
    uint16_t parts = 0;
    memcpy(&parts, head + 0x18, 2);
    const size_t elf = 0x20 + size_t(parts) * 0x20;
    uint16_t segments = 0;
    if (n < 0x200 || memcmp(head, "\x4F\x15\x3D\x1D", 4) || elf + 0x40 > sizeof head || memcmp(head + elf, "\x7F" "ELF", 4)) { close(f); return false; }
    memcpy(&segments, head + elf + 0x38, 2);
    bool any = false;
    Copier copier;
    for (size_t i = 0; i < segments && elf + 0x40 + (i + 1) * 0x38 <= sizeof head; i++) {
        uint32_t type;
        uint64_t size;
        memcpy(&type, head + elf + 0x40 + i * 0x38, 4);
        memcpy(&size, head + elf + 0x40 + i * 0x38 + 0x20, 8);
        if ((type != 1 && type != 0x61000010) || !size || size > (64u << 20)) continue;
        const size_t whole = (size + 0x3FFF) & ~size_t(0x3FFF);
        void* at = mmap(nullptr, whole, PROT_READ, MAP_PRIVATE | kMapProgram, f, off_t(uint64_t(i) << 32));
        if (at == MAP_FAILED) continue;
        std::vector<uint8_t> part(size);
        if (copier.copy(static_cast<uint8_t*>(at), part.data(), size)) {
            any = true;
            listMenuNames(part.data(), part.size(), kWords, out);
        }
        munmap(at, whole);
    }
    close(f);
    return any;
}

std::vector<std::string> filesIn(const std::string& folder) {
    std::vector<std::string> v;
    if (DIR* d = opendir(folder.c_str())) {
        while (dirent* e = readdir(d))
            if (e->d_name[0] != '.') v.push_back(e->d_name);
        closedir(d);
    }
    std::sort(v.begin(), v.end());
    return v;
}

}  // namespace

std::string writeMenuReport(const std::string& file) {
    std::string out = "Avatar Studio menu report\n";
    OrbisKernelSwVersion fw = {};
    fw.Size = sizeof fw;
    if (sceKernelGetSystemSwVersion(&fw) == 0) out += "System software " + std::string(fw.VersionString, strnlen(fw.VersionString, sizeof fw.VersionString)) + "\n";

    int read = 0;
    const std::string menu = "/system_ex/app/NPXS20001/psm/Application", shared = "/system_ex/common_ex/lib";
    for (const std::string& folder : {menu, shared}) {
        std::vector<std::string> names = filesIn(folder);
        out += "\n" + folder + ", " + std::to_string(names.size()) + " files\n";
        for (const std::string& n : names) {
            const bool program = n.find(".sprx") != std::string::npos || n.find(".exe") != std::string::npos;
            // Of the shared code, only the menu's own parts matter.
            if (folder == shared && (n.compare(0, 7, "Sce.Vsh") != 0 || !program)) continue;
            out += "\n== " + n + "\n";
            if (!program) continue;
            const bool ok = searchProgram(folder + "/" + n, out);
            read += ok;
            if (!ok) out += "  (could not be read)\n";
        }
    }
    int f = open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0777);
    bool saved = f >= 0;
    for (size_t at = 0; saved && at < out.size();) {
        ssize_t n = write(f, out.data() + at, out.size() - at);
        saved = n > 0;
        at += saved ? size_t(n) : 0;
    }
    if (f >= 0) saved = close(f) == 0 && saved;
    if (!saved) return "The report could not be saved to " + file + ". Free some space and try again.";
    if (!read) return "Saved to " + file + ", but the menu files could not be read on this PS4.";
    return "Saved to " + file + ". Copy it to your computer by FTP.";
}

}  // namespace av
