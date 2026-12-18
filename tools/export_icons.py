# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

"""The Python version's icons (mapbarber/icons.py draws them) as pictures for the C++ window's dark look.

    QT_QPA_PLATFORM=offscreen ~/mapbarber/.venv/bin/python tools/export_icons.py
"""
import os
import sys

sys.path.insert(0, os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")))
from mapbarber import icons  # noqa: E402
from mapbarber.qt import QtCore, QtGui, QtWidgets  # noqa: E402

NAMES = ["tool_view", "tool_select", "tool_label", "tool_smart", "open", "save", "undo", "redo", "frames", "display", "labels", "smart", "instances",
         "bbox", "review", "role_add", "tool_measure", "ruler", "tool_delete", "tool_add", "brush", "rectangle",
         "islands", "box", "slice", "visible_range", "role_danger",
         "noise_filters", "downsample", "ground", "tool_pen", "tool_line", "tool_rectangle", "tool_fill", "paint_with", "speckles", "map_info",
         "kind_voxel", "kind_cloud", "kind_grid"] + ["button_" + name for name in (
             "apply", "class_edit", "class_remove", "tag_clear", "select_class", "split", "merge", "unsplit", "auto_box", "box_around_selection",
             "boxes_all", "refit", "box_delete", "box_select", "track_forward", "track_backward", "retrack", "next_area", "accept_all", "reject_all",
             "labels_open", "export", "strays", "leftovers", "absorb", "doubt", "label_islands", "fill_gaps", "propagate", "conflict", "ruler_clear", "mixed", "clear_selection", "islands_pick",
             "box_fit", "box_erase_in", "box_fill", "slice_flip", "slice_restore", "show_all", "outliers", "sparse", "thin_out",
             "ground_select", "ground_others", "box_erase_out", "speckles_clear", "trim", "solo", "labels_save", "export_boxes", "list_save",
             "frames_show", "poses", "poses_off")]

# What the Python version writes as emoji (the lock of a class, the shield of protection): drawn, so that a computer
# without an emoji font shows them too.
def _lock(painter, colour, accent):
    painter.setPen(QtGui.QPen(colour, 2))
    painter.setBrush(QtCore.Qt.NoBrush)
    painter.drawArc(QtCore.QRectF(8, 3.5, 8, 10), 0, 180 * 16)
    painter.setBrush(accent)
    painter.drawRoundedRect(QtCore.QRectF(5.5, 10.5, 13, 9.5), 2, 2)


def _shield(painter, colour, accent):
    path = QtGui.QPainterPath()
    path.moveTo(12, 2.5)
    path.lineTo(19.5, 5.5)
    path.lineTo(19.5, 11.5)
    path.cubicTo(19.5, 16.5, 16, 20, 12, 21.5)
    path.cubicTo(8, 20, 4.5, 16.5, 4.5, 11.5)
    path.lineTo(4.5, 5.5)
    path.closeSubpath()
    painter.setPen(QtGui.QPen(colour, 2))
    painter.setBrush(accent)
    painter.drawPath(path)


OWN = {"lock": (_lock, QtGui.QColor(242, 165, 22)), "shield": (_shield, QtGui.QColor(76, 194, 106))}

app = QtWidgets.QApplication([])
palette = QtGui.QPalette()
for role in (QtGui.QPalette.WindowText, QtGui.QPalette.Text, QtGui.QPalette.ButtonText):
    palette.setColor(role, QtGui.QColor(226, 230, 238))
app.setPalette(palette)
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "share", "icons")
for name in NAMES:
    picture = icons.pixmap(name, 48)
    assert picture is not None and not picture.isNull(), name
    picture.save(os.path.join(out, name + ".png"))
for name, (draw, accent) in OWN.items():
    picture = QtGui.QPixmap(48, 48)
    picture.fill(QtCore.Qt.transparent)
    painter = QtGui.QPainter(picture)
    painter.setRenderHint(QtGui.QPainter.Antialiasing)
    painter.scale(2, 2)
    draw(painter, QtGui.QColor(226, 230, 238), accent)
    painter.end()
    picture.save(os.path.join(out, name + ".png"))
print(len(NAMES) + len(OWN), "icons ->", out)
