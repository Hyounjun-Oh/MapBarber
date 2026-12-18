// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "grid_page.hpp"

#include <QFileInfo>
#include <QDir>
#include <QTimer>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMouseEvent>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "mapbarber/session/voxel_editor.hpp"

namespace mapbarber::app {

using maps::GridCell;
using maps::GridMap;

namespace {
constexpr QRgb kShade[3] = {qRgb(250, 250, 250), qRgb(20, 20, 24), qRgb(128, 132, 140)};  // free, occupied, unknown
constexpr std::uint8_t kDarkness[3] = {0, 2, 1};
constexpr std::uint8_t kStates[3] = {maps::kOccupied, maps::kFree, maps::kUnknown};        // in the order of the panel
const QColor kGold(255, 210, 40), kRed(230, 60, 50), kGreen(60, 200, 80);
double length(double x, double y) { return std::hypot(x, y); }
}  // namespace

// ---- canvas

GridCanvas::GridCanvas(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true), setFocusPolicy(Qt::StrongFocus), setAttribute(Qt::WA_OpaquePaintEvent);
    set_view_tool(true);
}

QPointF GridCanvas::place(double row, double column) const { return {width() / 2.0 + (column - centre_.x()) * scale_, height() / 2.0 - (row - centre_.y()) * scale_}; }
GridCell GridCanvas::cell(const QPointF& at) const {
    return {static_cast<std::int64_t>(std::floor(centre_.y() - (at.y() - height() / 2.0) / scale_)), static_cast<std::int64_t>(std::floor(centre_.x() + (at.x() - width() / 2.0) / scale_))};
}

void GridCanvas::fit() {
    if (!map_) return;
    const double rows = static_cast<double>(map_->rows()), columns = static_cast<double>(map_->columns());
    centre_ = {columns / 2, rows / 2};
    scale_ = std::clamp(std::min(width() / columns, height() / rows) * 0.96, 1e-3, 200.0);
    update();
}

void GridCanvas::zoom(double factor, std::optional<QPointF> at) {
    const QPointF where = at.value_or(QPointF(width() / 2.0, height() / 2.0)), from(where.x() - width() / 2.0, where.y() - height() / 2.0);
    const double before = scale_;
    scale_ = std::clamp(scale_ * factor, 1e-3, 400.0);
    centre_ += QPointF(from.x() * (1 / before - 1 / scale_), -from.y() * (1 / before - 1 / scale_));  // the spot under the mouse stays
    update();
}

// The map at the size of the view, worked out pixel by pixel.
QImage GridCanvas::cells() const {
    const double ratio = devicePixelRatioF(), scale = scale_ * ratio;
    const int wide = static_cast<int>(std::ceil(width() * ratio)), high = static_cast<int>(std::ceil(height() * ratio));
    QImage out(wide, high, QImage::Format_RGB32);
    const QRgb ground = qRgb(26, 28, 33);
    const auto rows = static_cast<std::int64_t>(map_->rows()), columns = static_cast<std::int64_t>(map_->columns());
    struct Span { std::int64_t from, to; };  // cells under a pixel; from == to: none
    const auto spans = [&](int pixels, double middle, std::int64_t count, bool up) {
        std::vector<Span> all(static_cast<std::size_t>(pixels));
        for (int k = 0; k < pixels; ++k) {
            const double a = middle + (up ? pixels / 2.0 - k - 1 : k - pixels / 2.0) / scale, b = a + 1 / scale;
            const auto from = static_cast<std::int64_t>(std::floor(scale >= 1 ? (a + b) / 2 : a)), to = scale >= 1 ? from + 1 : std::max(from + 1, static_cast<std::int64_t>(std::ceil(b)));
            all[static_cast<std::size_t>(k)] = {std::clamp<std::int64_t>(from, 0, count), std::clamp<std::int64_t>(to, 0, count)};
        }
        return all;
    };
    const auto across = spans(wide, centre_.x(), columns, false), along = spans(high, centre_.y(), rows, true);
    std::vector<QRgb*> lines(static_cast<std::size_t>(high));
    for (int y = 0; y < high; ++y) lines[static_cast<std::size_t>(y)] = reinterpret_cast<QRgb*>(out.scanLine(y));
    const std::uint8_t* states = map_->cells().data();
#pragma omp parallel for schedule(dynamic, 8)
    for (int y = 0; y < high; ++y) {
        const Span r = along[static_cast<std::size_t>(y)];
        QRgb* line = lines[static_cast<std::size_t>(y)];
        for (int x = 0; x < wide; ++x) {
            const Span c = across[static_cast<std::size_t>(x)];
            if (r.from == r.to || c.from == c.to) { line[x] = ground; continue; }
            std::uint8_t darkest = maps::kFree;
            for (std::int64_t row = r.from; row < r.to && darkest != maps::kOccupied; ++row)
                for (const std::uint8_t *at = states + row * columns + c.from, *end = states + row * columns + c.to; at < end; ++at)
                    if (kDarkness[*at] > kDarkness[darkest]) darkest = *at;
            line[x] = kShade[darkest];
        }
    }
    out.setDevicePixelRatio(ratio);
    return out;
}

