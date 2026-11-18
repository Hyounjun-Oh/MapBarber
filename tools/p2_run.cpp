// P2 on a real scan: filters, voxels, ground, smart pick of every hand-labeled object and box fitting, timed, with
// the memory booked — results as JSON (to compare with the Python version) and a top view as PNG.
//
//   p2_run <KITTI raw drive> <frame> <output folder>
//
// The drive is only read. Labels and boxes are the drive's own labels/<frame>.label and boxes/<frame>.json.
#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <numeric>
#include <string>

#include "mapbarber/algo/box_fit.hpp"
#include "mapbarber/algo/filters.hpp"
#include "mapbarber/algo/ground.hpp"
#include "mapbarber/algo/voxels.hpp"
#include "mapbarber/frames/sequence.hpp"
#include "mapbarber/io/label_io.hpp"
#include "mapbarber/labels/box_io.hpp"
#include "mapbarber/memory/ledger.hpp"
#include "mapbarber/spatial/kdtree.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using json = nlohmann::ordered_json;

namespace {

double rss_mib(const char* key) {
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line))
        if (line.rfind(key, 0) == 0) return std::stod(line.substr(line.find(':') + 1)) / 1024.0;
    return 0;
}

struct Clock {
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    double seconds() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); }
};

// ---- a small PNG writer (RGB, zlib)
void put32(std::string& out, std::uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out += static_cast<char>((v >> s) & 0xFF);
}
void chunk(std::string& out, const char* type, const std::string& data) {
    put32(out, static_cast<std::uint32_t>(data.size()));
    const std::string body = std::string(type, 4) + data;
    out += body;
    put32(out, static_cast<std::uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(body.data()), static_cast<uInt>(body.size()))));
}
void write_png(const fs::path& path, int width, int height, const std::vector<std::uint8_t>& rgb) {
    std::string raw;
    for (int y = 0; y < height; ++y) {
        raw += '\0';
        raw.append(reinterpret_cast<const char*>(&rgb[static_cast<std::size_t>(y) * width * 3]), static_cast<std::size_t>(width) * 3);
    }
    uLongf size = compressBound(static_cast<uLong>(raw.size()));
    std::string packed(size, '\0');
    compress2(reinterpret_cast<Bytef*>(packed.data()), &size, reinterpret_cast<const Bytef*>(raw.data()), static_cast<uLong>(raw.size()), 6);
    packed.resize(size);
    std::string header;
    put32(header, static_cast<std::uint32_t>(width)), put32(header, static_cast<std::uint32_t>(height));
    header += std::string("\x08\x02\x00\x00\x00", 5);
    std::string png = "\x89PNG\r\n\x1a\n";
    chunk(png, "IHDR", header), chunk(png, "IDAT", packed), chunk(png, "IEND", "");
    std::ofstream(path, std::ios::binary) << png;
}

struct Canvas {
    int size = 1100;
    double metres = 70.0;  // shown around the sensor: x right, y up
    std::vector<std::uint8_t> rgb = std::vector<std::uint8_t>(1100 * 1100 * 3, 18);
    bool to_pixel(double x, double y, int& px, int& py) const {
        px = static_cast<int>((x + metres / 2) / metres * size), py = static_cast<int>((metres / 2 - y) / metres * size);
        return px >= 0 && py >= 0 && px < size && py < size;
    }
    void dot(double x, double y, std::array<int, 3> c, int radius = 0) {
        int px, py;
        if (!to_pixel(x, y, px, py)) return;
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dx = -radius; dx <= radius; ++dx) {
                const int qx = px + dx, qy = py + dy;
                if (qx < 0 || qy < 0 || qx >= size || qy >= size) continue;
                auto* p = &rgb[(static_cast<std::size_t>(qy) * size + qx) * 3];
                p[0] = static_cast<std::uint8_t>(c[0]), p[1] = static_cast<std::uint8_t>(c[1]), p[2] = static_cast<std::uint8_t>(c[2]);
            }
    }
    void line(double x0, double y0, double x1, double y1, std::array<int, 3> c) {
        const int steps = static_cast<int>(std::hypot(x1 - x0, y1 - y0) / metres * size * 2) + 1;
        for (int i = 0; i <= steps; ++i) dot(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, c, 0);
    }
    void box(const std::array<double, 3>& centre, const std::array<double, 3>& size_m, double yaw, std::array<int, 3> c) {
        const double ca = std::cos(yaw), sa = std::sin(yaw);
        double corner[4][2];
        const double sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
        for (int i = 0; i < 4; ++i) {
            const double u = sx[i] * size_m[0] / 2, v = sy[i] * size_m[1] / 2;
            corner[i][0] = centre[0] + ca * u - sa * v, corner[i][1] = centre[1] + sa * u + ca * v;
        }
        for (int i = 0; i < 4; ++i) line(corner[i][0], corner[i][1], corner[(i + 1) % 4][0], corner[(i + 1) % 4][1], c);
    }
};

