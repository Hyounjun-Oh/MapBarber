// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/mcp/local.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace mapbarber::mcp {

namespace fs = std::filesystem;

namespace {

// A folder of this user that no one else can enter, and no link.
bool private_folder(const fs::path& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == ::geteuid() && (info.st_mode & 077) == 0;
}

bool own_socket(const fs::path& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0 && S_ISSOCK(info.st_mode) && info.st_uid == ::geteuid();
}

bool address(const fs::path& path, sockaddr_un& out) {
    const std::string text = path.string();
    if (text.size() >= sizeof out.sun_path) return false;
    out = {};
    out.sun_family = AF_UNIX;
    std::memcpy(out.sun_path, text.c_str(), text.size() + 1);
    return true;
}

// The process at the other end is this user's.
bool same_user(int fd) {
    ucred who{};
    socklen_t size = sizeof who;
    return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &size) == 0 && size == sizeof who && who.uid == ::geteuid();
}

int new_socket() { return ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0); }

// The process number in window-<pid>.sock; nothing for any other name.
std::optional<long> pid_of(const fs::path& path) {
    const std::string name = path.filename().string();
    const std::string_view before = "window-", after = ".sock";
    if (name.size() <= before.size() + after.size() || name.compare(0, before.size(), before) != 0 || !name.ends_with(after)) return std::nullopt;
    const std::string digits = name.substr(before.size(), name.size() - before.size() - after.size());
    if (digits.empty() || digits.size() > 10 || !std::all_of(digits.begin(), digits.end(), [](unsigned char c) { return std::isdigit(c); })) return std::nullopt;
    return std::stol(digits);
}

}  // namespace

fs::path socket_folder() {
    const char* given = std::getenv("XDG_RUNTIME_DIR");
    const fs::path runtime = given && *given ? fs::path(given) : fs::path("/run/user") / std::to_string(::geteuid());
    if (!runtime.is_absolute() || !private_folder(runtime))
        throw std::runtime_error("there is no runtime folder of your own (XDG_RUNTIME_DIR must name a folder that is yours alone)");
    const fs::path folder = runtime / "mapbarber";
    if (::mkdir(folder.c_str(), 0700) != 0 && errno != EEXIST) throw std::runtime_error(std::string("the folder for the window's socket could not be made: ") + std::strerror(errno));
    if (!private_folder(folder)) throw std::runtime_error("the folder for the window's socket is not yours alone: " + folder.string());
    return folder;
}

fs::path socket_of(const fs::path& folder, long pid) { return folder / ("window-" + std::to_string(pid) + ".sock"); }

// ---- a connection

Connection::Connection(Connection&& other) noexcept
    : fd_(std::exchange(other.fd_, -1)), current_(std::move(other.current_)), whole_(std::move(other.whole_)), skipping_(other.skipping_) {}

Connection& Connection::operator=(Connection&& other) noexcept {
    if (this != &other) close(), fd_ = std::exchange(other.fd_, -1), current_ = std::move(other.current_), whole_ = std::move(other.whole_), skipping_ = other.skipping_;
    return *this;
}

void Connection::close() noexcept {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
}

