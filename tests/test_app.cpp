// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The window itself: real mouse and key events, and what ends up in which pixel. Needs a display with OpenGL 3.3 (a
// private Xvfb will do): ctest runs it only when DISPLAY is set.
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QImage>
#include <QDir>
#include <QStandardPaths>
#include <QStatusBar>
#include <QSurfaceFormat>
#include <QTest>
#include <QTreeWidget>
#include <QWheelEvent>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <future>
#include <set>
#include <nlohmann/json.hpp>

#include "main_window.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/labels/boxes.hpp"
#include "mapbarber/mcp/window.hpp"
#include "mapbarber/session/commands.hpp"
#include "mapbarber/memory/ledger.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using app::Colour;

// Qt's complaints that something of a window was touched from another thread: each of them can end the program.
std::atomic<int> wrong_thread{0};
QtMessageHandler qt_default = nullptr;
void watch_messages(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (message.contains("another thread") || message.contains("different thread") || message.contains("Cannot create children")) ++wrong_thread;
    if (qt_default) qt_default(type, context, message);
}

namespace {
const fs::path kStreet = fs::path(MAPBARBER_GOLDEN_DIR) / "tracking" / "street";

void settle(app::MainWindow& window) {
    const auto loading = [&] { return window.page() && window.page()->loading(); };
    QApplication::setActiveWindow(&window);  // a bare X server has no window manager to do it
    for (int i = 0; i < 400 && (i < 5 || loading()); ++i) QTest::qWait(10);
}

// The colour drawn where a world point should be.
QColor at(app::MainWindow& window, const Eigen::Vector3d& world) {
    auto& view = *window.viewport();
    const auto pixel = view.camera().project(world, view.width(), view.height());
    REQUIRE(pixel);
    const QImage image = view.grabFramebuffer();
    const double ratio = static_cast<double>(image.width()) / view.width();
    return image.pixelColor(static_cast<int>((*pixel)[0] * ratio), static_cast<int>((*pixel)[1] * ratio));
}
bool background(const QColor& c) { return c.red() < 40 && c.green() < 40 && c.blue() < 45; }

void drag(QWidget& widget, QPoint from, QPoint to, Qt::MouseButton button) {
    QTest::mousePress(&widget, button, Qt::NoModifier, from);
    for (int k = 1; k <= 4; ++k) {
        const QPointF p = from + (to - from) * k / 4.0;
        QMouseEvent move(QEvent::MouseMove, p, widget.mapToGlobal(p), Qt::NoButton, button, Qt::NoModifier);
        QApplication::sendEvent(&widget, &move);
    }
    QTest::mouseRelease(&widget, button, Qt::NoModifier, to);
}
}  // namespace

TEST_CASE("points are drawn where the camera says, in their colours, and hidden with their class") {
    const fs::path file = fs::temp_directory_path() / "mapbarber_pixels.pcd";
    std::ofstream(file) << "VERSION 0.7\nFIELDS x y z rgb label\nSIZE 4 4 4 4 4\nTYPE F F F U U\nCOUNT 1 1 1 1 1\nWIDTH 3\nHEIGHT 1\n"
                           "VIEWPOINT 0 0 0 1 0 0 0\nPOINTS 3\nDATA ascii\n0 0 0 16711680 1\n10 0 0 65280 2\n0 10 0 255 3\n";
    app::MainWindow window("en");
    window.resize(1300, 800), window.set_unattended(true), window.show();
    REQUIRE(window.open(QString::fromStdString(file.string())));
    window.page()->look("top"), settle(window);
    const Eigen::Vector3d red(0, 0, 0), green(10, 0, 0), blue(0, 10, 0);
    window.cloud()->set_colour(Colour::Rgb);
    window.cloud()->panel().size->setValue(12);  // the axes start at the red point: look at the other two
    CHECK(at(window, green).green() > 180);
    CHECK(at(window, green).red() < 40);
    CHECK(at(window, blue).blue() > 180);
    CHECK(background(at(window, {7, 7, 0})));
    window.cloud()->set_colour(Colour::Height);
    CHECK(at(window, blue).isValid());
    window.cloud()->set_colour(Colour::Class);
    const auto rgb = window.cloud()->document()->classes().rgb(2);
    const QColor drawn = at(window, green);
    CHECK((std::abs(drawn.red() - rgb[0]) < 30 && std::abs(drawn.green() - rgb[1]) < 30 && std::abs(drawn.blue() - rgb[2]) < 30));
    auto* classes = window.cloud()->panel().classes;
    for (int row = 0; row < classes->topLevelItemCount(); ++row)
        if (classes->topLevelItem(row)->data(0, Qt::UserRole).toInt() == 2) classes->topLevelItem(row)->setCheckState(app::Panel::kShown, Qt::Unchecked);
    CHECK(background(at(window, green)));
    CHECK_FALSE(background(at(window, blue)));
    fs::remove(file);
}

TEST_CASE("the mouse turns, moves and zooms the view") {
    app::MainWindow window("en");
    window.resize(1300, 800), window.set_unattended(true), window.show();
    REQUIRE(window.open(QString::fromStdString(kStreet.string())));
    settle(window);
    auto& view = *window.viewport();
    auto& camera = view.camera();
    const Eigen::Vector3d focus = camera.focus(), eye = camera.eye();
    const double far = camera.distance();
    drag(view, {300, 300}, {400, 330}, Qt::LeftButton);
    CHECK((camera.focus() - focus).norm() < 1e-9);
    CHECK((camera.eye() - eye).norm() > 1.0);
    CHECK(std::abs(camera.distance() - far) < 1e-6);
    const Eigen::Vector3d there = camera.focus();
    const auto before = *camera.project(there, view.width(), view.height());
    drag(view, {300, 300}, {360, 280}, Qt::MiddleButton);
    const auto after = *camera.project(there, view.width(), view.height());
    CHECK((std::abs(after[0] - before[0] - 60) < 1 && std::abs(after[1] - before[1] + 20) < 1));  // the scene follows the hand
    QWheelEvent wheel(QPointF(300, 300), view.mapToGlobal(QPointF(300, 300)), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&view, &wheel);
    CHECK(camera.distance() < far * 0.9);
    QTest::keyClick(&window, Qt::Key_7);
    CHECK(camera.forward()[2] < -0.999);
    settle(window);
    CHECK(window.last_error().isEmpty());
}

TEST_CASE("frames, anchors, languages and other documents") {
    const auto held = memory::Ledger::instance().total();
    const auto graphics = app::gpu_bytes();
    {
        app::MainWindow window("ko");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString(kStreet.string())));
        settle(window);
        auto& view = *window.viewport();
        CHECK(view.total() == 10809);
        window.cloud()->show_range(2, 5), settle(window);
        CHECK(view.total() > 40000);
        CHECK(view.drawn() == view.total());
        QTest::keyClick(&window, Qt::Key_Period);  // one frame on
        auto* slider = window.findChild<app::FrameRange*>();
        QTest::keyClick(slider, Qt::Key_Right);    // the whole range on: 3-6 to 7-10
        settle(window);
        const auto labels = window.findChildren<QLabel*>();
        CHECK(std::any_of(labels.begin(), labels.end(), [](QLabel* l) { return l->text().startsWith("000007 … 000010"); }));
        // fixed to the sensor, the view moves with it
        auto* bar = window.findChild<app::TimelineBar*>();
        bar->findChild<QComboBox*>()->setCurrentIndex(1);
        const Eigen::Vector3d sensor = window.cloud()->document()->pose(7).block<3, 1>(0, 3);
        const auto before = *view.camera().project(sensor, view.width(), view.height());
        window.cloud()->show_range(12, 12);
        const auto after = *view.camera().project(window.cloud()->document()->pose(12).block<3, 1>(0, 3), view.width(), view.height());
        CHECK((after - before).norm() < 1e-6);
        settle(window);
        // fixed to the chosen box, the view follows its object: object 3 is boxed in frames 0 and 5
        bar->findChild<QComboBox*>()->setCurrentIndex(2);
        window.cloud()->show_frames({0}), settle(window);
        auto& boxes = *window.cloud()->panel().boxes;
        QTreeWidgetItem* third = nullptr;
        for (int row = 0; row < boxes.topLevelItemCount(); ++row)
            if (boxes.topLevelItem(row)->data(1, Qt::UserRole).toULongLong() == 2) third = boxes.topLevelItem(row);
        REQUIRE(third != nullptr);
        boxes.setCurrentItem(third), settle(window);
        const auto centre_of = [&](std::size_t frame) {
            auto& doc = *window.cloud()->document();
            for (const auto& box : doc.frame(frame).boxes)
                if (box.instance == 3) return Eigen::Vector3d(labels::moved(box, doc.frame(frame).pose).center.data());
            FAIL("no box of object 3");
            return Eigen::Vector3d();
        };
        const auto on_screen = *view.camera().project(centre_of(0), view.width(), view.height());
        window.cloud()->show_frames({5}), settle(window);
        CHECK((*view.camera().project(centre_of(5), view.width(), view.height()) - on_screen).norm() < 1e-6);
        bar->findChild<QComboBox*>()->setCurrentIndex(0);
        // any frames, chosen in the list
        window.cloud()->show_frames({3, 9, 11}), settle(window);
        CHECK(window.cloud()->editor()->shown() == std::vector<std::size_t>{3, 9, 11});
        auto& list = *window.cloud()->panel().frame_list;
        CHECK(list.selectedItems().size() == 3);
        CHECK(list.item(9)->isSelected());
        list.clearSelection(), list.item(4)->setSelected(true), list.item(6)->setSelected(true);
        window.cloud()->panel().frames_show->click(), settle(window);
        CHECK(window.cloud()->editor()->shown() == std::vector<std::size_t>{4, 6});
        window.cloud()->panel().frames_forward->click(), settle(window);
        CHECK(window.cloud()->editor()->shown() == std::vector<std::size_t>{5, 7});
        // labeling one frame only
        auto& paint = *window.cloud()->panel().paint_frame;
        REQUIRE(paint.count() == 3);
        paint.setCurrentIndex(2);
        CHECK(window.cloud()->editor()->paint_frame == std::optional<std::size_t>(7));
        // without poses, and with them again
        window.cloud()->panel().no_poses->click(), settle(window);
        CHECK_FALSE(window.cloud()->document()->sequence()->poses().has_value());
        CHECK(window.cloud()->document()->pose(7).isIdentity());
        CHECK(window.cloud()->panel().pose_source->text().contains(app::Translator("ko")("frames_poses_none")));
        window.cloud()->document()->use_poses(kStreet / "poses.txt");
        CHECK_FALSE(window.cloud()->document()->frame(7).pose.isIdentity());
        window.cloud()->show_range(0, 0), settle(window);
        // texts follow the language
        for (auto* action : window.findChildren<QAction*>())
            if (action->text() == "Deutsch") action->trigger();
        settle(window);
        CHECK(window.findChild<QDockWidget*>()->windowTitle() == app::Translator("de")("labels"));
        CHECK(window.cloud()->panel().apply->text().startsWith(app::Translator("de")("label_apply").section("{name}", 0, 0)));  // names the class
        // another document gets a tab of its own; a bad one changes nothing
        const std::size_t shown_before = view.total();
        REQUIRE(window.open(QString::fromStdString((fs::path(MAPBARBER_GOLDEN_DIR) / "nuscenes" / "nuscenes::v1.0-mini/scene-0103").string())));
        settle(window);
        CHECK(window.pages().size() == 2);
        CHECK(window.viewport() != &view);
        CHECK(window.viewport()->total() == 300);
        CHECK_FALSE(window.open("/nowhere/at all.pcd"));
        CHECK_FALSE(window.last_error().isEmpty());
        CHECK(window.pages().size() == 2);
        CHECK(window.viewport()->total() == 300);
        REQUIRE(window.open(QString::fromStdString((kStreet / "." ).lexically_normal().string())));  // open already: its tab comes up
        CHECK(window.pages().size() == 2);
        CHECK(window.viewport() == &view);
        CHECK(view.total() == shown_before);
        QTest::keyClick(&window, Qt::Key_W, Qt::ControlModifier);
        CHECK(window.pages().size() == 1);
        CHECK(window.viewport()->total() == 300);
    }
    CHECK(memory::Ledger::instance().total() == held);
    CHECK(app::gpu_bytes() == graphics);  // the graphics card has everything back
}

