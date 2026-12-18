// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "ruler.hpp"

namespace mapbarber::app {

Ruler::Ruler(Viewport& viewport, QLabel& panel, QListWidget& list, QPushButton& remove, const Translator& tr)
    : viewport_(viewport), panel_(panel), list_(list), remove_(remove), tr_(tr) {
    QObject::connect(&list_, &QListWidget::currentRowChanged, &list_, [this](int row) {
        chosen_ = row >= 1 && static_cast<std::size_t>(row) <= measured_.size() ? std::optional<std::size_t>(static_cast<std::size_t>(row - 1)) : std::nullopt;
        draw();
    });
    QObject::connect(&remove_, &QPushButton::clicked, &remove_, [this] { remove_chosen(); });
}

void Ruler::list_them() {
    const QSignalBlocker quiet(&list_);
    list_.clear();
    if (!measured_.empty()) list_.addItem(QString::fromUtf8("Σ"));
    for (std::size_t k = 0; k < measured_.size(); ++k)
        list_.addItem(QString("#%1   %2").arg(k + 1).arg(tr_.numbers("ruler_short", {{"d", (measured_[k].to - measured_[k].from).norm()}})));
    if (chosen_ && *chosen_ >= measured_.size()) chosen_.reset();
    list_.setCurrentRow(measured_.empty() ? -1 : chosen_ ? static_cast<int>(*chosen_) + 1 : 0);
    list_.setVisible(!measured_.empty());
    remove_.setVisible(!measured_.empty()), remove_.setEnabled(chosen_.has_value());
}

void Ruler::remove_chosen() {
    if (!chosen_ || *chosen_ >= measured_.size()) return;
    measured_.erase(measured_.begin() + static_cast<std::ptrdiff_t>(*chosen_));
    chosen_ = measured_.empty() ? std::nullopt : std::optional<std::size_t>(std::min(*chosen_, measured_.size() - 1));  // the one that follows
    draw();
}

Eigen::Vector3d Ruler::end(const Eigen::Vector3d& point, Qt::KeyboardModifiers modifiers) const {
    if (!from_ || !(modifiers & Qt::ShiftModifier)) return point;
    const Eigen::Vector3d by = point - *from_;
    int axis = 0;
    by.cwiseAbs().maxCoeff(&axis);
    return *from_ + Eigen::Vector3d::Unit(axis) * by[axis];
}

QString Ruler::click(const Eigen::Vector3d& point, Qt::KeyboardModifiers modifiers) {
    if (!from_) return from_ = point, draw(), tr_("ruler_second");
    measured_.push_back({*from_, end(point, modifiers)});
    chosen_ = measured_.size() - 1;
    from_.reset(), draw();
    return panel_.text().section('\n', 0, 0);
}

QString Ruler::hover(const Eigen::Vector3d& point, Qt::KeyboardModifiers modifiers) {
    const Eigen::Vector3d at = end(point, modifiers);
    if (from_ && (at - *from_).norm() > 1e-6) draw(at);  // not yet while the mouse rests on the first point
    return tr_.numbers("status_hover", {{"x", at[0]}, {"y", at[1]}, {"z", at[2]}});
}

bool Ruler::cancel() {
    if (!from_) return false;
    return from_.reset(), draw(), true;
}

void Ruler::draw(const std::optional<Eigen::Vector3d>& preview) {
    static constexpr std::array<int, 3> kGold = {255, 209, 38}, kAxis[3] = {{242, 82, 64}, {89, 217, 89}, {82, 143, 255}};
    std::vector<Line> lines;
    std::vector<Eigen::Vector3d> marks;
    std::vector<Viewport::Note> notes;
    auto all = measured_;
    if (from_) preview ? all.push_back({*from_, *preview}) : marks.push_back(*from_);
    double sum = 0;
    for (const auto& [from, to] : all) {
        lines.push_back({from, to, kGold, 3.0f});
        marks.push_back(from), marks.push_back(to);
        notes.push_back({(from + to) / 2, tr_.numbers("ruler_short", {{"d", (to - from).norm()}}), kGold});
        sum += (to - from).norm();
    }
    list_them();
    const bool measuring = from_ && preview;  // the one being made is the one written out
    if (all.empty()) {
        panel_.setText(tr_(from_ ? "ruler_second" : "ruler_hint"));
    } else if (!measuring && !chosen_) {  // all of them: every length, and their sum
        QStringList rows;
        for (std::size_t k = 0; k < measured_.size(); ++k)
            rows << QString("#%1   %2").arg(k + 1).arg(tr_.numbers("ruler_short", {{"d", (measured_[k].to - measured_[k].from).norm()}}));
        rows << tr_.numbers("ruler_total", {{"d", sum}, {"n", static_cast<double>(measured_.size())}});
        panel_.setText(rows.join("\n"));
    } else {
        const auto& [from, to] = measuring ? all.back() : measured_[*chosen_];
        const Eigen::Vector3d by = to - from;
        if ((by.array().abs() > 1e-9).count() > 1) {  // how far along x, then y, then z
            Eigen::Vector3d at = from;
            for (int axis = 0; axis < 3; ++axis) {
                if (std::abs(by[axis]) <= 1e-9) continue;
                Eigen::Vector3d next = at;
                next[axis] = to[axis];
                lines.push_back({at, next, kAxis[axis], 2.0f});
                notes.push_back({(at + next) / 2, QString("d%1 %2%3").arg(QChar("xyz"[axis])).arg(by[axis] > 0 ? "+" : "").arg(by[axis], 0, 'f', 3), kAxis[axis]});
                at = next;
            }
        }
        QString text = tr_.numbers(cell > 0 ? "ruler_detail_voxel" : "ruler_detail_cloud", {{"d", by.norm()}, {"dx", by[0]}, {"dy", by[1]}, {"dz", by[2]}, {"cells", cell > 0 ? by.norm() / cell : 0}});
        if (all.size() > 1) text += "\n" + tr_.numbers("ruler_total", {{"d", sum}, {"n", static_cast<double>(all.size())}});
        panel_.setText(text);
    }
    viewport_.set_ruler(std::move(lines), std::move(marks), notes);
}

void Ruler::clear() { measured_.clear(), chosen_.reset(), from_.reset(), draw(); }

}  // namespace mapbarber::app
