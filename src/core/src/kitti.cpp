// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/datasets/kitti.hpp"

#include <Eigen/Dense>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <stdexcept>

#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/labels/boxes.hpp"
#include "mapbarber/io/text.hpp"

namespace mapbarber::datasets::kitti {

namespace fs = std::filesystem;
using json = nlohmann::ordered_json;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kNear = 0.1;
constexpr const char* kDontCare = "DontCare";
const int kEdges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};

bool is_dir(const fs::path& p) { std::error_code ec; return fs::is_directory(p, ec); }
bool is_file(const fs::path& p) { std::error_code ec; return fs::is_regular_file(p, ec); }

double wrap(double angle) {  // (angle + pi) % (2 pi) - pi, Python's modulo
    double m = std::fmod(angle + kPi, 2 * kPi);
    if (m < 0) m += 2 * kPi;
    return m - kPi;
}

std::string fixed(double value, int decimals) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", decimals, value);
    return text;
}

std::string token_of(const std::string& name) {  // "_".join(name.split()) or "object"
    std::string out;
    for (const auto word : io::text::split(name)) out += (out.empty() ? "" : "_") + std::string(word);
    return out.empty() ? "object" : out;
}

Row fields_of(const labels::Box& box, const labels::ClassList& classes, const Eigen::Matrix4d& link,
              const std::optional<frames::KittiCalibration>& calib, std::optional<std::array<int, 2>> size, int decimals) {
    if (labels::untouched(box, "kitti")) return box.extra["source"]["fields"].get<Row>();
    // what a box was read from: an object; a box made through the MCP tools says only "mcp"
    const json* source = box.extra.contains("source") && box.extra["source"].is_object() ? &box.extra["source"] : nullptr;
    const bool from_kitti = source && source->value("format", "") == "kitti" && source->contains("fields");
    const Row own = from_kitti ? (*source)["fields"].get<Row>() : Row{};
    const std::string name = classes.name(box.cls);
    std::string kind;
    if (!own.empty() && source->contains("class") && (*source)["class"] == box.cls) kind = own[0];
    else kind = labels::target_name(name, "kitti").value_or(token_of(name));
    const auto cam = to_camera(box, link);  // h w l x y z ry
    const double alpha = wrap(cam[6] - std::atan2(cam[3], cam[5]));
    std::optional<std::array<double, 4>> area;
    if (calib && frames::has_camera(*calib)) area = image_box(box, link, *calib, size);
    Row out = {kind, own.empty() ? fixed(0, decimals) : own[1], own.empty() ? std::string("0") : own[2], fixed(alpha, decimals)};
    for (const double v : area.value_or(std::array<double, 4>{0, 0, 0, 0})) out.push_back(fixed(v, decimals));
    for (int i = 0; i < 6; ++i) out.push_back(fixed(cam[static_cast<std::size_t>(i)], decimals));
    out.push_back(fixed(wrap(cam[6]), decimals));
    return out;
}

std::string joined(const Row& tokens, std::size_t count = std::string::npos) {
    std::string out;
    for (std::size_t i = 0; i < tokens.size() && i < count; ++i) out += (i ? " " : "") + tokens[i];
    return out;
}

// ---- a minimal XML reader for tracklet files: elements with text, attributes and declarations skipped
struct Node {
    std::string tag, text;
    std::vector<Node> children;
    const Node* child(std::string_view name) const {
        for (const auto& c : children)
            if (c.tag == name) return &c;
        return nullptr;
    }
};