TEST_CASE("a labeling session with mouse and keys: brush, rectangle, smart pick, boxes, tracking, undo, saving") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_app_session";
    fs::remove_all(folder);
    fs::copy(kStreet, folder, fs::copy_options::recursive);
    const auto held = memory::Ledger::instance().total();
    std::vector<std::uint32_t> saved;
    std::size_t boxes_saved = 0;
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        CHECK(window.page() == nullptr);  // nothing is open yet: nothing to copy, and nothing may be deleted then
        window.write_recovery();
        CHECK(fs::exists(fs::current_path()));
        REQUIRE(window.open(QString::fromStdString(folder.string())));
        settle(window);
        auto& view = *window.viewport();
        auto& editor = *window.cloud()->editor();
        const auto pixel = [&](const Eigen::Vector3d& world) {
            const auto at = *view.camera().project(world, view.width(), view.height());
            return QPoint(static_cast<int>(std::lround(at[0])), static_cast<int>(std::lround(at[1])));
        };
        const auto labeled = [&](std::uint16_t number) { return session::count(editor.with_class(number)); };
        // a point of the wall in front, seen from the side
        view.focus({8, 6.5, 0.5}, {14, 7.2, 3}), settle(window);
        view.camera().place({11, -2, 3}, {11, 7, 1.5}, {0, 0, 1}), view.update(), settle(window);
        const auto wall = editor.within({12.5, 7.0, 2.0}, 0.6);
        REQUIRE(session::count(wall) > 3);
        const Eigen::Vector3d spot = window.cloud()->document()->frame(0).world(wall[0].ids[0]);

        // the brush: key B, class chosen, a click labels what lies within its radius
        QTest::keyClick(&window, Qt::Key_B);
        CHECK(view.tool() == app::Tool::Label);
        window.cloud()->set_active(3);
        auto* radius = &window.cloud()->radius();
        radius->setValue(0.5);
        const auto picked = view.pick(pixel(spot));
        REQUIRE(picked);
        const Eigen::Vector3d centre = window.cloud()->document()->frame(picked->frame).world(picked->point);
        CHECK((centre - spot).norm() < 0.4);
        const std::size_t would = session::count(editor.writable(editor.within(centre, 0.5)));
        REQUIRE(would > 0);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, pixel(spot));
        CHECK(labeled(3) == would);
        CHECK(window.windowTitle().startsWith("● "));
        settle(window);
        // painted with Ctrl held: one undo step for the whole stroke
        QTest::mousePress(&view, Qt::LeftButton, Qt::ControlModifier, pixel(spot));
        for (int k = 1; k <= 6; ++k) {
            const QPointF p = pixel(spot + Eigen::Vector3d(-0.5 * k, 0, 0));
            QMouseEvent move(QEvent::MouseMove, p, view.mapToGlobal(p), Qt::NoButton, Qt::LeftButton, Qt::ControlModifier);
            QApplication::sendEvent(&view, &move);
        }
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::ControlModifier, pixel(spot + Eigen::Vector3d(-3, 0, 0)));
        CHECK(labeled(3) > would);
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
        CHECK(labeled(3) == would);
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
        CHECK(labeled(3) == 0);
        CHECK_FALSE(window.windowTitle().startsWith("● "));  // back at what is on disk
        QTest::keyClick(&window, Qt::Key_Y, Qt::ControlModifier);
        CHECK(labeled(3) == would);

        // a rectangle selects, the selection is drawn pink, Enter labels it
        QTest::keyClick(&window, Qt::Key_V);
        const QPoint from = pixel({9.0, 7.0, 3.5}), to = pixel({11.5, 7.0, 1.2});
        QTest::mousePress(&view, Qt::LeftButton, Qt::ShiftModifier, from);
        QTest::mouseMove(&view, to);
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::ShiftModifier, to);
        const std::size_t selected = editor.selected();
        REQUIRE(selected > 20);
        settle(window);
        std::optional<Eigen::Vector3d> inside;
        const auto now_selected = editor.selection();
        for (const auto p : now_selected[0].ids)
            if (const auto seen = view.pick(pixel(window.cloud()->document()->frame(0).world(p))); seen && seen->point == p) { inside = window.cloud()->document()->frame(0).world(p); break; }
        REQUIRE(inside);
        const QColor pink = at(window, *inside);
        CHECK((pink.red() > 150 && pink.green() < 110 && pink.blue() > 110));
        window.cloud()->set_active(6);
        QTest::keyClick(&window, Qt::Key_Return);
        CHECK(editor.selected() == 0);
        CHECK(labeled(6) == selected);
        // the rectangle again: those points are protected now
        QTest::mousePress(&view, Qt::LeftButton, Qt::ShiftModifier, from);
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::ShiftModifier, to);
        CHECK(editor.selected() < selected / 10);
        QTest::keyClick(&window, Qt::Key_Escape);
        CHECK(view.tool() == app::Tool::View);
        QTest::keyClick(&window, Qt::Key_Escape);
        CHECK(editor.selected() == 0);

        // the smart pick takes the pole of frame 2 as an object of its own
        window.cloud()->show_range(2, 2), settle(window);
        view.camera().place({4, -3, 3}, {4.1, 6.5, 2}, {0, 0, 1}), view.update(), settle(window);
        QTest::keyClick(&window, Qt::Key_W);
        const auto pole = editor.within({4.1, 6.45, 2.0}, 0.5);
        REQUIRE(session::count(pole) > 5);
        std::optional<QPoint> on_pole;
        for (const auto p : pole[0].ids)
            if (const auto seen = view.pick(pixel(window.cloud()->document()->frame(2).world(p))); seen && seen->point == p) on_pole = pixel(window.cloud()->document()->frame(2).world(p));
        REQUIRE(on_pole);
        window.cloud()->panel().own_object->setChecked(true);
        window.cloud()->set_active(5);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, *on_pole);
        settle(window);
        const std::size_t found = editor.selected();
        CHECK(found > 5);
        QTest::keyClick(&window, Qt::Key_Return);
        CHECK(labeled(5) == found);
        QTest::mouseClick(window.cloud()->panel().boxes_class, Qt::LeftButton);
        settle(window);
        CHECK(window.cloud()->panel().boxes->topLevelItemCount() == 1);
        // the box list: choosing a box shows its numbers, and a number typed in moves it
        window.cloud()->panel().boxes->setCurrentItem(window.cloud()->panel().boxes->topLevelItem(0));
        auto* x = window.cloud()->panel().box_fields[0];
        const double before = x->value();
        CHECK(std::abs(before - 4.1) < 0.4);
        x->setValue(before + 0.25);
        CHECK(std::abs(editor.world_box(2, 0).center[0] - before - 0.25) < 1e-6);
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
        CHECK(std::abs(editor.world_box(2, 0).center[0] - before) < 1e-3);

        // automatic labeling through the frames shown, from the boxes of frame 0, as one step
        window.cloud()->show_range(0, 4), settle(window);
        const int rows = window.cloud()->panel().boxes->topLevelItemCount();
        QTest::mouseClick(window.cloud()->panel().track, Qt::LeftButton);
        settle(window);
        CHECK(window.cloud()->panel().boxes->topLevelItemCount() > rows + 5);
        CHECK(window.statusBar()->currentMessage().contains("boxes"));
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
        CHECK(window.cloud()->panel().boxes->topLevelItemCount() == rows);
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        CHECK(window.cloud()->panel().boxes->topLevelItemCount() > rows + 5);

        // a safety copy while unsaved; gone once saved
        window.write_recovery();
        CHECK(QDir(window.cloud()->recovery_folder()).exists());
        QTest::keyClick(&window, Qt::Key_S, Qt::ControlModifier);
        settle(window);
        CHECK_FALSE(editor.dirty());
        CHECK_FALSE(QDir(window.cloud()->recovery_folder()).exists());
        CHECK(window.last_error().isEmpty());
        saved.assign(window.cloud()->document()->frame(2).labels.begin(), window.cloud()->document()->frame(2).labels.end());
        boxes_saved = window.cloud()->document()->frame(3).boxes.size();
        CHECK(boxes_saved > 0);

        // more work, then a "crash": only the copy is left
        window.cloud()->set_active(1);
        window.cloud()->panel().own_object->setChecked(false);
        editor.label(editor.within({0, 0, 0}, 8.0), 1);
        window.write_recovery();
    }
    CHECK(memory::Ledger::instance().total() == held);
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString(folder.string())));
        settle(window);
        CHECK(window.cloud()->editor()->dirty());  // brought back, not saved yet
        CHECK(session::count(window.cloud()->editor()->with_class(1)) > 100);
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
        CHECK(session::count(window.cloud()->editor()->with_class(1)) == 0);
        const auto& frame = window.cloud()->document()->frame(2);
        CHECK(std::vector<std::uint32_t>(frame.labels.begin(), frame.labels.end()) == saved);
        CHECK(window.cloud()->document()->frame(3).boxes.size() == boxes_saved);
        window.cloud()->remove_recovery();
    }
    fs::remove_all(folder);
}

