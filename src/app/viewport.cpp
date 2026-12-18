// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "viewport.hpp"

#include <Eigen/Dense>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace mapbarber::app {

namespace {
constexpr double kClick = 3.0;          // pixels a click may slip
constexpr double kMovingBudget = 12.0;  // ms a picture may take on the graphics card while the view moves
constexpr qint64 kUploadBudget = 10;    // ms spent on new frames between two pictures
constexpr double kWheel = 1.21;         // zoom of one wheel notch (VTK: 1.1 squared)
constexpr double kGrasp = 15;       // pixels around a handle that take hold of it
constexpr double kAxes = 70.0;          // pixels
constexpr int kReach = 6;               // pixels around the cursor in which a point is found
constexpr double kStamp = 8.0;          // pixels between two stamps of a painting brush
}  // namespace

Viewport::Viewport(QWidget* parent) : QOpenGLWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 240);
    setMouseTracking(true);
    band_ = new QRubberBand(QRubberBand::Rectangle, this);
    still_.setSingleShot(true);
    still_.setInterval(160);
    connect(&still_, &QTimer::timeout, this, [this] { moving_ = false, update(); });
}

Viewport::~Viewport() {
    if (context()) disconnect(context(), nullptr, this, nullptr);  // the base class ends the context after this object is gone
    free_graphics();
}

void Viewport::free_graphics() {
    if (!context()) return;
    makeCurrent();
    renderer_.release();
    doneCurrent();
}

void Viewport::show_frames(session::Document* document, const std::vector<std::size_t>& frames) {
    if (context()) makeCurrent();
    if (document != document_) renderer_.drop_all();
    for (const auto frame : shown_)
        if (std::find(frames.begin(), frames.end(), frame) == frames.end()) renderer_.drop(frame);
    document_ = document, shown_ = frames;
    waiting_.clear();
    for (const auto frame : frames)
        if (!renderer_.holds(frame)) waiting_.push_back(frame);
    if (context()) doneCurrent();
    bounds_ = {}, total_ = 0;
    if (document_)
        for (const auto frame : frames) {
            const auto& shown = document_->frame(frame);
            bounds_.add(shown.bounds.carried(shown.pose)), total_ += shown.points().size();
        }
    update();
}