class Xml {
public:
    explicit Xml(std::string data) : data_(std::move(data)) {}
    Node document() {
        Node root;
        root.tag = "#document";
        while (skip_misc()) root.children.push_back(element());
        return root;
    }

private:
    [[noreturn]] void fail() const { throw std::runtime_error("the tracklet file is not well-formed XML"); }
    bool skip_misc() {  // whitespace, <?...?>, <!...>, comments; true when an element starts here
        for (;;) {
            while (at_ < data_.size() && std::isspace(static_cast<unsigned char>(data_[at_]))) ++at_;
            if (at_ >= data_.size()) return false;
            if (data_.compare(at_, 4, "<!--") == 0) {
                const auto end = data_.find("-->", at_);
                if (end == std::string::npos) fail();
                at_ = end + 3;
            } else if (data_.compare(at_, 2, "<?") == 0 || data_.compare(at_, 2, "<!") == 0) {
                const auto end = data_.find('>', at_);
                if (end == std::string::npos) fail();
                at_ = end + 1;
            } else {
                return data_[at_] == '<';
            }
        }
    }
    Node element() {
        Node node;
        ++at_;  // '<'
        const std::size_t start = at_;
        while (at_ < data_.size() && !std::isspace(static_cast<unsigned char>(data_[at_])) && data_[at_] != '>' && data_[at_] != '/') ++at_;
        node.tag = data_.substr(start, at_ - start);
        const auto close = data_.find('>', at_);
        if (close == std::string::npos) fail();
        const bool empty = data_[close - 1] == '/';
        at_ = close + 1;
        if (empty) return node;
        for (;;) {
            const auto next = data_.find('<', at_);
            if (next == std::string::npos) fail();
            node.text += data_.substr(at_, next - at_);
            at_ = next;
            if (data_.compare(at_, 2, "</") == 0) {
                const auto end = data_.find('>', at_);
                if (end == std::string::npos) fail();
                at_ = end + 1;
                return node;
            }
            if (data_.compare(at_, 4, "<!--") == 0) {
                skip_misc();
                continue;
            }
            node.children.push_back(element());
        }
    }
    std::string data_;
    std::size_t at_ = 0;
};

const std::vector<std::string> kPoseFields = {"tx", "ty", "tz", "rx", "ry", "rz", "state", "occlusion", "occlusion_kf", "truncation",
                                              "amt_occlusion", "amt_occlusion_kf", "amt_border_l", "amt_border_r", "amt_border_kf"};

std::string shortest(double value) {  // Python's str(float) for writing tracklet sizes is "%.6f" — kept for clarity
    return fixed(value, 6);
}

}  // namespace

labels::ClassList class_list() {
    static const std::vector<std::pair<std::string, std::vector<int>>> types = {
        {"Car", {100, 150, 245}}, {"Van", {100, 230, 245}}, {"Truck", {80, 30, 180}}, {"Pedestrian", {255, 30, 30}},
        {"Person_sitting", {255, 140, 60}}, {"Cyclist", {255, 40, 200}}, {"Tram", {150, 60, 30}}, {"Misc", {255, 240, 150}}};
    labels::ClassList classes;
    for (std::size_t i = 0; i < types.size(); ++i) classes.set(static_cast<long>(i + 1), types[i].first, types[i].second);
    return classes;
}

Geometry from_camera(double h, double w, double l, double x, double y, double z, double ry, const Eigen::Matrix4d& link) {
    const Eigen::Matrix4d back = link.inverse();
    const Eigen::Vector4d bottom = back * Eigen::Vector4d(x, y, z, 1.0);
    const Eigen::Vector3d heading = back.block<3, 3>(0, 0) * Eigen::Vector3d(std::cos(ry), 0.0, -std::sin(ry));
    return {{bottom[0], bottom[1], bottom[2] + h / 2.0}, {l, w, h}, std::atan2(heading[1], heading[0])};
}

std::array<double, 7> to_camera(const labels::Box& box, const Eigen::Matrix4d& link) {
    const double length = box.size[0], width = box.size[1], height = box.size[2];
    const Eigen::Vector4d camera = link * Eigen::Vector4d(box.center[0], box.center[1], box.center[2] - height / 2.0, 1.0);
    const Eigen::Vector3d heading = link.block<3, 3>(0, 0) * Eigen::Vector3d(std::cos(box.yaw), std::sin(box.yaw), 0.0);
    return {height, width, length, camera[0], camera[1], camera[2], std::atan2(-heading[2], heading[0])};
}

std::array<int, 2> image_size(const frames::KittiCalibration& calib, std::optional<std::array<int, 2>> size) {
    if (size) return *size;
    if (calib.s_rect_02) return {static_cast<int>(std::nearbyint((*calib.s_rect_02)[0])), static_cast<int>(std::nearbyint((*calib.s_rect_02)[1]))};
    return {static_cast<int>(std::nearbyint(2 * calib.P[2](0, 2))), static_cast<int>(std::nearbyint(2 * calib.P[2](1, 2)))};
}