TEST_CASE("review tools, the ruler, labels made elsewhere and benchmark layouts in the window") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_app_review", out = fs::temp_directory_path() / "mapbarber_app_exported";
    fs::remove_all(folder), fs::remove_all(out);
    fs::copy(kStreet, folder, fs::copy_options::recursive);
    const auto held = memory::Ledger::instance().total();
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString(folder.string())));
        window.cloud()->show_range(0, 3), settle(window);
        auto& view = *window.viewport();
        auto& panel = window.cloud()->panel();
        auto& editor = *window.cloud()->editor();
        const auto press = [&](QPushButton* button) { QTest::mouseClick(button, Qt::LeftButton), settle(window); };
        const auto undo = [&] { QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier); };

        // ---- ruler: two clicks; Shift keeps to one axis; Esc takes the first point back, then the tool
        view.camera().place({11, -2, 3}, {11, 7, 1.5}, {0, 0, 1}), view.update(), settle(window);
        std::vector<std::pair<QPoint, Eigen::Vector3d>> seen;
        const auto near_wall = editor.within({12.0, 7.0, 2.0}, 2.0);
        for (const auto& part : near_wall)
            for (const auto p : part.ids) {
                const Eigen::Vector3d world = window.cloud()->document()->frame(part.frame).world(p);
                const auto on = view.camera().project(world, view.width(), view.height());
                if (!on || seen.size() >= 40) continue;
                const QPoint pixel(static_cast<int>(std::lround((*on)[0])), static_cast<int>(std::lround((*on)[1])));
                if (const auto picked = view.point_at(pixel)) seen.emplace_back(pixel, *picked);
            }
        REQUIRE(seen.size() > 10);
        QTest::keyClick(&window, Qt::Key_I);
        CHECK(view.tool() == app::Tool::Measure);
        const auto [first, from] = seen.front();
        const auto [second, to] = *std::max_element(seen.begin(), seen.end(), [&](const auto& a, const auto& b) { return (a.second - from).norm() < (b.second - from).norm(); });
        REQUIRE((to - from).norm() > 0.5);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, first);
        CHECK(panel.measured->text().toStdString() == app::Translator("en")("ruler_second").toStdString());
        QTest::keyClick(&window, Qt::Key_Escape);
        CHECK(panel.measured->text().toStdString() == app::Translator("en")("ruler_hint").toStdString());
        CHECK(view.tool() == app::Tool::Measure);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, first);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, second);
        CHECK(panel.measured->text().startsWith(QString("Distance %1 m").arg((to - from).norm(), 0, 'f', 3)));
        settle(window);
        const auto texts = view.findChildren<QLabel*>();
        CHECK(std::any_of(texts.begin(), texts.end(), [&](QLabel* l) { return l->isVisible() && l->text() == QString("%1 m").arg((to - from).norm(), 0, 'f', 3); }));
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, first);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::ShiftModifier, second);
        CHECK(panel.measured->text().startsWith(QString("Distance %1 m").arg((to - from).cwiseAbs().maxCoeff(), 0, 'f', 3)));
        CHECK(panel.measured->text().contains("2"));  // and the sum of both
        CHECK(editor.selected() == 0);
        CHECK_FALSE(editor.dirty());
        // every measurement is kept: a row for all of them, then one for each; one can be chosen, and removed
        auto& kept = *panel.measurements;
        REQUIRE(kept.count() == 3);
        CHECK(kept.currentRow() == 2);  // the one just made
        kept.setCurrentRow(1);
        CHECK(panel.measured->text().startsWith(QString("Distance %1 m").arg((to - from).norm(), 0, 'f', 3)));
        kept.setCurrentRow(0);
        CHECK(panel.measured->text().startsWith("#1"));
        CHECK(panel.measured->text().contains("Total"));
        CHECK_FALSE(panel.ruler_remove->isEnabled());  // all of them cannot be removed with it
        kept.setCurrentRow(1);
        press(panel.ruler_remove);
        REQUIRE(kept.count() == 2);
        CHECK(kept.currentRow() == 1);  // the one that followed
        CHECK(panel.measured->text().startsWith(QString("Distance %1 m").arg((to - from).cwiseAbs().maxCoeff(), 0, 'f', 3)));
        press(panel.ruler_clear);
        CHECK(kept.count() == 0);
        CHECK(panel.measured->text().toStdString() == app::Translator("en")("ruler_hint").toStdString());
        QTest::keyClick(&window, Qt::Key_Escape);
        CHECK(view.tool() == app::Tool::View);

        // ---- a box is chosen, its points selected: Delete is for the points, not for the box
        const auto boxes = [&] { return panel.boxes->topLevelItemCount(); };
        const int had = boxes();
        REQUIRE(had > 0);
        panel.boxes->setCurrentItem(panel.boxes->topLevelItem(0));
        press(panel.select_in_box);
        const std::size_t in_box = editor.selected();
        REQUIRE(in_box > 10);
        QTest::keyClick(&window, Qt::Key_Delete);
        CHECK(boxes() == had);
        CHECK(session::count(editor.in_box(0, 0)) == in_box);  // still there, without their labels
        const auto& frame = window.cloud()->document()->frame(0);
        const auto cleared = editor.in_box(0, 0);
        CHECK(std::all_of(cleared[0].ids.begin(), cleared[0].ids.end(), [&](std::uint32_t p) { return frame.cls(p) == 0; }));
        undo();
        CHECK_FALSE(editor.dirty());

        // ---- points beside boxes
        const auto box = editor.world_box(0, 0);
        {
            const session::LabelEditor::Step step(editor);
            editor.rule = session::Rule::All;
            editor.assign(editor.within({6.0, 7.0, 1.5}, 0.4), box.cls, box.instance);
            editor.rule = session::Rule::Unlabeled;
        }
        press(panel.select_strays);
        CHECK(editor.selected() > 10);
        QTest::qWait(300);  // the counts in the list follow a moment later
        bool told = false;
        for (int row = 0; row < boxes(); ++row) told = told || panel.boxes->topLevelItem(row)->text(2).contains("stray") || panel.boxes->topLevelItem(row)->text(2).contains("outside");
        CHECK(told);
        QTest::keyClick(&window, Qt::Key_Delete);
        press(panel.select_strays);
        CHECK(editor.selected() == 0);
        while (editor.can_undo()) undo();
        press(panel.select_left);
        const std::size_t left = editor.selected();
        REQUIRE(left > 0);
        const auto beside = editor.selection();
        const auto held_by = editor.world_box(0, 0);
        press(panel.take_left);
        for (const auto& part : beside)
            for (const auto p : part.ids) CHECK(window.cloud()->document()->frame(part.frame).object(p) > 0);
        const auto wider = editor.world_box(0, 0);
        CHECK(wider.size[0] * wider.size[1] * wider.size[2] >= held_by.size[0] * held_by.size[1] * held_by.size[2]);
        while (editor.can_undo()) undo();

        // ---- review
        {
            const session::LabelEditor::Step step(editor);
            editor.label(editor.within({12.0, 7.0, 2.0}, 3.0), 3);
            editor.rule = session::Rule::All;
            editor.label(editor.within({12.0, 7.0, 2.0}, 0.15), 6);
            editor.rule = session::Rule::Unlabeled;
        }
        press(panel.disagree);
        CHECK(editor.selected() == session::count(editor.disagreeing()));
        press(panel.islands);
        CHECK(editor.selected() == session::count(editor.islands(panel.gap->value(), 20)));
        CHECK(editor.selected() > 0);
        press(panel.conflicts);
        CHECK(editor.selected() == session::count(editor.conflicts(panel.frame_radius->value())));
        CHECK(editor.suggestions() == 0);
        press(panel.fill);
        const std::size_t filled = editor.suggestions();
        CHECK(filled > 0);
        press(panel.propagate);
        CHECK(window.cloud()->document()->labeled(4));
        CHECK(window.statusBar()->currentMessage().contains("12"));
        undo();
        CHECK(editor.suggestions() == filled);
        press(panel.accept);
        CHECK(editor.suggestions() == 0);

        // ---- labels made elsewhere, then benchmark layouts, never over the scans
        REQUIRE(window.cloud()->import_labels(QString::fromStdString((fs::path(MAPBARBER_GOLDEN_DIR) / "review" / "predicted").string())));
        CHECK(editor.suggestions() > 0);
        exporting::Wanted wanted;
        wanted.nuscenes = true;
        REQUIRE(window.cloud()->export_to(QString::fromStdString(out.string()), wanted));
        CHECK(window.statusBar()->currentMessage().contains("16"));
        for (const char* file : {"velodyne/000015.bin", "labels/000000.label", "label_2/000000.txt", "tracking/label_02/0000.txt", "openpcdet/points/000003.npy", "semantic-kitti.yaml"}) {
            INFO(file);
            CHECK(fs::is_regular_file(out / file));
        }
        CHECK(editor.dirty());
        CHECK(window.last_error().isEmpty());
        CHECK_FALSE(window.cloud()->export_to(QString::fromStdString(folder.string()), wanted));
        CHECK_FALSE(window.last_error().isEmpty());
        CHECK_FALSE(window.cloud()->import_labels("/nowhere"));
        window.cloud()->remove_recovery();
    }
    CHECK(memory::Ledger::instance().total() == held);
    fs::remove_all(folder), fs::remove_all(out);
}

