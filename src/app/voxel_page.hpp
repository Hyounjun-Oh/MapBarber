// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The page for voxel maps (voxel_editor.py): an editor of voxels tied to view, mouse and its own panel. Two modes, as
// in the Python version: editing (select, delete, add) and labeling (label brush, smart pick, classes).
#pragma once

#include <memory>

#include "mapbarber/session/voxel_editor.hpp"
#include "guides.hpp"
#include "page.hpp"
#include "panel.hpp"
#include "ruler.hpp"
#include "viewport.hpp"

namespace mapbarber::app {

class VoxelPanel : public Sections, public GuideControls {
public:
    explicit VoxelPanel(QWidget* parent = nullptr);
    void set_texts(const Translator& tr) override;
    void set_mode(bool labeling);                  // which sections are there
    void set_size(double resolution);              // numbers step by a voxel

    // labels
    QCheckBox *by_class, *protect, *stop_bends, *at_once;
    QTreeWidget* classes;
    QPushButton *class_add, *class_edit, *class_remove, *apply, *clear, *select_class, *mixed;
    QDoubleSpinBox *purity, *reach, *flatness, *bend, *clearance;
    QComboBox* smart;
    // editing
    QSpinBox *brush, *island_size;
    QDoubleSpinBox *plane, *tolerance;
    QCheckBox *front_only, *snap;
    QPushButton *delete_selection, *clear_selection, *islands;
    QLabel* measured;
    QListWidget* measurements;
    QPushButton *ruler_clear, *ruler_remove;

private:
    std::vector<QWidget*> labeling_only_;
};

class VoxelPage : public Page {
    Q_OBJECT
public:
    VoxelPage(Host host, const Translator& tr, QWidget* parent);
    ~VoxelPage() override;

    void show_map(std::unique_ptr<session::VoxelEditor> editor, std::shared_ptr<VoxelOrigin> origin = {});  // once, right after making the page
    session::VoxelEditor* editor() noexcept { return editor_.get(); }
    Viewport& viewport() noexcept { return *viewport_; }
    VoxelPanel& panel() noexcept { return *panel_; }
    QWidget& side() override { return *panel_; }
    const char* kind() const override { return "kind_voxel"; }
    QString path() const override { return editor_ ? QString::fromStdString(editor_->path().string()) : QString(); }
    QString title() const override { return editor_ && !editor_->path().empty() ? QString::fromStdString(editor_->path().filename().string()) : tr_("untitled"); }
    bool dirty() const override { return editor_ && editor_->dirty(); }
    bool can_undo() const override { return editor_ && editor_->can_undo(); }
    bool can_redo() const override { return editor_ && editor_->can_redo(); }
    void set_texts() override;
    QString summary() const override;
    void hold(bool on) override { viewport_->hold(on), viewport_->update(); }
    bool loading() const override { return viewport_->loading(); }
    bool save() override;
    void write_recovery() override;               // a copy of the unsaved map, every minute
    void remove_recovery() override { remove_recovery_folder(recovery_folder_of(path())); }
    void offer_recovery();                        // of a copy a crash left behind
    bool save_as() override;
    bool save_to(const QString& path);             // point formats are written, the others become this document's file
    // Seen from above between two heights, as a grid in a tab of its own.
    bool make_grid(double low, double high, bool empty_is_free);
    bool can_give_back() const;                    // the points this map was made from are still open
    bool give_back();                              // what was changed here, to those points

    Tool tool() const override { return viewport_->tool(); }
    void set_tool(Tool tool) override;
    std::vector<ToolInfo> tools() const override;
    std::vector<Extra> extras() override;
    bool has_label_mode() const override { return true; }
    bool labeling() const override { return editor_ && editor_->labeling; }
    void set_labeling(bool on) override;
    void look(const char* view) override;
    void zoom(double factor) override { viewport_->zoom(factor); }
    QImage picture() override { return viewport_->grabFramebuffer(); }
    const char* controls() const override { return "controls_voxel"; }
    void undo() override { if (editor_) editor_->undo(), sync(); }
    void redo() override { if (editor_) editor_->redo(), sync(); }
    void escape() override;
    void erase() override;                         // the selected voxels, or while labeling only their labels
    void selection_back() override { editor_->selection_back(), sync(); }
    void select_all() override { editor_->select_all(), sync(); }
    void invert_selection() override { editor_->invert_selection(), sync(); }
    void clear_selection() override { editor_->clear_selection(), sync(); }
    void apply() override { label_selection(active_class_); }
    void choose_class(int n) override;
    void toggle_protect() override { panel_->protect->toggle(); }
    void adjust(int step) override;
    void label_selection(std::uint16_t number);
    void set_active(std::uint16_t number);
    std::uint16_t active() const noexcept { return active_class_; }
    void sync();                                   // draws what the editor changed

private:
    void connect_panel();
    void touch(const QPointF& at, Qt::KeyboardModifiers modifiers);
    void brush(const QPointF& at, bool take_back);
    void hover(const QPointF& at);
    std::optional<Eigen::Vector3d> surface(const QPointF& at) const;  // for the ruler
    void smart_click(const QPointF& at, bool take_back);
    void said_edit(const char* what, session::VoxelEditor::Edited result);
    void said_label(const char* what, const session::LabelEditor::Labeled& result);
    void apply_look();
    void fill_classes();
    void count_classes();
    void show_active();

    Viewport* viewport_;
    VoxelPanel* panel_;
    Guides* guides_;
    QLabel* active_;
    std::unique_ptr<Ruler> ruler_;
    std::unique_ptr<session::VoxelEditor> editor_;
    std::shared_ptr<VoxelOrigin> origin_;
    bool said_points_ = false;  // that saving leaves the link to the original points behind
    std::unique_ptr<session::VoxelEditor::Step> stroke_;
    std::uint16_t active_class_ = 1;
    Tool edit_tool_ = Tool::View;                  // to go back to after labeling
    std::pair<double, double> heights_{0, 1};
    std::size_t shown_ = 0;                        // visible voxels, while something is hidden
    QTimer counts_;
};

}  // namespace mapbarber::app
