// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "panel.hpp"

#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QSignalBlocker>
#include <QWheelEvent>

namespace mapbarber::app {

namespace {
template <typename Box>
class Calm : public Box {
public:
    using Box::Box;

protected:
    void wheelEvent(QWheelEvent* event) override { this->hasFocus() ? Box::wheelEvent(event) : event->ignore(); }
};
}  // namespace

QDoubleSpinBox* spin(QWidget* parent, double low, double high, double value, double step, int decimals) {
    auto* box = new Calm<QDoubleSpinBox>(parent);
    box->setDecimals(decimals), box->setRange(low, high), box->setSingleStep(step), box->setValue(value);
    box->setKeyboardTracking(false);
    box->setFocusPolicy(Qt::StrongFocus);
    return box;
}

QSpinBox* whole(QWidget* parent, int low, int high, int value) {
    auto* box = new Calm<QSpinBox>(parent);
    box->setRange(low, high), box->setValue(value), box->setFocusPolicy(Qt::StrongFocus);
    return box;
}

QComboBox* choice(QWidget* parent) {
    auto* box = new Calm<QComboBox>(parent);
    box->setFocusPolicy(Qt::StrongFocus);
    return box;
}

QTreeWidget* list(QWidget* parent, int columns, int height) {
    auto* tree = new QTreeWidget(parent);
    tree->setRootIsDecorated(false), tree->setUniformRowHeights(true), tree->setColumnCount(columns);
    tree->setMinimumHeight(height), tree->setMaximumHeight(height * 2);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < columns; ++c) tree->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    return tree;
}

namespace {
constexpr const char* kRed = "#ef5350";
constexpr const char* kGreen = "#4cc26a";
constexpr const char* kPink = "#ff4fc8";
constexpr const char* kAmber = "#f2b632";
constexpr const char* kViolet = "#9b7bf0";
constexpr const char* kTeal = "#35c2b0";
constexpr const char* kBlue = "#4a9cf5";
constexpr const char* kGold = "#ffd126";
}  // namespace

void set_quietly(QDoubleSpinBox* box, double value) {
    const QSignalBlocker quiet(box);
    box->setValue(value);
}

void set_entries(QComboBox* box, const QStringList& texts) {
    const QSignalBlocker quiet(box);
    const int kept = std::max(box->currentIndex(), 0);
    box->clear(), box->addItems(texts), box->setCurrentIndex(kept);
}

QIcon swatch(const std::array<int, 3>& rgb) {
    QPixmap map(14, 14);
    map.fill(QColor(rgb[0], rgb[1], rgb[2]));
    return map;
}

