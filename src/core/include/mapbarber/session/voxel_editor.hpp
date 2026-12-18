// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The voxel map editor without any window (voxel_editor.py and label_tools.VoxelLabeling): OctoMap files and voxel
// archives, what is visible, selecting, adding, deleting and labeling voxels, with undo, and saving. Keys are those
// of algo/voxels.hpp.
#pragma once

#include <deque>
#include <filesystem>
#include <set>
#include <variant>

#include "mapbarber/algo/voxels.hpp"
#include "mapbarber/io/record_table.hpp"
#include "mapbarber/labels/class_list.hpp"
#include "mapbarber/maps/key_set.hpp"
#include "mapbarber/maps/octree_io.hpp"
#include "mapbarber/session/label_editor.hpp"

namespace mapbarber::session {

using Keys = std::vector<std::int64_t>;

using VoxelClip = Clip;

struct VoxelSmart {
    Smart mode = Smart::Object;
    double reach = 5.0, flatness = 0.025, bend = 30.0, clearance = 0.15;
    bool stop_bends = true;
};

// One visible side of a voxel, as the graphics card takes it.
struct VoxelFace {
    std::uint32_t place;  // cell in its chunk: x | y << 6 | z << 12, side << 18 (0..5: -x +x -y +y -z +z)
    std::uint32_t word;   // class | 1 << 16 selected | 1 << 17 added since the last save
};

class VoxelEditor {
public:
    // .bt, .ot or .npz, with the labels kept beside it; throws std::runtime_error.
    static std::unique_ptr<VoxelEditor> open(const std::filesystem::path& path);
    VoxelEditor(std::span<const std::int64_t> keys, double resolution);

    VoxelEditor(std::span<const std::int64_t> keys, double resolution, maps::VoxelLabels labels, labels::ClassList classes);

    const std::filesystem::path& path() const noexcept { return path_; }
    double resolution() const noexcept { return resolution_; }
    const maps::KeySet& voxels() const noexcept { return voxels_; }
    const maps::KeySet& selected() const noexcept { return selected_; }
    const maps::VoxelLabels& labels() const noexcept { return labels_; }
    const labels::ClassList& classes() const noexcept { return classes_; }
    const maps::Leaves& leaves() const noexcept { return leaves_; }
    Eigen::Vector3d centre(std::int64_t key) const noexcept;
    view::Bounds bounds() const;                         // of all voxels, hidden or not

    // ---- what is visible
    const VoxelClip& clip() const noexcept { return clip_; }
    void set_clip(const VoxelClip& clip);                // hidden voxels leave the selection
    bool visible(std::int64_t key) const noexcept { return clip_.everything() || clip_.keeps(centre(key)); }
    Keys visible_keys() const;                           // sorted
    std::size_t visible_count() const;

    // ---- picking
    struct Hit {
        std::int64_t key;
        int axis, sign;                                  // the side the ray came in through
        double distance;
    };
    std::optional<Hit> pick(const view::Ray& ray) const; // first visible voxel on a ray
    // What a brush `width` cells wide touches where a ray hits: a cube around the voxel, or with `add` one layer on
    // the side that was hit; with nothing hit, `add` works on the level plane at height `plane`.
    Keys target(const view::Ray& ray, int width, bool add = false, double plane = 0) const;
    Keys in_rectangle(const view::Camera& camera, double width, double height, Eigen::Vector2d a, Eigen::Vector2d b, bool front_only, double tolerance = 0.10) const;
    Keys in_box(const Eigen::Vector3d& low, const Eigen::Vector3d& high) const;
    static constexpr double kMostFilled = 2'000'000;
    double cells_in_box(const Eigen::Vector3d& low, const Eigen::Vector3d& high) const;
    std::pair<Keys, std::size_t> islands(std::size_t largest) const { return maps::islands(voxels_, largest); }
    // The object, plane or surface around a voxel; labeled voxels are left alone while they are protected.
    struct Found {
        SmartResult::Why why = SmartResult::Why::Found;
        Keys keys;
        std::size_t near = 0;
    };
    Found smart(std::int64_t key, const VoxelSmart& options) const;

    // ---- selection. While labeling with protection on, labeled voxels stay out of it unless `review`.
    bool labeling = false, protect = true;
    std::size_t select(std::span<const std::int64_t> keys, Select how, bool review = false);
    bool selection_back();
    std::size_t select_all() { return select(visible_keys(), Select::Replace); }
    std::size_t invert_selection();
    void clear_selection() { select({}, Select::Replace); }
    Keys with_class(std::uint16_t number) const;
    Keys mixed(double below) const;                      // voxels whose points disagreed on their class

    // ---- changes: one undo step each, or one for everything done while a Step lives
    class Step {
    public:
        explicit Step(VoxelEditor& editor) : editor_(editor) {
            if (!editor.depth_++) editor.stroke_selects_ = false;
        }
        ~Step() { editor_.close_step(); }
        Step(const Step&) = delete;
        Step& operator=(const Step&) = delete;

    private:
        VoxelEditor& editor_;
    };
    struct Edited {
        std::size_t added = 0, removed = 0;
    };
    Edited edit(std::span<const std::int64_t> add, std::span<const std::int64_t> remove);
    Edited delete_selection() { return edit({}, selected_.keys()); }
    Edited fill_box(const Eigen::Vector3d& low, const Eigen::Vector3d& high);  // visible part only; at most kMostFilled cells
    LabelEditor::Labeled label(std::span<const std::int64_t> keys, std::uint16_t number);
    LabelEditor::Labeled label_selection(std::uint16_t number);
    labels::ClassList& edit_classes();
    bool undo() { return swap_step(undo_, redo_, true); }
    bool redo() { return swap_step(redo_, undo_, false); }
    bool can_undo() const noexcept { return !undo_.empty(); }
    bool can_redo() const noexcept { return !redo_.empty(); }
    void set_undo_limit(std::size_t bytes) noexcept { undo_limit_ = bytes; }

