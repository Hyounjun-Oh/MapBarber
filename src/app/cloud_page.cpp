// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "cloud_page.hpp"
#include <nlohmann/json.hpp>

#include <Eigen/Dense>

#include <QApplication>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QThread>
#include <QVBoxLayout>
#include <cmath>

#include "mapbarber/datasets/open.hpp"
#include "mapbarber/labels/boxes.hpp"
#include "mapbarber/labels/box_io.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/maps/grid_map.hpp"

namespace mapbarber::app {

using session::Rule;
using session::Select;
using Report = Host::Report;

namespace {
QString number(std::size_t value) { return QString::number(static_cast<qulonglong>(value)); }
}  // namespace

CloudPage::CloudPage(Host host, const Translator& tr, QWidget* parent) : Page(std::move(host), tr, parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0), column->setSpacing(0);
    viewport_ = new Viewport(this);
    timeline_ = new TimelineBar(this);
    column->addWidget(viewport_, 1), column->addWidget(timeline_);
    bar_ = new QFrame(viewport_);  // what a label would be now, always in sight (timeline.LabelBar)
    bar_->setObjectName("labelbar");
    bar_->setStyleSheet("QFrame#labelbar { background-color: rgba(21, 23, 30, 225); border: 1px solid #4cc26a; border-radius: 8px; } QLabel { color: #f2f4f8; }");
    {
        auto* line = new QHBoxLayout(bar_);
        line->setContentsMargins(8, 5, 6, 5), line->setSpacing(8);
        line->addWidget(active_ = new QLabel(bar_));
        line->addWidget(protect_ = new QPushButton(bar_));
        protect_->setCheckable(true), protect_->setCursor(Qt::PointingHandCursor), protect_->setFocusPolicy(Qt::NoFocus);
        connect(protect_, &QPushButton::clicked, this, [this](bool on) {  // label_tools._protect_from_bar
            if (!editor_) return;
            panel_->rule->setCurrentIndex(on ? 0 : 1);
            say(tr_(on ? "rule_unlabeled" : "rule_all"), 4000);
        });
    }
    bar_->move(12, 12);
    panel_ = new Panel(this);
    ruler_ = std::make_unique<Ruler>(*viewport_, *panel_->measured, *panel_->measurements, *panel_->ruler_remove, tr_);
    auto* brush = new QWidget(this);  // in the toolbar, where it is at hand
    auto* row = new QHBoxLayout(brush);
    row->setContentsMargins(6, 0, 0, 0);
    row->addWidget(radius_text_ = new QLabel(brush));
    row->addWidget(radius_ = new QDoubleSpinBox(brush));
    radius_->setDecimals(3), radius_->setRange(0.001, 1000), radius_->setSingleStep(0.05), radius_->setValue(0.10), radius_->setToolTip("[  ]");
    row->addWidget(front_only_ = new QCheckBox(brush));
    front_only_->setChecked(true), front_only_->setFocusPolicy(Qt::NoFocus);
    row->addWidget(tolerance_ = new QDoubleSpinBox(brush));  // how far behind the nearest point "front only" still takes
    tolerance_->setDecimals(2), tolerance_->setRange(0, 1e5), tolerance_->setSingleStep(0.01), tolerance_->setValue(0.10), tolerance_->setSuffix(" m");
    connect(front_only_, &QCheckBox::toggled, tolerance_, &QWidget::setEnabled);
    brush_count_.setSingleShot(true), brush_count_.setInterval(90);
    connect(&brush_count_, &QTimer::timeout, this, [this] {
        if (!editor_ || !hover_) return;
        const auto inside = session::count(editor_->within(*hover_, radius_->value()));
        say(hover_text_ + "   ·   " + tr_.numbers("status_brush", {{"n", static_cast<double>(inside)}, {"d", (*hover_ - viewport_->camera().eye()).norm()}}), 0);
    });
    brush_ = new QWidgetAction(this), brush_->setDefaultWidget(brush);
    connect(radius_, &QDoubleSpinBox::valueChanged, this, [this] { show_active(); });
    connect(&timeline_->slider(), &FrameRange::range_chosen, this, &CloudPage::show_range);
    connect(timeline_, &TimelineBar::stepped, this, &CloudPage::step);
    connect(timeline_, &TimelineBar::anchor_changed, this, &CloudPage::anchor_changed);
    connect(viewport_, &Viewport::drew, this, [this] { host_.drew(); });
    connect(viewport_, &Viewport::failed, this, [this](const QString& why) { host_.fail("open_failed", why); }, Qt::QueuedConnection);
    connect(viewport_, &Viewport::clicked, this, &CloudPage::click);
    connect(viewport_, &Viewport::painted, this, &CloudPage::brush);
    connect(viewport_, &Viewport::stroke_began, this, [this] { if (editor_) stroke_ = std::make_unique<session::LabelEditor::Step>(*editor_); });
    connect(viewport_, &Viewport::stroke_ended, this, [this] { stroke_.reset(), sync(); });
    connect(viewport_, &Viewport::right_clicked, this, [this](const QPointF& at) {
        if (!editor_ || !editor_->selected() || viewport_->tool() == Tool::View) return;
        if (const auto point = viewport_->point_at(at)) {
            const std::size_t gone = editor_->select(editor_->within(*point, radius_->value()), Select::Remove);
            say(tr_("status_deselected", {{"n", number(gone)}})), sync();
        }
    });
    connect(viewport_, &Viewport::rectangle, this, [this](const QPointF& a, const QPointF& b, bool take_back) {
        if (!editor_) return;
        const auto found = editor_->in_rectangle(viewport_->camera(), viewport_->width(), viewport_->height(), {a.x(), a.y()}, {b.x(), b.y()}, front_only_->isChecked(), tolerance_->value());
        editor_->select(found, take_back ? Select::Remove : Select::Add), selection_chosen();
        say(tr_("status_rectangle", {{"n", number(session::count(found))}, {"t", number(editor_->selected())}})), sync();
    });
    connect(viewport_, &Viewport::hovered, this, [this](bool over, const Eigen::Vector3d& world) {  // cloud_editor._hover
        const Tool tool = viewport_->tool();
        if (!editor_ || !over || tool == Tool::View) return hover_.reset(), brush_count_.stop();
        if (tool == Tool::Measure) return say(ruler_->hover(world, QApplication::keyboardModifiers()), 0);
        hover_text_ = tr_.numbers("status_hover", {{"x", world.x()}, {"y", world.y()}, {"z", world.z()}});
        say(hover_text_, 0);
        if (tool == Tool::Smart) return hover_.reset(), brush_count_.stop();
        hover_ = world, brush_count_.start();
    });
    guides_ = new Guides(*viewport_, *panel_, tr_, {[this] { return editor_ != nullptr; }, [this] { return viewport_->bounds(); },
                                                    [this](const session::Clip& clip) {
                                                        editor_->set_clip(clip);
                                                        Look look = viewport_->look();
                                                        look.clip = clip, viewport_->set_look(look);
                                                        std::size_t shown = 0, all = 0;
                                                        for (const auto index : editor_->shown()) {
                                                            const auto& frame = document_->frame(index);
                                                            for (std::size_t p = 0; p < frame.size(); ++p) all += !frame.gone(p), shown += !frame.gone(p) && (clip.everything() || clip.keeps(frame.world(p)));
                                                        }
                                                        hidden_points_ = all - shown;
                                                        return sync(), host_.drew(), hidden_points_;
                                                    }, [this](const QString& text, int milliseconds) { say(text, milliseconds); }}, this);
    connect(&statistics_, &QTimer::timeout, this, &CloudPage::refresh_statistics);
    statistics_.setSingleShot(true), statistics_.setInterval(120);
    set_texts();
    connect_panel();
}

CloudPage::~CloudPage() { stroke_.reset(); }

void CloudPage::set_texts() {
    radius_text_->setText(tr_("brush_radius"));
    radius_->setToolTip(tr_("cloud_brush_tip") + "  [  ]");
    front_only_->setText(tr_("front_only")), front_only_->setToolTip(tr_("rectangle"));
    tolerance_->setToolTip(tr_("depth_tolerance"));
    panel_->objects->setToolTip(tr_("instance_list_tip"));
    panel_->set_texts(tr_), guides_->set_texts(), timeline_->set_texts(tr_), ruler_->draw();
    if (!document_) return;
    fill_colours(), fill_classes(), fill_boxes(), fill_paint_frames(), show_active(), sync();
    if (!document_->sequence() || editor_->shown().empty()) return;
    QStringList names;
    for (std::size_t i = 0; i < document_->size(); ++i) names << QString::fromStdString(document_->name(i));
    timeline_->show_range(tr_, names, static_cast<int>(editor_->shown().front()), static_cast<int>(editor_->shown().back()));
}

void CloudPage::show_document(std::unique_ptr<session::Document> opened) {
    document_ = std::move(opened);
    accepted_losses_.clear();
    editor_ = std::make_unique<session::LabelEditor>(*document_);
    panel_->set_defaults(document_->sequence() != nullptr);
    editor_->labeling = document_->sequence() || document_->labeled(0);  // a bare cloud opens for editing its points
    panel_->set_mode(editor_->labeling), edit_tool_ = Tool::View, hidden_points_ = 0;
    {
        Look look = viewport_->look();
        look.clip = {}, viewport_->set_look(look);
    }
    guides_->reset(0.01);
    auto_boxes_ = std::make_unique<labels::AutoBoxes>(*editor_, track_settings());
    {
        const QSignalBlocker quiet(panel_->rule);
        panel_->rule->setCurrentIndex(0), panel_->rule_class->setEnabled(false);
    }
    const auto numbers = document_->classes().numbers();
    active_class_ = numbers.empty() ? std::uint16_t{1} : numbers.front();
    timeline_->setVisible(document_->sequence() != nullptr);
    fill_colours();
    show_range(0, 0);
    look("iso");
    if (document_->sequence() || document_->labeled(0)) set_colour(Colour::Class);
    set_tool(Tool::View), show_active();
    if (QDir(recovery_folder()).exists()) {
        if (ask("recover_title", tr_("recover_text"))) {
            if (busy(tr_("recover_title"), [&](const Report&) { editor_->restore_copy(recovery_folder().toStdString()); })) sync();
        } else {
            remove_recovery();
        }
    }
}

