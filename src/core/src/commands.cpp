// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/session/commands.hpp"

#include <algorithm>
#include <fstream>
#include <mutex>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

#include "mapbarber/datasets/open.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/labels/auto_boxes.hpp"
#include "mapbarber/labels/boxes.hpp"
#include "mapbarber/session/document.hpp"
#include "mapbarber/session/label_editor.hpp"

#include "commands_detail.hpp"

namespace mapbarber::session {

namespace fs = std::filesystem;
using json = nlohmann::ordered_json;
using namespace detail;

namespace {

// ---- arguments against the schema a tool publishes (the part of JSON Schema used here)

std::string range_text(const json& schema) {
    std::string out;
    if (schema.contains("minimum") && schema.contains("maximum")) out = " between " + schema["minimum"].dump() + " and " + schema["maximum"].dump();
    else if (schema.contains("minimum")) out = " of at least " + schema["minimum"].dump();
    else if (schema.contains("maximum")) out = " of at most " + schema["maximum"].dump();
    return out;
}

void check(const json& schema, const json& value, const std::string& name) {
    const std::string type = schema.value("type", "");
    const auto wrong = [&](const std::string& what) { throw Refused{"invalid_argument", "'" + name + "' must be " + what}; };
    if (type == "object") {
        if (!value.is_object()) wrong("an object");
        const json none = json::object();
        const json& properties = schema.contains("properties") ? schema["properties"] : none;
        for (const auto& [key, _] : value.items())
            if (!properties.contains(key)) throw Refused{"invalid_argument", "there is no argument of that name; the arguments are: " + [&] {
                                                             std::string all;
                                                             for (const auto& [known, __] : properties.items()) all += (all.empty() ? "" : ", ") + known;
                                                             return all.empty() ? std::string("none") : all;
                                                         }()};
        if (schema.contains("required"))
            for (const auto& key : schema["required"])
                if (!value.contains(key.get<std::string>())) throw Refused{"invalid_argument", "the argument '" + key.get<std::string>() + "' is missing"};
        for (const auto& [key, part] : value.items()) check(properties[key], part, key);
    } else if (type == "integer" || type == "number") {
        const bool fits = type == "integer" ? value.is_number_integer() : value.is_number();
        const double number = fits ? value.get<double>() : 0.0;
        if (!fits || !std::isfinite(number) || (schema.contains("minimum") && number < schema["minimum"].get<double>()) ||
            (schema.contains("maximum") && number > schema["maximum"].get<double>()))
            wrong((type == "integer" ? "a whole number" : "a number") + range_text(schema));
    } else if (type == "string") {
        if (!value.is_string()) wrong("a text");
        const auto& text = value.get_ref<const std::string&>();
        if (schema.contains("enum")) {
            std::string all;
            bool found = false;
            for (const auto& one : schema["enum"]) all += (all.empty() ? "" : ", ") + one.get<std::string>(), found = found || one == value;
            if (!found) wrong("one of: " + all);
        }
        if (text.size() < schema.value("minLength", std::size_t{0})) wrong("a text that is not empty");
        if (schema.contains("maxLength") && text.size() > schema["maxLength"].get<std::size_t>()) wrong("a text of at most " + schema["maxLength"].dump() + " bytes");
    } else if (type == "boolean") {
        if (!value.is_boolean()) wrong("true or false");
    } else if (type == "array") {
        const std::size_t least = schema.value("minItems", std::size_t{0}), most = schema.value("maxItems", std::size_t{0});
        if (!value.is_array() || value.size() < least || value.size() > most)
            wrong(least == most ? "a list of " + std::to_string(most) + " values" : "a list of " + std::to_string(least) + " to " + std::to_string(most) + " values");
        for (const auto& item : value) check(schema["items"], item, name);
    } else {
        throw std::logic_error("a tool's schema uses a type the checker does not know");
    }
}

bool below(const fs::path& root, const fs::path& path) {  // by whole names: /data/a is not below /data/ab
    auto r = root.begin(), p = path.begin();
    for (; r != root.end(); ++r, ++p) {
        if (r->empty()) continue;  // a root written with a trailing slash
        if (p == path.end() || *p != *r) return false;
    }
    return true;
}

json properties(std::initializer_list<std::pair<const char*, json>> all, std::initializer_list<const char*> required = {}) {
    json out = {{"type", "object"}, {"properties", json::object()}, {"additionalProperties", false}};
    for (const auto& [name, schema] : all) out["properties"][name] = schema;
    if (required.size()) {
        out["required"] = json::array();
        for (const char* name : required) out["required"].push_back(name);
    }
    return out;
}

}  // namespace

std::string harmless(std::string_view text, std::size_t longest) {
    std::string out;
    std::size_t written = 0;
    const auto put = [&](char32_t c) {
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) out += static_cast<char>(0xC0 | (c >> 6)), out += static_cast<char>(0x80 | (c & 0x3F));
        else if (c < 0x10000) out += static_cast<char>(0xE0 | (c >> 12)), out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)), out += static_cast<char>(0x80 | (c & 0x3F));
        else out += static_cast<char>(0xF0 | (c >> 18)), out += static_cast<char>(0x80 | ((c >> 12) & 0x3F)), out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)), out += static_cast<char>(0x80 | (c & 0x3F));
    };
    for (std::size_t i = 0; i < text.size();) {
        if (written == longest) return out += "\xE2\x80\xA6";  // …
        const auto byte = static_cast<unsigned char>(text[i]);
        char32_t c = U'?';
        std::size_t length = byte < 0x80 ? 1 : (byte >> 5) == 0x6 ? 2 : (byte >> 4) == 0xE ? 3 : (byte >> 3) == 0x1E ? 4 : 0;
        if (length == 1) c = byte;
        else if (length && i + length <= text.size()) {
            c = byte & (0xFF >> (length + 1));
            for (std::size_t k = 1; k < length; ++k) {
                const auto next = static_cast<unsigned char>(text[i + k]);
                if ((next >> 6) != 0x2) {
                    length = 0;
                    break;
                }
                c = (c << 6) | (next & 0x3F);
            }
            // longer than it needs to be, half of a surrogate pair, or past the last character there is
            if (length && (c < (length == 2 ? 0x80u : length == 3 ? 0x800u : 0x10000u) || (c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF)) length = 0;
        } else {
            length = 0;
        }
        if (!length) c = U'?', length = 1;  // not UTF-8: one byte is passed over
        i += length;
        const bool control = c < 0x20 || (c >= 0x7F && c < 0xA0) || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) ||
                             c == 0xFEFF || (c >= 0xFFF9 && c <= 0xFFFB) || (c >= 0xE0000 && c <= 0xE007F);
        put(control ? U' ' : c), ++written;
    }
    return out;
}

namespace {
// What was done on a document through these tools, for as long as the program runs: it goes on when the document is
// closed and opened again (another tab of a window, another open), unlike what one Commands counts.
struct Tally {
    std::size_t calls = 0, failed = 0, changes = 0;
    double tool_seconds = 0;
    std::string first_at, last_at;
};
std::mutex tallies_lock;
std::map<std::string, Tally>& tallies() {
    static std::map<std::string, Tally> all;
    return all;
}
}  // namespace

Commands::~Commands() = default;

Commands::Commands(const std::vector<fs::path>& roots, CommandLimits limits, CommandOptions options) : limits_(limits), options_(options) {
    if (roots.empty()) throw std::invalid_argument("at least one folder that may be opened is needed");
    for (const auto& root : roots) {
        std::error_code ec;
        if (!root.is_absolute()) throw std::invalid_argument("a folder that may be opened must be given by its absolute path: " + root.string());
        const fs::path real = fs::canonical(root, ec);
        if (ec || !fs::is_directory(real, ec)) throw std::invalid_argument("not a folder: " + root.string());
        roots_.push_back(real), named_roots_.push_back(root.lexically_normal());
    }
    if (!options_.eval_folder.empty()) {
        std::error_code ec;
        if (!options_.eval_folder.is_absolute()) throw std::invalid_argument("the evaluation folder must be given by its absolute path");
        eval_ = fs::canonical(options_.eval_folder, ec);
        if (ec || !fs::is_directory(eval_, ec)) throw std::invalid_argument("the evaluation folder is not a folder: " + options_.eval_folder.string());
    }
    tools_ = tools_of(limits_, options_);
}

