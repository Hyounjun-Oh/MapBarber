// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/frames/sequence.hpp"

#include <Eigen/Dense>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>

#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/label_io.hpp"
#include "mapbarber/io/text.hpp"

namespace mapbarber::frames {

namespace fs = std::filesystem;

namespace {
constexpr const char* kFrameExtensions[] = {".bin", ".pcd", ".ply", ".las", ".laz", ".xyz", ".npy"};
constexpr const char* kPoseNames[] = {"poses.txt", "poses.tum", "trajectory.txt", "trajectory.tum", "poses.csv"};

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}
bool is_frame(const std::string& name) {
    if (name.empty() || name.front() == '.') return false;
    const std::string low = lower(name);
    return std::any_of(std::begin(kFrameExtensions), std::end(kFrameExtensions), [&](const char* ext) { return low.ends_with(ext); });
}
bool is_dir(const fs::path& path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
}
bool is_file(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}
}  // namespace

std::string_view layout_name(Layout layout) noexcept {
    switch (layout) {
        case Layout::Kitti: return "kitti";
        case Layout::KittiRaw: return "kitti raw";
        case Layout::Folder: return "folder";
        case Layout::KittiObject: return "kitti object";
        case Layout::KittiTracking: return "kitti tracking";
        case Layout::NuScenes: return "nuscenes";
        case Layout::Argoverse2: return "argoverse2";
    }
    return "folder";
}

void Sequence::list_frames(const fs::path& scan_folder) {
    scan_folder_ = scan_folder;
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(scan_folder_))
        if (is_frame(entry.path().filename().string())) names.push_back(entry.path().filename().string());
    std::stable_sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return natural_less(a, b); });
    if (names.empty()) throw std::runtime_error("the folder holds no point cloud frames");
    paths_.clear(), names_.clear();
    for (const auto& name : names) {
        paths_.push_back(scan_folder_ / name);
        const std::string low = lower(name);
        names_.push_back(low.ends_with(".pcd.bin") ? name.substr(0, name.size() - 8) : fs::path(name).stem().string());
    }
}

KittiCalibration Sequence::kitti_calibration(std::optional<std::size_t>) const { return recording_calibration(folder_); }
std::vector<labels::Box> Sequence::ground_truth(std::size_t, labels::Resolver&) const { return {}; }
std::vector<std::vector<std::string>> Sequence::kept_rows(std::size_t) const { return {}; }
std::optional<std::array<int, 2>> Sequence::image_size(std::size_t) const { return std::nullopt; }
std::optional<fs::path> Sequence::image_path(std::size_t) const { return std::nullopt; }
bool Sequence::has_ground_truth(std::size_t) const { return !dataset_.empty(); }

bool Sequence::has_labels(std::size_t index) const {
    std::error_code ec;
    return !is_raw_scan(index) || fs::is_regular_file(label_path(index), ec);  // other files may carry label fields
}

io::Labels Sequence::labels(std::size_t index) const {
    const auto table = load(index);
    std::error_code ec;
    if (fs::is_regular_file(label_path(index), ec)) return io::read_label_file(label_path(index), table.size());
    io::Labels out = io::table_labels(table);
    if (out.cls.empty()) out.cls = memory::Buffer<std::uint16_t>::zeros(table.size(), memory::Category::Labels);
    if (out.inst.empty()) out.inst = memory::Buffer<std::uint32_t>::zeros(table.size(), memory::Category::Labels);
    return out;
}

Sequence::Sequence(const fs::path& given) {
    fs::path folder = fs::absolute(given).lexically_normal();
    if (folder.filename().empty()) folder = folder.parent_path();
    if (folder.filename() == "data" && folder.parent_path().filename() == "velodyne_points") folder = folder.parent_path().parent_path();
    else if (folder.filename() == "velodyne_points") folder = folder.parent_path();
    folder_ = folder;
    scan_folder_ = folder;
    for (const fs::path& candidate : {folder / "velodyne", folder / "velodyne_points" / "data"})
        if (is_dir(candidate)) {
            scan_folder_ = candidate;
            break;
        }
    list_frames(scan_folder_);
    title_ = folder_.filename().string();
    layout_ = scan_folder_.filename() == "velodyne" && scan_folder_ != folder_ ? Layout::Kitti
              : scan_folder_ != folder_                                       ? Layout::KittiRaw
                                                                              : Layout::Folder;
    work_folder_ = folder_;
    for (const fs::path& base : {scan_folder_, folder_, folder_.parent_path()}) {
        const auto found = std::find_if(std::begin(kPoseNames), std::end(kPoseNames), [&](const char* n) { return is_file(base / n); });
        if (found != std::end(kPoseNames)) {
            use_poses(base / *found);
            break;
        }
    }
    if (!poses_) {
        poses_ = gnss();
        if (poses_) pose_source_ = "oxts";
    }
}