void CloudPage::connect_panel() {
    auto& p = *panel_;
    connect(p.colour, &QComboBox::currentIndexChanged, this, [this] { apply_look(); });
    connect(p.size, &QSpinBox::valueChanged, this, [this] { apply_look(); });
    connect(p.shading, &QCheckBox::toggled, this, [this] { apply_look(); });
    connect(p.show_boxes, &QCheckBox::toggled, this, [this] { draw_boxes(); });
    const auto on = [this](QPushButton* button, auto work) { connect(button, &QPushButton::clicked, this, [this, work] { if (editor_) work(), sync(); }); };

    connect(p.classes, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (!editor_ || (column != Panel::kShown && column != Panel::kLocked)) return;
        const auto number = static_cast<std::uint16_t>(item->data(0, Qt::UserRole).toInt());
        const bool checked = item->checkState(column) == Qt::Checked;
        auto& set = column == Panel::kShown ? editor_->hidden : editor_->locked;
        if (checked == (column == Panel::kLocked)) set.insert(number);
        else set.erase(number);
        viewport_->set_classes(document_->classes(), editor_->hidden), draw_boxes();
    });
    connect(p.classes, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item && item->data(0, Qt::UserRole).toInt()) set_active(static_cast<std::uint16_t>(item->data(0, Qt::UserRole).toInt()));
    });
    connect(p.classes, &QTreeWidget::itemDoubleClicked, this, [this] { edit_class(false); });
    on(p.class_add, [this] { edit_class(true); });
    on(p.class_edit, [this] { edit_class(false); });
    on(p.class_remove, [this] { remove_class(); });
    const auto rule = [this] {
        if (!editor_) return;
        editor_->rule = static_cast<Rule>(std::max(panel_->rule->currentIndex(), 0));
        editor_->rule_class = static_cast<std::uint16_t>(panel_->rule_class->currentData().toInt());
        panel_->rule_class->setEnabled(editor_->rule == Rule::Only);
        show_active();
    };
    connect(p.rule, &QComboBox::currentIndexChanged, this, rule);
    connect(p.rule_class, &QComboBox::currentIndexChanged, this, rule);
    on(p.apply, [this] { label_selection(active_class_); });
    on(p.clear, [this] { label_selection(labels::kUnlabeled); });
    on(p.select_class, [this] { editor_->select(editor_->with_class(active_class_), Select::Replace, true), selection_chosen(); });
    on(p.load_labels, [this] { choose_labels(); });
    on(p.export_labels, [this] { choose_export(); });
    on(p.solo, [this] { solo_class(); });
    const auto chosen_frames = [this] {
        std::vector<std::size_t> out;
        for (const auto* item : panel_->frame_list->selectedItems()) out.push_back(static_cast<std::size_t>(panel_->frame_list->row(item)));
        return out;
    };
    on(p.frames_show, [this, chosen_frames] { show_frames(chosen_frames()); });
    on(p.frames_back, [this] { step(-1, false); });
    on(p.frames_forward, [this] { step(1, false); });
    connect(p.frame_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) { if (editor_) show_frames({static_cast<std::size_t>(panel_->frame_list->row(item))}); });
    on(p.choose_poses, [this] { choose_poses(); });
    on(p.no_poses, [this] { no_poses(); });
    connect(p.classes->header(), &QHeaderView::sectionClicked, this, [this](int column) { if (editor_) all_classes(column), sync(); });
    connect(p.presets, &QComboBox::activated, this, [this](int index) { if (editor_) load_preset(index), sync(); });
    on(p.classes_save, [this] { save_classes(); });
    on(p.labels_only, [this] { save_labels_only(); });
    on(p.boxes_export, [this] { export_boxes(); });
    connect(p.paint_frame, &QComboBox::currentIndexChanged, this, [this] {
        if (!editor_) return;
        const QVariant chosen = panel_->paint_frame->currentData();
        editor_->paint_frame = chosen.isValid() ? std::optional<std::size_t>(chosen.toULongLong()) : std::nullopt;
    });

    on(p.boxes_class, [this] {
        session::Made made;
        const QString name = QString::fromStdString(document_->classes().name(active_class_));
        if (!busy(tr_("boxes_class", {{"name", name}}), [&](const Report&) { made = editor_->boxes_for_class(active_class_, box_options()); })) return;
        if (!made.boxes) return say(tr_("boxes_no_class", {{"name", name}}));
        said_boxes(tr_("status_class_boxes", {{"name", name}, {"n", number(made.boxes)}}), made);
    });
    on(p.boxes_all, [this] {
        session::Made made;
        if (!busy(tr_("boxes_fit"), [&](const Report&) { made = editor_->boxes_for_objects(box_options()); })) return;
        if (!made.boxes) return say(tr_("boxes_none"));
        said_boxes(tr_("status_boxes", {{"n", number(made.boxes)}}), made);
    });
    on(p.boxes_selection, [this] {
        if (const auto made = editor_->box_from_selection(box_options())) sync(), choose_box(made, false);
    });
    on(p.refit, [this] { if (active_box_ && editor_->refit(active_box_->first, active_box_->second, box_options())) say(tr_("status_corrected")); });
    on(p.delete_box, [this] { if (active_box_) editor_->delete_box(active_box_->first, active_box_->second), choose_box(std::nullopt, false); });
    on(p.select_in_box, [this] { if (active_box_) editor_->select(editor_->in_box(active_box_->first, active_box_->second), Select::Replace, true), selection_chosen(); });
    on(p.select_strays, [this] {
        review("boxes_select_stray", [this](const Report&) {
            auto_boxes_->set(track_settings());
            std::map<std::size_t, std::set<std::uint32_t>> all;  // two boxes of an object may both leave a point out
            for (const auto& [where, ids] : auto_boxes_->strays()) all[where.first].insert(ids.begin(), ids.end());
            session::Points out;
            for (const auto& [frame, ids] : all) out.push_back({frame, {ids.begin(), ids.end()}});
            return out;
        });
    });
    on(p.select_left, [this] {
        review("boxes_select_left", [this](const Report& report) { return auto_boxes_->set(track_settings()), auto_boxes_->leftovers(report); });
    });
    on(p.take_left, [this] {
        std::size_t taken = 0;
        if (!busy(tr_("boxes_take_left"), [&](const Report& report) { auto_boxes_->set(track_settings()), taken = auto_boxes_->take_leftovers(report); })) return;
        say(taken ? tr_("status_labeled", {{"what", tr_("boxes_take_left")}, {"n", grouped(taken)}}) : tr_("status_no_change", {{"what", tr_("boxes_take_left")}}), 10000);
    });
    for (auto* field : p.box_fields) connect(field, &QDoubleSpinBox::valueChanged, this, [this] { box_changed(); });
    connect(p.boxes, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item) choose_box(std::pair(static_cast<std::size_t>(item->data(0, Qt::UserRole).toULongLong()), static_cast<std::size_t>(item->data(1, Qt::UserRole).toULongLong())), true);
    });
    connect(p.track_accept, &QDoubleSpinBox::valueChanged, this, [this] { if (editor_) fill_boxes(); });
    on(p.track, [this] { track(1); });
    on(p.track_back, [this] { track(-1); });
    on(p.track_again, [this] { track_again(); });

    on(p.split, [this] {
        session::LabelEditor::Split split;
        if (busy(tr_("instance_split"), [&](const Report&) { split = editor_->split_objects(active_class_, box_options()); }))
            say(tr_("status_instances", {{"n", number(split.objects)}, {"s", number(split.small)}}));
    });
    on(p.merge, [this] { editor_->merge_selection(); });
    on(p.unsplit, [this] { editor_->dissolve(editor_->scope(active_class_)), active_box_.reset(); });
    connect(p.objects, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        const auto object = static_cast<std::uint32_t>(item->data(0, Qt::UserRole).toUInt());
        const auto points = editor_->with_object(object);
        editor_->select(points, Select::Replace, true), focus(points), sync();
        chosen_object_ = object, box_chosen_last_ = false;
    });
    on(p.next_area, [this] { next_area(); });
    on(p.disagree, [this] { review("review_disagree", [this](const Report&) { return editor_->disagreeing(); }); });
    on(p.islands, [this] {
        review("review_islands", [this, gap = panel_->gap->value(), size = static_cast<std::size_t>(panel_->island_size->value())](const Report&) { return editor_->islands(gap, size); });
    });
    on(p.fill, [this] {
        std::size_t filled = 0;
        if (!busy(tr_("review_fill"), [&, radius = panel_->fill_radius->value()](const Report&) { filled = editor_->fill_gaps(radius); })) return;
        said_label("review_fill", {filled, 0});
    });
    on(p.propagate, [this] { propagate(); });
    on(p.conflicts, [this] {
        if (!document_->sequence() || !document_->sequence()->poses()) return say(tr_("frames_need_poses"));
        review("frames_conflicts", [this, radius = panel_->frame_radius->value()](const Report&) { return editor_->conflicts(radius); });
    });
    on(p.ruler_clear, [this] { ruler_->clear(); });
    on(p.delete_selection, [this] { erase(); });
    on(p.clear_selection, [this] { editor_->clear_selection(); });
    on(p.outliers, [this] {
        review("select_outliers", [this, n = static_cast<std::size_t>(panel_->neighbours->value()), ratio = panel_->ratio->value()](const Report&) { return editor_->outliers(n, ratio); });
    });
    on(p.sparse, [this] {
        review("select_sparse", [this, radius = panel_->sparse_radius->value(), least = static_cast<std::size_t>(panel_->sparse_min->value())](const Report&) { return editor_->sparse(radius, least); });
    });
    on(p.thin_out, [this] {
        session::Points surplus;
        if (busy(tr_("thin_out"), [&, leaf = panel_->leaf->value()](const Report&) { surplus = editor_->surplus(leaf); })) remove_points("thin_out", surplus);
    });
    const auto ground = [this](bool wanted) {
        algo::GroundSettings settings;
        settings.cell = panel_->ground_cell->value(), settings.slope = panel_->ground_slope->value(), settings.tolerance = panel_->ground_height->value();
        session::Points found;
        if (!busy(tr_("ground"), [&](const Report&) { found = editor_->ground(settings, wanted); })) return;
        editor_->select(found, Select::Replace), selection_chosen();
        say(tr_("status_filter", {{"n", grouped(editor_->selected())}}), 10000);
    };
    on(p.ground_select, [ground] { ground(true); });
    on(p.ground_others, [ground] { ground(false); });
    on(p.box_from_selection, [this] {
        if (const auto bounds = editor_->bounds(editor_->selection())) guides_->set_box(bounds->first, bounds->second);
    });
    const auto in_box = [this](bool wanted) {
        panel_->show_box->setChecked(true);
        const auto [low, high] = guides_->box();
        return editor_->inside(low, high, wanted);
    };
    on(p.box_select, [this, in_box] {
        editor_->select(in_box(true), Select::Add), selection_chosen();
        say(tr_("status_filter", {{"n", grouped(editor_->selected())}}), 10000);
    });
    on(p.box_delete, [this, in_box] { remove_points("box_delete", in_box(true)); });
    on(p.box_outside, [this, in_box] { remove_points("box_delete_outside", in_box(false)); });
    on(p.accept, [this] { editor_->accept(panel_->track_accept->value()); });
    on(p.reject, [this] { editor_->reject(); });
}

