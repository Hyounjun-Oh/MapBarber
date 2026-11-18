"""KITTI 3D object, KITTI tracking and KITTI raw tracklets: frames, calibration and boxes, read and written.

KITTI boxes live in the rectified camera frame (x right, y down, z forward): location is the centre of the bottom
face, dimensions are height width length, rotation_y turns about the camera y axis. MapBarber boxes live in the
LiDAR frame with their geometric centre. The link between the two is R0_rect · Tr_velo_to_cam of each frame's
calibration (or the usual axis convention when there is none).
"""
import os
import re
import struct
import xml.etree.ElementTree as ElementTree

import numpy as np

from . import datasets, frames
from .labels import ClassList
from .safeio import replacing

TYPES = ("Car", "Van", "Truck", "Pedestrian", "Person_sitting", "Cyclist", "Tram", "Misc")
COLOURS = {"Car": (100, 150, 245), "Van": (100, 230, 245), "Truck": (80, 30, 180), "Pedestrian": (255, 30, 30),
           "Person_sitting": (255, 140, 60), "Cyclist": (255, 40, 200), "Tram": (150, 60, 30), "Misc": (255, 240, 150)}
DONT_CARE = "DontCare"
AXES_TO_CAMERA = np.array([[0.0, -1.0, 0.0, 0.0], [0.0, 0.0, -1.0, 0.0], [1.0, 0.0, 0.0, 0.0], [0.0, 0.0, 0.0, 1.0]])
_ALIASES = {"R_rect": "R0_rect", "Tr_velo_cam": "Tr_velo_to_cam", "Tr_imu_velo": "Tr_imu_to_velo"}
_PART = re.compile(r"^\d{4}$")


def class_list():
    classes = ClassList("blank")
    for number, name in enumerate(TYPES, 1):
        classes.set(number, name, COLOURS[name])
    return classes


# ---- calibration and geometry

def read_calibration(path):
    """A KITTI calibration file as the object layout: P0..P3 (3x4), R0_rect (3x3), Tr_velo_to_cam (3x4) and
    Tr_imu_to_velo when present. Reads object files ('R0_rect: …') and tracking files ('R_rect …', 'Tr_velo_cam …')."""
    calib = frames.kitti_calibration()
    for line in open(path, errors="replace"):
        head, colon, rest = line.partition(":")
        if not colon:
            head, _, rest = line.strip().partition(" ")
        key = _ALIASES.get(head.strip(), head.strip())
        try:
            values = np.array(rest.split(), float)
        except ValueError:
            continue
        if key == "R0_rect" and values.size == 9:
            calib[key] = values.reshape(3, 3)
        elif values.size == 12 and (key.startswith("P") or key.startswith("Tr")):
            calib[key] = values.reshape(3, 4)
    return calib


def has_camera(calib):
    """True when the calibration holds a real camera projection (not the identity stand-in)."""
    return calib is not None and not np.allclose(calib["P2"], np.hstack([np.eye(3), np.zeros((3, 1))]))


def rectified(calib):
    """4x4 transform from the LiDAR to the rectified camera frame (R0_rect · Tr_velo_to_cam)."""
    if calib is None:
        return AXES_TO_CAMERA.copy()
    rect, link = np.eye(4), np.eye(4)
    rect[:3, :3] = calib["R0_rect"]
    link[:3, :] = calib["Tr_velo_to_cam"]
    return rect @ link


def from_camera(h, w, l, x, y, z, ry, link):
    """LiDAR box geometry (centre, [length, width, height], yaw) of a KITTI camera-frame box."""
    back = np.linalg.inv(link)
    bottom = back @ np.array([x, y, z, 1.0])
    heading = back[:3, :3] @ np.array([np.cos(ry), 0.0, -np.sin(ry)])
    centre = [float(bottom[0]), float(bottom[1]), float(bottom[2] + h / 2.0)]
    return centre, [float(l), float(w), float(h)], float(np.arctan2(heading[1], heading[0]))


def to_camera(box, link):
    """(h, w, l, x, y, z, rotation_y) of a LiDAR box in the camera frame: bottom centre, turn about camera y."""
    length, width, height = box["size"]
    bottom = np.array([box["center"][0], box["center"][1], box["center"][2] - height / 2.0, 1.0])
    x, y, z = (link @ bottom)[:3]
    heading = link[:3, :3] @ np.array([np.cos(box["yaw"]), np.sin(box["yaw"]), 0.0])
    return height, width, length, x, y, z, float(np.arctan2(-heading[2], heading[0]))


