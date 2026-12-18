// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Writing files so that a failure half-way never leaves a damaged file behind (Python: safeio.replacing).
//
// The data goes to `.<stem>.part<ext>` beside the target, which replaces the target only when writing finished;
// on any error the partial file is removed and the target is untouched.
#pragma once

#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

namespace mapbarber::io {

std::filesystem::path partial(const std::filesystem::path& target);

template <class Write>
void write_replacing(const std::filesystem::path& target, Write&& write) {
    const auto part = partial(target);
    try {
        {
            std::ofstream out(part, std::ios::binary | std::ios::trunc);
            if (!out) throw std::system_error(errno, std::generic_category(), "cannot write " + part.string());
            std::forward<Write>(write)(out);
            out.flush();
            if (!out) throw std::system_error(errno, std::generic_category(), "cannot write " + part.string());
        }
        std::filesystem::rename(part, target);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(part, ignored);
        throw;
    }
}

}  // namespace mapbarber::io