void GridCanvas::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    if (!map_) return painter.fillRect(rect(), QColor(26, 28, 33));
    painter.drawImage(0, 0, cells());
    painter.setRenderHint(QPainter::Antialiasing);
    const auto spot = [&](const QPointF& p) { return place(p.y(), p.x()); };
    const auto box = [&](const QRectF& r) { return QRectF(spot({r.left(), r.bottom()}), spot({r.right(), r.top()})).normalized(); };
    const double size = map_->resolution(), reach = std::max(0.5, 12 * size) / size;  // where the origin of the map is, and its x and y
    const double c = std::cos(map_->origin()[2]), s = std::sin(map_->origin()[2]), dx = -map_->origin()[0], dy = -map_->origin()[1];
    const QPointF zero((c * dx + s * dy) / size, (-s * dx + c * dy) / size);
    std::vector<Stroke> all = {{zero, zero + QPointF(c, -s) * reach, kRed, 3}, {zero, zero + QPointF(s, c) * reach, kGreen, 3}};
    all.insert(all.end(), strokes.begin(), strokes.end());
    for (const auto& stroke : all) painter.setPen(QPen(stroke.colour, stroke.width, stroke.dashed ? Qt::DashLine : Qt::SolidLine)), painter.drawLine(spot(stroke.from), spot(stroke.to));
    painter.setBrush(Qt::NoBrush);
    if (frame) painter.setPen(QPen(kGold, 2, Qt::DashLine)), painter.drawRect(box(*frame));
    if (hover) painter.setPen(QPen(kGold, 1.5)), painter.drawRect(box(*hover));
    for (const auto& note : notes) {
        const QRectF text = painter.boundingRect(QRectF(0, 0, 1000, 100), 0, note.text).adjusted(-5, -2, 5, 2);
        const QRectF at(spot(note.at) - QPointF(text.width() / 2, text.height() + 8), text.size());
        painter.setPen(QPen(note.colour, 1)), painter.setBrush(QColor(21, 23, 30, 225));
        painter.drawRoundedRect(at, 4, 4);
        painter.setPen(QColor(242, 244, 248)), painter.drawText(at, Qt::AlignCenter, note.text);
    }
}

void GridCanvas::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton || (event->button() == Qt::LeftButton && (pans_ || space_))) {
        panning_ = event->position(), setCursor(Qt::ClosedHandCursor);
    } else if (event->button() == Qt::LeftButton) {
        holding_ = true;
        emit pressed(cell(event->position()), event->modifiers());
    }
}

void GridCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (panning_) {
        const QPointF by = event->position() - *panning_;
        panning_ = event->position(), centre_ += QPointF(-by.x() / scale_, by.y() / scale_);
        return update();
    }
    emit moved(cell(event->position()), holding_, event->modifiers());
}

void GridCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (panning_) panning_.reset(), setCursor(space_ || pans_ ? Qt::OpenHandCursor : Qt::CrossCursor);
    else if (event->button() == Qt::LeftButton && std::exchange(holding_, false)) emit released(cell(event->position()), event->modifiers());
}