def _wrap(angle):
    return float((angle + np.pi) % (2.0 * np.pi) - np.pi)


NEAR = 0.1
_EDGES = ((0, 1), (1, 2), (2, 3), (3, 0), (4, 5), (5, 6), (6, 7), (7, 4), (0, 4), (1, 5), (2, 6), (3, 7))


def image_size(calib, size=None):
    """(width, height) of the left colour image: given, else S_rect_02 of a raw calibration, else twice the
    principal point of P2 (a little smaller than KITTI's real images, so boxes are never left reaching outside)."""
    if size is not None:
        return size
    if "S_rect_02" in calib:
        return tuple(int(round(v)) for v in np.ravel(calib["S_rect_02"])[:2])
    return int(round(2 * calib["P2"][0, 2])), int(round(2 * calib["P2"][1, 2]))


def image_box(box, link, calib, size=None):
    """Left, top, right, bottom of a box seen through P2, clipped to the image; None when no part of it is in view.

    Edges are cut where they pass the plane NEAR metres in front of the camera, so a box beside or partly behind
    the camera still projects to a finite area."""
    from .boxes import corners
    points = corners(box)
    camera = (link @ np.column_stack([points, np.ones(len(points))]).T)[:3].T
    kept = [point for point in camera if point[2] >= NEAR]
    for a, b in _EDGES:
        za, zb = camera[a, 2], camera[b, 2]
        if (za - NEAR) * (zb - NEAR) < 0:
            kept.append(camera[a] + (camera[b] - camera[a]) * (NEAR - za) / (zb - za))
    if not kept:
        return None
    kept = np.array(kept)
    pixels = (calib["P2"] @ np.column_stack([kept, np.ones(len(kept))]).T).T
    u, v = pixels[:, 0] / pixels[:, 2], pixels[:, 1] / pixels[:, 2]
    width, height = image_size(calib, size)
    left, right = np.clip([u.min(), u.max()], 0, width - 1)
    top, bottom = np.clip([v.min(), v.max()], 0, height - 1)
    if right <= left or bottom <= top:
        return None
    return [float(left), float(top), float(right), float(bottom)]


