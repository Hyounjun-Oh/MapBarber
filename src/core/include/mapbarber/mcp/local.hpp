// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The line between a MapBarber window and the MCP program that speaks for it: a Unix socket in the user's own runtime
// folder. No network port is ever opened. Only processes of the same user get through: the folder is the user's alone
// (0700), the socket too (0600), and whoever connects is asked for by the kernel (SO_PEERCRED) and shut out when it is
// someone else.
//
// What goes over it is one JSON text a line, both ways (see app/mcp_link.hpp for what the window answers).
#pragma once

#include <cstddef>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mapbarber::mcp {

// Where windows listen: $XDG_RUNTIME_DIR/mapbarber, made if need be. Throws std::runtime_error when the user has no
// runtime folder of their own (it must be a folder of this user that no one else can enter).
std::filesystem::path socket_folder();
// The name of the socket of the window that is process `pid`.
std::filesystem::path socket_of(const std::filesystem::path& folder, long pid);

class Connection {
public:
    static constexpr std::size_t kLongestLine = 4 * 1024 * 1024;  // an answer with a picture fits
    static constexpr int kSendWait = 5000;  // milliseconds a line may wait for the other side to read, before it is let go

    Connection() = default;  // not open
    explicit Connection(int descriptor) noexcept : fd_(descriptor) {}
    ~Connection() { close(); }
    Connection(Connection&& other) noexcept;
    Connection& operator=(Connection&& other) noexcept;

    bool open() const noexcept { return fd_ >= 0; }
    int descriptor() const noexcept { return fd_; }
    void close() noexcept;
    // Sends a line, waiting at most so many milliseconds for the other side to read. False: the other side is gone
    // or does not read, and this side is closed.
    bool send(std::string_view line, int wait = kSendWait) noexcept;
    // The lines that have arrived, without waiting. A line longer than kLongestLine comes as an empty one. Closes when
    // the other side is gone.
    std::vector<std::string> lines() noexcept;
    // The next line, waiting for it up to so many milliseconds (negative: as long as it takes). Nothing: none came,
    // or the other side is gone (then this side is closed).
    std::optional<std::string> line(int milliseconds) noexcept;

private:
    static constexpr std::size_t kMostWaiting = 1024;  // lines not yet asked for: more, and the other side is let go
    bool take() noexcept;  // reads what is there; false: nothing was, or the end
    std::optional<std::string> cut();
    int fd_ = -1;
    std::string current_;            // the line being received
    std::deque<std::string> whole_;  // lines received and not yet given out
    bool skipping_ = false;          // inside a line that is too long
};

class Listener {
public:
    // Listens at `path`, which must lie in a folder of the user's own that no one else can enter. A socket left there
    // by a process that is gone is replaced; one that someone listens at is not. Throws std::runtime_error.
    explicit Listener(std::filesystem::path path);
    ~Listener();  // stops listening and takes its socket away
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    int descriptor() const noexcept { return fd_; }
    const std::filesystem::path& path() const noexcept { return path_; }
    // Whoever waits to be let in. Not open: no one waits, or it was a process of another user (shut out at once).
    Connection accept() noexcept;

private:
    int fd_ = -1;
    std::filesystem::path path_;
};

// Connects to a window's socket: one that is a socket of the user's own, with a process of the user's own behind it.
// Not open: there is none, or no one listens.
Connection connect(const std::filesystem::path& path) noexcept;
// The sockets in `folder` that someone listens at now.
std::vector<std::filesystem::path> listening(const std::filesystem::path& folder) noexcept;
// Takes away the sockets in `folder` whose process is gone (window-<pid>.sock only, and only sockets).
void sweep(const std::filesystem::path& folder) noexcept;

}  // namespace mapbarber::mcp
