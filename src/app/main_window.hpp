// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The main window: tabs, menus, keys and questions. What a document is and what can be done with it lives in its page
// (page.hpp); menus and toolbar are made for the page on top.
#pragma once

#include <atomic>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>

#include "cloud_page.hpp"
#include "grid_page.hpp"
#include "mcp_link.hpp"
#include "voxel_page.hpp"

namespace mapbarber::app {

double resident_megabytes();  // of this process
void use_qt_for_pictures();    // grids as PNG and BMP are read and written with Qt

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QString& language = {});
    ~MainWindow() override;

    // Opens a file, a folder or `folder::sequence` in a tab of its own, or brings up the tab that has it already; asks
    // which sequence when a dataset holds several. False: failed, and everything is as it was.
    bool open(const QString& path);
    void open_dialog(const char* kind = nullptr);  // files to open; "voxel", "cloud" or "grid" lists that type only
    void open_frames_dialog();
    void ask_new_voxels();
    void ask_new_grid();
    QString backup(const QString& path);          // a copy before writing over it, when backups are kept
    bool keeps_backups() const;
    void keep_backups(bool on);
    QString directory() const;                    // where file dialogs start
    bool save();
    bool close_tab(Page* page);                   // asks about unsaved changes; false: kept
    void new_voxels(double size);
    void new_grid(std::size_t columns, std::size_t rows, double resolution);
    // No dialogs: errors go to the console, questions are answered with yes (tests, pictures).
    void set_unattended(bool on) { unattended_ = on; }
    QString last_error() const { return last_error_; }
    std::size_t progress_dialogs() const noexcept { return progress_dialogs_; }  // made so far, for tests

    // Lets a language model work on the document in front, through the program `mapbarber-mcp --window` (MCP; off
    // unless asked for). `allowed`: what it may do besides looking and suggesting; `roots`: folders below which it may
    // open documents (with control), besides those of what is open already. False: no socket could be made (last_error).
    bool enable_mcp(session::CommandOptions allowed = {}, std::vector<std::filesystem::path> roots = {});
    const McpLink* mcp() const noexcept { return mcp_; }

    Page* page() const;                           // on top; null: nothing is open
    std::vector<Page*> pages() const;
    void bring_up(Page* page);
    // The page on top when it is of that kind, else null.
    CloudPage* cloud() const { return qobject_cast<CloudPage*>(page()); }
    VoxelPage* voxels() const { return qobject_cast<VoxelPage*>(page()); }
    GridPage* grid() const { return qobject_cast<GridPage*>(page()); }
    Viewport* viewport() const { return cloud() ? &cloud()->viewport() : voxels() ? &voxels()->viewport() : nullptr; }
    void write_recovery();                        // of all pages; also called every minute

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    Host host();
    void set_texts();
    void set_language(const QString& code);
    void build_actions();
    void show_current();                          // another tab, or another mode of it
    void show_state();                            // title, tab names, buttons that can be pressed
    void show_status();
    void add_tab(Page* page);
    void filled();                                // the page on top has its document now: menus for what that can do
    bool open_cloud(const QString& given);
    bool may_discard(Page* page);
    void fail(const char* title, const QString& why);
    bool ask(const char* title, const QString& text);
    bool busy(const QString& title, const std::function<void(const Host::Report&)>& work, const char* failure = "open_failed", bool cancellable = false);
    std::atomic<bool> stopped_{false};
    void say(const QString& text, int milliseconds = 8000);

    Translator tr_;
    QStackedWidget *pages_, *sides_;
    QTabWidget* tabs_;
    QWidget* welcome_;
    QLabel *numbers_, *memory_;
    McpLink* mcp_ = nullptr;
    QLabel* mcp_state_ = nullptr;                 // in the status bar while MCP is on: whether a program is connected
    void show_mcp();
    McpLink::Answer mcp_request(const std::string& request, const McpLink::Progress& progress);
    // Opens what a model asked for, or brings it to the front; the refusal as an answer when that may not or cannot be.
    std::optional<std::string> mcp_open(const std::string& path);
    std::vector<std::filesystem::path> mcp_roots_;
    void build_welcome();
    bool eventFilter(QObject* target, QEvent* event) override;  // undo and redo also while a number field has the keys
    bool memory_only_backups_ = true;             // unattended: the choice is not written to the settings
    QDockWidget* dock_;
    QToolBar* toolbar_;
    QAction *undo_ = nullptr, *redo_ = nullptr, *save_ = nullptr, *label_mode_ = nullptr;
    std::vector<std::pair<Tool, QAction*>> tools_;
    std::vector<QMenu*> menus_;
    std::pair<const Page*, bool> built_for_{nullptr, false};  // page and whether it was labeling
    QTimer autosave_;
    QElapsedTimer status_;
    int busy_ = 0;
    int mcp_busy_ = 0;
    std::size_t progress_dialogs_ = 0;                            // a language model's request is being worked on: no dialogs pop up
    bool unattended_ = false;
    QString last_error_;
};

}  // namespace mapbarber::app
