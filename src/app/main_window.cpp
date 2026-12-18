// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "main_window.hpp"
#include <nlohmann/json.hpp>

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPushButton>
#include <QAbstractSpinBox>
#include <QKeyEvent>
#include <QFile>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressDialog>
#include <QSettings>
#include <QStatusBar>
#include <QTabBar>
#include <QToolButton>
#include <QtConcurrentRun>
#include <atomic>
#include <map>
#include <fstream>
#include <unistd.h>

#include "mapbarber/datasets/open.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/zip.hpp"

namespace mapbarber::app {

const std::vector<View>& views() {
    static const std::vector<View> all = {{"top", "view_top", {0, 0, 1}, {0, 1, 0}, {QKeySequence("7"), QKeySequence("Num+7")}},
                                          {"front", "view_front", {1, 0, 0}, {0, 0, 1}, {QKeySequence("1"), QKeySequence("Num+1")}},
                                          {"side", "view_side", {0, -1, 0}, {0, 0, 1}, {QKeySequence("3"), QKeySequence("Num+3")}},
                                          {"iso", "view_iso", {1, -1, 0.8}, {0, 0, 1}, {QKeySequence("Home"), QKeySequence("0"), QKeySequence("Num+0")}}};
    return all;
}

QString grouped(std::size_t value) { return QLocale(QLocale::English).toString(static_cast<qulonglong>(value)); }

namespace {
enum class Opens { Cloud, Voxels, Grid };
Opens kind_of(const std::filesystem::path& path) {  // by its name or first bytes
    const auto format = io::detect(path);
    if (format == io::Format::Bt || format == io::Format::Ot) return Opens::Voxels;
    if (format == io::Format::Yaml || format == io::Format::Pgm || format == io::Format::Png || format == io::Format::Bmp) return Opens::Grid;
    std::error_code ec;
    if (format != io::Format::Npz || !std::filesystem::is_regular_file(path, ec)) return Opens::Cloud;
    const auto names = io::zip_names(path);
    return std::find(names.begin(), names.end(), "resolution.npy") != names.end() ? Opens::Voxels : Opens::Cloud;
}

QIcon icon(const char* name) { return QIcon(QString(":/icons/%1.png").arg(name)); }

QString whole_path(const QString& path) {  // the same for every way to write it; `folder::sequence` as it is
    const auto parts = path.split("::");
    return QDir::cleanPath(QFileInfo(parts.first()).absoluteFilePath()) + (parts.size() > 1 ? "::" + parts.mid(1).join("::") : QString());
}

// Letters for the languages of the window on a computer that has none for them (share/fonts).
void bring_letters() {
    for (const auto& [system, name] : {std::pair{QFontDatabase::Korean, "kr"}, {QFontDatabase::Japanese, "jp"}, {QFontDatabase::SimplifiedChinese, "sc"}})
        if (QFontDatabase::families(system).isEmpty()) QFontDatabase::addApplicationFont(QString(":/fonts/%1.otf").arg(name));
}

}  // namespace

void use_qt_for_pictures() {
    maps::set_picture_functions(
        [](const std::filesystem::path& path) {
            const QImage read(QString::fromStdString(path.string()));
            if (read.isNull()) throw std::runtime_error("cannot read image: " + path.string());
            const QImage grey = read.convertToFormat(QImage::Format_Grayscale8);
            maps::GreyImage out{static_cast<std::size_t>(grey.width()), static_cast<std::size_t>(grey.height()), {}};
            out.pixels = memory::Buffer<std::uint8_t>::uninitialized(out.width * out.height, memory::Category::Points);
            for (int y = 0; y < grey.height(); ++y) std::copy_n(grey.constScanLine(y), out.width, out.pixels.data() + static_cast<std::size_t>(y) * out.width);
            return out;
        },
        [](const std::filesystem::path& path, const std::string& format, const maps::GreyImage& image) {
            const QImage view(image.pixels.data(), static_cast<int>(image.width), static_cast<int>(image.height), static_cast<qsizetype>(image.width), QImage::Format_Grayscale8);
            if (!view.save(QString::fromStdString(path.string()), format.c_str())) throw std::runtime_error("cannot write image: " + path.string());
        });
}

namespace {
}  // namespace

double resident_megabytes() {
    std::ifstream in("/proc/self/statm");
    std::size_t size = 0, resident = 0;
    in >> size >> resident;
    return static_cast<double>(resident) * static_cast<double>(sysconf(_SC_PAGESIZE)) / 1e6;
}

MainWindow::MainWindow(const QString& language)
    : tr_(language.isEmpty() ? QSettings("mapbarber", "mapbarber-cpp").value("language").toString() : language) {
    use_qt_for_pictures(), bring_letters();
    resize(1500, 940);
    setAcceptDrops(true);
    setWindowIcon(QIcon(":/icon.png"));
    pages_ = new QStackedWidget(this);
    setCentralWidget(pages_);
    welcome_ = new QWidget(this);
    pages_->addWidget(welcome_);
    qApp->installEventFilter(this);
    tabs_ = new QTabWidget(this);
    tabs_->setTabsClosable(true), tabs_->setMovable(true), tabs_->setDocumentMode(true), tabs_->setFocusPolicy(Qt::NoFocus);
    tabs_->tabBar()->setFocusPolicy(Qt::NoFocus), tabs_->setTabBarAutoHide(false);
    pages_->addWidget(tabs_);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, [this](int index) { close_tab(static_cast<Page*>(tabs_->widget(index))); });
    connect(tabs_, &QTabWidget::currentChanged, this, [this] { statusBar()->clearMessage(), show_current(); });  // what was said is about the other tab