void GridCanvas::wheelEvent(QWheelEvent* event) { zoom(std::pow(1.2, event->angleDelta().y() / 120.0), event->position()), event->accept(); }

void GridCanvas::keyPressEvent(QKeyEvent* event) {
    if (event->key() != Qt::Key_Space) return QWidget::keyPressEvent(event);
    if (!event->isAutoRepeat()) space_ = true, setCursor(Qt::OpenHandCursor);
}
void GridCanvas::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() != Qt::Key_Space) return QWidget::keyReleaseEvent(event);
    if (!event->isAutoRepeat()) space_ = false, setCursor(pans_ ? Qt::OpenHandCursor : Qt::CrossCursor);
}
void GridCanvas::leaveEvent(QEvent* event) {
    hover.reset(), update();
    QWidget::leaveEvent(event);
}

// ---- panel

GridPanel::GridPanel(QWidget* parent) : Sections(parent) {
    auto* form = section("paint_with", "paint_with", "#4a9cf5");
    for (auto& button : states) form->addRow(button = new QRadioButton(this));
    states[0]->setChecked(true);
    form = section("brush", "brush", "#4a9cf5");
    field(form, "brush_size", brush = whole(this, 1, 201, 1), "grid_brush_tip");
    form->addRow(text("brush_keys"));
    form = section("speckles", "speckles", "#ef5350");
    field(form, "island_size", speckle = whole(this, 1, 1'000'000, 4));
    clear_speckles = button(form, "clear_speckles", "button_speckles_clear", "danger", "speckles_tip");
    form = section("map_info", "map_info", "#4cc26a");
    field(form, "resolution_label", resolution = spin(this, 1e-4, 100, 0.05, 0.01, 4));
    field(form, "origin_x", origin_x = spin(this, -1e6, 1e6, 0, 0.1));
    field(form, "origin_y", origin_y = spin(this, -1e6, 1e6, 0, 0.1));
    field(form, "origin_yaw", origin_yaw = spin(this, -M_PI, M_PI, 0, 0.01, 4));
    apply = button(form, "apply", "button_apply");
    trim = button(form, "trim", "button_trim", "danger", "trim_tip");
    form = section("ruler", "ruler", "#ffd126", "ruler_tip_grid");
    form->addRow(measured = new QLabel(this));
    measured->setWordWrap(true), measured->setTextInteractionFlags(Qt::TextSelectableByMouse);
    add_measurements(form, measurements, ruler_remove);
    ruler_clear = button(form, "ruler_clear", "button_ruler_clear");
    auto* legend = text("grid_legend");
    legend->setWordWrap(true), legend->setStyleSheet("color: gray;");
    column_->addWidget(legend);
    column_->addStretch(1);
}

void GridPanel::set_texts(const Translator& tr) {
    Sections::set_texts(tr);
    const char* names[3] = {"state_occupied", "state_free", "state_unknown"};
    for (std::size_t k = 0; k < 3; ++k) states[k]->setText(QString("%1  (%2)").arg(tr(names[k])).arg(QChar("OFU"[k])));
    brush->setSuffix(tr("cells")), speckle->setSuffix(tr("cells"));
}

// ---- page

