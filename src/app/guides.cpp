// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "guides.hpp"

#include <Eigen/Geometry>
#include <QLocale>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>

#include "panel.hpp"

namespace mapbarber::app {

using session::Clip;

namespace {
constexpr std::array<int, 3> kAxis[3] = {{242, 82, 64}, {89, 217, 89}, {82, 143, 255}}, kBox = {255, 217, 26}, kSlice = {155, 123, 240};
const char* const kNames = "xyz";
}  // namespace

void add_box(std::vector<Line>& lines, const Eigen::Vector3d& low, const Eigen::Vector3d& high, std::array<int, 3> rgb, float width) {
    const auto corner = [&](int k) { return Eigen::Vector3d(k & 1 ? high[0] : low[0], k & 2 ? high[1] : low[1], k & 4 ? high[2] : low[2]); };
    for (int k = 0; k < 8; ++k)
        for (int a = 0; a < 3; ++a)
            if (!(k & (1 << a))) lines.push_back({corner(k), corner(k | (1 << a)), rgb, width});
}

Guides::Guides(Viewport& viewport, GuideControls& controls, const Translator& tr, Hooks hooks, QObject* parent)
    : QObject(parent), viewport_(viewport), c_(controls), tr_(tr), hooks_(std::move(hooks)) {
    soon_.setSingleShot(true), soon_.setInterval(30), connect(&soon_, &QTimer::timeout, this, &Guides::apply);
    connect(&viewport_, &Viewport::pulled, this, &Guides::pull);
    connect(&viewport_, &Viewport::let_go, this, [this] { pulled_.reset(), apply(); });
    connect(c_.show_box, &QCheckBox::toggled, this, [this] { draw(); });
    for (auto* field : c_.box) connect(field, &QDoubleSpinBox::valueChanged, this, [this] { draw(); });
    for (auto* field : {c_.position, c_.tilt[0], c_.tilt[1]}) connect(field, &QDoubleSpinBox::valueChanged, this, [this] { draw(), soon_.start(); });
    for (auto* field : c_.range) connect(field, &QDoubleSpinBox::valueChanged, this, [this] { soon_.start(); });
    connect(c_.keep, &QComboBox::currentIndexChanged, this, [this] { apply(); });
    connect(c_.sliced, &QCheckBox::toggled, this, &Guides::change_slice);
    connect(c_.axis, &QComboBox::currentIndexChanged, this, &Guides::change_slice);
    connect(c_.flip, &QPushButton::clicked, this, [this] { c_.keep->setCurrentIndex(1 - std::max(c_.keep->currentIndex(), 0)); });
    connect(c_.show_all, &QPushButton::clicked, this, [this] { show_everything(), apply(); });
    connect(c_.restore, &QPushButton::clicked, this, [this] {
        show_everything(), c_.sliced->setChecked(false), apply();
        hooks_.say(tr_("status_view_restored"), 8000);
    });
}

void Guides::set_texts() {
    set_entries(c_.keep, {tr_("slice_below"), tr_("slice_above")});
    const int on = c_.axis->currentIndex();
    c_.tilt_labels[0]->setText(tr_("slice_tilt", {{"axis", on == 0 ? "Y" : "X"}}));
    c_.tilt_labels[1]->setText(tr_("slice_tilt", {{"axis", on == 2 ? "Y" : "Z"}}));
}

void Guides::show_everything() {
    for (std::size_t k = 0; k < 6; ++k) set_quietly(c_.range[k], k % 2 ? kFarthest : -kFarthest);
}

void Guides::reset(double step) {
    soon_.stop(), pulled_.reset(), step_ = step;
    {
        const QSignalBlocker a(c_.sliced), b(c_.show_box);
        c_.sliced->setChecked(false), c_.show_box->setChecked(false);
    }
    show_everything();
    mode_ = {false, std::max(c_.axis->currentIndex(), 0)};
    c_.position->setSingleStep(step);
    for (const auto* fields : {&c_.box, &c_.range})
        for (auto* field : *fields) field->setSingleStep(std::max(step, 0.05));
    draw();
}

void Guides::change_slice() {  // a plane that is new, or off the scene, starts in the middle
    set_texts();
    if (!hooks_.ready()) return;
    const std::pair mode(c_.sliced->isChecked(), std::max(c_.axis->currentIndex(), 0));
    const double at = c_.position->value();
    bounds_ = hooks_.bounds();
    if (mode.first && !bounds_.empty() && (mode != mode_ || at < bounds_.low[mode.second] || at > bounds_.high[mode.second]))
        centre_ = bounds_.centre(), set_quietly(c_.position, bounds_.centre()[mode.second]);
    mode_ = mode;
    draw(), apply();
}

Clip Guides::clip() const {
    Clip clip;
    for (std::size_t a = 0; a < 3; ++a) {
        const double x = c_.range[2 * a]->value(), y = c_.range[2 * a + 1]->value();
        clip.low[static_cast<int>(a)] = std::min(x, y), clip.high[static_cast<int>(a)] = std::max(x, y);
    }
    clip.sliced = c_.sliced->isChecked(), clip.axis = std::max(c_.axis->currentIndex(), 0), clip.position = c_.position->value();
    clip.below = c_.keep->currentIndex() != 1, clip.tilt = {c_.tilt[0]->value(), c_.tilt[1]->value()}, clip.centre = centre_;
    return clip;
}

void Guides::apply() {
    soon_.stop();
    if (!hooks_.ready()) return;
    const Clip now = clip();
    const std::size_t hidden = hooks_.apply(now);
    if (now.sliced)
        hooks_.say(tr_.numbers("status_slice", {{"pos", now.position}}).replace("{axis}", QString(QChar(kNames[now.axis]))).replace("{op}", now.below ? "≤" : "≥")
                       .replace("{n}", QLocale(QLocale::English).toString(static_cast<qulonglong>(hidden))), 0);
}

std::pair<Eigen::Vector3d, Eigen::Vector3d> Guides::box() const {
    std::pair<Eigen::Vector3d, Eigen::Vector3d> out;
    for (std::size_t a = 0; a < 3; ++a) {
        const double x = c_.box[2 * a]->value(), y = c_.box[2 * a + 1]->value();
        out.first[static_cast<int>(a)] = std::min(x, y), out.second[static_cast<int>(a)] = std::max(x, y);
    }
    return out;
}

void Guides::set_clip(const Clip& clip) {
    soon_.stop(), pulled_.reset();
    for (std::size_t a = 0; a < 3; ++a)
        set_quietly(c_.range[2 * a], clip.low[static_cast<int>(a)]), set_quietly(c_.range[2 * a + 1], clip.high[static_cast<int>(a)]);
    {
        const QSignalBlocker a(c_.sliced), b(c_.axis), k(c_.keep);
        c_.sliced->setChecked(clip.sliced), c_.axis->setCurrentIndex(clip.axis), c_.keep->setCurrentIndex(clip.below ? 0 : 1);
    }
    set_quietly(c_.position, clip.position), set_quietly(c_.tilt[0], clip.tilt[0]), set_quietly(c_.tilt[1], clip.tilt[1]);
    centre_ = clip.centre, mode_ = {clip.sliced, clip.axis};
    set_texts(), draw(), apply();
}

void Guides::set_box(const Eigen::Vector3d& low, const Eigen::Vector3d& high) {
    for (std::size_t a = 0; a < 3; ++a) set_quietly(c_.box[2 * a], low[static_cast<int>(a)]), set_quietly(c_.box[2 * a + 1], high[static_cast<int>(a)]);
    c_.show_box->setChecked(true), draw();
}

void Guides::draw() {
    std::vector<Line> lines;
    std::vector<Viewport::Handle> handles;
    if (hooks_.ready() && c_.show_box->isChecked()) {
        const auto [low, high] = box();
        add_box(lines, low, high, kBox, 2.5f);
        const Eigen::Vector3d middle = (low + high) / 2;
        for (int a = 0; a < 3; ++a)  // six sides, then the whole box along each axis
            for (const bool upper : {false, true}) {
                Eigen::Vector3d at = middle;
                at[a] = (upper ? high : low)[a];
                handles.push_back({at, Eigen::Vector3d::Unit(a), kBox, upper ? 14.0 : -14.0});
            }
        for (int a = 0; a < 3; ++a) handles.push_back({middle, Eigen::Vector3d::Unit(a), kAxis[a], 44.0});
    }
    if (hooks_.ready() && c_.sliced->isChecked() && !bounds_.empty()) {
        Clip plane;
        plane.axis = std::max(c_.axis->currentIndex(), 0), plane.tilt = {c_.tilt[0]->value(), c_.tilt[1]->value()};
        const Eigen::Vector3d n = plane.normal();
        Eigen::Vector3d pivot = centre_;
        pivot[plane.axis] = c_.position->value();
        std::vector<Eigen::Vector3d> rim;  // where the plane cuts the edges of the map's box
        const auto corner = [&](int k) { return Eigen::Vector3d(k & 1 ? bounds_.high[0] : bounds_.low[0], k & 2 ? bounds_.high[1] : bounds_.low[1], k & 4 ? bounds_.high[2] : bounds_.low[2]); };
        for (int k = 0; k < 8; ++k)
            for (int a = 0; a < 3; ++a) {
                if (k & (1 << a)) continue;
                const Eigen::Vector3d from = corner(k), to = corner(k | (1 << a));
                const double x = (from - pivot).dot(n), y = (to - pivot).dot(n);
                if ((x <= 0) != (y <= 0)) rim.push_back(from + (to - from) * (x / (x - y)));
            }
        if (rim.size() > 2) {
            Eigen::Vector3d middle = Eigen::Vector3d::Zero();
            for (const auto& p : rim) middle += p / static_cast<double>(rim.size());
            const Eigen::Vector3d u = n.unitOrthogonal(), v = n.cross(u);
            std::sort(rim.begin(), rim.end(), [&](const auto& p, const auto& q) { return std::atan2((p - middle).dot(v), (p - middle).dot(u)) < std::atan2((q - middle).dot(v), (q - middle).dot(u)); });
            for (std::size_t k = 0; k < rim.size(); ++k) lines.push_back({rim[k], rim[(k + 1) % rim.size()], kSlice, 2.5f});
        }
        handles.push_back({pivot, Eigen::Vector3d::Unit(plane.axis), kSlice, 0.0});
    }
    viewport_.set_guides(std::move(lines), std::move(handles));
}

void Guides::pull(int handle, double by) {
    if (!hooks_.ready()) return;
    if (!pulled_) {
        pulled_.emplace();
        for (std::size_t k = 0; k < 6; ++k) (*pulled_)[k] = c_.box[k]->value();
        (*pulled_)[6] = c_.position->value();
    }
    const double size = step_;
    const auto snapped = [&](double value) { return std::round(value / size) * size; };  // between voxels
    const int sides = c_.show_box->isChecked() ? 9 : 0;
    if (handle >= sides) {
        set_quietly(c_.position, snapped((*pulled_)[6] + by)), draw();
        if (!soon_.isActive()) soon_.start();
        return;
    }
    if (handle < 6) {
        const auto k = static_cast<std::size_t>(handle);
        const double other = (*pulled_)[k ^ 1u], now = snapped((*pulled_)[k] + by);
        set_quietly(c_.box[k], k % 2 ? std::max(now, other + size) : std::min(now, other - size));
    } else {
        const auto a = 2 * static_cast<std::size_t>(handle - 6);
        const double shift = snapped((*pulled_)[a] + by) - (*pulled_)[a];
        for (const auto k : {a, a + 1}) set_quietly(c_.box[k], (*pulled_)[k] + shift);
    }
    draw();
    const auto [low, high] = box();
    hooks_.say(tr_.numbers("status_box", {{"x0", low[0]}, {"x1", high[0]}, {"y0", low[1]}, {"y1", high[1]}, {"z0", low[2]}, {"z1", high[2]}}), 0);
}

}  // namespace mapbarber::app