bool Connection::send(std::string_view line, int wait) noexcept {
    if (fd_ < 0) return false;
    try {
        std::string all(line);
        all += '\n';
        for (std::size_t sent = 0; sent < all.size();) {
            // Never waiting inside send itself: a side that does not read must not hold the other up for ever (a
            // window answers from the thread that draws it).
            const ssize_t done = ::send(fd_, all.data() + sent, all.size() - sent, MSG_NOSIGNAL | MSG_DONTWAIT);
            if (done > 0) {
                sent += static_cast<std::size_t>(done);
            } else if (done < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {  // the other side reads slowly: wait for room, not for ever
                pollfd room{fd_, POLLOUT, 0};
                if (::poll(&room, 1, wait) <= 0) return close(), false;
            } else if (done < 0 && errno == EINTR) {
                continue;
            } else {
                return close(), false;
            }
        }
        return true;
    } catch (...) {
        return close(), false;
    }
}

bool Connection::take() noexcept {
    char part[65536];
    const ssize_t got = ::recv(fd_, part, sizeof part, MSG_DONTWAIT);
    if (got > 0) {
        try {
            for (ssize_t k = 0; k < got; ++k) {
                if (part[k] == '\n') {
                    whole_.push_back(std::exchange(current_, {})), skipping_ = false;
                } else if (skipping_) {  // of a line that is too long nothing is kept: it comes as an empty one
                } else if (current_.size() >= kLongestLine) {
                    current_.clear(), skipping_ = true;
                } else {
                    current_ += part[k];
                }
            }
            if (whole_.size() > kMostWaiting) return whole_.clear(), close(), false;  // a flood: none of it is taken
        } catch (...) {
            close();
            return false;
        }
        return true;
    }
    if (got == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) close();
    return false;
}

std::optional<std::string> Connection::cut() {
    if (whole_.empty()) return std::nullopt;
    std::string line = std::move(whole_.front());
    whole_.pop_front();
    return line;
}

std::vector<std::string> Connection::lines() noexcept {
    std::vector<std::string> out;
    try {
        while (fd_ >= 0 && take()) {}
        while (auto line = cut()) out.push_back(std::move(*line));
    } catch (...) {
    }
    return out;
}

std::optional<std::string> Connection::line(int milliseconds) noexcept {
    try {
        for (;;) {
            if (auto line = cut()) return line;
            if (fd_ < 0) return std::nullopt;
            pollfd wait{fd_, POLLIN, 0};
            const int ready = ::poll(&wait, 1, milliseconds);
            if (ready == 0) return std::nullopt;
            if (ready < 0 && errno != EINTR) return close(), std::nullopt;
            if (ready > 0) take();
        }
    } catch (...) {
        return std::nullopt;
    }
}

// ---- listening

Listener::Listener(fs::path path) : path_(std::move(path)) {
    if (!path_.is_absolute() || !private_folder(path_.parent_path())) throw std::runtime_error("a window's socket must lie in a folder that is yours alone");
    sockaddr_un where{};
    if (!address(path_, where)) throw std::runtime_error("the path of the window's socket is too long");
    struct stat info{};
    if (::lstat(path_.c_str(), &info) == 0) {  // something is there already
        if (!own_socket(path_)) throw std::runtime_error("something else is in the place of the window's socket: " + path_.string());
        if (connect(path_).open()) throw std::runtime_error("another window listens there already: " + path_.string());
        ::unlink(path_.c_str());  // left by a process that is gone
    }
    fd_ = new_socket();
    if (fd_ < 0) throw std::runtime_error(std::string("no socket: ") + std::strerror(errno));
    if (::bind(fd_, reinterpret_cast<const sockaddr*>(&where), sizeof where) != 0 || ::chmod(path_.c_str(), 0600) != 0 || ::listen(fd_, 4) != 0 ||
        ::fcntl(fd_, F_SETFL, ::fcntl(fd_, F_GETFL) | O_NONBLOCK) != 0) {
        const std::string why = std::strerror(errno);
        ::close(fd_), fd_ = -1;
        if (own_socket(path_)) ::unlink(path_.c_str());
        throw std::runtime_error("the window's socket could not be made: " + why);
    }
}

Listener::~Listener() {
    if (fd_ >= 0) ::close(fd_);
    if (own_socket(path_)) ::unlink(path_.c_str());
}

Connection Listener::accept() noexcept {
    const int fd = ::accept4(fd_, nullptr, nullptr, SOCK_CLOEXEC);
    if (fd < 0) return Connection();
    if (!same_user(fd)) return ::close(fd), Connection();
    return Connection(fd);
}

Connection connect(const fs::path& path) noexcept {
    try {
        sockaddr_un where{};
        if (!path.is_absolute() || !private_folder(path.parent_path()) || !own_socket(path) || !address(path, where)) return Connection();
        const int fd = new_socket();
        if (fd < 0) return Connection();
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&where), sizeof where) != 0 || !same_user(fd)) return ::close(fd), Connection();
        return Connection(fd);
    } catch (...) {
        return Connection();
    }
}

std::vector<fs::path> listening(const fs::path& folder) noexcept {
    std::vector<fs::path> out;
    try {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(folder, ec))
            if (pid_of(entry.path()) && connect(entry.path()).open()) out.push_back(entry.path());
        std::sort(out.begin(), out.end());
    } catch (...) {
    }
    return out;
}

void sweep(const fs::path& folder) noexcept {
    try {
        if (!private_folder(folder)) return;
        std::error_code ec;
        std::vector<fs::path> gone;
        for (const auto& entry : fs::directory_iterator(folder, ec))
            if (const auto pid = pid_of(entry.path()); pid && own_socket(entry.path()) && ::kill(static_cast<pid_t>(*pid), 0) != 0 && errno == ESRCH) gone.push_back(entry.path());
        for (const auto& path : gone) ::unlink(path.c_str());
    } catch (...) {
    }
}

}  // namespace mapbarber::mcp