    dock_ = new QDockWidget(this);
    dock_->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
    sides_ = new QStackedWidget(dock_);
    dock_->setWidget(sides_);
    dock_->setMinimumWidth(370);
    addDockWidget(Qt::RightDockWidgetArea, dock_);
    toolbar_ = addToolBar("tools");
    toolbar_->setMovable(false);
    toolbar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar_->setIconSize(QSize(20, 20));
    numbers_ = new QLabel(this), memory_ = new QLabel(this);
    for (auto* label : {numbers_, memory_}) {
        label->setContentsMargins(10, 0, 10, 0);
        label->setMinimumWidth(label->fontMetrics().horizontalAdvance("0") * (label == numbers_ ? 38 : 34));  // no jumping with every digit
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        statusBar()->addPermanentWidget(label);
    }
    connect(&autosave_, &QTimer::timeout, this, &MainWindow::write_recovery);
    autosave_.start(60'000);
    status_.start();
    set_texts();
}

MainWindow::~MainWindow() {
    for (auto* page : pages()) delete page;  // while the window they talk to is still whole
}

Host MainWindow::host() {
    Host out;
    out.say = [this](const QString& text, int milliseconds) { say(text, milliseconds); };
    out.busy = [this](const QString& title, const std::function<void(const Host::Report&)>& work, const char* failure) { return busy(title, work, failure); };
    out.is_busy = [this] { return busy_ > 0; };
    out.busy_cancellable = [this](const QString& title, const std::function<void(const Host::Report&)>& work, const char* failure) { return busy(title, work, failure, true); };
    out.stopped = [this] { return stopped_.load(); };
    out.changed = [this] { show_current(); };
    out.drew = [this] { show_status(); };
    out.ask = [this](const char* title, const QString& text) { return ask(title, text); };
    out.fail = [this](const char* title, const QString& why) { fail(title, why); };
    out.unattended = [this] { return unattended_; };
    out.show_voxels = [this](std::unique_ptr<session::VoxelEditor> map, std::shared_ptr<VoxelOrigin> origin) {
        auto* page = new VoxelPage(host(), tr_, tabs_);
        add_tab(page), page->show_map(std::move(map), std::move(origin)), filled();
    };
    out.show_grid = [this](std::unique_ptr<maps::GridMap> map) {
        auto* page = new GridPage(host(), tr_, tabs_);
        add_tab(page), page->show_map(std::move(map)), filled();
    };
    out.bring_up = [this](Page* page) { bring_up(page); };
    out.backup = [this](const QString& path) { return backup(path); };
    out.directory = [this] { return directory(); };
    out.remember = [this](const QString& path) { if (!unattended_) QSettings("mapbarber", "mapbarber-cpp").setValue("directory", QFileInfo(path).absolutePath()); };
    return out;
}

// ---- tabs

Page* MainWindow::page() const { return static_cast<Page*>(tabs_->currentWidget()); }

std::vector<Page*> MainWindow::pages() const {
    std::vector<Page*> out;
    for (int k = 0; k < tabs_->count(); ++k) out.push_back(static_cast<Page*>(tabs_->widget(k)));
    return out;
}

void MainWindow::bring_up(Page* page) { tabs_->setCurrentWidget(page); }

void MainWindow::add_tab(Page* page) {
    sides_->addWidget(&page->side());
    pages_->setCurrentWidget(tabs_);
    tabs_->setCurrentIndex(tabs_->addTab(page, page->title()));
}

void MainWindow::filled() { built_for_ = {nullptr, false}, show_current(); }

bool MainWindow::close_tab(Page* page) {
    if (busy_ || !page || !may_discard(page)) return false;
    tabs_->removeTab(tabs_->indexOf(page));
    sides_->removeWidget(&page->side());
    built_for_ = {nullptr, false};
    delete page;
    return show_current(), true;
}

void MainWindow::show_current() {
    Page* now = page();
    pages_->setCurrentWidget(now ? static_cast<QWidget*>(tabs_) : welcome_);
    dock_->setVisible(now), toolbar_->setVisible(now);
    if (now) sides_->setCurrentWidget(&now->side()), dock_->setWindowTitle(tr_(now->side_title()));
    if (built_for_ != std::pair<const Page*, bool>(now, now && now->labeling())) build_actions();
    show_state(), show_status();
}

void MainWindow::show_state() {
    for (int k = 0; k < tabs_->count(); ++k) {
        const auto* one = static_cast<Page*>(tabs_->widget(k));
        tabs_->setTabText(k, (one->dirty() ? "● " : "") + one->title());
        tabs_->setTabToolTip(k, (one->path().isEmpty() ? tr_("untitled") : one->path()) + "\n" + tr_(one->kind()));
    }
    const Page* now = page();
    setWindowTitle(now ? (now->dirty() ? "● " : "") + now->title() + " — MapBarber C++" : QString("MapBarber C++"));
    undo_->setEnabled(now && now->can_undo()), redo_->setEnabled(now && now->can_redo()), save_->setEnabled(now && now->dirty());
    if (label_mode_) label_mode_->setChecked(now && now->labeling());
    for (const auto& [tool, action] : tools_) action->setChecked(now && now->tool() == tool);
}

void MainWindow::show_status() {
    const Page* now = page();
    if (now && status_.elapsed() < 120 && now->loading()) return;
    status_.restart();
    numbers_->setText(now ? now->summary() : QString());
    memory_->setText(now ? tr_("status_memory", {{"ram", QString::number(resident_megabytes(), 'f', 0)}, {"gpu", QString::number(static_cast<double>(gpu_bytes()) / 1e6, 'f', 0)}}) : QString());
}

void MainWindow::say(const QString& text, int milliseconds) { statusBar()->showMessage(text, milliseconds); }

// ---- MCP: a language model working on the document in front (mcp_link.hpp)

bool MainWindow::enable_mcp(session::CommandOptions allowed, std::vector<std::filesystem::path> roots) {
    if (mcp_) return true;
    for (const auto& root : roots) {
        std::error_code ec;
        if (const auto real = std::filesystem::canonical(root, ec); !ec && std::filesystem::is_directory(real, ec)) mcp_roots_.push_back(real);
    }
    try {
        mcp_ = new McpLink(this, MAPBARBER_VERSION, allowed, [this](const std::string& request, const McpLink::Progress& progress) { return mcp_request(request, progress); });
    } catch (const std::exception& problem) {
        last_error_ = QString::fromUtf8(problem.what());
        return false;
    }
    mcp_state_ = new QLabel(this);
    mcp_state_->setContentsMargins(10, 0, 10, 0);
    statusBar()->insertPermanentWidget(0, mcp_state_);
    connect(mcp_, &McpLink::changed, this, [this] {
        show_mcp();
        say(tr_(mcp_->connected() ? "mcp_joined" : "mcp_left"), 8000);
    });
    connect(mcp_, &McpLink::ran, this, [this](const QString& tool, bool ok) {
        if (!tool.isEmpty()) say(tr_(ok ? "mcp_ran" : "mcp_refused", {{"tool", tool}}), 8000);
    });
    show_mcp();
    return true;
}

void MainWindow::show_mcp() {
    if (!mcp_state_) return;
    const bool on = mcp_->connected();
    mcp_state_->setText(tr_(on ? "mcp_connected" : "mcp_waiting"));
    const auto& allowed = mcp_->allowed();
    mcp_state_->setToolTip(tr_(allowed.control || allowed.writes ? "mcp_tip_full" : allowed.edits ? "mcp_tip_edits" : "mcp_tip") + (allowed.pictures ? " " + tr_("mcp_tip_pictures") : QString()));
    mcp_state_->setStyleSheet(on ? "QLabel { color: #1b1d22; background: #f2b84b; border-radius: 3px; font-weight: bold; }" : "QLabel { color: #f2b84b; }");
}

McpLink::Answer MainWindow::mcp_request(const std::string& request, const McpLink::Progress& progress) {
    ++mcp_busy_;  // no dialogs pop up while a model's request is worked on
    struct Done {
        int& count;
        ~Done() { --count; }
    } done{mcp_busy_};
    const auto refusal = [](const char* code, const char* message) {
        return McpLink::Answer{nlohmann::ordered_json{{"ok", false}, {"error", {{"code", code}, {"message", message}}}}.dump(), {}};
    };
    // A dialog is open, a menu is down or work is going on: the document is not changed under the user's hands.
    if (busy_ > 0 || QApplication::activeModalWidget() || QApplication::activePopupWidget()) return refusal("busy", "the user is in the middle of something in the window: try again in a moment");
    const session::CommandOptions allowed = mcp_->allowed();
    if (allowed.control) {  // another document than the one in front: opened here, as the user would
        const auto parsed = nlohmann::ordered_json::parse(request, nullptr, false);
        if (parsed.is_object() && parsed.contains("tool") && parsed["tool"] == "open" && parsed.contains("arguments") && parsed["arguments"].is_object() &&
            parsed["arguments"].contains("path") && parsed["arguments"]["path"].is_string())
            if (const auto refused = mcp_open(parsed["arguments"]["path"].get<std::string>())) return McpLink::Answer{*refused, {}};
    }
    CloudPage* front = cloud();
    if (!front || !front->document())
        return refusal("no_document", allowed.control ? "no point cloud or sequence of frames is in front in the MapBarber window: open one with `open` (voxel maps and 2D grids are not for these tools)"
                                                      : "no point cloud or sequence of frames is in front in the MapBarber window: the user opens documents there (voxel maps and 2D grids are not for these tools)");
    std::vector<std::string> others;
    for (auto* one : pages())
        if (one != front && !one->path().isEmpty()) others.push_back(one->path().toStdString());
    McpLink::Answer answer;
    answer.text = front->command(request, allowed, mcp_roots_, others, progress);
    answer.picture = front->take_picture();
    return answer;
}

// ---- texts, menus and keys

void MainWindow::set_language(const QString& code) {
    QSettings("mapbarber", "mapbarber-cpp").setValue("language", code);
    tr_ = Translator(code);
    set_texts();
}

void MainWindow::set_texts() {
    // One family for Chinese, Japanese or Korean letters, in the language's own forms: left to itself, the font
    // search mixes weights between two words.
    static const QStringList plain = QApplication::font().families();
    const QString code = tr_.language();
    QFont font = QApplication::font();
    font.setFamilies(plain + QStringList{code == "ja" ? "Noto Sans CJK JP" : code == "zh" ? "Noto Sans CJK SC" : "Noto Sans CJK KR"});
    QApplication::setFont(font);
    build_welcome();
    memory_->setToolTip(tr_("status_memory_tip"));
    show_mcp();
    build_actions();
    for (auto* one : pages()) one->set_texts();
    show_current();
}

void MainWindow::build_actions() {  // for the page on top: what it cannot do is not there, so one key never means two things
    Page* now = page();
    built_for_ = {now, now && now->labeling()};
    toolbar_->clear(), tools_.clear(), label_mode_ = nullptr;
    menuBar()->clear();
    for (auto* menu : std::exchange(menus_, {})) menu->deleteLater();
    for (auto* action : actions()) removeAction(action), action->deleteLater();
    const auto menu = [this](const char* key) { return menus_.emplace_back(menuBar()->addMenu(tr_(key))); };
    const auto add = [this](QMenu* into, const QString& text, const QList<QKeySequence>& keys, auto slot) {
        auto* action = new QAction(text, this);
        action->setShortcuts(keys);
        connect(action, &QAction::triggered, this, slot);
        addAction(action);
        if (into) into->addAction(action);
        return action;
    };
    const auto here = [this](auto work) { return [this, work] { if (Page* on_top = page(); on_top && !busy_) work(*on_top); }; };
    const auto more = [&](QMenu* into, Extra::Menu where) {
        if (!now) return;
        for (const auto& extra : now->extras()) {
            if (extra.menu != where) continue;
            auto* action = add(into, tr_(extra.text), extra.key.isEmpty() ? QList<QKeySequence>() : QList<QKeySequence>{extra.key}, here([run = extra.run](Page&) { run(); }));
            if (extra.icon) action->setIcon(icon(extra.icon));
            action->setEnabled(extra.enabled);
        }
    };

    auto* file = menu("menu_file");
    add(file, tr_("new_voxel"), {QKeySequence::New}, [this] { ask_new_voxels(); });
    add(file, tr_("new_grid"), {QKeySequence("Ctrl+Shift+N")}, [this] { ask_new_grid(); });
    auto* open_file = add(file, tr_("open"), {QKeySequence::Open}, [this] { open_dialog(); });
    open_file->setIcon(icon("open"));
    auto* open_frames = add(file, tr_("open_frames"), {QKeySequence("Ctrl+Shift+O")}, [this] { open_frames_dialog(); });
    open_frames->setIcon(icon("frames"));
    file->addSeparator();
    save_ = add(file, tr_("save"), {QKeySequence::Save}, [this] { save(); });
    save_->setIcon(icon("save")), save_->setToolTip(tr_("save") + " (Ctrl+S)" + (now && now->kind() == std::string_view("kind_cloud") ? "\n" + tr_("save_tip") : QString()));
    if (now && now->can_save_as()) add(file, tr_("save_as"), {QKeySequence("Ctrl+Shift+S")}, here([](Page& on) { on.save_as(); }));
    more(file, Extra::Menu::File);
    file->addSeparator();
    auto* backups = add(file, tr_("backup"), {}, [this](bool on) { keep_backups(on); });
    backups->setCheckable(true), backups->setChecked(keeps_backups());
    if (now) {
        add(file, tr_("screenshot"), {}, here([this](Page& on) {
                const QString path = QFileDialog::getSaveFileName(this, tr_("screenshot"), "mapbarber.png", "PNG (*.png)");
                if (!path.isEmpty() && !on.picture().save(path)) fail("save_failed", path);
            }));
        add(file, tr_("close_tab"), {QKeySequence("Ctrl+W")}, [this] { close_tab(page()); });
    }
    add(file, tr_("quit"), {QKeySequence("Ctrl+Q")}, [this] { close(); });

    auto* edit = menu("menu_edit");
    undo_ = add(edit, tr_("undo"), {QKeySequence::Undo}, here([](Page& on) { if (on.can_undo()) on.undo(); }));
    redo_ = add(edit, tr_("redo"), {QKeySequence("Ctrl+Shift+Z"), QKeySequence("Ctrl+Y")}, here([](Page& on) { if (on.can_redo()) on.redo(); }));
    undo_->setIcon(icon("undo")), redo_->setIcon(icon("redo"));
    if (now) {
        edit->addSeparator();
        add(edit, tr_("escape_step"), {QKeySequence("Esc")}, here([](Page& on) { on.escape(); }));
        if (!now->flat()) {
            add(edit, tr_(now->labeling() ? "label_clear" : "delete_selection"), {QKeySequence("Delete"), QKeySequence("Ctrl+0")}, here([](Page& on) { on.erase(); }));
            add(edit, tr_("selection_back"), {QKeySequence("Backspace")}, here([](Page& on) { on.selection_back(); }));
            add(edit, tr_("select_all"), {QKeySequence::SelectAll}, here([](Page& on) { on.select_all(); }));
            add(edit, tr_("invert_selection"), {QKeySequence("Ctrl+Shift+I")}, here([](Page& on) { on.invert_selection(); }));
            add(edit, tr_("clear_selection"), {QKeySequence("Ctrl+D")}, here([](Page& on) { on.clear_selection(); }));
        }
        if (now->labeling()) {
            edit->addSeparator();
            add(edit, tr_("label_assign"), {QKeySequence("Return"), QKeySequence("Enter")}, here([](Page& on) { on.apply(); }));
            for (int n = 1; n <= 9; ++n) add(nullptr, {}, {QKeySequence(QString("Ctrl+%1").arg(n))}, here([n](Page& on) { on.choose_class(n); }));
            add(edit, tr_("label_protect"), {QKeySequence("P")}, here([](Page& on) { on.toggle_protect(); }));
        }
        if (now->has_label_mode()) {
            label_mode_ = add(edit, tr_("label_mode"), {QKeySequence("Ctrl+L")}, here([](Page& on) { on.set_labeling(!on.labeling()); }));
            label_mode_->setCheckable(true), label_mode_->setIcon(icon("labels")), label_mode_->setToolTip(tr_("label_mode_tip"));
        }
        more(edit, Extra::Menu::Edit);
        edit->addSeparator();
        add(edit, tr_("brush_smaller"), {QKeySequence("[")}, here([](Page& on) { on.adjust(-1); }));
        add(edit, tr_("brush_larger"), {QKeySequence("]")}, here([](Page& on) { on.adjust(1); }));
    }

    auto* view = menu("menu_view");
    if (now && now->flat()) add(view, tr_("view_fit"), {QKeySequence("Ctrl+0"), QKeySequence("Home")}, here([](Page& on) { on.look("top"); }));
    else if (now)
        for (const auto& one : views()) add(view, tr_(one.text), one.keys, here([name = one.name](Page& on) { on.look(name); }));
    if (now) {
        view->addSeparator();
        add(view, tr_("zoom_in"), {QKeySequence::ZoomIn, QKeySequence("Ctrl+=")}, here([](Page& on) { on.zoom(1.25); }));
        add(view, tr_("zoom_out"), {QKeySequence::ZoomOut}, here([](Page& on) { on.zoom(0.8); }));
    }
    add(view, tr_("full_screen"), {QKeySequence("F11")}, [this] { isFullScreen() ? showNormal() : showFullScreen(); });
    more(view, Extra::Menu::View);
    view->addSeparator();
    for (const auto& [text, key, by] : {std::tuple{"next_tab", "Ctrl+Tab", 1}, {"previous_tab", "Ctrl+Shift+Tab", -1}})
        add(view, tr_(text), {QKeySequence(key)}, [this, way = by] { if (const int count = tabs_->count(); count > 1) tabs_->setCurrentIndex((tabs_->currentIndex() + way + count) % count); });

    if (now) more(menu("menu_convert"), Extra::Menu::Convert);

    auto* language = menu("menu_language");
    auto* group = new QActionGroup(language);
    for (const auto& [code, name] : Translator::languages()) {
        auto* action = language->addAction(name);
        action->setCheckable(true), action->setChecked(code == tr_.language()), group->addAction(action);
        connect(action, &QAction::triggered, this, [this, wanted = code] { set_language(wanted); }, Qt::QueuedConnection);
    }
    auto* help = menu("menu_help");
    add(help, tr_("controls"), {QKeySequence("F1")}, [this] { QMessageBox::information(this, tr_("controls"), tr_(page() ? page()->controls() : "controls_general")); });
    add(help, tr_("about"), {}, [this] { QMessageBox::about(this, "MapBarber", tr_("about_text", {{"version", QString(MAPBARBER_VERSION) + " (C++)"}})); });

    if (!now) return;
    for (auto* action : {open_file, open_frames, save_, undo_, redo_}) {
        toolbar_->addAction(action);
        if (auto* shown = qobject_cast<QToolButton*>(toolbar_->widgetForAction(action))) shown->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }
    toolbar_->addSeparator();
    auto* choice = new QActionGroup(toolbar_);
    for (const auto& info : now->tools()) {
        auto* action = add(nullptr, tr_(info.text), {QKeySequence(info.key)}, here([tool = info.tool](Page& on) { on.set_tool(tool); }));
        action->setIcon(icon(info.icon)), action->setCheckable(true), action->setToolTip(QString("%1 (%2)").arg(tr_(info.text), info.key));
        choice->addAction(action), toolbar_->addAction(action), tools_.emplace_back(info.tool, action);
    }
    if (label_mode_) toolbar_->addSeparator(), toolbar_->addAction(label_mode_);
    if (const auto widgets = now->tool_widgets(); !widgets.empty()) toolbar_->addSeparator(), toolbar_->addActions(QList<QAction*>(widgets.begin(), widgets.end()));
    toolbar_->addSeparator();  // the views, at hand (app.py: view_actions on the toolbar)
    for (auto* action : view->actions()) {
        if (action->isSeparator()) break;  // the views come first in the menu
        toolbar_->addAction(action);
    }
}

// ---- the page before anything is open (app._build_welcome): what each kind of map is, and how to open or start one

void MainWindow::build_welcome() {
    qDeleteAll(welcome_->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly));
    delete welcome_->layout();
    auto* layout = new QVBoxLayout(welcome_);
    layout->addStretch(1);
    auto* logo = new QLabel(welcome_);
    logo->setPixmap(QIcon(":/icon.png").pixmap(128, 128)), logo->setAlignment(Qt::AlignCenter);
    layout->addWidget(logo);
    auto* title = new QLabel("MapBarber", welcome_);
    title->setAlignment(Qt::AlignCenter), title->setStyleSheet("font-size: 34px; font-weight: 600;");
    layout->addWidget(title);
    auto* subtitle = new QLabel(tr_("welcome_text"), welcome_);
    subtitle->setAlignment(Qt::AlignCenter), subtitle->setWordWrap(true), subtitle->setStyleSheet("color: gray; font-size: 14px;");
    layout->addWidget(subtitle);
    auto* row = new QHBoxLayout();
    row->addStretch(1);
    struct Card {
        const char *kind, *accent;
        std::vector<std::pair<const char*, std::function<void()>>> buttons;
    };
    const std::vector<Card> cards = {
        {"voxel", "#f2a516", {{"open_voxel", [this] { open_dialog("voxel"); }}, {"new_voxel", [this] { ask_new_voxels(); }}}},
        {"cloud", "#2db8a6", {{"open_cloud", [this] { open_dialog("cloud"); }}, {"open_frames", [this] { open_frames_dialog(); }}}},
        {"grid", "#4c8dff", {{"open_grid", [this] { open_dialog("grid"); }}, {"new_grid", [this] { ask_new_grid(); }}}}};
    for (const auto& card : cards) {
        auto* frame = new QFrame(welcome_);
        frame->setObjectName("card"), frame->setFixedWidth(270);
        frame->setStyleSheet(QString("QFrame#card { border: 1px solid rgba(128, 128, 128, 0.35); border-top: 4px solid %1; border-radius: 8px; "
                                     "background-color: rgba(128, 128, 128, 0.07); }").arg(card.accent));
        auto* column = new QVBoxLayout(frame);
        column->setSpacing(8);
        auto* head = new QHBoxLayout();
        auto* badge = new QLabel(frame);
        badge->setPixmap(icon((std::string("kind_") + card.kind).c_str()).pixmap(28, 28));
        head->addWidget(badge);
        auto* name = new QLabel(tr_((std::string("kind_") + card.kind).c_str()), frame);
        name->setStyleSheet("font-size: 16px; font-weight: 700;");
        head->addWidget(name, 1);
        column->addLayout(head);
        auto* text = new QLabel(tr_((std::string("welcome_") + card.kind).c_str()), frame);
        text->setWordWrap(true), text->setStyleSheet("color: gray;"), text->setAlignment(Qt::AlignLeft | Qt::AlignTop), text->setMinimumHeight(70);
        column->addWidget(text);
        for (const auto& [label, run] : card.buttons) {
            auto* button = new QPushButton(tr_(label), frame);
            button->setObjectName(label), button->setMinimumHeight(34);
            connect(button, &QPushButton::clicked, this, run);
            column->addWidget(button);
        }
        row->addWidget(frame);
    }
    row->addStretch(1);
    layout->addSpacing(18);
    layout->addLayout(row);
    auto* other = new QPushButton(tr_("open"), welcome_);
    other->setFlat(true), other->setToolTip(tr_("welcome_any_tip"));
    connect(other, &QPushButton::clicked, this, [this] { open_dialog(); });
    layout->addWidget(other, 0, Qt::AlignCenter);
    layout->addStretch(2);
}

