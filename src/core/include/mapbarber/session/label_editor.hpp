// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Labeling without a window: selecting points, giving them classes and objects, 3D boxes, undo and saving (the logic
// of label_tools.py and cloud_editor.py of the Python version). The window only calls it and draws the result.
//
// The state lives in the document's frames. Every change is written into an undo step first: the point, its old label
// word and whether it was a suggestion, 8 bytes a point. Steps are booked under memory::Category::Undo and the oldest
// are dropped past a limit.
#pragma once

#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <string>
#include <vector>

#include "mapbarber/algo/ground.hpp"
#include "mapbarber/export/standard.hpp"
#include "mapbarber/memory/booking.hpp"
#include "mapbarber/session/clip.hpp"
#include "mapbarber/session/document.hpp"
#include "mapbarber/view/camera.hpp"

namespace mapbarber::session {

struct FramePoints {
    std::size_t frame;
    std::vector<std::uint32_t> ids;
};
using Points = std::vector<FramePoints>;  // frames in order, no empty ones
std::size_t count(const Points& points) noexcept;

enum class Rule { Unlabeled, All, Only };   // which points a label may go on
enum class Select { Add, Remove, Replace };
enum class Smart { Object, Plane, Surface };

struct SmartOptions {
    Smart mode = Smart::Object;
    double reach = 5.0;                     // searched around the click (m)
    double gap = 0.10;
    std::optional<double> bend = 30.0;      // stop at sharp bends (degrees)
    double surface_bend = 30.0;             // mode Surface: how much it may bend between two points
    double flatness = 0.03, radius = 0.10;  // mode Plane; radius of the brush, for the first fit
    double clearance = 0.15;                // ground kept apart (m)
    double cell = 0.5, slope = 15.0;
};
struct SmartResult {
    enum class Why { Found, Nothing, Protected, TooMany } why = Why::Found;
    Points points;
    std::size_t near = 0;                   // points searched
};

struct BoxOptions {
    double gap = 0.5;                       // between objects (m)
    bool robust = true;                     // stray points do not shape a box
    std::size_t min_points = 20;
};
struct Made {
    std::size_t boxes = 0, strays = 0;
};

class LabelEditor {
public:
    explicit LabelEditor(Document& document) : document_(document) {}

    Document& document() noexcept { return document_; }
    const Document& document() const noexcept { return document_; }
    void show(std::vector<std::size_t> frames);
    const std::vector<std::size_t>& shown() const noexcept { return shown_; }

    // ---- what may be touched
    Rule rule = Rule::Unlabeled;
    std::uint16_t rule_class = 1;
    std::set<std::uint16_t> locked, hidden;         // classes; hidden points are neither selected nor labeled
    // Labels go on the points of this frame only (an index into the document), else on every frame shown; clearing
    // labels is not held back by it.
    std::optional<std::size_t> paint_frame;
    // Off while editing points: then classes neither protect nor hide anything.
    bool labeling = true;
    // What is shown of the points, in world coordinates; the rest leaves the selection and stays as it is.
    const Clip& clip() const noexcept { return clip_; }
    void set_clip(const Clip& clip);
    bool visible(const Frame& frame, std::size_t p) const {
        return !frame.gone(p) && (!labeling || hidden.empty() || !hidden.count(frame.cls(p))) && (!clipped_ || clip_.keeps(frame.world(p)));
    }
    Points writable(const Points& points) const;

    // ---- selection (of points shown); protected points are left out unless `review`
    std::size_t select(const Points& points, Select how, bool review = false);
    bool selection_back();                          // take back the last step
    void clear_selection();
    void select_all();
    void invert_selection();
    std::size_t selected() const noexcept { return selected_; }
    Points selection() const;

    // ---- finding points among those shown
    Points all() const;
    Points within(const Eigen::Vector3d& centre, double radius) const;
    Points with_class(std::uint16_t number) const;
    Points with_object(std::uint32_t number) const;
    Points in_box(std::size_t frame, std::size_t box) const;
    // Inside a rectangle on screen (pixels, y down); `front_only`: not what lies `tolerance` behind what is seen.
    Points in_rectangle(const view::Camera& camera, double width, double height, Eigen::Vector2d a, Eigen::Vector2d b, bool front_only,
                        double tolerance = 0.10) const;
    SmartResult smart(const Eigen::Vector3d& point, const SmartOptions& options) const;
    Points next_unlabeled(double gap) const;        // the largest connected group without a label

    Points inside(const Eigen::Vector3d& low, const Eigen::Vector3d& high, bool wanted = true) const;  // a box of the world; or all but that

    // ---- cleaning (cloud.py), among the points shown
    Points outliers(std::size_t neighbours, double ratio) const;     // far from their neighbours, compared with the others
    Points sparse(double radius, std::size_t minimum) const;         // fewer than `minimum` others within `radius`
    Points surplus(double leaf) const;                               // all but the first in each cube of this size
    Points ground(const algo::GroundSettings& settings, bool wanted = true) const;  // frame by frame; or what stands on it

