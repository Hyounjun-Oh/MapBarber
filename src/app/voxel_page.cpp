// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "voxel_page.hpp"

#include <map>
#include <iterator>
#include <QDir>
#include <QTimer>
#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLocale>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "cloud_page.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/maps/grid_map.hpp"

namespace mapbarber::app {

using session::Select;

namespace {

std::array<int, 3> colour_of(Tool tool, const std::array<int, 3>& label) {
    switch (tool) {
        case Tool::Delete: return {255, 38, 26};
        case Tool::Add: return {51, 255, 77};
        case Tool::Label: return label;
        case Tool::Smart: return {155, 123, 240};
        default: return {255, 51, 204};
    }
}
}  // namespace

// ---- panel

VoxelPanel::VoxelPanel(QWidget* parent) : Sections(parent) {
    constexpr const char *kGreen = "#4cc26a", *kViolet = "#9b7bf0", *kBlue = "#4a9cf5", *kPink = "#ff4fc8", *kGold = "#ffd126";
    auto* form = section("labels", "labels", kGreen, "voxel_labels_tip");
    by_class = check(form, "colour_by_class", true);
    protect = check(form, "label_protect", true, "label_protect_tip");
    form->addRow(classes = list(this, 2, 180));
    auto* row = new QHBoxLayout();
    row->addWidget(class_add = button(nullptr, "class_add", "role_add", "add"));
    row->addWidget(class_edit = button(nullptr, "class_edit", "button_class_edit"));
    row->addWidget(class_remove = button(nullptr, "class_remove", "button_class_remove", "danger", "class_remove_tip"));
    form->addRow(row);
    apply = button(form, "label_assign", "button_apply", "add", "label_assign_tip");
    apply->setMinimumHeight(32);
    clear = button(form, "label_clear", "button_tag_clear");
    select_class = button(form, "label_select_class", "button_select_class", "select");
    field(form, "purity", purity = spin(this, 0, 1, 0.6, 0.05, 2), "purity_tip");
    mixed = button(form, "select_mixed", "button_mixed", "select", "purity_tip");

    form = section("smart", "smart", kViolet, "smart_tip");
    field(form, "smart_mode", smart = choice(this));
    field(form, "smart_reach", reach = spin(this, 0.001, kFarthest, 5, 0.5));
    field(form, "smart_flatness", flatness = spin(this, 0.0001, kFarthest, 0.025, 0.005));
    field(form, "smart_bend", bend = spin(this, 1, 90, 30, 1, 1));
    stop_bends = check(form, "smart_stop_bends", true, "smart_stop_bends_tip");
    field(form, "smart_clearance", clearance = spin(this, 0, 10, 0.15, 0.05), "smart_clearance_tip");
    at_once = check(form, "smart_at_once", false);
    for (int k = 0; k < column_->count(); ++k) labeling_only_.push_back(column_->itemAt(k)->widget());

    form = section("brush", "brush", kBlue);
    field(form, "brush_size", brush = whole(this, 1, 31, 1), "brush_tip");
    brush->setSingleStep(2);
    form->addRow(text("brush_keys"));
    field(form, "work_plane", plane = spin(this, -kFarthest, kFarthest, 0, 0.05), "plane_tip");

    form = section("rectangle", "rectangle", kPink);
    front_only = check(form, "front_only", true);
    field(form, "depth_tolerance", tolerance = spin(this, 0, kFarthest, 0.10, 0.05));
    row = new QHBoxLayout();
    row->addWidget(delete_selection = button(nullptr, "delete_selection", "role_danger", "danger"));
    row->addWidget(clear_selection = button(nullptr, "clear_selection", "button_clear_selection"));
    form->addRow(row);

    form = section("islands", "islands", kPink);
    field(form, "island_size", island_size = whole(this, 1, 1'000'000, 20));
    islands = button(form, "select_islands", "button_islands_pick", "select", "islands_tip");

    add_box_section(*this, true, false);

    form = section("ruler", "ruler", kGold, "ruler_tip");
    snap = check(form, "ruler_snap", false);
    form->addRow(measured = new QLabel(this));
    measured->setWordWrap(true), measured->setTextInteractionFlags(Qt::TextSelectableByMouse);
    add_measurements(form, measurements, ruler_remove);
    ruler_clear = button(form, "ruler_clear", "button_ruler_clear");

    add_slice_sections(*this);
    auto* legend = text("voxel_legend");
    legend->setWordWrap(true), legend->setStyleSheet("color: gray;");
    column_->addWidget(legend);
    column_->addStretch(1);
    set_mode(false);
}

void VoxelPanel::set_texts(const Translator& tr) {
    Sections::set_texts(tr);
    classes->setHeaderLabels({tr("class_name"), tr("class_voxels")});
    set_entries(smart, {tr("smart_object"), tr("smart_plane"), tr("smart_surface")});
    brush->setSuffix(tr("cells")), island_size->setSuffix(tr("voxels_suffix"));
}

void VoxelPanel::set_mode(bool labeling) {
    for (auto* widget : labeling_only_) widget->setVisible(labeling);
}

void VoxelPanel::set_size(double resolution) {
    for (auto* field : {plane, tolerance}) field->setSingleStep(resolution);
    flatness->setValue(resolution / 2), flatness->setSingleStep(resolution / 2), clearance->setSingleStep(resolution);
}

// ---- page

VoxelPage::VoxelPage(Host host, const Translator& tr, QWidget* parent) : Page(std::move(host), tr, parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(viewport_ = new Viewport(this));
    panel_ = new VoxelPanel(this);
    ruler_ = std::make_unique<Ruler>(*viewport_, *panel_->measured, *panel_->measurements, *panel_->ruler_remove, tr_);
    active_ = new QLabel(viewport_);
    active_->setAttribute(Qt::WA_TransparentForMouseEvents);
    active_->setStyleSheet("QLabel { background-color: rgba(21, 23, 30, 225); border: 1px solid #4cc26a; border-radius: 8px; color: #f2f4f8; padding: 5px 10px; }");
    active_->move(12, 12);
    connect(viewport_, &Viewport::drew, this, [this] { host_.drew(); });
    connect(viewport_, &Viewport::failed, this, [this](const QString& why) { host_.fail("open_failed", why); }, Qt::QueuedConnection);
    connect(viewport_, &Viewport::clicked, this, &VoxelPage::touch);
    connect(viewport_, &Viewport::painted, this, &VoxelPage::brush);
    connect(viewport_, &Viewport::moved, this, &VoxelPage::hover);
    connect(viewport_, &Viewport::stroke_began, this, [this] { if (editor_) stroke_ = std::make_unique<session::VoxelEditor::Step>(*editor_); });
    connect(viewport_, &Viewport::stroke_ended, this, [this] { stroke_.reset(), sync(); });
    connect(viewport_, &Viewport::right_clicked, this, [this](const QPointF& at) {
        if (!editor_ || tool() == Tool::View || editor_->selected().empty()) return;
        const std::size_t gone = editor_->select(editor_->target(viewport_->ray(at), panel_->brush->value()), Select::Remove);
        host_.say(tr_("status_deselected", {{"n", grouped(gone)}}), 8000), sync();
    });
    connect(viewport_, &Viewport::rectangle, this, [this](const QPointF& a, const QPointF& b, bool take_back) {
        if (!editor_) return;
        const auto found = editor_->in_rectangle(viewport_->camera(), viewport_->width(), viewport_->height(), {a.x(), a.y()}, {b.x(), b.y()}, panel_->front_only->isChecked(), panel_->tolerance->value());
        editor_->select(found, take_back ? Select::Remove : Select::Add);
        host_.say(tr_("status_rectangle", {{"n", grouped(found.size())}, {"t", grouped(editor_->selected().size())}}), 8000), sync();
    });
    guides_ = new Guides(*viewport_, *panel_, tr_, {[this] { return editor_ != nullptr; }, [this] { return editor_->bounds(); },
                                                    [this](const session::Clip& clip) {
                                                        editor_->set_clip(clip), shown_ = editor_->visible_count();
                                                        return sync(), editor_->voxels().size() - shown_;
                                                    }, host_.say}, this);
    counts_.setSingleShot(true), counts_.setInterval(120), connect(&counts_, &QTimer::timeout, this, &VoxelPage::count_classes);
    connect_panel();
    set_texts();
}

VoxelPage::~VoxelPage() { stroke_.reset(); }

void VoxelPage::set_texts() {
    panel_->set_texts(tr_), guides_->set_texts();
    ruler_->draw();
    if (editor_) fill_classes();
    show_active();
}

void VoxelPage::connect_panel() {
    auto& p = *panel_;
    const auto on = [this](QPushButton* button, auto work) { connect(button, &QPushButton::clicked, this, [this, work] { if (editor_) work(), sync(); }); };
    connect(p.by_class, &QCheckBox::toggled, this, [this] { apply_look(); });
    connect(p.protect, &QCheckBox::toggled, this, [this](bool wanted) { if (editor_) editor_->protect = wanted, show_active(); });
    connect(p.classes, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) { if (item && item->data(0, Qt::UserRole).toInt()) set_active(static_cast<std::uint16_t>(item->data(0, Qt::UserRole).toInt())); });
    const auto change_class = [this](bool fresh) {
        const std::uint16_t wanted = fresh ? editor_->classes().next_free() : active_class_;
        if (!fresh && !editor_->classes().contains(wanted)) return;
        const auto answer = ask_class(this, tr_, editor_->classes(), wanted, fresh, host_.unattended());
        if (!answer) return;
        const session::VoxelEditor::Step one(*editor_);
        apply_class(editor_->edit_classes(), *answer), active_class_ = answer->number;
    };
    on(p.class_add, [change_class] { change_class(true); });
    on(p.class_edit, [change_class] { change_class(false); });
    connect(p.classes, &QTreeWidget::itemDoubleClicked, this, [this, change_class] { change_class(false), sync(); });
    on(p.class_remove, [this] {
        if (!editor_->classes().contains(active_class_) || editor_->classes().size() < 2) return;
        const session::VoxelEditor::Step one(*editor_);
        host_.say(tr_("class_removed", {{"name", QString::fromStdString(editor_->classes().name(active_class_))}}), 8000);
        editor_->edit_classes().remove(active_class_);
    });
    on(p.apply, [this] { label_selection(active_class_); });
    on(p.clear, [this] { label_selection(labels::kUnlabeled); });
    const auto chosen = [this] { host_.say(tr_("status_filter", {{"n", grouped(editor_->selected().size())}}), 10000); };
    on(p.select_class, [this, chosen] { editor_->select(editor_->with_class(active_class_), Select::Replace, true), chosen(); });
    on(p.mixed, [this, chosen] { editor_->select(editor_->mixed(panel_->purity->value()), Select::Replace, true), chosen(); });