// ---- files: where dialogs start, what is listed, and copies of what is written over

QString MainWindow::directory() const {
    if (const Page* now = page(); now && !now->path().isEmpty()) return QFileInfo(now->path().section("::", 0, 0)).absolutePath();
    const QString kept = QSettings("mapbarber", "mapbarber-cpp").value("directory").toString();
    return kept.isEmpty() ? QDir::currentPath() : kept;
}

void MainWindow::open_dialog(const char* kind) {
    static const std::map<std::string, const char*> patterns = {{"voxel", "*.bt *.ot *.npz"},
                                                                {"cloud", "*.pcd *.ply *.las *.laz *.bin *.xyz *.txt *.csv *.npy *.npz"},
                                                                {"grid", "*.yaml *.yml *.pgm *.png *.bmp"}};
    const QString listed = kind ? QString("%1 (%2)").arg(tr_((std::string("kind_") + kind).c_str()), patterns.at(kind))
                                : tr_("filter_maps") + " (*.bt *.ot *.pcd *.ply *.xyz *.txt *.csv *.npy *.npz *.yaml *.yml *.pgm *.png *.bmp *.bin *.las *.laz)";
    for (const auto& path : QFileDialog::getOpenFileNames(this, tr_("open"), directory(), listed + ";;" + tr_("filter_all") + " (*)")) open(path);
}

