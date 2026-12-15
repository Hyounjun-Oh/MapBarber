"""Argoverse 2 Sensor logs, read with the optional pyarrow package.

A log folder holds `sensors/lidar/<timestamp_ns>.feather` (x y z as float16 and intensity, in the ego frame),
`annotations.feather` (one cuboid per row: timestamp_ns, track_uuid, category, length_m width_m height_m,
quaternion qw qx qy qz and centre tx_m ty_m tz_m in the ego frame) and `city_SE3_egovehicle.feather` (the ego pose
at each sweep). The ego frame is the frame of the points, so boxes need no other transform.
"""
import os
from collections import OrderedDict

import numpy as np

from . import datasets, frames
from .labels import ClassList

CATEGORIES = ("ANIMAL", "ARTICULATED_BUS", "BICYCLE", "BICYCLIST", "BOLLARD", "BOX_TRUCK", "BUS", "CONSTRUCTION_BARREL",
              "CONSTRUCTION_CONE", "DOG", "LARGE_VEHICLE", "MESSAGE_BOARD_TRAILER", "MOBILE_PEDESTRIAN_CROSSING_SIGN",
              "MOTORCYCLE", "MOTORCYCLIST", "OFFICIAL_SIGNALER", "PEDESTRIAN", "RAILED_VEHICLE", "REGULAR_VEHICLE",
              "SCHOOL_BUS", "SIGN", "STOP_SIGN", "STROLLER", "TRAFFIC_LIGHT_TRAILER", "TRUCK", "TRUCK_CAB",
              "VEHICULAR_TRAILER", "WHEELCHAIR", "WHEELED_DEVICE", "WHEELED_RIDER")


def _feather():
    try:
        import pyarrow.feather as feather
    except ImportError:
        raise ValueError("Argoverse 2 files need the optional 'pyarrow' package: pip install pyarrow") from None
    return feather


def read_table(path):
    """A feather file as {column: numpy array}."""
    table = _feather().read_table(path)
    return {name: table.column(name).to_numpy(zero_copy_only=False) for name in table.column_names}


def _is_log(folder):
    return (os.path.isdir(os.path.join(folder, "sensors", "lidar"))
            and os.path.isfile(os.path.join(folder, "city_SE3_egovehicle.feather")))


def find(folder):
    """(folder, log names, chosen log) of one Argoverse 2 log or a split folder of logs, else None."""
    if _is_log(folder):
        return os.path.dirname(folder), [os.path.basename(folder)], os.path.basename(folder)
    logs = sorted(entry for entry in os.listdir(folder) if _is_log(os.path.join(folder, entry)))
    return (folder, logs, None) if logs else None


def load(root, part):
    return ArgoverseSequence(os.path.join(root, part))


def class_list():
    classes = ClassList("blank")
    for number, name in enumerate(CATEGORIES, 1):
        classes.set(number, name)
    return classes


class ArgoverseSequence(frames.Sequence):
    """One Argoverse 2 log: its LiDAR sweeps in the ego frame, poses from city_SE3_egovehicle, cuboids."""

    def __init__(self, folder):
        _feather()
        self.folder = folder
        self.scan_folder = os.path.join(folder, "sensors", "lidar")
        names = sorted((name for name in os.listdir(self.scan_folder) if name.endswith(".feather")), key=lambda n: int(n[:-8]))
        if not names:
            raise ValueError("the log holds no LiDAR sweeps")
        self.paths = [os.path.join(self.scan_folder, name) for name in names]
        self.names = [name[:-len(".feather")] for name in names]
        self.layout, self.dataset = "argoverse2", "Argoverse 2"
        self.title = f"Argoverse 2 {os.path.basename(folder)[:8]}"
        self.work_folder = os.path.join(folder, "mapbarber")
        poses = read_table(os.path.join(folder, "city_SE3_egovehicle.feather"))
        stamps = poses["timestamp_ns"]
        found = []
        for name in self.names:
            row = int(np.argmin(np.abs(stamps - int(name))))
            turn = datasets.quaternion_matrix(poses["qw"][row], poses["qx"][row], poses["qy"][row], poses["qz"][row])
            found.append(datasets.rigid(turn, [poses["tx_m"][row], poses["ty_m"][row], poses["tz_m"][row]]))
        self.globals = found
        self.poses = np.array([np.linalg.inv(found[0]) @ pose for pose in found])
        self.pose_source = "city_SE3_egovehicle"
        path = os.path.join(folder, "annotations.feather")
        self.annotations = read_table(path) if os.path.isfile(path) else None
        self.numbers = {}
        if self.annotations is not None:
            order = np.argsort(self.annotations["timestamp_ns"], kind="stable")
            for row in order:
                self.numbers.setdefault(self.annotations["track_uuid"][row], len(self.numbers) + 1)
        self._cache, self.counts = OrderedDict(), {}

    def dataset_classes(self):
        return class_list()

    def label_path(self, index):
        return os.path.join(self.work_folder, "labels", self.names[index] + ".label")

    def estimate(self, index):
        return self.counts[index] if index in self.counts else len(self.load(index)[0])

    def load(self, index):
        if index in self._cache:
            self._cache.move_to_end(index)
            return self._cache[index]
        columns = read_table(self.paths[index])
        xyz = np.column_stack([columns[axis].astype(np.float32) for axis in "xyz"]).astype(np.float64)
        table = np.zeros(len(xyz), np.dtype([("x", "f4"), ("y", "f4"), ("z", "f4"), ("intensity", "f4"), ("laser_number", "f4")]))
        for axis in "xyz":
            table[axis] = columns[axis]
        for field in ("intensity", "laser_number"):
            if field in columns:
                table[field] = columns[field]
        self._cache[index] = (xyz, table)
        self.counts[index] = len(xyz)
        while len(self._cache) > frames.CACHED_FRAMES:
            self._cache.popitem(last=False)
        return xyz, table

    def ground_truth(self, index, resolve):
        if self.annotations is None:
            return []
        rows = np.flatnonzero(self.annotations["timestamp_ns"] == int(self.names[index]))
        a, out = self.annotations, []
        for row in rows:
            turn = datasets.quaternion_matrix(a["qw"][row], a["qx"][row], a["qy"][row], a["qz"][row])
            cls = resolve(str(a["category"][row]))
            track = str(a["track_uuid"][row])
            out.append(datasets.boxed({"class": cls, "instance": self.numbers[track],
                                       "center": [float(a[key][row]) for key in ("tx_m", "ty_m", "tz_m")],
                                       "size": [float(a[key][row]) for key in ("length_m", "width_m", "height_m")],
                                       "yaw": datasets.upright(turn)},
                                      "argoverse2", {"track_uuid": track, "num_interior_pts": int(a["num_interior_pts"][row])}, cls))
        return out