    connect(p.brush, &QSpinBox::valueChanged, this, [this] { viewport_->set_marker({}); });
    on(p.delete_selection, [this] { erase(); });
    on(p.clear_selection, [this] { editor_->clear_selection(); });
    on(p.islands, [this] {
        std::pair<session::Keys, std::size_t> found;
        const auto most = static_cast<std::size_t>(panel_->island_size->value());
        if (!host_.busy(tr_("select_islands"), [&](const Host::Report&) { found = editor_->islands(most); }, "open_failed")) return;
        editor_->select(found.first, Select::Replace);
        host_.say(tr_("status_islands", {{"n", grouped(found.second)}, {"m", grouped(editor_->selected().size())}}), 10000);
    });

    on(p.box_from_selection, [this] {
        if (editor_->selected().empty()) return;
        const auto [low, high] = *editor_->selected().bounds();
        const double size = editor_->resolution();
        guides_->set_box(Eigen::Vector3d(low[0], low[1], low[2]) * size, Eigen::Vector3d(high[0] + 1, high[1] + 1, high[2] + 1) * size);
    });
    on(p.box_select, [this, chosen] {
        panel_->show_box->setChecked(true);
        const auto [low, high] = guides_->box();
        editor_->select(editor_->in_box(low, high), Select::Add), chosen();
    });
    on(p.box_delete, [this] {
        panel_->show_box->setChecked(true);
        const auto [low, high] = guides_->box();
        said_edit("box_delete", editor_->edit({}, editor_->in_box(low, high)));
    });
    on(p.box_fill, [this] {
        panel_->show_box->setChecked(true);
        const auto [low, high] = guides_->box();
        const double cells = editor_->cells_in_box(low, high);
        if (cells == 0) return host_.say(tr_("status_box_empty"), 8000);
        if (cells > session::VoxelEditor::kMostFilled) return host_.say(tr_("box_too_large", {{"n", QString::number(cells, 'f', 0)}}), 12000);
        said_edit("box_fill", editor_->fill_box(low, high));
    });