QString CloudPage::recovery_folder() const { return document_ ? recovery_folder_of(QString::fromStdString(document_->path())) : QString(); }

void CloudPage::remove_recovery() { remove_copy(recovery_folder()); }

void CloudPage::remove_copy(const QString& path) { remove_recovery_folder(path); }

void CloudPage::write_recovery() {
    if (host_.is_busy() || stroke_) return QTimer::singleShot(2000, this, &CloudPage::write_recovery);  // as soon as that is done
    if (!editor_ || !editor_->dirty()) return;
    try {
        editor_->write_copy(recovery_folder().toStdString());
        say(tr_("status_autosaved"), 3000);
    } catch (const std::exception& problem) {
        qWarning("no recovery copy: %s", problem.what());  // a full disk must not interrupt labeling
    }
}

bool CloudPage::accept_losses(const QString& path) {
    std::vector<std::pair<std::string, std::string>> items;
    if (!path.isEmpty()) {
        std::vector<std::string> lost;
        if (!busy(tr_("save_as").remove("…"), [&](const Report&) { lost = editor_->losses(path.toStdString()); }, "save_failed")) return false;
        std::string joined;
        for (const auto& name : lost) joined += (joined.empty() ? "" : ", ") + name;
        if (!lost.empty()) items.emplace_back("fields", joined);
    }
    if (const auto pending = editor_->suggestions()) items.emplace_back("pending", std::to_string(pending));
    std::erase_if(items, [&](const auto& item) { return accepted_losses_.count(item) > 0; });
    if (items.empty()) return true;
    QStringList lines;
    for (const auto& [what, detail] : items) lines << "· " + tr_(("loss_" + what).c_str(), {{"detail", QString::fromStdString(detail)}});
    const QString format = path.isEmpty() ? (document_->sequence() ? QString("FRAMES") : QFileInfo(QString::fromStdString(document_->path())).suffix().toUpper())
                                          : QFileInfo(path).suffix().toUpper();
    if (!ask("loss_title", tr_("loss_intro", {{"format", format}}) + "\n\n" + lines.join("\n") + "\n\n" + tr_("loss_save") + "?")) return false;
    accepted_losses_.insert(items.begin(), items.end());
    return true;
}

bool CloudPage::save() {
    if (!editor_) return false;
    if (!editor_->dirty()) return say(tr_("status_nothing_to_save"), 5000), true;
    if (!accept_losses(single() && editor_->removed() ? QString::fromStdString(document_->path()) : QString())) return false;
    if (single() && editor_->removed()) return save_cloud(QString::fromStdString(document_->path()));
    const QString name = QString::fromStdString(document_->title());
    if (!busy(tr_("saving", {{"name", name}}), [this](const Report&) { editor_->save(); }, "save_failed")) return false;
    remove_recovery();
    const auto* sequence = document_->sequence();
    say(tr_("status_saved", {{"path", QString::fromStdString(sequence ? sequence->work_folder().string() : document_->path() + ".labels.npz")}}), 10000);
    sync();
    return true;
}

bool CloudPage::save_cloud(const QString& path) {
    if (!single() || path.isEmpty()) return false;
    const QString recovery = recovery_folder();
    if (!editor_->points_left()) return host_.fail("save_failed", tr_("empty_map")), false;
    QString note;
    if (!busy(tr_("saving", {{"name", QFileInfo(path).fileName()}}), [&](const Report&) { note = host_.backup(path), editor_->save_as(path.toStdString()); }, "save_failed")) return false;
    remove_copy(recovery);
    host_.remember(path);
    say(tr_("status_saved", {{"path", path}}) + (note.isEmpty() ? QString() : "  ·  " + note), 10000);
    return sync(), true;
}

bool CloudPage::save_as() {
    if (!single()) return false;
    const QString path = QFileDialog::getSaveFileName(this, tr_("save_as"), QString::fromStdString(document_->path()), "PCD point cloud (*.pcd);;PLY point cloud (*.ply);;LAS point cloud (*.las);;LAZ point cloud (*.laz);;XYZ text (*.xyz);;CSV text (*.csv);;LiDAR scan (*.bin);;NumPy array (*.npy);;NumPy archive (*.npz)");
    if (path.isEmpty()) return false;
    if (!accept_losses(path)) return false;
    return save_cloud(path);
}

bool CloudPage::export_to(const QString& folder, const exporting::Wanted& wanted) {
    if (!editor_ || folder.isEmpty()) return false;
    exporting::ExportSummary done;
    if (!busy(tr_("label_export").remove("…"), [&, accept = panel_->track_accept->value()](const Report& report) { done = editor_->export_to(folder.toStdString(), wanted, accept, report); }, "save_failed")) return false;
    QString text = tr_("status_exported", {{"f", number(done.frames)}, {"b", number(done.boxes)}, {"folder", folder}});
    if (done.points_left_out || done.boxes_left_out) text += "  ·  " + tr_("export_skipped", {{"n", grouped(done.points_left_out)}, {"b", number(done.boxes_left_out)}});
    if (!done.renamed.empty()) {
        QStringList names;
        for (const auto& name : done.renamed) names << QString::fromStdString(name);
        text += "  ·  " + tr_("export_nuscenes_renamed", {{"names", names.join(", ")}});
    }
    sync();  // classes of the dataset may have come in
    say(text, 20000);
    return true;
}

void CloudPage::choose_export() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr_("label_export"));
    auto* column = new QVBoxLayout(&dialog);
    exporting::Wanted wanted;
    const bool sequence = document_->sequence() != nullptr;
    wanted.tracking = sequence;
    const std::pair<const char*, bool*> choices[] = {{"export_semantic_kitti", &wanted.semantic}, {"export_kitti_boxes", &wanted.kitti}, {"export_kitti_tracking", &wanted.tracking},
                                                     {"export_kitti_tracklets", &wanted.tracklets}, {"export_nuscenes", &wanted.nuscenes}, {"export_pcdet_boxes", &wanted.pcdet},
                                                     {"export_include_pending", &wanted.pending}};
    std::vector<QCheckBox*> boxes;
    for (const auto& [text, on] : choices) {
        if (on == &wanted.pending) {
            auto* line = new QFrame(&dialog);
            line->setFrameShape(QFrame::HLine), column->addWidget(line);
        }
        boxes.push_back(new QCheckBox(tr_(text), &dialog));
        boxes.back()->setChecked(*on);
        boxes.back()->setEnabled(sequence || (on != &wanted.tracking && on != &wanted.tracklets));  // a single cloud has no tracks
        column->addWidget(boxes.back());
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    column->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;
    bool any = false;
    for (std::size_t k = 0; k < boxes.size(); ++k) *choices[k].second = boxes[k]->isChecked(), any = any || (boxes[k]->isChecked() && choices[k].second != &wanted.pending);
    if (!any) return;
    const QString folder = QFileDialog::getExistingDirectory(this, tr_("label_export"), QFileInfo(QString::fromStdString(document_->path())).absolutePath());
    if (!folder.isEmpty()) export_to(folder, wanted);
}

bool CloudPage::import_labels(const QString& path) {
    if (!editor_ || path.isEmpty()) return false;
    session::LabelEditor::Carried found;
    if (!busy(tr_("labels_load").remove("…"), [&](const Report& report) { found = editor_->import_labels(path.toStdString(), report); })) return sync(), false;
    sync();
    if (found.points) set_colour(Colour::Class);
    say(tr_("status_propagated", {{"n", grouped(found.points)}, {"f", number(found.frames)}}), 10000);
    return true;
}

void CloudPage::choose_labels() {
    const QString start = QFileInfo(QString::fromStdString(document_->path())).absolutePath();
    import_labels(document_->sequence() ? QFileDialog::getExistingDirectory(this, tr_("labels_load"), start)
                                        : QFileDialog::getOpenFileName(this, tr_("labels_load"), start, "(*.label *.npz *.npy *.txt);;(*)"));
}

void CloudPage::show_range(int first, int last) {
    if (!document_) return;
    const int top = static_cast<int>(document_->size()) - 1;
    first = std::clamp(first, 0, top), last = std::clamp(last, first, top);
    std::vector<std::size_t> wanted;
    for (int frame = first; frame <= last; ++frame) wanted.push_back(static_cast<std::size_t>(frame));
    show_frames(std::move(wanted));
}

