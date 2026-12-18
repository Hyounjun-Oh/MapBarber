// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// What cuts and boxes up the scene, the same for points and voxels: a box, a slice plane and the visible range, as
// numbers in the panel and as arrows to pull in the view.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <array>
#include <functional>
#include <optional>

#include "i18n.hpp"
#include "mapbarber/session/clip.hpp"
#include "viewport.hpp"

namespace mapbarber::app {

inline constexpr double kFarthest = 1e6;  // a range this wide hides nothing

struct GuideControls {
    std::array<QDoubleSpinBox*, 6> box{}, range{};  // x low, x high, y low, ...
    QCheckBox *show_box = nullptr, *sliced = nullptr;
    QPushButton *box_from_selection = nullptr, *box_select = nullptr, *box_delete = nullptr, *box_fill = nullptr, *box_outside = nullptr;
    QPushButton *flip = nullptr, *restore = nullptr, *show_all = nullptr;
    QComboBox *axis = nullptr, *keep = nullptr;
    QDoubleSpinBox* position = nullptr;
    std::array<QDoubleSpinBox*, 2> tilt{};
    std::array<QLabel*, 2> tilt_labels{};
};

void add_box(std::vector<Line>& lines, const Eigen::Vector3d& low, const Eigen::Vector3d& high, std::array<int, 3> rgb, float width);

class Guides : public QObject {
    Q_OBJECT
public:
    struct Hooks {
        std::function<bool()> ready;                                      // something is open
        std::function<view::Bounds()> bounds;                             // of all of it
        std::function<std::size_t(const session::Clip&)> apply;           // returns how much is hidden now
        std::function<void(const QString& text, int milliseconds)> say;
    };
    Guides(Viewport& viewport, GuideControls& controls, const Translator& tr, Hooks hooks, QObject* parent);
    void reset(double step);                        // another document: nothing cut off; numbers and arrows move by `step`
    void set_texts();
    session::Clip clip() const;
    std::pair<Eigen::Vector3d, Eigen::Vector3d> box() const;
    void set_box(const Eigen::Vector3d& low, const Eigen::Vector3d& high);  // and shows it
    // What is shown, set from outside (a language model's `clip`): the numbers in the panel follow, and it is applied.
    void set_clip(const session::Clip& clip);
    void draw();

private:
    void apply();
    void pull(int handle, double by);
    void change_slice();
    void show_everything();
    Viewport& viewport_;
    GuideControls& c_;
    const Translator& tr_;
    Hooks hooks_;
    double step_ = 0.01;
    view::Bounds bounds_;
    Eigen::Vector3d centre_ = Eigen::Vector3d::Zero();
    std::pair<bool, int> mode_{false, 2};
    std::optional<std::array<double, 7>> pulled_;  // box and slice position when an arrow was taken hold of
    QTimer soon_;
};

}  // namespace mapbarber::app
