// Prints what the C++ Sequence finds in a folder, as JSON (names, pose source, poses) — to compare with Python.
//
//   sequence_info <folder>
#include <cstdio>

#include "mapbarber/frames/sequence.hpp"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <folder of frames>\n", argv[0]);
        return 2;
    }
    const mapbarber::frames::Sequence sequence(argv[1]);
    std::printf("{\"frames\": %zu, \"first\": \"%s\", \"last\": \"%s\", \"pose_source\": \"%s\", \"poses\": [", sequence.size(),
                sequence.names().front().c_str(), sequence.names().back().c_str(), sequence.pose_source().c_str());
    if (sequence.poses())
        for (std::size_t i = 0; i < sequence.size(); ++i) {
            std::printf(i ? ", [" : "[");
            for (int k = 0; k < 16; ++k) std::printf(k ? ", %.17g" : "%.17g", (*sequence.poses())[i](k / 4, k % 4));
            std::printf("]");
        }
    std::printf("]}\n");
    return 0;
}