std::optional<std::array<double, 4>> image_box(const labels::Box& box, const Eigen::Matrix4d& link,
                                               const frames::KittiCalibration& calib, std::optional<std::array<int, 2>> size) {
    const auto points = labels::corners(box);
    std::array<Eigen::Vector3d, 8> camera;
    for (std::size_t i = 0; i < 8; ++i) camera[i] = (link * Eigen::Vector4d(points[i][0], points[i][1], points[i][2], 1.0)).head<3>();
    std::vector<Eigen::Vector3d> kept;
    for (const auto& p : camera)
        if (p[2] >= kNear) kept.push_back(p);
    for (const auto& edge : kEdges) {
        const auto& a = camera[static_cast<std::size_t>(edge[0])];
        const auto& b = camera[static_cast<std::size_t>(edge[1])];
        if ((a[2] - kNear) * (b[2] - kNear) < 0) kept.push_back(a + (b - a) * (kNear - a[2]) / (b[2] - a[2]));
    }
    if (kept.empty()) return std::nullopt;
    double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (const auto& p : kept) {
        const Eigen::Vector3d pixel = calib.P[2] * Eigen::Vector4d(p[0], p[1], p[2], 1.0);
        const double u = pixel[0] / pixel[2], v = pixel[1] / pixel[2];
        left = std::min(left, u), right = std::max(right, u), top = std::min(top, v), bottom = std::max(bottom, v);
    }
    const auto [width, height] = image_size(calib, size);
    left = std::clamp(left, 0.0, static_cast<double>(width - 1)), right = std::clamp(right, 0.0, static_cast<double>(width - 1));
    top = std::clamp(top, 0.0, static_cast<double>(height - 1)), bottom = std::clamp(bottom, 0.0, static_cast<double>(height - 1));
    if (right <= left || bottom <= top) return std::nullopt;
    return std::array<double, 4>{left, top, right, bottom};
}

std::optional<std::array<int, 2>> png_size(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    unsigned char head[24];
    if (!in || !in.read(reinterpret_cast<char*>(head), 24)) return std::nullopt;
    if (std::string(reinterpret_cast<char*>(head), 8) != std::string("\x89PNG\r\n\x1a\n", 8)) return std::nullopt;
    auto be = [&](int at) { return static_cast<int>((head[at] << 24) | (head[at + 1] << 16) | (head[at + 2] << 8) | head[at + 3]); };
    return std::array<int, 2>{be(16), be(20)};
}

std::vector<Row> read_rows(const fs::path& path) {
    std::vector<Row> out;
    std::ifstream in(path);
    if (!in) return out;
    for (std::string line; std::getline(in, line);) {
        Row tokens;
        for (const auto word : io::text::split(line)) tokens.emplace_back(word);
        if (tokens.size() >= 15) out.push_back(std::move(tokens));
    }
    return out;
}

std::vector<labels::Box> boxes_from(const std::vector<Row>& rows, const Eigen::Matrix4d& link, labels::Resolver& resolve,
                                    const std::vector<int>* tracks) {
    std::vector<labels::Box> out;
    int spare = tracks && !tracks->empty() ? *std::max_element(tracks->begin(), tracks->end()) + 2 : 1;
    for (std::size_t number = 0; number < rows.size(); ++number) {
        const Row& tokens = rows[number];
        if (tokens[0] == kDontCare) continue;
        double v[7];
        for (int i = 0; i < 7; ++i) v[i] = *io::text::to_double(tokens[static_cast<std::size_t>(8 + i)]);
        const auto g = from_camera(v[0], v[1], v[2], v[3], v[4], v[5], v[6], link);
        const int track = tracks && !tracks->empty() ? (*tracks)[number] : -1;
        labels::Box box;
        box.instance = track >= 0 ? static_cast<std::uint32_t>(track + 1) : static_cast<std::uint32_t>(spare++);
        box.cls = resolve(tokens[0]);
        box.center = g.center, box.size = g.size, box.yaw = g.yaw;
        json fields = json::object();
        fields["fields"] = Row(tokens.begin(), tokens.begin() + 15);
        if (tracks && !tracks->empty()) fields["track"] = track;
        out.push_back(labels::boxed(box, "kitti", std::move(fields), box.cls));
    }
    return out;
}

