// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The tab for points: a point cloud, a folder of frames or a sequence of a dataset. What labeling and editing mean
// lives in session::LabelEditor; here its functions are tied to mouse, keys and panel, and the result is drawn.
#pragma once

#include <QPointer>
#include <QWidgetAction>
#include <set>
#include <unordered_map>

#include "guides.hpp"
#include "mapbarber/labels/auto_boxes.hpp"
#include "mapbarber/session/commands.hpp"
#include "mapbarber/session/label_editor.hpp"
#include "mapbarber/session/voxel_editor.hpp"
#include "page.hpp"
#include "panel.hpp"
#include "ruler.hpp"
#include "timeline.hpp"

namespace mapbarber::app {

struct VoxelOrigin {
    QPointer<CloudPage> page;                     // null once that tab is closed
    std::vector<std::size_t> frames;
    std::set<std::uint16_t> left_out;
};

class CloudPage : public Page {
    Q_OBJECT
public:
    CloudPage(Host host, const Translator& tr, QWidget* parent);
    ~CloudPage() override;
    void show_document(std::unique_ptr<session::Document> document);  // once, right after making the page

    session::Document* document() const noexcept { return document_.get(); }
    session::LabelEditor* editor() const noexcept { return editor_.get(); }
    Viewport& viewport() noexcept { return *viewport_; }
    Panel& panel() noexcept { return *panel_; }
    QDoubleSpinBox& radius() noexcept { return *radius_; }

    QWidget& side() override { return *panel_; }
    const char* kind() const override { return "kind_cloud"; }
    const char* side_title() const override { return labeling() ? "labels" : "kind_cloud"; }
    QString path() const override { return document_ ? QString::fromStdString(document_->path()) : QString(); }
    QString title() const override { return document_ ? QString::fromStdString(document_->title()) : QString(); }
    bool dirty() const override { return editor_ && editor_->dirty(); }
    bool can_undo() const override { return editor_ && editor_->can_undo(); }
    bool can_redo() const override { return editor_ && editor_->can_redo(); }
    QString summary() const override;
    void set_texts() override;
    void hold(bool on) override { viewport_->hold(on), viewport_->update(); }
    bool loading() const override { return viewport_->loading(); }
    bool save() override;
    bool save_as() override;
    bool can_save_as() const override { return single(); }
    void undo() override { editor_->undo(), sync(); }
    void redo() override { editor_->redo(), sync(); }
    void write_recovery() override;               // also called every minute
    void remove_recovery() override;
    QString recovery_folder() const;
    std::vector<ToolInfo> tools() const override;
    Tool tool() const override { return viewport_->tool(); }
    void set_tool(Tool tool) override;
    std::vector<QAction*> tool_widgets() override { return {brush_}; }
    std::vector<Extra> extras() override;
    bool has_label_mode() const override { return single(); }
    bool labeling() const override { return !editor_ || editor_->labeling; }
    // Labels the points, or edits the points themselves (single clouds only: frames of a sequence are never changed).
    void set_labeling(bool on) override;
    void escape() override;
    void erase() override;                        // labels, or while editing the selected points
    void selection_back() override { editor_->selection_back(), sync(); }
    void select_all() override { editor_->select_all(), selection_chosen(), sync(); }
    void invert_selection() override { editor_->invert_selection(), selection_chosen(), sync(); }
    void clear_selection() override { editor_->clear_selection(), sync(); }
    void apply() override { label_selection(active_class_); }
    void choose_class(int n) override;
    void toggle_protect() override { panel_->rule->setCurrentIndex(panel_->rule->currentIndex() == 1 ? 0 : 1); }
    void adjust(int step) override;
    void look(const char* view) override;
    void zoom(double factor) override { viewport_->zoom(factor); }
    QImage picture() override { return viewport_->grabFramebuffer(); }
    const char* controls() const override { return "controls_cloud"; }

    // A request of a language model (MCP, see mcp_link.hpp): one tool run on this document, in the window's own
    // thread, with the waiting dialog when it takes long; what it changed is drawn. Refused while a stroke is being
    // drawn or other work is going on. `allowed`: what the model may do besides looking and suggesting; `roots`: folders
    // it may read label files from besides the document's own; `others`: what else is open in the window. A picture
    // that belongs to the answer: take_picture().
    std::string command(const std::string& request, const session::CommandOptions& allowed, const std::vector<std::filesystem::path>& roots,
                        const std::vector<std::string>& others, const std::function<void(std::size_t done, std::size_t total)>& progress);
    std::string take_picture() { return commands_ ? commands_->take_picture() : std::string(); }

