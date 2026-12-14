#include "ruler.hpp"

namespace mapbarber::app {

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
    if (all.empty()) {
        panel_.setText(tr_(from_ ? "ruler_second" : "ruler_hint"));
    } else {
        const auto& [from, to] = all.back();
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

void Ruler::clear() { measured_.clear(), from_.reset(), draw(); }

}  // namespace mapbarber::app