std::optional<ClassAnswer> ask_class(QWidget* parent, const Translator& tr, const labels::ClassList& classes, std::uint16_t number, bool fresh, bool unattended) {
    const labels::ClassInfo* info = fresh ? nullptr : classes.find(number);
    const auto rgb = fresh ? labels::shade(number) : classes.rgb(number);
    ClassAnswer out{number, fresh ? QString() : QString::fromStdString(classes.name(number)), QColor(rgb[0], rgb[1], rgb[2]),
                    info ? info->role : labels::Role::Obstacle, info && info->wins, info && info->soft};
    const auto named = [](ClassAnswer answer) {
        answer.name = answer.name.trimmed();
        if (answer.name.isEmpty()) answer.name = QString("class %1").arg(answer.number);
        return answer;
    };
    if (unattended) return named(out);
    QDialog dialog(parent);
    dialog.setWindowTitle(tr(fresh ? "class_add" : "class_edit"));
    auto* form = new QFormLayout(&dialog);
    auto* number_box = whole(&dialog, 1, 65535, number);
    number_box->setEnabled(fresh);
    auto* name_box = new QLineEdit(out.name, &dialog);
    auto* colour_button = new QPushButton(&dialog);
    const auto paint = [&] { colour_button->setIcon(swatch({out.colour.red(), out.colour.green(), out.colour.blue()})), colour_button->setIconSize(QSize(32, 16)); };
    QObject::connect(colour_button, &QPushButton::clicked, &dialog, [&] {
        if (const QColor other = QColorDialog::getColor(out.colour, &dialog, tr("class_colour")); other.isValid()) out.colour = other, paint();
    });
    paint();
    auto* role_box = choice(&dialog);
    for (const auto role : {labels::Role::Obstacle, labels::Role::Free, labels::Role::Ignore})
        role_box->addItem(tr(("role_" + std::string(labels::role_name(role))).c_str()), static_cast<int>(role));
    role_box->setCurrentIndex(static_cast<int>(out.role));
    role_box->setToolTip(tr("role_tip"));
    form->addRow(tr("class_number"), number_box);
    form->addRow(tr("class_name"), name_box);
    form->addRow(tr("class_colour"), colour_button);
    form->addRow(tr("class_role"), role_box);
    auto* wins = new QCheckBox(tr("class_wins"), &dialog);
    wins->setChecked(out.wins), wins->setToolTip(tr("class_wins_tip"));
    form->addRow(wins);
    auto* soft = new QCheckBox(tr("class_soft"), &dialog);
    soft->setChecked(out.soft), soft->setToolTip(tr("class_soft_tip"));
    form->addRow(soft);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    out.number = static_cast<std::uint16_t>(number_box->value());
    out.name = name_box->text();
    out.role = static_cast<labels::Role>(role_box->currentData().toInt());
    out.wins = wins->isChecked(), out.soft = soft->isChecked();
    return named(out);
}

std::optional<Band> ask_band(QWidget* parent, const Translator& tr, double low, double high, bool unattended) {
    if (unattended) return Band{low, high, false};
    QDialog dialog(parent);
    dialog.setWindowTitle(tr("band_title"));
    auto* form = new QFormLayout(&dialog);
    auto *from = spin(&dialog, -kFarthest, kFarthest, low, 0.1), *to = spin(&dialog, -kFarthest, kFarthest, high, 0.1);
    auto* free = new QCheckBox(tr("empty_as_free"), &dialog);
    form->addRow(tr("band_low"), from), form->addRow(tr("band_high"), to), form->addRow(free);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    return Band{std::min(from->value(), to->value()), std::max(from->value(), to->value()), free->isChecked()};
}

void apply_class(labels::ClassList& classes, const ClassAnswer& answer) {
    classes.set(answer.number, answer.name.toStdString(), std::vector<int>{answer.colour.red(), answer.colour.green(), answer.colour.blue()}, answer.role,
                answer.wins, answer.soft);
}

Sections::Sections(QWidget* parent) : QScrollArea(parent) {
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameShape(QFrame::NoFrame);
    auto* inside = new QWidget(this);
    column_ = new QVBoxLayout(inside);
    column_->setContentsMargins(8, 2, 8, 8), column_->setSpacing(4);
    setWidget(inside);
}

QLabel* Sections::text(const char* key, const char* tip) {
    auto* out = new QLabel(this);
    texts_.push_back({out, key, tip});
    return out;
}

QCheckBox* Sections::check(QFormLayout* form, const char* key, bool on, const char* tip) {
    auto* out = new QCheckBox(this);
    out->setChecked(on), texts_.push_back({out, key, tip});
    if (form) form->addRow(out);
    return out;
}

namespace {
void add_bounds(QWidget* parent, QFormLayout* form, std::array<QDoubleSpinBox*, 6>& fields, double low, double high) {
    for (std::size_t a = 0; a < 3; ++a) {
        auto* row = new QHBoxLayout();
        row->addWidget(fields[2 * a] = spin(parent, -kFarthest, kFarthest, low, 0.05)), row->addWidget(fields[2 * a + 1] = spin(parent, -kFarthest, kFarthest, high, 0.05));
        form->addRow(QString("%1 [m]").arg(QChar("xyz"[a])), row);
    }
}
}  // namespace