void write_objects(const fs::path& path, const std::vector<labels::Box>& boxes, const labels::ClassList& classes,
                   const std::optional<frames::KittiCalibration>& calib, const std::vector<Row>& kept, std::optional<std::array<int, 2>> size) {
    const Eigen::Matrix4d link = calib ? frames::rectified(*calib) : frames::rectified(frames::default_calibration());
    io::write_replacing(path, [&](std::ostream& out) {
        for (const auto& box : boxes) out << joined(fields_of(box, classes, link, calib, size, 2)) << '\n';
        for (const auto& tokens : kept) out << joined(tokens, 15) << '\n';
    });
}

void write_tracking(const fs::path& path, const std::vector<std::pair<int, labels::Box>>& rows, const labels::ClassList& classes,
                    const std::optional<frames::KittiCalibration>& calib, const std::vector<std::pair<int, Row>>& kept,
                    std::optional<std::array<int, 2>> size) {
    const Eigen::Matrix4d link = calib ? frames::rectified(*calib) : frames::rectified(frames::default_calibration());
    struct Line { int frame, kind; std::string text; };
    std::vector<Line> lines;
    for (const auto& [frame, box] : rows) {
        const long track = box.instance ? static_cast<long>(box.instance) - 1 : -1;
        Row tokens = {std::to_string(frame), std::to_string(track)};
        const Row fields = fields_of(box, classes, link, calib, size, 6);
        tokens.insert(tokens.end(), fields.begin(), fields.end());
        lines.push_back({frame, 0, joined(tokens)});
    }
    for (const auto& [frame, row] : kept) {
        Row tokens = {std::to_string(frame), "-1"};
        tokens.insert(tokens.end(), row.begin(), row.begin() + std::min<std::ptrdiff_t>(15, static_cast<std::ptrdiff_t>(row.size())));
        lines.push_back({frame, 1, joined(tokens)});
    }
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return std::tie(a.frame, a.kind) < std::tie(b.frame, b.kind); });
    io::write_replacing(path, [&](std::ostream& out) {
        for (const auto& line : lines) out << line.text << '\n';
    });
}