    // ---- saving
    bool dirty() const noexcept { return path_.empty() || !added_.empty() || !removed_.empty() || label_state_ != saved_labels_ || class_state_ != saved_classes_; }
    Edited changes() const noexcept { return {added_.size(), removed_.size()}; }  // since the last save
    // What a format cannot hold: "free_space", "values", "colours" (loss.py).
    std::vector<std::string> losses(const std::filesystem::path& path) const;
    // .bt, .ot, .npz with the labels beside it; point formats get the voxel centres and carry the labels inside.
    void write(const std::filesystem::path& path) const;
    void save(const std::filesystem::path& path);        // written, and from now on this document's file

    // Seen from above: cells with an obstacle between the two heights are occupied, others `empty`. Voxels of classes
    // that are free surface (a floor) make their cells free at any height; classes marked 'ignore' are left out.
    algo::GridCells plan(double low, double high, std::uint8_t empty = algo::kUnknown) const;

    // ---- for drawing
    struct Changes {
        bool everything = false, classes = false;
        std::set<maps::ChunkId> chunks;                  // to be drawn again; those without voxels are gone
    };
    Changes take_changes() { return std::exchange(changes_, {}); }
    std::vector<VoxelFace> faces(maps::ChunkId chunk) const;

private:
    struct Cells {
        Keys added, removed;
    };
    struct Labels {
        std::vector<maps::VoxelLabels::Old> old;
        std::uint64_t state;
    };
    struct Classes {
        labels::ClassList list;
        std::uint64_t state;
    };
    struct Record {
        std::vector<std::variant<Cells, Labels, Classes>> parts;
        std::size_t bytes = 0;
        memory::Booking booked;
    };
    struct SelectionStep {
        Select how;
        Keys keys;
    };
    void change(const Keys& add, const Keys& remove);
    void touch(std::span<const std::int64_t> keys, bool neighbours);
    void close_step();
    bool swap_step(std::deque<Record>& from, std::deque<Record>& to, bool backwards);
    void read_labels_beside();

    std::filesystem::path path_;
    double resolution_;
    maps::KeySet voxels_, selected_{memory::Category::Labels};
    maps::KeySet added_{memory::Category::Labels}, removed_{memory::Category::Labels};  // since the last save
    maps::Leaves leaves_;
    maps::VoxelLabels labels_;
    labels::ClassList classes_;
    VoxelClip clip_;
    Changes changes_;
    std::deque<SelectionStep> selection_steps_;
    std::deque<Record> undo_, redo_;
    Record open_;
    int depth_ = 0;
    bool stroke_selects_ = false;                        // the step being made has selected something already
    std::size_t undo_bytes_ = 0, undo_limit_ = std::size_t{256} << 20;
    std::uint64_t states_ = 0, label_state_ = 0, saved_labels_ = 0, class_state_ = 0, saved_classes_ = 0;
};

// The voxels that points fall into, with the class their points vote for as in algo/clusters.hpp: vote (the classes
// decide ties, and which of them win a voxel with a single point). Points of the classes left out stay out of the map.
// Made frame by frame, so that a long sequence never has to be in memory as a whole.
class VoxelBuilder {
public:
    VoxelBuilder(double size, labels::ClassList classes, std::set<std::uint16_t> left_out = {});
    void add(algo::Xyz xyz, std::span<const std::uint16_t> cls);  // of one frame, in the coordinates of the map; `cls` may be empty
    std::unique_ptr<VoxelEditor> finish();

private:
    struct Votes {
        std::uint64_t voxel_class;                       // key << 16 | class
        std::uint32_t points;
    };
    void settle();
    double size_;
    labels::ClassList classes_;
    std::set<std::uint16_t> left_out_;
    std::vector<Votes> votes_;
    std::size_t settled_ = 0;                            // this many are sorted and unique
};

// What an edited map means for the points it was made from (convert.restore): which of them stay, which class and object
// they have now, and the voxels that hold no point of the cloud, as new points at their centres.
struct Restored {
    memory::BitSet kept;                                 // of the original points
    std::vector<std::uint16_t> cls;                      // of the points kept, then of the new ones
    std::vector<std::uint32_t> object;
    std::vector<double> fresh;                           // x y z of the new points
    std::size_t relabeled = 0, relabeled_voxels = 0, dropped = 0;
};
Restored restore_points(algo::Xyz xyz, std::span<const std::uint16_t> cls, std::span<const std::uint32_t> object, const VoxelEditor& map,
                        const std::set<std::uint16_t>& left_out = {});

// The same for points that are still open: those of `frames` in voxels that were relabeled take the new class (and lose
// their object), and points of a single cloud whose voxel was deleted are deleted too. One undo step of `points`.
struct Applied {
    std::size_t relabeled = 0, removed = 0;
    std::size_t without_points = 0;                      // voxels that hold no point, so nothing could be done for them
};
Applied apply_map(LabelEditor& points, const VoxelEditor& map, const std::vector<std::size_t>& frames, const std::set<std::uint16_t>& left_out = {},
                  const LabelEditor::Progress& progress = {});

}  // namespace mapbarber::session
