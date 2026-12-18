// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// "Export in standard formats…" of the Python version's labeling tools (LabelTools.export_standard), for a frame
// sequence: SemanticKITTI, KITTI object (label_2 + calib for every frame), KITTI tracking, KITTI raw tracklets and
// the OpenPCDet custom dataset. Boxes are the work folder's (boxes/<frame>.json) or else the dataset's own.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "mapbarber/frames/sequence.hpp"

namespace mapbarber::exporting {

struct Wanted {
    bool semantic = true, kitti = true, tracking = true, tracklets = false, nuscenes = false, pcdet = true;
    bool pending = false;  // also write suggestions not yet accepted
};

struct ExportSummary {
    std::size_t frames = 0, boxes = 0;
    std::size_t points_left_out = 0, boxes_left_out = 0;
    std::vector<std::string> renamed;  // classes written to nuScenes as static.other
};

// The classes a sequence opens with (the work folder's labels.yaml, the dataset's own, or a preset).
labels::ClassList classes_of(const frames::Sequence& sequence);
// Boxes of a frame as the editor shows them; may add classes for the dataset's names.
std::vector<labels::Box> boxes_of(const frames::Sequence& sequence, std::size_t index, labels::ClassList& classes);

// Throws std::runtime_error, before anything is written, when `folder` holds the scans that are exported: a dataset is
// never written over.
ExportSummary export_standard(const frames::Sequence& sequence, labels::ClassList& classes, const Wanted& wanted,
                              const std::filesystem::path& folder, double accept = 0.6);

// The labels and boxes of every frame come from here instead of from the sequence's files.
struct Source {
    std::function<io::Labels(std::size_t frame, std::size_t points, std::size_t& left_out)> labels;
    std::function<std::vector<labels::Box>(std::size_t frame)> boxes;
    std::function<void(std::size_t done, std::size_t total)> progress;
};
ExportSummary export_standard(const frames::Sequence& sequence, labels::ClassList& classes, const Wanted& wanted,
                              const std::filesystem::path& folder, double accept, const Source& source);

}  // namespace mapbarber::exporting