std::vector<Tracklet> read_tracklets(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    Xml xml(std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
    const Node document = xml.document();
    const Node* root = document.children.empty() ? nullptr : &document.children.front();
    const Node* items = root ? root->child("tracklets") : nullptr;
    std::vector<Tracklet> out;
    if (!items) return out;
    for (const auto& item : items->children) {
        if (item.tag != "item") continue;
        Tracklet t;
        t.type = item.child("objectType") ? item.child("objectType")->text : "";
        for (int i = 0; i < 3; ++i) t.hwl[static_cast<std::size_t>(i)] = *io::text::to_double(item.child(i == 0 ? "h" : i == 1 ? "w" : "l")->text);
        t.first_frame = std::stoi(item.child("first_frame")->text);
        if (const Node* poses = item.child("poses"))
            for (const auto& pose : poses->children) {
                if (pose.tag != "item") continue;
                std::vector<std::pair<std::string, std::string>> fields;
                for (const auto& field : pose.children) fields.emplace_back(field.tag, field.text);
                t.poses.push_back(std::move(fields));
            }
        out.push_back(std::move(t));
    }
    return out;
}

void write_tracklets(const fs::path& path, const std::vector<std::pair<int, labels::Box>>& rows, const labels::ClassList& classes) {
    std::vector<std::pair<int, labels::Box>> ordered = rows;
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    // tracks keyed by (object number or a fresh negative one, class), in order of first appearance
    std::vector<std::pair<std::pair<long, std::uint16_t>, std::vector<std::pair<int, labels::Box>>>> tracks;
    for (const auto& [frame, box] : ordered) {
        const long number = box.instance ? static_cast<long>(box.instance) : -static_cast<long>(tracks.size() + 1);
        const auto key = std::make_pair(number, box.cls);
        auto it = std::find_if(tracks.begin(), tracks.end(), [&](const auto& t) { return t.first == key; });
        if (it == tracks.end()) tracks.push_back({key, {}}), it = tracks.end() - 1;
        it->second.push_back({frame, box});
    }
    std::stable_sort(tracks.begin(), tracks.end(), [](const auto& a, const auto& b) { return a.second[0].first < b.second[0].first; });
    std::vector<std::vector<std::pair<int, labels::Box>>> pieces;
    for (const auto& [_, found] : tracks) {
        std::size_t start = 0;
        for (std::size_t i = 1; i <= found.size(); ++i)
            if (i == found.size() || found[i].first != found[i - 1].first + 1) {
                pieces.emplace_back(found.begin() + static_cast<std::ptrdiff_t>(start), found.begin() + static_cast<std::ptrdiff_t>(i));
                start = i;
            }
    }
    std::string text = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\" ?>\n<!DOCTYPE boost_serialization>\n"
                       "<boost_serialization signature=\"serialization::archive\" version=\"9\">\n"
                       "<tracklets class_id=\"0\" tracking_level=\"0\" version=\"0\">\n\t<count>" + std::to_string(pieces.size()) +
                       "</count>\n\t<item_version>1</item_version>\n";
    for (std::size_t number = 0; number < pieces.size(); ++number) {
        const auto& piece = pieces[number];
        const labels::Box& first = piece[0].second;
        const json* source = first.extra.contains("source") && first.extra["source"].is_object() ? &first.extra["source"] : nullptr;
        const std::string name = classes.name(first.cls);
        std::string kind;
        if (source && source->value("format", "") == "kitti raw" && source->contains("class") && (*source)["class"] == first.cls)
            kind = (*source)["type"].get<std::string>();
        else
            kind = labels::target_name(name, "kitti").value_or(token_of(name));
        const double length = first.size[0], width = first.size[1], height = first.size[2];
        text += std::string("\t<item") + (number == 0 ? " class_id=\"1\" tracking_level=\"0\" version=\"1\"" : "") + ">\n";
        text += "\t\t<objectType>" + kind + "</objectType>\n\t\t<h>" + shortest(height) + "</h>\n\t\t<w>" + shortest(width) +
                "</w>\n\t\t<l>" + shortest(length) + "</l>\n\t\t<first_frame>" + std::to_string(piece[0].first) + "</first_frame>\n";
        text += std::string("\t\t<poses") + (number == 0 ? " class_id=\"2\" tracking_level=\"0\" version=\"0\"" : "") + ">\n";
        text += "\t\t\t<count>" + std::to_string(piece.size()) + "</count>\n\t\t\t<item_version>2</item_version>\n";
        for (std::size_t step = 0; step < piece.size(); ++step) {
            const labels::Box& box = piece[step].second;
            std::map<std::string, std::string> values;
            const json* own = box.extra.contains("source") ? &box.extra["source"] : nullptr;
            if (labels::untouched(box, "kitti raw") && own->contains("pose")) {
                for (const auto& [key, value] : (*own)["pose"].items()) values[key] = value.get<std::string>();
            } else {
                for (const auto& key : kPoseFields) values[key] = "0";
                values["tx"] = fixed(box.center[0], 6), values["ty"] = fixed(box.center[1], 6);
                values["tz"] = fixed(box.center[2] - height / 2.0, 6), values["rz"] = fixed(box.yaw, 6);
                values["state"] = "1", values["occlusion_kf"] = "1", values["amt_occlusion_kf"] = "-1", values["amt_border_kf"] = "-1";
            }
            text += std::string("\t\t\t<item") + (number == 0 && step == 0 ? " class_id=\"3\" tracking_level=\"0\" version=\"2\"" : "") + ">\n";
            for (const auto& key : kPoseFields) text += "\t\t\t\t<" + key + ">" + (values.count(key) ? values[key] : "0") + "</" + key + ">\n";
            text += "\t\t\t</item>\n";
        }
        text += "\t\t</poses>\n\t\t<finished>1</finished>\n\t</item>\n";
    }
    text += "</tracklets>\n</boost_serialization>\n";
    io::write_replacing(path, [&](std::ostream& out) { out << text; });
}

// ---- sequences

namespace {
const std::regex kPart(R"(^\d{4}$)");
bool has_bin(const fs::path& folder) {
    if (!is_dir(folder)) return false;
    for (const auto& entry : fs::directory_iterator(folder)) {
        std::string name = entry.path().filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name.ends_with(".bin")) return true;
    }
    return false;
}
}  // namespace