bool CloudPage::show_frames(std::vector<std::size_t> wanted, bool ask_first) {  // label_tools.show_frames
    if (!document_) return false;
    std::sort(wanted.begin(), wanted.end());
    wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
    std::erase_if(wanted, [&](std::size_t frame) { return frame >= document_->size(); });
    if (wanted.empty()) return false;
    if (ask_first && document_->sequence() && !editor_->shown().empty()) {
        std::size_t estimate = 0;
        for (const auto frame : wanted) estimate += document_->estimate(frame);
        if (estimate > kFramePointLimit && !ask("frames", tr_("frames_many", {{"n", grouped(wanted.size())}, {"p", grouped(estimate)}}))) return false;
    }
    const auto before = editor_->shown().empty() ? std::nullopt : anchor_pose();
    std::pair<double, double> height, intensity;
    if (!busy(tr_("frames_loading", {{"n", number(wanted.size())}}), [&](const Report& report) {
            for (std::size_t k = 0; k < wanted.size(); ++k) document_->frame(wanted[k]), report(k, wanted.size());
            height = document_->height_range(wanted), intensity = document_->intensity_range(wanted);
            editor_->show(wanted);
            auto_boxes_->trim();
        }))
        return false;
    std::erase_if(counts_, [&](const auto& item) { return !document_->loaded(item.first); });
    viewport_->show_frames(document_.get(), wanted);
    if (const auto after = anchor_pose(); before && after) viewport_->camera().carry(*after * before->inverse());  // what the view is fixed to stays put
    Look look = viewport_->look();
    look.height = height, look.intensity = intensity;
    viewport_->set_look(look);
    if (document_->sequence()) {
        QStringList names;
        for (std::size_t i = 0; i < document_->size(); ++i) names << QString::fromStdString(document_->name(i));
        timeline_->show_range(tr_, names, static_cast<int>(wanted.front()), static_cast<int>(wanted.back()));
    }
    active_box_.reset(), chosen_object_.reset(), last_smart_.reset();
    fill_classes(), fill_boxes(), fill_paint_frames(), fill_frame_list(), draw_boxes(), place_axes(), sync();
    refresh_statistics();
    if (document_->sequence() && !host_.unattended()) {
        std::size_t points = 0;
        for (const auto frame : wanted) points += document_->frame(frame).size();
        say(tr_("status_frames", {{"n", grouped(wanted.size())}, {"p", grouped(points)}}), 8000);
    }
    return true;
}

void CloudPage::step(int direction, bool whole) {  // the frames shown slide on, as many as now
    if (!editor_ || editor_->shown().empty()) return;
    const auto& shown = editor_->shown();
    const int span = static_cast<int>(shown.back() - shown.front()), at = static_cast<int>(shown.front());
    const int first = std::clamp(at + direction * (whole ? span + 1 : 1), 0, static_cast<int>(document_->size()) - 1 - span);
    if (first == at) return;
    std::vector<std::size_t> wanted;
    for (const auto frame : shown) wanted.push_back(static_cast<std::size_t>(first + static_cast<int>(frame) - at));
    show_frames(std::move(wanted));
}

std::optional<Eigen::Matrix4d> CloudPage::anchor_pose() const {  // label_tools._anchor_pose: None is the world
    if (!editor_ || editor_->shown().empty() || !document_->sequence()) return std::nullopt;
    switch (timeline_->anchor()) {
        case TimelineBar::Anchor::Lidar:
            if (document_->sequence()->poses()) return document_->pose(editor_->shown().front());
            return std::nullopt;
        case TimelineBar::Anchor::Object:
            if (!anchor_object_) return std::nullopt;
            for (const auto index : editor_->shown())
                for (const auto& box : document_->frame(index).boxes)
                    if (box.instance == *anchor_object_) {
                        const auto world = labels::moved(box, document_->frame(index).pose);
                        Eigen::Matrix4d pose = Eigen::Matrix4d::Identity();  // tracking.pose_of
                        pose.block<2, 2>(0, 0) << std::cos(world.yaw), -std::sin(world.yaw), std::sin(world.yaw), std::cos(world.yaw);
                        pose.block<3, 1>(0, 3) = Eigen::Vector3d(world.center[0], world.center[1], world.center[2]);
                        return pose;
                    }
            return std::nullopt;
        default: return std::nullopt;
    }
}

void CloudPage::anchor_changed() {  // label_tools._anchor_changed: the chosen box's object, when the view follows it
    if (timeline_->anchor() == TimelineBar::Anchor::Object && active_box_ && document_->loaded(active_box_->first)) {
        const auto& boxes = document_->frame(active_box_->first).boxes;
        if (active_box_->second < boxes.size() && boxes[active_box_->second].instance) anchor_object_ = boxes[active_box_->second].instance;
    }
    place_axes();
}

void CloudPage::fill_frame_list() {
    if (!document_ || !document_->sequence()) return;
    const QSignalBlocker quiet(panel_->frame_list);
    const auto dirty = editor_->dirty_frames();
    if (panel_->frame_list->count() != static_cast<int>(document_->size())) {
        panel_->frame_list->clear();
        for (std::size_t i = 0; i < document_->size(); ++i) panel_->frame_list->addItem(QString::fromStdString(document_->name(i)));
        listed_dirty_.clear();
    }
    for (const auto index : listed_dirty_)
        if (!dirty.count(index)) panel_->frame_list->item(static_cast<int>(index))->setText(QString::fromStdString(document_->name(index)));
    for (const auto index : dirty) panel_->frame_list->item(static_cast<int>(index))->setText(QString::fromStdString(document_->name(index)) + "  *");
    listed_dirty_ = dirty;
    panel_->frame_list->clearSelection();
    for (const auto index : editor_->shown()) panel_->frame_list->item(static_cast<int>(index))->setSelected(true);
    if (!editor_->shown().empty()) panel_->frame_list->scrollToItem(panel_->frame_list->item(static_cast<int>(editor_->shown().front())));
    const std::string& source = document_->sequence()->pose_source();
    panel_->pose_source->setText(tr_("frames_poses", {{"source", source.empty() ? tr_("frames_poses_none") : QString::fromStdString(source)}}));
}

void CloudPage::choose_poses() {
    const QString path = QFileDialog::getOpenFileName(this, tr_("frames_choose_poses"), QString::fromStdString(document_->path()), "Poses (*.txt *.tum *.csv);;* (*)");
    if (path.isEmpty()) return;
    try {
        document_->use_poses(path.toStdString());
    } catch (const std::exception& error) {
        return host_.fail("frames_choose_poses", QString::fromUtf8(error.what()));
    }
    reshow();
}

void CloudPage::no_poses() {
    document_->drop_poses();
    reshow();
}

void CloudPage::reshow() {  // the frames shown, again, as they are now placed
    const auto shown = editor_->shown();
    viewport_->show_frames(nullptr, {});
    show_frames(shown, false);
}

void CloudPage::fill_paint_frames() {
    if (!editor_) return;
    const QSignalBlocker quiet(panel_->paint_frame);
    const auto kept = editor_->paint_frame;
    panel_->paint_frame->clear();
    panel_->paint_frame->addItem(tr_("frames_paint_all"));
    for (const auto index : editor_->shown()) panel_->paint_frame->addItem(QString::fromStdString(document_->name(index)), QVariant::fromValue<qulonglong>(index));
    const int at = kept ? panel_->paint_frame->findData(QVariant::fromValue<qulonglong>(*kept)) : 0;
    panel_->paint_frame->setCurrentIndex(std::max(at, 0));
    if (at < 0) editor_->paint_frame.reset();  // that frame is no longer shown
}

void CloudPage::solo_class() {
    std::set<std::uint16_t> others = {labels::kUnlabeled};
    for (const auto number : document_->classes().numbers()) others.insert(number);
    others.erase(active_class_);
    editor_->hidden = editor_->hidden == others ? std::set<std::uint16_t>() : others;
    editor_->clear_selection();
    fill_classes(), draw_boxes();
}

void CloudPage::all_classes(int column) {
    if (column != Panel::kShown && column != Panel::kLocked) return;
    std::set<std::uint16_t> everything = {labels::kUnlabeled};
    for (const auto number : document_->classes().numbers()) everything.insert(number);
    if (column == Panel::kShown) {
        editor_->hidden = editor_->hidden.empty() ? everything : std::set<std::uint16_t>();
        if (!editor_->hidden.empty()) editor_->clear_selection();
    } else {
        editor_->locked = editor_->locked.empty() ? everything : std::set<std::uint16_t>();
    }
    fill_classes(), draw_boxes();
}

void CloudPage::load_preset(int index) {
    const QString name = panel_->presets->itemData(index).toString();
    std::optional<labels::ClassList> replacement;
    if (name == "file") {
        const QString start = QFileInfo(QString::fromStdString(document_->path())).absolutePath();
        const QString path = QFileDialog::getOpenFileName(this, tr_("classes_load"), start, "YAML (*.yaml *.yml);;* (*)");
        if (!path.isEmpty()) {
            try {
                replacement = labels::ClassList::load(path.toStdString());
            } catch (const std::exception& error) {
                host_.fail("classes_load", QString::fromUtf8(error.what()));
            }
        }
    } else if (!name.isEmpty()) {
        replacement = labels::ClassList(name.toStdString());
    }
    {
        const QSignalBlocker quiet(panel_->presets);
        panel_->presets->setCurrentIndex(0);
    }
    if (!replacement) return;
    {
        const session::LabelEditor::Step one(*editor_);
        editor_->edit_classes() = std::move(*replacement);
    }
    const auto numbers = document_->classes().numbers();
    active_class_ = numbers.empty() ? labels::kUnlabeled : numbers.front();
    fill_classes(), draw_boxes(), show_active();  // numbers the labels use without a class get one there
}

void CloudPage::save_classes() {
    const auto* sequence = document_->sequence();
    const QString start = sequence ? QString::fromStdString((std::filesystem::path(document_->path().substr(0, document_->path().find("::"))) / "labels.yaml").string())
                                   : QFileInfo(QString::fromStdString(document_->path())).absolutePath() + "/labels.yaml";
    const QString path = host_.unattended() ? start : QFileDialog::getSaveFileName(this, tr_("classes_save"), start, "YAML (*.yaml)");
    if (path.isEmpty()) return;
    try {
        document_->classes().save(path.toStdString());
    } catch (const std::exception& error) {
        host_.fail("classes_save", QString::fromUtf8(error.what()));
    }
}

bool CloudPage::save_labels_only() {
    bool written = false;
    if (!busy(tr_("labels_only"), [&](const Report&) { written = editor_->save_labels_only(); }, "save_failed")) return false;
    if (!written) return say(tr_("labels_only_refused"), 8000), false;
    remove_recovery();
    if (const auto* sequence = document_->sequence()) say(tr_("status_saved", {{"path", QString::fromStdString(sequence->work_folder().string())}}), 10000);
    else say(tr_("labels_only_saved", {{"name", QFileInfo(QString::fromStdString(document_->path() + ".labels.npz")).fileName()}}), 8000);
    return sync(), true;
}