GridPage::GridPage(Host host, const Translator& tr, QWidget* parent) : Page(std::move(host), tr, parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(canvas_ = new GridCanvas(this));
    panel_ = new GridPanel(this);
    connect(canvas_, &GridCanvas::pressed, this, &GridPage::press);
    connect(canvas_, &GridCanvas::moved, this, &GridPage::move);
    connect(canvas_, &GridCanvas::released, this, &GridPage::release);
    connect(panel_->clear_speckles, &QPushButton::clicked, this, [this] {
        const auto [cells, groups] = map_->clear_speckles(static_cast<std::size_t>(panel_->speckle->value()));
        say(tr_("status_speckles", {{"n", grouped(cells)}, {"m", grouped(groups)}}), 10000), refresh();
    });
    connect(panel_->trim, &QPushButton::clicked, this, [this] {
        if (!map_->trim()) return say(tr_("status_trim_none"));
        say(tr_("status_trimmed", {{"w", grouped(map_->columns())}, {"h", grouped(map_->rows())}}));
        pen_end_.reset(), measured_.clear(), chosen_measure_.reset(), ruler_from_.reset();  // cells have other numbers now
        refresh(), fill_place(), canvas_->fit();
    });
    connect(panel_->apply, &QPushButton::clicked, this, [this] { map_->set_place(panel_->resolution->value(), {panel_->origin_x->value(), panel_->origin_y->value(), panel_->origin_yaw->value()}), refresh(); });
    connect(panel_->ruler_clear, &QPushButton::clicked, this, [this] { measured_.clear(), chosen_measure_.reset(), ruler_from_.reset(), draw_ruler(); });
    connect(panel_->measurements, &QListWidget::currentRowChanged, this, [this](int row) {
        chosen_measure_ = row >= 1 && static_cast<std::size_t>(row) <= measured_.size() ? std::optional<std::size_t>(static_cast<std::size_t>(row - 1)) : std::nullopt;
        draw_ruler();
    });
    connect(panel_->ruler_remove, &QPushButton::clicked, this, [this] {  // the chosen measurement goes, the one after it is chosen
        if (!chosen_measure_ || *chosen_measure_ >= measured_.size()) return;
        measured_.erase(measured_.begin() + static_cast<std::ptrdiff_t>(*chosen_measure_));
        chosen_measure_ = measured_.empty() ? std::nullopt : std::optional<std::size_t>(std::min(*chosen_measure_, measured_.size() - 1));
        draw_ruler();
    });
    set_texts();
}

void GridPage::set_texts() { panel_->set_texts(tr_), draw_ruler(); }

void GridPage::show_map(std::unique_ptr<GridMap> map) {
    map_ = std::move(map);
    canvas_->set_map(map_.get()), canvas_->fit();
    fill_place(), refresh();
    offer_recovery();
}

// ---- the safety copy: the map as it is, as YAML with PGM, in a folder of the cache named after its path

void GridPage::write_recovery() {
    if (host_.is_busy() || stroke_) return QTimer::singleShot(2000, this, &GridPage::write_recovery);  // as soon as that is done
    if (!map_ || path().isEmpty() || !map_->dirty()) return;
    try {
        const QString folder = recovery_folder_of(path());
        QDir().mkpath(folder);
        map_->write_copy((folder + "/map.yaml").toStdString());
        say(tr_("status_map_autosaved"), 3000);
    } catch (const std::exception& problem) {
        qWarning("no recovery copy: %s", problem.what());  // a full disk must not interrupt the work
    }
}

void GridPage::offer_recovery() {
    const QString folder = recovery_folder_of(path());
    if (folder.isEmpty() || !QFileInfo(folder + "/map.yaml").isFile()) return;
    if (!host_.ask("recover_map_title", tr_("recover_map_text"))) return remove_recovery();
    try {
        map_->take(*GridMap::load((folder + "/map.yaml").toStdString()));  // one step, which can be undone
    } catch (const std::exception& problem) {
        return host_.fail("recover_map_title", QString::fromUtf8(problem.what()));
    }
    pen_end_.reset(), measured_.clear(), chosen_measure_.reset(), ruler_from_.reset();  // cells may have other numbers now
    canvas_->fit(), fill_place(), refresh();
}

void GridPage::refresh() { draw_ruler(), canvas_->update(), host_.changed(); }

void GridPage::fill_place() {
    set_quietly(panel_->resolution, map_->resolution()), set_quietly(panel_->origin_x, map_->origin()[0]);
    set_quietly(panel_->origin_y, map_->origin()[1]), set_quietly(panel_->origin_yaw, map_->origin()[2]);
}

void GridPage::undo() {
    if (stroke_ || !map_->undo()) return;
    pen_end_.reset(), fill_place(), refresh();
}
void GridPage::redo() {
    if (stroke_ || !map_->redo()) return;
    pen_end_.reset(), fill_place(), refresh();
}

QString GridPage::summary() const {
    if (!map_) return {};
    const auto& counts = map_->counts();
    return tr_("grid_counts", {{"w", grouped(map_->columns())}, {"h", grouped(map_->rows())}, {"o", grouped(counts[maps::kOccupied])}, {"f", grouped(counts[maps::kFree])},
                               {"u", grouped(counts[maps::kUnknown])}, {"res", QString::number(map_->resolution(), 'g', 6)}});
}