std::optional<Found> find(const fs::path& given) {
    fs::path folder = given;
    const fs::path base = folder.parent_path();
    const std::string name = folder.filename().string();
    std::optional<std::string> chosen;
    if (std::regex_match(name, kPart) && base.filename() == "velodyne") folder = base.parent_path(), chosen = name;
    else if (name == "velodyne" && is_dir(base / "calib")) folder = base;
    const fs::path scans = folder / "velodyne";
    if (is_dir(scans)) {
        std::vector<std::string> parts;
        for (const auto& entry : fs::directory_iterator(scans)) {
            const std::string entry_name = entry.path().filename().string();
            if (std::regex_match(entry_name, kPart) && is_dir(entry.path())) parts.push_back(entry_name);
        }
        std::sort(parts.begin(), parts.end());
        if (!parts.empty() && (is_dir(folder / "label_02") || is_dir(folder / "calib"))) return Found{folder, parts, chosen};
        if (has_bin(scans) && is_dir(folder / "calib")) return Found{folder, {}, std::nullopt};
    }
    const fs::path drive = name == "velodyne_points" ? folder.parent_path() : folder;
    if (is_file(drive / "tracklet_labels.xml") && is_dir(drive / "velodyne_points")) return Found{drive, {}, std::nullopt};
    return std::nullopt;
}

std::unique_ptr<frames::Sequence> load(const fs::path& root, const std::optional<std::string>& part) {
    if (part) return std::make_unique<TrackingSequence>(root, *part);
    if (is_file(root / "tracklet_labels.xml")) return std::make_unique<RawSequence>(root);
    return std::make_unique<ObjectSequence>(root);
}

ObjectSequence::ObjectSequence(const fs::path& root) : frames::Sequence(root) {
    dataset_ = "KITTI object", layout_ = frames::Layout::KittiObject, title_ = "KITTI object " + folder_.filename().string();
    poses_.reset(), pose_source_.clear();
}

frames::KittiCalibration ObjectSequence::kitti_calibration(std::optional<std::size_t> index) const {
    const fs::path path = folder_ / "calib" / (names_[index.value_or(0)] + ".txt");
    return is_file(path) ? frames::read_calibration_file(path) : frames::default_calibration();
}

std::optional<std::array<int, 2>> ObjectSequence::image_size(std::size_t index) const {
    return png_size(folder_ / "image_2" / (names_[index] + ".png"));
}

std::optional<fs::path> ObjectSequence::image_path(std::size_t index) const { return folder_ / "image_2" / (names_[index] + ".png"); }

bool ObjectSequence::has_ground_truth(std::size_t index) const { return is_file(folder_ / "label_2" / (names_[index] + ".txt")); }

std::vector<labels::Box> ObjectSequence::ground_truth(std::size_t index, labels::Resolver& resolve) const {
    return boxes_from(read_rows(folder_ / "label_2" / (names_[index] + ".txt")), frames::rectified(kitti_calibration(index)), resolve);
}

std::vector<Row> ObjectSequence::kept_rows(std::size_t index) const {
    std::vector<Row> out;
    for (auto& tokens : read_rows(folder_ / "label_2" / (names_[index] + ".txt")))
        if (tokens[0] == kDontCare) out.push_back(std::move(tokens));
    return out;
}

TrackingSequence::TrackingSequence(const fs::path& root, const std::string& part)
    : frames::Sequence(root / "velodyne" / part), root_(root), part_(part) {
    dataset_ = "KITTI tracking", layout_ = frames::Layout::KittiTracking, title_ = "KITTI tracking " + part;
    work_folder_ = root / "mapbarber" / part;
    const fs::path calib_path = root / "calib" / (part + ".txt");
    calib_ = is_file(calib_path) ? frames::read_calibration_file(calib_path) : frames::default_calibration();
    poses_.reset(), pose_source_.clear();
    const fs::path oxts = root / "oxts" / (part + ".txt");
    if (!is_file(oxts)) return;
    std::vector<std::vector<double>> rows;
    std::ifstream in(oxts);
    for (std::string line; std::getline(in, line);) {
        const auto words = io::text::split(line);
        if (words.empty()) continue;
        std::vector<double> row;
        for (std::size_t i = 0; i < words.size() && row.size() < 6; ++i) row.push_back(*io::text::to_double(words[i]));
        rows.push_back(std::move(row));
    }
    std::vector<std::size_t> numbers;
    for (const auto& name : names_) numbers.push_back(std::stoul(name));
    if (rows.size() <= *std::max_element(numbers.begin(), numbers.end())) return;
    std::vector<std::vector<double>> chosen;
    for (const auto n : numbers) chosen.push_back(rows[n]);
    frames::Poses poses = frames::gnss_poses(chosen);
    if (calib_.imu_to_velo) {
        frames::Pose link = frames::Pose::Identity();
        link.block<3, 4>(0, 0) = *calib_.imu_to_velo;
        const frames::Pose to_imu = link.inverse();
        for (auto& pose : poses) pose = pose * to_imu;
        const frames::Pose back = poses[0].inverse();
        for (auto& pose : poses) pose = back * pose;
    }
    poses_ = std::move(poses), pose_source_ = "oxts";
}