    // ---- review: labels worth a second look, among the points shown
    Points disagreeing() const;                     // most of their labeled neighbours say something else
    Points islands(double gap, std::size_t largest) const;  // small detached patches of a class
    Points conflicts(double radius) const;          // a point of another frame at the same place says something else
    std::optional<std::pair<Eigen::Vector3d, Eigen::Vector3d>> bounds(const Points& points) const;

    // ---- labels
    struct Labeled {
        std::size_t changed = 0, kept = 0;          // kept: protected or locked
    };
    // Points that may be written get the class (0: cleared, and no object); own_object: a new object number as well.
    Labeled label(const Points& points, std::uint16_t number, bool own_object = false);
    Labeled label_selection(std::uint16_t number, bool own_object = false);   // and lets go of the selection
    // Plain writing, without rules; nullopt leaves the class or object as it is. Returns the points changed.
    std::size_t assign(const Points& points, std::optional<std::uint16_t> cls, std::optional<std::uint32_t> object, bool pending = false);
    std::uint32_t next_object();                    // past every object of the sequence, shown or not
    std::size_t accept(double score);               // all suggestions shown: labels, and boxes below the score
    std::size_t reject();
    std::size_t suggestions() const;
    // Unlabeled points take the class of most labeled points around them, as suggestions. Returns how many. `within`:
    // only these points vote and are filled (at most two million of them are taken, evenly, as of all points shown).
    std::size_t fill_gaps(double radius, const Points* within = nullptr);
    struct Carried {
        std::size_t points = 0, frames = 0;
    };
    using Progress = std::function<void(std::size_t done, std::size_t total)>;
    // Labels of what does not move (every class but the ignored ones), from the frames shown to all others, as
    // suggestions for points within `radius`.
    // `stop` true: the frames done so far keep their suggestions, the rest are left as they are.
    Carried propagate(double radius, const Progress& progress = {}, const std::function<bool()>& stop = {});
    // Labels of a file, or of a folder holding one label file per frame (.label, .npz, .npy, .txt), for example a
    // model's: suggestions for points that have no label yet. Files of another length are passed over.
    Carried import_labels(const std::filesystem::path& path, const Progress& progress = {});

    // ---- objects: the selection, or every point of the class
    struct Split {
        std::size_t objects = 0, small = 0;         // small: points in groups below the least size
    };
    Split split_objects(std::uint16_t active, const BoxOptions& options);
    std::size_t merge_selection();
    std::size_t dissolve(const Points& points);     // classes only; boxes of objects that are gone go as well
    Points scope(std::uint16_t active) const;

    // ---- 3D boxes
    Made boxes_for_class(std::uint16_t number, const BoxOptions& options);  // split into objects, a box each
    Made boxes_for_objects(const BoxOptions& options);
    std::optional<std::pair<std::size_t, std::size_t>> box_from_selection(const BoxOptions& options);  // the last one made
    bool refit(std::size_t frame, std::size_t box, const BoxOptions& options);
    void set_box(std::size_t frame, std::size_t box, const labels::Box& world);  // corrected by hand
    void delete_box(std::size_t frame, std::size_t box);
    labels::Box world_box(std::size_t frame, std::size_t box) const;
    // The boxes of a frame, to change in the undo step being made.
    std::vector<labels::Box>& edit_boxes(std::size_t frame);

    // ---- classes
    labels::ClassList& edit_classes();              // to change in the undo step being made

    // ---- undo. Everything changed while a Step is alive is taken back at once.
    class Step {
    public:
        explicit Step(LabelEditor& editor) : editor_(editor) { ++editor_.depth_; }
        ~Step() { editor_.close_step(); }
        Step(const Step&) = delete;
        Step& operator=(const Step&) = delete;

    private:
        LabelEditor& editor_;
    };
    bool undo() { return swap_step(undo_, redo_, true); }
    bool redo() { return swap_step(redo_, undo_, false); }
    bool can_undo() const noexcept { return !undo_.empty(); }
    bool can_redo() const noexcept { return !redo_.empty(); }
    static constexpr std::size_t kSmartLimit = 1'500'000;  // points near a smart pick at most (it says TooMany beyond)
    // The number of the step undo would take back, and of the one redo would make again (0: there is none). Every
    // step has a number of its own, for whoever must know whose step it is.
    std::uint64_t undo_step() const noexcept { return undo_.empty() ? 0 : undo_.back().number; }
    std::uint64_t redo_step() const noexcept { return redo_.empty() ? 0 : redo_.back().number; }
    void set_undo_limit(std::size_t bytes) noexcept { undo_limit_ = bytes; }