    on(p.ruler_clear, [this] { ruler_->clear(); });
}

void VoxelPage::show_map(std::unique_ptr<session::VoxelEditor> editor, std::shared_ptr<VoxelOrigin> origin) {
    origin_ = std::move(origin);
    stroke_.reset(), counts_.stop();
    viewport_->show_voxels(nullptr), ruler_->clear();
    editor_ = std::move(editor);
    if (!editor_) return;
    {
        const QSignalBlocker quiet(panel_->protect);
        panel_->protect->setChecked(true);
    }
    guides_->reset(editor_->resolution());
    panel_->set_size(editor_->resolution()), ruler_->cell = editor_->resolution();
    const auto keys = editor_->voxels().keys();
    if (!keys.empty()) {  // colours span the heights most voxels lie at
        std::vector<double> heights;
        for (std::size_t k = 0; k < keys.size(); k += 1 + keys.size() / 200'000) heights.push_back(editor_->centre(keys[k])[2]);
        std::sort(heights.begin(), heights.end());
        const auto at = [&](double share) { return heights[static_cast<std::size_t>(share * static_cast<double>(heights.size() - 1))]; };
        heights_ = {at(0.005), std::max(at(0.995), at(0.005) + editor_->resolution())};
    }
    const auto numbers = editor_->classes().numbers();
    active_class_ = numbers.empty() ? std::uint16_t{1} : numbers.front();
    viewport_->show_voxels(editor_.get());
    editor_->take_changes();
    edit_tool_ = Tool::View, panel_->set_mode(false), set_tool(Tool::View);
    fill_classes(), apply_look();
    look("iso");
    sync();
    offer_recovery();
}

// ---- the safety copy: the map as it is, as an octree with its labels, in a folder of the cache named after its path

void VoxelPage::write_recovery() {
    if (host_.is_busy() || stroke_) return QTimer::singleShot(2000, this, &VoxelPage::write_recovery);  // as soon as that is done
    if (!editor_ || path().isEmpty() || !editor_->dirty() || editor_->voxels().empty()) return;
    try {
        const QString folder = recovery_folder_of(path());
        QDir().mkpath(folder);
        editor_->write((folder + "/map.ot").toStdString());
        say(tr_("status_map_autosaved"), 3000);
    } catch (const std::exception& problem) {
        qWarning("no recovery copy: %s", problem.what());  // a full disk must not interrupt the work
    }
}

void VoxelPage::offer_recovery() {
    const QString folder = recovery_folder_of(path());
    if (folder.isEmpty() || !QFileInfo(folder + "/map.ot").isFile()) return;
    if (!ask("recover_map_title", tr_("recover_map_text"))) return remove_recovery();
    const bool done = busy(tr_("recover_map_title"), [&](const Host::Report&) {
        const auto copy = session::VoxelEditor::open((folder + "/map.ot").toStdString());
        const auto now = editor_->voxels().keys(), then = copy->voxels().keys();
        std::vector<std::int64_t> add, remove;
        std::set_difference(then.begin(), then.end(), now.begin(), now.end(), std::back_inserter(add));
        std::set_difference(now.begin(), now.end(), then.begin(), then.end(), std::back_inserter(remove));
        std::map<std::uint16_t, std::vector<std::int64_t>> classes;  // voxels whose class is another in the copy
        for (const auto key : then)
            if (const auto cls = copy->labels().get(key); cls != editor_->labels().get(key)) classes[cls].push_back(key);
        const bool labeling = std::exchange(editor_->labeling, true), protect = std::exchange(editor_->protect, false);
        {
            const session::VoxelEditor::Step one(*editor_);  // everything comes back as one step, which can be undone
            editor_->edit_classes() = copy->classes();
            editor_->edit(add, remove);
            for (const auto& [cls, keys] : classes) editor_->label(keys, cls);
        }
        editor_->labeling = labeling, editor_->protect = protect;
    });
    if (done) fill_classes(), sync();
}

void VoxelPage::sync() {
    if (!editor_) return;
    const auto changes = editor_->take_changes();
    viewport_->redraw(changes.chunks);
    if (changes.classes) fill_classes();
    if (!changes.chunks.empty() || changes.classes) counts_.start();
    host_.changed();
}

QString VoxelPage::summary() const {
    if (!editor_) return {};
    const auto [added, removed] = editor_->changes();
    const std::size_t shown = editor_->clip().everything() ? editor_->voxels().size() : shown_;
    return tr_("voxel_counts", {{"n", grouped(editor_->voxels().size())}, {"v", grouped(shown)}, {"a", grouped(added)}, {"r", grouped(removed)}, {"s", grouped(editor_->selected().size())},
                                {"res", QString::number(editor_->resolution(), 'g', 6)}});
}

bool VoxelPage::save() {
    if (!editor_) return false;
    return editor_->path().empty() ? save_as() : save_to(path());
}

bool VoxelPage::save_as() {
    if (!editor_) return false;
    const QString wanted = QFileDialog::getSaveFileName(this, tr_("save_as"), editor_->path().empty() ? host_.directory() + "/map.bt" : path(),
                                                        "OctoMap binary (*.bt);;OctoMap full (*.ot);;Voxel archive (*.npz);;PCD point cloud (*.pcd);;PLY point cloud (*.ply);;LAS point cloud (*.las);;XYZ text (*.xyz);;CSV text (*.csv);;NumPy array (*.npy)");
    if (wanted.isEmpty()) return false;
    QStringList lost;  // what the format cannot hold is said before anything is written
    for (const auto& what : editor_->losses(wanted.toStdString())) lost << "· " + tr_(("loss_" + what).c_str());
    if (origin_ && !said_points_) lost << "· " + tr_("loss_points");  // made from points: their labels and fields stay in the tab only (once a map)
    if (!lost.isEmpty() && !ask("loss_title", tr_("loss_intro", {{"format", "." + QFileInfo(wanted).suffix()}}) + "\n\n" + lost.join("\n") + "\n\n" + tr_("loss_save") + "?")) return false;
    said_points_ = said_points_ || origin_ != nullptr;
    return save_to(wanted);
}

bool VoxelPage::save_to(const QString& wanted) {
    if (!editor_ || wanted.isEmpty()) return false;
    const std::filesystem::path path(wanted.toStdString());
    const auto format = io::format_of_extension(path);
    const bool map = format == io::Format::Bt || format == io::Format::Ot || format == io::Format::Npz;
    if (editor_->voxels().empty()) return host_.fail("save_failed", tr_("empty_map")), false;
    QString note;
    if (!busy(tr_("saving", {{"name", QString::fromStdString(path.filename().string())}}), [&](const Host::Report&) { note = host_.backup(wanted), map ? editor_->save(path) : editor_->write(path); }, "save_failed")) return false;
    host_.remember(wanted);
    if (map) remove_recovery();  // it is on disk now
    say(tr_("status_saved", {{"path", wanted}}) + (note.isEmpty() ? QString() : "  ·  " + note), 10000);
    sync();
    return true;
}

// ---- into other kinds of map

bool VoxelPage::make_grid(double low, double high, bool empty_is_free) {
    if (!editor_) return false;
    std::unique_ptr<maps::GridMap> made;
    if (!busy(tr_("to_grid").remove("…"), [&](const Host::Report&) { made = std::make_unique<maps::GridMap>(editor_->plan(low, high, empty_is_free ? maps::kFree : maps::kUnknown)); }, "menu_convert")) return false;
    host_.show_grid(std::move(made));
    return true;
}

bool VoxelPage::can_give_back() const { return origin_ && origin_->page; }

bool VoxelPage::give_back() {
    if (!can_give_back()) return false;
    const auto changed = editor_->labels().edited().size();
    if (changed && !ask("apply_to_points", tr_("relabel_back", {{"n", grouped(changed)}}))) return false;
    CloudPage* page = origin_->page;
    if (!page->apply_map(*editor_, *origin_)) return false;
    host_.bring_up(page);
    return true;
}

std::vector<Extra> VoxelPage::extras() {
    return {{Extra::Menu::Convert, "to_grid", nullptr, {}, [this] {
                 if (editor_->voxels().empty()) return;
                 const auto bounds = editor_->bounds();
                 if (const auto band = ask_band(this, tr_, bounds.low[2], bounds.high[2], host_.unattended())) make_grid(band->low, band->high, band->empty_is_free);
             }},
            {Extra::Menu::Convert, "apply_to_points", nullptr, {}, [this] { give_back(); }, can_give_back()}};
}

std::vector<ToolInfo> VoxelPage::tools() const {
    std::vector<ToolInfo> out = {{Tool::View, "tool_view", "tool_view", "H"}, {Tool::Select, "tool_select", "tool_select", "V"}};
    if (labeling()) out.insert(out.end(), {{Tool::Label, "tool_label", "tool_label", "B"}, {Tool::Smart, "tool_smart", "tool_smart", "W"}});
    else out.insert(out.end(), {{Tool::Delete, "tool_delete", "tool_delete", "E"}, {Tool::Add, "tool_add", "tool_add", "B"}});
    out.push_back({Tool::Measure, "tool_measure", "tool_measure", "I"});
    return out;
}

void VoxelPage::choose_class(int n) {
    const auto numbers = editor_->classes().numbers();
    if (static_cast<std::size_t>(n) <= numbers.size()) set_active(numbers[static_cast<std::size_t>(n - 1)]), label_selection(active_class_);
}

// ---- look

void VoxelPage::look(const char* name) {
    if (editor_ && !editor_->voxels().empty()) viewport_->set_bounds(editor_->bounds());
    for (const auto& view : views())
        if (std::string_view(view.name) == name) viewport_->look_from(view.direction, view.up);
}

void VoxelPage::apply_look() {
    Look look = viewport_->look();
    look.colour = labeling() && panel_->by_class->isChecked() ? Colour::Class : Colour::Height;
    look.height = heights_, look.point_size = 3.0f;
    viewport_->set_look(look);
}

// ---- tools

void VoxelPage::set_tool(Tool tool) {
    viewport_->set_tool(tool), viewport_->set_marker({});
    show_active(), host_.changed();
}

void VoxelPage::set_labeling(bool on) {
    if (!editor_ || editor_->labeling == on) return;
    editor_->labeling = on;
    const Tool now = tool();
    if (on) edit_tool_ = now, set_tool(now == Tool::Delete || now == Tool::Add ? Tool::Label : now);
    else set_tool(edit_tool_);
    panel_->set_mode(on), apply_look();
    viewport_->redraw([&] { const auto all = editor_->voxels().chunks(); return std::set<maps::ChunkId>(all.begin(), all.end()); }());
    host_.say(tr_(on ? "label_mode_on" : "label_mode_off"), 6000);
    show_active(), counts_.start(), host_.changed();
}

void VoxelPage::said_edit(const char* what, session::VoxelEditor::Edited result) {
    host_.say(result.added || result.removed ? tr_("status_edit", {{"what", tr_(what)}, {"a", grouped(result.added)}, {"r", grouped(result.removed)}}) : tr_("status_no_change", {{"what", tr_(what)}}), 8000);
}

void VoxelPage::said_label(const char* what, const session::LabelEditor::Labeled& result) {
    QString text = result.changed ? tr_("status_labeled", {{"what", tr_(what)}, {"n", grouped(result.changed)}}) : tr_("status_no_change", {{"what", tr_(what)}});
    if (result.kept) text += "  ·  " + tr_("status_protected", {{"n", grouped(result.kept)}});
    host_.say(text, 8000);
}

void VoxelPage::touch(const QPointF& at, Qt::KeyboardModifiers modifiers) {
    if (!editor_ || tool() == Tool::View) return;
    if (tool() == Tool::Measure) {
        if (const auto point = surface(at)) host_.say(ruler_->click(*point, modifiers), 0);
        return;
    }
    const bool take_back = modifiers & Qt::ControlModifier;
    if (labeling() && (modifiers & Qt::AltModifier)) {  // the class under the cursor becomes the active one
        if (const auto hit = editor_->pick(viewport_->ray(at)); hit && editor_->labels().get(hit->key)) set_active(editor_->labels().get(hit->key));
        return;
    }
    if (tool() == Tool::Smart) return smart_click(at, take_back);
    const auto keys = editor_->target(viewport_->ray(at), panel_->brush->value(), tool() == Tool::Add, panel_->plane->value());
    if (keys.empty()) return;
    if (tool() == Tool::Select) editor_->select(keys, take_back ? Select::Remove : Select::Add);
    else if (tool() == Tool::Delete) said_edit("tool_delete", editor_->edit({}, keys));
    else if (tool() == Tool::Add) said_edit("tool_add", editor_->edit(keys, {}));
    else said_label("tool_label", editor_->label(keys, take_back ? labels::kUnlabeled : active_class_));
    sync(), hover(at);
}

void VoxelPage::brush(const QPointF& at, bool take_back) {
    if (!editor_) return;
    const auto keys = editor_->target(viewport_->ray(at), panel_->brush->value());
    if (keys.empty()) return;
    if (tool() == Tool::Label) editor_->label(keys, take_back ? labels::kUnlabeled : active_class_);
    else if (tool() == Tool::Delete) { if (!take_back) editor_->edit({}, keys); }
    else editor_->select(keys, take_back ? Select::Remove : Select::Add);
    sync();
}

std::optional<Eigen::Vector3d> VoxelPage::surface(const QPointF& at) const {
    const auto ray = viewport_->ray(at);
    const auto hit = editor_->pick(ray);
    if (!hit) return std::nullopt;
    return panel_->snap->isChecked() ? editor_->centre(hit->key) : Eigen::Vector3d(ray.origin + ray.direction * hit->distance);
}

void VoxelPage::hover(const QPointF& at) {
    if (!editor_ || tool() == Tool::View || at.x() < 0) return viewport_->set_marker({});
    std::vector<Line> marker;
    const double size = editor_->resolution();
    const auto around = [&](const session::Keys& keys, std::array<int, 3> rgb) {
        view::Bounds bounds;
        for (const auto key : keys) bounds.add(editor_->centre(key));
        const Eigen::Vector3d half = Eigen::Vector3d::Constant(size * 0.54);
        add_box(marker, bounds.low - half, bounds.high + half, rgb, 2.0f);
        return bounds.centre();
    };
    if (tool() == Tool::Measure) {
        const auto point = surface(at);
        if (point) {
            around({editor_->pick(viewport_->ray(at))->key}, {255, 209, 38});
            host_.say(ruler_->hover(*point, QApplication::keyboardModifiers()), 0);
        }
    } else if (const auto keys = editor_->target(viewport_->ray(at), panel_->brush->value(), tool() == Tool::Add, panel_->plane->value()); !keys.empty()) {
        const Eigen::Vector3d middle = around(keys, colour_of(tool(), editor_->classes().rgb(active_class_)));
        host_.say(tr_.numbers("status_hover", {{"x", middle[0]}, {"y", middle[1]}, {"z", middle[2]}}), 0);
    }
    viewport_->set_marker(std::move(marker));
}

void VoxelPage::smart_click(const QPointF& at, bool take_back) {
    const auto hit = editor_->pick(viewport_->ray(at));
    if (!hit) return;
    session::VoxelSmart options;
    options.mode = static_cast<session::Smart>(std::max(panel_->smart->currentIndex(), 0));
    options.reach = panel_->reach->value(), options.flatness = panel_->flatness->value(), options.bend = panel_->bend->value();
    options.clearance = panel_->clearance->value(), options.stop_bends = panel_->stop_bends->isChecked();
    session::VoxelEditor::Found found;
    if (!host_.busy(tr_("smart"), [&](const Host::Report&) { found = editor_->smart(hit->key, options); }, "open_failed")) return;
    using Why = session::SmartResult::Why;
    if (found.why == Why::TooMany) return host_.say(tr_("smart_too_many", {{"n", grouped(found.near)}}), 8000);
    if (found.why == Why::Protected) return host_.say(tr_("status_protected", {{"n", "1"}}), 6000);
    if (panel_->at_once->isChecked() && !take_back) {
        said_label("tool_smart", editor_->label(found.keys, active_class_));
    } else {
        editor_->select(found.keys, take_back ? Select::Remove : Select::Add);
        host_.say(tr_("status_smart", {{"n", grouped(found.keys.size())}}), 0);
    }
    sync();
}

void VoxelPage::escape() {
    if (ruler_->cancel()) return;
    if (tool() != Tool::View) return set_tool(Tool::View);
    if (editor_) editor_->clear_selection(), sync();
}

void VoxelPage::erase() {
    if (!editor_) return;
    if (labeling()) return label_selection(labels::kUnlabeled);
    if (!editor_->selected().empty()) said_edit("delete_selection", editor_->delete_selection());
    sync();
}

void VoxelPage::label_selection(std::uint16_t wanted) {
    if (!labeling() || editor_->selected().empty() || (wanted && !editor_->classes().contains(wanted))) return;
    if (wanted) set_active(wanted);
    said_label(wanted ? "label_assign" : "label_clear", editor_->label_selection(wanted)), sync();
}

void VoxelPage::adjust(int step) { panel_->brush->stepBy(step); }

// ---- classes

void VoxelPage::set_active(std::uint16_t wanted) {
    if (!editor_ || !editor_->classes().contains(wanted)) return;
    active_class_ = wanted;
    const QSignalBlocker quiet(panel_->classes);
    for (int row = 0; row < panel_->classes->topLevelItemCount(); ++row)
        if (panel_->classes->topLevelItem(row)->data(0, Qt::UserRole).toInt() == wanted) panel_->classes->setCurrentItem(panel_->classes->topLevelItem(row));
    show_active();
}

void VoxelPage::show_active() {
    active_->setVisible(labeling());
    if (!labeling()) return;
    const auto rgb = editor_->classes().rgb(active_class_);
    active_->setText(QString("<span style='color: rgb(%1,%2,%3); font-size: 15px;'>■</span>&nbsp; <b>%4</b>&nbsp;&nbsp; %5").arg(rgb[0]).arg(rgb[1]).arg(rgb[2])
                         .arg(tr_("class_active", {{"name", QString::fromStdString(editor_->classes().name(active_class_)).toHtmlEscaped()}}), editor_->protect ? "<img src=':/icons/shield.png' width='14' height='14'> " + tr_("label_protect") : QString()));
    active_->adjustSize();
}

void VoxelPage::fill_classes() {
    const auto& classes = editor_->classes();
    if (!classes.contains(active_class_) && classes.size()) active_class_ = classes.numbers().front();
    {
        const QSignalBlocker quiet(panel_->classes);
        panel_->classes->clear();
        auto numbers = classes.numbers();
        numbers.insert(numbers.begin(), labels::kUnlabeled);
        for (const auto number : numbers) {
            auto* item = new QTreeWidgetItem({number ? QString::fromStdString(classes.name(number)) : tr_("class_unlabeled")});
            item->setIcon(0, swatch(classes.rgb(number))), item->setData(0, Qt::UserRole, static_cast<int>(number)), item->setToolTip(0, QString::number(number));
            item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            panel_->classes->addTopLevelItem(item);
            if (number == active_class_) panel_->classes->setCurrentItem(item);
        }
    }
    viewport_->set_classes(classes, {});
    show_active(), counts_.start();
}

void VoxelPage::count_classes() {
    if (!editor_ || stroke_) return;
    shown_ = editor_->visible_count();
    if (labeling()) {
        std::map<int, std::size_t> counts;
        for (const auto id : editor_->voxels().chunks()) maps::KeySet::each(id, *editor_->voxels().chunk(id), [&](std::int64_t key) { ++counts[editor_->labels().get(key)]; });
        const QSignalBlocker quiet(panel_->classes);
        for (int row = 0; row < panel_->classes->topLevelItemCount(); ++row) {
            auto* item = panel_->classes->topLevelItem(row);
            const auto found = counts.find(item->data(0, Qt::UserRole).toInt());
            item->setText(1, found == counts.end() ? QString() : grouped(found->second));
        }
    }
    host_.changed();
}

}  // namespace mapbarber::app