void Sections::add_box_section(GuideControls& c, bool fill, bool outside) {
    auto* form = section("box", "box", kAmber, "box_handles_tip");
    add_bounds(this, form, c.box, -0.2, 0.2);
    c.show_box = check(form, "show_box", false);
    c.box_from_selection = button(form, "box_from_selection", "button_box_fit");
    c.box_select = button(form, "box_select", "button_box_select", "select");
    c.box_delete = button(form, "box_delete", "button_box_erase_in", "danger");
    if (outside) c.box_outside = button(form, "box_delete_outside", "button_box_erase_out", "danger", "crop_tip");
    if (fill) c.box_fill = button(form, "box_fill", "button_box_fill", "add", "box_fill_tip");
}

void Sections::add_slice_sections(GuideControls& c) {
    auto* form = section("slice", "slice", kViolet, "slice_tip");
    c.sliced = check(form, "slice_enable", false);
    field(form, "slice_axis", c.axis = choice(this));
    c.axis->addItems({"X", "Y", "Z"}), c.axis->setCurrentIndex(2);
    field(form, "slice_position", c.position = spin(this, -kFarthest, kFarthest, 0, 0.05));
    field(form, "slice_keep", c.keep = choice(this));
    for (std::size_t k = 0; k < 2; ++k) form->addRow(c.tilt_labels[k] = new QLabel(this), c.tilt[k] = spin(this, -89, 89, 0, 1, 1));
    auto* row = new QHBoxLayout();
    row->addWidget(c.flip = button(nullptr, "slice_flip", "button_slice_flip"));
    row->addWidget(c.restore = button(nullptr, "slice_restore", "button_slice_restore"));
    form->addRow(row);
    form = section("visible_range", "visible_range", kTeal, "range_tip");
    add_bounds(this, form, c.range, -kFarthest, kFarthest);
    c.show_all = button(form, "show_all", "button_show_all");
}

