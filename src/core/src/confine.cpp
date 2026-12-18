// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/mcp/confine.hpp"

#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>

namespace mapbarber::mcp {

namespace fs = std::filesystem;

namespace {

// Landlock's interface, written out: it is fixed by the kernel, and the header is missing on older systems on which
// the program must still build.
constexpr long kCreate = 444, kAdd = 445, kRestrict = 446;  // the same numbers on every processor
constexpr std::uint32_t kVersion = 1u << 0;                 // flag of create: tell the ABI instead
constexpr int kPathBeneath = 1;
struct RulesetAttr {
    std::uint64_t handled_access_fs, handled_access_net, scoped;
};
struct PathBeneathAttr {
    std::uint64_t allowed_access;
    std::int32_t parent_fd;
} __attribute__((packed));
enum : std::uint64_t {
    kExecute = 1ull << 0, kWriteFile = 1ull << 1, kReadFile = 1ull << 2, kReadDir = 1ull << 3, kRemoveDir = 1ull << 4, kRemoveFile = 1ull << 5,
    kMakeChar = 1ull << 6, kMakeDir = 1ull << 7, kMakeReg = 1ull << 8, kMakeSock = 1ull << 9, kMakeFifo = 1ull << 10, kMakeBlock = 1ull << 11,
    kMakeSym = 1ull << 12, kRefer = 1ull << 13, kTruncate = 1ull << 14, kIoctlDev = 1ull << 15,
    kNetBind = 1ull << 0, kNetConnect = 1ull << 1
};

bool allow(int ruleset, const fs::path& path, std::uint64_t access) {
    const int fd = ::open(path.c_str(), O_PATH | O_CLOEXEC);
    if (fd < 0) return false;  // not there: nothing to allow
    struct stat info{};
    const bool file = ::fstat(fd, &info) == 0 && !S_ISDIR(info.st_mode);
    if (file) access &= kExecute | kWriteFile | kReadFile | kTruncate | kIoctlDev;  // what makes sense for a single file
    PathBeneathAttr rule{access, fd};
    const bool done = ::syscall(kAdd, ruleset, kPathBeneath, &rule, 0) == 0;
    ::close(fd);
    return done;
}

// Folders the libraries of this process were loaded from (a private toolchain keeps them outside /usr).
std::set<fs::path> library_folders() {
    std::set<fs::path> out;
    std::ifstream maps("/proc/self/maps");
    for (std::string line; std::getline(maps, line);) {
        const auto at = line.find('/');
        if (at == std::string::npos) continue;
        const fs::path file = line.substr(at);
        if (file.filename().string().find(".so") != std::string::npos) out.insert(file.parent_path());
    }
    return out;
}

}  // namespace

Confined confine(const std::vector<fs::path>& readable, const std::vector<fs::path>& writable) noexcept {
    Confined out;
    try {
        const long abi = ::syscall(kCreate, nullptr, 0, kVersion);
        if (abi < 1) {
            out.why = errno == ENOSYS ? "this kernel has no Landlock" : errno == EOPNOTSUPP ? "Landlock is switched off on this system" : std::strerror(errno);
            return out;
        }
        out.abi = static_cast<int>(abi);
        std::uint64_t all = kExecute | kWriteFile | kReadFile | kReadDir | kRemoveDir | kRemoveFile | kMakeChar | kMakeDir | kMakeReg | kMakeSock | kMakeFifo |
                            kMakeBlock | kMakeSym;
        if (abi >= 2) all |= kRefer;
        if (abi >= 3) all |= kTruncate;
        if (abi >= 5) all |= kIoctlDev;
        RulesetAttr attr{all, abi >= 4 ? (kNetBind | kNetConnect) : 0, 0};
        const std::size_t size = abi >= 6 ? sizeof attr : abi >= 4 ? 16 : 8;  // older kernels know a shorter structure
        const int ruleset = static_cast<int>(::syscall(kCreate, &attr, size, 0));
        if (ruleset < 0) {
            out.why = std::strerror(errno);
            return out;
        }
        const std::uint64_t read = kReadFile | kReadDir, run = read | kExecute;
        const std::uint64_t write = (read | kWriteFile | kRemoveFile | kRemoveDir | kMakeDir | kMakeReg | kRefer | kTruncate) & all;
        for (const char* folder : {"/usr", "/lib", "/lib64", "/lib32", "/bin", "/sbin", "/opt", "/etc", "/proc", "/sys/devices/system/cpu", "/sys/fs/cgroup"}) allow(ruleset, folder, run);
        for (const auto& folder : library_folders()) allow(ruleset, folder, run);
        for (const char* device : {"/dev/null", "/dev/zero", "/dev/urandom", "/dev/random"}) allow(ruleset, device, kReadFile | kWriteFile);
        bool rooted = true;
        for (const auto& folder : readable) rooted = allow(ruleset, folder, read) && rooted;
        for (const auto& folder : writable) rooted = allow(ruleset, folder, write) && rooted;
        if (::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || ::syscall(kRestrict, ruleset, 0) != 0) {
            out.why = std::strerror(errno);
            ::close(ruleset);
            return out;
        }
        ::close(ruleset);
        out.files = true, out.network = abi >= 4;
        if (!rooted) out.why = "a folder that may be opened does not exist";
    } catch (...) {
        if (!out.files) out.why = "not enough memory";
    }
    return out;
}

}  // namespace mapbarber::mcp