bool GridPage::save() { return map_->path().empty() ? save_as() : save_to(path()); }

bool GridPage::save_as() {
    const QString wanted = QFileDialog::getSaveFileName(this, tr_("save_as"), map_->path().empty() ? host_.directory() + "/map.yaml" : path(), "ROS map, YAML + PGM (*.yaml);;ROS map, YAML + PNG (*.png);;PGM + YAML (*.pgm)");
    return !wanted.isEmpty() && save_to(wanted);
}

bool GridPage::save_to(const QString& wanted) {
    if (!map_ || wanted.isEmpty()) return false;
    QString note;
    if (!busy(tr_("saving", {{"name", QFileInfo(wanted).fileName()}}), [&](const Host::Report&) { note = host_.backup(wanted), map_->save(wanted.toStdString()); }, "save_failed")) return false;
    host_.remember(wanted);
    remove_recovery();  // it is on disk now
    say(tr_("status_saved", {{"path", wanted}}) + (note.isEmpty() ? QString() : "  ·  " + note), 10000);
    host_.changed();
    return true;
}

// ---- tools

std::vector<ToolInfo> GridPage::tools() const {
    return {{Tool::View, "tool_view", "tool_view", "H"}, {Tool::Pen, "tool_pen", "tool_pen", "B"}, {Tool::Line, "tool_line", "tool_line", "L"},
            {Tool::Rectangle, "tool_rectangle", "tool_rectangle", "R"}, {Tool::Fill, "tool_fill", "tool_fill", "G"}, {Tool::Measure, "tool_measure", "tool_measure", "I"}};
}

void GridPage::set_tool(Tool tool) {
    tool_ = tool;
    canvas_->hover.reset(), canvas_->set_view_tool(tool == Tool::View), canvas_->update();
    host_.changed();
}

std::vector<Extra> GridPage::extras() {
    std::vector<Extra> out;
    const char* names[3] = {"state_occupied", "state_free", "state_unknown"};
    for (std::size_t k = 0; k < 3; ++k) out.push_back({Extra::Menu::Edit, names[k], nullptr, QKeySequence(QString(QChar("OFU"[k]))), [this, k] { set_state(kStates[k]); }});
    out.push_back({Extra::Menu::Convert, "to_voxels", nullptr, {}, [this] {
                       bool chosen = host_.unattended();
                       const double height = chosen ? 1.0 : QInputDialog::getDouble(this, tr_("extrude_title"), tr_("wall_height"), 1.0, 1e-3, 1e4, 3, &chosen);
                       if (chosen) make_voxels(height);
                   }});
    return out;
}

void GridPage::look(const char*) { canvas_->fit(); }

void GridPage::escape() {
    if (ruler_from_) return ruler_from_.reset(), draw_ruler();
    set_tool(Tool::View);
}

std::uint8_t GridPage::state() const {
    for (std::size_t k = 0; k < 3; ++k)
        if (panel_->states[k]->isChecked()) return kStates[k];
    return maps::kOccupied;
}
void GridPage::set_state(std::uint8_t wanted) {
    for (std::size_t k = 0; k < 3; ++k)
        if (kStates[k] == wanted) panel_->states[k]->setChecked(true);
}

std::array<GridCell, 2> GridPage::shape(GridCell end, Qt::KeyboardModifiers modifiers) const {
    const bool shift = modifiers & Qt::ShiftModifier;
    if (tool_ == Tool::Line) return {*start_, shift ? maps::snap_angle(*start_, end) : end};
    return maps::shape_corners(*start_, end, shift, modifiers & Qt::AltModifier);
}

void GridPage::finish(const char* what, std::size_t changed) {
    if (changed) say(tr_("status_painted", {{"what", tr_(what)}, {"n", grouped(changed)}}));
    refresh();
}