void MainWindow::open_frames_dialog() {
    const QString path = QFileDialog::getExistingDirectory(this, tr_("open_frames"), directory());
    if (!path.isEmpty()) open(path);
}

void MainWindow::ask_new_voxels() {
    bool chosen = false;
    const double size = QInputDialog::getDouble(this, tr_("new_voxel").remove("…"), tr_("voxel_size_new"), 0.05, 1e-4, 1e3, 4, &chosen);
    if (chosen) new_voxels(size);
}

void MainWindow::ask_new_grid() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr_("new_grid").remove("…"));
    auto* form = new QFormLayout(&dialog);
    auto *wide = whole(&dialog, 1, 20'000, 200), *high = whole(&dialog, 1, 20'000, 200);
    auto* size = spin(&dialog, 1e-4, 100, 0.05, 0.01, 4);
    form->addRow(tr_("grid_width"), wide), form->addRow(tr_("grid_height"), high), form->addRow(tr_("resolution_label"), size);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) new_grid(static_cast<std::size_t>(wide->value()), static_cast<std::size_t>(high->value()), size->value());
}

bool MainWindow::keeps_backups() const {
    return unattended_ ? memory_only_backups_ : QSettings("mapbarber", "mapbarber-cpp").value("backup", "true").toString() == "true";
}

