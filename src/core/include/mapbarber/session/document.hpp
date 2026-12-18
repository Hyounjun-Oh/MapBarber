// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// What is open: a point cloud file, a folder of frames or one sequence of a dataset, frame by frame. Frames are read
// when they are first wanted. A raw scan stays the mapped file (nothing is copied); any other file is kept as the
// same four float32 a point, around an origin of its own.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mapbarber/frames/sequence.hpp"
#include "mapbarber/io/kitti_scan.hpp"
#include "mapbarber/io/record_table.hpp"
#include "mapbarber/labels/box_io.hpp"
#include "mapbarber/labels/class_list.hpp"
#include "mapbarber/memory/bitset.hpp"
#include "mapbarber/memory/buffer.hpp"
#include "mapbarber/view/camera.hpp"

namespace mapbarber::session {

struct Frame {
    Eigen::Matrix4d pose = Eigen::Matrix4d::Identity();  // frame -> world
    Eigen::Vector3d origin = Eigen::Vector3d::Zero();    // of `own`: far coordinates would not fit float32
    std::optional<io::KittiScan> scan;
    memory::Buffer<io::KittiPoint> own;
    memory::Buffer<std::uint32_t> labels;                // class | object << 16 a point, as a .label file; empty: none
    memory::BitSet pending, selected;                    // labels only suggested; points selected; empty: none
    memory::BitSet removed;                              // points deleted (single clouds only); empty: none
    memory::Buffer<std::uint32_t> rgb;                   // 0xRRGGBB a point; empty: none
    std::vector<labels::Box> boxes;                      // in the frame's own coordinates
    view::Bounds bounds;                                 // of the finite points, in the frame's own coordinates
    // Which state labels and boxes are in, and which one is on disk: undoing back to it is no change (LabelEditor).
    std::uint64_t label_state = 0, box_state = 0, point_state = 0, saved_labels = 0, saved_boxes = 0, saved_points = 0;
    bool edited = false;                                 // undo steps may refer to it: not to be forgotten

    std::size_t size() const noexcept { return points().size(); }
    std::uint16_t cls(std::size_t p) const noexcept { return labels.empty() ? std::uint16_t{0} : static_cast<std::uint16_t>(labels[p] & 0xFFFFu); }
    std::uint32_t object(std::size_t p) const noexcept { return labels.empty() ? 0u : labels[p] >> 16; }
    bool suggested(std::size_t p) const noexcept { return pending.size() && pending.test(p); }
    bool gone(std::size_t p) const noexcept { return removed.size() && removed.test(p); }
    bool chosen(std::size_t p) const noexcept { return selected.size() && selected.test(p); }
    Eigen::Vector3d local(std::size_t p) const noexcept {  // in the frame's own coordinates
        const auto& at = points()[p];
        return Eigen::Vector3d(at.x, at.y, at.z) + origin;
    }
    Eigen::Vector3d world(std::size_t p) const noexcept { return pose.block<3, 3>(0, 0) * local(p) + pose.block<3, 1>(0, 3); }

    std::span<const io::KittiPoint> points() const noexcept { return scan ? scan->points() : own.span(); }
    Eigen::Matrix4d points_pose() const {                // points() -> world
        Eigen::Matrix4d out = pose;
        out.block<3, 1>(0, 3) += pose.block<3, 3>(0, 0) * origin;
        return out;
    }
};

class Document {
public:
    // Throws std::runtime_error / std::system_error when the path holds nothing that can be shown.
    static std::unique_ptr<Document> open(const std::string& path);
    // The same for a sequence that is open already (`path` as it was given for it): for callers that look at what a
    // sequence would read before any frame is read.
    static std::unique_ptr<Document> open(const std::string& path, std::unique_ptr<frames::Sequence> sequence);

    const std::string& path() const noexcept { return path_; }
    std::string title() const;
    std::size_t size() const noexcept { return frames_.size(); }  // frames
    const std::string& name(std::size_t index) const { return names_[index]; }
    const frames::Sequence* sequence() const noexcept { return sequence_.get(); }
    bool has_intensity() const noexcept { return intensity_; }
    // Numeric point fields that can colour the points (cloud_editor.colour_modes): every one the points have but
    // x y z, colours and labels, in the order of the file.
    const std::vector<std::string>& number_fields() const noexcept { return fields_; }
    // The field that stands where intensity goes (Frame::own), so that it colours the points: intensity at first.
    // Changing it reads that field into every frame read so far; frames read later take it too.
    const std::string& coloured_field() const noexcept { return coloured_; }
    void colour_by(const std::string& field);
    bool has_rgb() const noexcept { return rgb_; }
    labels::ClassList& classes() noexcept { return classes_; }
    const labels::ClassList& classes() const noexcept { return classes_; }

    Frame& frame(std::size_t index);             // read when first wanted
    bool loaded(std::size_t index) const { return frames_[index] != nullptr; }
    Eigen::Matrix4d pose(std::size_t index) const;
    // Frame poses from a file (frames::Sequence::use_poses), or none at all; frames read so far move with them.
    void use_poses(const std::filesystem::path& path);
    void drop_poses();
    // Points of a frame without reading it where the file tells (raw scans), else as read (frames.Sequence.estimate).
    std::size_t estimate(std::size_t index);
    bool labeled(std::size_t index) const;       // has a label file or labels of the dataset
    bool boxed(std::size_t index) const;         // may have boxes: a box file, or a dataset's own
    // Gives the memory of a frame back, unless it was edited (its file does not hold what undo steps refer to).
    void forget(std::size_t index) {
        if (frames_[index] && !frames_[index]->edited) frames_[index].reset();
    }
    // A file holds object numbers past 65,535: shown cut to 16 bits, so labels must not be written back.
    bool wide_objects() const noexcept { return wide_objects_; }

    // ---- single clouds: every field of every point, for saving what is left after deleting
    // All records as they were when the cloud was opened, also of points the file on disk has lost by now.
    io::RecordTable records() const;
    // Points the file on disk does not hold any more (empty: it holds all).
    const memory::BitSet& not_on_disk() const noexcept { return absent_; }
    // After `left` of `whole` were written to `path`: this document's file from now on. Records that the new file lacks
    // stay in memory, so that deleting can be undone past a save.
    void moved(const std::filesystem::path& path, const io::RecordTable& whole, const memory::BitSet& left);

    // The 1st and 99th percentile of height (world z) or intensity over a sample of the frames given.
    std::pair<double, double> height_range(const std::vector<std::size_t>& shown);
    std::pair<double, double> intensity_range(const std::vector<std::size_t>& shown);

private:
    Document() = default;
    template <typename Value>
    std::pair<double, double> range_of(const std::vector<std::size_t>& shown, Value value);

    std::string path_;
    std::filesystem::path source_;               // single clouds: the file with the records, minus `lost_`
    memory::BitSet lost_, absent_;               // points that `source_` lacks, and that the file at `path_` lacks
    io::RecordTable kept_;                       // records of the points lost, in order; or of all, when `source_` is empty
    std::unique_ptr<frames::Sequence> sequence_;
    std::vector<std::string> names_;
    std::vector<std::unique_ptr<Frame>> frames_;
    labels::ClassList classes_;
    bool intensity_ = false, rgb_ = false, wide_objects_ = false;
    std::vector<std::string> fields_;
    std::string coloured_ = "intensity";
};

}  // namespace mapbarber::session