TEST_CASE("a voxel map in the window: tools, box and slice with their handles, labeling, saving, and points into voxels") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_app_voxels";
    fs::remove_all(folder), fs::create_directories(folder);
    fs::copy(fs::path(MAPBARBER_GOLDEN_DIR) / "voxels" / "room.bt", folder / "room.bt");
    const auto held = memory::Ledger::instance().total();
    const auto graphics = app::gpu_bytes();
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString(kStreet.string())));
        REQUIRE(window.open(QString::fromStdString((folder / "room.bt").string())));
        CHECK(window.cloud() == nullptr);
        REQUIRE(window.voxels());
        auto& page = *window.voxels();
        auto& view = page.viewport();
        auto& panel = page.panel();
        auto& editor = *page.editor();
        const auto ready = [&] {
            QApplication::setActiveWindow(&window);
            for (int i = 0; i < 400 && (i < 8 || view.loading()); ++i) QTest::qWait(10);
        };
        const auto press = [&](QPushButton* button) { QTest::mouseClick(button, Qt::LeftButton), ready(); };
        const auto pixel = [&](const Eigen::Vector3d& world) {
            const auto at = *view.camera().project(world, view.width(), view.height());
            return QPoint(static_cast<int>(std::lround(at[0])), static_cast<int>(std::lround(at[1])));
        };
        const auto undo = [&] { QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier); };
        const auto colour = [&](const QPoint& at) {
            const QImage image = view.grabFramebuffer();
            const double ratio = static_cast<double>(image.width()) / view.width();
            return image.pixelColor(static_cast<int>(at.x() * ratio), static_cast<int>(at.y() * ratio));
        };
        view.camera().place({3.0, -6.0, 6.5}, {3.0, 2.0, 0.6}, {0, 0, 1}), view.update(), ready();
        const std::size_t voxels = editor.voxels().size();
        const QPoint middle(view.width() / 2, view.height() / 2);
        CHECK_FALSE(background(colour(middle)));
        CHECK(background(colour({view.width() / 2, 8})));

        // ---- select, delete, add: B means adding here, not the label brush
        QTest::keyClick(&window, Qt::Key_V);
        panel.brush->setValue(5);
        const std::size_t would = [&] { std::size_t n = 0; for (const auto key : editor.target(view.ray(middle), 5)) n += editor.voxels().contains(key); return n; }();
        REQUIRE(would > 5);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, middle);
        CHECK(editor.selected().size() == would);
        ready();
        const QColor pink = colour(middle);
        CHECK((pink.red() > 120 && pink.green() < 100 && pink.blue() > 90));
        QTest::keyClick(&window, Qt::Key_Delete);
        CHECK(editor.voxels().size() == voxels - would);
        CHECK(window.windowTitle().startsWith("● "));
        undo();
        CHECK(editor.voxels().size() == voxels);
        CHECK_FALSE(window.windowTitle().startsWith("● "));
        QTest::keyClick(&window, Qt::Key_B);
        CHECK(view.tool() == app::Tool::Add);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, middle);
        CHECK(editor.changes().added > 10);
        ready();
        const QColor fresh = colour(middle);  // what was added is white until it is saved
        CHECK((fresh.red() > 150 && std::abs(fresh.red() - fresh.blue()) < 25));
        undo();
        QTest::keyClick(&window, Qt::Key_E);
        panel.brush->setValue(3);
        QTest::mousePress(&view, Qt::LeftButton, Qt::ControlModifier, middle);  // a stroke: one undo step
        for (int k = 1; k <= 5; ++k) {
            const QPointF p = middle + QPoint(12 * k, 0);
            QMouseEvent move(QEvent::MouseMove, p, view.mapToGlobal(p), Qt::NoButton, Qt::LeftButton, Qt::ControlModifier);
            QApplication::sendEvent(&view, &move);
        }
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::ControlModifier, middle + QPoint(60, 0));
        CHECK(editor.voxels().size() < voxels - 20);
        undo();
        CHECK(editor.voxels().size() == voxels);
        CHECK_FALSE(editor.can_undo());

        // ---- the box: numbers, and its handles pulled with the mouse
        QTest::keyClick(&window, Qt::Key_Escape);
        CHECK(view.tool() == app::Tool::View);
        const double wanted[6] = {2.0, 3.0, 1.0, 2.0, 0.0, 1.0};
        for (std::size_t k = 0; k < 6; ++k) panel.box[k]->setValue(wanted[k]);
        panel.show_box->setChecked(true);
        ready();
        const auto pull = [&](const Eigen::Vector3d& from, const Eigen::Vector3d& to, double push, const Eigen::Vector3d& along) {
            const Eigen::Vector3d stand = along * push * view.camera().pixel_size(view.height());
            drag(view, pixel(from + stand), pixel(to + stand), Qt::LeftButton);
        };
        const Eigen::Vector3d eye = view.camera().eye();
        pull({3.0, 1.5, 0.5}, {3.6, 1.5, 0.5}, 14, {1, 0, 0});
        CHECK(std::abs(panel.box[1]->value() - 3.6) < 0.051);
        CHECK(panel.box[0]->value() == 2.0);
        CHECK((view.camera().eye() - eye).norm() < 1e-9);  // the view does not turn meanwhile
        const double width = panel.box[1]->value() - panel.box[0]->value();
        pull({(panel.box[0]->value() + panel.box[1]->value()) / 2, 1.5, 0.5}, {(panel.box[0]->value() + panel.box[1]->value()) / 2, 1.5, 1.0}, 44, {0, 0, 1});
        CHECK(std::abs(panel.box[4]->value() - 0.5) < 0.051);
        CHECK(std::abs(panel.box[5]->value() - panel.box[4]->value() - 1.0) < 1e-9);
        CHECK(std::abs(panel.box[1]->value() - panel.box[0]->value() - width) < 1e-9);
        press(panel.box_fill);
        CHECK(editor.changes().added > 1000);
        press(panel.box_select);
        press(panel.delete_selection);
        CHECK(editor.selected().empty());
        undo(), undo();
        CHECK(editor.voxels().size() == voxels);
        panel.show_box->setChecked(false);

        // ---- the slice: hides, protects, and follows its handle
        panel.sliced->setChecked(true);
        ready();
        const double height = panel.position->value();
        const std::size_t below = editor.visible_count();
        CHECK((below > 0 && below < voxels));
        const auto centre = editor.bounds().centre();
        pull({centre[0], centre[1], height}, {centre[0], centre[1], height - 0.5}, 0, {0, 0, 1});
        ready();
        CHECK(std::abs(panel.position->value() - height + 0.5) < 0.06);
        CHECK(editor.visible_count() < below);
        QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
        CHECK(editor.selected().size() == editor.visible_count());
        QTest::keyClick(&window, Qt::Key_D, Qt::ControlModifier);
        press(panel.restore);
        CHECK(editor.visible_count() == voxels);
        CHECK_FALSE(panel.sliced->isChecked());

        // ---- ruler
        QTest::keyClick(&window, Qt::Key_I);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, middle + QPoint(120, 40));
        CHECK(panel.measured->text().contains("voxel"));
        CHECK_FALSE(panel.measured->text().contains("{"));
        press(panel.ruler_clear);  // it would be in the way of the colours looked at next

        // ---- labeling: B is the label brush now; Delete clears labels, never voxels
        QTest::keyClick(&window, Qt::Key_L, Qt::ControlModifier);
        CHECK(page.labeling());
        QTest::keyClick(&window, Qt::Key_B);
        CHECK(view.tool() == app::Tool::Label);
        page.set_active(3);
        panel.brush->setValue(9);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, middle);
        const std::size_t labeled = editor.with_class(3).size();
        CHECK(labeled > 20);
        view.set_marker({}), ready();
        const auto rgb = editor.classes().rgb(3);
        const QColor drawn = colour(middle);  // in its colour, shaded by side
        CHECK(std::abs(static_cast<double>(drawn.red()) * rgb[1] - static_cast<double>(drawn.green()) * rgb[0]) < 12.0 * 255);
        press(panel.select_class);
        CHECK(editor.selected().size() == labeled);
        QTest::keyClick(&window, Qt::Key_Delete);
        CHECK(editor.with_class(3).empty());
        CHECK(editor.voxels().size() == voxels);
        undo();
        CHECK(editor.with_class(3).size() == labeled);
        QTest::keyClick(&window, Qt::Key_W);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, middle + QPoint(150, 30));
        ready();
        CHECK(editor.selected().size() > 100);
        QTest::keyClick(&window, Qt::Key_2, Qt::ControlModifier);
        CHECK(editor.with_class(2).size() > 100);
        QTest::keyClick(&window, Qt::Key_L, Qt::ControlModifier);
        CHECK_FALSE(page.labeling());

        // ---- saving: as it was opened, under another name, and as points
        QTest::keyClick(&window, Qt::Key_S, Qt::ControlModifier);
        ready();
        CHECK_FALSE(editor.dirty());
        CHECK(fs::exists(folder / "room.bt.labels.npz"));
        CHECK(page.save_to(QString::fromStdString((folder / "copy.ot").string())));
        CHECK(editor.path() == folder / "copy.ot");
        CHECK(page.save_to(QString::fromStdString((folder / "centres.ply").string())));
        CHECK(editor.path() == folder / "copy.ot");
        CHECK_FALSE(window.open("/nowhere/map.bt"));
        CHECK(window.voxels() == &page);  // what was open stays
        CHECK(page.editor() == &editor);

        // ---- the points again: their tab is still there, and B is the label brush in it
        REQUIRE(window.open(QString::fromStdString(kStreet.string())));
        CHECK(window.pages().size() == 2);
        CHECK(window.voxels() == nullptr);
        QTest::keyClick(&window, Qt::Key_B);
        CHECK(window.page()->tool() == app::Tool::Label);
        CHECK(page.tool() != app::Tool::Label);
    }
    CHECK(memory::Ledger::instance().total() == held);
    CHECK(app::gpu_bytes() == graphics);
    fs::remove_all(folder);
}

TEST_CASE("points edited in the window: deleting, filters, box, slice, undo past a save, and the way to labeling") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_app_points";
    fs::remove_all(folder), fs::create_directories(folder);
    const fs::path file = folder / "cloud.pcd";
    {  // the golden cloud without its labels
        const auto table = io::read_cloud(fs::path(MAPBARBER_GOLDEN_DIR) / "points" / "cloud.pcd");
        io::RecordTable bare({{"x", io::Scalar::F4}, {"y", io::Scalar::F4}, {"z", io::Scalar::F4}, {"intensity", io::Scalar::F4}, {"ring", io::Scalar::U2}}, table.size());
        for (std::size_t row = 0; row < table.size(); ++row)
            for (const auto& field : bare.fields()) bare.set(row, field, table.get(row, *table.find(field.name)));
        io::save_cloud(file, bare);
    }
    const auto held = memory::Ledger::instance().total();
    const auto graphics = app::gpu_bytes();
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString(file.string())));
        settle(window);
        auto& view = *window.viewport();
        auto& panel = window.cloud()->panel();
        auto& editor = *window.cloud()->editor();
        const auto press = [&](QPushButton* button) { QTest::mouseClick(button, Qt::LeftButton), settle(window); };
        const auto undo = [&] { QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier), settle(window); };
        const std::size_t all = editor.points_left();
        CHECK_FALSE(editor.labeling);  // a bare cloud opens for editing
        CHECK(panel.thin_out->isVisibleTo(&panel));
        CHECK_FALSE(panel.apply->isVisibleTo(&panel));

        // ---- a click with the eraser; what is gone is neither drawn nor found under the cursor
        view.camera().place({11, -2, 3}, {11, 7, 1.5}, {0, 0, 1}), view.update(), settle(window);
        panel.size->setValue(8), settle(window);
        std::optional<QPoint> pixel;
        std::optional<app::Picked> picked;
        const auto near_wall = editor.within({12.0, 7.0, 2.0}, 1.5);
        for (const auto p : near_wall.at(0).ids) {
            const auto on = view.camera().project(window.cloud()->document()->frame(0).world(p), view.width(), view.height());
            if (!on) continue;
            const QPoint at_point(static_cast<int>(std::lround((*on)[0])), static_cast<int>(std::lround((*on)[1])));
            if (const auto found = view.pick(at_point); found && found->point == p) { pixel = at_point, picked = found; break; }
        }
        REQUIRE(pixel);
        QTest::keyClick(&window, Qt::Key_E);
        CHECK(view.tool() == app::Tool::Delete);
        window.cloud()->radius().setValue(0.4);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, *pixel);
        settle(window);
        const std::size_t after = editor.points_left();
        CHECK(after < all);
        CHECK(window.cloud()->document()->frame(0).gone(picked->point));
        const auto now_there = view.pick(*pixel);
        CHECK((!now_there || !window.cloud()->document()->frame(0).gone(now_there->point)));
        CHECK(window.windowTitle().startsWith("● "));
        undo();
        CHECK(editor.points_left() == all);
        CHECK_FALSE(window.windowTitle().startsWith("● "));
        REQUIRE(view.pick(*pixel));
        CHECK(view.pick(*pixel)->point == picked->point);

        // ---- filters only select; Delete removes
        press(panel.outliers);
        const std::size_t noise = editor.selected();
        CHECK((noise > 5 && noise < all / 4));
        QTest::keyClick(&window, Qt::Key_Delete);
        CHECK(editor.points_left() == all - noise);
        panel.leaf->setValue(0.3);
        press(panel.thin_out);
        const std::size_t thin = editor.points_left();
        CHECK(thin < (all - noise) / 2);
        press(panel.ground_select);
        CHECK(editor.selected() > 100);
        press(panel.clear_selection);
        CHECK(editor.selected() == 0);

        // ---- box and slice: what is hidden stays as it is
        const double wanted[6] = {-2, 18, -8, 8, -3, 4};
        for (std::size_t k = 0; k < 6; ++k) panel.box[k]->setValue(wanted[k]);
        panel.sliced->setChecked(true);
        panel.axis->setCurrentIndex(0);
        panel.position->setValue(8.0);
        QTest::qWait(80);
        const std::size_t shown = session::count(editor.all());
        CHECK((shown > 0 && shown < thin));
        settle(window);
        CHECK(view.drawn() > 0);
        press(panel.box_outside);
        const std::size_t cut = editor.points_left();
        CHECK(cut < thin);
        CHECK(session::count(editor.inside({8.001, -100, -100}, {100, 100, 100})) == 0);  // hidden: not in the answer
        press(panel.restore);
        CHECK(session::count(editor.all()) == cut);
        CHECK(session::count(editor.inside({18.001, -100, -100}, {100, 100, 100})) > 0);  // and not deleted

        // ---- saved over the file, and everything undone after that
        window.write_recovery();
        CHECK(QDir(window.cloud()->recovery_folder()).exists());
        QTest::keyClick(&window, Qt::Key_S, Qt::ControlModifier);
        settle(window);
        CHECK(window.last_error().isEmpty());
        CHECK_FALSE(editor.dirty());
        CHECK_FALSE(QDir(window.cloud()->recovery_folder()).exists());
        CHECK(io::read_cloud(file).size() == cut);
        CHECK(io::read_cloud(file).has("ring"));
        while (editor.can_undo()) undo();
        CHECK(editor.points_left() == all);
        CHECK(window.cloud()->save_cloud(QString::fromStdString((folder / "whole.ply").string())));
        CHECK(io::read_cloud(folder / "whole.ply").size() == all);
        CHECK(window.windowTitle().contains("whole.ply"));

        // ---- labeling mode: Delete clears labels, and the eraser is put away
        QTest::keyClick(&window, Qt::Key_E);
        QTest::keyClick(&window, Qt::Key_L, Qt::ControlModifier);
        CHECK(editor.labeling);
        CHECK(view.tool() == app::Tool::Label);
        CHECK(panel.apply->isVisibleTo(&panel));
        CHECK_FALSE(panel.thin_out->isVisibleTo(&panel));
        CHECK_FALSE(panel.track->isVisibleTo(&panel));  // there are no frames to go through
        window.cloud()->set_active(3);
        press(panel.ground_select);
        const std::size_t road = editor.selected();
        QTest::keyClick(&window, Qt::Key_Return);
        CHECK(session::count(editor.with_class(3)) == road);
        press(panel.select_class);
        QTest::keyClick(&window, Qt::Key_Delete);
        CHECK(session::count(editor.with_class(3)) == 0);
        CHECK(editor.points_left() == all);
        QTest::keyClick(&window, Qt::Key_L, Qt::ControlModifier);
        CHECK_FALSE(editor.labeling);
        CHECK(view.tool() == app::Tool::Delete);
        QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(&window, Qt::Key_Return);  // labels nothing while editing
        CHECK(editor.selected() == all);

        // ---- frames of a sequence are never changed
        REQUIRE(window.open(QString::fromStdString(kStreet.string())));
        CHECK(window.cloud()->editor()->labeling);
        QTest::keyClick(&window, Qt::Key_L, Qt::ControlModifier);
        CHECK(window.cloud()->editor()->labeling);
        QTest::keyClick(&window, Qt::Key_E);
        CHECK(window.page()->tool() != app::Tool::Delete);
        CHECK_FALSE(window.cloud()->save_cloud(QString::fromStdString((folder / "street.pcd").string())));
    }
    CHECK(memory::Ledger::instance().total() == held);
    CHECK(app::gpu_bytes() == graphics);
    fs::remove_all(folder);
}

