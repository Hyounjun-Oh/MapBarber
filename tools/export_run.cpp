// Export a frame sequence or benchmark dataset in every standard layout (the editor's "Export in standard formats…").
//
//   export_run <frames folder or dataset[::sequence]> <output folder>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>

#include "mapbarber/datasets/open.hpp"
#include "mapbarber/export/standard.hpp"
#include "mapbarber/memory/ledger.hpp"

using namespace mapbarber;

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <frames folder or dataset[::sequence]> <output folder>\n", argv[0]);
        return 2;
    }
    const auto start = std::chrono::steady_clock::now();
    const auto sequence = datasets::open_sequence(argv[1]);
    auto classes = exporting::classes_of(*sequence);
    exporting::Wanted wanted;
    wanted.tracklets = wanted.nuscenes = true;
    const auto summary = exporting::export_standard(*sequence, classes, wanted, argv[2]);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::ifstream status("/proc/self/status");
    std::string line, peak;
    while (std::getline(status, line))
        if (line.rfind("VmHWM", 0) == 0) peak = line.substr(6);
    std::string renamed;
    for (const auto& name : summary.renamed) renamed += (renamed.empty() ? "" : ", ") + name;
    std::printf("%s: %zu frames, %zu boxes (%zu left out) in %.2f s; booked peak %.1f MiB; peak RSS%s%s%s\n", sequence->title().c_str(),
                summary.frames, summary.boxes, summary.boxes_left_out, seconds,
                static_cast<double>(memory::Ledger::instance().peak()) / 1048576.0, peak.c_str(),
                renamed.empty() ? "" : "; nuScenes static.other for: ", renamed.c_str());
    return 0;
}