void CloudPage::export_boxes() {
    auto rows = editor_->boxes_shown();
    if (rows["boxes"].empty()) {  // none yet: fitted to the objects first, as in Python
        session::Made made;
        if (!busy(tr_("boxes_fit"), [&](const Report&) { made = editor_->boxes_for_objects(box_options()); })) return;
        rows = editor_->boxes_shown();
        fill_boxes(), draw_boxes();
    }
    if (rows["boxes"].empty()) return say(tr_("boxes_none"), 8000);
    const auto* sequence = document_->sequence();
    const QString start = sequence ? QString::fromStdString((sequence->folder() / "frame.boxes.json").string())
                                   : QString::fromStdString((std::filesystem::path(document_->path()).replace_extension().string()) + ".boxes.json");
    const QString path = host_.unattended() ? start : QFileDialog::getSaveFileName(this, tr_("boxes_export"), start, "JSON (*.json)");
    if (path.isEmpty()) return;
    try {
        io::write_replacing(path.toStdString(), [&](std::ostream& out) { out << labels::python_json(rows, 1, false); });
    } catch (const std::exception& error) {
        return host_.fail("boxes_export", QString::fromUtf8(error.what()));
    }
    say(tr_("boxes_saved", {{"n", number(rows["boxes"].size())}, {"name", QFileInfo(path).fileName()}}), 8000);
}

std::string CloudPage::command(const std::string& request, const session::CommandOptions& allowed, const std::vector<std::filesystem::path>& roots,
                               const std::vector<std::string>& others, const std::function<void(std::size_t, std::size_t)>& progress) {
    using json = nlohmann::ordered_json;
    const auto refusal = [](const char* code, const char* message) { return json{{"ok", false}, {"error", {{"code", code}, {"message", message}}}}.dump(); };
    if (!editor_ || !document_ || document_->path().empty()) return refusal("no_document", "the tab in front holds no document yet");
    if (stroke_ || host_.is_busy()) return refusal("busy", "the user is in the middle of something in the window: try again in a moment");
    try {
        const auto same = [&](const session::CommandOptions& now) {
            return now.edits == allowed.edits && now.pictures == allowed.pictures && now.writes == allowed.writes && now.control == allowed.control &&
                   now.eval_folder == allowed.eval_folder;
        };
        if (!commands_ || !same(commands_->options())) {
            // What may be read besides the document itself - label files to take suggestions from - lies in its folder,
            // or below the folders the user allowed.
            namespace fs = std::filesystem;
            const auto [folder, part] = datasets::split(document_->path());
            std::error_code ec;
            std::vector<fs::path> all{fs::absolute(fs::is_directory(folder, ec) ? fs::path(folder) : fs::path(folder).parent_path())};
            for (const auto& root : roots)
                if (fs::is_directory(root, ec)) all.push_back(root);
            session::CommandOptions options = allowed;
            options.window = true;
            auto commands = std::make_unique<session::Commands>(all, session::CommandLimits{}, options);
            commands->attach(*document_, *editor_, auto_boxes_.get(), fs::absolute(folder).string() + (part ? "::" + *part : ""));
            // What touches the window - its panel, its view, its dialogs - is done in the window's own thread, whichever
            // thread the tool runs in: Qt's widgets may not be touched from another (that ended the program once).
            const auto in_window = [this](const std::function<bool()>& work) {
                if (QThread::currentThread() == thread()) return work();
                bool done = false;
                QMetaObject::invokeMethod(this, [&] { done = work(); }, Qt::BlockingQueuedConnection);
                return done;
            };
            commands->show_frames = [this, in_window](const std::vector<std::size_t>& frames) { return in_window([&] { return show_frames(frames, false); }); };
            commands->save_document = [this, in_window] { return in_window([this] { return save(); }); };
            commands->show_view = [this, in_window](const json& how) { return in_window([&] { return show_view(how); }); };
            commands->show_clip = [this, in_window](const session::Clip& clip) { return in_window([&] { return guides_->set_clip(clip), true; }); };
            commands_ = std::move(commands);
        }
    } catch (const std::exception&) {
        return refusal("failed", "this document cannot be worked on from outside the window");
    }
    commands_->other_documents = [others] { return others; };
    const json parsed = json::parse(request, nullptr, false);
    const std::string tool = parsed.is_object() && parsed.contains("tool") && parsed["tool"].is_string() ? parsed["tool"].get<std::string>() : std::string();
    std::string answer;
    if (tool == "open" || tool == "save" || tool == "view" || tool == "clip") {  // done the window's way, in its thread: its own waiting dialogs, questions and panel
        answer = commands_->call_text(request);
    } else {
        const bool done = busy(tr_("mcp_working", {{"tool", QString::fromStdString(tool).left(32)}}), [&](const Report& report) {
            commands_->progress = [&](std::size_t some, std::size_t all) {
                report(some, all);
                if (progress) progress(some, all);
            };
            answer = commands_->call_text(request);
            commands_->progress = nullptr;
        });
        if (!done || answer.empty()) answer = refusal("failed", "the request could not be run");
    }
    if (tool == "select") selection_chosen();
    if (tool == "rules") {  // the panel shows the rules as they are now
        {
            const QSignalBlocker quiet(panel_->rule);
            panel_->rule->setCurrentIndex(static_cast<int>(editor_->rule));
        }
        panel_->rule_class->setEnabled(editor_->rule == Rule::Only);
        fill_classes(), show_active(), draw_boxes();
    }
    sync();
    return answer;
}

bool CloudPage::show_view(const nlohmann::ordered_json& how) {
    if (how.contains("colour")) {
        const std::string name = how["colour"].get<std::string>();
        set_colour(name == "height" ? Colour::Height : name == "intensity" ? Colour::Intensity : name == "class" ? Colour::Class : name == "instance" ? Colour::Instance : Colour::Rgb);
    }
    if (how.contains("look")) look(how["look"].get<std::string>().c_str());
    if (how.contains("centre") && how.contains("span")) {
        const Eigen::Vector3d centre(how["centre"][0].get<double>(), how["centre"][1].get<double>(), how["centre"][2].get<double>());
        const Eigen::Vector3d half = Eigen::Vector3d::Constant(how["span"].get<double>() / 2);
        viewport_->focus(centre - half, centre + half);
    }
    viewport_->update();
    return true;
}

void CloudPage::sync() {
    if (!editor_) return;
    const auto changes = editor_->take_changes();
    viewport_->recolour(changes.frames);
    if (changes.classes) {
        if (!document_->classes().contains(active_class_) && document_->classes().size()) active_class_ = document_->classes().numbers().front();
        fill_classes();
    }
    if (changes.boxes || changes.classes) {
        if (active_box_ && (!document_->loaded(active_box_->first) || active_box_->second >= document_->frame(active_box_->first).boxes.size())) active_box_.reset();
        fill_boxes(), draw_boxes();
    }
    if (!changes.frames.empty() || changes.boxes) statistics_.start();
    fill_marks();
    host_.changed();
}

void CloudPage::fill_marks() {
    if (!document_->sequence()) return;
    if (editor_->dirty_frames() != listed_dirty_) fill_frame_list();
    static const auto as_ints = [](const std::set<std::size_t>& from) { return std::set<int>(from.begin(), from.end()); };
    std::set<int> labeled;
    for (std::size_t i = 0; i < document_->size(); ++i)
        if (document_->labeled(i)) labeled.insert(static_cast<int>(i));
    timeline_->slider().set_marks(std::move(labeled), as_ints(editor_->dirty_frames()));
}

void CloudPage::refresh_statistics() {
    if (!editor_) return;
    if (host_.is_busy()) return statistics_.start();  // later
    std::map<std::uint16_t, std::size_t> points;
    std::map<std::uint32_t, std::pair<std::uint16_t, std::size_t>> objects;
    for (const auto index : editor_->shown()) {
        const auto& frame = document_->frame(index);
        auto& counts = counts_[index];
        if (const auto state = frame.label_state * 1'000'003 + frame.point_state; counts.state != state) {
            counts.state = state, counts.words.clear();
            if (frame.removed.size()) {
                for (std::size_t p = 0; p < frame.size(); ++p)
                    if (!frame.gone(p)) ++counts.words[frame.labels.empty() ? 0u : frame.labels[p]];
                continue;
            }
            if (frame.labels.empty()) counts.words[0] = frame.size();
            const auto words = frame.labels.span();
            for (std::size_t p = 0; p < words.size();) {  // neighbours mostly share a label: count runs
                std::size_t end = p + 1;
                while (end < words.size() && words[end] == words[p]) ++end;
                counts.words[words[p]] += end - p, p = end;
            }
        }
        for (const auto& [word, count] : counts.words) {
            points[static_cast<std::uint16_t>(word & 0xFFFFu)] += count;
            if (word >> 16) objects.try_emplace(word >> 16, static_cast<std::uint16_t>(word & 0xFFFFu), 0).first->second.second += count;
        }
    }
    std::size_t total = 0;
    for (const auto& [_, count] : points) total += count;
    points_left_ = total;
    const std::size_t left = points.count(0) ? points.at(0) : 0;
    labeled_ = total - left, total_points_ = total, host_.drew();
    {
        const QSignalBlocker quiet(panel_->classes);
        for (int row = 0; row < panel_->classes->topLevelItemCount(); ++row) {
            auto* item = panel_->classes->topLevelItem(row);
            const auto found = points.find(static_cast<std::uint16_t>(item->data(0, Qt::UserRole).toInt()));
            item->setText(Panel::kPoints, found == points.end() ? QString() : grouped(found->second));
        }
        for (const auto& [word, _] : points)
            if (word && !document_->classes().contains(word)) {  // a number in the labels that has no class yet
                fill_classes();
                break;
            }
    }
    panel_->progress->setMaximum(1000), panel_->progress->setValue(total ? static_cast<int>(1000 * (total - left) / total) : 0);
    const std::size_t pending = editor_->suggestions();
    // %p in the text is filled in by the bar itself
    panel_->progress->setFormat(tr_("label_progress", {{"n", grouped(left)}}) + (pending ? "  ·  " + tr_("label_pending", {{"n", grouped(pending)}}) : QString()));
    const QSignalBlocker quiet(panel_->objects);
    panel_->objects->clear();
    QList<QTreeWidgetItem*> rows;
    for (const auto& [object, what] : objects) {
        auto* item = new QTreeWidgetItem({number(object), QString::fromStdString(document_->classes().name(what.first)), grouped(what.second)});
        item->setData(0, Qt::UserRole, object), item->setIcon(1, swatch(document_->classes().rgb(what.first)));
        rows << item;
        if (rows.size() >= 2000) break;
    }
    panel_->objects->addTopLevelItems(rows);
    auto_boxes_->set(track_settings());
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> strays;
    for (const auto& [where, ids] : auto_boxes_->strays()) strays[where] = ids.size();
    if (std::exchange(strays_, std::move(strays)) != strays_) fill_boxes();
}