TEST_CASE("a 2D grid in the window: pen, line, rectangle, fill, ruler, place, saving as PGM and PNG") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_app_grid";
    fs::remove_all(folder), fs::create_directories(folder);
    for (const char* name : {"office.yaml", "office.pgm"}) fs::copy(fs::path(MAPBARBER_GOLDEN_DIR) / "grids" / "inputs" / name, folder / name);
    const auto held = memory::Ledger::instance().total();
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString((folder / "office.yaml").string())));
        REQUIRE(window.grid());
        settle(window);
        auto& page = *window.grid();
        auto& map = *page.map();
        auto& canvas = page.canvas();
        auto& panel = page.panel();
        const auto pixel = [&](std::int64_t row, std::int64_t column) { return canvas.place(static_cast<double>(row) + 0.5, static_cast<double>(column) + 0.5).toPoint(); };
        const auto colour = [&](const QPoint& at) {
            const QImage image = page.picture();
            const double ratio = static_cast<double>(image.width()) / canvas.width();
            return image.pixelColor(static_cast<int>(at.x() * ratio), static_cast<int>(at.y() * ratio));
        };
        const auto pull = [&](QPoint from, QPoint to, Qt::KeyboardModifiers modifiers = Qt::NoModifier, Qt::MouseButton button = Qt::LeftButton) {
            QTest::mousePress(&canvas, button, modifiers, from);
            for (int k = 1; k <= 4; ++k) {
                const QPointF p = from + (to - from) * k / 4.0;
                QMouseEvent move(QEvent::MouseMove, p, canvas.mapToGlobal(p), Qt::NoButton, button, modifiers);
                QApplication::sendEvent(&canvas, &move);
            }
            QTest::mouseRelease(&canvas, button, modifiers, to);
        };
        const auto undo = [&] { QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier); };
        CHECK(canvas.cell(pixel(30, 40)) == maps::GridCell{30, 40});
        CHECK(map.at(30, 40) == maps::kFree);
        CHECK(colour(pixel(30, 40)).red() > 240);
        CHECK(colour(pixel(2, 2)).red() == 128);  // unknown

        // ---- pen: O, F and U choose what it paints; B, L, R, G are tools here
        QTest::keyClick(&window, Qt::Key_B);
        CHECK(page.tool() == app::Tool::Pen);
        panel.brush->setValue(3);
        const auto before = map.counts();
        pull(pixel(30, 30), pixel(30, 50));
        CHECK(map.at(30, 40) == maps::kOccupied);
        CHECK(map.at(31, 45) == maps::kOccupied);
        CHECK(colour(pixel(30, 40)).red() < 40);
        CHECK(window.windowTitle().startsWith("● "));
        QTest::keyClick(&window, Qt::Key_F);
        QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, pixel(30, 40));
        CHECK(map.at(30, 40) == maps::kFree);
        undo();
        CHECK(map.at(30, 40) == maps::kOccupied);
        undo();  // the whole stroke at once
        CHECK(map.counts() == before);
        CHECK_FALSE(window.windowTitle().startsWith("● "));

        // ---- line with Shift: straight; rectangle; fill
        QTest::keyClick(&window, Qt::Key_O);
        QTest::keyClick(&window, Qt::Key_L);
        panel.brush->setValue(1);
        pull(pixel(20, 20), pixel(23, 45), Qt::ShiftModifier);
        CHECK(map.at(20, 45) == maps::kOccupied);
        CHECK(map.at(23, 45) == maps::kFree);
        undo();
        QTest::keyClick(&window, Qt::Key_R);
        pull(pixel(20, 20), pixel(26, 30));
        CHECK((map.at(20, 20) == maps::kOccupied && map.at(26, 30) == maps::kOccupied && map.at(23, 25) == maps::kOccupied && map.at(27, 25) != maps::kOccupied));
        undo();
        CHECK(map.counts() == before);
        QTest::keyClick(&window, Qt::Key_G);
        QTest::keyClick(&window, Qt::Key_U);
        QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, pixel(30, 40));
        CHECK(map.counts()[maps::kFree] < before[maps::kFree] / 10);
        undo();

        // ---- ruler, moving about, and Esc
        QTest::keyClick(&window, Qt::Key_I);
        QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, pixel(20, 20));
        QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, pixel(50, 60));
        CHECK(panel.measured->text().startsWith("Distance 2.500 m"));
        CHECK_FALSE(panel.measured->text().contains("{"));
        CHECK(map.counts() == before);
        const QPoint corner = pixel(0, 0);
        pull({300, 300}, {360, 270}, Qt::NoModifier, Qt::MiddleButton);
        CHECK((pixel(0, 0) - corner - QPoint(60, -30)).manhattanLength() <= 2);
        QWheelEvent wheel(QPointF(pixel(30, 40)), canvas.mapToGlobal(QPointF(pixel(30, 40))), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        const QPoint fixed = pixel(30, 40);
        QApplication::sendEvent(&canvas, &wheel);
        CHECK((pixel(30, 40) - fixed).manhattanLength() <= 2);  // the cell under the mouse stays there
        QTest::keyClick(&window, Qt::Key_Escape);
        CHECK(page.tool() == app::Tool::View);

        // ---- speckles, border, place, and both kinds of picture
        QTest::mouseClick(panel.clear_speckles, Qt::LeftButton);
        CHECK(map.counts()[maps::kOccupied] < before[maps::kOccupied]);
        const std::size_t columns = map.columns();
        QTest::mouseClick(panel.trim, Qt::LeftButton);
        CHECK(map.columns() < columns);
        CHECK(std::abs(panel.origin_x->value() - map.origin()[0]) < 1e-3);
        panel.resolution->setValue(0.1);
        QTest::mouseClick(panel.apply, Qt::LeftButton);
        CHECK(map.resolution() == 0.1);
        undo();
        CHECK(panel.resolution->value() == 0.05);
        const auto final = map.copy();
        for (const char* name : {"again.yaml", "again.png"}) {
            INFO(name);
            REQUIRE(page.save_to(QString::fromStdString((folder / name).string())));
            CHECK_FALSE(map.dirty());
            const auto again = maps::GridMap::load(folder / name);
            const bool same = again->copy().cells == final.cells;
            CHECK(same);
            CHECK(again->origin() == map.origin());
        }
        CHECK(window.last_error().isEmpty());
        window.new_grid(40, 25, 0.1);
        CHECK(window.pages().size() == 2);
        CHECK((window.grid()->map()->columns() == 40 && window.grid()->map()->rows() == 25 && window.grid()->tool() == app::Tool::Pen));
        CHECK(window.grid()->title() == "untitled");
    }
    CHECK(memory::Ledger::instance().total() == held);
    fs::remove_all(folder);
}