std::vector<CommandTool> Commands::tools_of(const CommandLimits& limits_, const CommandOptions& options_) {
    std::vector<CommandTool> tools_;
    const auto whole = [](std::size_t low, std::size_t high, const char* what) { return json{{"type", "integer"}, {"minimum", low}, {"maximum", high}, {"description", what}}; };
    const auto size = [](double low, double high, const char* what) { return json{{"type", "number"}, {"minimum", low}, {"maximum", high}, {"description", what}}; };
    const std::size_t last_frame = limits_.frames - 1;
    const json offset = whole(0, 4'294'967'295u, "How many entries to pass over (default 0).");
    const json limit = whole(1, limits_.list, "How many entries to give at most (default and most: the largest list an answer holds).");
    tools_ = {
        {"open",
         options_.window && options_.control
             ? "Opens a point cloud file, a folder of LiDAR frames, or one sequence of a dataset in the user's MapBarber window, in a tab of its own (below the "
               "folders the user allowed; a document that is open already comes to the front), or chooses which frames of the document in front are looked at "
               "(its path as `info` gives it). Nothing is changed on disk. Answers as `info` does."
         : options_.window
             ? "Chooses which frames of the document in front in the user's MapBarber window are looked at: its path as `info` gives it, and the frames. Other "
               "documents are opened by the user, in the window. Answers as `info` does."
             : "Opens a point cloud file, a folder of LiDAR frames, or one sequence of a dataset (KITTI, nuScenes, Argoverse 2) to look at; it takes the place of what "
               "was open. Nothing is changed on disk. A dataset holding several sequences answers with their names: open one as path::sequence. Answers as `info` does.",
         properties({{"path", {{"type", "string"}, {"minLength", 1}, {"maxLength", 4096},
                               {"description", "Absolute path of a file or folder below the folders this program may open; folder::sequence for one sequence of a dataset."}}},
                     {"first_frame", whole(0, last_frame, "First frame to look at (default 0).")},
                     {"last_frame", whole(0, last_frame, "Last frame to look at (default: the first one only).")}},
                    {"path"})},
        {"info", "What is open: frames, points and classes, which frames have labels or boxes, and which frames are looked at. With `describe`, the "
                 "description and arguments of a tool as they are now (a copy of the tools kept from earlier may be old). Works with nothing open, too.",
         properties({{"timing", {{"type", "boolean"}, {"description", "Also tell how many calls were made since the document was opened and how long they took (default false)."}}},
                     {"describe", {{"type", "string"}, {"minLength", 1}, {"maxLength", 64}, {"description", "Name of a tool: its description and arguments as they are now."}}}})},
        {"class_stats", "Points of each class among the frames looked at, and how many have no label.", properties({{"offset", offset}, {"limit", limit}})},
        {"list_objects", "Labeled objects (instances) among the frames looked at: number, class, points, frames they are in, and the box of space they fill.",
         properties({{"class", whole(1, 65535, "Only objects of this class number.")}, {"offset", offset}, {"limit", limit}})},
        {"list_boxes", "The 3D boxes of one frame: class, object number, centre, size and heading, in the frame's own coordinates and in the world's. "
                       "yaw and world_yaw are in radians; yaw_degrees and world_yaw_degrees give the same in degrees, as `boxes` takes it.",
         properties({{"frame", whole(0, last_frame, "Number of the frame, from 0.")}, {"offset", offset}, {"limit", limit}}, {"frame"})},
        {"find_problems",
         "Looks for labels worth a second look among the frames looked at, and says how many points there are, in which frames, and a few places where: "
         "next_unlabeled (the largest connected group without a label), disagreeing (points whose labeled neighbours mostly say something else), islands "
         "(small detached patches of a class), conflicts (a point of another frame at the same place says something else), mixed_objects (points of an object "
         "whose class is not the one most of the object has: a label that bled over), split_objects (every piece of an object but its largest, pieces "
         "`gap` apart, default 0.15), mixed_segments (labeled points of a segment whose class is not the one most of the segment has; needs `segments`).",
         properties({{"kind", {{"type", "string"}, {"enum", {"next_unlabeled", "disagreeing", "islands", "conflicts", "mixed_objects", "split_objects", "mixed_segments"}},
                               {"description", "What to look for."}}},
                     {"gap", size(0.001, 100.0, "Metres between points that still belong together (next_unlabeled, islands; default 0.5 for frames, 0.2 for a single cloud).")},
                     {"largest", whole(1, 10'000'000, "Most points a patch may have to count as an island (default 20).")},
                     {"radius", size(0.001, 100.0, "Metres within which points of different frames are at the same place (conflicts; default 0.1).")}},
                    {"kind"})}};

    const auto point = [](const char* what) { return json{{"type", "array"}, {"items", {{"type", "number"}, {"minimum", -1e7}, {"maximum", 1e7}}}, {"minItems", 3}, {"maxItems", 3}, {"description", what}}; };
    const auto pixel = [](const char* what) { return json{{"type", "array"}, {"items", {{"type", "number"}, {"minimum", -1e5}, {"maximum", 1e5}}}, {"minItems", 2}, {"maxItems", 2}, {"description", what}}; };
    const auto choice = [](std::vector<std::string> of, const char* what) { return json{{"type", "string"}, {"enum", std::move(of)}, {"description", what}}; };
    const auto numbers = [](const char* what) { return json{{"type", "array"}, {"items", {{"type", "integer"}, {"minimum", 0}, {"maximum", 65535}}}, {"minItems", 0}, {"maxItems", 256}, {"description", what}}; };
    const json flag = {{"type", "boolean"}, {"description", "true or false."}};
    const json a_class = whole(0, 65535, "Number of a class (see class_stats).");
    const json gap = size(0.001, 100.0, "Metres between points that still belong together.");
    const json least = whole(1, 10'000'000, "Fewest points of an object (default 20).");
    if (options_.pictures)
        tools_.push_back({"picture",
                          "A picture of the points looked at, to see what counts cannot tell: from above (view top, the default), front, side or iso, or from a camera "
                          "of your own (eye, focus, up); the whole scene, or the cube of `span` metres around `centre`. Coloured by class (suggestions paler, no label "
                          "grey), height, intensity or object; chosen points are yellow; 3D boxes are drawn as edges. The answer gives the camera: `select` by rectangle "
                          "with that camera chooses points by their pixels in the picture.",
                          properties({{"view", choice({"top", "front", "side", "iso"}, "From where, when no camera is given (default top: x to the right, y up).")},
                                      {"centre", point("Middle of the part to show, world coordinates; with span.")},
                                      {"span", size(0.1, 100000.0, "Side of the cube shown around centre, in metres; points outside it are left out.")},
                                      {"eye", point("Where the camera stands; with focus.")},
                                      {"focus", point("What the camera looks at.")},
                                      {"up", point("Which way is up for the camera (default 0 0 1).")},
                                      {"colour", choice({"class", "height", "intensity", "object"}, "What the colours tell (default class).")},
                                      {"width", whole(64, 1280, "Width in pixels (default 768).")},
                                      {"height", whole(64, 1280, "Height in pixels (default 576).")},
                                      {"point_size", whole(1, 6, "Pixels a point is wide (default 2).")},
                                      {"boxes", {{"type", "boolean"}, {"description", "Draw the 3D boxes (default true)."}}}}),
                          false, false});
    // ---- changing the document in memory
    const json classes_list = {{"type", "array"}, {"items", {{"type", "integer"}, {"minimum", 0}, {"maximum", 65535}}}, {"minItems", 1}, {"maxItems", 256},
                               {"description", "Numbers of classes (0: no label)."}};
    const json token = whole(0, 9'007'199'254'740'991u, "The `selection` number `select` answered with: refused when the selection changed since.");
    json choosing = properties({{"by", choice({"sphere", "box", "oriented_box", "class", "object", "segment", "rectangle", "polygon", "photo", "smart", "problem", "all", "none",
                                               "back", "invert", "outliers", "sparse", "surplus", "ground", "above_ground", "streaks"},
                                              "How to choose.")},
                                {"how", choice({"replace", "add", "remove", "intersect"}, "What to do with what was chosen before (default replace; intersect: keep what is found again).")},
                                {"of_class", classes_list},
                                {"centre", point("x y z in metres, world coordinates (sphere, oriented_box).")},
                                {"radius", size(0.001, 100.0, "Metres (sphere; conflicts of a problem, default 0.1; smart plane: the patch fitted first).")},
                                {"low", point("Lowest corner of the box, world coordinates.")},
                                {"high", point("Highest corner of the box.")},
                                {"size", {{"type", "array"}, {"items", {{"type", "number"}, {"minimum", 0.001}, {"maximum", 100000.0}}}, {"minItems", 3}, {"maxItems", 3},
                                          {"description", "oriented_box: length, width and height in metres."}}},
                                {"yaw", size(-360.0, 360.0, "oriented_box: degrees the box is turned about the vertical (length along x at 0).")},
                                {"class", a_class},
                                {"object", whole(1, 4'294'967'295u, "Number of an object (see list_objects).")},
                                {"eye", point("Where the camera stands (rectangle, polygon; `picture` answers with its camera).")},
                                {"focus", point("What the camera looks at.")},
                                {"up", point("Which way is up for the camera.")},
                                {"width", size(1.0, 100000.0, "Width of the camera's picture in pixels.")},
                                {"height", size(1.0, 100000.0, "Height of the camera's picture in pixels.")},
                                {"a", pixel("One corner of the rectangle in pixels, y downwards.")},
                                {"b", pixel("The opposite corner.")},
                                {"outline", {{"type", "array"}, {"items", pixel("A corner in pixels, y downwards.")}, {"minItems", 3}, {"maxItems", 64},
                                             {"description", "polygon: the corners of the outline in order, in pixels of the camera's picture."}}},
                                {"front_only", {{"type", "boolean"}, {"description", "Only what the camera sees first, not what lies behind it (default true)."}}},
                                {"tolerance", size(0.0, 100.0, "How far behind the nearest point 'front only' still takes, in metres (default 0.1); ground: height above it that still counts.")},
                                {"point", point("A point of what is meant, world coordinates (smart).")},
                                {"mode", choice({"object", "plane", "surface"}, "Smart: what to find around the point (default object).")},
                                {"gap", gap},
                                {"bend", size(0.0, 180.0, "Smart: stop where the surface bends more than this many degrees (default 30; 0: do not stop); for a surface also how much it may bend between two points.")},
                                {"reach", size(0.01, 100000.0, "Smart: how far around the point is searched, in metres (default 5). On dense clouds give 0.3 to 1; when too many points lie within it, it is made smaller by itself and the answer says so.")},
                                {"clearance", size(0.0, 10.0, "Smart, object: the ground within this many metres below the object is left out (default 0.15).")},
                                {"flatness", size(0.001, 100000.0, "Smart, plane: how far a point may lie off the plane, in metres (default 0.03).")},
                                {"inside_low", point("Smart: grow only inside the box from here to inside_high (world coordinates): keeps it from running into what touches the object.")},
                                {"inside_high", point("Smart: the other corner of that box.")},
                                {"stop_at_labels", {{"type", "boolean"}, {"description", "Smart: do not grow into labeled points (default false)."}}},
                                {"stop_at_classes", classes_list},
                                {"neighbours", whole(1, 256, "outliers: how many neighbours a point is compared with (default 16).")},
                                {"ratio", size(0.1, 100.0, "outliers: how many standard deviations farther than usual (default 2).")},
                                {"minimum", whole(1, 10000, "sparse: fewest other points within radius (default 3).")},
                                {"leaf", size(0.001, 100.0, "surplus: side of the cubes, in metres (default 0.05).")},
                                {"cell", size(0.05, 50.0, "ground: side of the cells the ground is found in, in metres (default 0.5).")},
                                {"slope", size(0.0, 89.0, "ground: degrees the ground may rise (default 15).")},
                                {"kind", choice({"next_unlabeled", "disagreeing", "islands", "conflicts", "strays", "leftovers", "mixed_objects", "split_objects", "mixed_segments"},
                                                "problem: which.")},
                                {"segments", {{"type", "array"}, {"items", {{"type", "integer"}, {"minimum", 0}, {"maximum", 4'294'967'295u}}}, {"minItems", 1}, {"maxItems", 256},
                                              {"description", "segment: numbers of segments (see the tool `segments`)."}}},
                                {"snap", size(0.0, 1.0, "Whole segments instead of what was found: a segment comes in whole when at least this share of its points was found, and stays out else (0.5 is a good start; needs `segments`). Takes the ragged edge off a lasso, a photo region or a box.")},
                                {"origin", point("streaks: where the scanner stood, world coordinates (default: the middle of the cameras of the photos, when they are open).")},
                                {"linearity", size(0.0, 1.0, "streaks: how much like a line the neighbourhood of a point must be (default 0.8).")},
                                {"angle", size(0.0, 90.0, "streaks: degrees that line may lie off the ray to the scanner (default 20).")},
                                {"largest", whole(1, 10'000'000, "Most points of an island (default 20).")},
                                {"photo", whole(0, 999'999, "photo: number of the photo (see `photos`); with a, b (a rectangle) or outline, in pixels of the whole photo.")},
                                {"far", size(0.1, 1000.0, "photo: farthest a point may lie from the camera, in metres (default 6).")}},
                               {"by"});
    choosing["properties"]["of_class"]["description"] = "Only points of these classes (0: no label). Labeled points asked for so are chosen whatever the rules say.";
    choosing["properties"]["stop_at_classes"]["description"] = "Smart: do not grow into points of these classes.";
    tools_.push_back({"select",
                      "Chooses points among the frames looked at; what is chosen is what `label`, `objects`, `boxes` and `points` then work on. by: sphere (centre, radius), box "
                      "(low, high), oriented_box (centre, size, yaw: a box turned about the vertical), class, object, rectangle (on the screen of a camera: eye, focus, up, "
                      "width, height, a, b), polygon (a lasso on that screen: outline), smart (the object, plane or surface around a point: point, mode, reach, gap, bend, "
                      "clearance, flatness; inside_low/inside_high, stop_at_labels, stop_at_classes keep it from running into what touches it), problem (kind, as "
                      "find_problems, also strays and leftovers of 3D boxes), all, none, back (take the last choice back), invert; for cleaning: outliers, sparse, surplus "
                      "(thinning), ground, above_ground; photo (a region of a photo taken with the scan: photo, a and b or outline; only the points its camera saw, unless "
                      "front_only is false; without depth photos the nearest points hide what lies behind them); segment (segments: whole segments of the tool "
                      "`segments`); streaks (points strung out along the rays of the scanner at the edges of objects: origin, linearity, angle, low and high). snap "
                      "takes whole segments for what any `by` found. of_class keeps only points of given classes, with any `by`. Labeled points protected by the rules are left out "
                      "unless asked for with of_class (the answer says how many were held back). The answer gives how many are chosen, by class, the space they fill, "
                      "and a `selection` number to pass on, so that nothing changes in between. To choose and label in one go, give `choose` to `label`.",
                      choosing, true, false});
    json chosen_by = choosing;
    chosen_by["properties"].erase("how");
    chosen_by["description"] = "Choose and label in one call: what `select` takes (without how).";
    tools_.push_back({"label",
                      std::string("Gives points a class: those chosen (where: selection), those `choose` finds (what `select` takes, in the same call), or those within a "
                                  "sphere (where: sphere, centre, radius). ") +
                          (options_.edits ? "as: suggestion (pale, for the user to accept or reject; only points without a label) or label (at once; class 0 takes the label away; "
                                            "overwrite_classes: [..] labels over labels of those classes in this call, overwrite: true over any, locked classes aside). Points of "
                                            "another object that this covers less than half of keep their labels unless named in replace_objects: a label does not bleed into a "
                                            "neighbour. The answer says from which classes points changed, which objects were touched, and for an object how many pieces it "
                                            "lies in; dry_run says it without changing anything. "
                                          : "They become suggestions: pale labels on points that have none, which the user accepts or rejects. ") +
                          "Give the `selection` number `select` answered with, so that a selection changed in between is refused. One step of undo.",
                      properties({{"class", a_class},
                                  {"where", choice({"selection", "sphere"}, "Which points (default selection).")},
                                  {"choose", chosen_by},
                                  {"selection", token},
                                  {"centre", point("x y z in metres, world coordinates (sphere).")},
                                  {"radius", size(0.001, 100.0, "Metres (sphere).")},
                                  {"as", choice(options_.edits ? std::vector<std::string>{"suggestion", "label"} : std::vector<std::string>{"suggestion"}, "Default: suggestion.")},
                                  {"overwrite", {{"type", "boolean"}, {"description", "As a label: over labels of every class the rules would protect, in this call only (default false). Prefer overwrite_classes."}}},
                                  {"own_object", {{"type", "boolean"}, {"description", "As a label: the points also become one new object (default false). Label an object as one, so that what bleeds over can be found."}}},
                                  {"object", whole(1, 65535, "As a label: the points join this object, which is there already (to add a piece to it).")},
                                  {"overwrite_classes", [&] {
                                       json over = classes_list;
                                       over["description"] = "As a label: over labels of these classes only, the rest keeps its labels (what to give in place of overwrite: true).";
                                       return over;
                                   }()},
                                  {"replace_objects", {{"type", "array"}, {"items", {{"type", "integer"}, {"minimum", 1}, {"maximum", 65535}}}, {"minItems", 1}, {"maxItems", 256},
                                                       {"description", "As a label: objects this may cut into. Points of any other object that this covers less than half of keep their labels."}}},
                                  {"any_object", {{"type", "boolean"}, {"description", "As a label: cut into any object (default false). Rarely right."}}},
                                  {"dry_run", {{"type", "boolean"}, {"description", "Only say what would change (from which classes, which objects), change nothing (default false)."}}},
                                  {"frame", whole(0, last_frame, "Only the points of this frame, of those looked at (default: every frame looked at).")}},
                                 {"class"}),
                      true, false});
    tools_.push_back({"classes",
                      std::string("The classes points are labeled with (class_stats lists them). action: add (a new class: name, and if wanted rgb, role and number; answers "
                                  "with its number)") +
                          (options_.edits ? ", edit (number, and what to change: name, rgb, role), remove (number: the class leaves the list; points of it keep their number until "
                                            "they are labeled anew), preset (the whole list is replaced by indoor, semantickitti, las or blank). "
                                          : ". Existing classes are changed by the user. ") +
                          "One step of undo.",
                      properties({{"action", choice(options_.edits ? std::vector<std::string>{"add", "edit", "remove", "preset"} : std::vector<std::string>{"add"}, "What to do.")},
                                  {"number", whole(1, 65535, "Number of the class (add: default the next free one).")},
                                  {"name", {{"type", "string"}, {"minLength", 1}, {"maxLength", 64}, {"description", "Name of the class."}}},
                                  {"rgb", {{"type", "array"}, {"items", {{"type", "integer"}, {"minimum", 0}, {"maximum", 255}}}, {"minItems", 3}, {"maxItems", 3},
                                           {"description", "Colour: red, green, blue (default: one of its own)."}}},
                                  {"role", choice({"obstacle", "free", "ignore"}, "What the class means when maps are made of the points (default: by its name).")},
                                  {"preset", choice({"indoor", "semantickitti", "las", "blank"}, "preset: which list.")}},
                                 {"action"}),
                      true, false});
    tools_.push_back({"suggestions",
                      std::string("Labels that are only suggested, among the frames looked at. action: reject (take them all away), fill_gaps (unlabeled points take the class of "
                                  "most labeled points within radius, as suggestions), propagate (carry labels of what does not move to every other frame, as suggestions for points "
                                  "within radius; needs poses), import (suggestions from a label file, or a folder with one label file a frame: path)") +
                          (options_.edits ? ", accept (make them labels; boxes below score stay suggestions)." : "."),
                      properties({{"action", choice(options_.edits ? std::vector<std::string>{"reject", "fill_gaps", "propagate", "import", "accept"}
                                                                   : std::vector<std::string>{"reject", "fill_gaps", "propagate", "import"},
                                                    "What to do.")},
                                  {"radius", size(0.001, 100.0, "Metres (fill_gaps, propagate; default 0.1).")},
                                  {"score", size(0.0, 1.0, "accept: boxes with a lower score stay suggestions (default 0.6).")},
                                  {"path", {{"type", "string"}, {"minLength", 1}, {"maxLength", 4096}, {"description", "import: absolute path of a label file or folder below the allowed folders."}}},
                                  {"within", choice({"segments"}, "fill_gaps: only inside segments: unlabeled points of a segment take the class most of its labels have, when `share` of it is labeled and that class has `purity` of those labels; nothing goes from one segment to the next (needs `segments`).")},
                                  {"purity", size(0.5, 1.0, "fill_gaps within segments: share of the labels the class must have (default 0.8).")},
                                  {"share", size(0.0, 1.0, "fill_gaps within segments: share of the segment that must be labeled (default 0.3).")},
                                  {"low", point("fill_gaps: lowest corner of a part of the world to fill; its points are taken whole, not a sample.")},
                                  {"high", point("fill_gaps: highest corner of that part.")}},
                                 {"action"}),
                      true, false});
    tools_.push_back({"segments",
                      "Cuts a part of the points into segments: small pieces that each lie on one object, joined where the surface runs on smoothly and keeps its "
                      "colour, cut at sharp bends and colour steps. Label by whole segments (select by segment, or `snap` with any other way of choosing) and the "
                      "edge of a label follows the edge of an object instead of a lasso. action: make (low, high: the part, at most 8 million points; voxel, "
                      "angle, colour, crease, scale, min_points), list (near and radius, low and high, class, unlabeled, mixed; offset, limit), split (segment, axis, at: "
                      "what lies above `at` becomes a new segment), refine (segment, made again with its own settings, finer as a rule), merge (segments: all "
                      "become the first), clear. Every answer lists segments, the largest first: points, unlabeled, centre, low, high, shape (linear: a streak, "
                      "cable or pole; planar; scatter), classes and objects in it, purity. Segments are worked out from the points and kept until made again; "
                      "they change no label.",
                      properties({{"action", choice({"make", "list", "split", "refine", "merge", "clear"}, "What to do.")},
                                  {"low", point("make: lowest corner of the part to cut (default: all that is shown); list: only segments reaching into the box to high.")},
                                  {"high", point("Highest corner of that part.")},
                                  {"voxel", size(0.005, 2.0, "make, refine: side of the cubes the pieces are made of, in metres (default 0.05).")},
                                  {"angle", size(1.0, 90.0, "make, refine: degrees of bend that are never crossed (default 25).")},
                                  {"colour", size(0.0, 1.0, "make, refine: colour step never crossed, 0..1 (default 0.25 when the points have colours; 0: colours unused).")},
                                  {"scale", size(0.0, 100000.0, "make, refine: larger gives larger segments (default 20).")},
                                  {"crease", size(0.0, 0.34, "make, refine: a cube whose points fold more than this is an edge and is not crossed (default 0.05; 0: off; larger: fewer cuts).")},
                                  {"min_points", whole(1, 1'000'000, "make, refine: smaller segments join a neighbour (default 30).")},
                                  {"segment", whole(0, 4'294'967'295u, "split, refine: number of the segment.")},
                                  {"segments", {{"type", "array"}, {"items", {{"type", "integer"}, {"minimum", 0}, {"maximum", 4'294'967'295u}}}, {"minItems", 2}, {"maxItems", 256},
                                                {"description", "merge: numbers of the segments."}}},
                                  {"axis", choice({"x", "y", "z"}, "split: across which axis of the world.")},
                                  {"at", size(-1e7, 1e7, "split: where, in metres along the axis.")},
                                  {"near", point("list: only segments within radius of this point.")},
                                  {"radius", size(0.0, 1000.0, "list: metres around near (default 1).")},
                                  {"class", whole(0, 65535, "list: only segments with points of this class.")},
                                  {"unlabeled", {{"type", "boolean"}, {"description", "list: only segments with unlabeled points."}}},
                                  {"mixed", {{"type", "boolean"}, {"description", "list: only segments whose labels disagree (purity below 0.95)."}}},
                                  {"offset", offset},
                                  {"limit", limit}},
                                 {"action"}),
                      false, false});
    if (options_.edits) {
        tools_.push_back({"objects",
                          "Objects (instances) of the frames looked at. action: split (the points of a class become one object for each connected group: class, gap, "
                          "min_points), merge_selection (the chosen points become one object), dissolve (an object's points keep their class but are no object any more: "
                          "object), set_class (an object's points and boxes take another class: object, class), take_leftovers (unlabeled points hanging on to a boxed "
                          "object join it, and its box widens). One step of undo each.",
                          properties({{"action", choice({"split", "merge_selection", "dissolve", "set_class", "take_leftovers"}, "What to do.")},
                                      {"class", whole(1, 65535, "split, set_class: number of the class.")},
                                      {"selection", token},
                                      {"object", whole(1, 4'294'967'295u, "dissolve, set_class: number of the object.")},
                                      {"gap", gap},
                                      {"min_points", least}},
                                     {"action"}),
                          true, false});
        tools_.push_back({"boxes",
                          "3D boxes of the frames looked at. action: for_class (split a class into objects and fit a box to each: class), for_objects (a box for every "
                          "object that has none), from_selection (a box around the chosen points), add (a box by numbers, where no points say it: frame, class, centre, size, "
                          "and if wanted yaw and object), refit (fit a box again to its object's points: frame, box), set (correct a box by numbers: frame, box, and any "
                          "of centre, size, yaw, class), delete (remove one box: frame, box), track (follow every hand-made box through the "
                          "frames looked at, labeling its object: direction; unsure ones become suggestions), track_again (follow one corrected box again both ways: frame, "
                          "box). One step of undo each.",
                          properties({{"action", choice({"for_class", "for_objects", "from_selection", "add", "refit", "set", "delete", "track", "track_again"}, "What to do.")},
                                      {"object", whole(1, 65535, "add: number of the object the box belongs to (default: none).")},
                                      {"selection", token},
                                      {"centre", point("add, set: middle of the box, world coordinates.")},
                                      {"size", {{"type", "array"}, {"items", {{"type", "number"}, {"minimum", 0.01}, {"maximum", 1000.0}}}, {"minItems", 3}, {"maxItems", 3},
                                                {"description", "add, set: length, width and height in metres."}}},
                                      {"yaw", size(-360.0, 360.0, "add, set: heading in degrees, about the vertical.")},
                                      {"class", whole(1, 65535, "for_class, add, set: number of the class.")},
                                      {"frame", whole(0, last_frame, "Number of the frame the box is in.")},
                                      {"box", whole(0, 100'000, "Index of the box in its frame (see list_boxes).")},
                                      {"direction", choice({"forward", "backward"}, "track: forwards or backwards in time (default forward).")},
                                      {"gap", gap},
                                      {"min_points", least},
                                      {"reach", size(0.1, 50.0, "track: how far an object may move beyond what is expected, in metres (default 1.5).")},
                                      {"score", size(0.0, 1.0, "track: a lower score makes labels and box a suggestion (default 0.6).")}},
                                     {"action"}),
                          true, false});        tools_.push_back({"points",
                          "The points themselves, of a single cloud (frames of a sequence are never changed). action: delete_selection (the chosen points are taken out: "
                          "choose them with `select`, for cleaning by outliers, sparse, surplus, ground or above_ground). They only count as gone: undo brings them "
                          "back, and the file is not changed until the cloud is saved.",
                          properties({{"action", choice({"delete_selection"}, "What to do.")}, {"selection", token}}, {"action"}), true, false});
    }
    tools_.push_back({"rules",
                      options_.window && !options_.control
                          ? "Tells what labeling may touch, as the user set it in the window (rule unlabeled, all, or only a class; locked and hidden classes). It cannot be "
                            "changed from here: give no arguments."
                          : "What labeling may touch: rule unlabeled (only points without a label, the default), all, or only (only points of rule_class); locked classes are "
                            "never changed; hidden classes are neither chosen nor labeled. Without arguments it tells the rules as they are.",
                      properties({{"rule", choice({"unlabeled", "all", "only"}, "Which points a label may go on.")},
                                  {"rule_class", whole(1, 65535, "The class of rule 'only'.")},
                                  {"locked", numbers("Numbers of the classes that are never changed.")},
                                  {"hidden", numbers("Numbers of the classes that are neither chosen nor labeled.")}}),
                      true, false});
    tools_.push_back({"history",
                      options_.window && !options_.control
                                      ? "Takes the last change back (undo), or makes it again (redo) - when that change was made through these tools; the user's own steps are "
                                        "the user's to take back, in the window."
                                      : "Takes the last change back (undo), or makes it again (redo). Every changing tool is one step.",
                      properties({{"action", choice({"undo", "redo"}, "Which way.")}}, {"action"}), true, false});
    if (options_.window && options_.control)
        tools_.push_back({"view",
                          "Turns the view of the user's MapBarber window, so that the user sees what is meant: from above, front, side or iso (look), onto the cube of "
                          "`span` metres around `centre`, coloured by height, intensity, class, instance or rgb. Changes nothing in the document.",
                          properties({{"look", choice({"top", "front", "side", "iso"}, "From where.")},
                                      {"centre", point("Middle of the part to bring into view, world coordinates; with span.")},
                                      {"span", size(0.1, 100000.0, "Side of the cube to bring into view, in metres.")},
                                      {"colour", choice({"height", "intensity", "class", "instance", "rgb"}, "What the colours tell.")}}),
                          false, false});
    if (options_.writes) {
        const json confirm = {{"type", "string"}, {"minLength", 1}, {"maxLength", 64}, {"description", "The word a call without it answered with. Without it nothing is written."}};
        tools_.push_back({"save",
                          "Writes labels, boxes and classes into the document's work folder, as the editor's own save does (suggestions become ordinary labels). Without "
                          "`confirm` nothing is written: the answer lists the files that would be, and a word to confirm with. Ask the user before confirming.",
                          properties({{"confirm", confirm},
                                      {"as", {{"type", "string"}, {"minLength", 1}, {"maxLength", 4096},
                                              {"description", "For a single cloud whose points were deleted: absolute path of a new file beside it to write the cloud to (its ending "
                                                              "says the format: .pcd, .ply, .las, .bin …). The file it was opened from is not written over."}}}}),
                          false, true});
        tools_.push_back({"export",
                          "Writes the labels and boxes in benchmark layouts into a new folder below the work folder: semantic (SemanticKITTI), kitti, tracking (KITTI "
                          "tracking), tracklets (KITTI raw), nuscenes, pcdet (OpenPCDet). Without `confirm` nothing is written, as with save. Ask the user before confirming.",
                          properties({{"folder", {{"type", "string"}, {"minLength", 1}, {"maxLength", 4096}, {"description", "Absolute path of the folder to write into, below the document's work folder."}}},
                                      {"formats", {{"type", "array"}, {"items", {{"type", "string"}, {"enum", {"semantic", "kitti", "tracking", "tracklets", "nuscenes", "pcdet"}}}},
                                                   {"minItems", 1}, {"maxItems", 6}, {"description", "Which layouts."}}},
                                      {"suggestions_too", {{"type", "boolean"}, {"description", "Also write labels and boxes that are only suggested (default false)."}}},
                                      {"confirm", confirm}},
                                     {"folder", "formats"}),
                          false, true});
    }
    if (!options_.window || options_.control)
        tools_.push_back({"clip",
                          std::string("What is shown: a range of coordinates (low, high) and one side of a plane (a slice: slice_axis, slice_at, keep; tilt turns the plane "
                                      "about the two other axes, around `through`). Hidden points are neither chosen nor labeled, and pictures and photos leave them out: "
                                      "cut away what touches an object before choosing it. action: set (the whole clip, as given), clear (show everything), show (default: "
                                      "tell it). Changes nothing in the document") +
                              (options_.window ? "; the window's view and panel follow." : "."),
                          properties({{"action", choice({"set", "clear", "show"}, "What to do (default show).")},
                                      {"low", point("set: lowest corner of the range, world coordinates (default: no limit).")},
                                      {"high", point("set: highest corner of the range (default: no limit).")},
                                      {"slice_axis", choice({"x", "y", "z"}, "set: the axis the slicing plane is across (no slice without it).")},
                                      {"slice_at", size(-1e6, 1e6, "set: where the plane crosses that axis, in metres.")},
                                      {"keep", choice({"below", "above"}, "set: which side of the plane stays shown (default below).")},
                                      {"tilt", {{"type", "array"}, {"items", {{"type", "number"}, {"minimum", -89.0}, {"maximum", 89.0}}}, {"minItems", 2}, {"maxItems", 2},
                                                {"description", "set: degrees the plane is turned about the two other axes (default 0 0)."}}},
                                      {"through", point("set: a point the turned plane passes through (default: the middle of what is looked at).")}}),
                          true, false});
    if (options_.pictures)
        tools_.push_back({"photos",
                          "Photos taken with the scan: colour pictures with the pose and lens of each camera, and depth pictures that say what each camera saw first. "
                          "action: open (without folder: the photos a KITTI object, tracking or raw document keeps, camera 2's of each frame, photo k taken with "
                          "frame k and showing its points only; else folder below the allowed folders; color and depth: file names with the photo's number as %06d; source: an .npz file in that "
                          "folder holding the camera matrices and poses, by default under the names K_color, T_W_C (camera to world), D_color (k1 k2 p1 p2 k3), K_depth, "
                          "T_W_D; depth_scale: metres a depth unit, default 0.001), info, find (the photos that show a point, or the points chosen: limit, far), show (a "
                          "part of one photo as a picture, with the chosen points or the labels drawn where the camera saw them: photo, point or the selection, size, "
                          "overlay, max_size). `select` by photo then chooses the points under a region of a photo. Photos go to the model's provider like pictures.",
                          properties({{"action", choice({"open", "info", "find", "show"}, "What to do.")},
                                      {"folder", {{"type", "string"}, {"minLength", 1}, {"maxLength", 4096}, {"description", "open: absolute path of the photos' folder (leave it out for a KITTI document's own photos)."}}},
                                      {"color", {{"type", "string"}, {"minLength", 3}, {"maxLength", 256}, {"description", "open: colour photos, e.g. color/%06d.jpg (PNG or JPEG)."}}},
                                      {"depth", {{"type", "string"}, {"minLength", 3}, {"maxLength", 256}, {"description", "open: 16-bit depth pictures, e.g. depth/%06d.png."}}},
                                      {"depth_scale", size(1e-6, 1.0, "open: metres a depth unit (default 0.001).")},
                                      {"source", {{"type", "string"}, {"minLength", 1}, {"maxLength", 256}, {"description", "open: the .npz file with matrices and poses (default meta.npz)."}}},
                                      {"color_K", {{"type", "string"}, {"minLength", 1}, {"maxLength", 64}, {"description", "open: name of the colour camera matrix in the source."}}},
                                      {"color_poses", {{"type", "string"}, {"minLength", 1}, {"maxLength", 64}, {"description", "open: name of the colour camera poses (N x 4 x 4, camera to world)."}}},
                                      {"color_distortion", {{"type", "string"}, {"minLength", 1}, {"maxLength", 64}, {"description", "open: name of the lens distortion."}}},
                                      {"depth_K", {{"type", "string"}, {"minLength", 1}, {"maxLength", 64}, {"description", "open: name of the depth camera matrix."}}},
                                      {"depth_poses", {{"type", "string"}, {"minLength", 1}, {"maxLength", 64}, {"description", "open: name of the depth camera poses."}}},
                                      {"point", point("find, show: a place in the world.")},
                                      {"limit", whole(1, 20, "find: how many photos at most (default 4).")},
                                      {"far", size(0.1, 1000.0, "find, show: farthest a point may lie from the camera, in metres (default 6).")},
                                      {"photo", whole(0, 999'999, "show: number of the photo.")},
                                      {"size", size(10.0, 5000.0, "show: half the side of the part around `point`, in pixels of the photo (default 200).")},
                                      {"overlay", choice({"selection", "labels", "none"}, "show: what is drawn on it (default selection).")},
                                      {"max_size", size(64.0, 1280.0, "show: longest side of the picture in pixels (default 768).")},
                                      {"opacity", size(0.0, 1.0, "show: how much what is drawn covers the photo (default 0.5; suggestions half of it).")}},
                                     {"action"}),
                          false, false});
    if (!options_.eval_folder.empty())
        tools_.push_back({"snapshot",
                          "Writes the labels as they are now - suggestions included, saved or not - into a folder of their own in the evaluation folder the user "
                          "named, without asking: for measuring how good they are. A single cloud: labels.npz (words: class | object << 16 a point; pending and "
                          "removed: numbers of points only suggested or deleted); frames: labels/<frame>.label for the frames read. Also the boxes, the classes and "
                          "snapshot.json (what was written, and the calls made so far). The same name again writes over that snapshot.",
                          properties({{"name", {{"type", "string"}, {"minLength", 1}, {"maxLength", 64},
                                                {"description", "Name of the snapshot's folder: letters, digits, '.', '_' and '-'."}}}},
                                     {"name"}),
                          false, true});
    return tools_;
}

bool Commands::inside(const fs::path& real) const {
    return std::any_of(roots_.begin(), roots_.end(), [&](const fs::path& root) { return below(root, real); });
}

fs::path Commands::allowed(const std::string& text) const {
    if (text.empty()) throw Refused{"invalid_argument", "the path is empty"};
    if (text.find('\0') != std::string::npos) throw Refused{"invalid_argument", "the path holds a character no path has"};
    const fs::path given(text);
    if (!given.is_absolute()) throw Refused{"invalid_argument", "the path must be absolute (start with /)"};
    // First by its words alone: of what lies outside, not even whether it exists is told.
    const fs::path plain = given.lexically_normal();
    const bool named = std::any_of(roots_.begin(), roots_.end(), [&](const fs::path& root) { return below(root, plain); }) ||
                       std::any_of(named_roots_.begin(), named_roots_.end(), [&](const fs::path& root) { return below(root, plain); });
    if (!named) throw Refused{"not_allowed", "the path lies outside the folders this program may open"};
    std::error_code ec;
    const fs::path real = fs::canonical(given, ec);
    if (ec) throw Refused{"not_found", "there is no such file or folder"};
    if (!inside(real)) throw Refused{"not_allowed", "the path leads, by a link, outside the folders this program may open"};
    return real;
}

void Commands::check_link(const fs::path& path) const {
    std::error_code ec;
    if (fs::symlink_status(path, ec).type() == fs::file_type::not_found || ec) return;  // nothing there to read
    const fs::path real = fs::canonical(path, ec);
    if (ec || !inside(real)) throw Refused{"not_allowed", "a file this would read is a link that leads outside the folders this program may open"};
}

namespace {
void check_frame_of(const frames::Sequence& sequence, std::size_t index, const std::function<void(const fs::path&)>& check_link) {
    check_link(sequence.paths()[index]);
    check_link(sequence.label_path(index));
    check_link(sequence.box_path(index));
}
}  // namespace

void Commands::check_frame(std::size_t index) const {
    if (const auto* sequence = document_->sequence()) check_frame_of(*sequence, index, [this](const fs::path& path) { check_link(path); });
}

Document& Commands::need_document() const {
    if (!document_) throw Refused{"no_document", "nothing is open yet: use the tool 'open' first"};
    return *document_;
}

json Commands::data(std::string_view text) {
    gave_data_ = true;
    return {{"data", harmless(text, limits_.text)}};
}

void Commands::show(std::size_t first, std::size_t last) {
    Document& document = *document_;
    const std::size_t size = document.size();
    if (first >= size || last >= size) throw Refused{"invalid_argument", "there are " + std::to_string(size) + " frames, numbered from 0 to " + std::to_string(size - 1)};
    if (last < first) throw Refused{"invalid_argument", "'last_frame' must not be before 'first_frame'"};
    if (last - first + 1 > limits_.frames_shown) throw Refused{"too_large", "at most " + std::to_string(limits_.frames_shown) + " frames can be looked at together"};
    std::vector<std::size_t> wanted, fresh;
    std::size_t points = 0;
    const auto give_back = [&] {
        for (const auto index : fresh) document.forget(index);
    };
    try {
        for (std::size_t index = first; index <= last; ++index) {
            if (progress) progress(index - first, last - first + 1);
            check_frame(index);
            const bool held = document.loaded(index);
            points += document.estimate(index);
            if (!held && document.loaded(index)) fresh.push_back(index);
            if (points > limits_.points_shown) throw Refused{"too_large", "these frames hold more than " + std::to_string(limits_.points_shown) + " points: look at fewer of them together"};
            wanted.push_back(index);
        }
    } catch (...) {
        give_back();
        throw;
    }
    if (show_frames) {
        if (!show_frames(wanted)) throw Refused{"failed", "the frames could not be shown"};
    } else {
        editor_->show(std::move(wanted));
    }
}

json Commands::open(const json& arguments) {
    const std::string text = arguments["path"].get<std::string>();
    const auto [folder_text, part] = datasets::split(text);
    if (part) {
        const bool plain = part->size() <= 256 && part->front() != '/' && part->find("..") == std::string::npos &&
                           std::all_of(part->begin(), part->end(), [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '_' || c == '-' || c == '/'; });
        if (!plain) throw Refused{"invalid_argument", "the name of a sequence (after ::) may hold letters, digits, '.', '_', '-' and '/' only, and no '..'"};
    }
    const fs::path real = allowed(folder_text);
    const std::string joined = datasets::join(real.string(), part);
    const std::size_t first = arguments.value("first_frame", std::size_t{0}), last = arguments.value("last_frame", first);
    if (!document_ || joined != opened_) {
        if (attached_) throw Refused{"invalid_argument", "this document is shown in a window: other documents are opened there, by the person at the computer"};
        close();  // the old document's memory first
        const auto link = [this](const fs::path& path) { check_link(path); };
        std::error_code ec;
        std::unique_ptr<Document> document;
        if (fs::is_directory(real, ec)) {
            if (!part) {
                const auto parts = datasets::parts(real.string());
                if (!parts.empty()) {
                    json names = json::array();
                    for (std::size_t k = 0; k < std::min(parts.size(), limits_.list); ++k) names.push_back(data(parts[k]));
                    throw Refused{"choose_sequence", "this dataset holds several sequences: open one of them as path::sequence",
                                  {{"sequences", {{"count", parts.size()}, {"truncated", parts.size() > limits_.list}, {"items", std::move(names)}}}}};
                }
            }
            auto sequence = datasets::open_sequence(joined);
            if (sequence->size() == 0) throw Refused{"failed", "the folder holds no frames"};
            if (sequence->size() > limits_.frames) throw Refused{"too_large", "the sequence has more than " + std::to_string(limits_.frames) + " frames"};
            link(sequence->folder()), link(sequence->scan_folder()), link(sequence->work_folder()), link(sequence->class_file());
            check_frame_of(*sequence, 0, link);  // opening reads the first frame
            document = Document::open(joined, std::move(sequence));
        } else if (fs::is_regular_file(real, ec)) {
            if (part) throw Refused{"invalid_argument", "a single file has no sequences: leave out what follows '::'"};
            const auto format = io::detect(real);
            if (format == io::Format::Bt || format == io::Format::Ot || format == io::Format::Yaml || format == io::Format::Pgm || format == io::Format::Png ||
                format == io::Format::Bmp)
                throw Refused{"invalid_argument", "this is a voxel map or a 2D grid: these tools look at point clouds and LiDAR frames"};
            if (fs::file_size(real, ec) > limits_.file_bytes || ec) throw Refused{"too_large", "the file is larger than these tools open"};
            for (const char* beside : {".labels.npz", ".boxes.json", ".labels.yaml"}) link(fs::path(real.string() + beside));
            link(real.parent_path() / "labels.yaml");
            document = Document::open(real.string());
        } else {
            throw Refused{"invalid_argument", "neither a file nor a folder"};
        }
        own_document_ = std::move(document), document_ = own_document_.get();
        own_editor_ = std::make_unique<LabelEditor>(*document_), editor_ = own_editor_.get();
        opened_ = joined;
    }
    // In a window, a call without frames leaves what the user looks at as it is.
    if (!attached_ || arguments.contains("first_frame") || arguments.contains("last_frame")) show(first, last);
    return info(json::object());
}

json Commands::info(const json& arguments) {
    if (arguments.contains("describe")) {  // what a tool is now: needs no document
        const std::string name = arguments["describe"].get<std::string>();
        const auto found = std::find_if(tools_.begin(), tools_.end(), [&](const CommandTool& one) { return one.name == name; });
        if (found == tools_.end()) throw Refused{"invalid_argument", "there is no such tool here"};
        return {{"tool", found->name}, {"description", found->description}, {"input_schema", found->input_schema}};
    }
    Document& document = need_document();
    const auto* sequence = document.sequence();
    const auto& shown = editor_->shown();
    std::size_t points = 0, labeled = 0;
    for (const auto index : shown) {
        const Frame& frame = document.frame(index);
        for (std::size_t p = 0; p < frame.size(); ++p) points += !frame.gone(p), labeled += !frame.gone(p) && frame.cls(p) != 0;
    }
    json out = {{"kind", sequence ? "frames" : "cloud"}, {"title", data(document.title())}};
    if (sequence && !sequence->dataset().empty()) out["dataset"] = sequence->dataset();  // one of this program's own names
    out["frames"] = document.size();
    json looking = {{"count", shown.size()}};
    if (!shown.empty()) {
        looking["first"] = shown.front(), looking["last"] = shown.back();
        looking["first_name"] = data(document.name(shown.front())), looking["last_name"] = data(document.name(shown.back()));
    }
    out["looked_at"] = std::move(looking);
    out["points"] = points, out["labeled_points"] = labeled, out["suggested_points"] = editor_->suggestions();
    out["classes"] = document.classes().numbers().size();
    for (const auto& [key, has] : {std::pair<const char*, bool (Document::*)(std::size_t) const>{"frames_with_labels", &Document::labeled}, {"frames_with_boxes", &Document::boxed}}) {
        std::size_t count = 0;
        json some = json::array();
        for (std::size_t index = 0; index < document.size(); ++index)
            if ((document.*has)(index)) {
                if (some.size() < limits_.list) some.push_back(index);
                ++count;
            }
        out[key] = {{"count", count}, {"truncated", count > some.size()}, {"items", std::move(some)}};
    }
    if (attached_) out["window"] = true, out["path"] = data(opened_);  // what `open` takes to choose frames
    if (!editor_->clip().everything()) out["clip"] = clip_state();
    if (attached_ && other_documents) {
        const auto others = other_documents();
        json names = json::array();
        for (std::size_t k = 0; k < std::min(others.size(), limits_.list); ++k) names.push_back(data(others[k]));
        out["also_open_in_window"] = {{"count", others.size()}, {"truncated", others.size() > limits_.list}, {"items", std::move(names)}};
    }
    out["selected_points"] = editor_->selected();
    out["unsaved_changes"] = editor_->dirty();
    out["may"] = {{"suggest", true}, {"edit", options_.edits}, {"write", options_.writes}};
    out["changes_made_here"] = journal_.size();
    if (arguments.value("timing", false)) {  // only when asked: without it the answer tells of the document alone
        const Session all = session();
        out["session"] = {{"calls", all.calls}, {"failed", all.failed}, {"tool_seconds", std::round(all.tool_seconds * 1000.0) / 1000.0},
                          {"seconds_since_first_call", std::round(all.seconds_since_first_call * 1000.0) / 1000.0}};
        const std::lock_guard<std::mutex> hold(tallies_lock);
        if (const auto it = tallies().find(opened_); it != tallies().end())  // this document, also over earlier opens (this call not yet counted)
            out["document_so_far"] = json{{"calls", it->second.calls}, {"failed", it->second.failed}, {"changing_calls", it->second.changes},
                                      {"tool_seconds", std::round(it->second.tool_seconds * 1000.0) / 1000.0}, {"first_call", it->second.first_at}, {"last_call", it->second.last_at}};
        if (!eval_.empty()) out["recorded_in"] = "mcp_calls.jsonl in the evaluation folder";
    }
    out["poses"] = sequence != nullptr && sequence->poses().has_value();
    out["colours"] = document.has_rgb();
    json fields = json::array();
    const auto& names = document.number_fields();
    for (std::size_t k = 0; k < std::min(names.size(), limits_.list); ++k) fields.push_back(data(names[k]));
    out["fields"] = {{"count", names.size()}, {"truncated", names.size() > limits_.list}, {"items", std::move(fields)}};
    return out;
}

json Commands::class_stats(const json& arguments) {
    Document& document = need_document();
    std::map<std::uint16_t, std::size_t> points;
    std::size_t total = 0;
    for (const auto index : editor_->shown()) {
        const Frame& frame = document.frame(index);
        for (std::size_t p = 0; p < frame.size(); ++p)
            if (!frame.gone(p)) ++points[frame.cls(p)], ++total;
    }
    std::set<std::uint16_t> numbers;  // every class of the list, and every number the labels use
    for (const auto number : document.classes().numbers()) numbers.insert(number);
    for (const auto& [number, _] : points)
        if (number) numbers.insert(number);
    const std::vector<std::uint16_t> ordered(numbers.begin(), numbers.end());
    const Page some = page(arguments, ordered.size(), limits_.list);
    json items = json::array();
    for (std::size_t k = some.from; k < some.from + some.count; ++k) {
        const auto number = ordered[k];
        json item = {{"number", number}, {"points", points.count(number) ? points.at(number) : std::size_t{0}}};
        if (const auto* known = document.classes().find(number)) {
            item["in_maps"] = std::string(labels::role_name(known->role));
            item["name"] = data(known->name);
        }
        items.push_back(std::move(item));
    }
    return {{"points", total}, {"unlabeled", points.count(0) ? points.at(0) : std::size_t{0}}, {"classes", listed(some, std::move(items))}};
}

json Commands::list_objects(const json& arguments) {
    Document& document = need_document();
    struct Object {
        std::uint16_t cls = 0;
        std::size_t points = 0;
        std::set<std::size_t> frames;
        Eigen::Vector3d low = Eigen::Vector3d::Constant(INFINITY), high = Eigen::Vector3d::Constant(-INFINITY);
    };
    const std::optional<std::uint16_t> only = arguments.contains("class") ? std::optional<std::uint16_t>(arguments["class"].get<std::uint16_t>()) : std::nullopt;
    std::map<std::uint32_t, Object> objects;
    for (const auto index : editor_->shown()) {
        const Frame& frame = document.frame(index);
        if (frame.labels.empty()) continue;
        for (std::size_t p = 0; p < frame.size(); ++p) {
            const auto number = frame.object(p);
            if (!number || frame.gone(p) || (only && frame.cls(p) != *only)) continue;
            Object& object = objects[number];
            if (!object.points) object.cls = frame.cls(p);
            ++object.points, object.frames.insert(index);
            const Eigen::Vector3d at = frame.world(p);
            if (at.allFinite()) object.low = object.low.cwiseMin(at), object.high = object.high.cwiseMax(at);
        }
    }
    const Page some = page(arguments, objects.size(), limits_.list);
    json items = json::array();
    auto it = objects.begin();
    std::advance(it, static_cast<std::ptrdiff_t>(some.from));
    for (std::size_t k = 0; k < some.count; ++k, ++it) {
        const Object& object = it->second;
        json item = {{"object", it->first}, {"class", object.cls}, {"points", object.points}, {"frames", object.frames.size()}, {"first_frame", *object.frames.begin()}};
        if (object.low.allFinite()) item["low"] = triple(object.low), item["high"] = triple(object.high);
        items.push_back(std::move(item));
    }
    return {{"objects", listed(some, std::move(items))}};
}

json Commands::list_boxes(const json& arguments) {
    Document& document = need_document();
    const std::size_t index = arguments["frame"].get<std::size_t>();
    if (index >= document.size())
        throw Refused{"invalid_argument", "there are " + std::to_string(document.size()) + " frames, numbered from 0 to " + std::to_string(document.size() - 1)};
    const bool held = document.loaded(index);
    check_frame(index);
    json items = json::array();
    Page some;
    {
        const Frame& frame = document.frame(index);
        some = page(arguments, frame.boxes.size(), limits_.list);
        for (std::size_t k = some.from; k < some.from + some.count; ++k) {
            const labels::Box& box = frame.boxes[k];
            const labels::Box world = document.sequence() ? labels::moved(box, frame.pose) : box;
            json item = {{"index", k}, {"class", box.cls}, {"object", box.instance}, {"centre", triple(Eigen::Vector3d(box.center.data()))},
                         {"size", triple(Eigen::Vector3d(box.size.data()))}, {"yaw", std::round(box.yaw * 1e6) / 1e6},
                         {"world_centre", triple(Eigen::Vector3d(world.center.data()))}, {"world_yaw", std::round(world.yaw * 1e6) / 1e6},
                         {"yaw_degrees", std::round(box.yaw * 180.0 / M_PI * 100.0) / 100.0}, {"world_yaw_degrees", std::round(world.yaw * 180.0 / M_PI * 100.0) / 100.0}};
            // Of what a box file may hold besides, only numbers this program wrote there itself.
            if (box.extra.contains("points") && box.extra["points"].is_number_integer()) item["points"] = box.extra["points"];
            if (box.extra.contains("score") && box.extra["score"].is_number()) item["score"] = box.extra["score"], item["suggested"] = true;
            items.push_back(std::move(item));
        }
    }
    if (!held) document.forget(index);  // looked at for this answer only
    return {{"frame", index}, {"name", data(document.name(index))}, {"boxes", listed(some, std::move(items))}};
}

json Commands::find_problems(const json& arguments) {
    Document& document = need_document();
    const std::string kind = arguments["kind"].get<std::string>();
    const double gap = arguments.value("gap", document.sequence() ? 0.5 : 0.2), radius = arguments.value("radius", 0.1);
    const std::size_t largest = arguments.value("largest", std::size_t{20});
    Points found;
    if (kind == "next_unlabeled") found = editor_->next_unlabeled(gap);
    else if (kind == "disagreeing") found = editor_->disagreeing();
    else if (kind == "islands") found = editor_->islands(gap, largest);
    else if (kind == "conflicts") found = editor_->conflicts(radius);
    else found = problem(kind, arguments);
    const std::size_t total = count(found);
    json out = {{"kind", kind}, {"points", total}};
    json frames = json::array();
    for (std::size_t k = 0; k < std::min(found.size(), limits_.list); ++k) frames.push_back({{"frame", found[k].frame}, {"points", found[k].ids.size()}});
    out["frames"] = {{"count", found.size()}, {"truncated", found.size() > limits_.list}, {"items", std::move(frames)}};
    if (!total) return out;
    if (const auto bounds = editor_->bounds(found)) out["low"] = triple(bounds->first), out["high"] = triple(bounds->second);
    // A few places, spread evenly over what was found: enough to go and look, never the points themselves.
    json places = json::array();
    const std::size_t wanted = std::min(limits_.places, total), step = total / wanted;
    std::size_t seen = 0;
    for (const auto& part : found) {
        const Frame& frame = document.frame(part.frame);
        for (const auto id : part.ids)
            if (seen++ % step == 0 && places.size() < wanted) places.push_back({{"frame", part.frame}, {"at", triple(frame.world(id))}});
    }
    out["places"] = std::move(places);
    return out;
}

Commands::Session Commands::session() const noexcept {
    Session out;
    out.calls = calls_, out.failed = failed_, out.tool_seconds = tool_seconds_;
    if (first_call_) out.seconds_since_first_call = std::chrono::duration<double>(std::chrono::steady_clock::now() - *first_call_).count();
    return out;
}


json Commands::call(std::string_view tool, const json& arguments) noexcept {
    const auto began = std::chrono::steady_clock::now();
    const auto began_at = std::chrono::system_clock::now();
    json answer = run(tool, arguments, began_at, began);
    record(tool, arguments, answer, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    return answer;
}

void Commands::record(std::string_view tool, const json& arguments, const json& answer, double milliseconds) noexcept {
    try {
        const bool ok = answer.value("ok", false);
        const auto found = std::find_if(tools_.begin(), tools_.end(), [&](const CommandTool& one) { return one.name == tool; });
        const bool changes = ok && found != tools_.end() && found->changes;
        const std::string at = utc(std::chrono::system_clock::now());
        if (!opened_.empty()) {
            const std::lock_guard<std::mutex> hold(tallies_lock);
            Tally& tally = tallies()[opened_];
            ++tally.calls, tally.failed += !ok, tally.changes += changes, tally.tool_seconds += milliseconds / 1000.0;
            if (tally.first_at.empty()) tally.first_at = at;
            tally.last_at = at;
        }
        if (eval_.empty()) return;
        const fs::path log = eval_ / "mcp_calls.jsonl";
        std::error_code ec;
        if (fs::symlink_status(log, ec).type() == fs::file_type::symlink) return;  // never written through a link
        json line = {{"at", at}, {"tool", std::string(tool)}, {"ok", ok}, {"ms", std::round(milliseconds * 10.0) / 10.0}};
        if (!ok && answer.contains("error")) line["code"] = answer["error"].value("code", "");
        if (!opened_.empty()) line["document"] = opened_;
        line["arguments"] = arguments;
        std::ofstream(log, std::ios::app) << line.dump(-1, ' ', false, json::error_handler_t::replace) << "\n";
    } catch (...) {
    }
}

json Commands::run(std::string_view tool, const json& arguments, std::chrono::system_clock::time_point began_at, std::chrono::steady_clock::time_point began) noexcept {
    if (!first_call_) first_call_ = began;
    ++calls_;
    // Whatever way the call ends, its time counts.
    struct Timed {
        Commands& self;
        std::chrono::steady_clock::time_point began;
        ~Timed() { self.tool_seconds_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); }
    } timed{*this, began};
    try {
        detail_.clear(), gave_data_ = false, picture_.clear();
        try {
            const auto found = std::find_if(tools_.begin(), tools_.end(), [&](const CommandTool& one) { return one.name == tool; });
            if (found == tools_.end()) throw Refused{"unknown_tool", "there is no such tool"};
            check(found->input_schema, arguments, "arguments");
            json result;
            const std::uint64_t step_before = editor_ ? editor_->undo_step() : 0;
            if (tool == "open") result = open(arguments);
            else if (tool == "info") result = info(arguments);
            else if (tool == "class_stats") result = class_stats(arguments);
            else if (tool == "list_objects") result = list_objects(arguments);
            else if (tool == "list_boxes") result = list_boxes(arguments);
            else if (tool == "find_problems") result = find_problems(arguments);
            else if (tool == "select") result = select(arguments);
            else if (tool == "label") result = label(arguments);
            else if (tool == "suggestions") result = suggestions(arguments);
            else if (tool == "objects") result = objects(arguments);
            else if (tool == "boxes") result = boxes(arguments);
            else if (tool == "rules") result = rules(arguments);
            else if (tool == "history") result = history(arguments);
            else if (tool == "picture") result = picture(arguments);
            else if (tool == "view") result = view(arguments);
            else if (tool == "classes") result = class_list(arguments);
            else if (tool == "points") result = points(arguments);
            else if (tool == "snapshot") result = snapshot(arguments);
            else if (tool == "photos") result = photos(arguments);
            else if (tool == "clip") result = clip(arguments);
            else if (tool == "segments") result = segments(arguments);
            else if (tool == "save") result = save(arguments);
            else result = export_to(arguments);
            if (editor_ && editor_->undo_step() != step_before && editor_->undo_step() != 0 && tool != "history") {
                own_steps_.insert(editor_->undo_step());
                if (own_steps_.size() > 4096) own_steps_.erase(own_steps_.begin());  // the oldest are long out of reach
            }
            if (found->changes) {  // what was done through here stays known: tool, arguments, and what came of it
                json entry = {{"source", "mcp"}, {"tool", std::string(tool)}, {"arguments", arguments}};
                for (const char* key : {"changed", "kept", "selected", "found", "done", "boxes", "objects", "points", "frames"})
                    if (result.contains(key) && result[key].is_primitive()) entry[key] = result[key];
                entry["at"] = utc(began_at);
                entry["ms"] = std::round(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() * 10.0) / 10.0;
                journal_.push_back(std::move(entry));
            }
            json answer = {{"ok", true}};
            if (gave_data_) answer["about_data"] = kAboutData;
            answer["result"] = std::move(result);
            if (answer.dump(-1, ' ', false, json::error_handler_t::replace).size() > limits_.answer_bytes)
                throw Refused{"too_large", "the answer would be too large: ask for less at a time"};
            return answer;
        } catch (const Refused& refused) {
            ++failed_;
            detail_ = refused.message;
            json answer = failure(refused);
            if (gave_data_) answer["about_data"] = kAboutData;
            return answer;
        } catch (const std::bad_alloc&) {
            ++failed_;
            if (!attached_) close();
            detail_ = "out of memory";
            return failure({"too_large", "there is not enough memory for this"});
        } catch (const std::exception& problem) {
            ++failed_;
            detail_ = problem.what();  // may quote a file: for the person at the computer only
            if (tool == "open" && !attached_) close();
            return failure({"failed", tool == "open" ? "this could not be read as a point cloud or as frames" : "the tool failed on this document"});
        }
    } catch (...) {
        ++failed_;
        return {{"ok", false}, {"error", {{"code", "failed"}, {"message", "the tool failed"}}}};
    }
}

std::string Commands::call_text(std::string_view request) noexcept {
    const auto text_of = [this](const json& answer) {
        if (!answer.value("ok", false) && answer["error"]["code"] == "bad_request") detail_ = answer["error"]["message"].get<std::string>();  // not that of an earlier call
        return answer.dump(-1, ' ', false, json::error_handler_t::replace);
    };
    try {
        if (request.size() > limits_.request_bytes) return text_of(failure({"bad_request", "the request is larger than " + std::to_string(limits_.request_bytes) + " bytes"}));
        bool deep = false;
        const json parsed = json::parse(request, [&](int depth, json::parse_event_t, json&) { return !(deep = deep || depth > limits_.request_depth); }, false);
        if (deep) return text_of(failure({"bad_request", "the request is nested too deeply"}));
        if (parsed.is_discarded() || !parsed.is_object()) return text_of(failure({"bad_request", "the request must be a JSON object: {\"tool\": \"…\", \"arguments\": {…}}"}));
        for (const auto& [key, _] : parsed.items())
            if (key != "tool" && key != "arguments") return text_of(failure({"bad_request", "a request holds \"tool\" and \"arguments\" only"}));
        if (!parsed.contains("tool") || !parsed["tool"].is_string() || parsed["tool"].get_ref<const std::string&>().size() > 64)
            return text_of(failure({"bad_request", "\"tool\" must be the name of a tool"}));
        return text_of(call(parsed["tool"].get<std::string>(), parsed.contains("arguments") ? parsed["arguments"] : json::object()));
    } catch (...) {
        return R"({"ok":false,"error":{"code":"failed","message":"the request could not be handled"}})";
    }
}

}  // namespace mapbarber::session