    void show_range(int first, int last);
    // These frames on screen (label_tools.show_frames); more than kFramePointLimit points are asked about first.
    bool show_frames(std::vector<std::size_t> wanted, bool ask_first = true);
    void set_colour(Colour colour);
    void set_active(std::uint16_t number);
    void track(int direction);
    bool save_cloud(const QString& path);         // what is left of a single cloud, under any name
    // What is open, saved or not, in benchmark layouts; labels of a file or folder as suggestions. False: failed.
    bool export_to(const QString& folder, const exporting::Wanted& wanted);
    bool import_labels(const QString& path);
    // The frames shown as a voxel map, or seen from above between two heights as a grid, in a tab of its own.
    bool make_voxels(double size, bool skip_ignored);
    bool make_grid(double size, double low, double high, bool empty_is_free);
    // Gives the points what was changed in a map made of them: labels, and for a single cloud also what was deleted.
    bool apply_map(const session::VoxelEditor& map, const VoxelOrigin& origin);

private:
    void connect_panel();
    bool show_view(const nlohmann::ordered_json& how);  // the tool `view` of a language model: look, place, colour
    void step(int direction, bool whole);
    void sync();                                  // after the editor did something: draw what changed
    void refresh_statistics();
    void fill_colours();
    void fill_classes();
    void fill_paint_frames();  // the frames shown, to label one of them only
    void fill_frame_list();    // every frame, those shown chosen, those changed marked; and where the poses come from
    std::set<std::size_t> listed_dirty_;
    std::optional<Eigen::Matrix4d> anchor_pose() const;  // what the view is fixed to while frames change; none: the world
    void anchor_changed();
    std::optional<std::uint32_t> anchor_object_;          // the object the view follows (the box anchor)
    void choose_poses();
    void no_poses();
    void reshow();
    static constexpr std::size_t kFramePointLimit = 40'000'000;  // more than this on screen is asked about first
    void fill_boxes();
    void show_box_fields();
    void fill_marks();
    void draw_boxes();
    void place_axes();
    void apply_look();
    void show_active();

    session::SmartOptions smart_options() const;
    session::BoxOptions box_options() const;
    labels::AutoBoxSettings track_settings() const;
    void brush(const QPointF& at, bool take_back);
    void click(const QPointF& at, Qt::KeyboardModifiers modifiers);
    void smart_click(const Eigen::Vector3d& point, bool take_back);
    void remove_points(const char* what, const session::Points& points);
    bool single() const { return document_ && !document_->sequence(); }
    // Deletes a recovery copy, and nothing else: only a folder named by a hash, right inside the program's own recovery
    // folder. (QDir("") is the current folder: an empty path must never get to QDir.)
    static void remove_copy(const QString& path);
    void label_selection(std::uint16_t number);
    void said_label(const char* what, const session::LabelEditor::Labeled& result);
    void choose_box(std::optional<std::pair<std::size_t, std::size_t>> box, bool look_at_it);
    void box_changed();                           // a number typed into the box fields
    void said_boxes(const QString& text, const session::Made& made);
    void track_again();
    void next_area();
    void choose_export();
    void solo_class();         // show only the active class, or everything again
    void all_classes(int column);  // the eye or the lock of every class at once
    void load_preset(int index);
    void save_classes();
    bool save_labels_only();
    // What saving would leave out (to `path`, or nothing but suggestions), each thing asked once per document.
    bool accept_losses(const QString& path);
    std::set<std::pair<std::string, std::string>> accepted_losses_;
    void export_boxes();
    void choose_labels();
    // Selects what a review tool finds, labeled or not: to look at, then to clear with Delete or to label anew.
    void review(const char* what, const std::function<session::Points(const Host::Report&)>& find);
    void selection_chosen() { chosen_object_.reset(), box_chosen_last_ = false; }  // Delete is for the selection now
    void propagate();
    void edit_class(bool fresh);
    void remove_class();
    void focus(const session::Points& points);

    void choose_voxels();
    void choose_grid();
    bool ask_size(double& size);
    std::set<std::uint16_t> ignored() const;
    std::unique_ptr<session::VoxelEditor> voxels(double size, const std::set<std::uint16_t>& left_out, const Host::Report& report);

    Viewport* viewport_;
    TimelineBar* timeline_;
    Panel* panel_;
    QFrame* bar_;  // what a label would be now, and whether labeled points are protected: always in sight
    QPushButton* protect_;
    QLabel *active_, *radius_text_;
    QDoubleSpinBox *radius_, *tolerance_;
    QCheckBox* front_only_;
    QTimer brush_count_;  // points in the brush, a moment after the mouse stopped
    std::optional<Eigen::Vector3d> hover_;
    QString hover_text_;
    std::size_t labeled_ = 0, total_points_ = 0;  // of the frames shown, for the status bar
    QWidgetAction* brush_;
    QTimer statistics_;

    std::unique_ptr<session::Document> document_;
    std::unique_ptr<session::LabelEditor> editor_;
    std::unique_ptr<labels::AutoBoxes> auto_boxes_;
    std::unique_ptr<session::Commands> commands_;  // what a language model may do here; made with its first request
    std::uint16_t active_class_ = 1;
    std::optional<std::pair<std::size_t, std::size_t>> active_box_;  // frame, number in it
    std::optional<std::uint32_t> chosen_object_;                     // clicked last in the object list
    bool box_chosen_last_ = false;
    std::optional<Eigen::Vector3d> last_smart_;
    std::unique_ptr<session::LabelEditor::Step> stroke_;
    struct Counts {
        std::uint64_t state = ~std::uint64_t{0};
        std::unordered_map<std::uint32_t, std::size_t> words;        // points by label word
    };
    std::map<std::size_t, Counts> counts_;
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> strays_;  // frame, box: points of its object outside it
    std::unique_ptr<Ruler> ruler_;
    Guides* guides_;
    Tool edit_tool_ = Tool::View;                 // to go back to after labeling
    std::size_t points_left_ = 0, hidden_points_ = 0;
};

}  // namespace mapbarber::app