TEST_CASE("from points to voxels to a grid and back, each in a tab; what is changed in the map goes back to the points") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_app_ways";
    fs::remove_all(folder), fs::create_directories(folder);
    fs::copy(fs::path(MAPBARBER_GOLDEN_DIR) / "points" / "cloud.pcd", folder / "cloud.pcd");
    const auto held = memory::Ledger::instance().total();
    const auto graphics = app::gpu_bytes();
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString((folder / "cloud.pcd").string())));
        settle(window);
        auto& cloud = *window.cloud();
        auto& points = *cloud.editor();
        const std::size_t all = points.points_left(), cars = session::count(points.with_class(4));
        REQUIRE(cars > 20);

        // ---- a map of the points, labels and all; labeled and thinned out there
        REQUIRE(cloud.make_voxels(0.25, false));
        REQUIRE(window.voxels());
        settle(window);
        auto& page = *window.voxels();
        auto& map = *page.editor();
        CHECK(window.pages().size() == 2);
        CHECK(page.title() == "untitled");
        CHECK(map.dirty());  // never saved
        const auto boxed = map.with_class(4);
        REQUIRE(boxed.size() > 3);
        CHECK(page.can_give_back());
        map.protect = false;
        map.label(boxed, 6);
        const auto walls = map.in_box({-100, 5.5, -100}, {100, 8, 100});
        REQUIRE(walls.size() > 10);
        map.edit({}, walls);
        const std::int64_t lone[1] = {maps::key_of({0, 0, 60})};
        map.edit(lone, {});
        page.sync();
        REQUIRE(page.give_back());
        CHECK(window.page() == &cloud);  // brought up, to see it
        CHECK(points.points_left() < all);
        CHECK(session::count(points.with_class(4)) < cars / 4);  // all but points of voxels another class had won
        CHECK(session::count(points.with_class(6)) >= cars / 2);
        CHECK(session::count(points.inside({-100, 5.5, -100}, {100, 8, 100})) < 20);
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);  // one step
        CHECK(points.points_left() == all);
        CHECK(session::count(points.with_class(4)) == cars);
        CHECK_FALSE(points.dirty());

        // ---- seen from above, and walls from that
        window.bring_up(&page);
        REQUIRE(page.make_grid(-1.0, 1.5, true));
        REQUIRE(window.grid());
        CHECK(window.grid()->map()->resolution() == 0.25);
        CHECK(window.grid()->map()->counts()[maps::kOccupied] > 50);
        REQUIRE(window.grid()->make_voxels(1.0));
        REQUIRE(window.voxels());
        CHECK(window.voxels() != &page);
        CHECK_FALSE(window.voxels()->can_give_back());
        CHECK(window.pages().size() == 4);
        window.bring_up(&cloud);
        REQUIRE(cloud.make_grid(0.1, -1.0, 1.5, false));
        CHECK(window.grid()->map()->counts()[maps::kUnknown] > 100);

        // ---- tabs: around with Ctrl+Tab; what came from a closed one cannot be given back
        QTest::keyClick(&window, Qt::Key_Tab, Qt::ControlModifier);
        CHECK(window.page() == &cloud);
        QTest::keyClick(&window, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
        CHECK(window.page() == window.pages().back());
        REQUIRE(window.close_tab(&cloud));
        CHECK_FALSE(page.can_give_back());
        CHECK_FALSE(page.give_back());
        CHECK(window.last_error().isEmpty());
        // ---- every map is copied and closed on its own
        REQUIRE(window.open(QString::fromStdString((folder / "cloud.pcd").string())));
        settle(window);
        window.cloud()->editor()->remove(window.cloud()->editor()->surplus(1.0));
        const QString copy = window.cloud()->recovery_folder();
        window.bring_up(&page);
        window.write_recovery();  // also of tabs that are not on top
        CHECK(QDir(copy).exists());
        while (!window.pages().empty()) REQUIRE(window.close_tab(window.pages().back()));
        CHECK(window.page() == nullptr);
        CHECK(window.windowTitle() == "MapBarber C++");
        REQUIRE(window.open(QString::fromStdString((folder / "cloud.pcd").string())));
        CHECK(window.cloud()->editor()->points_left() < all / 2);  // brought back
        window.cloud()->remove_recovery();
    }
    CHECK(memory::Ledger::instance().total() == held);
    CHECK(app::gpu_bytes() == graphics);
    fs::remove_all(folder);
}

int main(int argc, char** argv) {
    qt_default = qInstallMessageHandler(watch_messages);
    QStandardPaths::setTestModeEnabled(true);  // recovery copies and settings apart from the user's own
    QSurfaceFormat format;
    format.setVersion(3, 3), format.setProfile(QSurfaceFormat::CoreProfile);
    QSurfaceFormat::setDefaultFormat(format);
    QApplication application(argc, argv);
    QApplication::setOrganizationName("mapbarber-test");
    return Catch::Session().run(argc, argv);
}

TEST_CASE("the start page, backups of files written over, About, and undo from a number field") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_app_files";
    fs::remove_all(folder);
    fs::create_directories(folder);
    const fs::path cloud = folder / "cloud.pcd";
    fs::copy_file(fs::path(MAPBARBER_GOLDEN_DIR) / "formats" / "inputs" / "organized.pcd", cloud);
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        settle(window);
        // before anything is open: a card for each kind of map, with a way to open one and a way to start one
        for (const char* name : {"open_voxel", "new_voxel", "open_cloud", "open_frames", "open_grid", "new_grid"}) {
            INFO(name);
            auto* button = window.findChild<QPushButton*>(name);
            REQUIRE(button != nullptr);
            CHECK(button->isVisible());
            CHECK(button->text() == app::Translator("en")(name));
        }
        const auto has = [&](const QString& text) {
            const auto actions = window.findChildren<QAction*>();
            return std::any_of(actions.begin(), actions.end(), [&](QAction* a) { return a->text() == text; });
        };
        CHECK(has(app::Translator("en")("about")));
        CHECK(has(app::Translator("en")("backup")));
        REQUIRE(window.open(QString::fromStdString(cloud.string())));
        settle(window);
        auto& editor = *window.cloud()->editor();
        const auto backups = [&] {
            std::size_t n = 0;
            for (const auto& entry : fs::directory_iterator(folder)) n += entry.path().filename().string().starts_with("cloud.pcd.bak_");
            return n;
        };
        // a file written over keeps a copy of what it was; not when backups are switched off
        const auto all = editor.all();
        editor.remove({{all[0].frame, {all[0].ids[0]}}});
        const std::string before = [&] { std::ifstream in(cloud, std::ios::binary); return std::string(std::istreambuf_iterator<char>(in), {}); }();
        REQUIRE(window.save());
        REQUIRE(backups() == 1);
        for (const auto& entry : fs::directory_iterator(folder))
            if (entry.path().filename().string().starts_with("cloud.pcd.bak_")) {
                std::ifstream in(entry.path(), std::ios::binary);
                CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == before);
                fs::remove(entry.path());
            }
        window.keep_backups(false);
        editor.remove({{all[0].frame, {all[0].ids[1]}}});
        REQUIRE(window.save());
        CHECK(backups() == 0);
        // Ctrl+Z belongs to the document also while a number field has the keyboard
        editor.remove({{all[0].frame, {all[0].ids[2]}}});
        const auto left = editor.points_left();
        auto* field = window.cloud()->panel().size;
        field->setFocus(), settle(window);
        QTest::keyClick(field, Qt::Key_Z, Qt::ControlModifier);
        CHECK(editor.points_left() == left + 1);
        QTest::keyClick(field, Qt::Key_Y, Qt::ControlModifier);
        CHECK(editor.points_left() == left);
    }
    fs::remove_all(folder);
}

TEST_CASE("safety copies of a voxel map and of a grid come back after a crash, as one step") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_app_map_copies";
    fs::remove_all(folder);
    fs::create_directories(folder);
    fs::copy_file(fs::path(MAPBARBER_GOLDEN_DIR) / "octree" / "inputs" / "room.bt", folder / "room.bt");
    for (const char* name : {"office.yaml", "office.pgm"}) fs::copy_file(fs::path(MAPBARBER_GOLDEN_DIR) / "grids" / "inputs" / name, folder / name);
    std::size_t voxels = 0, labeled = 0, original = 0;
    std::vector<std::uint8_t> cells, cells_before;
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString((folder / "room.bt").string())));
        settle(window);
        auto& editor = *window.voxels()->editor();
        original = editor.voxels().size();
        const auto keys = editor.voxels().keys();
        editor.edit({}, std::span(keys).first(500));
        editor.labeling = true, editor.protect = false;
        editor.label(std::span(keys).subspan(600, 300), 2);
        voxels = editor.voxels().size(), labeled = editor.with_class(2).size();
        REQUIRE(labeled == 300);
        REQUIRE(window.open(QString::fromStdString((folder / "office.yaml").string())));
        settle(window);
        auto& map = *window.grid()->map();
        cells_before.assign(map.cells().begin(), map.cells().end());
        map.rectangle({3, 3}, {25, 40}, maps::kOccupied);
        cells.assign(map.cells().begin(), map.cells().end());
        window.write_recovery();  // of every tab; then a "crash": nothing is saved
        CHECK(QFileInfo(app::recovery_folder_of(QString::fromStdString((folder / "room.bt").string())) + "/map.ot").isFile());
        CHECK(QFileInfo(app::recovery_folder_of(QString::fromStdString((folder / "office.yaml").string())) + "/map.yaml").isFile());
    }
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString((folder / "room.bt").string())));
        settle(window);
        auto& editor = *window.voxels()->editor();
        CHECK(editor.dirty());  // brought back, not saved yet
        CHECK(editor.voxels().size() == voxels);
        CHECK(editor.with_class(2).size() == labeled);
        REQUIRE(editor.undo());  // one step
        CHECK(editor.voxels().size() == original);
        CHECK(editor.with_class(2).empty());
        CHECK_FALSE(editor.can_undo());
        REQUIRE(editor.redo());
        REQUIRE(window.save());  // on disk now: the copy goes
        CHECK_FALSE(QFileInfo(app::recovery_folder_of(QString::fromStdString((folder / "room.bt").string()))).exists());
        REQUIRE(window.open(QString::fromStdString((folder / "office.yaml").string())));
        settle(window);
        auto& map = *window.grid()->map();
        CHECK(map.dirty());
        CHECK(std::vector<std::uint8_t>(map.cells().begin(), map.cells().end()) == cells);
        REQUIRE(map.undo());
        CHECK(std::vector<std::uint8_t>(map.cells().begin(), map.cells().end()) == cells_before);
        window.grid()->remove_recovery();  // as when its changes are discarded
        CHECK_FALSE(QFileInfo(app::recovery_folder_of(QString::fromStdString((folder / "office.yaml").string()))).exists());
    }
    {   // nothing is offered any more
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString((folder / "room.bt").string())));
        settle(window);
        CHECK_FALSE(window.voxels()->editor()->dirty());
        CHECK(window.voxels()->editor()->voxels().size() == voxels);
    }
    fs::remove_all(folder);
}

