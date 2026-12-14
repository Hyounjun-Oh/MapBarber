"""The Python version's icons (mapbarber/icons.py draws them) as pictures for the C++ window's dark look.

    QT_QPA_PLATFORM=offscreen ~/mapbarber/.venv/bin/python tools/export_icons.py
"""
import os
import sys

sys.path.insert(0, os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")))
from mapbarber import icons  # noqa: E402
from mapbarber.qt import QtGui, QtWidgets  # noqa: E402

NAMES = ["tool_view", "tool_select", "tool_label", "tool_smart", "open", "save", "undo", "redo", "frames", "display", "labels", "smart", "instances",
         "bbox", "review", "role_add", "tool_measure", "ruler", "tool_delete", "tool_add", "brush", "rectangle",
         "islands", "box", "slice", "visible_range", "role_danger",
         "noise_filters", "downsample", "ground", "tool_pen", "tool_line", "tool_rectangle", "tool_fill", "paint_with", "speckles", "map_info"] + ["button_" + name for name in (
             "apply", "class_edit", "class_remove", "tag_clear", "select_class", "split", "merge", "unsplit", "auto_box", "box_around_selection",
             "boxes_all", "refit", "box_delete", "box_select", "track_forward", "track_backward", "retrack", "next_area", "accept_all", "reject_all",
             "labels_open", "export", "strays", "leftovers", "absorb", "doubt", "label_islands", "fill_gaps", "propagate", "conflict", "ruler_clear", "mixed", "clear_selection", "islands_pick",
             "box_fit", "box_erase_in", "box_fill", "slice_flip", "slice_restore", "show_all", "outliers", "sparse", "thin_out",
             "ground_select", "ground_others", "box_erase_out", "speckles_clear", "trim")]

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
print(len(NAMES), "icons ->", out)
