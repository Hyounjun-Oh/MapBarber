// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The work without a window as a program of its own, for computers without Qt: `mapbarber-cli map.bt --info`,
// `mapbarber-cli scan.pcd -o map.bt` … (mapbarber/cli/commandline.hpp). Grids are read and written as YAML with PGM
// only: PNG and BMP need the window's program.
#include <iostream>
#include <string>
#include <vector>

#include "mapbarber/cli/commandline.hpp"

int main(int argc, char** argv) {
    const std::vector<std::string> arguments(argv + 1, argv + argc);
    if (arguments.empty() || arguments[0] == "-h" || arguments[0] == "--help") {
        std::cout << "usage: mapbarber-cli map [--info] [-o OUTPUT] [--remove-islands N] [--clear-speckles N] [--remove-outliers K RATIO]\n"
                     "                     [-r RESOLUTION] [--z-band LOW HIGH] [--empty-free] [--wall-height M] [--version]\n"
                     "Inspects, cleans and converts robot maps: OctoMap octrees, point clouds and 2D occupancy grids.\n";
        return arguments.empty() ? 2 : 0;
    }
    if (!mapbarber::cli::headless(arguments)) {
        std::cerr << "mapbarber-cli: error: nothing to do: give --info or --output (the window is the program `mapbarber`)\n";
        return 2;
    }
    return mapbarber::cli::run(arguments, std::cout, std::cerr, MAPBARBER_VERSION);
}