Panel::Panel(QWidget* parent) : Sections(parent) {
    auto* form = section("display", "display", kTeal);
    field(form, "colour_by", colour = choice(this));
    field(form, "point_size", size = whole(this, 1, 20, 3));
    form->addRow(shading = new QCheckBox(this)), texts_.push_back({shading, "shading", "shading_tip"});
    shading->setChecked(true);
    const auto since = [this](int first, std::vector<QWidget*>& into) { for (int k = first; k < column_->count(); ++k) into.push_back(column_->itemAt(k)->widget()); };
    const int labels_from = column_->count();

    form = section("labels", "labels", kGreen);
    form->addRow(progress = new QProgressBar(this));
    progress->setTextVisible(true);
    form->addRow(classes = list(this, 4, 210));
    texts_.push_back({classes, nullptr, "class_list_tip"});
    auto* row = new QHBoxLayout();
    class_add = button(nullptr, "class_add", "role_add", "add");
    class_edit = button(nullptr, "class_edit", "button_class_edit");
    class_remove = button(nullptr, "class_remove", "button_class_remove", "danger", "class_remove_tip");
    for (auto* b : {class_add, class_edit, class_remove}) row->addWidget(b);
    form->addRow(row);
    row = new QHBoxLayout();
    row->addWidget(presets = choice(this), 1);
    row->addWidget(classes_save = button(nullptr, "classes_save", "button_list_save"));
    form->addRow(row);
    classes->header()->setSectionsClickable(true);  // the eye or the lock in the header: for every class at once
    row = new QHBoxLayout();
    row->addWidget(rule = choice(this), 1), row->addWidget(rule_class = choice(this), 1);
    auto* label = new QLabel(this);
    texts_.push_back({label, "rule", "rule_tip"});
    form->addRow(label, row);
    apply = button(form, "label_assign", "button_apply", "add", "label_assign_tip");
    apply->setMinimumHeight(32);
    row = new QHBoxLayout();
    row->addWidget(clear = button(nullptr, "label_clear", "button_tag_clear"));
    row->addWidget(solo = button(nullptr, "label_solo", "button_solo", nullptr, "label_solo_tip"));
    form->addRow(row);
    select_class = button(form, "label_select_class", "button_select_class", "select");
    load_labels = button(form, "labels_load", "button_labels_open", nullptr, "labels_load_tip");
    labels_only = button(form, "labels_only", "button_labels_save", nullptr, "labels_only_tip");
    export_labels = button(form, "label_export", "button_export", nullptr, "label_export_tip");

    form = section("boxes", "bbox", kAmber, "boxes_tip");
    form->addRow(show_boxes = new QCheckBox(this)), texts_.push_back({show_boxes, "boxes_show", nullptr});
    show_boxes->setChecked(true);
    boxes_class = button(form, "", "button_auto_box", "add", "boxes_class_tip");
    boxes_selection = button(form, "boxes_from_selection", "button_box_around_selection");
    boxes_all = button(form, "boxes_fit", "button_boxes_all", nullptr, "boxes_fit_tip");
    form->addRow(robust = new QCheckBox(this)), texts_.push_back({robust, "boxes_robust", "boxes_robust_tip"});
    robust->setChecked(true);
    form->addRow(boxes = list(this, 3, 120));
    auto* grid = new QGridLayout();
    for (std::size_t k = 0; k < 7; ++k) {
        box_fields[k] = k < 6 ? spin(this, k < 3 ? -1e7 : 1e-3, 1e7, 0, 0.05) : spin(this, -180, 180, 0, 1, 1);
        box_fields[k]->setMinimumWidth(64), box_fields[k]->setButtonSymbols(QAbstractSpinBox::NoButtons);
    }
    const char* titles[3] = {"boxes_centre", "boxes_size", "boxes_yaw"};
    for (int line = 0; line < 3; ++line) {
        auto* title = new QLabel(this);
        texts_.push_back({title, titles[line], nullptr});
        grid->addWidget(title, line, 0);
        for (int c = 0; c < (line < 2 ? 3 : 1); ++c) grid->addWidget(box_fields[static_cast<std::size_t>(3 * line + c)], line, c + 1);
    }
    form->addRow(grid);
    row = new QHBoxLayout();
    refit = button(nullptr, "boxes_refit", "button_refit", nullptr, "boxes_refit_tip");
    delete_box = button(nullptr, "boxes_delete", "button_box_delete", "danger");
    row->addWidget(refit), row->addWidget(delete_box);
    form->addRow(row);
    select_in_box = button(form, "boxes_select_points", "button_box_select", "select");
    track = button(form, "track", "button_track_forward", "add", "track_tip");
    track_back = button(form, "track_back", "button_track_backward", "add", "track_tip");
    track_again = button(form, "track_again", "button_retrack", nullptr, "track_again_tip");
    auto* reach_label = field(form, "track_reach", track_reach = spin(this, 0.1, 50, 1.5, 0.1), "track_reach_tip");
    auto* accept_label = field(form, "track_accept", track_accept = spin(this, 0, 1, 0.6, 0.05, 2), "track_accept_tip");
    sequence_only_ = {track, track_back, track_again, track_reach, track_accept, reach_label, accept_label};
    select_strays = button(form, "boxes_select_stray", "button_strays", "select", "boxes_stray_tip");
    select_left = button(form, "boxes_select_left", "button_leftovers", "select", "boxes_left_tip");
    take_left = button(form, "boxes_take_left", "button_absorb", "add", "boxes_left_tip");
    boxes_export = button(form, "boxes_export", "button_export_boxes");

    form = section("smart", "smart", kViolet, "smart_tip");
    field(form, "smart_mode", smart = choice(this));
    field(form, "smart_reach", reach = spin(this, 0.01, 1e5, 5, 0.5));
    field(form, "smart_gap", gap = spin(this, 0.001, 1e5, 0.1, 0.01));
    field(form, "smart_clearance", clearance = spin(this, 0, 10, 0.15, 0.05), "smart_clearance_tip");
    form->addRow(stop_bends = new QCheckBox(this)), texts_.push_back({stop_bends, "smart_stop_bends", "smart_stop_bends_tip"});
    field(form, "smart_bend", bend = spin(this, 1, 90, 30, 1, 1));
    field(form, "smart_flatness", flatness = spin(this, 0.001, 1e5, 0.03, 0.005));
    form->addRow(at_once = new QCheckBox(this)), texts_.push_back({at_once, "smart_at_once", nullptr});

    form = section("instances", "instances", kAmber);
    form->addRow(own_object = new QCheckBox(this)), texts_.push_back({own_object, "instance_own", "instance_own_tip"});
    field(form, "instance_gap", object_gap = spin(this, 0.001, 1e5, 0.5, 0.05), "instance_gap_tip");
    field(form, "instance_min", min_points = whole(this, 1, 1'000'000, 20), "instance_min_tip");
    split = button(form, "instance_split", "button_split", nullptr, "instance_split_tip");
    merge = button(form, "instance_merge", "button_merge");
    unsplit = button(form, "instance_clear", "button_unsplit", nullptr, "instance_clear_tip");
    form->addRow(objects = list(this, 3, 120));
    objects->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    objects->header()->setSectionResizeMode(1, QHeaderView::Stretch);

    form = section("review", "review", kGold);
    next_area = button(form, "review_next", "button_next_area", "select", "review_next_tip");
    disagree = button(form, "review_disagree", "button_doubt", "select", "review_disagree_tip");
    field(form, "review_island_size", island_size = whole(this, 1, 1'000'000, 20));
    islands = button(form, "review_islands", "button_label_islands", "select", "review_islands_tip");
    field(form, "review_fill_radius", fill_radius = spin(this, 0.001, 1e5, 0.15, 0.01));
    fill = button(form, "review_fill", "button_fill_gaps", "add", "review_fill_tip");
    accept = button(form, "review_confirm", "button_accept_all", "add");
    reject = button(form, "review_reject", "button_reject_all", "danger");

    const int above = column_->count();
    form = section("frames", "frames", kBlue);
    form->addRow(frame_list = new QListWidget(this));
    frame_list->setSelectionMode(QAbstractItemView::ExtendedSelection), frame_list->setMaximumHeight(150);
    texts_.push_back({frame_list, nullptr, "frames_tip"});
    row = new QHBoxLayout();
    row->addWidget(frames_back = button(nullptr, "", "button_frames_show", nullptr, "frames_previous"));
    row->addWidget(frames_show = button(nullptr, "frames_show", "button_frames_show", "select", "frames_tip"), 1);
    row->addWidget(frames_forward = button(nullptr, "", "button_frames_show", nullptr, "frames_next"));
    frames_back->setIcon({}), frames_forward->setIcon({});
    frames_back->setText("◀"), frames_forward->setText("▶");
    form->addRow(row);
    field(form, "frames_paint", paint_frame = choice(this), "frames_paint_tip");
    form->addRow(pose_source = new QLabel(this));
    pose_source->setWordWrap(true);
    row = new QHBoxLayout();
    row->addWidget(choose_poses = button(nullptr, "frames_choose_poses", "button_poses", nullptr, "frames_poses_tip"));
    row->addWidget(no_poses = button(nullptr, "frames_no_poses", "button_poses_off", nullptr, "frames_no_poses_tip"));
    form->addRow(row);
    field(form, "frames_radius", frame_radius = spin(this, 0.001, 1e5, 0.10, 0.01));
    propagate = button(form, "frames_propagate", "button_propagate", "add", "frames_propagate_tip");
    conflicts = button(form, "frames_conflicts", "button_conflict", "select", "frames_conflicts_tip");
    for (int k = above; k < column_->count(); ++k) sequence_only_.push_back(column_->itemAt(k)->widget());

    since(labels_from, labeling_only_);
    const int editing_from = column_->count();
    form = section("rectangle", "rectangle", kPink);
    auto* pair = new QHBoxLayout();
    pair->addWidget(delete_selection = button(nullptr, "delete_selection", "role_danger", "danger"));
    pair->addWidget(clear_selection = button(nullptr, "clear_selection", "button_clear_selection"));
    form->addRow(pair);
    form = section("noise_filters", "noise_filters", kPink);
    field(form, "neighbours", neighbours = whole(this, 2, 200, 16));
    field(form, "std_ratio", ratio = spin(this, 0.1, 10, 2, 0.1, 2));
    outliers = button(form, "select_outliers", "button_outliers", "select", "outliers_tip");
    field(form, "search_radius", sparse_radius = spin(this, 0.001, 1e6, 0.1, 0.01));
    field(form, "min_neighbours", sparse_min = whole(this, 1, 1000, 4));
    sparse = button(form, "select_sparse", "button_sparse", "select", "sparse_tip");
    form = section("downsample", "downsample", kRed);
    field(form, "cell_size", leaf = spin(this, 0.001, 1e6, 0.05, 0.01));
    thin_out = button(form, "thin_out", "button_thin_out", "danger", "thin_tip");
    since(editing_from, editing_only_);

    form = section("ground", "ground", kGreen, "ground_tip");
    field(form, "ground_cell", ground_cell = spin(this, 0.05, 100, 0.5, 0.1));
    field(form, "ground_slope", ground_slope = spin(this, 1, 60, 15, 1, 1));
    field(form, "ground_height", ground_height = spin(this, 0.01, 10, 0.15, 0.01));
    ground_select = button(form, "ground_select", "button_ground_select", "select");
    ground_others = button(form, "ground_others", "button_ground_others", "select");
    add_box_section(*this, false, true);
    editing_only_.push_back(box_delete), editing_only_.push_back(box_outside);

    form = section("ruler", "ruler", kGold, "ruler_tip");
    form->addRow(measured = new QLabel(this));
    measured->setWordWrap(true), measured->setTextInteractionFlags(Qt::TextSelectableByMouse);
    add_measurements(form, measurements, ruler_remove);
    ruler_clear = button(form, "ruler_clear", "button_ruler_clear");
    add_slice_sections(*this);
    column_->addStretch(1);
    column_->addWidget(legend = new QLabel(this));  // what the colours mean, at the foot of the panel
    legend->setWordWrap(true), legend->setStyleSheet("color: gray;");
}