void Sequence::use_poses(const fs::path& path) {
    auto file = read_poses(path, path.parent_path() / "calib.txt");
    std::vector<double> stamps;
    bool every_name_timed = true;
    for (const auto& name : names_) {
        const auto t = name_time(name);
        every_name_timed = every_name_timed && t.has_value();
        stamps.push_back(t.value_or(0));
    }
    if (file.times && every_name_timed && file.times->size() > 1) {
        const auto [low, high] = std::minmax_element(file.times->begin(), file.times->end());
        const double span = std::max(*high - *low, 1e-9);
        if (std::all_of(stamps.begin(), stamps.end(), [&](double s) { return *low - 0.1 * span <= s && s <= *high + 0.1 * span; })) {
            poses_ = interpolate(file.poses, *file.times, stamps);
            pose_source_ = path.filename().string();
            return;
        }
    }
    if (file.poses.size() < paths_.size())
        throw std::runtime_error(path.filename().string() + " holds " + std::to_string(file.poses.size()) + " poses for " +
                                 std::to_string(paths_.size()) + " frames, and the frame names carry no times to match them by");
    file.poses.resize(paths_.size());
    poses_ = std::move(file.poses);
    pose_source_ = path.filename().string();
}

std::optional<Poses> Sequence::gnss() const {
    const fs::path data = folder_ / "oxts" / "data";
    if (!is_dir(data)) return std::nullopt;
    std::vector<std::vector<double>> rows;
    for (const auto& name : names_) {
        std::ifstream in(data / (name + ".txt"));
        if (!in) return std::nullopt;
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::vector<double> row;
        for (const auto word : io::text::split(text))
            if (const auto v = io::text::to_double(word)) row.push_back(*v);
        if (row.size() < 6) throw std::runtime_error((data / (name + ".txt")).string() + " holds fewer than 6 numbers");
        row.resize(6);
        rows.push_back(std::move(row));
    }
    Poses poses = gnss_poses(rows);
    for (const fs::path& base : {folder_, folder_.parent_path()}) {
        if (!is_file(base / "calib_imu_to_velo.txt")) continue;
        if (const auto link = read_rigid(base / "calib_imu_to_velo.txt")) {
            const Pose to_imu = link->inverse();
            for (auto& pose : poses) pose = pose * to_imu;
            const Pose back = poses[0].inverse();
            for (auto& pose : poses) pose = back * pose;
        }
        break;
    }
    return poses;
}

fs::path Sequence::label_path(std::size_t index) const {
    if (is_raw_scan(index)) {
        const fs::path base = scan_folder_ != work_folder_ ? work_folder_ / "labels" : work_folder_;
        return base / (names_[index] + ".label");
    }
    return fs::path(paths_[index].string() + ".labels.npz");
}

fs::path Sequence::box_path(std::size_t index) const { return work_folder_ / "boxes" / (names_[index] + ".json"); }

bool Sequence::is_raw_scan(std::size_t index) const { return lower(paths_[index].extension().string()) == ".bin"; }

io::KittiScan Sequence::scan(std::size_t index) const {
    if (!is_raw_scan(index) || lower(paths_[index].filename().string()).ends_with(".pcd.bin"))
        throw std::runtime_error(paths_[index].string() + " is not a KITTI x y z intensity scan; read it with load()");
    return io::KittiScan::open(paths_[index]);
}

io::RecordTable Sequence::load(std::size_t index) const { return io::read_cloud(paths_[index]); }

}  // namespace mapbarber::frames