void Viewport::set_look(const Look& look) {
    const Look before = std::exchange(look_, look);
    look_.brush = before.brush, look_.radius = before.radius, look_.brush_rgb = before.brush_rgb;  // the brush follows the mouse
    update();
}
void Viewport::set_classes(const labels::ClassList& classes, const std::set<std::uint16_t>& hidden) { classes_ = classes, hidden_ = hidden, classes_changed_ = true, update(); }
void Viewport::set_lines(std::vector<Line> lines) { lines_ = std::move(lines), update(); }
void Viewport::set_ruler(std::vector<Line> lines, std::vector<Eigen::Vector3d> marks, const std::vector<Note>& notes) {
    ruler_ = std::move(lines), marks_ = std::move(marks);
    while (notes_.size() > notes.size()) delete notes_.back(), notes_.pop_back();
    while (notes_.size() < notes.size()) {
        notes_.push_back(new QLabel(this));
        notes_.back()->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    note_places_.clear();
    for (std::size_t k = 0; k < notes.size(); ++k) {
        const auto& [at, text, rgb] = notes[k];
        note_places_.push_back(at);
        notes_[k]->setStyleSheet(QString("QLabel { background-color: rgba(21, 23, 30, 215); border: 1px solid rgb(%1, %2, %3); border-radius: 4px; color: #f2f4f8; padding: 1px 5px; }")
                                     .arg(rgb[0]).arg(rgb[1]).arg(rgb[2]));
        notes_[k]->setText(text), notes_[k]->adjustSize();
    }
    place_notes();
    update();
}

void Viewport::place_notes() {
    for (std::size_t k = 0; k < notes_.size(); ++k) {
        const auto at = camera_.project(note_places_[k], width(), height());
        if (at && (*at)[0] > 0 && (*at)[1] > 0 && (*at)[0] < width() && (*at)[1] < height()) {
            notes_[k]->move(static_cast<int>((*at)[0]) - notes_[k]->width() / 2, static_cast<int>((*at)[1]) - notes_[k]->height() - 6);
            notes_[k]->show();
        } else {
            notes_[k]->hide();
        }
    }
}

void Viewport::set_marker(std::vector<Line> lines) {
    if (marker_.empty() && lines.empty()) return;
    marker_ = std::move(lines), update();
}
void Viewport::set_guides(std::vector<Line> lines, std::vector<Handle> handles) { guides_ = std::move(lines), handles_ = std::move(handles), update(); }

void Viewport::show_voxels(const session::VoxelEditor* voxels) {
    voxels_ = voxels, stale_.clear(), marker_.clear();
    bounds_ = voxels ? voxels->bounds() : view::Bounds();
    drawn_ = 0, total_ = voxels ? voxels->voxels().size() : 0;
    if (context()) makeCurrent(), renderer_.drop_voxels(), doneCurrent();
    if (voxels)
        for (const auto id : voxels->voxels().chunks()) stale_.insert(id);
    update();
}

void Viewport::redraw(const std::set<maps::ChunkId>& chunks) {
    if (!voxels_) return;
    stale_.insert(chunks.begin(), chunks.end());
    total_ = voxels_->voxels().size();
    for (const auto id : chunks) {  // the view must reach as far as what was added
        if (!voxels_->voxels().chunk(id)) continue;
        const auto corner = maps::chunk_corner(id);
        const Eigen::Vector3d low = Eigen::Vector3d(corner[0], corner[1], corner[2]) * voxels_->resolution();
        bounds_.add(low), bounds_.add(Eigen::Vector3d(low.array() + maps::kChunk * voxels_->resolution()));
    }
    update();
}

void Viewport::load_chunks() {  // as many as fit between two pictures, worked out on all cores
    QElapsedTimer timer;
    timer.start();
    while (!stale_.empty() && voxels_ && !held_) {
        std::vector<maps::ChunkId> some(stale_.begin(), std::next(stale_.begin(), static_cast<std::ptrdiff_t>(std::min<std::size_t>(stale_.size(), 64))));
        stale_.erase(stale_.begin(), std::next(stale_.begin(), static_cast<std::ptrdiff_t>(some.size())));
        std::vector<std::vector<session::VoxelFace>> faces(some.size());
        const auto n = static_cast<std::ptrdiff_t>(some.size());
#pragma omp parallel for schedule(dynamic)
        for (std::ptrdiff_t k = 0; k < n; ++k) faces[static_cast<std::size_t>(k)] = voxels_->faces(some[static_cast<std::size_t>(k)]);
        for (std::size_t k = 0; k < some.size(); ++k) renderer_.upload_voxels(some[k], faces[k], voxels_->resolution());
        if (timer.elapsed() >= kUploadBudget) break;
    }
}

std::optional<double> Viewport::along(const QPointF& at) const {
    const auto& handle = held_handle_->second;
    const auto line = ray(at);
    const Eigen::Vector3d between = place(handle) - line.origin;
    const double b = handle.along.dot(line.direction), bottom = 1 - b * b;
    if (bottom < 1e-4) return std::nullopt;  // looking along it: no telling how far
    return (b * line.direction.dot(between) - handle.along.dot(between)) / bottom;
}

void Viewport::set_axes(const Eigen::Matrix4d& pose) { axes_ = pose, update(); }

void Viewport::look_from(const Eigen::Vector3d& direction, const Eigen::Vector3d& up) {
    camera_.look_from(direction, up, bounds_, static_cast<double>(width()) / std::max(height(), 1));
    update();
}

void Viewport::zoom(double factor) { camera_.zoom(factor), update(); }

void Viewport::focus(const Eigen::Vector3d& low, const Eigen::Vector3d& high) {
    const double pad = std::max((high - low).maxCoeff() * 0.5, 12 * camera_.pixel_size(height()) * 3.0);
    view::Bounds wanted;
    wanted.add(Eigen::Vector3d(low.array() - pad)), wanted.add(Eigen::Vector3d(high.array() + pad));
    camera_.look_from(-camera_.forward(), camera_.up(), wanted, static_cast<double>(width()) / std::max(height(), 1));
    update();
}

void Viewport::set_tool(Tool tool) {
    tool_ = tool;
    look_.radius = 0;
    tool == Tool::View ? unsetCursor() : setCursor(Qt::CrossCursor);
    update();
}

void Viewport::set_brush(double radius, std::array<int, 3> rgb) {
    radius_ = radius, look_.brush_rgb = rgb;
    if (look_.radius > 0) look_.radius = radius, update();
}

std::optional<Picked> Viewport::pick(const QPointF& at) {
    if (broken_ || !context()) return std::nullopt;
    const double ratio = devicePixelRatioF();
    makeCurrent();
    const auto found = renderer_.pick(static_cast<int>(at.x() * ratio), static_cast<int>(at.y() * ratio), static_cast<int>(std::lround(kReach * ratio)));
    doneCurrent();
    return found;
}

std::optional<Eigen::Vector3d> Viewport::point_at(const QPointF& at) {
    const auto found = pick(at);
    if (!found || !document_) return std::nullopt;
    return document_->frame(found->frame).world(found->point);
}

void Viewport::recolour(const std::set<std::size_t>& frames) {
    if (!context() || broken_ || frames.empty() || !document_) return;
    makeCurrent();
    for (const auto frame : frames)
        if (renderer_.holds(frame)) renderer_.recolour(frame, document_->frame(frame));
    doneCurrent();
    update();
}

void Viewport::hover(const QPointF& at) {
    if (voxels_) return emit moved(at);
    if (tool_ == Tool::View) return;
    const auto point = point_at(at);
    const double before = look_.radius;
    const Eigen::Vector3d old = look_.brush;
    look_.radius = 0;
    if (point) look_.brush = *point, look_.radius = brushes() ? radius_ : camera_.pixel_size(height()) * 7;
    if (look_.radius != before || look_.brush != old) update();
    emit hovered(point.has_value(), point.value_or(Eigen::Vector3d(0, 0, 0)));
}

void Viewport::initializeGL() {
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &Viewport::free_graphics, Qt::UniqueConnection);
    try {
        renderer_.initialize();
        waiting_ = shown_, classes_changed_ = true;  // a new context starts empty
        if (voxels_)
            for (const auto id : voxels_->voxels().chunks()) stale_.insert(id);
    } catch (const std::exception& error) {
        broken_ = true;
        emit failed(QString::fromUtf8(error.what()));
    }
}

