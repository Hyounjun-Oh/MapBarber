// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The 3D view: mouse navigation and tools as in the Python version, and drawing through SceneRenderer.
//   left: turn · middle, or Space + left: move · right or wheel: zoom
//   with the ruler: click two points (Shift: along one axis only)
//   with a brush: click to apply it, Ctrl + drag to paint (right button: take back) · Shift + drag: rectangle
// What is under the cursor is read back from the last picture, so it costs the same for a thousand points and for
// twenty million. Frames are handed to the graphics card a few at a time between two
// pictures, so the window never freezes while many are loading.
#pragma once

#include <QElapsedTimer>
#include <QLabel>
#include <QOpenGLWidget>
#include <QRubberBand>
#include <QTimer>
#include <functional>
#include <vector>

#include "render/scene_renderer.hpp"

namespace mapbarber::app {

enum class Tool { View, Select, Label, Smart, Measure, Delete, Add, Pen, Line, Rectangle, Fill };

class Viewport : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit Viewport(QWidget* parent = nullptr);
    ~Viewport() override;

    // Show these frames of `document` (nullptr: nothing); frames already on the graphics card stay there.
    void show_frames(session::Document* document, const std::vector<std::size_t>& frames);
    // Or a voxel map (nullptr: nothing). Its chunks go to the graphics card again when told that they changed. What the
    // mouse means for voxels is worked out by their page: the view only says where it is.
    void show_voxels(const session::VoxelEditor* voxels);
    void redraw(const std::set<maps::ChunkId>& chunks);
    view::Ray ray(const QPointF& at) const { return camera_.ray(at.x(), at.y(), width(), height()); }
    void set_look(const Look& look);
    const Look& look() const noexcept { return look_; }
    void set_classes(const labels::ClassList& classes, const std::set<std::uint16_t>& hidden);
    void set_lines(std::vector<Line> lines);      // boxes, in world coordinates
    void set_marker(std::vector<Line> lines);     // what the tool under the mouse would touch
    void set_axes(const Eigen::Matrix4d& pose);   // where the axes stand
    // Arrows that can be pulled along a direction with the left button, whatever the tool.
    struct Handle {
        Eigen::Vector3d at, along;                // unit direction
        std::array<int, 3> rgb;
        double push = 0;                          // pixels it stands away from `at`, so that several fit in one place
    };
    void set_guides(std::vector<Line> lines, std::vector<Handle> handles);  // box and slice plane, with their arrows
    struct Note {                                 // a text at a place in the scene
        Eigen::Vector3d at;
        QString text;
        std::array<int, 3> rgb;
    };
    // Measurements: lines, small crosses at the points clicked, and texts, which stay upright and readable.
    void set_ruler(std::vector<Line> lines, std::vector<Eigen::Vector3d> marks, const std::vector<Note>& notes);
    view::Camera& camera() noexcept { return camera_; }
    const view::Bounds& bounds() const noexcept { return bounds_; }
    void set_bounds(const view::Bounds& bounds) { bounds_ = bounds; }  // what looking from a side fits into the view
    void look_from(const Eigen::Vector3d& direction, const Eigen::Vector3d& up);
    void zoom(double factor);
    void focus(const Eigen::Vector3d& low, const Eigen::Vector3d& high);  // bring a part into view, from where one looks now

    void set_tool(Tool tool);
    Tool tool() const noexcept { return tool_; }
    void set_brush(double radius, std::array<int, 3> rgb);
    std::optional<Picked> pick(const QPointF& at);
    std::optional<Eigen::Vector3d> point_at(const QPointF& at);  // world
    void recolour(const std::set<std::size_t>& frames);          // labels or selection of these frames changed
    void hold(bool on) { held_ = on; }                           // no reading of frames while others change them

    bool loading() const noexcept { return !waiting_.empty() || !stale_.empty(); }
    std::size_t drawn() const noexcept { return drawn_; }
    std::size_t total() const noexcept { return total_; }

    // Draws `pictures` while turning, waiting for the graphics card each time: milliseconds a picture with every
    // point, and as drawn while the view moves.
    std::pair<double, double> time_pictures(int pictures);

signals:
    void drew();                                  // after every picture
    void clicked(const QPointF& at, Qt::KeyboardModifiers modifiers);
    void right_clicked(const QPointF& at);
    void stroke_began();
    void painted(const QPointF& at, bool take_back);
    void stroke_ended();
    void rectangle(const QPointF& a, const QPointF& b, bool take_back);
    void hovered(bool over, const Eigen::Vector3d& world);
    void moved(const QPointF& at);                // over voxels, with no button held; (-1, -1): gone
    void pulled(int handle, double by);           // metres from where it stood when it was taken hold of
    void let_go();
    void failed(const QString& why);

protected:
    void initializeGL() override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void hover(const QPointF& at);
    bool brushes() const noexcept { return tool_ == Tool::Select || tool_ == Tool::Label || tool_ == Tool::Delete || (voxels_ && tool_ == Tool::Smart); }
    Eigen::Vector3d place(const Handle& handle) const { return handle.at + handle.along * handle.push * camera_.pixel_size(height()); }
    std::optional<double> along(const QPointF& at) const;  // the held handle's line where it passes the mouse
    void load_chunks();
    void place_notes();
    void free_graphics();
    void moving();                                // the view is being moved: fewer points when they take too long
    std::size_t step() const;

    SceneRenderer renderer_;
    session::Document* document_ = nullptr;
    const session::VoxelEditor* voxels_ = nullptr;
    std::set<maps::ChunkId> stale_;
    std::vector<std::size_t> shown_, waiting_;
    view::Camera camera_;
    view::Bounds bounds_;
    Look look_;
    std::vector<Line> lines_, ruler_, marker_, guides_;
    std::vector<Handle> handles_;
    std::optional<std::pair<std::size_t, Handle>> held_handle_;  // as it stood when it was taken hold of
    double pulled_from_ = 0;
    std::vector<Eigen::Vector3d> marks_, note_places_;
    std::vector<QLabel*> notes_;
    Eigen::Matrix4d axes_ = Eigen::Matrix4d::Identity();
    labels::ClassList classes_;
    std::set<std::uint16_t> hidden_;
    bool classes_changed_ = true, broken_ = false;
    std::size_t drawn_ = 0, total_ = 0;

    enum class Drag { None, Orbit, Pan, Zoom, Paint, Band, Pull } drag_ = Drag::None;
    Tool tool_ = Tool::View;
    bool take_back_ = false, held_ = false;
    double radius_ = 0.1;
    QRubberBand* band_;
    QPointF pressed_, last_;
    bool space_ = false;
    QTimer still_;
    bool moving_ = false;
};

}  // namespace mapbarber::app