void MainWindow::keep_backups(bool on) {
    memory_only_backups_ = on;
    if (!unattended_) QSettings("mapbarber", "mapbarber-cpp").setValue("backup", on ? "true" : "false");
}

QString MainWindow::backup(const QString& path) {  // app.write: file.bak_YYYYMMDD_HHMMSS beside the file
    if (!keeps_backups() || !QFileInfo(path).isFile()) return {};
    const QString copy = path + ".bak_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
    QFile::remove(copy);  // of this very second
    if (!QFile::copy(path, copy)) throw std::runtime_error("cannot write the backup " + copy.toStdString());
    return tr_("status_backup", {{"name", QFileInfo(copy).fileName()}});
}

// Ctrl+Z and Ctrl+Y belong to the document also while a number field has the keyboard (widgets.UndoGuard): the field
// would keep them for the text typed into it, and after clicking one, undo would seem dead.
bool MainWindow::eventFilter(QObject* target, QEvent* event) {
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride) return QMainWindow::eventFilter(target, event);
    QWidget* focus = QApplication::focusWidget();
    auto* field = qobject_cast<QAbstractSpinBox*>(focus);
    if (!field && focus) field = qobject_cast<QAbstractSpinBox*>(focus->parentWidget());
    if (!field || field->window() != this) return QMainWindow::eventFilter(target, event);
    auto* key = static_cast<QKeyEvent*>(event);
    const bool undo = key->matches(QKeySequence::Undo), redo = key->matches(QKeySequence::Redo) || (key->modifiers() == Qt::ControlModifier && key->key() == Qt::Key_Y);
    Page* now = page();
    if ((!undo && !redo) || !now || busy_) return QMainWindow::eventFilter(target, event);
    if (event->type() == QEvent::KeyPress) {
        if (undo && now->can_undo()) now->undo();
        if (redo && now->can_redo()) now->redo();
        show_current();
    }
    event->accept();
    return event->type() == QEvent::KeyPress;
}