frames::KittiCalibration TrackingSequence::kitti_calibration(std::optional<std::size_t>) const { return calib_; }

std::optional<std::array<int, 2>> TrackingSequence::image_size(std::size_t index) const {
    return png_size(root_ / "image_02" / part_ / (names_[index] + ".png"));
}

std::optional<fs::path> TrackingSequence::image_path(std::size_t index) const { return root_ / "image_02" / part_ / (names_[index] + ".png"); }

bool TrackingSequence::has_ground_truth(std::size_t) const { return is_file(root_ / "label_02" / (part_ + ".txt")); }

const std::vector<Row>& TrackingSequence::frame_rows(std::size_t index) const {
    if (!rows_) {
        rows_.emplace();
        std::map<long, std::vector<Row>> by_frame;
        for (auto& tokens : read_rows(root_ / "label_02" / (part_ + ".txt")))
            if (tokens.size() >= 17) by_frame[std::stol(tokens[0])].push_back(std::move(tokens));
        for (const auto& name : names_) rows_->push_back(by_frame[std::stol(name)]);
    }
    return (*rows_)[index];
}

std::vector<labels::Box> TrackingSequence::ground_truth(std::size_t index, labels::Resolver& resolve) const {
    std::vector<Row> rows;
    std::vector<int> tracks;
    for (const auto& tokens : frame_rows(index)) rows.emplace_back(tokens.begin() + 2, tokens.end()), tracks.push_back(std::stoi(tokens[1]));
    return boxes_from(rows, frames::rectified(calib_), resolve, &tracks);
}

std::vector<Row> TrackingSequence::kept_rows(std::size_t index) const {
    std::vector<Row> out;
    for (const auto& tokens : frame_rows(index))
        if (tokens[2] == kDontCare) out.emplace_back(tokens.begin() + 2, tokens.end());
    return out;
}

RawSequence::RawSequence(const fs::path& folder) : frames::Sequence(folder) {
    dataset_ = "KITTI raw", title_ = "KITTI raw " + folder_.filename().string();
}

std::optional<std::array<int, 2>> RawSequence::image_size(std::size_t index) const {
    return png_size(folder_ / "image_02" / "data" / (names_[index] + ".png"));
}

std::optional<fs::path> RawSequence::image_path(std::size_t index) const { return folder_ / "image_02" / "data" / (names_[index] + ".png"); }

bool RawSequence::has_ground_truth(std::size_t) const { return is_file(folder_ / "tracklet_labels.xml"); }

std::vector<labels::Box> RawSequence::ground_truth(std::size_t index, labels::Resolver& resolve) const {
    if (!tracklets_) tracklets_ = read_tracklets(folder_ / "tracklet_labels.xml");
    const long frame = std::stol(names_[index]);
    std::vector<labels::Box> out;
    for (std::size_t number = 0; number < tracklets_->size(); ++number) {
        const auto& t = (*tracklets_)[number];
        const long step = frame - t.first_frame;
        if (step < 0 || step >= static_cast<long>(t.poses.size())) continue;
        const auto& pose = t.poses[static_cast<std::size_t>(step)];
        auto get = [&](const char* key) {
            for (const auto& [k, v] : pose)
                if (k == key) return *io::text::to_double(v);
            return 0.0;
        };
        const double h = t.hwl[0], w = t.hwl[1], l = t.hwl[2];
        labels::Box box;
        box.cls = resolve(t.type);
        box.instance = static_cast<std::uint32_t>(number + 1);
        box.center = {get("tx"), get("ty"), get("tz") + h / 2.0}, box.size = {l, w, h}, box.yaw = get("rz");
        json fields = json::object();
        fields["type"] = t.type;
        json pose_json = json::object();
        for (const auto& [k, v] : pose) pose_json[k] = v;
        fields["pose"] = std::move(pose_json);
        out.push_back(labels::boxed(box, "kitti raw", std::move(fields), box.cls));
    }
    return out;
}

}  // namespace mapbarber::datasets::kitti