void CloudPage::fill_colours() {
    const QVariant kept = panel_->colour->currentData();
    const QSignalBlocker quiet(panel_->colour);
    panel_->colour->clear();
    panel_->colour->addItem(tr_("colour_height"), static_cast<int>(Colour::Height));
    if (document_->has_rgb()) panel_->colour->addItem(tr_("colour_rgb"), static_cast<int>(Colour::Rgb));
    panel_->colour->addItem(tr_("colour_label"), static_cast<int>(Colour::Class));
    panel_->colour->addItem(tr_("colour_instance"), static_cast<int>(Colour::Instance));
    for (const auto& field : document_->number_fields())  // any numeric field, by its own name (cloud_editor.colour_modes)
        panel_->colour->addItem(QString::fromStdString(field), QString::fromStdString(field));
    panel_->colour->setCurrentIndex(std::max(panel_->colour->findData(kept), 0));
    apply_look();
}

void CloudPage::set_colour(Colour colour) {
    const QVariant wanted = colour == Colour::Intensity ? QVariant(QString("intensity")) : QVariant(static_cast<int>(colour));
    if (const int at = panel_->colour->findData(wanted); at >= 0) panel_->colour->setCurrentIndex(at);
}

void CloudPage::apply_look() {
    Look look = viewport_->look();
    const QVariant chosen = panel_->colour->currentData();
    if (chosen.typeId() == QMetaType::QString) {  // a field of the points, put where intensity goes
        const std::string field = chosen.toString().toStdString();
        if (document_ && editor_ && document_->coloured_field() != field) {
            if (!busy(tr_("converting"), [&](const Report&) { document_->colour_by(field); })) return;
            const auto shown = editor_->shown();
            viewport_->show_frames(nullptr, {});  // to the graphics card again, with the field
            viewport_->show_frames(document_.get(), shown);
            look.intensity = document_->intensity_range(shown);
        }
        look.colour = Colour::Intensity;
    } else {
        look.colour = static_cast<Colour>(chosen.toInt());
    }
    look.point_size = static_cast<float>(panel_->size->value());
    look.shading = panel_->shading->isChecked();
    viewport_->set_look(look);
}

void CloudPage::fill_classes() {
    if (!document_) return;
    auto& classes = document_->classes();
    for (const auto index : editor_->shown())  // numbers in the labels that have no class get one, as in the Python version
        for (const auto& [word, _] : counts_[index].words)
            if (const auto number = static_cast<std::uint16_t>(word & 0xFFFFu); number && !classes.contains(number)) classes.set(number, "class " + std::to_string(number));
    const QSignalBlocker quiet(panel_->classes), quiet_rule(panel_->rule_class);
    const int scrolled = panel_->classes->indexOfTopLevelItem(panel_->classes->currentItem());
    panel_->classes->clear(), panel_->rule_class->clear();
    std::vector<std::uint16_t> numbers = classes.numbers();
    numbers.insert(numbers.begin(), labels::kUnlabeled);
    for (const auto number : numbers) {
        auto* item = new QTreeWidgetItem({number ? QString::fromStdString(classes.name(number)) : tr_("class_unlabeled")});
        item->setIcon(0, swatch(classes.rgb(number)));
        item->setData(0, Qt::UserRole, static_cast<int>(number));
        item->setToolTip(0, QString::number(number));
        item->setTextAlignment(Panel::kPoints, Qt::AlignRight | Qt::AlignVCenter);
        item->setCheckState(Panel::kShown, editor_->hidden.count(number) ? Qt::Unchecked : Qt::Checked);
        if (number) item->setCheckState(Panel::kLocked, editor_->locked.count(number) ? Qt::Checked : Qt::Unchecked);
        panel_->classes->addTopLevelItem(item);
        if (number == active_class_) panel_->classes->setCurrentItem(item);
        if (number) panel_->rule_class->addItem(swatch(classes.rgb(number)), QString::fromStdString(classes.name(number)), static_cast<int>(number));
    }
    panel_->rule_class->setCurrentIndex(std::max(panel_->rule_class->findData(static_cast<int>(editor_->rule_class)), 0));
    if (scrolled < 0) panel_->classes->scrollToTop();
    viewport_->set_classes(classes, editor_->labeling ? editor_->hidden : std::set<std::uint16_t>());
    show_active(), statistics_.start();
}

void CloudPage::fill_boxes() {
    const QSignalBlocker quiet(panel_->boxes);
    panel_->boxes->clear();
    QTreeWidgetItem* current = nullptr;
    QList<QTreeWidgetItem*> rows;
    const auto& classes = document_->classes();
    for (const auto index : editor_->shown()) {
        const auto& boxes = document_->frame(index).boxes;
        for (std::size_t b = 0; b < boxes.size(); ++b) {
            const auto& box = boxes[b];
            QString text = QString("%1×%2×%3").arg(box.size[0], 0, 'f', 2).arg(box.size[1], 0, 'f', 2).arg(box.size[2], 0, 'f', 2);
            if (box.extra.contains("score")) {
                const double score = box.extra["score"].get<double>();
                text += QString("  ·  %1").arg(score, 0, 'f', 2) + (score < panel_->track_accept->value() && !box.extra.value("accepted", false) ? "  ?" : "");
            }
            if (const auto left = box.extra.value("left", std::size_t{0})) text += "  ·  " + tr_("boxes_left", {{"n", number(left)}});
            if (const auto stray = strays_.find({index, b}); stray != strays_.end()) text += "  ·  " + tr_("boxes_stray", {{"n", number(stray->second)}});
            if (document_->sequence() && box.extra.value("key", false)) text += "  ·  " + tr_("boxes_key");
            auto* item = new QTreeWidgetItem({(document_->sequence() ? QString::fromStdString(document_->name(index)) + "  " : QString()) + QString::fromStdString(classes.name(box.cls)),
                                              number(box.instance), text});
            item->setIcon(0, swatch(classes.rgb(box.cls)));
            item->setData(0, Qt::UserRole, static_cast<qulonglong>(index)), item->setData(1, Qt::UserRole, static_cast<qulonglong>(b));
            rows << item;
            if (active_box_ && *active_box_ == std::pair(index, b)) current = item;
        }
    }
    panel_->boxes->addTopLevelItems(rows);
    if (current) panel_->boxes->setCurrentItem(current);
    show_box_fields();
}

void CloudPage::show_box_fields() {
    for (auto* field : panel_->box_fields) field->setEnabled(active_box_.has_value());
    for (auto* button : {panel_->refit, panel_->delete_box, panel_->select_in_box, panel_->track_again}) button->setEnabled(active_box_.has_value());
    if (!active_box_) return;
    const auto world = editor_->world_box(active_box_->first, active_box_->second);
    for (std::size_t a = 0; a < 3; ++a) set_quietly(panel_->box_fields[a], world.center[a]), set_quietly(panel_->box_fields[3 + a], world.size[a]);
    set_quietly(panel_->box_fields[6], world.yaw * 180.0 / M_PI);
}

void CloudPage::draw_boxes() {
    static constexpr int kEdges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    std::vector<Line> lines;
    if (editor_ && panel_->show_boxes->isChecked())
        for (const auto index : editor_->shown()) {
            const auto& frame = document_->frame(index);
            const auto world = [&](const Eigen::Vector3d& p) { return Eigen::Vector3d(frame.pose.block<3, 3>(0, 0) * p + frame.pose.block<3, 1>(0, 3)); };
            for (std::size_t b = 0; b < frame.boxes.size(); ++b) {
                const auto& box = frame.boxes[b];
                const bool active = active_box_ && *active_box_ == std::pair(index, b);
                if (editor_->hidden.count(box.cls) && !active) continue;
                const auto corner = labels::corners(box);
                const auto rgb = active ? std::array<int, 3>{255, 255, 255} : document_->classes().rgb(box.cls);
                const float width = active ? 3.5f : 2.0f;
                const auto at = [&](int k) { const auto& c = corner[static_cast<std::size_t>(k)]; return Eigen::Vector3d(c[0], c[1], c[2]); };
                for (const auto& edge : kEdges) lines.push_back({world(at(edge[0])), world(at(edge[1])), rgb, width});
                const Eigen::Vector3d front = (at(0) + at(3)) / 2, middle = (at(0) + at(2)) / 2;  // which way it faces
                lines.push_back({world(middle), world(front), rgb, width});
            }
        }
    viewport_->set_lines(std::move(lines));
}

void CloudPage::place_axes() { viewport_->set_axes(anchor_pose().value_or(Eigen::Matrix4d::Identity())); }

void CloudPage::show_active() {
    if (!document_) return;
    bar_->setVisible(editor_->labeling);
    const auto& classes = document_->classes();
    const auto rgb = classes.rgb(active_class_);
    const QString name = QString::fromStdString(classes.name(active_class_)).toHtmlEscaped();
    active_->setText(QString("<span style='color: rgb(%1,%2,%3); font-size: 15px;'>■</span>&nbsp; <b>%4</b>").arg(rgb[0]).arg(rgb[1]).arg(rgb[2]).arg(tr_("class_active", {{"name", name}})));
    const bool protecting = editor_->rule != Rule::All;  // timeline.LabelBar.update_state
    {
        const QSignalBlocker quiet(protect_);
        protect_->setChecked(protecting);
    }
    protect_->setIcon(protecting ? QIcon(":/icons/shield.png") : QIcon());  // drawn: an emoji needs a font not every computer has
    protect_->setText(tr_("label_protect") + (protecting ? "  ON" : "  OFF"));
    protect_->setToolTip(tr_("label_protect_tip"));
    protect_->setStyleSheet(QString("QPushButton { color: #f2f4f8; font-weight: 700; padding: 4px 10px; border-radius: 5px; border: 1px solid %1; background-color: %2; }")
                                .arg(protecting ? "#4cc26a" : "#8a8f99", protecting ? "rgba(76, 194, 106, 0.30)" : "transparent"));
    bar_->adjustSize();
    panel_->apply->setText(tr_("label_apply", {{"name", QString::fromStdString(classes.name(active_class_))}}));
    tint(panel_->apply, rgb);
    panel_->boxes_class->setText(tr_("boxes_class", {{"name", QString::fromStdString(classes.name(active_class_))}}));
    viewport_->set_brush(radius_->value(), viewport_->tool() == Tool::Select ? std::array<int, 3>{255, 51, 204} : viewport_->tool() == Tool::Smart ? std::array<int, 3>{76, 217, 115} : viewport_->tool() == Tool::Delete ? std::array<int, 3>{255, 38, 26} : rgb);
}