std::size_t Viewport::step() const {
    if (!moving_) return 1;
    const auto [milliseconds, points] = renderer_.last_time();
    if (!points) return 1;
    const double all = milliseconds * static_cast<double>(renderer_.points()) / static_cast<double>(points);
    return std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(all / kMovingBudget)), 1, 64);
}

void Viewport::paintGL() {
    if (broken_) return;
    try {
        QElapsedTimer timer;
        timer.start();
        while (!waiting_.empty() && document_ && !held_) {
            renderer_.upload(waiting_.front(), document_->frame(waiting_.front()));
            waiting_.erase(waiting_.begin());
            if (timer.elapsed() >= kUploadBudget) break;
        }
        load_chunks();
        if (classes_changed_) renderer_.set_classes(classes_, hidden_), classes_changed_ = false;
        const double ratio = devicePixelRatioF();
        std::vector<Line> lines = lines_;
        const double length = camera_.pixel_size(height()) * kAxes;
        const std::array<int, 3> rgb[3] = {{235, 70, 70}, {90, 210, 90}, {80, 130, 255}};
        for (int a = 0; a < 3; ++a) {
            const Eigen::Vector3d from = axes_.block<3, 1>(0, 3);
            lines.push_back({from, from + axes_.block<3, 1>(0, a) * length, rgb[a], 2.5f});
        }
        lines.insert(lines.end(), ruler_.begin(), ruler_.end());
        for (const auto* more : {&guides_, &marker_}) lines.insert(lines.end(), more->begin(), more->end());
        for (const auto& handle : handles_) {
            const Eigen::Vector3d from = place(handle), tip = from + handle.along * camera_.pixel_size(height()) * 16;
            const Eigen::Vector3d across = handle.along.cross(camera_.forward()).stableNormalized() * camera_.pixel_size(height()) * 5;
            lines.push_back({from - (tip - from), tip, handle.rgb, 4.0f});
            for (const double end : {-1.0, 1.0})  // a head at both ends: it can be pulled either way
                for (const double side : {-1.0, 1.0}) lines.push_back({from + end * (tip - from), from + end * 0.55 * (tip - from) + side * across, handle.rgb, 4.0f});
        }
        const double arm = camera_.pixel_size(height()) * 6;
        for (const auto& mark : marks_)
            for (int a = 0; a < 3; ++a) {
                const Eigen::Vector3d along = Eigen::Vector3d::Unit(a) * arm;
                lines.push_back({mark - along, mark + along, {255, 209, 38}, 3.0f});
            }
        for (auto& line : lines) line.width *= static_cast<float>(ratio);
        if (look_.radius > 0) {  // the brush as a circle facing the eye
            const Eigen::Vector3d side = camera_.forward().cross(camera_.up()).normalized(), above = side.cross(camera_.forward());
            constexpr int kSides = 40;
            const auto rim = [&](int k) {
                const double a = 2 * M_PI * k / kSides;
                return Eigen::Vector3d(look_.brush + look_.radius * (std::cos(a) * side + std::sin(a) * above));
            };
            for (int k = 0; k < kSides; ++k) lines.push_back({rim(k), rim(k + 1), look_.brush_rgb, 1.6f * static_cast<float>(ratio)});
        }
        renderer_.set_lines(lines);
        Look look = look_;
        look.point_size *= static_cast<float>(ratio);
        drawn_ = renderer_.draw(camera_, look, bounds_, defaultFramebufferObject(), static_cast<int>(width() * ratio),
                                static_cast<int>(height() * ratio), step());
    } catch (const std::exception& error) {
        broken_ = true;
        emit failed(QString::fromUtf8(error.what()));
        return;
    }
    if (loading() && !held_) update();
    if (!notes_.empty()) QMetaObject::invokeMethod(this, &Viewport::place_notes, Qt::QueuedConnection);  // widgets are not moved while painting
    emit drew();
}

