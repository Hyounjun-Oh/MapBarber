// Automatic 3D box labeling of a frame sequence, from its boxes made by hand (the editor's "Auto 3D box labeling").
//
//   track_run <frames folder or dataset[::sequence]> <first> <last> <direction 1 | -1> <output folder>
//
// Writes boxes/<frame>.json, labels/<frame>.label and pending.json (suggested points) for the frames; the sequence
// itself is not changed.
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>

#include "mapbarber/io/label_io.hpp"
#include "mapbarber/labels/auto_boxes.hpp"
#include "mapbarber/memory/ledger.hpp"

using namespace mapbarber;

int main(int argc, char** argv) {
    if (argc != 6) {
        std::fprintf(stderr, "usage: %s <frames folder or dataset[::sequence]> <first> <last> <1 | -1> <output folder>\n", argv[0]);
        return 2;
    }
    using clock = std::chrono::steady_clock;
    const auto start = clock::now();
    const auto document = session::Document::open(argv[1]);
    std::vector<std::size_t> shown;
    for (int frame = std::stoi(argv[2]); frame <= std::stoi(argv[3]); ++frame) shown.push_back(static_cast<std::size_t>(frame));
    session::LabelEditor editor(*document);
    editor.show(shown);
    labels::AutoBoxes auto_boxes(editor);
    const auto opened = clock::now();
    const auto summary = auto_boxes.track(std::stoi(argv[4]));
    const auto done = clock::now();
    const std::filesystem::path out = argv[5];
    std::filesystem::create_directories(out / "boxes");
    std::filesystem::create_directories(out / "labels");
    auto pending = nlohmann::ordered_json::object();
    for (const auto index : shown) {
        const std::string& name = document->name(index);
        const auto& frame = document->frame(index);
        std::vector<std::uint16_t> cls(frame.size());
        std::vector<std::uint32_t> inst(frame.size());
        pending[name] = nlohmann::ordered_json::array();
        for (std::size_t p = 0; p < frame.size(); ++p) {
            cls[p] = frame.cls(p), inst[p] = frame.object(p);
            if (frame.suggested(p)) pending[name].push_back(p);
        }
        labels::save_boxes(out / "boxes" / (name + ".json"), frame.boxes, document->classes(), name);
        io::write_label_file(out / "labels" / (name + ".label"), cls, inst);
    }
    std::ofstream(out / "pending.json") << labels::python_json(pending, -1);
    std::ifstream status("/proc/self/status");
    std::string line, peak;
    while (std::getline(status, line))
        if (line.rfind("VmHWM", 0) == 0) peak = line.substr(6);
    auto seconds = [](auto a, auto b) { return std::chrono::duration<double>(b - a).count(); };
    std::printf("C++: %zu frames, followed %zu (unsure %zu), lost %zu; open %.2f s, track %.2f s; booked peak %.1f MiB; peak RSS%s\n",
                shown.size(), summary.followed, summary.unsure, summary.lost, seconds(start, opened), seconds(opened, done),
                static_cast<double>(memory::Ledger::instance().peak()) / 1048576.0, peak.c_str());
    return summary.started ? 0 : 1;
}
