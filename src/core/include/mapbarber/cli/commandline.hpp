// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Work without a window (__main__.py of the Python version): a summary of a map (--info), and cleaning or converting
// one into another file (--output), with the same options and the same lines printed.
//
//   mapbarber map.bt --info
//   mapbarber scan.pcd -o map.bt -r 0.1
//   mapbarber map.bt -o cleaned.bt --remove-islands 20
//   mapbarber map.bt -o map.yaml --z-band 0.1 1.5 --empty-free
#pragma once

#include <iosfwd>
#include <string>
#include <vector>

namespace mapbarber::cli {

// True when the arguments ask for work without a window: --info, -o / --output, --version, or a cleaning option
// (which then needs --output).
bool headless(const std::vector<std::string>& arguments);

// Runs it. `arguments` without the program's name. Returns the exit code: 0 done, 1 failed, 2 wrong arguments.
int run(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& err, const std::string& version);

// The grid spacing of points that sit on a regular grid, else `fallback` (formats.estimate_resolution).
double estimate_resolution(const std::vector<double>& xyz, double fallback = 0.05);

}  // namespace mapbarber::cli