QFormLayout* Sections::section(const char* title, const char* icon, const char* colour_name, const char* tip) {
    auto* header = new QWidget(this);
    auto* row = new QHBoxLayout(header);
    row->setContentsMargins(2, 10, 0, 0), row->setSpacing(7);
    auto* badge = new QLabel(header);
    badge->setPixmap(QIcon(QString(":/icons/%1.png").arg(icon)).pixmap(20, 20));
    auto* text = new QLabel(header);
    text->setStyleSheet("font-weight: 700;");
    row->addWidget(badge), row->addWidget(text), row->addStretch(1);
    auto* frame = new QFrame(this);
    frame->setObjectName("section");
    frame->setStyleSheet(QString("QFrame#section { border: 1px solid rgba(128, 128, 128, 0.35); border-left: 4px solid %1; border-radius: 6px; "
                                 "background-color: rgba(128, 128, 128, 0.07); }").arg(colour_name));
    auto* form = new QFormLayout(frame);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    column_->addWidget(header), column_->addWidget(frame);
    texts_.push_back({text, title, tip});
    return form;
}

void tint(QPushButton* button, const std::array<int, 3>& rgb) {
    const QColor c(rgb[0], rgb[1], rgb[2]);
    button->setStyleSheet(QString("QPushButton { border: 1px solid %1; border-radius: 4px; padding: 4px 8px; background-color: rgba(%2, %3, %4, 0.16); }"
                                  "QPushButton:hover { background-color: rgba(%2, %3, %4, 0.32); } QPushButton:pressed { background-color: rgba(%2, %3, %4, 0.5); }"
                                  "QPushButton:disabled { color: #80868f; border-color: #555a64; background-color: transparent; }")
                              .arg(c.name()).arg(c.red()).arg(c.green()).arg(c.blue()));
}

