// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Distances between clicked points: kept, drawn in the view and written out in the panel. Every measurement stays
// until it is removed; the list chooses the one whose details are shown (measure_panel.py of the Python version).
#pragma once

#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <optional>

#include "i18n.hpp"
#include "viewport.hpp"

namespace mapbarber::app {

class Ruler {
public:
    // `list`: a row for all measurements together, then one for each; `remove` takes the chosen one away.
    Ruler(Viewport& viewport, QLabel& panel, QListWidget& list, QPushButton& remove, const Translator& tr);
    double cell = 0;                              // size of a voxel: lengths are given in voxels too
    // Shift keeps the second point on the axis it is farthest along. Both return what to say in the status bar.
    QString click(const Eigen::Vector3d& point, Qt::KeyboardModifiers modifiers);
    QString hover(const Eigen::Vector3d& point, Qt::KeyboardModifiers modifiers);
    bool cancel();                                // takes back the first of two points; false: there was none
    void clear();
    void remove_chosen();
    std::size_t count() const noexcept { return measured_.size(); }
    void draw(const std::optional<Eigen::Vector3d>& preview = {});

private:
    struct Measured {
        Eigen::Vector3d from, to;
    };
    Eigen::Vector3d end(const Eigen::Vector3d& point, Qt::KeyboardModifiers modifiers) const;
    void list_them();
    Viewport& viewport_;
    QLabel& panel_;
    QListWidget& list_;
    QPushButton& remove_;
    const Translator& tr_;
    std::vector<Measured> measured_;
    std::optional<std::size_t> chosen_;           // the measurement whose details are shown; none: all of them
    std::optional<Eigen::Vector3d> from_;         // the first of two points, clicked already
};

}  // namespace mapbarber::app
