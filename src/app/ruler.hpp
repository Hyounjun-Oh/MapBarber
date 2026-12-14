// Distances between clicked points: kept, drawn in the view and written out in the panel.
#pragma once

#include <QLabel>
#include <optional>

#include "i18n.hpp"
#include "viewport.hpp"

namespace mapbarber::app {

class Ruler {
public:
    Ruler(Viewport& viewport, QLabel& panel, const Translator& tr) : viewport_(viewport), panel_(panel), tr_(tr) {}
    double cell = 0;                              // size of a voxel: lengths are given in voxels too
    // Shift keeps the second point on the axis it is farthest along. Both return what to say in the status bar.
    QString click(const Eigen::Vector3d& point, Qt::KeyboardModifiers modifiers);
    QString hover(const Eigen::Vector3d& point, Qt::KeyboardModifiers modifiers);
    bool cancel();                                // takes back the first of two points; false: there was none
    void clear();
    void draw(const std::optional<Eigen::Vector3d>& preview = {});

private:
    struct Measured {
        Eigen::Vector3d from, to;
    };
    Eigen::Vector3d end(const Eigen::Vector3d& point, Qt::KeyboardModifiers modifiers) const;
    Viewport& viewport_;
    QLabel& panel_;
    const Translator& tr_;
    std::vector<Measured> measured_;
    std::optional<Eigen::Vector3d> from_;         // the first of two points, clicked already
};

}  // namespace mapbarber::app