std::vector<ToolInfo> CloudPage::tools() const {
    std::vector<ToolInfo> out = {{Tool::View, "tool_view", "tool_view", "H"}, {Tool::Select, "tool_select", "tool_select", "V"}};
    if (labeling()) out.insert(out.end(), {{Tool::Label, "tool_label", "tool_label", "B"}, {Tool::Smart, "tool_smart", "tool_smart", "W"}});
    else out.push_back({Tool::Delete, "tool_delete", "tool_delete", "E"});
    out.push_back({Tool::Measure, "tool_measure", "tool_measure", "I"});
    return out;
}

void CloudPage::set_tool(Tool tool) {
    viewport_->set_tool(tool);
    show_active(), host_.changed();
}

std::vector<Extra> CloudPage::extras() {
    std::vector<Extra> out = {{Extra::Menu::File, "labels_load", "button_labels_open", {}, [this] { choose_labels(); }},
                              {Extra::Menu::File, "labels_only", "button_labels_save", QKeySequence("Ctrl+Alt+S"), [this] { if (editor_) save_labels_only(), sync(); }},
                              {Extra::Menu::File, "label_export", "button_export", QKeySequence("Ctrl+E"), [this] { choose_export(); }},
                              {Extra::Menu::Edit, "review_next", nullptr, QKeySequence("N"), [this] { next_area(); }},
                              {Extra::Menu::Convert, "to_voxels", nullptr, {}, [this] { choose_voxels(); }},
                              {Extra::Menu::Convert, "to_grid", nullptr, {}, [this] { choose_grid(); }}};
    if (document_ && document_->sequence()) {
        out.push_back({Extra::Menu::View, "frames_previous", nullptr, QKeySequence(","), [this] { step(-1, false); }});
        out.push_back({Extra::Menu::View, "frames_next", nullptr, QKeySequence("."), [this] { step(1, false); }});
    }
    return out;
}

QString CloudPage::summary() const {
    if (single() && !editor_->labeling)
        return tr_("cloud_counts", {{"n", grouped(points_left_)}, {"v", grouped(points_left_ - std::min(points_left_, hidden_points_))}, {"r", grouped(editor_->removed())}, {"s", grouped(editor_->selected())}});
    QString out = tr_("status_points", {{"drawn", grouped(viewport_->drawn())}, {"total", grouped(viewport_->total())}});
    if (editor_ && editor_->labeling) {  // cloud_editor.summary: the selection, and how much is labeled
        if (labeled_ && total_points_) out += "  ·  " + tr_.numbers("label_share", {{"p", 100.0 * static_cast<double>(labeled_) / static_cast<double>(total_points_)}});
    }
    return out;
}

void CloudPage::look(const char* name) {
    for (const auto& view : views())
        if (std::string_view(view.name) == name) viewport_->look_from(view.direction, view.up);
}

void CloudPage::choose_class(int n) {
    const auto numbers = document_->classes().numbers();
    if (static_cast<std::size_t>(n) <= numbers.size()) set_active(numbers[static_cast<std::size_t>(n - 1)]), label_selection(active_class_);
}

void CloudPage::set_active(std::uint16_t wanted) {
    if (!document_ || !document_->classes().contains(wanted)) return;
    active_class_ = wanted;
    const QSignalBlocker quiet(panel_->classes);
    for (int row = 0; row < panel_->classes->topLevelItemCount(); ++row)
        if (panel_->classes->topLevelItem(row)->data(0, Qt::UserRole).toInt() == wanted) panel_->classes->setCurrentItem(panel_->classes->topLevelItem(row));
    show_active();
}

session::SmartOptions CloudPage::smart_options() const {
    session::SmartOptions out;
    out.mode = static_cast<session::Smart>(std::max(panel_->smart->currentIndex(), 0));
    out.reach = panel_->reach->value(), out.gap = panel_->gap->value(), out.flatness = panel_->flatness->value(), out.radius = radius_->value();
    out.surface_bend = panel_->bend->value(), out.clearance = panel_->clearance->value();
    out.bend = panel_->stop_bends->isChecked() ? std::optional<double>(panel_->bend->value()) : std::nullopt;
    return out;
}

session::BoxOptions CloudPage::box_options() const {
    return {panel_->object_gap->value(), panel_->robust->isChecked(), static_cast<std::size_t>(panel_->min_points->value())};
}

labels::AutoBoxSettings CloudPage::track_settings() const {
    labels::AutoBoxSettings out;
    out.reach = panel_->track_reach->value(), out.gap = panel_->object_gap->value(), out.accept = panel_->track_accept->value();
    out.min_points = static_cast<std::size_t>(panel_->min_points->value());
    return out;
}

void CloudPage::said_label(const char* what, const session::LabelEditor::Labeled& result) {
    QString text = result.changed ? tr_("status_labeled", {{"what", tr_(what)}, {"n", grouped(result.changed)}}) : tr_("status_no_change", {{"what", tr_(what)}});
    if (result.kept) text += "  ·  " + tr_("status_protected", {{"n", grouped(result.kept)}});
    say(text);
    const auto colour = static_cast<Colour>(panel_->colour->currentData().toInt());
    if (result.changed && colour != Colour::Class && colour != Colour::Instance) set_colour(Colour::Class);  // so that it is seen
}

void CloudPage::brush(const QPointF& at, bool take_back) {
    if (!editor_) return;
    const auto point = viewport_->point_at(at);
    if (!point) return;
    const auto points = editor_->within(*point, radius_->value());
    if (viewport_->tool() == Tool::Delete) { if (!take_back) remove_points("tool_delete", points); }
    else if (viewport_->tool() == Tool::Label) said_label("tool_label", editor_->label(points, take_back ? labels::kUnlabeled : active_class_, panel_->own_object->isChecked()));
    else editor_->select(points, take_back ? Select::Remove : Select::Add);
    chosen_object_.reset(), box_chosen_last_ = false;
    sync();
}

void CloudPage::click(const QPointF& at, Qt::KeyboardModifiers modifiers) {
    if (!editor_ || viewport_->tool() == Tool::View) return;
    if (modifiers & Qt::AltModifier) {  // the class under the cursor becomes the active one
        if (const auto found = viewport_->pick(at))
            if (const auto number = document_->frame(found->frame).cls(found->point)) set_active(number), say(tr_("status_picked", {{"name", QString::fromStdString(document_->classes().name(number))}}));
        return;
    }
    if (viewport_->tool() == Tool::Select || viewport_->tool() == Tool::Label || viewport_->tool() == Tool::Delete) return brush(at, false);
    const auto point = viewport_->point_at(at);
    if (!point) return;
    if (viewport_->tool() == Tool::Measure) say(ruler_->click(*point, modifiers), 0);
    else smart_click(*point, modifiers & Qt::ControlModifier);
}

void CloudPage::smart_click(const Eigen::Vector3d& point, bool take_back) {
    session::SmartResult found;
    if (!busy(tr_("smart"), [&](const Report&) { found = editor_->smart(point, smart_options()); })) return;
    last_smart_.reset();
    using Why = session::SmartResult::Why;
    if (found.why == Why::TooMany) return say(tr_("smart_too_many", {{"n", grouped(found.near)}}));
    if (found.why == Why::Protected) return say(tr_("status_protected", {{"n", "1"}}));
    if (found.points.empty()) return;
    if (panel_->at_once->isChecked() && !take_back) {
        said_label("tool_smart", editor_->label(found.points, active_class_, panel_->own_object->isChecked()));
    } else {
        editor_->select(found.points, take_back ? Select::Remove : Select::Add);
        if (!take_back) last_smart_ = point;
        say(tr_("status_smart", {{"n", grouped(session::count(found.points))}}), 0);
    }
    chosen_object_.reset(), box_chosen_last_ = false;
    sync();
}

void CloudPage::adjust(int step) {
    const double factor = step > 0 ? 1.25 : 0.8;
    if (viewport_->tool() != Tool::Smart) return radius_->setValue(radius_->value() * factor);
    auto* box = panel_->smart->currentIndex() == 1 ? panel_->flatness : panel_->smart->currentIndex() == 2 ? panel_->bend : panel_->gap;
    box->setValue(box->value() * factor);
    if (last_smart_) {  // the last pick again, wider or tighter
        const Eigen::Vector3d point = *last_smart_;
        editor_->selection_back(), smart_click(point, false);
    }
    say(QString("%1: %2").arg(panel_->smart->currentText()).arg(box->value(), 0, 'f', 3), 4000);
}

void CloudPage::escape() {
    if (ruler_->cancel()) return;  // the point clicked first, then the tool
    if (viewport_->tool() != Tool::View) return set_tool(Tool::View), say(tr_("status_tool_back", {{"tool", tr_("tool_view")}}));
    editor_->clear_selection(), choose_box(std::nullopt, false), sync();
}

void CloudPage::remove_points(const char* what, const session::Points& points) {
    const std::size_t gone = editor_->remove(points);
    say(gone ? tr_("status_removed", {{"what", tr_(what)}, {"n", grouped(gone)}}) : tr_("status_no_change", {{"what", tr_(what)}}));
    sync();
}

void CloudPage::set_labeling(bool on) {
    if (!editor_ || editor_->labeling == on || (!on && !single())) return;
    editor_->labeling = on;
    const Tool now = viewport_->tool();
    if (on) edit_tool_ = now;
    panel_->set_mode(on), fill_classes();
    set_tool(on ? (now == Tool::Delete ? Tool::Label : now) : edit_tool_);
    if (on) set_colour(Colour::Class);
    say(tr_(on ? "label_mode_on" : "label_mode_off"), 6000);
    show_active(), sync();
}

