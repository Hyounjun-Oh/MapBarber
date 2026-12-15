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
        picture("screenshot", "write a picture of the window and quit, without showing it", "file.png");
    parser.addOptions({frames, colour, view, zoom, size, language, spin, picture});
    parser.process(app);

    mapbarber::app::MainWindow window(parser.value(language));
    if (parser.isSet(size)) {
        const auto parts = parser.value(size).split('x');
        if (parts.size() == 2) window.resize(parts[0].toInt(), parts[1].toInt());
    }
    if (parser.isSet(picture)) window.setAttribute(Qt::WA_DontShowOnScreen), window.set_unattended(true);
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