QPushButton* Sections::button(QFormLayout* form, const char* text, const char* icon, const char* role, const char* tip) {
    auto* out = new QPushButton(this);
    out->setIcon(QIcon(QString(":/icons/%1.png").arg(icon)));
    if (role) {
        const QColor c(std::string_view(role) == "danger" ? kRed : std::string_view(role) == "add" ? kGreen : kPink);
        tint(out, {c.red(), c.green(), c.blue()});
    }
    out->setFocusPolicy(Qt::NoFocus);  // Enter labels the selection, whatever was clicked last
    if (form) form->addRow(out);
    texts_.push_back({out, text, tip});
    return out;
}

void Sections::add_measurements(QFormLayout* form, QListWidget*& list, QPushButton*& remove) {
    form->addRow(list = new QListWidget(this));
    list->setMaximumHeight(96), list->setVisible(false);
    remove = button(form, "ruler_remove", "button_ruler_clear");
    remove->setVisible(false);
}

QLabel* Sections::field(QFormLayout* form, const char* text, QWidget* widget, const char* tip) {
    auto* label = new QLabel(this);
    texts_.push_back({label, text, tip});
    if (tip) texts_.push_back({widget, nullptr, tip});
    form->addRow(label, widget);
    return label;
}

void Sections::set_texts(const Translator& tr) {
    for (const auto& [widget, text, tip] : texts_) {
        if (text && *text) {
            if (auto* label = qobject_cast<QLabel*>(widget)) label->setText(tr(text));
            else if (auto* one = qobject_cast<QAbstractButton*>(widget)) one->setText(tr(text));
        }
        if (tip) widget->setToolTip(tr(tip));
    }
}