TEST_CASE("a language model at the window (MCP): off unless asked for; it works on the document in front, the user sees it and takes it back") {
    using json = nlohmann::ordered_json;
    const fs::path folder = fs::temp_directory_path() / "mapbarber_mcp_window";
    fs::remove_all(folder);
    fs::copy(kStreet, folder, fs::copy_options::recursive);
    const fs::path sockets = mcp::socket_folder();
    // What the program `mapbarber-mcp --window` does, from another thread, while the window goes on living.
    const auto call = [](mcp::WindowClient& model, const char* tool, json arguments = json::object()) {
        auto pending = std::async(std::launch::async, [&] { return model.call(tool, arguments, nullptr); });
        while (pending.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) QTest::qWait(5);
        return pending.get();
    };
    const auto state_of = [](app::MainWindow& window) {
        for (auto* label : window.statusBar()->findChildren<QLabel*>())
            if (label->text().startsWith("MCP")) return label->text();
        return QString();
    };
    {
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString(folder.string())));
        window.cloud()->show_range(0, 1), window.cloud()->set_colour(Colour::Class), window.page()->look("top"), settle(window);
        auto& editor = *window.cloud()->editor();
        // off: no one listens, nothing says MCP
        CHECK(window.mcp() == nullptr);
        CHECK(mcp::listening(sockets).empty());
        CHECK(state_of(window).isEmpty());
        mcp::WindowClient model(MAPBARBER_VERSION);
        CHECK(call(model, "info")["error"]["code"] == "no_window");

        // on: the window says so, and says when a program is there
        REQUIRE(window.enable_mcp());
        QTest::qWait(20);
        CHECK(state_of(window) == "MCP on");
        CHECK(mcp::listening(sockets).size() == 1);
        const std::size_t dialogs = window.progress_dialogs();  // what a model asks for pops up no dialog: it would take the keyboard and mouse
        QTest::qWait(50);
        CHECK(state_of(window) == "MCP on");  // asking whether someone listens is not being there
        const auto info = call(model, "info");
        REQUIRE(info["ok"] == true);
        CHECK(state_of(window) == "MCP connected");
        CHECK(info["result"]["window"] == true);
        CHECK(info["result"]["path"] == json{{"data", folder.string()}});
        CHECK(info["result"]["looked_at"]["count"] == 2);
        CHECK(info["result"]["may"] == json{{"suggest", true}, {"edit", false}, {"write", false}});
        CHECK(window.statusBar()->currentMessage().contains("info"));

        // a suggestion: in the window's document, on screen, and one step of the user's undo
        const Eigen::Vector3d centre(9.0, -3.0, 0.5);
        const auto around = editor.within(centre, 1.5);
        REQUIRE(session::count(around) > 50);
        auto& view = window.cloud()->viewport();
        std::optional<Eigen::Vector3d> spot;  // a point there that is seen
        for (const auto p : around.front().ids) {
            const Eigen::Vector3d world = window.cloud()->document()->frame(around.front().frame).world(p);
            const auto on = view.camera().project(world, view.width(), view.height());
            if (on && view.point_at(QPoint(static_cast<int>(std::lround((*on)[0])), static_cast<int>(std::lround((*on)[1]))))) { spot = world; break; }
        }
        REQUIRE(spot);
        const QColor before = at(window, *spot);
        CHECK_FALSE(window.cloud()->can_undo());
        const auto made = call(model, "label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}});
        REQUIRE(made["ok"] == true);
        const std::size_t suggested = made["result"]["changed"].get<std::size_t>();
        CHECK(suggested > 100);
        CHECK(editor.suggestions() == suggested);
        settle(window);
        CHECK(at(window, *spot) != before);  // drawn
        CHECK(window.cloud()->can_undo());
        CHECK(window.cloud()->dirty());
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);  // the user takes it back
        settle(window);
        CHECK(editor.suggestions() == 0);
        CHECK(at(window, *spot) == before);

        // what is the user's stays the user's: the rules, the user's own steps, opening and saving
        CHECK(call(model, "rules", {{"rule", "all"}})["error"]["code"] == "not_allowed");
        CHECK(editor.rule == session::Rule::Unlabeled);
        CHECK(call(model, "rules")["result"]["rule"] == "unlabeled");
        CHECK(call(model, "label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}, {"as", "label"}})["error"]["code"] == "invalid_argument");
        for (const char* tool : {"save", "export", "boxes", "objects", "picture", "view", "clip"}) CHECK(call(model, tool, {{"action", "delete"}})["error"]["code"] == "not_allowed");  // not offered by this window, and said so
        REQUIRE(editor.label(editor.within({4.0, 6.4, 1.5}, 1.0), 5, false).changed > 0);  // the user labels something
        CHECK(call(model, "history", {{"action", "undo"}})["error"]["code"] == "not_allowed");
        CHECK(window.cloud()->can_undo());
        REQUIRE(call(model, "label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}})["ok"] == true);
        CHECK(call(model, "history", {{"action", "undo"}})["result"]["done"] == true);  // its own step: yes
        CHECK(editor.suggestions() == 0);
        CHECK(call(model, "history", {{"action", "undo"}})["error"]["code"] == "not_allowed");  // below it lies the user's
        CHECK(call(model, "history", {{"action", "redo"}})["result"]["done"] == true);
        CHECK(editor.suggestions() == suggested);
        CHECK(call(model, "open", {{"path", (folder.parent_path() / "elsewhere").string()}})["ok"] == false);
        CHECK(call(model, "open", {{"path", (fs::path(MAPBARBER_GOLDEN_DIR) / "tracking" / "street").string()}})["ok"] == false);  // another document
        fs::copy_file(fs::path(MAPBARBER_GOLDEN_DIR) / "formats" / "inputs" / "organized.pcd", folder / "extra.pcd");  // nor one right beside the open one
        CHECK(call(model, "open", {{"path", (folder / "extra.pcd").string()}})["ok"] == false);
        CHECK(window.pages().size() == 1);
        fs::remove(folder / "extra.pcd");
        CHECK(window.cloud()->document()->path() == folder.string());

        // other frames of the document in front: shown the window's way
        const std::size_t drawn = view.total();
        const auto frames = call(model, "open", {{"path", folder.string()}, {"first_frame", 2}, {"last_frame", 4}});
        REQUIRE(frames["ok"] == true);
        settle(window);
        CHECK(editor.shown() == std::vector<std::size_t>{2, 3, 4});
        CHECK(view.total() > drawn);
        CHECK(call(model, "open", {{"path", folder.string()}})["result"]["looked_at"]["count"] == 3);  // without frames: as it is

        // choosing points shows on screen too
        const auto chosen = call(model, "select", {{"by", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 2.0}});
        CHECK(chosen["result"]["selected"] == editor.selected());
        CHECK(editor.selected() > 0);

        // a class of its own can be added also where only suggestions are allowed; the user's classes stay as they are
        const int rows = window.cloud()->panel().classes->topLevelItemCount();
        REQUIRE(call(model, "classes", {{"action", "add"}, {"name", "cyclist"}})["ok"] == true);
        CHECK(window.cloud()->panel().classes->topLevelItemCount() == rows + 1);
        CHECK(call(model, "classes", {{"action", "remove"}, {"number", 4}})["error"]["code"] == "invalid_argument");
        CHECK(window.cloud()->document()->classes().contains(4));
        // while the user is in the middle of a stroke, nothing is done from outside
        emit view.stroke_began();
        const auto refused = call(model, "label", {{"class", 3}});
        CHECK(refused["error"]["code"] == "busy");
        emit view.stroke_ended();
        CHECK(call(model, "label", {{"class", 3}})["ok"] == true);

        // a second program is told that the window is taken; a tab that is no point cloud is not for these tools
        mcp::WindowClient other(MAPBARBER_VERSION);
        const auto taken = call(other, "info");
        CHECK(taken["error"]["message"].get<std::string>().find("another program") != std::string::npos);
        window.new_voxels(0.1);
        settle(window);
        REQUIRE(window.voxels() != nullptr);
        CHECK(call(model, "info")["error"]["code"] == "no_document");
        window.bring_up(window.pages().front());
        settle(window);
        CHECK(call(model, "info")["ok"] == true);

        // whatever arrives over the line, the window answers or lets go, and goes on
        {
            mcp::Connection raw = mcp::connect(mcp::listening(sockets).front());
            REQUIRE(raw.open());
            QTest::qWait(50);
            const auto said = raw.line(500);
            REQUIRE(said);
            CHECK(json::parse(*said)["error"]["code"] == "busy");
        }
        model = mcp::WindowClient(MAPBARBER_VERSION);  // the program leaves
        QTest::qWait(100);
        CHECK(state_of(window) == "MCP on");
        {
            mcp::Connection raw = mcp::connect(mcp::listening(sockets).front());
            REQUIRE(raw.open());
            for (int k = 0; k < 50 && state_of(window) != "MCP connected"; ++k) QTest::qWait(10);
            const auto hello = raw.line(500);
            REQUIRE(hello);
            CHECK(json::parse(*hello)["program"] == "mapbarber");
            const std::size_t suggestions = editor.suggestions();
            for (const char* noise : {"not JSON at all", "[1, 2, 3]", "{\"tool\": 5}", "{\"tool\": \"label\"}", "{\"tool\": \"label\", \"arguments\": {\"class\": \"three\"}}",
                                      "{\"tool\": \"rm\", \"arguments\": {\"path\": \"/\"}}", ""}) {
                INFO(noise);
                REQUIRE(raw.send(noise));
                std::optional<std::string> answer;
                for (int k = 0; k < 200 && !answer; ++k) QTest::qWait(5), answer = raw.line(0);
                REQUIRE(answer);
                CHECK(json::parse(*answer)["ok"] == false);
            }
            {   // a line that is too long (sent from elsewhere: the window must be let read it)
                auto sending = std::async(std::launch::async, [&] { return raw.send(std::string(mcp::Connection::kLongestLine + 100, 'x')); });
                while (sending.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) QTest::qWait(5);
                REQUIRE(sending.get());
            }
            std::optional<std::string> answer;
            for (int k = 0; k < 200 && !answer; ++k) QTest::qWait(5), answer = raw.line(0);
            REQUIRE(answer);
            CHECK(json::parse(*answer)["ok"] == false);
            CHECK(editor.suggestions() == suggestions);
        }
        for (int k = 0; k < 50 && state_of(window) != "MCP on"; ++k) QTest::qWait(10);
        {   // one program leaves and the next arrives in the same moment: the next is let in, not told that the window is taken
            const fs::path socket = mcp::listening(sockets).front();
            QTest::qWait(50);
            mcp::Connection first = mcp::connect(socket);
            REQUIRE(first.open());
            for (int k = 0; k < 50 && state_of(window) != "MCP connected"; ++k) QTest::qWait(10);
            REQUIRE(first.line(500));
            first.close();
            mcp::Connection next = mcp::connect(socket);
            REQUIRE(next.open());
            std::optional<std::string> said;
            for (int k = 0; k < 100 && !said; ++k) QTest::qWait(5), said = next.line(0);
            REQUIRE(said);
            CHECK(json::parse(*said).value("program", "") == "mapbarber");
        }
        for (int k = 0; k < 50 && state_of(window) != "MCP on"; ++k) QTest::qWait(10);
        CHECK(state_of(window) == "MCP on");
        CHECK(window.progress_dialogs() == dialogs);
        window.cloud()->show_range(0, 2);  // what the user does still shows one
        CHECK(window.progress_dialogs() > dialogs);
    }
    CHECK(mcp::listening(sockets).empty());  // the window is closed: its socket is gone
    std::size_t left = 0;
    for (const auto& entry : fs::directory_iterator(sockets)) left += entry.path().extension() == ".sock";
    CHECK(left == 0);
    {   // a window that lets a model edit: labels at once, objects and boxes - and still no saving
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        REQUIRE(window.open(QString::fromStdString(folder.string())));
        window.cloud()->show_range(0, 1), settle(window);
        REQUIRE(window.enable_mcp({.edits = true, .pictures = true}));
        auto& editor = *window.cloud()->editor();
        mcp::WindowClient model(MAPBARBER_VERSION);
        CHECK(call(model, "info")["result"]["may"] == json{{"suggest", true}, {"edit", true}, {"write", false}});
        // pictures, where the window was started to give them: drawn from the document, not grabbed from the screen
        const auto shown = call(model, "picture", {{"width", 240}, {"height", 180}});
        REQUIRE(shown["ok"] == true);
        CHECK(shown["result"]["points_in_picture"].get<std::size_t>() > 1000);
        const std::string picture = model.take_picture();
        CHECK(picture.compare(0, 11, "iVBORw0KGgo") == 0);  // a PNG file, as base64
        CHECK(picture.size() > 1000);
        CHECK(call(model, "info")["ok"] == true);
        CHECK(model.take_picture().empty());
        const auto made = call(model, "label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}, {"as", "label"}, {"own_object", true}});
        REQUIRE(made["ok"] == true);
        CHECK(made["result"]["changed"].get<std::size_t>() > 100);
        CHECK(editor.suggestions() == 0);
        REQUIRE(call(model, "select", {{"by", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}})["ok"] == true);
        CHECK(call(model, "boxes", {{"action", "for_objects"}})["ok"] == true);
        CHECK(call(model, "save")["error"]["code"] == "not_allowed");
        CHECK(window.cloud()->dirty());
        CHECK_FALSE(fs::exists(folder / "labels" / "000001.label"));
        CHECK_FALSE(fs::exists(folder / "mcp_journal.jsonl"));
    }
    {   // a window that hands over control: the model opens documents, sets the rules, turns the view, and saves
        const fs::path second = fs::temp_directory_path() / "mapbarber_mcp_window_second", apart = fs::temp_directory_path() / "mapbarber_mcp_window_apart";
        for (const auto& copy : {second, apart}) fs::remove_all(copy), fs::copy(kStreet, copy, fs::copy_options::recursive);
        app::MainWindow window("en");
        window.resize(1300, 800), window.set_unattended(true), window.show();
        settle(window);
        const fs::path eval = fs::temp_directory_path() / "mapbarber_mcp_window_eval";
        fs::remove_all(eval), fs::create_directories(eval);
        REQUIRE(window.enable_mcp({.edits = true, .writes = true, .pictures = true, .control = true, .eval_folder = eval}, {second}));
        mcp::WindowClient model(MAPBARBER_VERSION);
        // nothing is open: the model opens a document itself, below the folder that was allowed
        CHECK(call(model, "info")["error"]["code"] == "no_document");
        const auto opened = call(model, "open", {{"path", second.string()}, {"first_frame", 0}, {"last_frame", 1}});
        REQUIRE(opened["ok"] == true);
        settle(window);
        REQUIRE(window.cloud() != nullptr);
        CHECK(window.cloud()->document()->path() == second.string());
        CHECK(window.cloud()->editor()->shown() == std::vector<std::size_t>{0, 1});
        CHECK(opened["result"]["looked_at"]["count"] == 2);
        // elsewhere: refused, and no tab comes of it
        CHECK(call(model, "open", {{"path", apart.string()}})["error"]["code"] == "not_allowed");
        CHECK(call(model, "open", {{"path", "street"}})["error"]["code"] == "invalid_argument");
        CHECK(call(model, "open", {{"path", (second / "nothing").string()}})["ok"] == false);
        CHECK(window.pages().size() == 1);
        // what the user opens is in front, and its folder is one the model may open from; the model goes back to the first
        REQUIRE(window.open(QString::fromStdString(folder.string())));
        settle(window);
        const auto front = call(model, "info");
        CHECK(front["result"]["path"] == json{{"data", folder.string()}});
        CHECK(front["result"]["also_open_in_window"]["items"] == json::array({json{{"data", second.string()}}}));
        REQUIRE(call(model, "open", {{"path", second.string()}})["ok"] == true);
        settle(window);
        CHECK(window.cloud()->document()->path() == second.string());
        CHECK(window.pages().size() == 2);
        auto& page = *window.cloud();
        auto& editor = *page.editor();
        // the rules: set, and the panel shows them
        REQUIRE(call(model, "rules", {{"rule", "all"}, {"hidden", {4}}})["ok"] == true);
        CHECK(editor.rule == session::Rule::All);
        CHECK(page.panel().rule->currentIndex() == 1);
        CHECK(editor.hidden == std::set<std::uint16_t>{4});
        REQUIRE(call(model, "rules", {{"rule", "unlabeled"}, {"hidden", json::array()}})["ok"] == true);
        CHECK(page.panel().rule->currentIndex() == 0);
        // a new class shows in the panel's list, and a class taken away leaves it
        const int listed = page.panel().classes->topLevelItemCount();
        const auto added = call(model, "classes", {{"action", "add"}, {"name", "cyclist"}, {"rgb", {10, 200, 30}}});
        REQUIRE(added["ok"] == true);
        CHECK(page.panel().classes->topLevelItemCount() == listed + 1);
        CHECK(page.document()->classes().name(added["result"]["number"].get<long>()) == "cyclist");
        REQUIRE(call(model, "classes", {{"action", "remove"}, {"number", added["result"]["number"]}})["ok"] == true);
        CHECK(page.panel().classes->topLevelItemCount() == listed);
        REQUIRE(call(model, "history", {{"action", "undo"}})["result"]["done"] == true);
        REQUIRE(call(model, "history", {{"action", "undo"}})["result"]["done"] == true);
        // clip and slice: the window's panel follows, and what is hidden is not chosen
        const auto sliced = call(model, "clip", {{"action", "set"}, {"slice_axis", "z"}, {"slice_at", 0.5}, {"low", {-50, -50, -5}}, {"high", {50, 50, 5}}});
        REQUIRE(sliced["ok"] == true);
        settle(window);
        CHECK(page.editor()->clip().sliced);
        CHECK(std::abs(page.editor()->clip().position - 0.5) < 1e-9);
        CHECK(page.panel().sliced->isChecked());  // the panel shows the slice the model set
        CHECK(std::abs(page.panel().position->value() - 0.5) < 1e-6);
        CHECK(page.panel().axis->currentIndex() == 2);
        REQUIRE(call(model, "select", {{"by", "all"}, {"of_class", {0, 1, 2, 3, 4, 5, 6, 7, 8}}})["ok"] == true);
        for (const auto& part : page.editor()->selection())
            for (const auto p : part.ids) REQUIRE(page.document()->frame(part.frame).world(p)[2] <= 0.5 + 1e-9);
        CHECK(call(model, "clip", {{"action", "clear"}})["result"]["clip"] == json{{"everything", true}});
        settle(window);
        CHECK(page.editor()->clip().everything());
        // the view turns for the user to see
        const Eigen::Vector3d eye = page.viewport().camera().eye();
        REQUIRE(call(model, "view", {{"look", "top"}, {"centre", {9.0, -3.0, 0.5}}, {"span", 8.0}, {"colour", "class"}})["ok"] == true);
        settle(window);
        CHECK((page.viewport().camera().eye() - eye).norm() > 0.5);
        CHECK(std::abs(page.viewport().camera().focus()[0] - 9.0) < 1.0);
        // any step can be taken back, the user's too
        REQUIRE(editor.label(editor.within({4.0, 6.4, 1.5}, 1.0), 5, false).changed > 0);
        CHECK(call(model, "history", {{"action", "undo"}})["result"]["done"] == true);
        CHECK_FALSE(page.can_undo());
        // labels, then saving: what would be written first, then the window's own save
        REQUIRE(call(model, "label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}, {"as", "label"}})["result"]["changed"].get<std::size_t>() > 100);
        const auto preview = call(model, "save");
        REQUIRE(preview["ok"] == true);
        CHECK(preview["result"]["written"] == false);
        CHECK_FALSE(fs::exists(second / "labels" / "000001.label"));
        CHECK(call(model, "save", {{"confirm", "surely"}})["error"]["code"] == "invalid_argument");
        CHECK(call(model, "save", {{"confirm", preview["result"]["confirm"]}})["result"]["written"] == true);
        CHECK(fs::file_size(second / "labels" / "000001.label") > 1000);
        CHECK(fs::exists(second / "mcp_journal.jsonl"));
        CHECK_FALSE(page.dirty());
        CHECK(window.statusBar()->currentMessage().contains("save"));
        // and benchmark layouts, into a folder of their own below the work folder
        const auto plan = call(model, "export", {{"folder", (second / "out").string()}, {"formats", {"semantic"}}});
        REQUIRE(plan["ok"] == true);
        CHECK_FALSE(fs::exists(second / "out"));
        CHECK(call(model, "export", {{"folder", (apart / "out").string()}, {"formats", {"semantic"}}})["error"]["code"] == "not_allowed");
        CHECK(call(model, "export", {{"folder", (second / "out").string()}, {"formats", {"semantic"}}, {"confirm", plan["result"]["confirm"]}})["result"]["written"] == true);
        CHECK(fs::exists(second / "out" / "semantic-kitti.yaml"));
        std::size_t touched = 0;
        for (const auto& entry : fs::recursive_directory_iterator(apart)) touched += entry.is_regular_file() && entry.path().filename() == "mcp_journal.jsonl";
        CHECK(touched == 0);
        // what the window offers, in its own words: this window lets label directly, and take snapshots
        std::set<std::string> offered_names;
        for (const auto& tool : model.tools()) {
            offered_names.insert(tool.name);
            if (tool.name == "label") CHECK(tool.input_schema["properties"]["as"]["enum"] == json{"suggestion", "label"});
        }
        CHECK((offered_names.count("snapshot") == 1 && offered_names.count("view") == 1 && offered_names.count("save") == 1));
        // choosing and labeling in one call, seen in the window; a snapshot of it for measuring
        const auto both = call(model, "label", {{"class", 6}, {"as", "label"}, {"overwrite", true}, {"choose", {{"by", "sphere"}, {"centre", {4.0, 6.4, 1.5}}, {"radius", 1.0}}}});
        REQUIRE(both["ok"] == true);
        CHECK(both["result"]["changed"].get<std::size_t>() > 0);
        settle(window);
        CHECK(window.cloud()->dirty());
        const auto taken = call(model, "snapshot", {{"name", "after_label"}});
        REQUIRE(taken["ok"] == true);
        CHECK(fs::exists(eval / "after_label" / "labels" / "000001.label"));
        CHECK(fs::exists(eval / "mcp_calls.jsonl"));
        std::ifstream calls(eval / "mcp_calls.jsonl");
        std::size_t recorded = 0;
        for (std::string line; std::getline(calls, line);) recorded += !line.empty();
        CHECK(recorded >= 10);
        // a single cloud cleaned through the tools: points chosen and deleted, drawn so, and saved by the window over its file
        fs::copy_file(fs::path(MAPBARBER_GOLDEN_DIR) / "formats" / "inputs" / "organized.pcd", second / "cloud.pcd");
        REQUIRE(call(model, "open", {{"path", (second / "cloud.pcd").string()}})["ok"] == true);
        settle(window);
        REQUIRE(window.cloud()->document()->path() == (second / "cloud.pcd").string());
        const auto chosen = call(model, "select", {{"by", "surplus"}, {"leaf", 50.0}});
        const std::size_t surplus = chosen["result"]["selected"].get<std::size_t>();
        REQUIRE((surplus > 0 && surplus < 12));
        const auto gone = call(model, "points", {{"action", "delete_selection"}});
        REQUIRE(gone["ok"] == true);
        settle(window);
        CHECK(window.cloud()->editor()->points_left() == 12 - surplus);
        CHECK(window.cloud()->can_undo());
        const auto plan_cloud = call(model, "save");
        REQUIRE(plan_cloud["ok"] == true);
        CHECK(plan_cloud["result"]["would_write"]["items"][0] == json{{"data", "cloud.pcd"}});  // the file itself, said so
        CHECK(plan_cloud["result"]["cloud_written_over"]["points_left"] == 12 - surplus);
        CHECK(call(model, "save", {{"confirm", plan_cloud["result"]["confirm"]}})["result"]["written"] == true);
        session::Commands check({second});  // what is in the file now
        CHECK(check.call("open", {{"path", (second / "cloud.pcd").string()}})["result"]["points"] == 12 - surplus);
        for (const auto& copy : {second, apart, eval}) fs::remove_all(copy);
    }
    fs::remove_all(folder);
    CHECK(wrong_thread == 0);  // nothing of the window was touched from the thread the tools run in
}