    // ---- saving
    bool dirty() const;
    std::set<std::size_t> dirty_frames() const;
    // Labels, boxes and classes of a sequence into its work folder; of a single file beside it, the file itself
    // untouched (inside: into the file when its format holds labels). Throws on failure, naming the file.
    void save(bool inside = false);
    // The labels beside a single cloud, the cloud file untouched. False, with nothing written, once points were deleted:
    // the labels would no longer fit the file. A sequence saves as save() does.
    bool save_labels_only();
    // The boxes of the frames shown in world coordinates, as the Python version's "Export boxes…" writes them:
    // {"boxes": [{class, name, instance, center, size, yaw, points}]}, numbers rounded to six decimals.
    nlohmann::ordered_json boxes_shown() const;

    // Deletes points of a single cloud (frames of a sequence are never changed: std::logic_error). They only count as
    // gone: undoing brings them back, also after saving.
    std::size_t remove(const Points& points);
    std::size_t removed() const;                    // since the last save
    std::size_t points_left() const;                // of a single cloud
    // Writes a single cloud, every field of the points left, with its labels inside where the format has room for them
    // and beside it otherwise; it is this document's file from then on. `save()` does this once points are deleted.
    void save_as(const std::filesystem::path& path);
    // What the file would lack (loss.py): names of fields, or of other elements of a PLY file.
    std::vector<std::string> losses(const std::filesystem::path& path) const;

    // Everything in benchmark layouts, as it is now, saved or not (export/standard.hpp). Suggestions and boxes below
    // the score are left out unless wanted.
    exporting::ExportSummary export_to(const std::filesystem::path& folder, const exporting::Wanted& wanted, double accept = 0.6,
                                       const Progress& progress = {});

    // A copy of everything unsaved in a folder of its own, against a crash; restore() brings such a copy back as one
    // undo step and returns the frames it changed. Files that do not fit the document any more are passed over.
    void write_copy(const std::filesystem::path& folder) const;
    std::size_t restore_copy(const std::filesystem::path& folder);

    // Frames whose labels, suggestions or selection changed since this was last asked, and whether boxes or classes did.
    struct Changes {
        std::set<std::size_t> frames;
        bool boxes = false, classes = false;
    };
    Changes take_changes() { return std::exchange(changes_, {}); }

private:
    struct Old {
        std::uint32_t id;                           // the high bit: it was a suggestion
        std::uint32_t word;
    };
    struct FrameLabels { std::size_t frame; std::vector<Old> old; std::uint64_t state; };
    struct Classes {
        labels::ClassList list;
        std::uint64_t state;
    };
    struct FrameBoxes { std::size_t frame; std::vector<labels::Box> boxes; std::uint64_t state; };
    struct Gone {                                   // points of the one frame, deleted
        std::vector<std::uint32_t> ids;
        std::uint64_t state;
    };
    struct Record {
        std::vector<std::variant<FrameLabels, FrameBoxes, Classes, Gone>> parts;  // in the order they were made
        memory::Booking booked;
        std::size_t bytes = 0;
        std::uint64_t number = 0;                   // which step it is: stays with it through undo and redo
        bool empty() const noexcept { return parts.empty(); }
    };
    // Writes a label word for each of some points of a frame; returns the points changed.
    std::size_t write(std::size_t frame, std::span<const std::uint32_t> ids, const std::function<std::uint32_t(std::size_t k, std::uint32_t before)>& word, bool pending);
    void ensure_classes(const std::set<std::uint16_t>& numbers);  // inside a step
    struct Labelled {                               // world coordinates and labels of some points shown
        Points points;
        std::vector<double> xyz;
        std::vector<std::uint16_t> cls;
        std::vector<std::size_t> frame;
    };
    Labelled gather(bool only_labeled, const Points* within = nullptr) const;  // at most two million, evenly taken
    void close_step();
    bool swap_step(std::deque<Record>& from, std::deque<Record>& to, bool backwards);
    void settle(Record&& record);
    Frame& editable(std::size_t frame);
    void toggle(const std::vector<std::uint32_t>& ids, bool gone);  // points of the one frame
    void mark(std::size_t frame, const std::vector<std::uint32_t>& ids, bool on);
    labels::Box fitted(const Frame& frame, const std::vector<std::uint32_t>& ids, std::uint16_t cls, std::uint32_t object, const BoxOptions& options,
                       std::size_t& strays) const;
    std::size_t number_objects(const Points& points, const BoxOptions& options, Split& split);
    template <typename Test>
    Points where(Test test) const;                  // points shown for which test(frame, p) holds

    Document& document_;
    std::vector<std::size_t> shown_;
    std::size_t selected_ = 0;
    Clip clip_;
    bool clipped_ = false;                          // the clip hides something
    struct SelectionStep { Select how; Points points; };
    std::deque<SelectionStep> selection_steps_;

    int depth_ = 0;
    Record open_;
    std::deque<Record> undo_, redo_;
    std::size_t undo_bytes_ = 0, undo_limit_ = std::size_t{256} << 20;
    std::uint64_t states_ = 0;                      // the last state number given
    std::uint64_t steps_ = 0;                       // the last step number given
    std::uint64_t class_state_ = 0, saved_classes_ = 0;
    std::optional<std::uint32_t> top_object_;
    Changes changes_;
};

}  // namespace mapbarber::session
