# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

"""The editor's automatic 3D box labeling without its window, for goldens and comparisons.

`Headless` runs the Python version's own Labeling.track_boxes / track_again (label_tools.py) on frames of a
sequence; only what draws or asks is replaced. Panel values are the editor's defaults for a sequence.
"""
import contextlib
import os
import sys

import numpy as np

sys.path.insert(0, os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")))
from mapbarber import boxes, cloud, datasets, labels  # noqa: E402
from mapbarber.cloud_editor import CloudEditor  # noqa: E402
from mapbarber.label_tools import Labeling  # noqa: E402
from mapbarber.qt import QtCore  # noqa: E402

RAW_LOCAL = bool(os.environ.get("MAPBARBER_RAW_LOCAL"))
APP = QtCore.QCoreApplication.instance() or QtCore.QCoreApplication(["headless"])  # for the timers Labeling makes


class Value:
    def __init__(self, value):
        self._value = value

    def value(self):
        return self._value

    def setValue(self, value):
        self._value = value

    isChecked = currentData = value
    setChecked = setValue


class Said(str):
    """The key of a translated text, with the numbers that would be put into it."""
    def __new__(cls, key, values):
        out = super().__new__(cls, key)
        out.values = values
        return out


class Headless(Labeling):
    def __init__(self, path, shown, reach=1.5, gap=0.5, accept=0.6, min_points=20):
        self.panel_values, self.panel_alive = {}, False  # no panel: nothing to fill or redraw
        self._init_labels()
        self.panel_values.update(stop_bends=False, gap=0.3, object_gap=gap)  # as set_document does for a sequence
        self.sequence = datasets.open_sequence(path)
        if os.path.isfile(self.sequence.class_file):
            self.classes = labels.ClassList.load(self.sequence.class_file)
        else:
            self.classes = self.sequence.dataset_classes() or labels.ClassList("semantickitti")
        self.track_reach, self.object_gap, self.track_accept = Value(reach), Value(gap), Value(accept)
        self.min_points = Value(min_points)
        self.ground_cell, self.ground_slope, self.ground_height = Value(0.5), Value(15.0), Value(0.15)
        self.frame_ids = sorted(shown)
        xyz, table, self.frame_starts = self.sequence.merge(self.frame_ids)
        stored = [self._frame_labels(index) for index in self.frame_ids]
        self.cloud = cloud.PointCloud(xyz, table)
        self.labels = labels.LabelLayer(len(xyz), np.concatenate([s[0] for s in stored]), np.concatenate([s[1] for s in stored]))
        self.said = None
        self.selected = np.zeros(len(xyz), bool)
        self._selection_steps, self.chunks, self._stroke = [], self, None
        # the panel's values for a sequence (cloud_editor.DEFAULTS, LABEL_DEFAULTS, set_document)
        self.radius, self.reach, self.gap, self.flatness = Value(0.10), Value(5.0), Value(0.3), Value(0.03)
        self.bend, self.stop_bends, self.clearance = Value(30.0), Value(False), Value(0.15)
        self.own_instance = Value(False)
        self.island, self.fill_radius, self.frame_radius = Value(20), Value(0.15), Value(0.10)
        self._stray_counts, self.window = {}, None
        self.label_mode = True

    def _local(self, key, ids):
        """With RAW_LOCAL, a frame's own points as its file has them, instead of world coordinates turned back.

        The editor's round trip moves points by about 1e-14 m, enough to carry points that lie exactly on the edge of
        a ground cell into the next one; the C++ version works on the file's coordinates.
        """
        if not RAW_LOCAL or key is None:
            return super()._local(key, ids)
        return self.sequence.load(key)[0][ids - self.frame_starts[self.frame_ids.index(key)]]

    def tr(self, key, **values):
        return Said(key, values)

    def status(self, text, *_):
        self.said = text

    @contextlib.contextmanager
    def working(self, _):
        yield lambda done, total: None

    def _after_labels(self):
        pass

    _fill_instances = _boxes_changed = _after_labels

    # selecting, as the editor does it, with every point shown in one piece instead of in chunks
    select, selection_back, selection = CloudEditor.select, CloudEditor.selection_back, CloudEditor.selection
    _select_filtered = CloudEditor._select_filtered

    def touched(self, _):
        return []

    def refresh(self, *_, **__):
        pass

    changed = focus = _sync_label_bar = _anchor_changed = _draw_boxes = refresh
    _fill_frames = _sync_timeline = _fill_boxes = _classes_changed = refresh

    def show_frames(self, _, store=True):
        """Labels of the frames on screen, taken from their stores again."""
        for index in self.frame_ids:
            stored = self._frame_labels(index)
            for mine, theirs in zip(self.frame(index), stored):
                mine[:] = theirs

    def shown(self, points, *_):
        return np.ones(len(points), bool)

    def _near(self, centre, radius):
        offset = self.cloud.xyz - centre
        return self._class_filter(np.flatnonzero(np.einsum("ij,ij->i", offset, offset) <= radius * radius))

    @property
    def visible_ids(self):
        return self._class_filter(self.cloud.ids())

    def compute(self, _, work):
        return work()

    def frame(self, index):
        """(class, instance, pending) per point of a frame on screen."""
        at = self.frame_ids.index(index)
        mine = slice(self.frame_starts[at], self.frame_starts[at + 1])
        return self.labels.cls[mine], self.labels.inst[mine], self.labels.pending[mine]


__all__ = ["Headless", "boxes"]


class HeadlessVoxels:
    """The voxel editor without its window: VoxelEditor's own functions on a map, for goldens."""

    def __new__(cls, path, view):
        from mapbarber.gizmo import SliceControls
        from mapbarber.scene import Viewport
        from mapbarber.voxel_editor import VoxelEditor
        from mapbarber.voxels import KeySet

        class Screen:
            def ray(self, x, y):
                return view.ray(x, y)

            def rectangle_hits(self, *how):
                return Viewport.rectangle_hits(view, *how)

        class Headless(VoxelEditor):
            nothing = lambda self, *_, **__: None
            changed = _sync_label_bar = _mark_voxel_active = _voxel_stats = _after_classes = _fill_voxel_classes = _update_slice_gizmo = _report_slice = nothing

            def __init__(self):
                self.panel_values, self.panel_alive, self.map = {}, False, self.read(path)
                self._init_voxel_labels()
                self._voxel_labels_from(self.map, None, path)
                self.label_mode, self.source, self.selected, self._selection_steps, self._stroke = False, None, KeySet(), [], None
                self.viewport, self.ranges, self.slice, self.box = Screen(), _ranges(), _slice(SliceControls), _ranges()
                self.brush, self.plane, self.front_only, self.tolerance = Value(1), Value(0.0), Value(True), Value(0.10)
                self.show_box, self.protect, self.by_class, self.purity = Value(True), Value(True), Value(True), Value(0.6)
                size = self.map.resolution
                self.reach, self.flatness, self.bend, self.clearance = Value(5.0), Value(size / 2), Value(30.0), Value(0.15)
                self.stop_bends, self.at_once, self.smart_box = Value(True), Value(False), Value("object")
                self.panel_alive, self.said = True, None
                self.refresh()

            def refresh(self, *_, **__):
                filters = self._filters()
                self.shown_counts, self.chunk_bounds, self._clip = {}, {}, {}
                for chunk in self.map.chunks:
                    self._bounds(chunk)
                self._classify(list(self.map.chunks), filters)
                self._index_chunks()

            def filters_changed(self):
                """What filters_changed does to the selection: hidden voxels leave it."""
                self.refresh()
                keys = self.selected.occupied
                self.selected.remove(keys[~self.shown(unpack(keys))])

            def _chunks_in_rectangle(self, *_):
                return list(self.map.chunks)

            def tr(self, key, **values):
                return Said(key, values)

            def status(self, text, *_):
                self.said = text

            def compute(self, _, work):
                return work()

        from mapbarber.voxels import unpack
        return Headless()


class HeadlessCloud:
    """The point cloud editor without its window, for a single file: CloudEditor's own functions in editing mode."""

    def __new__(cls, path, view):
        from mapbarber.gizmo import SliceControls
        from mapbarber.scene import Viewport

        class Screen:
            def rectangle_hits(self, *how):
                return Viewport.rectangle_hits(view, *how)

        class Headless(CloudEditor):
            nothing = lambda self, *_, **__: None
            refresh = changed = clear_ruler = focus = _sync_label_bar = _anchor_changed = _draw_boxes = _fill_classes = _fill_instances = nothing
            _fill_boxes = _classes_changed = _after_classes = nothing
            visible_count = property(lambda self: len(self.visible_ids))

            def _chunks_in_rectangle(self, *_):
                return range(len(self.chunks))

            def __init__(self):
                self.panel_values, self.panel_alive, self.sequence, self.frame_ids, self.origin = {}, False, None, [], None
                self._init_labels()
                self._stats_timer = type("T", (), {"start": lambda _: None})()
                self.ranges, self.box, self.slice = _ranges(), _ranges(), _slice(SliceControls)
                xyz, table = self.read(path)
                self.path, self.cloud = path, cloud.PointCloud(xyz, table)
                self.selected, self._selection_steps = np.zeros(len(xyz), bool), []
                self.chunks = cloud.PointChunks(self.cloud.xyz, self.cloud.alive)
                first = self._initial_labels(xyz, table, path)
                self.labels = labels.LabelLayer(len(xyz), *first)
                self.viewport, self.said, self._stroke = Screen(), None, None
                self.radius, self.front_only, self.tolerance, self.show_box = Value(0.1), Value(True), Value(0.02), Value(False)
                self.neighbours, self.ratio, self.sparse_radius, self.sparse_min, self.leaf = Value(16), Value(2.0), Value(0.1), Value(4), Value(0.05)
                self.ground_cell, self.ground_slope, self.ground_height = Value(0.5), Value(15.0), Value(0.15)
                self.hover_actor = self.preview_actor = type("H", (), {"VisibilityOff": lambda _: None})()
                self.panel_alive = True

            def tr(self, key, **values):
                return Said(key, values)

            def status(self, text, *_):
                self.said = text

            def compute(self, _, work):
                return work()

        return Headless()


def _ranges():
    from mapbarber.widgets import RANGE_LIMIT

    class Ranges:
        low, high = np.full(3, -RANGE_LIMIT), np.full(3, RANGE_LIMIT)

        def bounds(self):
            return np.asarray(self.low, float), np.asarray(self.high, float)

        def set(self, low, high):
            self.low, self.high = np.array(low, float), np.array(high, float)
    return Ranges()


def _slice(controls):
    class Slice:
        on, axis, at, keep, tilt, centre = False, 2, 0.0, "below", (0.0, 0.0), np.zeros(3)
        axes = property(lambda self: type("A", (), {"checkedId": lambda _: self.axis})())
        position = property(lambda self: Value(self.at))
        normal, pivot, signed, mask, box_side = (getattr(controls, name) for name in ("normal", "pivot", "signed", "mask", "box_side"))

        def values(self):
            return {"on": self.on, "axis": self.axis, "position": self.at, "keep": self.keep, "tilt": self.tilt}
    return Slice()
