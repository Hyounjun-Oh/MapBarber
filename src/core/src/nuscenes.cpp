// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/datasets/nuscenes.hpp"

#include <Eigen/Dense>
#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <unordered_set>

#include "mapbarber/io/label_io.hpp"
#include "mapbarber/io/md5.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/zip.hpp"
#include "mapbarber/labels/boxes.hpp"
#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::datasets::nuscenes {

namespace fs = std::filesystem;

namespace {

bool is_file(const fs::path& p) { std::error_code ec; return fs::is_regular_file(p, ec); }
bool is_dir(const fs::path& p) { std::error_code ec; return fs::is_directory(p, ec); }

const std::vector<std::string> kTables = {"attribute", "calibrated_sensor", "category", "ego_pose", "instance", "log", "map",
                                          "sample", "sample_annotation", "sample_data", "scene", "sensor", "visibility"};

json visibility() {
    json out = json::array();
    const char* rows[4][2] = {{"v0-40", "visibility of whole object is between 0 and 40%"},
                              {"v40-60", "visibility of whole object is between 40 and 60%"},
                              {"v60-80", "visibility of whole object is between 60 and 80%"},
                              {"v80-100", "visibility of whole object is between 80 and 100%"}};
    for (int n = 0; n < 4; ++n) out.push_back({{"token", std::to_string(n + 1)}, {"level", rows[n][0]}, {"description", rows[n][1]}});
    return out;
}

// _token: md5 of the parts joined by "/".
template <typename... Parts>
std::string token(const Parts&... parts) {
    std::string text;
    ((text += (text.empty() ? "" : "/") + [](const auto& part) {
        if constexpr (std::is_arithmetic_v<std::decay_t<decltype(part)>>) return std::to_string(part);
        else return std::string(part);
    }(parts)), ...);
    return io::md5_hex(text);
}

// A table of `version`, keeping only the records `keep` accepts while it is parsed. Missing file: empty.
template <typename Keep>
json read_table(const fs::path& root, const std::string& version, const std::string& name, Keep keep) {
    const fs::path path = root / version / (name + ".json");
    std::ifstream in(path, std::ios::binary);
    if (!in) return json::array();
    json::parser_callback_t filter = [&](int depth, json::parse_event_t event, json& parsed) {
        return !(event == json::parse_event_t::object_end && depth == 1) || keep(parsed);
    };
    json out = json::parse(in, filter);
    if (!out.is_array()) throw std::runtime_error(path.string() + " does not hold a list of records");
    return out;
}
json read_table(const fs::path& root, const std::string& version, const std::string& name) {
    return read_table(root, version, name, [](const json&) { return true; });
}

Eigen::Matrix4d pose_of(const json& record) {
    const auto& r = record["rotation"];
    const auto& t = record["translation"];
    return labels::rigid(labels::quaternion_matrix(r[0].get<double>(), r[1].get<double>(), r[2].get<double>(), r[3].get<double>()),
                         Eigen::Vector3d(t[0].get<double>(), t[1].get<double>(), t[2].get<double>()));
}

std::string text_of(const json& value) { return value.is_string() ? value.get<std::string>() : value.dump(); }  // str()

std::vector<std::string> versions(const fs::path& root) {
    std::vector<std::string> out;
    for (const auto& entry : fs::directory_iterator(root)) {
        const fs::path p = entry.path();
        if (is_file(p / "scene.json") && is_file(p / "sample.json")) out.push_back(p.filename().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

json floats(std::initializer_list<double> values) {
    json out = json::array();
    for (const double v : values) out.push_back(v);
    return out;
}

}  // namespace

const std::vector<std::string>& official() {
    static const std::vector<std::string> names = {
        "noise", "animal", "human.pedestrian.adult", "human.pedestrian.child", "human.pedestrian.construction_worker",
        "human.pedestrian.personal_mobility", "human.pedestrian.police_officer", "human.pedestrian.stroller",
        "human.pedestrian.wheelchair", "movable_object.barrier", "movable_object.debris", "movable_object.pushable_pullable",
        "movable_object.trafficcone", "static_object.bicycle_rack", "vehicle.bicycle", "vehicle.bus.bendy", "vehicle.bus.rigid",
        "vehicle.car", "vehicle.construction", "vehicle.emergency.ambulance", "vehicle.emergency.police", "vehicle.motorcycle",
        "vehicle.trailer", "vehicle.truck", "flat.driveable_surface", "flat.other", "flat.sidewalk", "flat.terrain",
        "static.manmade", "static.other", "static.vegetation", "vehicle.ego"};
    return names;
}

std::optional<Found> find(const fs::path& given) {
    fs::path folder = given;
    if (is_file(folder / "scene.json") && is_file(folder / "sample.json")) folder = folder.parent_path();
    const auto found = is_dir(folder) ? versions(folder) : std::vector<std::string>{};
    if (found.empty()) return std::nullopt;
    Found out{folder, {}};
    for (const auto& version : found)
        for (const auto& scene : read_table(folder, version, "scene")) out.parts.push_back(version + "/" + scene["name"].get<std::string>());
    return out;
}

std::unique_ptr<frames::Sequence> load(const fs::path& root, const std::string& part) { return std::make_unique<NuScenesSequence>(root, part); }

labels::ClassList class_list(const json& categories) {
    labels::ClassList classes("blank");
    const bool indexed = std::all_of(categories.begin(), categories.end(), [](const json& c) { return c.contains("index"); });
    std::vector<const json*> ordered;
    for (const auto& c : categories) ordered.push_back(&c);
    if (!indexed)
        std::stable_sort(ordered.begin(), ordered.end(), [](const json* a, const json* b) { return (*a)["name"].get<std::string>() < (*b)["name"].get<std::string>(); });
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        const json& category = *ordered[i];
        const long index = indexed ? category["index"].get<long>() : static_cast<long>(i + 1);
        if (index == labels::kUnlabeled) continue;
        const std::string name = category["name"].get<std::string>();
        if (name.starts_with("flat.")) classes.set(index, name, std::nullopt, labels::Role::Free);
        else if (name == "noise") classes.set(index, name, std::nullopt, labels::Role::Ignore);
        else classes.set(index, name);
    }
    return classes;
}

// ---- reading

NuScenesSequence::NuScenesSequence(const fs::path& root, const std::string& part) : root_(root), part_(part) {
    const auto slash = part.find('/');
    version_ = part.substr(0, slash);
    const std::string scene_name = slash == std::string::npos ? "" : part.substr(slash + 1);
    for (const auto& record : read_table(root, version_, "scene"))
        if (record["name"] == scene_name) { scene_ = record; break; }
    if (scene_.is_null()) throw std::runtime_error(root.string() + " has no scene " + part);
    for (const char* name : {"attribute", "visibility", "sensor", "log", "map", "category", "calibrated_sensor"})
        tables_[name] = read_table(root, version_, name);
    std::unordered_set<std::string> lidar_sensors, lidar_calib;
    for (const auto& sensor : tables_["sensor"])
        if (sensor["channel"] == kLidar) lidar_sensors.insert(sensor["token"].get<std::string>());
    for (const auto& calib : tables_["calibrated_sensor"]) {
        calibrated_sensors_[calib["token"].get<std::string>()] = calib;
        if (lidar_sensors.count(calib["sensor_token"].get<std::string>())) lidar_calib.insert(calib["token"].get<std::string>());
    }
    tables_.erase("calibrated_sensor");
    for (const auto& category : tables_["category"]) categories_[category["token"].get<std::string>()] = category;

    // the scene's samples, in the order of their chain
    const std::string scene_token = scene_["token"].get<std::string>();
    std::unordered_map<std::string, json> by_token;
    for (auto& sample : read_table(root, version_, "sample", [&](const json& r) { return r.value("scene_token", "") == scene_token; }))
        by_token.insert_or_assign(sample["token"].get<std::string>(), std::move(sample));
    std::unordered_map<std::string, json> keyframes;
    for (auto& record : read_table(root, version_, "sample_data", [&](const json& r) {
             return r.value("is_key_frame", false) && lidar_calib.count(r.value("calibrated_sensor_token", "")) &&
                    by_token.count(r.value("sample_token", ""));
         }))
        keyframes.insert_or_assign(record["sample_token"].get<std::string>(), std::move(record));
    for (std::string at = scene_.value("first_sample_token", ""); !at.empty();) {
        const auto it = by_token.find(at);
        if (it == by_token.end()) throw std::runtime_error("scene " + part + " points at a sample it does not have: " + at);
        if (keyframes.count(at)) samples_.push_back(it->second), sample_data_.push_back(keyframes[at]);
        at = it->second.value("next", "");
    }
    if (samples_.empty()) throw std::runtime_error("scene " + part + " has no " + kLidar + " keyframes");

    folder_ = root, scan_folder_ = root / "samples" / kLidar;
    std::size_t missing = 0;
    fs::path example;
    for (const auto& record : sample_data_) {
        paths_.push_back(root / record["filename"].get<std::string>());
        if (!is_file(paths_.back()) && missing++ == 0) example = paths_.back();
        names_.push_back(text_of(record["timestamp"]));
    }
    if (missing)
        throw std::runtime_error(std::to_string(missing) + " of " + std::to_string(paths_.size()) + " " + kLidar + " files of scene " +
                                 part + " are missing, for example " + example.string());
    layout_ = frames::Layout::NuScenes, dataset_ = "nuScenes", title_ = "nuScenes " + scene_name;
    work_folder_ = root / "mapbarber" / version_ / scene_name;

    std::unordered_set<std::string> pose_tokens, sample_tokens, data_tokens;
    for (const auto& record : sample_data_)
        pose_tokens.insert(record["ego_pose_token"].get<std::string>()), data_tokens.insert(record["token"].get<std::string>());
    for (const auto& sample : samples_) sample_tokens.insert(sample["token"].get<std::string>());
    for (auto& pose : read_table(root, version_, "ego_pose", [&](const json& r) { return pose_tokens.count(r.value("token", "")) > 0; }))
        ego_poses_.insert_or_assign(pose["token"].get<std::string>(), std::move(pose));
    for (const auto& record : sample_data_)
        globals_.push_back(pose_of(ego_poses_.at(record["ego_pose_token"].get<std::string>())) *
                           pose_of(calibrated_sensors_.at(record["calibrated_sensor_token"].get<std::string>())));
    frames::Poses poses;
    const Eigen::Matrix4d back = globals_[0].inverse();
    for (const auto& g : globals_) poses.push_back(back * g);
    poses_ = std::move(poses), pose_source_ = "ego_pose";

    for (auto& record : read_table(root, version_, "sample_annotation",
                                   [&](const json& r) { return sample_tokens.count(r.value("sample_token", "")) > 0; })) {
        const std::string sample = record["sample_token"].get<std::string>();  // read before the record is moved
        annotations_[sample].push_back(std::move(record));
    }
    for (const auto& sample : samples_) {
        const auto it = annotations_.find(sample["token"].get<std::string>());
        if (it == annotations_.end()) continue;
        for (const auto& record : it->second) numbers_.emplace(record["instance_token"].get<std::string>(), static_cast<std::uint32_t>(numbers_.size() + 1));
    }
    for (auto& record : read_table(root, version_, "instance", [&](const json& r) { return numbers_.count(r.value("token", "")) > 0; }))
        instances_.insert_or_assign(record["token"].get<std::string>(), std::move(record));
    for (const char* kind : {"lidarseg", "panoptic"})
        for (const auto& record : read_table(root, version_, kind, [&](const json& r) { return data_tokens.count(r.value("sample_data_token", "")) > 0; }))
            point_files_[record["sample_data_token"].get<std::string>()][kind] = root / record["filename"].get<std::string>();

    std::size_t text = scene_.dump().size();
    for (const auto* list : {&samples_, &sample_data_})
        for (const auto& r : *list) text += r.dump().size();
    for (const auto* map : {&ego_poses_, &calibrated_sensors_, &categories_, &instances_})
        for (const auto& [_, r] : *map) text += r.dump().size();
    for (const auto& [_, list] : annotations_)
        for (const auto& r : list) text += r.dump().size();
    for (const auto& [_, t] : tables_) text += t.dump().size();
    booked_ = memory::Booking(memory::Category::Labels, 3 * text);
}

const json& NuScenesSequence::table(const std::string& name) const {
    static const json empty = json::array();
    const auto it = tables_.find(name);
    return it == tables_.end() ? empty : it->second;
}

std::optional<fs::path> NuScenesSequence::point_file(std::size_t index, const std::string& kind) const {
    const auto it = point_files_.find(sample_data_[index]["token"].get<std::string>());
    if (it == point_files_.end()) return std::nullopt;
    const auto file = it->second.find(kind);
    if (file == it->second.end()) return std::nullopt;
    return file->second;
}

std::optional<labels::ClassList> NuScenesSequence::dataset_classes() const { return class_list(table("category")); }

bool NuScenesSequence::has_labels(std::size_t index) const {
    if (Sequence::has_labels(index)) return true;
    for (const char* kind : {"panoptic", "lidarseg"})
        if (const auto file = point_file(index, kind); file && is_file(*file)) return true;
    return false;
}

io::Labels NuScenesSequence::labels(std::size_t index) const {
    const std::size_t count = load(index).size();
    if (is_file(label_path(index))) return io::read_label_file(label_path(index), count);
    io::Labels out;
    const auto panoptic = point_file(index, "panoptic");
    const auto lidarseg = point_file(index, "lidarseg");
    if (panoptic && is_file(*panoptic)) {
        const auto data = io::read_npz(*panoptic, "data");
        out.cls = memory::Buffer<std::uint16_t>::uninitialized(data.count(), memory::Category::Labels);
        out.inst = memory::Buffer<std::uint32_t>::uninitialized(data.count(), memory::Category::Labels);
        for (std::size_t i = 0; i < data.count(); ++i) {
            const auto value = static_cast<std::uint32_t>(data.value(i));
            out.cls[i] = static_cast<std::uint16_t>(value / 1000), out.inst[i] = value % 1000;
        }
        return out;
    }
    if (lidarseg && is_file(*lidarseg)) {
        const std::size_t size = fs::file_size(*lidarseg);
        auto raw = memory::Buffer<std::uint8_t>::uninitialized(size, memory::Category::Scratch);
        std::ifstream in(*lidarseg, std::ios::binary);
        in.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(size));
        out.cls = memory::Buffer<std::uint16_t>::uninitialized(size, memory::Category::Labels);
        for (std::size_t i = 0; i < size; ++i) out.cls[i] = raw[i];
        out.inst = memory::Buffer<std::uint32_t>::zeros(count, memory::Category::Labels);
        return out;
    }
    out.cls = memory::Buffer<std::uint16_t>::zeros(count, memory::Category::Labels);
    out.inst = memory::Buffer<std::uint32_t>::zeros(count, memory::Category::Labels);
    return out;
}

bool NuScenesSequence::has_ground_truth(std::size_t index) const { return annotations_.count(samples_[index]["token"].get<std::string>()) > 0; }

std::vector<labels::Box> NuScenesSequence::ground_truth(std::size_t index, labels::Resolver& resolve) const {
    std::vector<labels::Box> out;
    const auto it = annotations_.find(samples_[index]["token"].get<std::string>());
    if (it == annotations_.end()) return out;
    const Eigen::Matrix4d back = globals_[index].inverse();
    for (const auto& record : it->second) {
        const std::string instance = record["instance_token"].get<std::string>();
        const auto category = categories_.find(instances_.at(instance).value("category_token", ""));
        const std::string name = category == categories_.end() ? "object" : category->second.value("name", "object");
        const auto& t = record["translation"];
        const auto& r = record["rotation"];
        const Eigen::Vector4d centre = back * Eigen::Vector4d(t[0].get<double>(), t[1].get<double>(), t[2].get<double>(), 1.0);
        const Eigen::Matrix3d turn = back.block<3, 3>(0, 0) *
                                     labels::quaternion_matrix(r[0].get<double>(), r[1].get<double>(), r[2].get<double>(), r[3].get<double>());
        labels::Box box;
        box.cls = resolve(name);
        box.instance = numbers_.at(instance);
        box.center = {centre[0], centre[1], centre[2]};
        box.size = {record["size"][1].get<double>(), record["size"][0].get<double>(), record["size"][2].get<double>()};
        box.yaw = labels::upright(turn);
        json fields = json::object();
        for (const char* key : {"token", "instance_token", "visibility_token", "attribute_tokens", "num_lidar_pts", "num_radar_pts",
                                "translation", "size", "rotation"})
            if (record.contains(key)) fields[key] = record[key];
        fields["instance"] = box.instance;
        out.push_back(labels::boxed(box, "nuscenes", std::move(fields), box.cls));
    }
    return out;
}

// ---- writing

Writer::Writer(fs::path folder, const labels::ClassList& classes, const frames::Sequence* sequence, std::string scene_name)
    : folder_(std::move(folder)), classes_(classes), source_(dynamic_cast<const NuScenesSequence*>(sequence)) {
    version_ = source_ ? source_->version() : "v1.0-mapbarber";
    scene_name_ = source_ ? source_->scene()["name"].get<std::string>() : (scene_name.empty() ? "scene-0001" : scene_name);
    json categories = json::array();
    if (source_) {
        categories = source_->table("category");
    } else {
        for (std::size_t i = 0; i < official().size(); ++i)
            categories.push_back({{"token", token("category", official()[i])}, {"name", official()[i]}, {"description", ""}, {"index", i}});
    }
    std::map<std::string, std::size_t> position;  // {name: record}: the first place, the last record
    for (const auto& category : categories) {
        const std::string name = category["name"].get<std::string>();
        const auto it = position.find(name);
        if (it == position.end()) position[name] = categories_.size(), categories_.push_back(category);
        else categories_[it->second] = category;
    }
    for (auto& category : categories_) {
        const auto at = std::find(official().begin(), official().end(), category["name"].get<std::string>());
        if (!category.contains("index") && at != official().end()) category["index"] = at - official().begin();
    }
    sensor_ = {{"token", token("sensor", kLidar)}, {"channel", kLidar}, {"modality", "lidar"}};
}

const json& Writer::category(std::uint16_t number) {
    const auto it = class_category_.find(number);
    if (it != class_category_.end()) return categories_[it->second];
    const std::string name = classes_.name(number);
    const std::string target = labels::target_name(name, "nuscenes").value_or(name);
    auto has = [&](const std::string& wanted) {
        return std::find_if(categories_.begin(), categories_.end(), [&](const json& c) { return c["name"] == wanted; });
    };
    auto found = has(target);
    if (found == categories_.end()) {
        found = has(kCatchAll);
        if (found == categories_.end()) found = categories_.begin();
        renamed_.insert(name);
    }
    class_category_[number] = static_cast<std::size_t>(found - categories_.begin());
    return *found;
}

void Writer::add(std::size_t index, const std::string& name, std::span<const double> xyz, const io::RecordTable* table,
                 std::span<const std::uint16_t> cls, std::span<const std::uint32_t> inst, const std::vector<labels::Box>& boxes,
                 const Eigen::Matrix4d& pose) {
    const std::size_t n = xyz.size() / 3, order = frames_;
    auto cloud = memory::Buffer<float>::zeros(5 * n, memory::Category::Scratch);
    for (std::size_t p = 0; p < n; ++p)
        for (std::size_t a = 0; a < 3; ++a) cloud[5 * p + a] = static_cast<float>(xyz[3 * p + a]);
    if (table && !table->synthetic)
        for (const auto& [column, field_name] : {std::pair<std::size_t, const char*>{3, "intensity"}, {4, "ring"}})
            if (const io::Field* field = table->find(field_name))
                for (std::size_t p = 0; p < n; ++p) cloud[5 * p + column] = static_cast<float>(table->get(p, *field));
    // lidarseg: the category index of each point's class (np.unique order, so classes are mapped smallest first)
    auto counts = memory::Buffer<std::uint64_t>::zeros(65536, memory::Category::Scratch);
    for (const auto c : cls) ++counts[c];
    std::array<std::uint8_t, 65536> lookup{};
    for (std::size_t number = 0; number < 65536; ++number) {
        if (!counts[number]) continue;
        long index_of = 0;
        if (number != labels::kUnlabeled) {
            const json& found = category(static_cast<std::uint16_t>(number));
            index_of = found.contains("index") && !found["index"].is_null() ? found["index"].get<long>() : -1;
            if (index_of < 0 || index_of > 255) unmapped_ += counts[number], index_of = 0;
        }
        lookup[number] = static_cast<std::uint8_t>(index_of);
    }
    auto seg = memory::Buffer<std::uint8_t>::uninitialized(cls.size(), memory::Category::Scratch);
    for (std::size_t p = 0; p < cls.size(); ++p) seg[p] = lookup[cls[p]];

    std::string sample_token, data_token, filename;
    json timestamp, pose_record, calib_record;
    Eigen::Matrix4d to_global;
    if (source_) {
        const json& sample = source_->samples()[index];
        const json& data = source_->sample_data()[index];
        sample_token = sample["token"].get<std::string>(), data_token = data["token"].get<std::string>(), timestamp = data["timestamp"];
        pose_record = source_->ego_pose(data["ego_pose_token"].get<std::string>());
        calib_record = source_->calibrated_sensor(data["calibrated_sensor_token"].get<std::string>());
        to_global = source_->global_pose(index);
        filename = data["filename"].get<std::string>();
    } else {
        sample_token = token("sample", scene_name_, order), data_token = token("sample_data", scene_name_, order);
        timestamp = 1'000'000 + 100'000 * order;
        to_global = pose;
        const auto q = labels::matrix_quaternion(to_global.block<3, 3>(0, 0));
        pose_record = {{"token", token("ego_pose", scene_name_, order)}, {"timestamp", timestamp},
                       {"rotation", floats({q[0], q[1], q[2], q[3]})},
                       {"translation", floats({to_global(0, 3), to_global(1, 3), to_global(2, 3)})}};
        calib_record = {{"token", token("calibrated_sensor", scene_name_)}, {"sensor_token", sensor_["token"]},
                        {"translation", floats({0.0, 0.0, 0.0})}, {"rotation", floats({1.0, 0.0, 0.0, 0.0})},
                        {"camera_intrinsic", json::array()}};
        filename = std::string("samples/") + kLidar + "/" + scene_name_ + "__" + kLidar + "__" + name + ".pcd.bin";
    }
    if (pose_seen_.insert(pose_record["token"].get<std::string>()).second) ego_poses_.push_back(pose_record);
    if (calib_seen_.insert(calib_record["token"].get<std::string>()).second) calibrated_.push_back(calib_record);
    auto write_bytes = [&](const std::string& relative, const void* bytes, std::size_t size) {
        const fs::path path = folder_ / relative;
        fs::create_directories(path.parent_path());
        io::write_replacing(path, [&](std::ostream& out) { out.write(static_cast<const char*>(bytes), static_cast<std::streamsize>(size)); });
    };
    write_bytes(filename, cloud.data(), cloud.size() * sizeof(float));
    samples_.emplace_back(sample_token, timestamp);
    data_.push_back({{"token", data_token}, {"sample_token", sample_token}, {"ego_pose_token", pose_record["token"]},
                     {"calibrated_sensor_token", calib_record["token"]}, {"timestamp", timestamp}, {"fileformat", "pcd"},
                     {"is_key_frame", true}, {"height", 0}, {"width", 0}, {"filename", filename}});
    const std::string seg_name = "lidarseg/" + version_ + "/" + data_token + "_lidarseg.bin";
    write_bytes(seg_name, seg.data(), seg.size());
    lidarseg_.push_back({{"token", data_token}, {"sample_data_token", data_token}, {"filename", seg_name}});
    if (std::all_of(inst.begin(), inst.end(), [](std::uint32_t v) { return v < 1000; })) {
        auto panoptic = memory::Buffer<std::uint16_t>::uninitialized(seg.size(), memory::Category::Scratch);
        for (std::size_t p = 0; p < seg.size(); ++p)  // uint16 arithmetic, wrapping as numpy's does
            panoptic[p] = static_cast<std::uint16_t>(static_cast<std::uint16_t>(seg[p] * 1000u) + static_cast<std::uint16_t>(inst[p]));
        const std::string pan_name = "panoptic/" + version_ + "/" + data_token + "_panoptic.npz";
        fs::create_directories((folder_ / pan_name).parent_path());
        const std::size_t shape[1] = {seg.size()};
        io::write_npz_compressed(folder_ / pan_name, "data", shape, io::Scalar::U2, panoptic.data());
        panoptic_.push_back({{"token", data_token}, {"sample_data_token", data_token}, {"filename", pan_name}});
    }
    for (std::size_t number = 0; number < boxes.size(); ++number)
        annotations_.push_back(annotation(boxes[number], sample_token, to_global, cloud.span(), order, number));
    ++frames_;
}

json Writer::annotation(const labels::Box& box, const std::string& sample_token, const Eigen::Matrix4d& to_global,
                        std::span<const float> cloud, std::size_t order, std::size_t number) {
    static const json none = json::object();
    const json& source = box.extra.contains("source") && box.extra["source"].is_object() ? box.extra["source"] : none;
    const json& own = source.value("format", "") == "nuscenes" ? source : none;
    const json& category_record = category(box.cls);
    const bool has_own = !own.empty();
    const bool same_object = has_own && own.contains("instance") && own["instance"] == box.instance && own.contains("class") &&
                             own["class"] == box.cls;
    const std::string instance = same_object ? own["instance_token"].get<std::string>()
                                             : token("instance", scene_name_, box.cls,
                                                     box.instance ? std::to_string(box.instance)
                                                                  : "single-" + std::to_string(order) + "-" + std::to_string(number));
    const std::string record_token = same_object ? own["token"].get<std::string>()
                                                 : token("sample_annotation", scene_name_, order, number, box.instance, box.cls);
    json translation, size, rotation;
    if (has_own && labels::untouched(box, "nuscenes")) {
        translation = own["translation"], size = own["size"], rotation = own["rotation"];
    } else {
        const Eigen::Vector4d centre = to_global * Eigen::Vector4d(box.center[0], box.center[1], box.center[2], 1.0);
        const Eigen::Matrix3d turn = to_global.block<3, 3>(0, 0) * labels::quaternion_matrix(std::cos(box.yaw / 2), 0.0, 0.0, std::sin(box.yaw / 2));
        const auto q = labels::matrix_quaternion(turn);
        translation = floats({centre[0], centre[1], centre[2]});
        size = floats({box.size[1], box.size[0], box.size[2]});
        rotation = floats({q[0], q[1], q[2], q[3]});
    }
    std::int64_t inside = 0;
    for (std::size_t p = 0; p + 4 < cloud.size(); p += 5)
        inside += labels::inside(box, cloud[p], cloud[p + 1], cloud[p + 2]);
    json record = {{"token", record_token}, {"sample_token", sample_token}, {"instance_token", instance},
                   {"visibility_token", same_object ? own.value("visibility_token", json("")) : json("")},
                   {"attribute_tokens", same_object ? own.value("attribute_tokens", json::array()) : json::array()},
                   {"translation", translation}, {"size", size}, {"rotation", rotation}, {"prev", ""}, {"next", ""},
                   {"num_lidar_pts", inside}, {"num_radar_pts", same_object ? own.value("num_radar_pts", json(0)) : json(0)},
                   {"_category", category_record["token"]}};
    auto it = std::find_if(instances_.begin(), instances_.end(), [&](const auto& item) { return item.first == instance; });
    if (it == instances_.end()) instances_.push_back({instance, {}}), it = instances_.end() - 1;
    it->second.push_back(annotations_.size());
    return record;
}

void Writer::copy(const std::string& relative) const {
    if (relative.empty() || !source_) return;
    const fs::path from = source_->root() / relative, to = folder_ / relative;
    std::error_code ec;
    if (!is_file(from) || fs::exists(to, ec)) return;
    fs::create_directories(to.parent_path());
    fs::create_hard_link(from, to, ec);
    if (ec) fs::copy_file(from, to);
}

std::pair<std::size_t, std::size_t> Writer::finish() {
    const fs::path version_folder = folder_ / version_;
    for (const fs::path& sub : {version_folder, folder_ / "samples" / kLidar, folder_ / "lidarseg" / version_, folder_ / "panoptic" / version_})
        fs::create_directories(sub);
    std::map<std::string, json> out;
    for (const auto& name : kTables) out[name] = json::array();
    const std::string scene_token = source_ ? source_->scene()["token"].get<std::string>() : token("scene", scene_name_);
    const std::string log_token = source_ ? source_->scene()["log_token"].get<std::string>() : token("log", scene_name_);
    if (source_) {
        for (const char* name : {"attribute", "visibility", "sensor"}) out[name] = source_->table(name);
        for (const auto& record : source_->table("log"))
            if (record["token"] == log_token) { out["log"].push_back(record); break; }
        for (const auto& record : source_->table("map")) {
            const auto& tokens = record.value("log_tokens", json::array());
            if (std::find(tokens.begin(), tokens.end(), json(log_token)) == tokens.end()) continue;
            json kept = record;
            kept["log_tokens"] = json::array({log_token});
            out["map"].push_back(kept);
            copy(kept.value("filename", ""));
        }
    } else {
        out["visibility"] = visibility();
        out["sensor"] = json::array({sensor_});
        out["log"] = json::array({{{"token", log_token}, {"logfile", ""}, {"vehicle", ""}, {"date_captured", ""}, {"location", ""}}});
        out["map"] = json::array({{{"token", token("map", scene_name_)}, {"log_tokens", json::array({log_token})},
                                   {"category", "semantic_prior"}, {"filename", ""}}});
    }
    std::vector<json> categories = categories_;
    std::stable_sort(categories.begin(), categories.end(), [](const json& a, const json& b) {
        return a.value("index", json(0)).get<long>() < b.value("index", json(0)).get<long>();
    });
    out["category"] = categories;
    out["ego_pose"] = ego_poses_, out["calibrated_sensor"] = calibrated_;
    std::vector<json> data = data_;  // prev / next added in the order Python adds them
    for (std::size_t i = 0; i + 1 < data.size(); ++i) data[i]["next"] = data[i + 1]["token"], data[i + 1]["prev"] = data[i]["token"];
    for (auto& record : data) {
        if (!record.contains("prev")) record["prev"] = "";
        if (!record.contains("next")) record["next"] = "";
    }
    out["sample_data"] = data;
    for (std::size_t i = 0; i < samples_.size(); ++i)
        out["sample"].push_back({{"token", samples_[i].first}, {"timestamp", samples_[i].second}, {"scene_token", scene_token},
                                 {"prev", i ? samples_[i - 1].first : ""}, {"next", i + 1 < samples_.size() ? samples_[i + 1].first : ""}});
    std::vector<json> annotations = annotations_;
    for (const auto& [instance, members] : instances_) {
        for (std::size_t i = 0; i + 1 < members.size(); ++i)
            annotations[members[i]]["next"] = annotations[members[i + 1]]["token"], annotations[members[i + 1]]["prev"] = annotations[members[i]]["token"];
        out["instance"].push_back({{"token", instance}, {"category_token", annotations[members[0]]["_category"]},
                                   {"nbr_annotations", members.size()}, {"first_annotation_token", annotations[members[0]]["token"]},
                                   {"last_annotation_token", annotations[members.back()]["token"]}});
        for (const auto m : members) annotations[m].erase("_category");
    }
    out["sample_annotation"] = annotations;
    const std::string description = source_ ? source_->scene().value("description", "") : "written by MapBarber";
    out["scene"] = json::array({{{"token", scene_token}, {"log_token", log_token}, {"nbr_samples", samples_.size()},
                                 {"first_sample_token", samples_.empty() ? "" : samples_.front().first},
                                 {"last_sample_token", samples_.empty() ? "" : samples_.back().first},
                                 {"name", scene_name_}, {"description", description}}});
    out["lidarseg"] = lidarseg_, out["panoptic"] = panoptic_;
    for (const auto& [name, records] : out) {
        if ((name == "lidarseg" || name == "panoptic") && records.empty()) continue;
        const std::string text = labels::python_json(records, 0, true);
        io::write_replacing(version_folder / (name + ".json"), [&](std::ostream& f) { f << text; });
    }
    return {frames_, annotations_.size()};
}

}  // namespace mapbarber::datasets::nuscenes