void GridPage::press(GridCell cell, Qt::KeyboardModifiers modifiers) {
    if (!map_ || tool_ == Tool::View) return;
    const bool shift = modifiers & Qt::ShiftModifier;
    const int size = panel_->brush->value();
    if (tool_ == Tool::Measure) {
        if (!ruler_from_) {
            ruler_from_ = cell, say(tr_("ruler_second"), 0);
        } else {
            measured_.push_back({*ruler_from_, shift ? maps::snap_angle(*ruler_from_, cell) : cell}), ruler_from_.reset();
            chosen_measure_ = measured_.size() - 1;
            draw_ruler();
            say(panel_->measured->text().replace('\n', "  ·  "), 0);
        }
        return draw_ruler();
    }
    start_ = last_ = cell;
    if (tool_ == Tool::Fill) return finish("tool_fill", map_->flood(cell, state()));
    if (tool_ != Tool::Pen) return;
    stroke_ = std::make_unique<GridMap::Step>(*map_);
    stroke_changed_ = shift && pen_end_ ? map_->line(*pen_end_, cell, size, state()) : map_->stamp(cell, size, state());  // with Shift, straight from where the pen was last
    canvas_->update();
}

void GridPage::move(GridCell cell, bool held, Qt::KeyboardModifiers modifiers) {
    if (!map_ || tool_ == Tool::View) return;
    const int size = tool_ == Tool::Pen || tool_ == Tool::Line ? panel_->brush->value() : 1;
    canvas_->hover = QRectF(static_cast<double>(cell[1] - size / 2), static_cast<double>(cell[0] - size / 2), size, size);
    const auto at = map_->world(static_cast<double>(cell[0]), static_cast<double>(cell[1]));
    const char* names[3] = {"state_free", "state_occupied", "state_unknown"};
    const QString what = map_->holds(cell) ? tr_(names[map_->at(static_cast<std::size_t>(cell[0]), static_cast<std::size_t>(cell[1]))]) : QString("—");
    say(tr_.numbers("grid_hover", {{"x", at[0]}, {"y", at[1]}}).replace("{c}", QString::number(cell[1])).replace("{r}", QString::number(cell[0])).replace("{state}", what), 0);
    if (tool_ == Tool::Measure && ruler_from_) return draw_ruler(modifiers & Qt::ShiftModifier ? maps::snap_angle(*ruler_from_, cell) : cell);
    if (held && stroke_) {
        stroke_changed_ += map_->line(*last_, cell, panel_->brush->value(), state()), last_ = cell;
    } else if (held && start_ && tool_ == Tool::Line) {
        const auto [from, to] = shape(cell, modifiers);
        draw_ruler();  // the strokes kept, then the one being drawn
        canvas_->strokes.push_back({QPointF(static_cast<double>(from[1]) + 0.5, static_cast<double>(from[0]) + 0.5), QPointF(static_cast<double>(to[1]) + 0.5, static_cast<double>(to[0]) + 0.5), kGold, 2, true});
    } else if (held && start_ && tool_ == Tool::Rectangle) {
        const auto [a, b] = shape(cell, modifiers);
        const double left = static_cast<double>(std::min(a[1], b[1])), low = static_cast<double>(std::min(a[0], b[0]));
        canvas_->frame = QRectF(left, low, static_cast<double>(std::max(a[1], b[1])) + 1 - left, static_cast<double>(std::max(a[0], b[0])) + 1 - low);
    }
    canvas_->update();
}

void GridPage::release(GridCell cell, Qt::KeyboardModifiers modifiers) {
    if (!map_ || !start_) return;
    if (stroke_) {
        pen_end_ = last_, stroke_.reset();
        finish("tool_pen", stroke_changed_);
    } else if (tool_ == Tool::Line) {
        const auto [from, to] = shape(cell, modifiers);
        finish("tool_line", map_->line(from, to, panel_->brush->value(), state()));
    } else if (tool_ == Tool::Rectangle) {
        canvas_->frame.reset();
        const auto [a, b] = shape(cell, modifiers);
        finish("tool_rectangle", map_->rectangle(a, b, state()));
    }
    start_.reset();
}

