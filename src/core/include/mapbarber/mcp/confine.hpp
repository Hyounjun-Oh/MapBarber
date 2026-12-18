// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Shuts this process in, with Linux's Landlock: from then on it - and everything it starts - can read files only
// below the folders given, write only below those given for that, and open no TCP connection. The kernel enforces
// it, so not even a mistake in this program opens a file elsewhere. It cannot be taken back.
//
// What the program itself needs stays readable: the folders its libraries were loaded from, /usr, /lib, /etc, /proc,
// /sys (processor counts), and /dev/null and the random devices.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace mapbarber::mcp {

struct Confined {
    bool files = false;    // file access is limited
    bool network = false;  // TCP is shut (kernels with Landlock ABI 4 or newer)
    int abi = 0;           // of Landlock; 0: there is none
    std::string why;       // when files is false: what stood in the way
};

// Folders that do not exist are passed over. Never throws.
Confined confine(const std::vector<std::filesystem::path>& readable, const std::vector<std::filesystem::path>& writable) noexcept;

}  // namespace mapbarber::mcp