void CloudPage::erase() {
    if (!editor_->labeling) return remove_points("delete_selection", editor_->selection());
    if (box_chosen_last_ && active_box_) editor_->delete_box(active_box_->first, active_box_->second), choose_box(std::nullopt, false);
    else if (chosen_object_) editor_->dissolve(editor_->with_object(*chosen_object_)), chosen_object_.reset();
    else return label_selection(labels::kUnlabeled);
    sync();
}

void CloudPage::label_selection(std::uint16_t wanted) {
    if (!editor_->labeling || (wanted != labels::kUnlabeled && !document_->classes().contains(wanted))) return;
    if (editor_->selected()) said_label(wanted ? "label_assign" : "label_clear", editor_->label_selection(wanted, panel_->own_object->isChecked()));
    last_smart_.reset(), sync();
}

void CloudPage::focus(const session::Points& points) {
    if (const auto bounds = editor_->bounds(points)) viewport_->focus(bounds->first, bounds->second);
}

void CloudPage::next_area() {
    session::Points found;
    if (!busy(tr_("review_next"), [&](const Report&) { found = editor_->next_unlabeled(panel_->gap->value()); })) return;
    if (found.empty()) return say(tr_("review_done"));
    editor_->select(found, Select::Replace), selection_chosen(), focus(found), sync();
    say(tr_("status_smart", {{"n", grouped(session::count(found))}}), 0);
}

void CloudPage::review(const char* what, const std::function<session::Points(const Report&)>& find) {
    session::Points found;
    if (!busy(tr_(what), [&](const Report& report) { found = find(report); })) return;
    editor_->select(found, Select::Replace, true), selection_chosen(), sync();
    say(tr_("status_filter", {{"n", grouped(editor_->selected())}}), 10000);
}

void CloudPage::propagate() {
    if (!document_->sequence() || !document_->sequence()->poses()) return say(tr_("frames_need_poses"));
    session::LabelEditor::Carried carried;
    const double radius = panel_->frame_radius->value();
    if (!host_.busy_cancellable(tr_("frames_propagate"), [&](const Report& report) { carried = editor_->propagate(radius, report, host_.stopped); }, "open_failed")) return;
    say(tr_("status_propagated", {{"n", grouped(carried.points)}, {"f", number(carried.frames)}}), 10000);
}

void CloudPage::choose_box(std::optional<std::pair<std::size_t, std::size_t>> box, bool look_at_it) {
    active_box_ = box, box_chosen_last_ = box.has_value();
    if (box) chosen_object_.reset();
    if (document_->sequence()) anchor_changed();
    fill_boxes(), draw_boxes();
    if (!box || !look_at_it) return;
    view::Bounds bounds;
    for (const auto& c : labels::corners(editor_->world_box(box->first, box->second))) bounds.add({c[0], c[1], c[2]});
    viewport_->focus(bounds.low, bounds.high);
}

void CloudPage::box_changed() {
    if (!active_box_) return;
    auto world = editor_->world_box(active_box_->first, active_box_->second);
    const bool tracked = world.extra.contains("score");
    for (std::size_t a = 0; a < 3; ++a) world.center[a] = panel_->box_fields[a]->value(), world.size[a] = panel_->box_fields[3 + a]->value();
    world.yaw = panel_->box_fields[6]->value() * M_PI / 180.0;
    editor_->set_box(active_box_->first, active_box_->second, world);
    sync();
    if (tracked) say(tr_("status_corrected"), 12000);
}

void CloudPage::said_boxes(const QString& text, const session::Made& made) {
    say(made.strays ? text + "  ·  " + tr_("status_stray", {{"n", number(made.strays)}}) : text, 10000);
}

void CloudPage::track(int direction) {
    if (!editor_ || !document_->sequence()) return;
    if (!document_->sequence()->poses()) return say(tr_("frames_need_poses"));
    if (editor_->shown().size() < 2) return say(tr_("show_range_hint"), 12000);
    auto_boxes_->set(track_settings());
    labels::AutoBoxSummary summary;
    if (!busy(tr_(direction > 0 ? "track" : "track_back"), [&](const Report& report) { summary = auto_boxes_->track(direction, report); })) return sync();
    active_box_.reset();
    say(summary.started ? tr_("status_tracked", {{"n", number(summary.followed)}, {"u", number(summary.unsure)}, {"l", number(summary.lost)}}) : tr_("track_none"), 14000);
    sync();
}

void CloudPage::track_again() {
    if (!active_box_ || !document_->frame(active_box_->first).boxes[active_box_->second].instance) return say(tr_("track_again_none"), 10000);
    if (editor_->shown().size() < 2) return say(tr_("show_range_hint"), 12000);
    auto_boxes_->set(track_settings());
    labels::AutoBoxSummary summary;
    const auto [frame, box] = *active_box_;
    if (!busy(tr_("track_again"), [&, f = frame, b = box](const Report& report) { summary = auto_boxes_->again(f, b, report); })) return sync();
    if (!summary.started) return say(tr_("track_again_empty"), 10000);
    say(tr_("status_tracked_again", {{"n", number(summary.followed)}, {"first", QString::fromStdString(document_->name(static_cast<std::size_t>(summary.first)))},
                                     {"last", QString::fromStdString(document_->name(static_cast<std::size_t>(summary.last)))}, {"u", number(summary.unsure)}, {"r", number(summary.released)}}), 14000);
    sync();
}

void CloudPage::edit_class(bool fresh) {
    auto& classes = document_->classes();
    const std::uint16_t wanted = fresh ? classes.next_free() : active_class_;
    if (!fresh && !classes.contains(wanted)) return;
    const auto answer = ask_class(this, tr_, classes, wanted, fresh, host_.unattended());
    if (!answer) return;
    {
        const session::LabelEditor::Step one(*editor_);
        apply_class(editor_->edit_classes(), *answer);
        active_class_ = answer->number;
    }
    sync(), show_active();
}

void CloudPage::remove_class() {
    if (!document_->classes().contains(active_class_) || document_->classes().size() < 2) return;
    const session::LabelEditor::Step one(*editor_);
    const QString name = QString::fromStdString(document_->classes().name(active_class_));
    editor_->edit_classes().remove(active_class_);
    say(tr_("class_removed", {{"name", name}}));
}

// ---- into other kinds of map

std::unique_ptr<session::VoxelEditor> CloudPage::voxels(double size, const std::set<std::uint16_t>& left_out, const Report& report) {
    session::VoxelBuilder builder(size, document_->classes(), left_out);
    const auto& shown = editor_->shown();
    for (std::size_t done = 0; done < shown.size(); ++done) {
        report(done, shown.size());
        const auto& frame = document_->frame(shown[done]);
        std::vector<double> xyz;
        std::vector<std::uint16_t> cls;
        xyz.reserve(3 * frame.size()), cls.reserve(frame.size());
        for (std::size_t p = 0; p < frame.size(); ++p) {
            if (frame.gone(p)) continue;
            const Eigen::Vector3d at = frame.world(p);
            xyz.insert(xyz.end(), {at[0], at[1], at[2]}), cls.push_back(frame.suggested(p) ? std::uint16_t{0} : frame.cls(p));
        }
        builder.add(xyz, cls);
    }
    return builder.finish();
}

std::set<std::uint16_t> CloudPage::ignored() const {
    std::set<std::uint16_t> out;
    for (const auto wanted : document_->classes().numbers())
        if (document_->classes().find(wanted)->role == labels::Role::Ignore) out.insert(wanted);
    return out;
}

bool CloudPage::make_voxels(double size, bool skip_ignored) {
    if (!editor_) return false;
    auto origin = std::make_shared<VoxelOrigin>();
    origin->page = this, origin->frames = editor_->shown(), origin->left_out = skip_ignored ? ignored() : std::set<std::uint16_t>();
    std::unique_ptr<session::VoxelEditor> made;
    if (!busy(tr_("to_voxels").remove("…"), [&](const Report& report) { made = voxels(size, origin->left_out, report); }, "menu_convert")) return false;
    host_.show_voxels(std::move(made), std::move(origin));
    return true;
}

bool CloudPage::make_grid(double size, double low, double high, bool empty_is_free) {
    if (!editor_) return false;
    std::unique_ptr<maps::GridMap> made;
    if (!busy(tr_("to_grid").remove("…"), [&](const Report& report) { made = std::make_unique<maps::GridMap>(voxels(size, {}, report)->plan(low, high, empty_is_free ? maps::kFree : maps::kUnknown)); }, "menu_convert")) return false;
    host_.show_grid(std::move(made));
    return true;
}

bool CloudPage::ask_size(double& size) {
    bool chosen = host_.unattended();
    if (!chosen) size = QInputDialog::getDouble(this, tr_("voxel_size_title"), tr_("voxel_size_cloud"), size, 1e-4, 1e3, 4, &chosen);
    return chosen;
}

void CloudPage::choose_voxels() {
    double size = 0.10;
    if (!ask_size(size)) return;
    QStringList names;
    for (const auto wanted : ignored()) names << QString::fromStdString(document_->classes().name(wanted));
    make_voxels(size, !names.isEmpty() && ask("convert_classes", tr_("convert_skip_ignored", {{"names", names.join(", ")}}) + "?"));
}

void CloudPage::choose_grid() {
    double size = 0.05;
    if (!ask_size(size)) return;
    const auto& bounds = viewport_->bounds();
    if (const auto band = ask_band(this, tr_, bounds.low[2], bounds.high[2], host_.unattended())) make_grid(size, band->low, band->high, band->empty_is_free);
}

bool CloudPage::apply_map(const session::VoxelEditor& map, const VoxelOrigin& origin) {
    if (!editor_) return false;
    session::Applied done;
    if (!busy(tr_("apply_to_points"), [&](const Report& report) { done = session::apply_map(*editor_, map, origin.frames, origin.left_out, report); }, "menu_convert")) return sync(), false;
    sync();
    if (done.relabeled) set_colour(Colour::Class);
    say(tr_("status_applied", {{"n", grouped(done.relabeled)}, {"d", grouped(done.removed)}, {"v", grouped(done.without_points)}}), 14000);
    return true;
}

}  // namespace mapbarber::app