def png_size(path):
    """(width, height) of a PNG file from its header, or None."""
    try:
        with open(path, "rb") as f:
            head = f.read(24)
    except OSError:
        return None
    if len(head) < 24 or head[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    return struct.unpack(">II", head[16:24])


# ---- label files

def read_rows(path):
    """Token lists of a KITTI label file (15 fields per object row, 17 per tracking row, one more for a score)."""
    if not os.path.isfile(path):
        return []
    return [line.split() for line in open(path, errors="replace") if len(line.split()) >= 15]


def boxes_from(rows, link, resolve, tracks=None):
    """MapBarber boxes from object-layout rows (type … rotation_y); `tracks` gives each row's track id.

    Rows without a track get their own object numbers after the tracked ones. DontCare rows are left out.
    """
    out, spare = [], (max(tracks) + 2 if tracks else 1)
    for number, tokens in enumerate(rows):
        if tokens[0] == DONT_CARE:
            continue
        h, w, l, x, y, z, ry = (float(v) for v in tokens[8:15])
        centre, size, yaw = from_camera(h, w, l, x, y, z, ry, link)
        track = tracks[number] if tracks else -1
        if track >= 0:
            instance = track + 1
        else:
            instance, spare = spare, spare + 1
        cls = resolve(tokens[0])
        fields = {"fields": tokens[:15]}
        if tracks:
            fields["track"] = track
        out.append(datasets.boxed({"class": cls, "instance": instance, "center": centre, "size": size, "yaw": yaw},
                                  "kitti", fields, cls))
    return out


def _fields(box, classes, link, calib, size, decimals):
    """The 15 object-layout fields of a box: its source row when untouched, else computed from its geometry."""
    if datasets.untouched(box, "kitti"):
        return list(box["source"]["fields"])
    source = box.get("source") or {}
    own = source.get("fields") if source.get("format") == "kitti" else None
    name = classes.name(box["class"])
    if own and source.get("class") == box["class"]:
        kind = own[0]
    else:
        kind = datasets.target_name(name, "kitti") or ("_".join(name.split()) or "object")
    h, w, l, x, y, z, ry = to_camera(box, link)
    alpha = _wrap(ry - np.arctan2(x, z))
    area = image_box(box, link, calib, size) if has_camera(calib) else None
    number = f"%.{decimals}f"
    return ([kind, own[1] if own else number % 0, own[2] if own else "0", number % alpha]
            + [number % v for v in (area or (0.0, 0.0, 0.0, 0.0))]
            + [number % v for v in (h, w, l, x, y, z, _wrap(ry))])


def write_objects(path, boxes, classes, calib=None, kept=(), size=None):
    """One frame of KITTI object labels: a row per box (untouched boxes as they were read), then kept DontCare rows.
    A frame without boxes gets an empty file."""
    link = rectified(calib)
    with replacing(path) as part, open(part, "w", encoding="utf-8") as f:
        for box in boxes:
            f.write(" ".join(_fields(box, classes, link, calib, size, 2)) + "\n")
        for tokens in kept:
            f.write(" ".join(tokens[:15]) + "\n")


def write_tracking(path, rows, classes, calib=None, kept=(), size=None):
    """A sequence of KITTI tracking labels (label_02): `rows` are (frame number, box), `kept` (frame number, DontCare
    row). Track id = object number - 1 (KITTI counts from 0); -1 for boxes without an object number."""
    link = rectified(calib)
    lines = []
    for frame, box in rows:
        track = int(box.get("instance", 0)) - 1 if box.get("instance") else -1
        lines.append((frame, 0, [str(frame), str(track)] + _fields(box, classes, link, calib, size, 6)))
    for frame, tokens in kept:
        lines.append((frame, 1, [str(frame), "-1"] + list(tokens[:15])))
    with replacing(path) as part, open(part, "w", encoding="utf-8") as f:
        f.writelines(" ".join(tokens) + "\n" for _, _, tokens in sorted(lines, key=lambda item: item[:2]))


def write_calibration(path, calib):
    """A KITTI object calibration file: P0..P3, R0_rect, Tr_velo_to_cam (and Tr_imu_to_velo when known)."""
    keys = ["P0", "P1", "P2", "P3", "R0_rect", "Tr_velo_to_cam"] + (["Tr_imu_to_velo"] if "Tr_imu_to_velo" in calib else [])
    with replacing(path) as part, open(part, "w") as f:
        f.writelines(f"{key}: " + " ".join(f"{v:.12e}" for v in np.ravel(calib[key])) + "\n" for key in keys)


# ---- KITTI raw tracklets

def read_tracklets(path):
    """Tracklets of a KITTI raw drive: [(type, (h, w, l), first frame, [pose fields per frame])]. The pose holds
    tx ty tz (bottom centre, LiDAR frame), rx ry rz and the visibility fields."""
    root = ElementTree.parse(path).getroot()
    items = root.find("tracklets")
    out = []
    for item in (items.findall("item") if items is not None else []):
        size = tuple(float(item.findtext(key)) for key in ("h", "w", "l"))
        poses = item.find("poses")
        found = [{child.tag: child.text for child in pose} for pose in (poses.findall("item") if poses is not None else [])]
        out.append((item.findtext("objectType"), size, int(item.findtext("first_frame")), found))
    return out


POSES_HEAD = ' class_id="2" tracking_level="0" version="0"'
_POSE_FIELDS = ("tx", "ty", "tz", "rx", "ry", "rz", "state", "occlusion", "occlusion_kf", "truncation", "amt_occlusion",
                "amt_occlusion_kf", "amt_border_l", "amt_border_r", "amt_border_kf")


def write_tracklets(path, rows, classes):
    """KITTI raw tracklet_labels.xml (as CVAT and the raw devkit read it) from (frame number, box) rows.

    A tracklet is one object over consecutive frames with one size: the size of its first box. Untouched boxes keep
    their pose fields; others get state 1 and zeros.
    """
    tracks = {}
    for frame, box in sorted(rows, key=lambda item: item[0]):
        number = int(box.get("instance", 0)) or -(len(tracks) + 1)
        tracks.setdefault((number, box["class"]), []).append((frame, box))
    pieces = []
    for (_, cls), found in sorted(tracks.items(), key=lambda item: item[1][0][0]):
        start = 0
        for index in range(1, len(found) + 1):
            if index == len(found) or found[index][0] != found[index - 1][0] + 1:
                pieces.append(found[start:index])
                start = index
    lines = ['<?xml version="1.0" encoding="UTF-8" standalone="yes" ?>',
             '<!DOCTYPE boost_serialization>',
             '<boost_serialization signature="serialization::archive" version="9">',
             '<tracklets class_id="0" tracking_level="0" version="0">',
             f"\t<count>{len(pieces)}</count>", "\t<item_version>1</item_version>"]
    for number, piece in enumerate(pieces):
        first = piece[0][1]
        source = first.get("source") or {}
        name = classes.name(first["class"])
        kind = (source.get("type") if source.get("format") == "kitti raw" and source.get("class") == first["class"]
                else datasets.target_name(name, "kitti") or "_".join(name.split()) or "object")
        length, width, height = first["size"]
        head = ' class_id="1" tracking_level="0" version="1"' if number == 0 else ""
        lines += [f"\t<item{head}>", f"\t\t<objectType>{kind}</objectType>", f"\t\t<h>{height:.6f}</h>",
                  f"\t\t<w>{width:.6f}</w>", f"\t\t<l>{length:.6f}</l>", f"\t\t<first_frame>{piece[0][0]}</first_frame>",
                  "\t\t<poses" + (POSES_HEAD if number == 0 else "") + ">",
                  f"\t\t\t<count>{len(piece)}</count>", "\t\t\t<item_version>2</item_version>"]
        for step, (_, box) in enumerate(piece):
            source = box.get("source") or {}
            if datasets.untouched(box, "kitti raw") and "pose" in source:
                values = dict(source["pose"])
            else:
                values = {key: "0" for key in _POSE_FIELDS}
                values.update(tx=f"{box['center'][0]:.6f}", ty=f"{box['center'][1]:.6f}",
                              tz=f"{box['center'][2] - height / 2.0:.6f}", rz=f"{box['yaw']:.6f}", state="1",
                              occlusion_kf="1", amt_occlusion_kf="-1", amt_border_kf="-1")
            tag = ' class_id="3" tracking_level="0" version="2"' if number == 0 and step == 0 else ""
            lines += [f"\t\t\t<item{tag}>"] + [f"\t\t\t\t<{key}>{values.get(key, '0')}</{key}>" for key in _POSE_FIELDS]
            lines.append("\t\t\t</item>")
        lines += ["\t\t</poses>", "\t\t<finished>1</finished>", "\t</item>"]
    lines += ["</tracklets>", "</boost_serialization>"]
    with replacing(path) as part, open(part, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


# ---- datasets

def _frames_of(folder):
    return os.path.isdir(folder) and any(name.lower().endswith(".bin") for name in os.listdir(folder))


def find(folder):
    """(root, parts, chosen part) of a KITTI object set, tracking set or raw drive with tracklets, else None."""
    base, name = os.path.dirname(folder), os.path.basename(folder)
    if _PART.match(name) and os.path.basename(base) == "velodyne":
        folder, chosen = os.path.dirname(base), name
    elif name == "velodyne" and os.path.isdir(os.path.join(base, "calib")):
        folder, chosen = base, None
    else:
        chosen = None
    scans = os.path.join(folder, "velodyne")
    if os.path.isdir(scans):
        parts = sorted(entry for entry in os.listdir(scans) if _PART.match(entry) and os.path.isdir(os.path.join(scans, entry)))
        if parts and (os.path.isdir(os.path.join(folder, "label_02")) or os.path.isdir(os.path.join(folder, "calib"))):
            return folder, parts, chosen
        if _frames_of(scans) and os.path.isdir(os.path.join(folder, "calib")):
            return folder, [], None
    drive = folder[:-len("velodyne_points")].rstrip(os.sep) if name == "velodyne_points" else folder
    if os.path.isfile(os.path.join(drive, "tracklet_labels.xml")) and os.path.isdir(os.path.join(drive, "velodyne_points")):
        return drive, [], None
    return None


def load(root, part):
    if part is not None:
        return TrackingSequence(root, part)
    if os.path.isfile(os.path.join(root, "tracklet_labels.xml")):
        return RawSequence(root)
    return ObjectSequence(root)


class ObjectSequence(frames.Sequence):
    """KITTI 3D object set (training/ or testing/): unrelated frames, each with its own calibration and labels."""

    def __init__(self, root):
        super().__init__(root)
        self.dataset, self.layout, self.title = "KITTI object", "kitti object", f"KITTI object {os.path.basename(root)}"
        self.poses, self.pose_source = None, None

    def dataset_classes(self):
        return class_list()

    def kitti_calibration(self, index=None):
        path = os.path.join(self.folder, "calib", self.names[0 if index is None else index] + ".txt")
        return read_calibration(path) if os.path.isfile(path) else frames.kitti_calibration()

    def image_size(self, index):
        return png_size(os.path.join(self.folder, "image_2", self.names[index] + ".png"))

    def ground_truth(self, index, resolve):
        rows = read_rows(os.path.join(self.folder, "label_2", self.names[index] + ".txt"))
        return boxes_from(rows, rectified(self.kitti_calibration(index)), resolve)

    def kept_rows(self, index):
        return [tokens for tokens in read_rows(os.path.join(self.folder, "label_2", self.names[index] + ".txt"))
                if tokens[0] == DONT_CARE]


class TrackingSequence(frames.Sequence):
    """One sequence of the KITTI tracking set: velodyne/NNNN/, label_02/NNNN.txt, calib/NNNN.txt, oxts/NNNN.txt."""

    def __init__(self, root, part):
        super().__init__(os.path.join(root, "velodyne", part))
        self.root, self.part = root, part
        self.dataset, self.layout, self.title = "KITTI tracking", "kitti tracking", f"KITTI tracking {part}"
        self.work_folder = os.path.join(root, "mapbarber", part)
        self._calib = None
        self._rows = None
        self.poses, self.pose_source = self._oxts_poses(), None
        if self.poses is not None:
            self.pose_source = "oxts"

    def _oxts_poses(self):
        path = os.path.join(self.root, "oxts", self.part + ".txt")
        if not os.path.isfile(path):
            return None
        rows = [np.array(line.split(), float)[:6] for line in open(path) if line.strip()]
        numbers = [int(name) for name in self.names]
        if len(rows) <= max(numbers):
            return None
        poses = frames.gnss_poses([rows[number] for number in numbers])
        calib = self.kitti_calibration()
        if "Tr_imu_to_velo" in calib:
            link = np.eye(4)
            link[:3, :] = calib["Tr_imu_to_velo"]
            poses = poses @ np.linalg.inv(link)
            poses = np.linalg.inv(poses[0]) @ poses
        return poses

    def dataset_classes(self):
        return class_list()

    def kitti_calibration(self, index=None):
        if self._calib is None:
            path = os.path.join(self.root, "calib", self.part + ".txt")
            self._calib = read_calibration(path) if os.path.isfile(path) else frames.kitti_calibration()
        return {key: value.copy() for key, value in self._calib.items()}

    def to_camera(self):
        return rectified(self.kitti_calibration())

    def image_size(self, index):
        return png_size(os.path.join(self.root, "image_02", self.part, self.names[index] + ".png"))

    def _frame_rows(self, index):
        if self._rows is None:
            self._rows = {}
            for tokens in read_rows(os.path.join(self.root, "label_02", self.part + ".txt")):
                if len(tokens) >= 17:
                    self._rows.setdefault(int(tokens[0]), []).append(tokens)
        return self._rows.get(int(self.names[index]), [])

    def ground_truth(self, index, resolve):
        rows = self._frame_rows(index)
        return boxes_from([tokens[2:] for tokens in rows], rectified(self.kitti_calibration()), resolve,
                          [int(tokens[1]) for tokens in rows])

    def kept_rows(self, index):
        return [tokens[2:] for tokens in self._frame_rows(index) if tokens[2] == DONT_CARE]


class RawSequence(frames.Sequence):
    """A KITTI raw drive whose tracklet_labels.xml gives the boxes."""

    def __init__(self, folder):
        super().__init__(folder)
        self.dataset, self.title = "KITTI raw", f"KITTI raw {os.path.basename(self.folder)}"
        self._boxes = None

    def image_size(self, index):
        return png_size(os.path.join(self.folder, "image_02", "data", self.names[index] + ".png"))

    def ground_truth(self, index, resolve):
        if self._boxes is None:
            self._boxes = {}
            for number, (kind, (h, w, l), first, poses) in enumerate(read_tracklets(os.path.join(self.folder, "tracklet_labels.xml")), 1):
                for step, pose in enumerate(poses):
                    self._boxes.setdefault(first + step, []).append((number, kind, (h, w, l), pose))
        out = []
        for number, kind, (h, w, l), pose in self._boxes.get(int(self.names[index]), []):
            tx, ty, tz, rz = (float(pose.get(key, 0)) for key in ("tx", "ty", "tz", "rz"))
            cls = resolve(kind)
            out.append(datasets.boxed({"class": cls, "instance": number, "center": [tx, ty, tz + h / 2.0], "size": [l, w, h],
                                       "yaw": rz}, "kitti raw", {"type": kind, "pose": pose}, cls))
        return out
