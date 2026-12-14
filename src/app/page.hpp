// What a tab of the main window is: one open document with its view and its panel. The window around it knows pages by
// this face only; points, voxels and grids each have their own (cloud_page, voxel_page, grid_page).
#pragma once

#include <QAction>
#include <QKeySequence>
#include <QWidget>
#include <functional>
#include <memory>
#include <vector>

#include "i18n.hpp"
#include "viewport.hpp"

namespace mapbarber::session {
class VoxelEditor;
}
namespace mapbarber::maps {
class GridMap;
}

namespace mapbarber::app {

class Page;
class CloudPage;

// Where the points of a voxel map came from: the tab, the frames that were shown, and the classes left out.
struct VoxelOrigin;

// What the window around a page does for it.
struct Host {
    using Report = std::function<void(std::size_t done, std::size_t total)>;
    std::function<void(const QString& text, int milliseconds)> say;                    // in the status bar
    // Runs `work` beside the window, with a waiting dialog when it takes longer than a moment. False: it threw.
    std::function<bool(const QString& title, const std::function<void(const Report&)>& work, const char* failure)> busy;
    std::function<bool()> is_busy;                                                      // such work is changing documents: do not read them now
    std::function<void()> changed;                                                      // title, buttons, tools or status of the page
    std::function<void()> drew;                                                         // a picture: numbers in the status bar may be old
    std::function<bool(const char* title, const QString& text)> ask;                    // yes or no
    std::function<void(const char* title, const QString& why)> fail;
    std::function<bool()> unattended;                                                   // no dialogs (tests, pictures)
    std::function<void(std::unique_ptr<session::VoxelEditor>, std::shared_ptr<VoxelOrigin>)> show_voxels;  // in a new tab
    std::function<void(std::unique_ptr<maps::GridMap>)> show_grid;
    std::function<void(Page*)> bring_up;                                                // makes a tab the current one
};

struct ToolInfo {
    Tool tool;
    const char *text, *icon, *key;
};

// An entry of a menu that only this kind of page has.
struct Extra {
    enum class Menu { File, Edit, View, Convert } menu;
    const char *text, *icon;
    QKeySequence key;
    std::function<void()> run;
    bool enabled = true;
};

class Page : public QWidget {
    Q_OBJECT
public:
    Page(Host host, const Translator& tr, QWidget* parent) : QWidget(parent), host_(std::move(host)), tr_(tr) {}

    virtual QWidget& side() = 0;                       // what the dock on the right shows
    virtual const char* kind() const = 0;              // "kind_cloud", "kind_voxel", "kind_grid"
    virtual const char* side_title() const { return kind(); }
    virtual QString path() const = 0;                  // empty: never saved
    virtual QString title() const = 0;
    virtual bool dirty() const = 0;
    virtual bool can_undo() const = 0;
    virtual bool can_redo() const = 0;
    virtual QString summary() const = 0;               // for the status bar
    virtual void set_texts() = 0;
    virtual void hold(bool) {}                         // documents are being changed beside the window: do not draw from them
    virtual bool loading() const { return false; }

    virtual bool save() = 0;                           // to where it came from; asks for a name when there is none
    virtual bool save_as() = 0;                        // asks; false: not saved
    virtual bool can_save_as() const { return true; }
    virtual void undo() = 0;
    virtual void redo() = 0;
    virtual void write_recovery() {}
    virtual void remove_recovery() {}

    virtual std::vector<ToolInfo> tools() const = 0;
    virtual Tool tool() const = 0;
    virtual void set_tool(Tool tool) = 0;
    virtual std::vector<QAction*> tool_widgets() { return {}; }  // more for the toolbar
    virtual std::vector<Extra> extras() { return {}; }
    virtual bool has_label_mode() const { return false; }
    virtual bool labeling() const { return false; }
    virtual void set_labeling(bool) {}

    virtual void escape() {}
    virtual void erase() {}                            // Delete
    virtual void selection_back() {}
    virtual void select_all() {}
    virtual void invert_selection() {}
    virtual void clear_selection() {}
    virtual void apply() {}                            // Enter
    virtual void choose_class(int) {}                  // Ctrl + 1 ... 9
    virtual void toggle_protect() {}
    virtual void adjust(int) {}                        // [ and ]
    virtual void look(const char*) {}                  // "top", "front", "side", "iso"
    virtual bool flat() const { return false; }        // seen from above only
    virtual void zoom(double factor) = 0;
    virtual QImage picture() = 0;
    virtual const char* controls() const = 0;

protected:
    void say(const QString& text, int milliseconds = 8000) const { host_.say(text, milliseconds); }
    bool busy(const QString& title, const std::function<void(const Host::Report&)>& work, const char* failure = "open_failed") const { return host_.busy(title, work, failure); }
    bool ask(const char* title, const QString& text) const { return host_.ask(title, text); }
    Host host_;
    const Translator& tr_;
};

struct View {
    const char *name, *text;
    Eigen::Vector3d direction, up;
    QList<QKeySequence> keys;
};
const std::vector<View>& views();                      // as in the Python version's scene.VIEWS

QString grouped(std::size_t value);                    // 1,234,567

}  // namespace mapbarber::app
