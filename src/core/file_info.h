// A file's size, date and kind, as stat() gives them.
#pragma once

#include <string>
#include <sys/stat.h>
#ifdef AV_PS4
#include <cstddef>
#include <cstdint>
#include <orbis/libkernel.h>
#endif

namespace av {

#ifdef AV_PS4
// Written out because OpenOrbis 0.5.4 gets it wrong: its struct stat has a
// 4-byte st_mode where the PS4 has 2, so its st_size reads the block count.
struct FileInfo {
    uint32_t st_dev, st_ino;
    uint16_t st_mode, st_nlink;
    uint32_t st_uid, st_gid, st_rdev;
    struct timespec st_atim, st_mtim, st_ctim;
    int64_t st_size, st_blocks;
    uint32_t st_blksize, st_flags, st_gen, st_spare;
    struct timespec st_birthtim;
};
static_assert(offsetof(FileInfo, st_mtim) == 40 && offsetof(FileInfo, st_size) == 72 && sizeof(FileInfo) == 120, "the PS4's layout");

inline bool fileInfo(const std::string& path, FileInfo& out) { return sceKernelStat(path.c_str(), reinterpret_cast<OrbisKernelStat*>(&out)) == 0; }
inline bool fileInfo(int file, FileInfo& out) { return sceKernelFstat(file, reinterpret_cast<OrbisKernelStat*>(&out)) == 0; }
#else
using FileInfo = struct stat;
inline bool fileInfo(const std::string& path, FileInfo& out) { return stat(path.c_str(), &out) == 0; }
inline bool fileInfo(int file, FileInfo& out) { return fstat(file, &out) == 0; }
#endif

}  // namespace av
