// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The panel on the right: how things are shown, and what labeling needs. It only holds the controls; MainWindow
// connects them to the editor.
#pragma once

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <array>
#include <optional>
#include <vector>

#include "guides.hpp"
#include "i18n.hpp"
#include "mapbarber/labels/class_list.hpp"

namespace mapbarber::app {

// Spin and combo boxes for a scrolling panel: the wheel scrolls the panel unless the box was clicked first.
QDoubleSpinBox* spin(QWidget* parent, double low, double high, double value, double step, int decimals = 3);
QSpinBox* whole(QWidget* parent, int low, int high, int value);
QComboBox* choice(QWidget* parent);
QTreeWidget* list(QWidget* parent, int columns, int height);
void set_quietly(QDoubleSpinBox* box, double value);  // without telling anyone
void set_entries(QComboBox* box, const QStringList& texts);  // keeps what is chosen

// A scrolling column of titled sections whose texts follow the language.
class Sections : public QScrollArea {
public:
    explicit Sections(QWidget* parent);
    virtual void set_texts(const Translator& tr);

protected:
    QFormLayout* section(const char* title, const char* icon, const char* colour, const char* tip = nullptr);
    QPushButton* button(QFormLayout* form, const char* text, const char* icon, const char* role = nullptr, const char* tip = nullptr);
    QLabel* field(QFormLayout* form, const char* text, QWidget* widget, const char* tip = nullptr);
    QCheckBox* check(QFormLayout* form, const char* text, bool on, const char* tip = nullptr);
    QLabel* text(const char* key, const char* tip = nullptr);
    // Under the read-out of the ruler: every measurement to choose from (the first row: all of them), and a button
    // that removes the chosen one (measure_panel.MeasureOverlay: a tab a measurement, Σ, closing one).
    void add_measurements(QFormLayout* form, QListWidget*& list, QPushButton*& remove);
    // `fill`: voxels can be added; `outside`: there is a button that deletes all but the box.
    void add_box_section(GuideControls& c, bool fill, bool outside);
    void add_slice_sections(GuideControls& c);
    QVBoxLayout* column_;
    struct Text { QWidget* widget; const char *text, *tip; };
    std::vector<Text> texts_;
};

// A class as the class dialog gives it (label_tools.ask_class): its number (only a new one can choose it), name,
// colour, what it means in maps, whether it wins any voxel it touches and whether it changes shape as it moves.
// Unattended: what it has already, or the defaults of a new class.
struct ClassAnswer {
    std::uint16_t number = 1;
    QString name;
    QColor colour;
    labels::Role role = labels::Role::Obstacle;
    bool wins = false, soft = false;
};
std::optional<ClassAnswer> ask_class(QWidget* parent, const Translator& tr, const labels::ClassList& classes, std::uint16_t number, bool fresh, bool unattended);
void apply_class(labels::ClassList& classes, const ClassAnswer& answer);
QIcon swatch(const std::array<int, 3>& rgb);
// A push button in any colour (a class colour, say) instead of a role colour (widgets.tint).
void tint(QPushButton* button, const std::array<int, 3>& rgb);
// The heights between which a scene is looked at from above, and what cells without anything in them are.
struct Band {
    double low, high;
    bool empty_is_free;
};
std::optional<Band> ask_band(QWidget* parent, const Translator& tr, double low, double high, bool unattended);

class Panel : public Sections, public GuideControls {
public:
    explicit Panel(QWidget* parent = nullptr);
    void set_texts(const Translator& tr) override;
    // The starting values for a sequence of LiDAR frames, or for a single cloud.
    void set_defaults(bool sequence);
    void set_mode(bool labeling);                 // labeling, or editing the points themselves

    enum ClassColumn { kName, kPoints, kShown, kLocked };

    // view
    QComboBox* colour;
    QSpinBox* size;
    QCheckBox *shading, *show_boxes;
    // labels
    QTreeWidget* classes;
    QPushButton *class_add, *class_edit, *class_remove, *apply, *clear, *solo, *select_class, *load_labels, *labels_only, *export_labels;
    QComboBox *rule, *rule_class;
    QComboBox* presets;  // class lists: a preset, or one from a file
    QPushButton* classes_save;
    QProgressBar* progress;
    // smart pick
    QComboBox* smart;
    QDoubleSpinBox *reach, *gap, *flatness, *bend, *clearance;
    QCheckBox *stop_bends, *at_once;
    // boxes, by far the most used part after the classes
    QPushButton *boxes_class, *boxes_selection, *boxes_all, *refit, *delete_box, *select_in_box, *track, *track_back, *track_again,
        *select_strays, *select_left, *take_left, *boxes_export;
    QCheckBox* robust;
    QTreeWidget* boxes;
    std::array<QDoubleSpinBox*, 7> box_fields;
    QDoubleSpinBox *track_reach, *track_accept;
    // objects
    QCheckBox* own_object;
    QDoubleSpinBox* object_gap;
    QSpinBox* min_points;
    QPushButton *split, *merge, *unsplit;
    QTreeWidget* objects;
    // review
    QPushButton *next_area, *disagree, *islands, *fill, *accept, *reject;
    QSpinBox* island_size;
    QDoubleSpinBox* fill_radius;
    // from frame to frame
    QListWidget* frame_list;  // any frames to show: Ctrl and Shift choose several, a double click shows one
    QPushButton *frames_back, *frames_show, *frames_forward, *choose_poses, *no_poses;
    QLabel* pose_source;
    QComboBox* paint_frame;  // all frames shown (no data), or one frame (its index)
    QDoubleSpinBox* frame_radius;
    QPushButton *propagate, *conflicts;
    // editing points
    QPushButton *delete_selection, *clear_selection, *outliers, *sparse, *thin_out;
    QSpinBox *neighbours, *sparse_min;
    QDoubleSpinBox *ratio, *sparse_radius, *leaf;
    // ground
    QDoubleSpinBox *ground_cell, *ground_slope, *ground_height;
    QPushButton *ground_select, *ground_others;
    // ruler
    QLabel* measured;
    QListWidget* measurements;
    QPushButton* ruler_remove;
    QLabel* legend;
    QPushButton* ruler_clear;

private:
    void show_parts();
    void write_legend();
    const Translator* tr_ = nullptr;
    std::vector<QWidget*> sequence_only_, labeling_only_, editing_only_;
    bool sequence_ = false, labeling_ = true;
};

}  // namespace mapbarber::app
