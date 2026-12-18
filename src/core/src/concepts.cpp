// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/labels/concepts.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <vector>

namespace mapbarber::labels {

namespace {

using Names = std::vector<std::string_view>;
struct Concept {
    Names kitti, semantickitti, nuscenes, argoverse2;
    const Names& of(std::string_view taxonomy) const {
        static const Names none;
        if (taxonomy == "kitti") return kitti;
        if (taxonomy == "semantickitti") return semantickitti;
        if (taxonomy == "nuscenes") return nuscenes;
        if (taxonomy == "argoverse2") return argoverse2;
        return none;
    }
};

// datasets.CONCEPTS, in the same order: the first name of a taxonomy is the one an export writes.
const std::vector<Concept> kConcepts = {
    {{"Car"}, {"car", "moving-car"}, {"vehicle.car"}, {"REGULAR_VEHICLE"}},
    {{"Van"}, {"car"}, {"vehicle.car"}, {"REGULAR_VEHICLE"}},
    {{"Truck"}, {"truck", "moving-truck"}, {"vehicle.truck"}, {"BOX_TRUCK", "TRUCK", "TRUCK_CAB"}},
    {{"Pedestrian"}, {"person", "moving-person"},
     {"human.pedestrian.adult", "human.pedestrian.child", "human.pedestrian.construction_worker", "human.pedestrian.police_officer"},
     {"PEDESTRIAN", "OFFICIAL_SIGNALER"}},
    {{"Person_sitting", "Person (sitting)"}, {"person"}, {"human.pedestrian.adult"}, {"PEDESTRIAN"}},
    {{"Cyclist"}, {"bicyclist", "motorcyclist", "moving-bicyclist", "moving-motorcyclist"}, {"vehicle.bicycle"},
     {"BICYCLIST", "MOTORCYCLIST", "WHEELED_RIDER"}},
    {{"Tram"}, {"on-rails", "moving-on-rails"}, {}, {"RAILED_VEHICLE"}},
    {{"Misc"}, {}, {}, {}},
    {{}, {"bicycle"}, {"vehicle.bicycle"}, {"BICYCLE"}},
    {{}, {"motorcycle"}, {"vehicle.motorcycle"}, {"MOTORCYCLE"}},
    {{}, {"bus", "moving-bus"}, {"vehicle.bus.rigid", "vehicle.bus.bendy"}, {"BUS", "ARTICULATED_BUS", "SCHOOL_BUS"}},
    {{}, {"other-vehicle", "moving-other-vehicle"},
     {"vehicle.trailer", "vehicle.construction", "vehicle.emergency.ambulance", "vehicle.emergency.police"},
     {"VEHICULAR_TRAILER", "LARGE_VEHICLE", "MESSAGE_BOARD_TRAILER", "TRAFFIC_LIGHT_TRAILER"}},
    {{}, {}, {"movable_object.trafficcone"}, {"CONSTRUCTION_CONE"}},
    {{}, {}, {"movable_object.barrier"}, {"CONSTRUCTION_BARREL"}},
    {{}, {"traffic-sign"}, {"static.manmade"}, {"SIGN", "STOP_SIGN"}},
    {{}, {}, {"animal"}, {"ANIMAL", "DOG"}},
    {{}, {"road", "parking", "lane-marking"}, {"flat.driveable_surface"}, {}},
    {{}, {"sidewalk"}, {"flat.sidewalk"}, {}},
    {{}, {"terrain"}, {"flat.terrain"}, {}},
    {{}, {"other-ground"}, {"flat.other"}, {}},
    {{}, {"building", "fence", "pole", "other-structure"}, {"static.manmade"}, {}},
    {{}, {"vegetation", "trunk"}, {"static.vegetation"}, {}},
    {{}, {"other-object"}, {"static.other"}, {}},
    {{}, {"outlier"}, {"noise"}, {}},
};

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::vector<const Concept*> concepts_of(std::string_view name) {
    const std::string wanted = lower(name);
    std::vector<const Concept*> out;
    for (const auto& c : kConcepts)
        for (const auto* names : {&c.kitti, &c.semantickitti, &c.nuscenes, &c.argoverse2})
            if (std::any_of(names->begin(), names->end(), [&](std::string_view n) { return lower(n) == wanted; })) {
                out.push_back(&c);
                break;
            }
    return out;
}

}  // namespace

std::optional<std::string> target_name(std::string_view name, std::string_view taxonomy) {
    const std::string wanted = lower(name);
    for (const auto* c : concepts_of(name)) {
        const auto& names = c->of(taxonomy);
        for (const auto other : names)
            if (lower(other) == wanted) return std::string(other);
        if (!names.empty()) return std::string(names.front());
    }
    return std::nullopt;
}

std::uint16_t Resolver::operator()(std::string_view name) {
    const std::string wanted = lower(name);
    for (const auto number : classes_.numbers())
        if (lower(classes_.name(number)) == wanted) return number;
    for (const auto* c : concepts_of(name))
        for (const auto* names : {&c->kitti, &c->semantickitti, &c->nuscenes, &c->argoverse2})
            for (const auto other : *names)
                for (const auto number : classes_.numbers())
                    if (lower(classes_.name(number)) == lower(other)) return number;
    const std::uint16_t number = classes_.next_free();
    classes_.set(number, std::string(name));
    return number;
}

std::array<double, 7> geometry(const Box& box) {
    return {box.center[0], box.center[1], box.center[2], box.size[0], box.size[1], box.size[2], box.yaw};
}

bool untouched(const Box& box, std::string_view fmt) {
    if (!box.extra.contains("source")) return false;
    const auto& source = box.extra["source"];
    if (!source.contains("format") || source["format"] != fmt || !source.contains("class") || source["class"] != box.cls ||
        !source.contains("geometry"))
        return false;
    const auto now = geometry(box);
    for (std::size_t i = 0; i < 7; ++i)
        if (!(std::abs(now[i] - source["geometry"][i].get<double>()) <= kGeometryTolerance)) return false;
    return true;
}

Box boxed(Box box, std::string_view fmt, nlohmann::ordered_json fields, std::uint16_t cls) {
    box.extra["key"] = true;
    auto source = std::move(fields);
    source["format"] = fmt;
    source["class"] = cls;
    source["geometry"] = geometry(box);
    box.extra["source"] = std::move(source);
    return box;
}

}  // namespace mapbarber::labels