std::pair<double, double> Viewport::time_pictures(int pictures) {
    double times[2] = {0, 0};
    const view::Camera kept = camera_;
    for (int round = 0; round < 2; ++round) {
        moving_ = round == 1;
        for (int warm = 0; warm < 3; ++warm) camera_.orbit(1, 0, width(), height()), grabFramebuffer();
        QElapsedTimer timer;
        timer.start();
        for (int n = 0; n < pictures; ++n) {
            camera_.orbit(4, 0, width(), height());
            makeCurrent();
            paintGL();
            context()->functions()->glFinish();
        }
        times[round] = static_cast<double>(timer.nsecsElapsed()) / 1e6 / pictures;
    }
    moving_ = false, camera_ = kept;
    doneCurrent();
    return {times[0], times[1]};
}

void Viewport::moving() { moving_ = true, still_.start(), update(); }

void Viewport::mousePressEvent(QMouseEvent* event) {
    event->accept();
    if (drag_ != Drag::None) return;  // one button at a time
    pressed_ = last_ = event->position();
    const bool left = event->button() == Qt::LeftButton, right = event->button() == Qt::RightButton;
    const bool shift = event->modifiers() & Qt::ShiftModifier, ctrl = event->modifiers() & Qt::ControlModifier;
    take_back_ = right;
    if (left && !space_ && !ctrl && !shift) {
        double nearest = kGrasp;  // seen from some sides two handles lie close together
        for (std::size_t k = 0; k < handles_.size(); ++k)
            if (const auto middle = camera_.project(place(handles_[k]), width(), height()))
                if (const double far = (*middle - Eigen::Vector2d(pressed_.x(), pressed_.y())).norm(); far < nearest) nearest = far, held_handle_ = {k, handles_[k]};
        if (held_handle_) {
            if (const auto from = along(pressed_)) return pulled_from_ = *from, drag_ = Drag::Pull, void();
            held_handle_.reset();
        }
    }
    if (event->button() == Qt::MiddleButton || (left && space_)) drag_ = Drag::Pan;
    else if ((left || right) && shift && tool_ != Tool::Measure) {
        drag_ = Drag::Band;
        look_.radius = 0;
        band_->setGeometry(QRect(pressed_.toPoint(), QSize())), band_->show();
    } else if ((left || right) && ctrl && brushes()) {
        drag_ = Drag::Paint;
        emit stroke_began();
        emit painted(pressed_, take_back_);
    } else if (left) drag_ = Drag::Orbit;
    else if (right) drag_ = Drag::Zoom;
}

