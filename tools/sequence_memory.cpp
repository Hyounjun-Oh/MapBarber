// Memory of a whole KITTI drive held the C++ way, to compare with bench/python_baseline.
//
//   sequence_memory <frames folder: a KITTI raw drive, a SemanticKITTI sequence, …>
//
// The folder opens as a frames::Sequence (poses included) and every scan is mapped (no copy). Then the state an
// editor keeps for all frames on screen is made: world positions as float32 relative to each frame's origin
// (the pose's translation, kept in double), intensity as one byte, class and object as 16 bits each, and one bit
// each for alive / selected / suggested.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "mapbarber/frames/sequence.hpp"
#include "mapbarber/io/kitti_scan.hpp"
#include "mapbarber/memory/bitset.hpp"
#include "mapbarber/memory/buffer.hpp"
#include "mapbarber/memory/ledger.hpp"

using namespace mapbarber;
using memory::Buffer;
using memory::Category;

namespace {
double status_mib(const char* key) {
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line))
        if (line.rfind(key, 0) == 0) return std::stod(line.substr(line.find(':') + 1)) / 1024.0;
    return 0;
}
void show(const char* stage, std::chrono::steady_clock::time_point start) {
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("%-44s anon %7.0f MiB  file %7.0f MiB  booked %7.0f MiB  %6.2f s\n", stage, status_mib("RssAnon"),
                status_mib("RssFile"), static_cast<double>(memory::Ledger::instance().total()) / 1048576.0, seconds);
}

struct Frame {
    io::KittiScan scan;
    double origin[3] = {0, 0, 0};  // where the frame's float32 positions are measured from
    Buffer<float> xyz;             // 3 per point
    Buffer<std::uint8_t> intensity;
    Buffer<std::uint16_t> cls;
    Buffer<std::uint16_t> object;
    memory::BitSet alive, selected, suggested;
};
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <folder of frames>\n", argv[0]);
        return 2;
    }
    auto start = std::chrono::steady_clock::now();
    show("start", start);
    const frames::Sequence sequence(argv[1]);
    std::vector<Frame> frames(sequence.size());
    std::size_t points = 0;
    for (std::size_t i = 0; i < sequence.size(); ++i) {
        frames[i].scan = sequence.scan(i);
        points += frames[i].scan.size();
    }
    std::printf("%zu frames, %zu points, poses from %s\n", frames.size(), points, sequence.pose_source().c_str());
    show("sequence open, all scans mapped", start);

    start = std::chrono::steady_clock::now();
    double checksum = 0;
    for (std::size_t f = 0; f < frames.size(); ++f) {
        auto& frame = frames[f];
        const frames::Pose pose = sequence.poses() ? (*sequence.poses())[f] : frames::Pose::Identity();
        for (int axis = 0; axis < 3; ++axis) frame.origin[axis] = pose(axis, 3);
        const Eigen::Matrix3f turn = pose.block<3, 3>(0, 0).cast<float>();
        const auto source = frame.scan.points();
        const std::size_t n = source.size();
        frame.xyz = Buffer<float>::uninitialized(3 * n, Category::Points);
        frame.intensity = Buffer<std::uint8_t>::uninitialized(n, Category::Points);
        for (std::size_t p = 0; p < n; ++p) {
            const Eigen::Vector3f local = turn * Eigen::Vector3f(source[p].x, source[p].y, source[p].z);
            frame.xyz[3 * p] = local.x();
            frame.xyz[3 * p + 1] = local.y();
            frame.xyz[3 * p + 2] = local.z();
            frame.intensity[p] = static_cast<std::uint8_t>(std::clamp(source[p].intensity, 0.0f, 1.0f) * 255.0f + 0.5f);
            checksum += frame.origin[0] + local.x();
        }
        frame.cls = Buffer<std::uint16_t>::zeros(n, Category::Labels);
        frame.object = Buffer<std::uint16_t>::zeros(n, Category::Labels);
        frame.alive = memory::BitSet(n, Category::Labels, true);
        frame.selected = memory::BitSet(n, Category::Labels);
        frame.suggested = memory::BitSet(n, Category::Labels);
    }
    show("editor state for every frame (world positions)", start);
    std::printf("\nbooked per point: %.1f bytes   (checksum %.1f)\n%s",
                static_cast<double>(memory::Ledger::instance().total()) / static_cast<double>(points), checksum,
                memory::Ledger::instance().report().c_str());
    std::printf("peak RSS %.0f MiB\n", status_mib("VmHWM"));
    return 0;
}
