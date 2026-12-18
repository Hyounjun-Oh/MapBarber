// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/kitti_scan.hpp"

#include <stdexcept>
#include <string>

namespace mapbarber::io {

KittiScan KittiScan::open(const std::filesystem::path& path) {
    KittiScan scan;
    scan.file_ = memory::MappedFile::open(path);
    const auto bytes = scan.file_.bytes();
    if (bytes.size() % sizeof(KittiPoint) != 0) {
        throw std::runtime_error(path.string() + ": " + std::to_string(bytes.size()) +
                                 " bytes is not a whole number of x y z intensity records");
    }
    // The mapping is page aligned, so the records are aligned for float. (C++23 would say
    // std::start_lifetime_as_array here; GCC 13 does not have it yet.)
    scan.points_ = {reinterpret_cast<const KittiPoint*>(bytes.data()), bytes.size() / sizeof(KittiPoint)};
    return scan;
}

}  // namespace mapbarber::io
