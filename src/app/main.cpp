// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// MapBarber C++.
//
//   mapbarber [file | frames folder | dataset[::sequence]]
//   mapbarber <path> --frames 0-49 --colour class --view top --screenshot out.png   (writes a picture and quits)
#include <QCoreApplication>
#include <vector>
#include <string>
#include <iostream>
#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QFile>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTimer>
#include <cstdio>

#include "mapbarber/cli/commandline.hpp"
#include "main_window.hpp"

namespace {
void dark(QApplication& app) {
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    const QColor window(32, 35, 42), base(24, 26, 32), text(226, 230, 238), dim(128, 134, 145), accent(79, 156, 247);
    for (const auto& [role, colour] : {std::pair{QPalette::Window, window}, {QPalette::Base, base}, {QPalette::AlternateBase, window}, {QPalette::Button, QColor(44, 48, 57)},
                                       {QPalette::WindowText, text}, {QPalette::Text, text}, {QPalette::ButtonText, text}, {QPalette::ToolTipBase, base},
                                       {QPalette::ToolTipText, text}, {QPalette::Highlight, accent}, {QPalette::HighlightedText, QColor(255, 255, 255)}, {QPalette::Link, accent}})
        p.setColor(role, colour);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) p.setColor(QPalette::Disabled, role, dim);
    app.setPalette(p);
}
}  // namespace

