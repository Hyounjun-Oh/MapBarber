// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/safe_write.hpp"

namespace mapbarber::io {

std::filesystem::path partial(const std::filesystem::path& target) {
    const auto name = target.filename();
    return target.parent_path() / ("." + name.stem().string() + ".part" + name.extension().string());
}

}  // namespace mapbarber::io
