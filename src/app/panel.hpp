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
    // `fill`: voxels can be added; `outside`: there is a button that deletes all but the box.
    void add_box_section(GuideControls& c, bool fill, bool outside);
    void add_slice_sections(GuideControls& c);
    QVBoxLayout* column_;
    struct Text { QWidget* widget; const char *text, *tip; };
    std::vector<Text> texts_;
};

// Name and colour of a class, asked for in two dialogs; unattended, what it has already.
struct ClassAnswer {
    QString name;
    QColor colour;
};
std::optional<ClassAnswer> ask_class(QWidget* parent, const Translator& tr, const labels::ClassList& classes, std::uint16_t number, bool fresh, bool unattended);
void apply_class(labels::ClassList& classes, std::uint16_t number, const ClassAnswer& answer);
QIcon swatch(const std::array<int, 3>& rgb);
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
    QPushButton *class_add, *class_edit, *class_remove, *apply, *clear, *select_class, *load_labels, *export_labels;
    QComboBox *rule, *rule_class;
    QProgressBar* progress;
    // smart pick
    QComboBox* smart;
    QDoubleSpinBox *reach, *gap, *flatness, *bend, *clearance;
    QCheckBox *stop_bends, *at_once;
    // boxes, by far the most used part after the classes
    QPushButton *boxes_class, *boxes_selection, *boxes_all, *refit, *delete_box, *select_in_box, *track, *track_back, *track_again,
        *select_strays, *select_left, *take_left;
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
    QPushButton* ruler_clear;

private:
    void show_parts();
    std::vector<QWidget*> sequence_only_, labeling_only_, editing_only_;
    bool sequence_ = false, labeling_ = true;
};

}  // namespace mapbarber::app