int main(int argc, char** argv) {
    // Work without a window (--info, --output …): no display is needed, and none is opened.
    if (const std::vector<std::string> arguments(argv + 1, argv + argc); mapbarber::cli::headless(arguments)) {
        QCoreApplication core(argc, argv);
        mapbarber::app::use_qt_for_pictures();
        return mapbarber::cli::run(arguments, std::cout, std::cerr, MAPBARBER_VERSION);
    }
    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(24);
    QSurfaceFormat::setDefaultFormat(format);
    QApplication app(argc, argv);
    QApplication::setApplicationName("MapBarber C++");
    dark(app);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.setApplicationDescription("Editor for robot maps: OctoMap octrees, point clouds and 2D occupancy grids. Without --output or --info it opens the window.");
    parser.addPositionalArgument("paths", "files to open, each in its own tab: point clouds, voxel maps, 2D grids, folders of frames, or datasets (folder::sequence)", "[paths...]");
    // Listed for --help only: with any of them the program works without a window (mapbarber/cli/commandline.hpp).
    parser.addOptions({{"info", "print a summary and exit"},
                       {{"o", "output"}, "write the (cleaned or converted) map here and exit; the extension picks the output type", "file"},
                       {"remove-islands", "voxel maps: drop groups of at most N voxels (with --output)", "N"},
                       {"clear-speckles", "2D grids: free occupied blobs of at most N cells (with --output)", "N"},
                       {"remove-outliers", "point clouds: statistical outlier removal with K neighbours (with --output)", "K RATIO"},
                       {{"r", "resolution"}, "voxel size [m] when points become voxels", "m"},
                       {"z-band", "height band [m] projected when making a 2D grid", "LOW HIGH"},
                       {"empty-free", "when making a 2D grid from 3D data, cells without obstacles are free instead of unknown"},
                       {"wall-height", "wall height [m] when a 2D grid becomes 3D", "m", "1"},
                       {"version", "print the version and exit"}});
    const QCommandLineOption frames("frames", "frames to show, such as 0-49", "first-last"), colour("colour", "height, intensity, class, instance or rgb", "mode"),
        view("view", "iso, top, front or side", "name"), zoom("zoom", "zoom factor after fitting", "factor", "1"), size("size", "window size", "WxH"),
        language("language", "en, ko, ja, zh, de or es", "code"), spin("spin", "turn the view this many times and report how long pictures take", "pictures"),
        picture("screenshot", "write a picture of the window and quit, without showing it", "file.png"),
        mcp("mcp", "let a language model work on the document in front, through the program mapbarber-mcp --window on this computer (MCP): it looks, selects "
                   "and suggests labels for you to accept. Off without this option; no network port is opened"),
        mcp_edits("mcp-edits", "as --mcp, and the model may also label directly and make objects and boxes (Ctrl+Z takes it back)"),
        mcp_pictures("mcp-pictures", "as --mcp, and the model may also ask for pictures of the points (they go to the model's provider)"),
        mcp_writes("mcp-writes", "as --mcp, and the model may also save and export, after a dry run and a confirmation"),
        mcp_control("mcp-control", "as --mcp, and the model may also open documents (below --mcp-root or beside what you opened), change the labeling rules, "
                                   "undo and redo any step, and turn the view"),
        mcp_full("mcp-full", "everything a model may do in the window: --mcp-edits --mcp-pictures --mcp-writes --mcp-control"),
        mcp_root("mcp-root", "a folder below which the model may open documents in the window (with --mcp-control or --mcp-full; may be given more than once)", "folder"),
        mcp_eval("mcp-eval-dir", "a folder for measuring: the model may write snapshots of the labels into it without asking (tool `snapshot`), and every call it "
                                 "makes is recorded there (mcp_calls.jsonl)", "folder");
    parser.addOptions({frames, colour, view, zoom, size, language, spin, picture, mcp, mcp_edits, mcp_pictures, mcp_writes, mcp_control, mcp_full, mcp_root, mcp_eval});
    parser.process(app);

    mapbarber::app::MainWindow window(parser.value(language));
    if (parser.isSet(size)) {
        const auto parts = parser.value(size).split('x');
        if (parts.size() == 2) window.resize(parts[0].toInt(), parts[1].toInt());
    }
    if (parser.isSet(picture)) window.setAttribute(Qt::WA_DontShowOnScreen), window.set_unattended(true);
    if (parser.isSet(mcp) || parser.isSet(mcp_edits) || parser.isSet(mcp_pictures) || parser.isSet(mcp_writes) || parser.isSet(mcp_control) || parser.isSet(mcp_full) ||
        parser.isSet(mcp_eval)) {
        const bool all = parser.isSet(mcp_full);
        mapbarber::session::CommandOptions allowed;
        allowed.edits = all || parser.isSet(mcp_edits), allowed.pictures = all || parser.isSet(mcp_pictures);
        allowed.writes = all || parser.isSet(mcp_writes), allowed.control = all || parser.isSet(mcp_control);
        if (parser.isSet(mcp_eval)) {  // checked here, so that a wrong folder is said at once
            std::error_code ec;
            const std::filesystem::path folder = std::filesystem::absolute(parser.value(mcp_eval).toStdString(), ec);
            if (ec || !std::filesystem::is_directory(folder, ec)) return std::fprintf(stderr, "mapbarber: --mcp-eval-dir: not a folder: %s\n", qUtf8Printable(parser.value(mcp_eval))), 2;
            allowed.eval_folder = std::filesystem::canonical(folder, ec);
        }
        std::vector<std::filesystem::path> roots;
        for (const auto& root : parser.values(mcp_root)) roots.emplace_back(root.toStdString());
        if (window.enable_mcp(allowed, roots))
            std::fprintf(stderr, "mapbarber: MCP is on (looking and suggesting%s%s%s%s). A model connects through: mapbarber-mcp --window\n", allowed.edits ? ", editing" : "",
                         allowed.pictures ? ", pictures" : "", allowed.writes ? ", saving and exporting after confirmation" : "", allowed.control ? ", opening documents, rules, undo, view" : "");
        if (!allowed.eval_folder.empty()) std::fprintf(stderr, "mapbarber: snapshots and the record of calls go to %s\n", allowed.eval_folder.c_str());
        else
            std::fprintf(stderr, "mapbarber: MCP could not be switched on: %s\n", qUtf8Printable(window.last_error()));
    }
    window.show();
    QElapsedTimer timer;
    QTimer::singleShot(0, &window, [&] {
        timer.start();
        if (!parser.positionalArguments().isEmpty()) {
            bool opened = false;  // each in a tab of its own; the options below are for the one on top
            for (const auto& path : parser.positionalArguments()) opened = window.open(path) || opened;
            if (!opened) {
                if (parser.isSet(picture)) QApplication::exit(1);
                return;
            }
            if (const auto range = parser.value(frames).split('-'); parser.isSet(frames)) window.cloud() ? (window.cloud()->show_range(range.first().toInt(), range.last().toInt()), window.cloud()->look("iso")) : void();
            using mapbarber::app::Colour;
            for (const auto& [name, mode] : {std::pair{"height", Colour::Height}, {"intensity", Colour::Intensity}, {"class", Colour::Class}, {"instance", Colour::Instance}, {"rgb", Colour::Rgb}})
                if (parser.value(colour) == name) {
                    if (window.cloud()) window.cloud()->set_colour(mode);
                    else if (window.voxels()) window.voxels()->set_labeling(mode == Colour::Class);
                }
            if (parser.isSet(view)) window.page()->look(qPrintable(parser.value(view)));
            window.page()->zoom(parser.value(zoom).toDouble());
        }
        if (!parser.isSet(picture)) return;
        auto* wait = new QTimer(&window);
        QObject::connect(wait, &QTimer::timeout, &window, [&, wait] {
            if (window.page() && window.page()->loading()) return;
            wait->stop();
            std::printf("shown after %lld ms: %zu points or voxel sides, graphics memory %.0f MB, main memory %.0f MB\n", static_cast<long long>(timer.elapsed()),
                        window.viewport() ? window.viewport()->drawn() : std::size_t{0}, static_cast<double>(mapbarber::app::gpu_bytes()) / 1e6, mapbarber::app::resident_megabytes());
            if (const int pictures = parser.value(spin).toInt(); pictures > 0 && window.viewport()) {
                const auto [every, thinned] = window.viewport()->time_pictures(pictures);
                std::printf("a picture of %zu points or voxels: %.1f ms; while the view moves: %.1f ms with %zu points or sides\n", window.viewport()->total(), every, thinned,
                            window.viewport()->drawn());
            }
            QApplication::processEvents();  // lay out the last texts
            const bool saved = window.grab().save(parser.value(picture));
            QApplication::exit(saved && window.last_error().isEmpty() ? 0 : 1);
        });
        wait->start(10);
    });
    return QApplication::exec();
}