void GridPage::draw_ruler(std::optional<GridCell> preview) {
    canvas_->strokes.clear(), canvas_->notes.clear();
    auto all = measured_;
    if (ruler_from_) all.push_back({*ruler_from_, preview.value_or(*ruler_from_)});
    {  // every measurement to choose from: all of them first
        const QSignalBlocker quiet(panel_->measurements);
        panel_->measurements->clear();
        if (!measured_.empty()) panel_->measurements->addItem(QString::fromUtf8("Σ"));
        if (chosen_measure_ && *chosen_measure_ >= measured_.size()) chosen_measure_.reset();
        panel_->measurements->setVisible(map_ && !measured_.empty());
        panel_->ruler_remove->setVisible(map_ && !measured_.empty()), panel_->ruler_remove->setEnabled(chosen_measure_.has_value());
    }
    if (!map_ || all.empty()) {
        panel_->measured->setText(tr_("ruler_hint"));
        return canvas_->update();
    }
    const auto middle = [](GridCell c) { return QPointF(static_cast<double>(c[1]) + 0.5, static_cast<double>(c[0]) + 0.5); };
    const auto numbers = [&](const Measured& m) {
        const auto a = map_->world(static_cast<double>(m.from[0]), static_cast<double>(m.from[1])), b = map_->world(static_cast<double>(m.to[0]), static_cast<double>(m.to[1]));
        const double dr = static_cast<double>(m.to[0] - m.from[0]), dc = static_cast<double>(m.to[1] - m.from[1]);
        return std::array<double, 6>{length(b[0] - a[0], b[1] - a[1]), length(dr, dc), b[0] - a[0], b[1] - a[1], dc, dr};
    };
    double sum = 0;
    for (const auto& m : all) {
        const auto n = numbers(m);
        sum += n[0];
        canvas_->strokes.push_back({middle(m.from), middle(m.to), kGold, 2.5});
        if (m.from != m.to || !ruler_from_) canvas_->notes.push_back({(middle(m.from) + middle(m.to)) / 2, tr_.numbers("ruler_short_grid", {{"d", n[0]}, {"px", n[1]}}), kGold});
    }
    {
        const QSignalBlocker quiet(panel_->measurements);
        for (std::size_t k = 0; k < measured_.size(); ++k) {
            const auto n = numbers(measured_[k]);
            panel_->measurements->addItem(QString("#%1   %2").arg(k + 1).arg(tr_.numbers("ruler_short_grid", {{"d", n[0]}, {"px", n[1]}})));
        }
        panel_->measurements->setCurrentRow(measured_.empty() ? -1 : chosen_measure_ ? static_cast<int>(*chosen_measure_) + 1 : 0);
    }
    if (ruler_from_ && !preview) {
        panel_->measured->setText(tr_("ruler_second"));
    } else if (!ruler_from_ && !chosen_measure_) {  // all of them: every length, and their sum
        QStringList rows;
        for (std::size_t k = 0; k < measured_.size(); ++k) rows << panel_->measurements->item(static_cast<int>(k) + 1)->text();
        rows << tr_.numbers("ruler_total", {{"d", sum}, {"n", static_cast<double>(measured_.size())}});
        panel_->measured->setText(rows.join("\n"));
    } else {
        const auto n = numbers(ruler_from_ ? all.back() : measured_[*chosen_measure_]);
        const auto whole = [](double v) { return (v >= 0 ? "+" : "") + QString::number(v, 'f', 0); };
        QString text = tr_.numbers("ruler_detail_grid", {{"d", n[0]}, {"px", n[1]}, {"dx", n[2]}, {"dy", n[3]}}).replace("{dc:+d}", whole(n[4])).replace("{dr:+d}", whole(n[5]));
        if (all.size() > 1) text += "\n" + tr_.numbers("ruler_total", {{"d", sum}, {"n", static_cast<double>(all.size())}});
        panel_->measured->setText(text);
    }
    canvas_->update();
}

bool GridPage::make_voxels(double height) {
    if (!map_) return false;
    std::unique_ptr<session::VoxelEditor> made;
    if (!busy(tr_("to_voxels").remove("…"), [&](const Host::Report&) { made = std::make_unique<session::VoxelEditor>(algo::grid_to_voxels(map_->copy(), height), map_->resolution()); }, "menu_convert")) return false;
    host_.show_voxels(std::move(made), nullptr);
    return true;
}

}  // namespace mapbarber::app