void Panel::set_texts(const Translator& tr) {
    Sections::set_texts(tr);
    tr_ = &tr, write_legend();
    classes->setHeaderLabels({tr("class_name"), tr("class_points"), QString(), QString()});
    classes->headerItem()->setIcon(kShown, QIcon(":/icons/display.png"));  // an eye and a lock, drawn: emoji need a font not every computer has
    classes->headerItem()->setIcon(kLocked, QIcon(":/icons/lock.png"));
    for (const int column : {kShown, kLocked}) classes->headerItem()->setToolTip(column, tr("class_all_tip"));
    const QSignalBlocker quiet(presets);
    presets->clear();
    presets->addItem(tr("classes_preset"), QString());
    for (const char* name : {"indoor", "semantickitti", "las", "blank"}) presets->addItem(tr(("preset_" + std::string(name)).c_str()), QString(name));
    presets->addItem(tr("classes_load"), QString("file"));
    boxes->setHeaderLabels({tr("class_name"), tr("instance_number"), tr("boxes_size_short")});
    objects->setHeaderLabels({tr("instance_number"), tr("class_name"), tr("class_points")});
    set_entries(rule, {tr("rule_unlabeled"), tr("rule_all"), tr("rule_only")});
    set_entries(smart, {tr("smart_object"), tr("smart_plane"), tr("smart_surface")});
}

void Panel::set_defaults(bool sequence) {  // cloud_editor.set_document
    gap->setValue(sequence ? 0.3 : 0.1), object_gap->setValue(sequence ? 0.5 : 0.2), stop_bends->setChecked(!sequence);
    sequence_ = sequence, show_parts();
}

void Panel::set_mode(bool labeling) { labeling_ = labeling, show_parts(), write_legend(); }

void Panel::write_legend() {
    if (tr_) legend->setText((*tr_)("cloud_legend") + (labeling_ ? "\n" + (*tr_)("label_legend") : QString()));
}

void Panel::show_parts() {
    const auto among = [](const std::vector<QWidget*>& some, QWidget* one) { return std::find(some.begin(), some.end(), one) != some.end(); };
    for (const auto* some : {&sequence_only_, &labeling_only_, &editing_only_})
        for (auto* widget : *some)
            widget->setVisible((sequence_ || !among(sequence_only_, widget)) && (labeling_ || !among(labeling_only_, widget)) && (!labeling_ || !among(editing_only_, widget)));
}

}  // namespace mapbarber::app
