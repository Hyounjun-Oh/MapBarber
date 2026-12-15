"""Labels written in the layouts other tools and training code expect."""
import os

import numpy as np

from . import kitti
from .labels import IGNORE, UNLABELED
from .safeio import replacing

AXES_TO_CAMERA = kitti.AXES_TO_CAMERA


def class_config(classes, counts=None):
    """Dataset description in the layout of SemanticKITTI's semantic-kitti.yaml.

    Raw class numbers are kept in the label files; `learning_map` squeezes them into 0..N for training,
    with unlabeled points and classes marked 'ignore' mapped to 0.
    """
    numbers = classes.numbers()
    kept = [number for number in numbers if classes.role(number) != IGNORE]
    train = {UNLABELED: 0, **{number: 0 for number in numbers}, **{number: i + 1 for i, number in enumerate(kept)}}
    total = max(sum((counts or {}).values()), 1)
    lines = ["# Written by MapBarber in the layout of semantic-kitti.yaml", "labels:", '  0: "unlabeled"']
    lines += [f'  {number}: "{classes.name(number)}"' for number in numbers]
    lines += ["color_map: # bgr", "  0: [0, 0, 0]"]
    lines += [f"  {number}: [{', '.join(str(v) for v in classes.rgb(number)[::-1])}]" for number in numbers]
    lines += ["content: # share of points per class"]
    lines += [f"  {number}: {(counts or {}).get(number, 0) / total:.10f}" for number in [UNLABELED] + numbers]
    lines += ["learning_map:"] + [f"  {number}: {train[number]}" for number in [UNLABELED] + numbers]
    lines += ["learning_map_inv:", "  0: 0"] + [f"  {i + 1}: {number}" for i, number in enumerate(kept)]
    lines += ["learning_ignore:", "  0: True"] + [f"  {i + 1}: False" for i in range(len(kept))]
    return "\n".join(lines) + "\n"


def semantic_kitti(folder, frames, classes, poses=None):
    """Write frames as a SemanticKITTI sequence folder: velodyne/*.bin, labels/*.label, poses.txt, calib.txt.

    frames yields (name, points in the sensor frame, intensity or None, class per point, instance per point).
    Poses are written for the LiDAR frame, with an identity `Tr` in calib.txt so that readers which apply
    the calibration arrive at the same poses. Returns the number of frames written.
    """
    for name in ("velodyne", "labels"):
        os.makedirs(os.path.join(folder, name), exist_ok=True)
    counts, written = {}, 0
    for name, xyz, intensity, cls, inst in frames:
        cloud = np.column_stack([xyz, np.zeros(len(xyz)) if intensity is None else intensity]).astype("<f4")
        with replacing(os.path.join(folder, "velodyne", name + ".bin")) as part:
            cloud.tofile(part)
        packed = (np.asarray(cls, np.uint32) & 0xFFFF) | ((np.asarray(inst, np.uint32) & 0xFFFF) << 16)
        with replacing(os.path.join(folder, "labels", name + ".label")) as part:
            packed.astype("<u4").tofile(part)
        found = np.bincount(np.asarray(cls, np.int64))
        for number in np.flatnonzero(found):
            counts[int(number)] = counts.get(int(number), 0) + int(found[number])
        written += 1
    if poses is not None:
        with replacing(os.path.join(folder, "poses.txt")) as part, open(part, "w") as f:
            f.writelines(" ".join(f"{v:.9g}" for v in pose[:3].ravel()) + "\n" for pose in poses)
        flat = "1 0 0 0 0 1 0 0 0 0 1 0"
        with replacing(os.path.join(folder, "calib.txt")) as part, open(part, "w") as f:
            f.write("".join(f"P{i}: {flat}\n" for i in range(4)) + f"Tr: {flat}\n")
    with replacing(os.path.join(folder, "semantic-kitti.yaml")) as part, open(part, "w", encoding="utf-8") as f:
        f.write(class_config(classes, counts))
    return written


def _token(name):
    return "_".join(name.split()) or "object"


def pcdet_boxes(path, boxes, classes):
    """One box per line in the LiDAR frame: x y z dx dy dz heading class (the OpenPCDet custom-dataset layout)."""
    with replacing(path) as part, open(part, "w", encoding="utf-8") as f:
        for box in boxes:
            values = list(box["center"]) + list(box["size"]) + [box["yaw"]]
            f.write(" ".join(f"{v:.4f}" for v in values) + f" {_token(classes.name(box['class']))}\n")


def rectified(calib):
    """4x4 transform from the LiDAR to the rectified camera frame of KITTI labels (R0_rect · Tr_velo_to_cam)."""
    return kitti.rectified(calib)


def kitti_objects(path, boxes, classes, calib=None, kept=(), size=None):
    """One frame of KITTI object labels (see kitti.write_objects)."""
    kitti.write_objects(path, boxes, classes, calib, kept, size)


def kitti_calib(path, calib):
    """A KITTI object calibration file: P0..P3, R0_rect, Tr_velo_to_cam (and Tr_imu_to_velo when known)."""
    kitti.write_calibration(path, calib)


def kitti_tracking(path, rows, classes, calib=None, kept=()):
    """A sequence of KITTI tracking labels (see kitti.write_tracking)."""
    kitti.write_tracking(path, rows, classes, calib, kept)


def pcdet_points(path, xyz, intensity=None):
    """Points of one frame for the OpenPCDet custom dataset: points/<frame>.npy, float32 x y z intensity."""
    cloud = np.column_stack([xyz, np.zeros(len(xyz)) if intensity is None else intensity]).astype(np.float32)
    with replacing(path) as part, open(part, "wb") as f:
        np.save(f, cloud)