double angle_gap(double a, double b) {  // boxes are the same turned half round
    return std::abs(std::remainder(a - b, M_PI));
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: %s <KITTI raw drive> <frame> <output folder>\n", argv[0]);
        return 2;
    }
    const frames::Sequence sequence(argv[1]);
    const std::size_t frame = std::stoul(argv[2]);
    const fs::path out_dir = argv[3];
    fs::create_directories(out_dir);
    json result;
    json timing = json::object();
    Clock total;

    Clock step;
    const auto scan = sequence.scan(frame);
    std::vector<double> xyz(scan.size() * 3);
    for (std::size_t p = 0; p < scan.size(); ++p) xyz[3 * p] = scan.points()[p].x, xyz[3 * p + 1] = scan.points()[p].y, xyz[3 * p + 2] = scan.points()[p].z;
    const auto labels = io::read_label_file(sequence.label_path(frame), scan.size());
    const auto classes = labels::ClassList::load(sequence.class_file());
    const auto truth = labels::load_boxes(sequence.box_path(frame));
    timing["read"] = step.seconds();
    result["points"] = scan.size();

    step = Clock();
    result["voxels_0.1"] = algo::voxelize(xyz, 0.1).size();
    timing["voxelize"] = step.seconds();
    step = Clock();
    result["outliers"] = algo::statistical_outliers(xyz, 16, 2.0).size();
    timing["statistical_outliers"] = step.seconds();
    step = Clock();
    result["sparse"] = algo::sparse_points(xyz, 0.1, 4).size();
    timing["sparse_points"] = step.seconds();
    step = Clock();
    result["thinned_away_0.05"] = algo::downsample_surplus(xyz, 0.05).size();
    timing["downsample"] = step.seconds();
    step = Clock();
    const auto ground = algo::ground(xyz, {0.5, 15.0, 0.15, 0.05});
    timing["ground"] = step.seconds();
    result["ground"] = std::count(ground.begin(), ground.end(), true);

    // every hand-labeled object: click the point nearest its centre, pick, compare with the labels; fit a box
    std::map<std::uint32_t, std::vector<std::int64_t>> objects;
    for (std::size_t p = 0; p < scan.size(); ++p)
        if (labels.inst[p]) objects[labels.inst[p]].push_back(static_cast<std::int64_t>(p));
    const spatial::KdTree tree(xyz);
    algo::SmartSettings smart;
    smart.gap = 0.3;  // the editor's settings for frame sequences
    json picks = json::array();
    Canvas canvas;
    for (std::size_t p = 0; p < scan.size(); ++p)
        canvas.dot(xyz[3 * p], xyz[3 * p + 1], ground[p] ? std::array<int, 3>{60, 66, 58} : std::array<int, 3>{150, 150, 150});
    double pick_seconds = 0, fit_seconds = 0;
    for (const auto& [number, members] : objects) {
        double c[3] = {0, 0, 0};
        for (const auto m : members)
            for (int a = 0; a < 3; ++a) c[a] += xyz[3 * static_cast<std::size_t>(m) + a] / static_cast<double>(members.size());
        std::int64_t click = members[0];
        double best = INFINITY;
        for (const auto m : members) {
            const double d = std::pow(xyz[3 * m] - c[0], 2) + std::pow(xyz[3 * m + 1] - c[1], 2) + std::pow(xyz[3 * m + 2] - c[2], 2);
            if (d < best) best = d, click = m;
        }
        step = Clock();
        const auto near_u32 = tree.within(&xyz[3 * static_cast<std::size_t>(click)], smart.reach);
        const std::vector<std::int64_t> near(near_u32.begin(), near_u32.end());
        const auto local = algo::gather(xyz, near);
        const auto seed = static_cast<std::size_t>(std::lower_bound(near.begin(), near.end(), click) - near.begin());
        std::vector<std::int64_t> picked;
        for (const auto i : algo::smart_pick_object(local, seed, smart)) picked.push_back(near[static_cast<std::size_t>(i)]);
        pick_seconds += step.seconds();
        std::sort(picked.begin(), picked.end());
        std::vector<std::int64_t> both;
        std::set_intersection(picked.begin(), picked.end(), members.begin(), members.end(), std::back_inserter(both));
        const std::uint16_t cls = labels.cls[static_cast<std::size_t>(members[0])];
        step = Clock();
        const auto box = algo::fit(algo::gather(xyz, members), 0.5);
        fit_seconds += step.seconds();
        json entry = {{"object", number}, {"class", classes.name(cls)}, {"labeled", members.size()}, {"picked", picked.size()},
                      {"agree", both.size()}, {"picked_points", picked},
                      {"box", {{"center", box.center}, {"size", box.size}, {"yaw", box.yaw}, {"stray", box.stray}}}};
        const auto same = std::find_if(truth.begin(), truth.end(), [&](const labels::Box& b) { return b.instance == number; });
        if (same != truth.end()) {
            entry["vs_hand_box"] = {{"centre_offset_m", std::hypot(same->center[0] - box.center[0], same->center[1] - box.center[1])},
                                    {"size_ratio", box.size[0] * box.size[1] * box.size[2] / (same->size[0] * same->size[1] * same->size[2])},
                                    {"yaw_gap_deg", angle_gap(box.yaw, same->yaw) * 180 / M_PI}};
            canvas.box(same->center, same->size, same->yaw, {255, 255, 255});
        }
        const auto hue = labels::shade(number);
        for (const auto i : picked) canvas.dot(xyz[3 * i], xyz[3 * i + 1], {hue[0], hue[1], hue[2]}, 1);
        canvas.box(box.center, box.size, box.yaw, {255, 210, 40});
        picks.push_back(entry);
    }
    timing["smart_pick_all_objects"] = pick_seconds;
    timing["box_fit_all_objects"] = fit_seconds;
    timing["total"] = total.seconds();
    result["objects"] = picks;
    result["seconds"] = timing;
    result["memory"] = {{"peak_booked_mib", static_cast<double>(memory::Ledger::instance().peak()) / 1048576.0},
                        {"peak_rss_mib", rss_mib("VmHWM")}};
    std::ofstream(out_dir / "cpp_result.json") << result.dump(1);
    write_png(out_dir / "cpp_top_view.png", canvas.size, canvas.size, canvas.rgb);
    std::printf("%s\n", result.dump(1).substr(0, 600).c_str());
    return 0;
}