void Viewport::mouseMoveEvent(QMouseEvent* event) {
    const QPointF at = event->position(), by = at - last_;
    if (drag_ == Drag::None) return hover(at);
    if (drag_ == Drag::Pull) {
        if (const auto now = along(at)) emit pulled(static_cast<int>(held_handle_->first), *now - pulled_from_);
        return;
    }
    if (drag_ == Drag::Band) return band_->setGeometry(QRect(pressed_.toPoint(), at.toPoint()).normalized());
    if (drag_ == Drag::Paint) {  // a fast drag skips pixels: stamp along the way, so the stroke has no holes
        const int steps = std::clamp(static_cast<int>(std::max(std::abs(by.x()), std::abs(by.y())) / kStamp), 0, 64);
        for (int k = 1; k <= steps; ++k) emit painted(last_ + by * k / (steps + 1), take_back_);
        emit painted(at, take_back_);
        last_ = at;
        return hover(at);
    }
    if ((at - pressed_).manhattanLength() <= kClick && last_ == pressed_) return;  // still a click
    if (drag_ == Drag::Orbit) camera_.orbit(by.x(), by.y(), width(), height());
    else if (drag_ == Drag::Pan) camera_.pan(by.x(), by.y(), height());
    else camera_.zoom(std::pow(1.1, -10.0 * by.y() / (height() / 2.0)));
    last_ = at;
    look_.radius = 0;
    moving();
}

void Viewport::mouseReleaseEvent(QMouseEvent* event) {
    event->accept();
    const QPointF at = event->position();
    const bool slipped = std::abs(at.x() - pressed_.x()) > kClick || std::abs(at.y() - pressed_.y()) > kClick;
    const Drag ended = std::exchange(drag_, Drag::None);
    if (ended == Drag::Band) {
        band_->hide();
        if (std::abs(at.x() - pressed_.x()) > kClick && std::abs(at.y() - pressed_.y()) > kClick)
            emit rectangle(pressed_, at, take_back_ || (event->modifiers() & Qt::ControlModifier));
    } else if (ended == Drag::Pull) {
        held_handle_.reset();
        emit let_go();
    } else if (ended == Drag::Paint) {
        emit stroke_ended();
    } else if (!slipped && ended == Drag::Orbit) {
        emit clicked(at, event->modifiers());
        hover(at);
    } else if (!slipped && ended == Drag::Zoom) {
        emit right_clicked(at);
    }
}

void Viewport::leaveEvent(QEvent* event) {
    if (voxels_) emit moved({-1, -1});
    if (look_.radius > 0) look_.radius = 0, update();
    QOpenGLWidget::leaveEvent(event);
}

void Viewport::wheelEvent(QWheelEvent* event) {
    camera_.zoom(std::pow(kWheel, event->angleDelta().y() / 120.0));
    moving();
    event->accept();
}

void Viewport::keyPressEvent(QKeyEvent* event) {
    if (event->key() != Qt::Key_Space) return QOpenGLWidget::keyPressEvent(event);
    if (!event->isAutoRepeat()) space_ = true, setCursor(Qt::OpenHandCursor);
}

void Viewport::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() != Qt::Key_Space) return QOpenGLWidget::keyReleaseEvent(event);
    if (!event->isAutoRepeat()) space_ = false, tool_ == Tool::View ? unsetCursor() : setCursor(Qt::CrossCursor);
}

void Viewport::focusOutEvent(QFocusEvent* event) {
    if (std::exchange(space_, false)) tool_ == Tool::View ? unsetCursor() : setCursor(Qt::CrossCursor);
    QOpenGLWidget::focusOutEvent(event);
}

}  // namespace mapbarber::app