// ---- dialogs and waiting

void MainWindow::fail(const char* title, const QString& why) {
    last_error_ = why;
    if (unattended_ || !isVisible()) qWarning("%s", qUtf8Printable(why));
    else QMessageBox::critical(this, tr_(title).remove("&").remove("(C)"), why);
}

bool MainWindow::ask(const char* title, const QString& text) { return unattended_ || QMessageBox::question(this, tr_(title), text) == QMessageBox::Yes; }

bool MainWindow::may_discard(Page* page) {
    if (!page->dirty() || unattended_) return true;
    bring_up(page);
    QMessageBox box(QMessageBox::Warning, tr_("unsaved_title"), tr_("unsaved_tab_text", {{"name", page->title()}}), QMessageBox::NoButton, this);
    auto* keep = box.addButton(tr_("save"), QMessageBox::AcceptRole);
    auto* drop = box.addButton(tr_("discard"), QMessageBox::DestructiveRole);
    box.addButton(tr_("cancel"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() == keep) return page->save();
    if (box.clickedButton() != drop) return false;
    page->remove_recovery();
    return true;
}

bool MainWindow::busy(const QString& title, const std::function<void(const Host::Report&)>& work, const char* failure, bool cancellable) {
    QString error;
    std::atomic<std::size_t> done{0}, total{0};
    QFutureWatcher<void> watcher;
    QEventLoop loop;
    connect(&watcher, &QFutureWatcher<void>::finished, &loop, &QEventLoop::quit);
    // Work asked for by a language model shows no dialog: a dialog popping up with every request would take the keyboard
    // and the mouse from whatever the user is doing in another window. How far it is shows in the status bar instead.
    const bool quiet = mcp_busy_ > 0;
    std::unique_ptr<QProgressDialog> dialog;
    if (!quiet) {
        dialog = std::make_unique<QProgressDialog>(title + " …", cancellable ? tr_("cancel") : QString(), 0, 0, this), ++progress_dialogs_;
        stopped_ = false;
        if (cancellable) connect(dialog.get(), &QProgressDialog::canceled, this, [this] { stopped_ = true; });
        dialog->setWindowModality(Qt::WindowModal);
        dialog->setMinimumDuration(300);
        dialog->setValue(0);
    } else {
        stopped_ = false;
        QApplication::setOverrideCursor(Qt::BusyCursor);  // over this program's windows only
    }
    QTimer look;
    connect(&look, &QTimer::timeout, this, [&] {
        const auto all = total.load();
        if (dialog) {
            if (all) dialog->setMaximum(static_cast<int>(all)), dialog->setValue(static_cast<int>(std::min(done.load(), all - 1)));
        } else {
            say(title + (all ? QString(" %1 %").arg(100 * std::min(done.load(), all) / all) : QString(" …")), 0);
        }
    });
    look.start(60);
    ++busy_;  // nothing may read documents that are being changed
    for (auto* one : pages()) one->hold(true);
    watcher.setFuture(QtConcurrent::run([&] {
        try {
            work([&](std::size_t some, std::size_t all) { done = some, total = all; });
        } catch (const std::exception& problem) {
            error = QString::fromUtf8(problem.what());
        }
    }));
    if (!watcher.isFinished()) loop.exec(cancellable && !quiet ? QEventLoop::AllEvents : QEventLoop::ExcludeUserInputEvents);  // the dialog is modal
    watcher.waitForFinished();
    --busy_;
    for (auto* one : pages()) one->hold(busy_ > 0);
    if (quiet) {
        QApplication::restoreOverrideCursor();
        statusBar()->clearMessage();
        if (!error.isEmpty()) last_error_ = error;  // the model is told through its answer; no dialog waits for the user
        return error.isEmpty();
    }
    if (!error.isEmpty()) fail(failure, error);
    return error.isEmpty();
}

// ---- documents

void MainWindow::write_recovery() {
    for (auto* one : pages()) one->write_recovery();
}

bool MainWindow::open(const QString& given) {
    for (auto* one : pages())
        if (!one->path().isEmpty() && whole_path(one->path()) == whole_path(given)) return bring_up(one), true;
    const std::filesystem::path path = given.toStdString();
    Opens kind = Opens::Cloud;
    try {
        kind = kind_of(path);
    } catch (const std::exception& problem) {
        return fail("open_failed", problem.what()), false;
    }
    const auto opened = [&](const char* what) {  // app.open: where dialogs start next time, and what was opened
        host().remember(given.section("::", 0, 0));
        say(tr_("status_opened", {{"path", given}, {"kind", tr_(what)}}), 8000);
        return true;
    };
    if (kind == Opens::Cloud) return open_cloud(given) && opened("kind_cloud");
    const QString name = QFileInfo(given).fileName();
    if (kind == Opens::Voxels) {
        std::unique_ptr<session::VoxelEditor> map;
        if (!busy(tr_("loading_read", {{"name", name}}), [&](const Host::Report&) { map = session::VoxelEditor::open(path); })) return false;
        return host().show_voxels(std::move(map), nullptr), opened("kind_voxel");
    }
    std::unique_ptr<maps::GridMap> map;
    if (!busy(tr_("loading_read", {{"name", name}}), [&](const Host::Report&) { map = maps::GridMap::load(path); })) return false;
    return host().show_grid(std::move(map)), opened("kind_grid");
}

bool MainWindow::open_cloud(const QString& given) {
    std::string path = given.toStdString();
    std::vector<std::string> parts;
    if (!busy(tr_("dataset_scanning"), [&](const Host::Report&) { parts = datasets::parts(path); })) return false;
    if (!parts.empty()) {
        QStringList names;
        for (const auto& part : parts) names << QString::fromStdString(part);
        bool chosen = unattended_;
        const QString part = unattended_ ? names.first()
                                         : QInputDialog::getItem(this, tr_("dataset_choose"), tr_("dataset_choose_text", {{"n", QString::number(parts.size())}, {"folder", given}}), names, 0, false, &chosen);
        if (!chosen) return false;
        return open_cloud(QString::fromStdString(datasets::join(path, part.toStdString())));
    }
    std::unique_ptr<session::Document> opened;
    if (!busy(tr_("loading_read", {{"name", QFileInfo(given.section("::", 0, 0)).fileName()}}), [&](const Host::Report&) { opened = session::Document::open(path); })) return false;
    auto* page = new CloudPage(host(), tr_, tabs_);
    add_tab(page), page->show_document(std::move(opened)), filled();
    return true;
}

std::optional<std::string> MainWindow::mcp_open(const std::string& text) {
    using json = nlohmann::ordered_json;
    namespace fs = std::filesystem;
    const auto refusal = [](const char* code, const char* message) { return json{{"ok", false}, {"error", {{"code", code}, {"message", message}}}}.dump(); };
    // Below the folders the user allowed, or those of what the user has open: nowhere else.
    std::vector<fs::path> roots = mcp_roots_;
    for (auto* one : pages())
        if (auto* page = qobject_cast<CloudPage*>(one); page && page->document() && !page->path().isEmpty()) {
            const fs::path folder = fs::absolute(datasets::split(page->path().toStdString()).first);
            std::error_code ec;
            roots.push_back(fs::is_directory(folder, ec) ? folder : folder.parent_path());
        }
    if (roots.empty()) return refusal("not_allowed", "no folder was allowed to open documents from: the user starts the window with --mcp-root FOLDER, or opens a document there first");
    std::string joined;
    try {
        session::Commands checker(roots);
        const json checked = checker.checked_path(text);
        if (!checked.contains("path")) return checked.dump();
        joined = checked["path"].get<std::string>();
    } catch (const std::exception&) {
        return refusal("failed", "the path could not be checked");
    }
    if (const CloudPage* front = cloud(); front && front->document() && whole_path(front->path()) == whole_path(QString::fromStdString(joined))) return std::nullopt;  // in front already
    const auto [folder, part] = datasets::split(joined);
    try {
        if (kind_of(folder) != Opens::Cloud) return refusal("invalid_argument", "this is a voxel map or a 2D grid: these tools work on point clouds and LiDAR frames");
        if (!part) {  // a dataset of several sequences: which one is for the model to say, not for a dialog
            const auto parts = datasets::parts(folder);
            if (!parts.empty()) {
                json names = json::array();
                for (std::size_t k = 0; k < std::min<std::size_t>(parts.size(), 50); ++k) names.push_back({{"data", session::harmless(parts[k], 96)}});
                return json{{"ok", false}, {"error", {{"code", "choose_sequence"}, {"message", "this dataset holds several sequences: open one of them as path::sequence"},
                                                       {"sequences", {{"count", parts.size()}, {"truncated", parts.size() > 50}, {"items", std::move(names)}}}}}}
                    .dump();
            }
        }
    } catch (const std::exception&) {
        return refusal("failed", "this could not be read as a point cloud or as frames");
    }
    const bool before = unattended_;
    unattended_ = true;  // no dialogs in the middle of a request: what fails is told to the model
    const bool opened = open(QString::fromStdString(joined));
    unattended_ = before;
    if (!opened) return refusal("failed", "the window could not open this");
    return std::nullopt;
}

void MainWindow::new_voxels(double size) {
    host().show_voxels(std::make_unique<session::VoxelEditor>(std::span<const std::int64_t>(), size), nullptr);
    voxels()->set_tool(Tool::Add);
}

void MainWindow::new_grid(std::size_t columns, std::size_t rows, double resolution) {
    host().show_grid(std::make_unique<maps::GridMap>(rows, columns, resolution));
    grid()->set_tool(Tool::Pen);
}

bool MainWindow::save() {
    Page* now = page();
    if (!now || busy_) return false;
    if (!now->dirty()) return say(tr_("status_nothing_to_save"), 5000), true;
    return now->save();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    for (auto* one : pages())
        if (busy_ || !may_discard(one)) return event->ignore();
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event) {
    for (const auto& url : event->mimeData()->urls())
        if (url.isLocalFile()) open(url.toLocalFile());
}

}  // namespace mapbarber::app
