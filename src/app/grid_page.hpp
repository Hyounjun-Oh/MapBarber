// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The tab for 2D occupancy grids (grid_editor.py): the map seen from above, painted with pen, line, rectangle and fill.
#pragma once

#include <QPainter>
#include <QRadioButton>

#include "mapbarber/maps/grid_map.hpp"
#include "page.hpp"
#include "panel.hpp"

namespace mapbarber::app {

// Shows a map and says which cell the mouse is at. Zoomed out, a pixel shows the darkest of the cells under it, so that
// thin walls never vanish.
class GridCanvas : public QWidget {
    Q_OBJECT
public:
    explicit GridCanvas(QWidget* parent);
    void set_map(const maps::GridMap* map) { map_ = map, update(); }
    void set_view_tool(bool on) { pans_ = on, setCursor(on ? Qt::OpenHandCursor : Qt::CrossCursor); }
    void fit();
    void zoom(double factor, std::optional<QPointF> at = {});
    QPointF place(double row, double column) const;    // on screen, of a spot counted in cells
    maps::GridCell cell(const QPointF& at) const;
    double scale() const noexcept { return scale_; }   // pixels a cell

    struct Stroke {  // drawn over the map; cells as (column, row), corners of cells being whole numbers
        QPointF from, to;
        QColor colour;
        double width = 2;
        bool dashed = false;
    };
    struct Note {
        QPointF at;
        QString text;
        QColor colour;
    };
    std::vector<Stroke> strokes;
    std::vector<Note> notes;
    std::optional<QRectF> frame, hover;                // a rectangle being drawn, and the cells under the brush
    QImage picture() { return grab().toImage(); }

signals:
    void pressed(maps::GridCell cell, Qt::KeyboardModifiers modifiers);
    void moved(maps::GridCell cell, bool held, Qt::KeyboardModifiers modifiers);
    void released(maps::GridCell cell, Qt::KeyboardModifiers modifiers);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QImage cells() const;
    const maps::GridMap* map_ = nullptr;
    double scale_ = 4;
    QPointF centre_;                                   // column, row in the middle of the view
    std::optional<QPointF> panning_;
    bool pans_ = true, space_ = false, holding_ = false;
};

class GridPanel : public Sections {
public:
    explicit GridPanel(QWidget* parent = nullptr);
    void set_texts(const Translator& tr) override;
    std::array<QRadioButton*, 3> states;               // occupied, free, unknown
    QSpinBox *brush, *speckle;
    QPushButton *clear_speckles, *apply, *trim, *ruler_clear;
    QDoubleSpinBox *resolution, *origin_x, *origin_y, *origin_yaw;
    QLabel* measured;
    QListWidget* measurements;
    QPushButton* ruler_remove;
};

class GridPage : public Page {
    Q_OBJECT
public:
    GridPage(Host host, const Translator& tr, QWidget* parent);
    void show_map(std::unique_ptr<maps::GridMap> map);  // once, right after making the page
    maps::GridMap* map() noexcept { return map_.get(); }
    GridCanvas& canvas() noexcept { return *canvas_; }
    GridPanel& panel() noexcept { return *panel_; }

    QWidget& side() override { return *panel_; }
    const char* kind() const override { return "kind_grid"; }
    QString path() const override { return map_ ? QString::fromStdString(map_->path().string()) : QString(); }
    QString title() const override { return map_ && !map_->path().empty() ? QString::fromStdString(map_->path().filename().string()) : tr_("untitled"); }
    bool dirty() const override { return map_ && map_->dirty(); }
    bool can_undo() const override { return map_ && map_->can_undo(); }
    bool can_redo() const override { return map_ && map_->can_redo(); }
    QString summary() const override;
    void set_texts() override;
    void hold(bool on) override { canvas_->setUpdatesEnabled(!on); }
    bool save() override;
    void write_recovery() override;               // a copy of the unsaved map, every minute
    void remove_recovery() override { remove_recovery_folder(recovery_folder_of(path())); }
    void offer_recovery();                        // of a copy a crash left behind
    bool save_as() override;
    bool save_to(const QString& path);
    void undo() override;
    void redo() override;
    std::vector<ToolInfo> tools() const override;
    Tool tool() const override { return tool_; }
    void set_tool(Tool tool) override;
    std::vector<Extra> extras() override;
    void escape() override;
    void adjust(int step) override { panel_->brush->stepBy(step); }
    void look(const char* view) override;
    bool flat() const override { return true; }
    void zoom(double factor) override { canvas_->zoom(factor); }
    QImage picture() override { return canvas_->picture(); }
    const char* controls() const override { return "controls_grid"; }
    bool make_voxels(double height);                   // walls on the occupied cells, in a tab of its own
    void set_state(std::uint8_t state);

private:
    struct Measured {
        maps::GridCell from, to;
    };
    std::uint8_t state() const;
    void press(maps::GridCell cell, Qt::KeyboardModifiers modifiers);
    void move(maps::GridCell cell, bool held, Qt::KeyboardModifiers modifiers);
    void release(maps::GridCell cell, Qt::KeyboardModifiers modifiers);
    std::array<maps::GridCell, 2> shape(maps::GridCell end, Qt::KeyboardModifiers modifiers) const;
    void finish(const char* what, std::size_t changed);
    void draw_ruler(std::optional<maps::GridCell> preview = {});
    void refresh();                                    // after the map changed
    void fill_place();

    GridCanvas* canvas_;
    GridPanel* panel_;
    std::unique_ptr<maps::GridMap> map_;
    Tool tool_ = Tool::View;
    std::unique_ptr<maps::GridMap::Step> stroke_;
    std::size_t stroke_changed_ = 0;
    std::optional<maps::GridCell> start_, last_, pen_end_, ruler_from_;
    std::vector<Measured> measured_;
    std::optional<std::size_t> chosen_measure_;  // the measurement written out; none: all of them
};

}  // namespace mapbarber::app
