# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

"""Golden files for the C++ port, made by the Python version (the reference implementation).

    MAPBARBER_PY=~/mapbarber ~/mapbarber/.venv/bin/python tools/make_goldens.py

Writes tests/golden/formats/: hand-made input files that exercise every branch of the readers, expected.json
with what Python reads from each, and outputs/ with what Python writes from each in every point format.
The C++ tests must read the same values and write the same bytes.
"""
import contextlib
import hashlib
import json
import os
import shutil
import struct
import sys

import numpy as np

sys.path.insert(0, os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")))
from mapbarber import formats  # noqa: E402

ROOT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tests", "golden", "formats")
INPUTS, OUTPUTS = os.path.join(ROOT, "inputs"), os.path.join(ROOT, "outputs")
rng = np.random.default_rng(20261118)


def put(name, data):
    with open(os.path.join(INPUTS, name), "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode())


def make_inputs():
    # PCD binary: an array field, a uint64, organized 4 x 3, a viewpoint
    dtype = np.dtype([("x", "<f4"), ("y", "<f4"), ("z", "<f4"), ("intensity", "<f4"), ("normal", "<f4", (3,)),
                      ("label", "<u2"), ("stamp", "<u8")])
    table = np.zeros(12, dtype)
    for name in ("x", "y", "z", "intensity"):
        table[name] = rng.normal(0, 20, 12).astype(np.float32)
    table["normal"] = rng.normal(0, 1, (12, 3)).astype(np.float32)
    table["label"] = rng.integers(0, 300, 12)
    table["stamp"] = rng.integers(0, 2 ** 62, 12, dtype=np.uint64)
    header = ("# .PCD v0.7\nVERSION 0.7\nFIELDS x y z intensity normal label stamp\nSIZE 4 4 4 4 4 2 8\n"
              "TYPE F F F F F U U\nCOUNT 1 1 1 1 3 1 1\nWIDTH 4\nHEIGHT 3\nVIEWPOINT 1 2 3 1 0 0 0\nPOINTS 12\nDATA binary\n")
    put("organized.pcd", header.encode() + table.tobytes())
    # PCD ascii: upper-case names, float64, an int8 pair, comments, no VIEWPOINT
    rows = ["0.5 -1.25 3.0 0.1 -3 4", "1e3 2.5e-3 -7 0.75 127 -128   # trailing comment", "", "-0.0 0 1 1 0 1",
            "3.14159265358979 2.718281828459045 1.4142135623730951 0.5 5 -5", "10 20 30 40 1 2"]
    put("ascii.pcd", "# a comment\nVERSION .7\nFIELDS X Y Z intensity pair\nSIZE 8 8 8 4 1\nTYPE F F F F I\n"
                     "COUNT 1 1 1 1 2\nWIDTH 5\nHEIGHT 1\nPOINTS 5\nDATA ascii\n" + "\n".join(rows) + "\n")
    # PLY ascii with a face element, little endian with a label, big endian
    put("faces.ply", "ply\nformat ascii 1.0\ncomment made by hand\nelement vertex 4\nproperty float x\nproperty float y\n"
                     "property float z\nproperty uchar red\nproperty uchar green\nproperty uchar blue\nelement face 1\n"
                     "property list uchar int vertex_indices\nend_header\n0 0 0 255 0 0\n1 0 0 0 255 0\n0 1 0 0 0 255\n"
                     "0.25 0.25 1.5 10 20 30\n3 0 1 2\n")
    little = np.zeros(5, np.dtype([("x", "<f8"), ("y", "<f8"), ("z", "<f8"), ("label", "<u2"), ("instance", "<i4")]))
    for name in "xyz":
        little[name] = rng.normal(1000, 50, 5)
    little["label"], little["instance"] = [10, 40, 40, 72, 0], [1, 0, -1, 7, 2]
    put("labeled_le.ply", ("ply\nformat binary_little_endian 1.0\nelement vertex 5\nproperty double x\nproperty double y\n"
                           "property double z\nproperty ushort label\nproperty int instance\nelement face 0\n"
                           "property list uchar int vertex_indices\nend_header\n").encode() + little.tobytes())
    big = np.zeros(3, np.dtype([("x", ">f4"), ("y", ">f4"), ("z", ">f4"), ("intensity", ">f4"), ("s", ">i2")]))
    for name in ("x", "y", "z", "intensity"):
        big[name] = rng.normal(0, 3, 3)
    big["s"] = [-300, 0, 300]
    put("big_endian.ply", ("ply\nformat binary_big_endian 1.0\nelement vertex 3\nproperty float x\nproperty float y\n"
                           "property float z\nproperty float intensity\nproperty short s\nend_header\n").encode() + big.tobytes())
    # text
    put("plain.xyz", "1 2 3\n4,5,6\n7;8;9\nnot a point\n1 2\na b c\n-1.5e2 +2 .25\n123456.789012345 -0.000001 1\n")
    put("rgb255.txt", "0 0 0 255 128 0\n1 1 1 0 0 0\n2.5 -1 3 12 34 56\n")
    put("rgb01.csv", "0,0,0,1,0.5,0\n1,1,1,0.25,0.75,0.002\n123456.789,-7.25,1e-7,0,0,1\n")
    put("named.txt", "# x y z red green blue label instance\n0 0 0 1 2 3 10 0\n1.5 2.5 3.5 255 0 128 40 7\n"
                     "-1 -2 -3 0 0 0 70000 5\n")
    put("mixed.xyz", "0 0 0 10 20 30\n1 1 1\n2 2 2 40 50 60\n")
    # raw scans
    put("scan.bin", rng.normal(0, 30, 24).astype("<f4").tobytes())         # 6 x (x y z i)
    put("scan.pcd.bin", rng.normal(0, 30, 20).astype("<f4").tobytes())     # 4 x (x y z i ring)
    put("three.bin", rng.normal(0, 30, 21).astype("<f4").tobytes())        # 7 x (x y z)
    # arrays
    for name, dtype, rows in (("points64.npy", "<f8", 5), ("points32.npy", "<f4", 4), ("points_be.npy", ">f8", 3)):
        with open(os.path.join(INPUTS, name), "wb") as f:
            np.save(f, rng.normal(0, 10, (rows, 3)).astype(dtype))
    # labels
    packed = (np.array([0, 10, 40, 252, 65535], np.uint32) | (np.array([0, 1, 2, 3, 65535], np.uint32) << 16))
    put("frame.label", packed.astype("<u4").tobytes())
    with open(os.path.join(INPUTS, "classes.npy"), "wb") as f:
        np.save(f, np.array([1, 40, 70000, -1], np.int64))
    put("classes.txt", "1 2.7\n3 -4\n")


def describe(path):
    xyz, table = formats.read_cloud(path)
    out = {"xyz": xyz.tolist(), "fields": None, "rows": None, "pcd": None, "ply": None}
    if table is not None:
        out["fields"] = [[name, table.dtype[name].base.str[1:], int(np.prod(table.dtype[name].shape)) or 1]
                         for name in table.dtype.names]
        out["rows"] = [[float(v) for name in table.dtype.names for v in np.ravel(row[name])] for row in table]
        meta = table.dtype.metadata or {}
        out["pcd"] = meta.get("pcd")
        out["ply"] = (meta.get("ply") or {}).get("elements") if "ply" in meta else None
    return xyz, table, out


def main():
    shutil.rmtree(ROOT, ignore_errors=True)
    os.makedirs(INPUTS)
    os.makedirs(OUTPUTS)
    make_inputs()
    expected = {"clouds": {}, "labels": {}}
    for name in sorted(os.listdir(INPUTS)):
        path = os.path.join(INPUTS, name)
        if name.endswith(".label") or name.startswith("classes."):
            cls, inst = formats.read_label_file(path)
            expected["labels"][name] = {"cls": cls.tolist(), "inst": inst.tolist()}
            if name.endswith(".label"):
                formats.write_label_file(os.path.join(OUTPUTS, name), cls, inst)
            continue
        xyz, table, info = describe(path)
        info["outputs"] = {}
        for ext in (".pcd", ".ply", ".xyz", ".csv", ".bin", ".npy"):
            target = os.path.join(OUTPUTS, name.replace(".", "_") + ext)
            try:
                formats.save_cloud(target, xyz, table)
                info["outputs"][ext] = os.path.basename(target)
            except Exception as error:  # noqa: BLE001 - recorded so C++ must fail too
                info["outputs"][ext] = {"error": f"{type(error).__name__}: {error}"}
        count = len(xyz)
        cls, inst = (np.arange(count) % 7 * 3).astype(np.uint16), (np.arange(count) % 3).astype(np.uint32)
        labeled = formats.with_labels(xyz, table, cls, inst)
        target = os.path.join(OUTPUTS, name.replace(".", "_") + ".labeled.pcd")
        formats.save_cloud(target, xyz, labeled)
        info["labeled"] = os.path.basename(target)
        expected["clouds"][name] = info
    with open(os.path.join(ROOT, "expected.json"), "w") as f:
        json.dump(expected, f, indent=1)
    print(f"{len(expected['clouds'])} point files, {len(expected['labels'])} label files -> {ROOT}")


if __name__ == "__main__":
    main()


# ---- frame sequences and poses (tests/golden/frames)

FRAMES = os.path.join(os.path.dirname(ROOT), "frames")


def scan(path, count=5):
    rng.normal(0, 10, count * 4).astype("<f4").tofile(path)


def make_sequences():
    from mapbarber import frames
    shutil.rmtree(FRAMES, ignore_errors=True)
    out = {"sequences": {}, "pose_files": {}, "name_times": {}, "natural_order": None}
    # KITTI odometry: velodyne/, 12-number poses in the camera frame, calib.txt with Tr
    odo = os.path.join(FRAMES, "odometry", "08")
    os.makedirs(os.path.join(odo, "velodyne"))
    for i in range(4):
        scan(os.path.join(odo, "velodyne", f"{i:06d}.bin"))
    tr = "Tr: 4.276802385584e-04 -9.999672484946e-01 -8.084491683471e-03 -1.198459927713e-02 " \
         "-7.210626507497e-03 8.081198471645e-03 -9.999413164504e-01 -5.403984729748e-02 " \
         "9.999738645903e-01 4.859485810390e-04 -7.206933692422e-03 -2.921968648686e-01\n"
    with open(os.path.join(odo, "calib.txt"), "w") as f:
        f.write("P0: 7.18 0 6.07 0 0 7.18 1.85 0 0 0 1 0\n" + tr)
    with open(os.path.join(odo, "poses.txt"), "w") as f:
        for i in range(5):
            yaw = 0.05 * i
            f.write(" ".join(f"{v:.9e}" for v in [np.cos(yaw), 0, np.sin(yaw), 0.1 * i, 0, 1, 0, -0.01 * i,
                                                  -np.sin(yaw), 0, np.cos(yaw), 1.5 * i]) + "\n")
    # KITTI raw: velodyne_points/data, oxts/data, calib_imu_to_velo.txt one folder up
    day = os.path.join(FRAMES, "raw", "2011_09_26")
    drive = os.path.join(day, "2011_09_26_drive_0001_sync")
    os.makedirs(os.path.join(drive, "velodyne_points", "data"))
    os.makedirs(os.path.join(drive, "oxts", "data"))
    for i in range(3):
        scan(os.path.join(drive, "velodyne_points", "data", f"{i:010d}.bin"))
        with open(os.path.join(drive, "oxts", "data", f"{i:010d}.txt"), "w") as f:
            f.write(" ".join(str(v) for v in [49.011 + 1e-5 * i, 8.4227 + 2e-5 * i, 112.8 + 0.1 * i, 0.03, -0.01 * i,
                                              1.2 + 0.02 * i] + [0.0] * 24) + "\n")
    with open(os.path.join(day, "calib_imu_to_velo.txt"), "w") as f:
        f.write("calib_time: x\nR: 9.999976e-01 7.553071e-04 -2.035826e-03 -7.854027e-04 9.998898e-01 -1.482298e-02 "
                "2.024406e-03 1.482454e-02 9.998881e-01\nT: -8.086759e-01 3.195559e-01 -7.997231e-01\n")
    # timestamped frames between TUM poses
    tum = os.path.join(FRAMES, "tum")
    os.makedirs(tum)
    for stamp in ("1700000000.100000", "1700000000.350000", "1700000000.600000"):
        scan(os.path.join(tum, f"{stamp}.bin"))
    with open(os.path.join(tum, "poses.tum"), "w") as f:
        f.write("# timestamp tx ty tz qx qy qz qw\n")
        for i in range(4):
            t = 1700000000.0 + 0.25 * i
            q = [0, 0, np.sin(0.2 * i / 2), np.cos(0.2 * i / 2)]
            f.write(f"{t:.6f} {i * 1.0} {i * 0.5} 0 " + " ".join(f"{v:.12f}" for v in q) + "\n")
    # named csv columns, natural sorting, .pcd frames (labels beside them)
    csv = os.path.join(FRAMES, "csv")
    os.makedirs(csv)
    for name in ("frame_10.pcd", "frame_2.pcd", "Frame_1.pcd"):
        formats.save_cloud(os.path.join(csv, name), rng.normal(0, 5, (6, 3)))
    with open(os.path.join(csv, "poses.csv"), "w") as f:
        f.write("time,x,y,z,roll,pitch,yaw\n")
        for i in range(12):
            f.write(f"{i},{0.3 * i},{-0.2 * i},{0.01 * i},{0.001 * i},{-0.002 * i},{0.05 * i}\n")
    # 16-number poses, more poses than frames, no times
    mat = os.path.join(FRAMES, "matrix")
    os.makedirs(os.path.join(mat, "velodyne"))
    for i in range(3):
        scan(os.path.join(mat, "velodyne", f"{i:06d}.bin"))
    with open(os.path.join(mat, "trajectory.txt"), "w") as f:
        for i in range(5):
            m = np.eye(4)
            m[:3, :3] = frames._rotation_rpy(0.01 * i, 0.02 * i, 0.3 * i)
            m[:3, 3] = [i, 2 * i, 0.5]
            f.write(" ".join(f"{v:.12g}" for v in m.ravel()) + "\n")
    for key, folder in (("odometry", odo), ("raw", drive), ("tum", tum), ("csv", csv), ("matrix", mat)):
        sequence = frames.Sequence(folder)
        out["sequences"][key] = {
            "folder": os.path.relpath(folder, FRAMES), "names": sequence.names, "layout": sequence.layout,
            "scan_folder": os.path.relpath(sequence.scan_folder, FRAMES), "pose_source": sequence.pose_source,
            "poses": None if sequence.poses is None else np.asarray(sequence.poses).tolist(),
            "label_paths": [os.path.relpath(sequence.label_path(i), FRAMES) for i in range(len(sequence))]}
    for name in ("odometry/08/poses.txt", "tum/poses.tum", "csv/poses.csv", "matrix/trajectory.txt"):
        poses, times = frames.read_poses(os.path.join(FRAMES, name), os.path.join(FRAMES, os.path.dirname(name), "calib.txt"))
        out["pose_files"][name] = {"poses": poses.tolist(), "times": None if times is None else times.tolist()}
    for name in ("000123", "1700000000.350000", "frame_2", "scan_1700000000123", "2024_01_01_12_00_00_123456789",
                 "no digits", "1.5e3", "img_000042_1700000000.5"):
        try:
            out["name_times"][name] = frames.name_time(name)
        except ValueError as error:  # a Python bug: "1.5e3" -> float("1.5.3"); C++ says "no time" instead
            out["name_times"][name] = {"error": str(error)}
    order = ["frame_10.bin", "Frame_1.bin", "frame_2.bin", "a10b2", "a10b10", "a9b99", "B1", "a", "000010", "9"]
    out["natural_order"] = sorted(order, key=frames.natural_key)
    with open(os.path.join(FRAMES, "expected.json"), "w") as f:
        json.dump(out, f, indent=1)
    print(f"{len(out['sequences'])} sequences, {len(out['pose_files'])} pose files -> {FRAMES}")


# ---- octrees (tests/golden/octree)

OCTREE = os.path.join(os.path.dirname(ROOT), "octree")


def make_octrees():
    from mapbarber import octree
    py_root = os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber"))
    shutil.rmtree(OCTREE, ignore_errors=True)
    os.makedirs(os.path.join(OCTREE, "inputs"))
    os.makedirs(os.path.join(OCTREE, "outputs"))
    for source in ("demo/office_octomap.bt", "demo/office_octomap_with_free.bt", "demo/office_color.ot",
                   "demo/broken_truncated.bt", "examples/room.bt"):
        shutil.copy(os.path.join(py_root, source), os.path.join(OCTREE, "inputs"))
    out = {"read": {}, "write": {}}
    for name in sorted(os.listdir(os.path.join(OCTREE, "inputs"))):
        path = os.path.join(OCTREE, "inputs", name)
        try:
            keys, resolution, leaves = octree.read(path, name.rsplit(".", 1)[1])
        except ValueError as error:
            out["read"][name] = {"error": str(error)}
            continue
        keys = np.sort(np.asarray(keys, np.int64))
        np.save(os.path.join(OCTREE, "outputs", name + ".keys.npy"), keys)
        free = 0 if leaves is None else int((np.int64(1) << (3 * leaves.levels[leaves.values <= 0])).sum())
        out["read"][name] = {"resolution": resolution, "occupied": len(keys), "free_cells": free,
                             "tree_id": leaves.tree_id if leaves is not None else "OcTree"}
    # writing: the room's cells, and a small hand-made set with a full 2x2x2 block (pruned) and loose cells
    room = np.load(os.path.join(OCTREE, "outputs", "room.bt.keys.npy"))
    from mapbarber.voxels import pack
    block = np.array([[x, y, z] for x in (0, 1) for y in (0, 1) for z in (0, 1)] + [[5, -3, 2], [-7, 4, -1]])
    for name, keys, resolution in (("room_written.bt", room, 0.05), ("small_written.bt", np.sort(pack(block)), 0.1)):
        octree.write_bt(os.path.join(OCTREE, "outputs", name), keys, resolution)
        np.save(os.path.join(OCTREE, "outputs", name + ".keys.npy"), np.asarray(keys, np.int64))
        out["write"][name] = {"resolution": resolution}
    with open(os.path.join(OCTREE, "expected.json"), "w") as f:
        json.dump(out, f, indent=1)
    print(f"{len(out['read'])} octree files, {len(out['write'])} writes -> {OCTREE}")


if __name__ == "__main__":
    make_sequences()
    make_octrees()


# ---- classes and boxes (tests/golden/labels)

LABELS = os.path.join(os.path.dirname(ROOT), "labels")


def make_labels():
    from mapbarber import boxes
    from mapbarber.labels import FREE_ROLE, ClassList
    shutil.rmtree(LABELS, ignore_errors=True)
    os.makedirs(LABELS)
    out = {"presets": {}, "shades": {}, "roles": {}}
    for preset in ("indoor", "semantickitti", "las", "blank"):
        out["presets"][preset] = ClassList(preset).dumps()
    for number in (1, 2, 3, 7, 10, 40, 255, 1000, 65535):
        from mapbarber.labels import shade
        out["shades"][str(number)] = list(shade(number))
    from mapbarber.labels import guess_role
    for name in ("Road surface", "ground", "moving-car", "Pedestrian", "car", "lane-marking", "unassigned", "pole"):
        out["roles"][name] = guess_role(name)
    custom = ClassList("blank")
    custom.set(5, 'shelf "A" \\ back', (10, 20, 30), FREE_ROLE, True, False)
    custom.set(7, "보행자")
    custom.set(300, "cyclist", role="ignore")
    with open(os.path.join(LABELS, "custom.yaml"), "w", encoding="utf-8") as f:
        f.write(custom.dumps())
    out["custom_reread"] = ClassList.loads(custom.dumps()).dumps()
    config = ("# SemanticKITTI style\nlabels:\n  0 : \"unlabeled\"\n  10: \"car\"\n  40: 'road'\n  80: pole   # comment\n"
              "color_map: # bgr\n  0 : [0, 0, 0]\n  10: [245, 150, 100]\n  40: [255, 0, 255]\n  99: [1, 2, 3]\n"
              "learning_map:\n  0 : 0\n  10: 1\n")
    with open(os.path.join(LABELS, "semantic-kitti.yaml"), "w") as f:
        f.write(config)
    out["config_read"] = ClassList.loads(config).dumps()
    classes = ClassList("semantickitti")
    rows = [{"class": 10, "instance": 3, "center": [12.5, -3.25, -0.875], "size": [4.2, 1.8, 1.5], "yaw": 0.1234567890123,
             "points": 812},
            {"class": 30, "instance": 7, "center": [1, 2, 3], "size": [0.6, 0.6, 1.8], "yaw": 0, "score": 0.42, "left": 5,
             "accepted": True},
            {"class": 7, "instance": 1, "center": [1e-05, 1e16, -0.0], "size": [1.0, 2.0, 3.0], "yaw": -3.14159,
             "key": True, "source": {"format": "kitti", "fields": ["Car", "0.00", "0"], "class": 10,
                                     "geometry": [1.5, 2.5, 3.5, 4.0, 1.8, 1.5, 0.25], "note": "é 한글"}}]
    boxes.save(os.path.join(LABELS, "boxes_written.json"), rows, classes, "000003")
    again = boxes.load(os.path.join(LABELS, "boxes_written.json"))
    boxes.save(os.path.join(LABELS, "boxes_round_trip.json"), again, classes)
    moved = [dict(box) for box in again]
    moved[1]["center"] = [1.5, 2.0, 3.0]
    boxes.save(os.path.join(LABELS, "boxes_moved.json"), moved, classes)
    with open(os.path.join(LABELS, "expected.json"), "w", encoding="utf-8") as f:
        json.dump(out, f, indent=1, ensure_ascii=False)
    print(f"class lists and boxes -> {LABELS}")


if __name__ == "__main__":
    make_labels()


# ---- core algorithms (tests/golden/algo)

ALGO = os.path.join(os.path.dirname(ROOT), "algo")


def street_scene(seed=7):
    """A small street: sloped ground, two cars at different headings, a person, a pole, a wall, a floating
    clump and scattered noise. Returns (xyz, cls, inst)."""
    r = np.random.default_rng(seed)
    parts, cls, inst = [], [], []

    def add(points, number, instance=0):
        parts.append(points)
        cls.append(np.full(len(points), number, np.uint16))
        inst.append(np.full(len(points), instance, np.uint32))

    gx, gy = np.meshgrid(np.arange(-12, 12, 0.16), np.arange(-12, 12, 0.16))
    ground = np.column_stack([gx.ravel(), gy.ravel()]) + r.normal(0, 0.03, (gx.size, 2))
    add(np.column_stack([ground, 0.02 * ground[:, 0] + r.normal(0, 0.01, len(ground))]), 40)

    def box_surface(centre, size, yaw, count):
        local = r.uniform(-0.5, 0.5, (count, 3)) * size
        face = r.integers(0, 5, count)  # four sides and the roof
        for axis, sign in ((0, -0.5), (0, 0.5), (1, -0.5), (1, 0.5)):
            pick = face == (axis * 2 + (sign > 0))
            local[pick, axis] = sign * size[axis]
        local[face == 4, 2] = 0.5 * size[2]
        c, s = np.cos(yaw), np.sin(yaw)
        turned = np.column_stack([c * local[:, 0] - s * local[:, 1], s * local[:, 0] + c * local[:, 1], local[:, 2]])
        return turned + centre

    for number, (centre, yaw) in enumerate(((np.array([4.0, 3.0, 0.08 + 0.78]), 0.35), (np.array([-5.0, -4.0, -0.1 + 0.78]), 1.9)), 1):
        car = box_surface(centre, np.array([4.2, 1.8, 1.5]), yaw, 2500)
        add(car, 10, number)
    angle = r.uniform(0, 2 * np.pi, 600)
    height = r.uniform(0.0, 1.75, 600)
    add(np.column_stack([1.0 + 0.25 * np.cos(angle), -6.0 + 0.25 * np.sin(angle), 0.02 + height]), 30, 3)
    add(np.column_stack([-2.0 + r.normal(0, 0.03, 300), 7.0 + r.normal(0, 0.03, 300), r.uniform(0.0, 4.0, 300)]), 80, 4)
    wy, wz = np.meshgrid(np.arange(-10, 10, 0.1), np.arange(0.1, 3.0, 0.1))
    add(np.column_stack([np.full(wy.size, 11.0) + r.normal(0, 0.01, wy.size), wy.ravel(), wz.ravel()]), 50, 5)
    add(r.normal([0.0, 0.0, 6.0], 0.15, (12, 3)), 0)  # a floating clump
    add(np.column_stack([r.uniform(-12, 12, (40, 2)), r.uniform(-1, 8, 40)]), 0)  # noise
    return np.vstack(parts), np.concatenate(cls), np.concatenate(inst)


def make_algorithms():
    from mapbarber import boxes as box_tools, cloud, convert, labels
    from mapbarber.grid import GridMap
    shutil.rmtree(ALGO, ignore_errors=True)
    os.makedirs(ALGO)
    xyz, cls, inst = street_scene()
    np.save(os.path.join(ALGO, "scene.npy"), xyz)
    np.save(os.path.join(ALGO, "cls.npy"), cls.astype(np.int64))
    np.save(os.path.join(ALGO, "inst.npy"), inst.astype(np.int64))
    out = {"count": len(xyz)}

    def put(name, array):
        np.save(os.path.join(ALGO, name + ".npy"), np.asarray(array))

    keys = convert.points_to_voxels(xyz, 0.1)
    put("voxels", keys)
    grid = convert.voxels_to_grid(keys, 0.1, 0.0, 2.0)
    put("grid_cells", grid.cells.astype(np.int64))
    out["grid"] = {"origin": list(grid.origin), "shape": list(grid.cells.shape)}
    from mapbarber.grid import OCCUPIED, UNKNOWN
    plan = np.full((40, 60), UNKNOWN, np.uint8)
    plan[5, 3:50], plan[5:35, 3], plan[20:22, 20:30] = OCCUPIED, OCCUPIED, OCCUPIED
    for name, yaw in (("walls_square", 0.0), ("walls_turned", 0.3)):
        put(name, convert.grid_to_voxels(GridMap(plan, 0.05, (1.25, -0.5, yaw)), 1.0)[0])
    put("plan", plan.astype(np.int64))
    put("outliers", cloud.statistical_outliers(xyz, 16, 2.0))
    put("sparse", cloud.sparse_points(xyz, 0.3, 4))
    put("downsample", cloud.downsample_surplus(xyz, 0.25))
    put("components", labels.components(xyz, 0.3))
    car_seed = int(np.flatnonzero(inst == 1)[0])
    ground_seed = int(np.flatnonzero(cls == 40)[5000])
    out["car_seed"], out["ground_seed"] = car_seed, ground_seed
    put("cluster_at", labels.cluster_at(xyz, car_seed, 0.3))
    put("small_groups", labels.small_groups(xyz, 0.3, 20))
    groups, winner, purity = labels.vote(convert.point_keys(xyz, 0.5), cls, priority=[10, 30, 80, 50, 40], dominant=[80])
    put("vote_groups", groups), put("vote_winner", winner.astype(np.int64)), put("vote_purity", purity)
    put("plane_at", labels.plane_at(xyz, ground_seed, 1.0, 0.05))
    normal, bend = labels.normals(xyz)
    put("bend", bend)
    put("height", labels.height_above_ground(xyz))
    put("ground", labels.ground(xyz).astype(np.int64))
    put("connected", labels.connected(xyz, car_seed, 0.3, 30.0, 5.0 / 3.0))
    put("connected_plain", labels.connected(xyz, car_seed, 0.3))
    person_seed = int(np.flatnonzero(inst == 3)[100])
    out["person_seed"] = person_seed
    put("connected_person", labels.connected(xyz, person_seed, 0.3, 30.0, 5.0 / 3.0))

    # smart pick, object mode, as LabelTools._connected runs it on the points within reach of a click
    def smart(name, start):
        click = xyz[start] + [0.05, 0.0, 0.0]
        near = np.flatnonzero(np.linalg.norm(xyz - click, axis=1) <= 5.0)
        local = xyz[near]
        seed = int(np.argmin(np.einsum("ij,ij->i", local - click, local - click)))
        height = labels.height_above_ground(local, cell=0.5, slope=15.0, tolerance=0.15)
        flat = np.isfinite(height) & (height <= 0.15)
        part = np.flatnonzero(flat == flat[seed])
        low = np.flatnonzero(flat & (height > 0.05)) if not flat[seed] else np.zeros(0, np.int64)
        found = part[labels.connected(local[part], int(np.searchsorted(part, seed)), 0.3, 30.0, 5.0 / 3.0)]
        picked = labels.with_feet(local, found, low, 0.3)
        put(name + "_near", near), put(name + "_picked", np.sort(near[picked]))
        out[name + "_seed"] = seed

    smart("smart", car_seed)
    smart("smart_person", person_seed)
    smart("smart_pole", int(np.flatnonzero(inst == 4)[150]))
    # boxes: each object, robust (gap 0.2) and plain, plus a car with a few stray points
    fitted = {}
    for number in range(1, 6):
        members = xyz[inst == number]
        robust, plain = box_tools.fit(members, gap=0.2), box_tools.fit(members)
        fitted[str(number)] = {"robust": robust, "plain": plain, "heading": box_tools.heading(members[:, :2])}
    messy = np.vstack([xyz[inst == 1], xyz[inst == 3][:6], [[4.0, 3.0, 4.5]]])
    put("messy", messy)
    put("messy_body", box_tools.body(messy, 0.2).astype(np.int64))
    fitted["messy"] = {"robust": box_tools.fit(messy, gap=0.2), "plain": box_tools.fit(messy), "heading": box_tools.heading(messy[:, :2])}
    out["boxes"] = fitted
    with open(os.path.join(ALGO, "expected.json"), "w") as f:
        json.dump(out, f, indent=1, default=float)
    print(f"street scene of {len(xyz)} points -> {ALGO}")


if __name__ == "__main__":
    make_algorithms()


# ---- benchmark datasets: KITTI object, tracking, raw tracklets, SemanticKITTI / OpenPCDet export (tests/golden/datasets)

DATASETS = os.path.join(os.path.dirname(ROOT), "datasets")
P2_TEXT = "7.215377e+02 0.000000e+00 6.095593e+02 4.485728e+01 0.000000e+00 7.215377e+02 1.728540e+02 2.163791e-01 " \
          "0.000000e+00 0.000000e+00 1.000000e+00 2.745884e-03"
FLAT_TEXT = "1 0 0 0 0 1 0 0 0 0 1 0"
R0_TEXT = "9.999239e-01 9.837760e-03 -7.445048e-03 -9.869795e-03 9.999421e-01 -4.278459e-03 7.402527e-03 4.351614e-03 9.999631e-01"
TILT = np.radians(0.6)
TR = np.array([[0.0, -1.0, 0.0, -0.004], [np.sin(TILT), 0.0, -np.cos(TILT), -0.076], [np.cos(TILT), 0.0, np.sin(TILT), -0.27]])
CAR = "Car 0.00 0 -1.58 587.01 173.33 614.12 200.12 1.65 1.67 3.64 -0.65 1.71 46.70 -1.59"
PEDESTRIAN = "Pedestrian 0.25 1 -2.10 712.40 143.00 810.73 307.92 1.89 0.48 1.20 1.84 1.47 8.41 0.01"
DONT_CARE = "DontCare -1 -1 -10 503.89 169.71 590.61 190.13 -1 -1 -1 -1000 -1000 -1000 -10"


def calib_text(tracking=False):
    tr = " ".join(f"{v:.9e}" for v in TR.ravel())
    if tracking:
        return f"P0: {FLAT_TEXT}\nP1: {FLAT_TEXT}\nP2: {P2_TEXT}\nP3: {FLAT_TEXT}\nR_rect {R0_TEXT}\nTr_velo_cam {tr}\nTr_imu_velo {FLAT_TEXT}\n"
    return f"P0: {FLAT_TEXT}\nP1: {FLAT_TEXT}\nP2: {P2_TEXT}\nP3: {FLAT_TEXT}\nR0_rect: {R0_TEXT}\nTr_velo_to_cam: {tr}\nTr_imu_to_velo: {FLAT_TEXT}\n"


def small_scan(path, seed):
    np.random.default_rng(seed).normal(0, 10, (40, 4)).astype("<f4").tofile(path)


def fake_png(path, width, height):
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + struct.pack(">I", 13) + b"IHDR" + struct.pack(">II", width, height) + b"\x08\x02\x00\x00\x00")


def make_dataset_inputs():
    obj = os.path.join(DATASETS, "kitti_object", "training")
    for sub in ("velodyne", "calib", "label_2", "image_2"):
        os.makedirs(os.path.join(obj, sub))
    for i, rows in enumerate(([CAR, PEDESTRIAN, DONT_CARE], [])):
        name = f"{i:06d}"
        small_scan(os.path.join(obj, "velodyne", name + ".bin"), 100 + i)
        open(os.path.join(obj, "calib", name + ".txt"), "w").write(calib_text())
        open(os.path.join(obj, "label_2", name + ".txt"), "w").write("".join(r + "\n" for r in rows))
    fake_png(os.path.join(obj, "image_2", "000000.png"), 1242, 375)
    trk = os.path.join(DATASETS, "kitti_tracking", "training")
    for sub in ("velodyne/0000", "velodyne/0001", "calib", "label_02", "oxts"):
        os.makedirs(os.path.join(trk, sub))
    rows = []
    for frame in range(3):
        small_scan(os.path.join(trk, "velodyne", "0000", f"{frame:06d}.bin"), 200 + frame)
        rows += [f"{frame} 0 Car 0 0 -1.570796 587.0 173.3 614.1 200.1 1.650000 1.670000 3.640000 {-0.65 + frame * 0.1:.6f} 1.710000 {46.7 - frame:.6f} -1.590000",
                 f"{frame} 1 Pedestrian 1 2 -2.100000 712.4 143.0 810.7 307.9 1.890000 0.480000 1.200000 1.840000 1.470000 8.410000 0.010000",
                 f"{frame} -1 DontCare -1 -1 -10.000000 503.89 169.71 590.61 190.13 -1.000000 -1.000000 -1.000000 -1000.000000 -1000.000000 -1000.000000 -10.000000"]
    small_scan(os.path.join(trk, "velodyne", "0001", "000000.bin"), 300)
    open(os.path.join(trk, "label_02", "0000.txt"), "w").write("".join(r + "\n" for r in rows))
    open(os.path.join(trk, "calib", "0000.txt"), "w").write(calib_text(tracking=True))
    open(os.path.join(trk, "oxts", "0000.txt"), "w").write("".join(
        f"49.01 8.43 {116.4 + i * 0.01} 0.03 0.01 {0.9 + 0.01 * i}" + " 0" * 24 + "\n" for i in range(3)))
    day = os.path.join(DATASETS, "raw", "2011_09_26")
    drive = os.path.join(day, "2011_09_26_drive_0001_sync")
    os.makedirs(os.path.join(drive, "velodyne_points", "data"))
    os.makedirs(os.path.join(drive, "oxts", "data"))
    for i in range(3):
        small_scan(os.path.join(drive, "velodyne_points", "data", f"{i:010d}.bin"), 400 + i)
        open(os.path.join(drive, "oxts", "data", f"{i:010d}.txt"), "w").write(
            " ".join(str(v) for v in [49.011 + 1e-5 * i, 8.4227 + 2e-5 * i, 112.8 + 0.1 * i, 0.03, -0.01 * i, 1.2 + 0.02 * i] + [0.0] * 24) + "\n")
    open(os.path.join(day, "calib_cam_to_cam.txt"), "w").write(
        "calib_time: 09-Jan-2012 13:57:47\ncorner_dist: 9.950000e-02\n" + "".join(
            f"P_rect_0{i}: " + (P2_TEXT if i == 2 else FLAT_TEXT) + "\n" for i in range(4)) +
        f"R_rect_00: {R0_TEXT}\nS_rect_02: 1.242000e+03 3.750000e+02\n")
    open(os.path.join(day, "calib_velo_to_cam.txt"), "w").write(
        "calib_time: x\nR: " + " ".join(f"{v:.9e}" for v in TR[:, :3].ravel()) + "\nT: " + " ".join(f"{v:.9e}" for v in TR[:, 3]) + "\n")
    open(os.path.join(day, "calib_imu_to_velo.txt"), "w").write(
        "calib_time: x\nR: 9.999976e-01 7.553071e-04 -2.035826e-03 -7.854027e-04 9.998898e-01 -1.482298e-02 2.024406e-03 "
        "1.482454e-02 9.998881e-01\nT: -8.086759e-01 3.195559e-01 -7.997231e-01\n")
    poses_xml = "".join(f"""\t\t\t<item>
\t\t\t\t<tx>{10 + i}</tx><ty>2</ty><tz>-1.7</tz><rx>0</rx><ry>0</ry><rz>0.{i}</rz><state>1</state><occlusion>0</occlusion>
\t\t\t\t<occlusion_kf>1</occlusion_kf><truncation>0</truncation><amt_occlusion>0</amt_occlusion>
\t\t\t\t<amt_occlusion_kf>-1</amt_occlusion_kf><amt_border_l>0</amt_border_l><amt_border_r>0</amt_border_r>
\t\t\t\t<amt_border_kf>-1</amt_border_kf>
\t\t\t</item>
""" for i in range(2))
    open(os.path.join(drive, "tracklet_labels.xml"), "w").write(
        '<?xml version="1.0" encoding="UTF-8" standalone="yes" ?>\n<!DOCTYPE boost_serialization>\n'
        '<boost_serialization signature="serialization::archive" version="9">\n<tracklets class_id="0" tracking_level="0" version="0">\n'
        "\t<count>2</count>\n\t<item_version>1</item_version>\n"
        '\t<item class_id="1" tracking_level="0" version="1">\n\t\t<objectType>Car</objectType>\n\t\t<h>1.5</h>\n\t\t<w>1.6</w>\n'
        "\t\t<l>4.0</l>\n\t\t<first_frame>1</first_frame>\n" + '\t\t<poses class_id="2" tracking_level="0" version="0">\n'
        "\t\t\t<count>2</count>\n\t\t\t<item_version>2</item_version>\n" + poses_xml + "\t\t</poses>\n\t\t<finished>1</finished>\n\t</item>\n"
        "\t<item>\n\t\t<objectType>Misc</objectType>\n\t\t<h>1.0</h>\n\t\t<w>0.5</w>\n\t\t<l>0.5</l>\n\t\t<first_frame>0</first_frame>\n"
        "\t\t<poses>\n\t\t\t<count>1</count>\n\t\t\t<item_version>2</item_version>\n\t\t\t<item>\n\t\t\t\t<tx>-3</tx><ty>4</ty><tz>-1.5</tz>"
        "<rx>0</rx><ry>0</ry><rz>1.2</rz><state>1</state><occlusion>2</occlusion><occlusion_kf>0</occlusion_kf><truncation>99</truncation>"
        "<amt_occlusion>0</amt_occlusion><amt_occlusion_kf>-1</amt_occlusion_kf><amt_border_l>0</amt_border_l><amt_border_r>0</amt_border_r>"
        "<amt_border_kf>-1</amt_border_kf>\n\t\t\t</item>\n\t\t</poses>\n\t\t<finished>1</finished>\n\t</item>\n</tracklets>\n</boost_serialization>\n")
    return obj, trk, drive


def calib_json(calib):
    return {key: np.asarray(value, float).tolist() for key, value in calib.items()}


def make_datasets():
    from mapbarber import datasets, export, frames, kitti
    from mapbarber.labels import ClassList
    shutil.rmtree(DATASETS, ignore_errors=True)
    os.makedirs(DATASETS)
    obj, trk, drive = make_dataset_inputs()
    out = {"find": {}, "parts": {}, "sequences": {}, "names": {}, "image_boxes": [], "writes": {}}
    rel = lambda p: os.path.relpath(p, DATASETS) if p else None
    for path in (obj, os.path.join(obj, "velodyne"), trk, os.path.join(trk, "velodyne", "0001"), drive,
                 os.path.join(drive, "velodyne_points"), os.path.join(DATASETS, "raw")):
        found = datasets.find(path)
        out["find"][rel(path)] = None if found is None else {"root": rel(found[1]), "parts": found[2], "chosen": found[3]}
        out["parts"][rel(path)] = datasets.parts(path)
    rows_written = []
    for key, path, preset in (("object", obj, None), ("tracking", datasets.join(trk, "0000"), None),
                              ("tracking_pointed", os.path.join(trk, "velodyne", "0001"), None), ("raw", drive, "semantickitti")):
        seq = datasets.open_sequence(path)
        classes = seq.dataset_classes() or ClassList(preset or "blank")
        resolve = datasets.resolver(classes)
        info = {"path": rel(path.split("::")[0]) + ("::" + path.split("::")[1] if "::" in path else ""),
                "dataset": seq.dataset, "title": seq.title, "layout": seq.layout, "names": seq.names,
                "work_folder": rel(seq.work_folder), "label_path": rel(seq.label_path(0)), "box_path": rel(seq.box_path(0)),
                "class_file": rel(seq.class_file), "pose_source": seq.pose_source,
                "poses": None if seq.poses is None else np.asarray(seq.poses).tolist(),
                "calibration": calib_json(seq.kitti_calibration(0)), "image_size": seq.image_size(0),
                "dataset_classes": None if seq.dataset_classes() is None else seq.dataset_classes().dumps()}
        info["boxes"] = [seq.ground_truth(i, resolve) for i in range(len(seq))]
        info["kept"] = [seq.kept_rows(i) for i in range(len(seq))]
        info["classes_after"] = classes.dumps()
        out["sequences"][key] = info
        if key == "object":
            calib = seq.kitti_calibration(0)
            kitti.write_objects(os.path.join(DATASETS, "object_round_trip.txt"), info["boxes"][0], classes, calib, info["kept"][0], seq.image_size(0))
            moved = [dict(info["boxes"][0][0], center=[info["boxes"][0][0]["center"][0] + 2.0] + info["boxes"][0][0]["center"][1:],
                          yaw=info["boxes"][0][0]["yaw"] + 0.3)] + info["boxes"][0][1:]
            kitti.write_objects(os.path.join(DATASETS, "object_moved.txt"), moved, classes, calib, info["kept"][0], seq.image_size(0))
            kitti.write_objects(os.path.join(DATASETS, "object_no_camera.txt"), moved, classes)
            kitti.write_calibration(os.path.join(DATASETS, "object_calib.txt"), calib)
            for box in info["boxes"][0] + moved:
                out["image_boxes"].append({"box": box, "area": kitti.image_box(box, kitti.rectified(calib), calib)})
        if key == "tracking":
            calib = seq.kitti_calibration()
            rows = [(i, box) for i in range(len(seq)) for box in info["boxes"][i]]
            kept = [(i, tokens) for i in range(len(seq)) for tokens in info["kept"][i]]
            kitti.write_tracking(os.path.join(DATASETS, "tracking_round_trip.txt"), rows, classes, calib, kept)
            rows[3] = (rows[3][0], dict(rows[3][1], center=[c + 0.5 for c in rows[3][1]["center"]]))
            kitti.write_tracking(os.path.join(DATASETS, "tracking_moved.txt"), rows, classes, calib, kept)
        if key == "raw":
            rows = [(i, box) for i in range(len(seq)) for box in info["boxes"][i]]
            kitti.write_tracklets(os.path.join(DATASETS, "tracklets_round_trip.xml"), rows, classes)
            fresh = [(i, {"class": 10, "instance": 7, "center": [1.0 + i, 2.0, -0.5], "size": [4.0, 1.8, 1.5], "yaw": 0.2 * i})
                     for i in range(3)] + [(2, {"class": 30, "instance": 0, "center": [5.0, 5.0, -0.8], "size": [0.6, 0.6, 1.8], "yaw": 0.0})]
            kitti.write_tracklets(os.path.join(DATASETS, "tracklets_fresh.xml"), rows + fresh, classes)
            kitti.write_calibration(os.path.join(DATASETS, "raw_calib.txt"), seq.kitti_calibration())
            # SemanticKITTI and OpenPCDet from the raw drive, with labels made up per point
            folder = os.path.join(DATASETS, "export_semantic")
            def frame_list():
                for i in range(len(seq)):
                    xyz, table = seq.load(i)
                    cls = np.array([[0, 10, 30, 40, 1][(p + i) % 5] for p in range(len(xyz))], np.uint16)
                    inst = np.array([(p % 3) * (cls[p] in (10, 30)) for p in range(len(xyz))], np.uint32)
                    yield seq.names[i], xyz, table["intensity"], cls, inst
            out["writes"]["semantic_frames"] = export.semantic_kitti(folder, frame_list(), classes, seq.poses)
            xyz, table = seq.load(0)
            export.pcdet_points(os.path.join(DATASETS, "pcdet_points.npy"), xyz, table["intensity"])
            export.pcdet_boxes(os.path.join(DATASETS, "pcdet_labels.txt"), info["boxes"][1] + [fresh[0][1], fresh[3][1]], classes)
            out["class_config"] = export.class_config(classes, {0: 7, 10: 30, 30: 3, 40: 60})
    sk = ClassList("semantickitti")
    mapped = [{"class": 30, "instance": 1, "center": [8.0, 1.0, -0.8], "size": [0.6, 0.6, 1.8], "yaw": 0.2},
              {"class": 40, "instance": 2, "center": [8.0, 1.0, -0.8], "size": [0.6, 0.6, 1.8], "yaw": 0.2},
              {"class": 31, "instance": 3, "center": [-5.0, 3.0, -0.6], "size": [1.8, 0.6, 1.7], "yaw": -2.9}]
    kitti.write_objects(os.path.join(DATASETS, "object_mapped.txt"), mapped, sk)
    for name in ("Car", "car", "PEDESTRIAN", "person", "bicyclist", "vehicle.car", "human.pedestrian.child", "road", "Van",
                 "Person (sitting)", "moving-car", "TRUCK_CAB", "nothing like it"):
        out["names"][name] = {t: datasets.target_name(name, t) for t in ("kitti", "semantickitti", "nuscenes", "argoverse2")}
    resolved = ClassList("semantickitti")
    resolve = datasets.resolver(resolved)
    out["resolved"] = [[name, resolve(name)] for name in ("Car", "Pedestrian", "Cyclist", "Tram", "Misc", "Van", "Misc", "TRUCK_CAB", "vehicle.bus.rigid")]
    with open(os.path.join(DATASETS, "expected.json"), "w") as f:
        json.dump(out, f, indent=1)
    print(f"KITTI datasets and exports -> {DATASETS}")


if __name__ == "__main__":
    make_datasets()


# ---- nuScenes: a hand-made dataroot with two scenes, its reading and the Writer's output (tests/golden/nuscenes)

NUSCENES = os.path.join(os.path.dirname(ROOT), "nuscenes")


def _rotation_z(angle):
    return [float(np.cos(angle / 2)), 0.0, 0.0, float(np.sin(angle / 2))]


def make_nuscenes_inputs(root):
    """scene-0061: two samples, ego turned 30° and moving, LiDAR 1.8 m up, one car in both (lidarseg; panoptic for
    the second); scene-0103: one sample with a pedestrian. A camera keyframe and a non-key LiDAR sweep are left out."""
    from mapbarber import nuscenes
    version = os.path.join(root, "v1.0-mini")
    for sub in ("samples/LIDAR_TOP", "sweeps/LIDAR_TOP", "lidarseg/v1.0-mini", "panoptic/v1.0-mini", "maps"):
        os.makedirs(os.path.join(root, sub))
    os.makedirs(version)
    rng = np.random.default_rng(3)
    tables = {name: [] for name in nuscenes.TABLES}
    tables["sensor"] = [{"token": "s-lidar", "channel": "LIDAR_TOP", "modality": "lidar"},
                        {"token": "s-cam", "channel": "CAM_FRONT", "modality": "camera"}]
    tables["calibrated_sensor"] = [{"token": "cs-lidar", "sensor_token": "s-lidar", "translation": [0.9, 0.0, 1.8],
                                    "rotation": _rotation_z(np.pi / 2), "camera_intrinsic": []},
                                   {"token": "cs-cam", "sensor_token": "s-cam", "translation": [1.7, 0.0, 1.5],
                                    "rotation": [0.5, -0.5, 0.5, -0.5], "camera_intrinsic": [[1266.4, 0.0, 816.3], [0.0, 1266.4, 491.5], [0.0, 0.0, 1.0]]}]
    tables["category"] = [{"token": "c-noise", "name": "noise", "description": "", "index": 0},
                          {"token": "c-ped", "name": "human.pedestrian.adult", "description": "Adult — walking", "index": 2},
                          {"token": "c-car", "name": "vehicle.car", "description": "", "index": 17},
                          {"token": "c-road", "name": "flat.driveable_surface", "description": "", "index": 24},
                          {"token": "c-other", "name": "static.other", "description": "", "index": 29}]
    tables["attribute"] = [{"token": "a-parked", "name": "vehicle.parked", "description": ""},
                           {"token": "a-moving", "name": "pedestrian.moving", "description": ""}]
    tables["visibility"] = nuscenes.VISIBILITY
    tables["log"] = [{"token": "log", "logfile": "x", "vehicle": "n015", "date_captured": "2018-07-24", "location": "singapore-onenorth"},
                     {"token": "log2", "logfile": "y", "vehicle": "n008", "date_captured": "2018-08-01", "location": "boston-seaport"}]
    tables["map"] = [{"token": "map", "log_tokens": ["log", "log2"], "category": "semantic_prior", "filename": "maps/one.png"}]
    with open(os.path.join(root, "maps", "one.png"), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\nnot really a map")
    tables["instance"] = [{"token": "i-car", "category_token": "c-car", "nbr_annotations": 2,
                           "first_annotation_token": "a0", "last_annotation_token": "a1"},
                          {"token": "i-ped", "category_token": "c-ped", "nbr_annotations": 1,
                           "first_annotation_token": "a2", "last_annotation_token": "a2"}]
    lidarseg, panoptic = [], []
    for i in range(3):
        scene = "scene" if i < 2 else "scene2"
        tables["ego_pose"].append({"token": f"e{i}", "timestamp": 1532402927647951 + 500000 * i, "rotation": _rotation_z(np.radians(30 + 2 * i)),
                                   "translation": [100.0 + 5 * i, 50.0, 0.0]})
        first, last = (i == 0 or i == 2), (i == 1 or i == 2)
        tables["sample"].append({"token": f"t{i}", "timestamp": 1532402927647951 + 500000 * i, "scene_token": scene,
                                 "prev": "" if first else f"t{i - 1}", "next": "" if last else f"t{i + 1}"})
        name = f"samples/LIDAR_TOP/n015-2018-07-24__LIDAR_TOP__{1532402927647951 + 500000 * i}.pcd.bin"
        tables["sample_data"].append({"token": f"sd{i}", "sample_token": f"t{i}", "ego_pose_token": f"e{i}",
                                      "calibrated_sensor_token": "cs-lidar", "timestamp": 1532402927647951 + 500000 * i,
                                      "fileformat": "pcd", "is_key_frame": True, "height": 0, "width": 0, "filename": name,
                                      "prev": "", "next": ""})
        tables["sample_data"].append({"token": f"cam{i}", "sample_token": f"t{i}", "ego_pose_token": f"e{i}",
                                      "calibrated_sensor_token": "cs-cam", "timestamp": 1532402927647951 + 500000 * i,
                                      "fileformat": "jpg", "is_key_frame": True, "height": 900, "width": 1600,
                                      "filename": f"samples/CAM_FRONT/x{i}.jpg", "prev": "", "next": ""})
        tables["sample_data"].append({"token": f"sweep{i}", "sample_token": f"t{i}", "ego_pose_token": f"e{i}",
                                      "calibrated_sensor_token": "cs-lidar", "timestamp": 1532402927647951 + 500000 * i + 50000,
                                      "fileformat": "pcd", "is_key_frame": False, "height": 0, "width": 0,
                                      "filename": f"sweeps/LIDAR_TOP/s{i}.pcd.bin", "prev": "", "next": ""})
        cloud = np.column_stack([rng.uniform(-20, 20, (300, 3)), rng.uniform(0, 100, 300), rng.integers(0, 32, 300)])
        cloud[:40, :3] = rng.uniform(-1.0, 1.0, (40, 3)) * [2.0, 0.8, 0.7] + [3.0, -4.0, -0.9]  # some points on the car
        cloud.astype(np.float32).tofile(os.path.join(root, name))
        seg = np.where(np.arange(300) % 2 == 0, 24, 17).astype(np.uint8)
        seg[::7] = 0
        seg.tofile(os.path.join(root, "lidarseg", "v1.0-mini", f"sd{i}_lidarseg.bin"))
        lidarseg.append({"token": f"sd{i}", "sample_data_token": f"sd{i}", "filename": f"lidarseg/v1.0-mini/sd{i}_lidarseg.bin"})
        if i == 1:
            inst = np.where(seg == 17, 1 + np.arange(300) % 2, 0)
            np.savez_compressed(os.path.join(root, "panoptic", "v1.0-mini", "sd1_panoptic.npz"),
                                data=(seg.astype(np.uint16) * 1000 + inst).astype(np.uint16))
            panoptic.append({"token": "sd1", "sample_data_token": "sd1", "filename": "panoptic/v1.0-mini/sd1_panoptic.npz"})
    for i in range(2):
        tables["sample_annotation"].append({"token": f"a{i}", "sample_token": f"t{i}", "instance_token": "i-car",
                                            "visibility_token": "4", "attribute_tokens": ["a-parked"],
                                            "translation": [110.0, 55.0, 1.0], "size": [1.9, 4.5, 1.6],
                                            "rotation": _rotation_z(np.radians(75)), "prev": "a0" if i else "",
                                            "next": "a1" if i == 0 else "", "num_lidar_pts": 40, "num_radar_pts": 3})
    tables["sample_annotation"].append({"token": "a2", "sample_token": "t2", "instance_token": "i-ped", "visibility_token": "2",
                                        "attribute_tokens": ["a-moving"], "translation": [112, 48, 1], "size": [0.6, 0.7, 1.8],
                                        "rotation": [1, 0, 0, 0], "prev": "", "next": "", "num_lidar_pts": 5, "num_radar_pts": 0})
    tables["scene"] = [{"token": "scene", "log_token": "log", "nbr_samples": 2, "first_sample_token": "t0",
                        "last_sample_token": "t1", "name": "scene-0061", "description": "Parked car, café on the left"},
                       {"token": "scene2", "log_token": "log2", "nbr_samples": 1, "first_sample_token": "t2",
                        "last_sample_token": "t2", "name": "scene-0103", "description": "Pedestrian"}]
    for name, records in tables.items():
        with open(os.path.join(version, f"{name}.json"), "w") as f:
            json.dump(records, f, indent=0)
    for name, records in (("lidarseg", lidarseg), ("panoptic", panoptic)):
        with open(os.path.join(version, f"{name}.json"), "w") as f:
            json.dump(records, f, indent=0)


def make_nuscenes():
    from mapbarber import datasets, nuscenes
    from mapbarber.labels import ClassList
    shutil.rmtree(NUSCENES, ignore_errors=True)
    root = os.path.join(NUSCENES, "nuscenes")
    make_nuscenes_inputs(root)
    rel = lambda p: os.path.relpath(p, NUSCENES) if p else None
    out = {"find": {}, "parts": {}, "sequences": {}, "writes": {}, "tokens": {}}
    for path in (root, os.path.join(root, "v1.0-mini"), os.path.join(root, "samples")):
        found = datasets.find(path)
        out["find"][rel(path)] = None if found is None else {"root": rel(found[1]), "parts": found[2]}
        out["parts"][rel(path)] = datasets.parts(path)
    for key, path in (("first", root), ("second", datasets.join(root, "v1.0-mini/scene-0103"))):
        nuscenes._cache.clear()
        seq = datasets.open_sequence(path)
        classes = seq.dataset_classes()
        resolve = datasets.resolver(classes)
        info = {"path": key, "dataset": seq.dataset, "title": seq.title, "layout": seq.layout, "names": seq.names,
                "work_folder": rel(seq.work_folder), "label_path": rel(seq.label_path(0)), "box_path": rel(seq.box_path(0)),
                "pose_source": seq.pose_source, "poses": np.asarray(seq.poses).tolist(),
                "globals": [np.asarray(g).tolist() for g in seq.globals], "dataset_classes": classes.dumps()}
        info["boxes"] = [seq.ground_truth(i, resolve) for i in range(len(seq))]
        info["labels"] = [[a.tolist() for a in seq.labels(i)] for i in range(len(seq))]
        info["classes_after"] = classes.dumps()
        out["sequences"][key] = info
    # the Writer: a round trip, an edited box, and a KITTI raw drive written as nuScenes
    nuscenes._cache.clear()
    seq = datasets.open_sequence(root)

    def write(folder, sequence, classes, edit=None, frames=None, scene_name="scene-x"):
        writer = nuscenes.Writer(os.path.join(NUSCENES, folder), classes, sequence, scene_name)
        resolve = datasets.resolver(classes)
        for index in range(len(sequence)):
            xyz, table = sequence.load(index)
            cls, inst = frames(index, len(xyz)) if frames else sequence.labels(index)
            found = sequence.ground_truth(index, resolve)
            if edit:
                found = edit(index, found)
            writer.add(index, sequence.names[index], xyz, table, cls, inst, found,
                       sequence.poses[index] if sequence.poses is not None else np.eye(4))
        result = writer.finish()
        return {"result": list(result), "renamed": sorted(writer.renamed), "unmapped": writer.unmapped}

    classes = seq.dataset_classes()
    out["writes"]["round"] = write("round", seq, classes)

    def edit(index, found):
        if index != 1:
            return found
        moved = dict(found[0], center=[found[0]["center"][0] + 1.0] + found[0]["center"][1:], yaw=found[0]["yaw"] + 0.2)
        fresh = {"class": 24, "instance": 0, "center": [2.0, 3.0, -1.5], "size": [3.0, 3.0, 0.2], "yaw": 0.5}
        other = {"class": 2, "instance": 9, "center": [-4.0, 1.0, -0.7], "size": [0.7, 0.6, 1.8], "yaw": -1.0}
        return [moved, fresh, other]
    out["writes"]["edited"] = write("edited", seq, classes, edit)
    raw = datasets.open_sequence(os.path.join(DATASETS, "raw", "2011_09_26", "2011_09_26_drive_0001_sync"))
    sk = ClassList("semantickitti")

    def made_up(index, count):
        cls = np.array([[0, 10, 30, 40, 1, 52][(p + index) % 6] for p in range(count)], np.uint16)
        inst = np.array([(p % 3) * (cls[p] in (10, 30)) + (1500 if index == 2 and p == 0 else 0) for p in range(count)], np.uint32)
        return cls, inst

    def extra_boxes(index, found):
        return found + [{"class": 10, "instance": 0, "center": [1.0 + index, 2.0, -0.5], "size": [4.0, 1.8, 1.5], "yaw": 0.2 * index},
                        {"class": 52, "instance": 4, "center": [5.0, 5.0, -0.8], "size": [0.6, 0.6, 1.8], "yaw": 0.0}]
    out["writes"]["other"] = write("other", raw, sk, extra_boxes, made_up, raw.title.replace(" ", "-"))
    for parts in (("sample", "scene-x", 0), ("instance", "drive", 10, "single-0-1"), ("category", "vehicle.car"), ("",), ("é", 1)):
        out["tokens"]["/".join(str(p) for p in parts)] = nuscenes._token(*parts)
    with open(os.path.join(NUSCENES, "expected.json"), "w") as f:
        json.dump(out, f, indent=1)
    print(f"nuScenes reading and writing -> {NUSCENES}")


if __name__ == "__main__":
    make_nuscenes()


# ---- automatic 3D box labeling: tracking.py on made-up objects, and the editor's track_boxes / track_again on the
# demo street (tests/golden/tracking)

TRACKING = os.path.join(os.path.dirname(ROOT), "tracking")


def _shell(random, count):
    """Surface points and outward normals of a 4 x 1.8 x 1.5 m box centred on the origin."""
    side, sign = random.integers(0, 3, count), random.choice([-1.0, 1.0], count)
    local, normals = random.uniform([-2, -0.9, -0.75], [2, 0.9, 0.75], (count, 3)), np.zeros((count, 3))
    for axis, half in enumerate((2.0, 0.9, 0.75)):
        pick = side == axis
        local[pick, axis], normals[pick, axis] = half * sign[pick], sign[pick]
    return local, normals


def _seen(points, normals, sensor, limit):
    away = np.asarray(sensor) - points
    away /= np.linalg.norm(away, axis=1, keepdims=True)
    return np.einsum("ij,ij->i", normals, away) > limit


def make_track_cases():
    """{name: (frames, start, start box, start points, Track options, run options)} of made-up moving objects."""
    from mapbarber import boxes
    cases = {}
    random = np.random.default_rng(3)
    local, normals = _shell(random, 2000)
    sensor = (0.0, -9.0, 1.2)
    passing = {}
    for k in range(12):  # a car driving past: first its front is seen, then its side, then its back
        world = local + [-9.0 + 1.5 * k, 0.0, 0.75]
        seen = _seen(world, normals, sensor, 0.6)
        passing[k] = world[seen] + random.normal(0, 0.01, (int(seen.sum()), 3))
    run = {"reach": 2.0, "gap": 0.5}
    cases["passing"] = (passing, 0, boxes.fit(passing[0], cls=10, instance=7, gap=0.5), passing[0], {"gap": 0.5}, run)
    cases["passing_middle"] = (passing, 6, boxes.fit(passing[6], cls=10, instance=3, gap=0.5), passing[6], {"gap": 0.5}, run)
    cases["passing_back"] = (dict(sorted(passing.items(), reverse=True)), 9, boxes.fit(passing[9], cls=10, instance=3, gap=0.5),
                             passing[9], {"gap": 0.5, "margin": 0.25, "fixed": True}, dict(run, directions=(1,)))
    walking = {}
    for k in range(5):  # a walker, wider at every second step
        spread = 0.25 + 0.15 * (k % 2)
        walking[k] = random.uniform([-spread, -0.25, 0.0], [spread, 0.25, 1.7], (300, 3)) + [3.0 + 0.4 * k, 1.0, 0.0]
    cases["walking"] = (walking, 0, boxes.fit(walking[0], cls=30, instance=2), walking[0], {"rigid": False}, {"gap": 0.3})
    local, _ = _shell(random, 1500)
    bush = random.uniform([2.1, -0.5, 0.0], [2.5, 0.5, 1.2], (150, 3))
    standing = {k: np.vstack([local + [0.0, 0.0, 0.75], bush]) for k in range(5)}  # a parked car beside a bush
    standing[2] = np.vstack([standing[2], [[0.0, 0.0, 2.2], [0.1, 0.0, 2.25], [0.0, 0.1, 2.3]]])
    start = boxes.fit(local + [0, 0, 0.75], cls=10, instance=1, gap=0.3)
    cases["bush"] = (standing, 0, start, local + [0, 0, 0.75], {"gap": 0.3, "aside": bush}, {"gap": 0.3})
    wall = np.column_stack([random.uniform(-12, 12, 3000), np.full(3000, 1.15), random.uniform(0, 3, 3000)])
    by_wall = {k: np.vstack([local + [0.3 * k, 0, 0.75], wall]) for k in range(4)}  # along a wall: merged groups
    cases["wall"] = (by_wall, 0, boxes.fit(by_wall[0][:1500], cls=10, instance=1), by_wall[0][:1500], {}, {"trust": 0.0})
    leaving = {0: local + [5, 5, 0.75], 1: local + [5.8, 5.1, 0.75], 2: random.uniform([-20, -20, 0], [-10, -10, 2], (200, 3)),
               3: local + [7.4, 5.3, 0.75]}  # gone in frame 2: the track ends there
    cases["leaving"] = (leaving, 0, boxes.fit(leaving[0], cls=10, instance=1, gap=0.5), leaving[0], {}, {})
    return cases


def make_tracking():
    import copy
    from mapbarber import boxes, tracking
    from headless_labeling import Headless
    demo = os.path.join(os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")), "demo", "drive")
    shutil.rmtree(TRACKING, ignore_errors=True)
    os.makedirs(os.path.join(TRACKING, "cases"))
    plain = lambda box: {key: box[key] for key in ("center", "size", "yaw")}
    out = {"iou": [], "extent": [], "thin": {}, "register": [], "cases": {}, "street": {}}
    random = np.random.default_rng(11)
    for n in range(40):
        one = {"center": random.uniform(-1, 1, 3).tolist(), "size": random.uniform(0.5, 4, 3).tolist(), "yaw": float(random.uniform(-4, 4))}
        other = {"center": random.uniform(-2, 2, 3).tolist(), "size": random.uniform(0.5, 4, 3).tolist(), "yaw": float(random.uniform(-4, 4))}
        if n % 10 == 0:
            other = dict(one, yaw=one["yaw"] + (np.pi if n % 20 else 0.0))
        out["iou"].append([one, other, tracking.iou(one, other)])
    cases = make_track_cases()
    for name, (frames, start, box, points, options, run) in cases.items():
        track = tracking.Track(box, points, **options)
        track.run(list(frames), start, lambda frame: (np.arange(len(frames[frame])), frames[frame]), **run)
        order = list(frames)
        np.save(os.path.join(TRACKING, "cases", name + ".npy"), np.vstack([frames[k] for k in order]))
        np.save(os.path.join(TRACKING, "cases", name + ".start.npy"), points)
        if "aside" in options:
            np.save(os.path.join(TRACKING, "cases", name + ".aside.npy"), options["aside"])
        out["cases"][name] = {
            "order": order, "counts": [len(frames[k]) for k in order], "start": start, "box": dict(plain(box), **{"class": box["class"], "instance": box["instance"]}),
            "options": {k: v for k, v in options.items() if k != "aside"}, "run": run,
            "found": {str(k): {"pose": r["pose"].tolist(), "ids": r["ids"].tolist(), "iou": r["iou"], "fitness": r["fitness"], "score": r["score"],
                               "left": r["left"], "merged": r["merged"], "believed": bool(r["believed"])} for k, r in track.results.items()},
            "boxes": {str(k): plain(track.box_in(k)) for k in track.poses},
            "extents": {str(k): [v.tolist() for v in e] for k, e in track.extents.items()}}
    frames = cases["passing"][0]
    turned = dict(cases["passing"][2], yaw=0.4)
    out["extent"] = [plain(turned), plain(tracking.extent(turned, frames[3]))]
    thinned = tracking.thin(frames[3], 0.2)
    out["thin"] = [int(np.flatnonzero((frames[3] == p).all(axis=1))[0]) for p in thinned]
    from mapbarber.labels import normals
    for source, target, reach, limit, shift in ((4, 3, 1.0, None, [-1.2, 0.1, 0.02]), (4, 3, 2.0, 0.2, [-1.2, 0.1, 0.02]),
                                                (5, 3, 1.0, 0.001, [-2.9, -0.1, 0.0]), (9, 2, 1.0, 0.05, [0.0, 0.0, 0.0])):  # the last: too far
        move, fitness, rms = tracking.register(frames[source] + shift, frames[target], normals(frames[target], 12)[0], reach, turn_limit=limit)
        out["register"].append({"source": source, "target": target, "shift": shift, "reach": reach, "limit": limit,
                                "move": move.tolist(), "fitness": fitness, "rms": rms if np.isfinite(rms) else None})

    # the demo street, its start frames labeled from the boxes the scene was made of
    sys.path.insert(0, os.path.join(os.path.dirname(demo), "..", "tools"))
    from make_demo import street_boxes
    street = os.path.join(TRACKING, "street")
    shutil.copytree(os.path.join(demo, "velodyne"), os.path.join(street, "velodyne"))
    for name in ("poses.txt", "labels.yaml"):
        shutil.copy(os.path.join(demo, name), street)
    from mapbarber import datasets, formats
    sequence = datasets.open_sequence(street)
    numbers = {}
    for index in (0, 5, 15):  # 0: all that stands near; 5: the walker again; 15: a parked car and the car driving up
        xyz, _ = sequence.load(index)
        pose = sequence.poses[index]
        world = xyz @ pose[:3, :3].T + pose[:3, 3]
        cls, inst, made = np.zeros(len(xyz), np.uint16), np.zeros(len(xyz), np.uint32), []
        for x0, x1, y0, y1, z0, z1, kind in street_boxes(index):
            if kind not in (4, 5, 7, 8) or (index == 5 and kind != 7) or (index == 15 and not (kind == 8 or x0 == 31)):
                continue
            mine = np.all((world >= np.array([x0, y0, max(z0, 0.16)]) - 0.06) & (world <= np.array([x1, y1, z1]) + 0.06), axis=1)
            if mine.sum() < 10:
                continue
            number = numbers.setdefault((kind, 0 if kind in (7, 8) else x0), len(numbers) + 1)
            cls[mine], inst[mine] = kind, number
            made.append(dict(boxes.fit(xyz[mine], cls=kind, instance=number, gap=0.5), key=True))
        os.makedirs(os.path.dirname(sequence.label_path(index)), exist_ok=True)
        os.makedirs(os.path.dirname(sequence.box_path(index)), exist_ok=True)
        formats.write_label_file(sequence.label_path(index), cls, inst)
        from mapbarber.labels import ClassList
        boxes.save(sequence.box_path(index), made, ClassList.load(sequence.class_file), sequence.names[index])

    def state(head):
        return {"said": [str(head.said), head.said.values],
                "boxes": {str(k): copy.deepcopy(head._boxes_of(k)) for k in head.frame_ids},
                "labels": {str(k): {"labeled": np.flatnonzero(head.frame(k)[0]).tolist(),
                                    "cls": head.frame(k)[0][head.frame(k)[0] > 0].tolist(), "inst": head.frame(k)[1][head.frame(k)[0] > 0].tolist(),
                                    "pending": np.flatnonzero(head.frame(k)[2]).tolist()} for k in head.frame_ids}}

    shown = list(range(16))
    for name, direction in (("forwards", 1), ("backwards", -1)):
        head = Headless(street, shown)
        head.track_boxes(direction)
        out["street"][name] = state(head)
    head = Headless(street, shown)
    head.track_boxes(1)
    walker = next(n for (kind, _), n in numbers.items() if kind == 7)
    at = next(i for i, box in enumerate(head._boxes_of(9)) if box["instance"] == walker)
    box = head.box_store[9][at]  # corrected by hand in the middle: carried both ways
    box["size"], box["yaw"] = [0.7, 0.6, 1.7], box["yaw"] + 0.1
    head.active_box = (9, at)
    head.track_again()
    out["street"]["again"] = dict(state(head), frame=9, instance=walker)
    head = Headless(street, shown[3:5])
    head.track_boxes(1)
    out["street"]["nothing"] = state(head)
    with open(os.path.join(TRACKING, "expected.json"), "w") as f:
        json.dump(out, f)
    for name in ("forwards", "backwards", "again", "nothing"):
        print("  street", name, out["street"][name]["said"], {k: len(v) for k, v in out["street"][name]["boxes"].items()})
    for name, case in out["cases"].items():
        print("  case", name, {k: (len(v["ids"]), round(v["score"], 3), v["merged"]) for k, v in case["found"].items()})
    print(f"tracking -> {TRACKING}")


if __name__ == "__main__":
    make_tracking()


# ---- labeling by hand: the editor's own functions called one after the other on the demo street (tests/golden/editing)

EDITING = os.path.join(os.path.dirname(ROOT), "editing")


class _Matrix:
    def __init__(self, values):
        self.values = values

    def GetElement(self, row, column):
        return float(self.values[row, column])


class _View:
    """What scene.Viewport.rectangle_hits asks of VTK, for a camera given by eye, focus and up."""

    def __init__(self, eye, focus, up, width, height, angle=30.0):
        self.eye, self.size, self.angle, self.renderer = np.asarray(eye, float), (width, height), angle, self
        self.ahead = np.asarray(focus, float) - self.eye
        self.ahead /= np.linalg.norm(self.ahead)
        side = np.cross(self.ahead, up)
        side /= np.linalg.norm(side)
        turn = self.turn = np.array([side, np.cross(side, self.ahead), -self.ahead])
        view = np.eye(4)
        view[:3, :3], view[:3, 3] = turn, -turn @ self.eye
        f = 1.0 / np.tan(np.radians(angle) / 2)
        self.matrix = np.array([[f * height / width, 0, 0, 0], [0, f, 0, 0], [0, 0, -1, -0.2], [0, 0, -1, 0]]) @ view

    def ray(self, x, y):
        """Through a screen position (y upwards), from the eye."""
        f = np.tan(np.radians(self.angle) / 2) * 2 / self.size[1]
        side, above, back = self.turn
        way = -back + side * (x - self.size[0] / 2) * f + above * (y - self.size[1] / 2) * f
        return self.eye, way / np.linalg.norm(way)

    def GetSize(self):
        return self.size

    def GetActiveCamera(self):
        return self

    def GetTiledAspectRatio(self):
        return self.size[0] / self.size[1]

    def GetCompositeProjectionTransformMatrix(self, *_):
        return _Matrix(self.matrix)

    def GetPosition(self):
        return self.eye

    def GetDirectionOfProjection(self):
        return self.ahead

    def pixel_angle(self):
        return np.radians(self.angle) / self.size[1]


def make_editing():
    import copy
    from mapbarber.scene import Viewport
    from headless_labeling import Headless, Value
    shutil.rmtree(EDITING, ignore_errors=True)
    work = os.path.join(EDITING, "saved")
    shutil.copytree(os.path.join(TRACKING, "street"), work)
    # Only the frames shown have labels: the Python editor numbers new objects past those shown only, and may take the
    # number of an object of another frame; the C++ editor looks at the whole sequence.
    for name in ("000005", "000015"):
        os.remove(os.path.join(work, "labels", name + ".label")), os.remove(os.path.join(work, "boxes", name + ".json"))
    head = Headless(work, [0, 1, 2, 3])
    starts = head.frame_starts
    steps = []

    def split(ids):
        return {str(f): (ids[(ids >= starts[k]) & (ids < starts[k + 1])] - starts[k]).tolist() for k, f in enumerate(head.frame_ids)}

    def step(what, **how):
        """Record the state after an operation; labels as the points that differ from the state before."""
        now = (head.labels.cls.copy(), head.labels.inst.copy(), head.labels.pending.copy())
        before = getattr(step, "before", None)
        differ = np.flatnonzero((now[0] != before[0]) | (now[1] != before[1]) | (now[2] != before[2])) if before else np.zeros(0, int)
        step.before = now
        steps.append({"do": what, "with": how, "selected": split(np.flatnonzero(head.selected)), "changed": split(differ),
                      "cls": now[0][differ].tolist(), "inst": now[1][differ].tolist(), "pending": now[2][differ].tolist(),
                      "boxes": {str(k): copy.deepcopy(head._boxes_of(k)) for k in head.frame_ids}})

    step("start")
    walker, car, pole = [9.2, 5.4, 1.0], [10.0, 3.0, 0.8], [4.1, 6.5, 2.0]
    near = lambda centre, radius: head._near(np.array(centre), radius)
    head.select(near(car, 1.2)); step("select", centre=car, radius=1.2, how="add")
    head.labels.assign(np.flatnonzero(head.labels.cls == 4)[:40], 0, 0)  # room for protection to leave something
    step("clear_some", cls=4, first=40)
    head.select(near(car, 1.5)); step("select", centre=car, radius=1.5, how="add")
    head.select(near(car, 0.6), "remove"); step("select", centre=car, radius=0.6, how="remove")
    head.selection_back(); step("selection_back")
    eye, focus, up = [-12.0, -16.0, 14.0], [12.0, 3.0, 0.5], [0.0, 0.0, 1.0]
    view = _View(eye, focus, up, 1000, 700)
    for front in (False, True):
        a, b = (420.0, 250.0), (640.0, 430.0)
        found = Viewport.rectangle_hits(view, head.cloud.xyz, (a[0], 700 - a[1]), (b[0], 700 - b[1]), front, 0.10)
        head.select(found, "replace")
        step("rectangle", eye=eye, focus=focus, up=up, width=1000, height=700, a=a, b=b, front=front)
    head.assign_selection(6); step("label_selection", number=6)
    head.panel_values["rule"] = "all"
    head.locked_classes = {5}
    head.select(near(pole, 1.5), "replace"); step("select", centre=pole, radius=1.5, how="replace", rule="all", locked=[5])
    head.assign_selection(3); step("label_selection", number=3)
    head.panel_values["rule"], head.panel_values["rule_class"] = "only", 6
    head.assign(near([12.0, 3.0, 0.5], 4.0), 1); step("label", centre=[12.0, 3.0, 0.5], radius=4.0, number=1, rule="only", rule_class=6)
    head.panel_values["rule"], head.locked_classes = "unlabeled", set()
    head.hidden_classes = {1}
    head.select(near([12.0, 3.0, 0.5], 4.0), "replace"); step("select", centre=[12.0, 3.0, 0.5], radius=4.0, how="replace", rule="unlabeled", locked=[], hidden=[1])
    head.hidden_classes = set()
    for mode, centre in (("object", walker), ("object", [31.2, -3.0, 0.9]), ("plane", [6.0, 7.0, 1.5]), ("surface", [8.0, -7.0, 1.0])):
        at = head.cloud.xyz[np.argmin(((head.cloud.xyz - centre) ** 2).sum(axis=1))]
        head.gap = Value(0.8 if mode == "surface" else 0.3)
        head.select(head.smart_ids(at, mode), "replace", review=False)
        step("smart", mode=mode, point=at.tolist(), gap=head.gap.value(), hidden=[])
    head.stop_bends = Value(True)
    head.panel_values["rule"] = "all"
    at = head.cloud.xyz[np.argmin(((head.cloud.xyz - [10.0, 2.6, 0.9]) ** 2).sum(axis=1))]
    head.select(head.smart_ids(at, "object"), "replace"); step("smart", mode="object", point=at.tolist(), gap=0.8, bend=30.0, rule="all")
    head.assign_selection(4); step("label_selection", number=4)
    head.active_class = 4
    head.min_points = Value(8)
    head.boxes_for_class(); step("boxes_for_class", number=4, min_points=8)
    head.select(near([-5.0, 7.0, 2.0], 2.0), "replace"); step("select", centre=[-5.0, 7.0, 2.0], radius=2.0, how="replace")
    head.split_instances(); step("split_objects", number=4, min_points=8)
    head.label_box_from_selection(); step("box_from_selection")
    head.fit_boxes(); step("boxes_for_objects", min_points=8)
    key, index = 2, 0
    head.active_box = (key, index)
    box = head.box_store[key][index]
    box["size"] = [1.0, 1.0, 1.0]
    head.refit_box(); step("refit", frame=key, box=index)
    head.delete_box(); step("delete_box", frame=key, box=index)
    number = int(head.labels.inst[head.labels.cls == 4].max())
    head.dissolve_instance(number); step("dissolve", object=number)
    head.select(near([-5.0, 7.0, 2.0], 1.0), "replace"); step("select", centre=[-5.0, 7.0, 2.0], radius=1.0, how="replace")
    head.merge_instance(); step("merge")
    ids = near([0.0, 0.0, 0.0], 6.0)
    ids = ids[head.labels.cls[ids] == 0]
    head.labels.assign(ids, 1, pending=True); step("suggest", centre=[0.0, 0.0, 0.0], radius=6.0, number=1)
    head.confirm_pending(); step("accept", score=0.6)
    ids = near([0.0, -7.0, 1.0], 4.0)
    ids = ids[head.labels.cls[ids] == 0]
    head.labels.assign(ids, 3, pending=True); step("suggest", centre=[0.0, -7.0, 1.0], radius=4.0, number=3)
    head.reject_pending(); step("reject")
    head.next_unlabeled(); step("next_unlabeled", gap=head.gap.value(), rule="all")
    head._save_frames()
    shutil.rmtree(os.path.join(work, "velodyne"))
    with open(os.path.join(EDITING, "expected.json"), "w") as f:
        json.dump(steps, f)
    for s in steps:
        print("  ", s["do"], s["with"].get("mode", ""), "selected", sum(map(len, s["selected"].values())), "changed", sum(map(len, s["changed"].values())),
              "boxes", {k: len(v) for k, v in s["boxes"].items()})
    print(f"labeling by hand -> {EDITING}")


# ---- reviewing: labels worth a second look, suggestions from frame to frame and from files, points beside boxes
#      (tests/golden/review)

REVIEW = os.path.join(os.path.dirname(ROOT), "review")


class _NoDialog:
    """Stands in for QProgressDialog."""

    def __init__(self, *_):
        pass

    wasCanceled = setValue = setWindowModality = lambda self, *_: False


def make_review():
    import copy
    import tempfile
    from mapbarber import label_tools
    from headless_labeling import Headless, Value
    label_tools.QtWidgets.QProgressDialog = _NoDialog
    shutil.rmtree(REVIEW, ignore_errors=True)
    os.makedirs(os.path.join(REVIEW, "predicted"))
    work = os.path.join(tempfile.mkdtemp(prefix="mapbarber_review_"), "street")
    shutil.copytree(os.path.join(TRACKING, "street"), work)
    head = Headless(work, [0, 1, 2, 3])
    count = len(head.sequence)
    random = np.random.default_rng(20261214)
    steps = []

    def everything():
        return {index: head.frame(index) if index in head.frame_ids else head._frame_labels(index) for index in range(count)}

    def step(what, **how):
        now = {index: tuple(np.array(part) for part in parts) for index, parts in everything().items()}
        before, changed = getattr(step, "before", now), {}
        for index, (cls, inst, pending) in now.items():
            old = before[index]
            differ = np.flatnonzero((cls != old[0]) | (inst != old[1]) | (pending != old[2]))
            if len(differ):
                changed[str(index)] = {"ids": differ.tolist(), "cls": cls[differ].tolist(), "inst": inst[differ].tolist(), "pending": pending[differ].tolist()}
        step.before = now
        starts = head.frame_starts
        ids = np.flatnonzero(head.selected)
        steps.append({"do": what, "with": how, "changed": changed,
                      "selected": {str(f): (ids[(ids >= starts[k]) & (ids < starts[k + 1])] - starts[k]).tolist() for k, f in enumerate(head.frame_ids)},
                      "boxes": {str(k): copy.deepcopy(head._boxes_of(k)) for k in head.frame_ids}})
        print("  ", what, how, "selected", len(ids), "changed", {k: len(v["ids"]) for k, v in changed.items()})

    step("start")
    # an object with a side that got no label, and a slip of the brush that gave its number to points far off
    car = [box for box in head._boxes_of(0) if box["class"] == 4][0]
    xyz, start = head.cloud.xyz, head.frame_starts
    mine = np.flatnonzero((head.labels.inst == car["instance"]) & (np.arange(len(xyz)) < start[1]))
    far_side = mine[xyz[mine, 0] > np.quantile(xyz[mine, 0], 0.8)]
    head.labels.assign(far_side, 0, 0)
    car["size"] = [float(car["size"][0] * 0.7), car["size"][1], car["size"][2]]
    head.labels.assign(head._near(np.array([6.0, 7.0, 1.5]), 0.4), car["class"], car["instance"])
    step("write", boxes=True)
    head.select_strays(); step("strays")
    head.select_leftovers(); step("leftovers")
    head.take_leftovers(); step("take_leftovers")
    # a patchwork of classes with some noise
    ids = head.cloud.ids()
    free = ids[head.labels.cls[ids] == 0]
    for number, (low, high) in {1: (-6.0, 4.0), 2: (4.0, 7.0), 6: (7.0, 12.0)}.items():
        strip = free[(xyz[free, 0] > low) & (xyz[free, 0] <= high)]
        head.labels.assign(strip[random.random(len(strip)) < 0.7], number)
    some = free[random.random(len(free)) < 0.004]
    head.labels.assign(some, random.choice([1, 2, 3, 6], len(some)).astype(np.uint16))
    step("write")
    head.select_disagreeing(); step("disagreeing")
    head.select_label_islands(); step("islands", gap=head.gap.value(), largest=head.island.value())
    head.select_conflicts(); step("conflicts", radius=head.frame_radius.value())
    head.hidden_classes = {2}
    head.select_conflicts(); step("conflicts", radius=head.frame_radius.value(), hidden=[2])
    head.select_disagreeing(); step("disagreeing", hidden=[2])
    head.hidden_classes = set()
    head.fill_gaps(); step("fill_gaps", radius=head.fill_radius.value())
    head.propagate_frames(); step("propagate", radius=head.frame_radius.value())
    # what a model might have said: a file a frame; one of another length, one frame without
    predicted = os.path.join(REVIEW, "predicted")
    for index, suffix in ((2, ".label"), (5, ".npz"), (6, ".npy"), (7, ".txt"), (8, ".label")):
        name, size = head.sequence.names[index], len(head._frame_labels(index)[0]) - (3 if index == 8 else 0)
        guess = np.where(random.random(size) < 0.5, random.choice([1, 4, 41], size), 0).astype(np.uint16)
        if suffix == ".label":
            guess.astype("<u4").tofile(os.path.join(predicted, name + suffix))
        elif suffix == ".npz":
            np.savez_compressed(os.path.join(predicted, name + suffix), cls=guess, inst=np.zeros(size, np.uint32))
        elif suffix == ".npy":
            np.save(os.path.join(predicted, name + suffix), guess)
        else:
            np.savetxt(os.path.join(predicted, name + suffix), guess, fmt="%d")
    head.load_frame_labels(predicted); step("import")
    steps[-1]["classes"] = {str(number): head.classes.name(number) for number in head.classes.numbers()}
    with open(os.path.join(REVIEW, "expected.json"), "w") as f:
        json.dump(steps, f)
    shutil.rmtree(os.path.dirname(work))
    print(f"reviewing -> {REVIEW}")


@contextlib.contextmanager
def tempfile_path(ending):
    import tempfile
    with tempfile.TemporaryDirectory() as folder:
        yield os.path.join(folder, "written." + ending)


# ---- voxel maps (tests/golden/voxels)

VOXELS = os.path.join(os.path.dirname(ROOT), "voxels")


def make_voxels():
    from mapbarber import convert, formats, labels, octree
    from mapbarber.voxels import pack, unpack
    from headless_labeling import HeadlessVoxels, Value
    shutil.rmtree(VOXELS, ignore_errors=True)
    os.makedirs(os.path.join(VOXELS, "files"))
    random = np.random.default_rng(20261215)
    inputs = os.path.join(OCTREE, "inputs")
    arrays, out = {}, {"files": {}, "steps": []}

    # files written after an edit: free space, values and colours of the source stay where nothing was changed
    for name in ("office_octomap_with_free.bt", "office_color.ot", "room.bt"):
        keys, size, leaves = octree.read(os.path.join(inputs, name), name[-2:])
        cells = unpack(keys)
        gone = keys[(cells[:, 2] > 30) | (random.random(len(keys)) < 0.02)]
        fresh = np.array([[x, y, z] for x in range(16, 24) for y in range(16, 24) for z in range(40, 48)] + [[-40, 7, 3], [300, -2, -9]])
        edited = np.union1d(np.setdiff1d(keys, gone), pack(fresh))
        arrays[name + ".edited"] = edited
        for ending, write in (("bt", octree.write_bt), ("ot", octree.write_ot)):
            for what, cells_of in (("same", keys), ("edited", edited)):
                if name == "room.bt" or what == "edited" or ending == "ot":
                    with tempfile_path(ending) as path:
                        write(path, cells_of, size, leaves)
                        with open(path, "rb") as f:
                            data = f.read()
                        out["files"][f"{name}.{what}.{ending}"] = {"bytes": len(data), "md5": hashlib.md5(data).hexdigest(), "resolution": size}

    # an editing session on the room
    view = _View([3.0, -6.0, 6.5], [3.0, 2.0, 0.6], [0.0, 0.0, 1.0], 1000, 700)
    work = os.path.join(VOXELS, "room.bt")
    shutil.copy(os.path.join(inputs, "room.bt"), work)
    head = HeadlessVoxels(work, view)
    before = {}

    def step(what, **how):
        number = len(out["steps"])
        now = {"map": head.map.occupied, "selected": head.selected.occupied}
        now["cls"] = head.vlabels.get(now["map"])
        old = before.get("state", {"map": np.zeros(0, np.int64), "cls": np.zeros(0, np.uint16)})
        arrays[f"{number}.added"] = np.setdiff1d(now["map"], old["map"]) if before else np.zeros(0, np.int64)
        arrays[f"{number}.removed"] = np.setdiff1d(old["map"], now["map"]) if before else np.zeros(0, np.int64)
        arrays[f"{number}.selected"] = now["selected"]
        labeled = now["cls"] != 0
        arrays[f"{number}.labeled"], arrays[f"{number}.cls"] = now["map"][labeled], now["cls"][labeled]
        before["state"] = now
        out["steps"].append({"do": what, "with": how, "changes": list(head.map.changes()), "visible": int(len(head.visible_keys))})
        print("  ", what, how, "added", len(arrays[f"{number}.added"]), "removed", len(arrays[f"{number}.removed"]),
              "selected", len(now["selected"]), "labeled", int(labeled.sum()))

    def click(tool, x, y, brush=1, ctrl=False, plane=0.0):
        head.brush, head.plane, head.tool = Value(brush), Value(plane), tool
        head._hover = lambda *_: None
        head._click(x, view.size[1] - y, ctrl)
        step("click", tool=tool, x=x, y=y, brush=brush, ctrl=ctrl, plane=plane)

    step("start")
    click("select", 500.0, 420.0, 5)
    click("select", 560.0, 300.0, 9)
    click("select", 505.0, 420.0, 3, ctrl=True)
    head.selection_back(); step("selection_back")
    click("add", 430.0, 380.0, 3)
    click("add", 428.0, 378.0, 5)
    click("add", 40.0, 660.0, 4, plane=0.32)
    click("delete", 610.0, 350.0, 7)
    for front in (True, False):
        head.front_only = Value(front)
        head._rectangle_parts = None
        a, b = (380.0, 250.0), (640.0, 470.0)
        head.hover_actor = type("H", (), {"VisibilityOff": lambda _: None})()
        head.clear_selection()
        head._rectangle((a[0], 700 - a[1]), (b[0], 700 - b[1]), False); step("rectangle", a=a, b=b, front=front)
    head.delete_selection(); step("delete_selection")
    head.undo(); step("undo")
    head.redo(); step("redo")
    head.undo(); step("undo")
    head.slice.on, head.slice.axis, head.slice.at, head.slice.keep = True, 2, 1.013, "below"
    head.filters_changed(); step("slice", on=True, axis=2, at=1.013, keep="below", tilt=[0.0, 0.0], centre=[0.0, 0.0, 0.0])
    click("select", 500.0, 330.0, 5)
    head.slice.tilt, head.slice.centre, head.slice.keep = (20.0, -10.0), np.array([3.0, 2.0, 1.2]), "above"
    head.filters_changed(); step("slice", on=True, axis=2, at=1.013, keep="above", tilt=[20.0, -10.0], centre=[3.0, 2.0, 1.2])
    head.select_all(); step("select_all")
    head.invert_selection(); step("invert")
    head.slice.on = False
    head.ranges.low, head.ranges.high = np.array([1.0, 0.5, 0.2]), np.array([5.0, 3.5, 1.9])
    head.filters_changed(); step("range", on=False, axis=2, at=1.013, keep="above", tilt=[20.0, -10.0], centre=[3.0, 2.0, 1.2], low=[1.0, 0.5, 0.2], high=[5.0, 3.5, 1.9])
    head.box.low, head.box.high = np.array([1.5, 1.0, 0.1]), np.array([2.5, 2.02, 0.83])
    head.box_select(); step("box_select", low=[1.5, 1.0, 0.1], high=[2.5, 2.02, 0.83])
    head.box_fill(); step("box_fill", low=[1.5, 1.0, 0.1], high=[2.5, 2.02, 0.83])
    head.box.low, head.box.high = np.array([1.7, 1.2, 0.1]), np.array([2.2, 1.8, 0.6])
    head.box_delete(); step("box_delete", low=[1.7, 1.2, 0.1], high=[2.2, 1.8, 0.6])
    everywhere = np.full(3, 1e6)
    head.ranges.low, head.ranges.high = -everywhere, everywhere
    head.filters_changed(); step("range", on=False, axis=2, at=1.013, keep="above", tilt=[20.0, -10.0], centre=[3.0, 2.0, 1.2], low=(-everywhere).tolist(), high=everywhere.tolist())
    for size in (1, 60):
        keys, count = head.map.islands(size)
        head.select(keys, "replace"); step("islands", size=size, count=count)
    head.label_mode = True
    head.clear_selection(); step("label_mode")
    head.active_class = 3
    click("label", 500.0, 420.0, 9)
    head.active_class = 5
    click("label", 520.0, 420.0, 15)
    head.protect = Value(False)
    step("protect", on=False)
    click("label", 530.0, 420.0, 5)
    click("label", 500.0, 420.0, 3, ctrl=True)
    head.protect = Value(True)
    step("protect", on=True)
    click("select", 500.0, 400.0, 31)
    head.assign_selection(2); step("label_selection", number=2)
    for mode, bends in (("object", False), ("object", True), ("plane", True), ("surface", True)):
        head.smart_box, head.stop_bends = Value(mode), Value(bends)
        for x, y in ((610.0, 350.0), (300.0, 400.0)):
            head.clear_selection()
            hit = head.pick(*view.ray(x, view.size[1] - y))
            head._smart_click(x, view.size[1] - y, False)
            step("smart", mode=mode, bends=bends, x=x, y=y, flatness=head.flatness.value(), hit=[int(v) for v in hit[0]], said=str(head.said))
    head.select_voxel_class(); step("select_class", number=head.active_class)
    head.undo(); step("undo")
    head.redo(); step("redo")
    centres = {}
    for x in range(20, 1000, 70):
        for y in range(20, 700, 60):
            hit = head.pick(*view.ray(float(x), 700.0 - y))
            centres[f"{x},{y}"] = None if hit is None else [int(v) for v in hit[0]] + [int(hit[1]), int(hit[2])]
    out["picks"] = centres

    # points -> voxels with votes, edits in the map, and back to points
    sequence = os.path.join(TRACKING, "street")
    xyz, table = formats.read_cloud(os.path.join(sequence, "velodyne", "000000.bin"))
    cls, inst = formats.read_label_file(os.path.join(sequence, "labels", "000000.label"), len(xyz))
    cls[(cls == 0) & (xyz[:, 2] < -1.4)] = 1
    cls[(cls == 0) & (random.random(len(cls)) < 0.2)] = 2
    classes = labels.ClassList.load(os.path.join(sequence, "labels.yaml"))
    size, outside = 0.25, cls == 2
    keys, winner, purity = convert.vote_voxels(xyz[~outside], cls[~outside], size, classes)
    from mapbarber.voxels import VoxelMap
    document, votes = VoxelMap(convert.points_to_voxels(xyz[~outside], size), size), labels.VoxelLabels(keys, winner, purity)
    gone, changed = document.occupied[::7], document.occupied[3::11]
    document.apply(add=pack(np.array([[2, 3, 20], [2, 3, 21]])), remove=gone)
    votes.set(changed, 6)
    back = convert.restore(xyz, table, size, document, cls, inst, votes, outside)
    arrays.update({"cloud.cls": cls, "cloud.inst": inst, "vote.keys": keys, "vote.cls": winner, "vote.purity": purity, "map.gone": gone, "map.changed": changed,
                   "back.xyz": back["xyz"].ravel(), "back.cls": back["cls"], "back.inst": back["inst"], "back.intensity": np.asarray(back["table"]["intensity"], np.float32),
                   "mixed": votes.mixed(document.occupied, 0.9)})
    out["convert"] = {"size": size, **{k: back[k] for k in ("relabeled", "relabeled_voxels", "dropped", "added")}}
    np.savez_compressed(os.path.join(VOXELS, "arrays.npz"), **arrays)
    with open(os.path.join(VOXELS, "expected.json"), "w") as f:
        json.dump(out, f, indent=1)
    print(f"{len(out['files'])} octree files, {len(out['steps'])} steps -> {VOXELS}")


# ---- editing points: deleting, filters, cutting, and saving every field of what is left (tests/golden/points)

POINTS = os.path.join(os.path.dirname(ROOT), "points")


def make_points():
    from mapbarber import formats
    from headless_labeling import HeadlessCloud, Value
    shutil.rmtree(POINTS, ignore_errors=True)
    os.makedirs(os.path.join(POINTS, "saved"))
    random = np.random.default_rng(20261216)
    xyz, _ = formats.read_cloud(os.path.join(TRACKING, "street", "velodyne", "000000.bin"))
    cls, inst = formats.read_label_file(os.path.join(TRACKING, "street", "labels", "000000.label"), len(xyz))
    near = np.flatnonzero((np.abs(xyz[:, 0] - 8) < 12) & (np.abs(xyz[:, 1]) < 9))
    table = np.zeros(len(near) + 6, [("x", "<f4"), ("y", "<f4"), ("z", "<f4"), ("intensity", "<f4"), ("ring", "<u2"), ("time", "<f8"), ("label", "<u2"), ("instance", "<u4")])
    for a, axis in enumerate("xyz"):
        table[axis][:-6] = xyz[near, a]
        table[axis][-6:-1] = [[30.0, 31.0, 32.5, 34.0, 36.0], [5.0] * 5, [3.0, 3.5, 4.0, 4.5, 5.0]][a]  # far off: noise
    table["x"][-1] = np.nan  # a hole in an organised cloud
    table["intensity"], table["ring"], table["time"] = random.random(len(table)), random.integers(0, 64, len(table)), 1.7e9 + np.arange(len(table)) * 1e-5
    table["label"][:-6], table["instance"][:-6] = cls[near], inst[near]
    source = os.path.join(POINTS, "cloud.pcd")
    formats.save_cloud(source, np.column_stack([table[a] for a in "xyz"]), table, "pcd")
    view = _View([2.0, -14.0, 9.0], [9.0, 1.0, 0.0], [0.0, 0.0, 1.0], 1000, 700)
    head = HeadlessCloud(source, view)
    arrays, steps, before = {}, [], {}

    def step(what, **how):
        number, now = len(steps), head.cloud.alive.copy()
        old = before.get("alive", now)
        arrays[f"{number}.removed"], arrays[f"{number}.back"] = np.flatnonzero(old & ~now), np.flatnonzero(now & ~old)
        arrays[f"{number}.selected"] = np.flatnonzero(head.selected)
        before["alive"] = now
        steps.append({"do": what, "with": how, "unsaved": head.cloud.removed(), "visible": len(head.visible_ids)})
        print("  ", what, how, "removed", len(arrays[f"{number}.removed"]), "back", len(arrays[f"{number}.back"]), "selected", len(arrays[f"{number}.selected"]),
              "visible", steps[-1]["visible"])

    step("start")
    car = [10.0, 3.0, 0.8]
    head.select(head._near(np.array(car), 1.5)); step("select", centre=car, radius=1.5, how="add")
    head.select(head._near(np.array(car), 0.5), "remove"); step("select", centre=car, radius=0.5, how="remove")
    head.delete_selection(); step("delete_selection")
    head.remove(head._near(np.array([4.1, 6.5, 2.0]), 0.8), "tool_delete"); step("delete", centre=[4.1, 6.5, 2.0], radius=0.8)
    head.undo(); step("undo")
    head.select_outliers(); step("outliers", neighbours=16, ratio=2.0)
    head.delete_selection(); step("delete_selection")
    head.select_sparse(); step("sparse", radius=0.1, minimum=4)
    head.sparse_radius, head.sparse_min = Value(0.25), Value(3)
    head.select_sparse(); step("sparse", radius=0.25, minimum=3)
    head.delete_selection(); step("delete_selection")
    for wanted in (False, True):
        head.select_ground(wanted); step("ground", wanted=wanted, cell=0.5, slope=15.0, tolerance=0.15)
    head.leaf = Value(0.2)
    head.thin_out(); step("thin_out", leaf=0.2)
    for front in (True, False):
        a, b = (420.0, 250.0), (640.0, 430.0)
        head.front_only = Value(front)
        head.clear_selection()
        head._rectangle((a[0], 700 - a[1]), (b[0], 700 - b[1]), False); step("rectangle", a=a, b=b, front=front, tolerance=0.02)
    head.slice.on, head.slice.axis, head.slice.at, head.slice.keep = True, 0, 8.0, "above"
    step("clip", on=True, axis=0, at=8.0, keep="above", tilt=[0.0, 0.0], centre=[0.0, 0.0, 0.0])
    head.select_all(); step("select_all")
    head.slice.tilt, head.slice.centre = (0.0, 25.0), np.array([8.0, 0.0, 0.0])
    head.ranges.low, head.ranges.high = np.array([-50.0, -50.0, -1.5]), np.array([50.0, 50.0, 3.0])
    step("clip", on=True, axis=0, at=8.0, keep="above", tilt=[0.0, 25.0], centre=[8.0, 0.0, 0.0], low=[-50.0, -50.0, -1.5], high=[50.0, 50.0, 3.0])
    head.clear_selection()
    head.select_all(); step("select_all")
    head.invert_selection(); step("invert")
    head.box.set([8.0, 1.0, -1.0], [12.0, 5.0, 1.0])
    head.box_select(); step("box_select", low=[8.0, 1.0, -1.0], high=[12.0, 5.0, 1.0])
    head.box_delete(); step("box_delete", low=[8.0, 1.0, -1.0], high=[12.0, 5.0, 1.0])
    head.slice.on = False
    head.ranges.low, head.ranges.high = np.full(3, -1e6), np.full(3, 1e6)
    step("clip", on=False, axis=0, at=8.0, keep="above", tilt=[0.0, 25.0], centre=[8.0, 0.0, 0.0])
    head.undo(); step("undo")
    head.redo(); step("redo")
    head.box.set([-2.0, -8.0, -3.0], [18.0, 8.0, 4.0])
    head.box_delete_outside(); step("box_delete_outside", low=[-2.0, -8.0, -3.0], high=[18.0, 8.0, 4.0])
    files = {}
    for name in ("left.pcd", "left.ply", "left.xyz", "left.csv", "left.bin", "left.npy"):
        head._write_labeled(os.path.join(POINTS, "saved", name), None)
        files[name] = len(head.cloud)
    np.savez_compressed(os.path.join(POINTS, "arrays.npz"), **arrays)
    with open(os.path.join(POINTS, "expected.json"), "w") as f:
        json.dump({"steps": steps, "files": files, "points": len(table)}, f, indent=1)
    print(f"{len(steps)} steps, {len(files)} files -> {POINTS}")


# ---- 2D occupancy grids (tests/golden/grids)

GRIDS = os.path.join(os.path.dirname(ROOT), "grids")


def make_grids():
    from mapbarber import convert, grid, labels, octree
    from mapbarber.grid import FREE, OCCUPIED, UNKNOWN
    from mapbarber.voxels import unpack
    shutil.rmtree(GRIDS, ignore_errors=True)
    os.makedirs(os.path.join(GRIDS, "inputs"))
    os.makedirs(os.path.join(GRIDS, "saved"))
    random = np.random.default_rng(20261217)

    def give(name, text, pixels=None, image=None):
        with open(os.path.join(GRIDS, "inputs", name), "w") as f:
            f.write(text)
        if pixels is not None:
            grid.write_pgm(os.path.join(GRIDS, "inputs", image), pixels)

    # walls, rooms, soft greys a mapper leaves, and unknown space around
    shades = np.full((90, 130), 205, np.uint8)
    shades[8:80, 10:118] = 254
    shades[8:11, 10:118] = shades[77:80, 10:118] = shades[8:80, 10:13] = shades[8:80, 115:118] = 0
    shades[8:60, 60:62], shades[40:48, 60:62] = 0, 254
    soft = random.random(shades.shape)
    shades[(soft < 0.03) & (shades == 254)] = 240
    shades[(soft > 0.985) & (shades == 254)] = 10
    shades[(soft > 0.97) & (soft < 0.975) & (shades == 0)] = 60
    give("office.yaml", "image: office.pgm  # the picture\nmode: trinary\nresolution: 0.050000\norigin: [-3.25, -2.5, 0.0]\nnegate: 0\noccupied_thresh: 0.65\nfree_thresh: 0.196\n", shades, "office.pgm")
    give("turned.yaml", "image: 'turned #1.pgm'\nresolution: 0.1\norigin: [1.5, -0.75, 0.3]\nnegate: 1\noccupied_thresh: 0.6\nfree_thresh: 0.3\n", 255 - shades[::2, ::2], "turned #1.pgm")
    raw = np.where(shades == 205, 255, np.where(shades < 100, 100, 0)).astype(np.uint8)
    raw[20:24, 20:30] = [0, 10, 19, 20, 50, 65, 66, 80, 100, 101]
    give("raw.yaml", "image: raw.pgm\nmode: raw\nresolution: 0.05\norigin: [0, 0, 0]\nnegate: 0\noccupied_thresh: 0.65\nfree_thresh: 0.196\n", raw, "raw.pgm")
    with open(os.path.join(GRIDS, "inputs", "text.pgm"), "wb") as f:  # ASCII, sixteen grey levels, no description
        f.write(b"P2\n# by hand\n6 4\n15\n" + b"\n".join(b" ".join(str(v).encode() for v in row) for row in random.integers(0, 16, (4, 6))) + b"\n")
    with open(os.path.join(GRIDS, "inputs", "wide.pgm"), "wb") as f:  # two bytes a pixel
        f.write(b"P5 8 5 1000\n" + random.integers(0, 1001, (5, 8)).astype(">u2").tobytes())
    bad = {"no_image.yaml": "resolution: 0.05\n", "zero.yaml": "image: office.pgm\nresolution: 0.0\n", "gone.yaml": "image: nowhere.pgm\nresolution: 0.05\n"}
    for name, text in bad.items():
        give(name, text)
    with open(os.path.join(GRIDS, "inputs", "short.pgm"), "wb") as f:
        f.write(b"P5\n20 20\n255\n" + bytes(100))

    arrays, out = {}, {"read": {}, "steps": [], "angles": [], "shapes": [], "bad": sorted(bad) + ["short.pgm"]}
    for name in ("office.yaml", "office.pgm", "turned.yaml", "raw.yaml", "text.pgm", "wide.pgm"):
        read = grid.load(os.path.join(GRIDS, "inputs", name))
        arrays["read." + name] = read.cells
        out["read"][name] = {"resolution": read.resolution, "origin": list(read.origin), "counts": read.counts()}
        grid.save(os.path.join(GRIDS, "saved", os.path.splitext(name)[0] + "_again.yaml"), read)  # untouched: every grey stays

    def session(name, operations):
        document = grid.load(os.path.join(GRIDS, "inputs", name))
        for what, how in operations:
            before = document.snapshot()
            answer = None
            if what in ("undo", "redo"):
                getattr(document, what)()
            elif what == "info":
                document.resolution, document.origin = how["resolution"], tuple(how["origin"])
            else:
                answer = getattr(document, what)(*how["args"])
            changed = None if what in ("undo", "redo") else document.commit(before)
            number = len(out["steps"])
            arrays[f"{number}.cells"] = document.cells.copy()
            out["steps"].append({"map": name, "do": what, "with": how, "changed": changed, "answer": answer, "resolution": document.resolution,
                                 "origin": list(document.origin), "dirty": document.dirty})
            print("  ", name, what, how, "changed", changed, "answer", answer, "counts", document.counts())
        grid.save(os.path.join(GRIDS, "saved", os.path.splitext(name)[0] + "_edited.yaml"), document)

    session("office.yaml", [
        ("stamp", {"args": [30, 40, 5, OCCUPIED]}), ("stamp", {"args": [1, 2, 4, FREE]}), ("stamp", {"args": [-9, 200, 3, FREE]}),
        ("line", {"args": [[10, 20], [55, 97], 3, OCCUPIED]}), ("line", {"args": [[70, 100], [66, 14], 1, UNKNOWN]}), ("line", {"args": [[5, 5], [5, 5], 2, OCCUPIED]}),
        ("rectangle", {"args": [[60, 70], [50, 90], FREE]}), ("rectangle", {"args": [[-5, -5], [3, 3], OCCUPIED]}),
        ("flood", {"args": [20, 80, UNKNOWN]}), ("flood", {"args": [500, 2, FREE]}), ("undo", {}), ("redo", {}), ("undo", {}),
        ("clear_speckles", {"args": [4]}), ("undo", {}), ("redo", {}),
        ("trim", {"args": []}), ("trim", {"args": []}), ("undo", {}), ("redo", {}),
        ("info", {"resolution": 0.1, "origin": [1.0, 2.0, 0.5]}), ("stamp", {"args": [3, 3, 3, OCCUPIED]})])
    session("turned.yaml", [("line", {"args": [[2, 3], [40, 60], 2, OCCUPIED]}), ("trim", {"args": []}), ("rectangle", {"args": [[1, 1], [8, 4], UNKNOWN]})])
    session("raw.yaml", [("flood", {"args": [40, 30, OCCUPIED]}), ("stamp", {"args": [10, 10, 7, FREE]})])
    for start, end in (((0, 0), (3, 7)), ((5, 5), (1, 9)), ((2, 2), (2, 2)), ((4, 4), (-6, 5)), ((0, 0), (5, 12)), ((9, 1), (2, 3))):
        out["angles"].append([list(start), list(end), [int(v) for v in grid.snap_angle(start, end)]])
        for square in (False, True):
            for centred in (False, True):
                out["shapes"].append([list(start), list(end), square, centred, [[int(v) for v in c] for c in grid.shape_corners(start, end, square, centred)]])
    where = grid.load(os.path.join(GRIDS, "inputs", "turned.yaml"))
    out["places"] = [[r, c, [float(v) for v in where.world(r, c)], [int(v) for v in where.cell_at(*where.world(r, c))]] for r, c in ((0, 0), (10, 3), (44, 64), (-2, 70))]

    # between the kinds of map: walls from cells, also turned; a floor plan from a labeled voxel map
    for name in ("office.yaml", "turned.yaml"):
        arrays["walls." + name], _ = convert.grid_to_voxels(grid.load(os.path.join(GRIDS, "inputs", name)), 0.42)
    keys, size = octree.read_bt(os.path.join(OCTREE, "inputs", "room.bt"))
    height = (unpack(keys)[:, 2] + 0.5) * size
    cls = np.where(height < 0.06, 1, np.where(height > 1.9, 3, 0)).astype(np.uint16)
    classes = labels.ClassList("blank")
    classes.set(1, "floor", role=labels.FREE_ROLE), classes.set(3, "noise", role=labels.IGNORE)
    arrays["plan.keys"], arrays["plan.cls"] = keys, cls
    for number, (low, high, empty) in enumerate(((0.1, 1.5, UNKNOWN), (-1.0, 3.0, FREE))):
        obstacles, free = convert.split_by_role(keys, cls, classes)
        made = convert.voxels_to_grid(obstacles, size, low, high, empty, free)
        arrays[f"plan.{number}"] = made.cells
        out.setdefault("plans", []).append({"low": low, "high": high, "empty": empty, "origin": list(made.origin), "resolution": made.resolution})
    np.savez_compressed(os.path.join(GRIDS, "arrays.npz"), **arrays)
    with open(os.path.join(GRIDS, "expected.json"), "w") as f:
        json.dump(out, f, indent=1)
    print(f"{len(out['read'])} maps, {len(out['steps'])} steps -> {GRIDS}")


if __name__ == "__main__":
    make_editing()


# ---- Argoverse 2: feather files (Apache Arrow IPC) and the logs made of them (tests/golden/argoverse). Needs pyarrow,
# which the Python version only needs for this: PYTHONPATH=<folder with pyarrow> ... make_goldens.py

ARGOVERSE = os.path.join(os.path.dirname(ROOT), "argoverse")


def make_feather_cases(folder):
    """Feather files with every column type the C++ reader takes or skips, in every compression; and what pyarrow reads."""
    import pyarrow as pa
    import pyarrow.feather as feather
    os.makedirs(folder, exist_ok=True)
    rows = 7
    columns = {
        "i8": pa.array([-128, -1, 0, 1, 127, 5, -5], pa.int8()), "u8": pa.array([0, 1, 2, 254, 255, 7, 9], pa.uint8()),
        "i16": pa.array([-32768, -2, 0, 3, 32767, 9, 1], pa.int16()), "u16": pa.array([0, 65535, 1, 2, 3, 4, 5], pa.uint16()),
        "i32": pa.array([-2 ** 31, -3, 0, 4, 2 ** 31 - 1, 8, 2], pa.int32()), "u32": pa.array([0, 2 ** 32 - 1, 1, 2, 3, 4, 5], pa.uint32()),
        "i64": pa.array([-2 ** 63, 315966253660357000, 0, 5, 2 ** 63 - 1, 1, 2], pa.int64()),
        "u64": pa.array([0, 1, 2, 3, 2 ** 62, 5, 6], pa.uint64()),
        "f16": pa.array(np.array([0.0, -0.0, 1.5, -65504.0, 6.1e-5, 3.0e-7, 1000.25], np.float16)),
        "f32": pa.array(np.array([0.1, -2.5, 3.4e38, 1e-40, 7.0, 8.0, 9.0], np.float32)),
        "f64": pa.array([0.1, None, -1e300, 2.0, 5e-324, 6.0, 7.0], pa.float64()),
        "flag": pa.array([True, False, None, True, True, False, True], pa.bool_()),
        "text": pa.array(["a", "", None, "ü한", "x" * 40, "y", "z"], pa.string()),
        "large": pa.array(["one", "two", "three", "", "five", None, "seven"], pa.large_string()),
        "raw": pa.array([b"\x00\x01", b"", b"z", b"q", b"r", b"s", b"t"], pa.binary()),
        "kind": pa.array(["CAR", "BUS", "CAR", "DOG", "CAR", "BUS", "DOG"]).dictionary_encode(),
        "day": pa.array([0, 1, 2, 3, 4, 5, 18000], pa.date32()),
        "stamp": pa.array([0, 1, 2, 3, 4, 5, 6], pa.timestamp("ns")),
        "nested": pa.array([[1, 2], [], None, [3], [4, 5, 6], [7], [8]], pa.list_(pa.int32())),
        "pair": pa.array([{"a": i, "b": str(i)} for i in range(rows)]),
        "after": pa.array(np.arange(rows, dtype=np.float32) * 0.5),
    }
    table = pa.table(columns)
    out = {}
    for name, options in (("lz4", {}), ("zstd", {"compression": "zstd"}), ("plain", {"compression": "uncompressed"}),
                          ("chunks", {"compression": "lz4", "chunksize": 3})):
        feather.write_feather(table, os.path.join(folder, name + ".feather"), **options)
        read = feather.read_table(os.path.join(folder, name + ".feather"))
        assert read.equals(table)
    for name in columns:
        if name in ("nested", "pair"):
            continue
        if name in ("day", "stamp"):
            values = table.column(name).cast(pa.int32() if name == "day" else pa.int64()).to_pylist()
        else:
            values = table.column(name).to_pylist()
        if name == "raw":
            values = [v.decode("latin-1") for v in values]
        if name in ("f16", "f32", "f64"):
            values = [None if v is None else float(v) for v in values]
        out[name] = values
    with open(os.path.join(folder, "damaged.feather"), "wb") as f:  # cut short
        f.write(open(os.path.join(folder, "plain.feather"), "rb").read()[:300])
    with open(os.path.join(folder, "v1.feather"), "wb") as f:
        f.write(b"FEA1" + b"\0" * 60 + b"FEA1")
    return {"rows": rows, "columns": out, "skipped": ["nested", "pair"]}


def make_argoverse_inputs(root):
    import pyarrow as pa
    import pyarrow.feather as feather
    random = np.random.default_rng(20261215)
    logs = {"0c61aea3-3cba-35f3-8971-df42cd5b9b1a": True, "7fab2350-7eaf-3b7e-a39d-6937a4c1bede": False}
    stamps = [315966253660357000, 315966253760357000, 315966253860357000]
    for log, annotated in logs.items():
        folder = os.path.join(root, "val", log)
        lidar = os.path.join(folder, "sensors", "lidar")
        os.makedirs(lidar)
        for k, stamp in enumerate(stamps):
            n = 40 + 7 * k
            xyz = random.uniform(-60, 60, (n, 3)).astype(np.float16)
            columns = {"x": xyz[:, 0], "y": xyz[:, 1], "z": xyz[:, 2], "intensity": random.integers(0, 256, n).astype(np.uint8)}
            if annotated or k != 1:  # one sweep without its laser numbers
                columns["laser_number"] = random.integers(0, 32, n).astype(np.uint8)
            columns["offset_ns"] = random.integers(0, 10 ** 8, n).astype(np.int32)
            options = ({}, {"compression": "zstd"}, {"compression": "uncompressed"})[k]
            feather.write_feather(pa.table(columns), os.path.join(lidar, f"{stamp}.feather"), **options)
        # poses at their own times: each sweep takes the nearest one (a tie goes to the first)
        times = [stamps[0] - 4, stamps[0] + 6, stamps[1] - 50, stamps[1] + 50, stamps[2] + 3]
        turns = [_rotation_z(0.1 * k + (0.3 if annotated else 0.0)) for k in range(len(times))]
        feather.write_feather(pa.table({"timestamp_ns": times, "qw": [t[0] for t in turns], "qx": [0.0] * 5, "qy": [0.0] * 5,
                                        "qz": [t[3] for t in turns], "tx_m": [10.0 * k for k in range(5)],
                                        "ty_m": [1.0 + k for k in range(5)], "tz_m": [0.25] * 5}),
                              os.path.join(folder, "city_SE3_egovehicle.feather"))
        if not annotated:
            continue
        rows = []
        for k, stamp in enumerate(stamps):
            for track, category in (("t-car", "REGULAR_VEHICLE"), ("t-walk", "PEDESTRIAN"), ("t-bus", "BUS")):
                if track == "t-bus" and k == 0:
                    continue  # appears later, so it is numbered after the others
                tilt = _rotation_z(0.2 * k - 0.4)
                rows.append({"timestamp_ns": stamp, "track_uuid": track, "category": category,
                             "length_m": 4.5, "width_m": 1.9, "height_m": 1.6, "qw": tilt[0], "qx": 0.01, "qy": -0.02,
                             "qz": tilt[3], "tx_m": 5.0 + k, "ty_m": -2.0, "tz_m": 0.8, "num_interior_pts": 30 + k})
        rows.append(dict(rows[0], timestamp_ns=stamps[1] + 1, track_uuid="t-ghost"))  # at no sweep's time
        table = pa.table({key: [r[key] for r in rows] for key in rows[0]})
        table = table.set_column(table.schema.get_field_index("category"), "category",
                                 table.column("category").dictionary_encode())
        table = table.set_column(table.schema.get_field_index("track_uuid"), "track_uuid",
                                 table.column("track_uuid").cast(pa.large_string()))
        feather.write_feather(table, os.path.join(folder, "annotations.feather"), chunksize=4)
    os.makedirs(os.path.join(root, "val", "not-a-log", "sensors"))


def make_argoverse():
    from mapbarber import argoverse, datasets
    shutil.rmtree(ARGOVERSE, ignore_errors=True)
    out = {"feather": make_feather_cases(os.path.join(ARGOVERSE, "feather"))}
    root = os.path.join(ARGOVERSE, "av2")
    make_argoverse_inputs(root)
    rel = lambda p: os.path.relpath(p, ARGOVERSE) if p else None
    split = os.path.join(root, "val")
    out["find"], out["parts"], out["sequences"] = {}, {}, {}
    for path in (split, os.path.join(split, "0c61aea3-3cba-35f3-8971-df42cd5b9b1a"), os.path.join(split, "not-a-log"), root):
        found = datasets.find(path)
        out["find"][rel(path)] = None if found is None else {"root": rel(found[1]), "parts": list(found[2]), "chosen": found[3]}
        out["parts"][rel(path)] = datasets.parts(path)
    for key, path in (("first", split), ("second", datasets.join(split, "7fab2350-7eaf-3b7e-a39d-6937a4c1bede"))):
        seq = datasets.open_sequence(path)
        assert isinstance(seq, argoverse.ArgoverseSequence)
        classes = seq.dataset_classes()
        resolve = datasets.resolver(classes)
        info = {"path": key, "dataset": seq.dataset, "title": seq.title, "layout": seq.layout, "names": seq.names,
                "work_folder": rel(seq.work_folder), "label_path": rel(seq.label_path(0)), "box_path": rel(seq.box_path(0)),
                "pose_source": seq.pose_source, "poses": np.asarray(seq.poses).tolist(),
                "globals": [np.asarray(g).tolist() for g in seq.globals], "dataset_classes": classes.dumps()}
        info["boxes"] = [seq.ground_truth(i, resolve) for i in range(len(seq))]
        info["points"] = []
        for i in range(len(seq)):
            xyz, table = seq.load(i)
            info["points"].append({name: table[name].astype(float).tolist() for name in table.dtype.names})
            assert np.array_equal(xyz, np.column_stack([table[a] for a in "xyz"]).astype(np.float64))
        info["labels"] = [[a.tolist() for a in seq.labels(i)] for i in range(len(seq))]
        info["classes_after"] = classes.dumps()
        out["sequences"][key] = info
    with open(os.path.join(ARGOVERSE, "expected.json"), "w") as f:
        json.dump(out, f, indent=1)
    print(f"Argoverse 2 and feather files -> {ARGOVERSE}")


if __name__ == "__main__":
    make_argoverse()


# ---- LAS and LAZ (tests/golden/las): files laspy writes in every point format, what the Python version reads from
# them, and what it writes from them and from other tables. Needs laspy with lazrs, as the Python version does.

LAS = os.path.join(os.path.dirname(ROOT), "las")


def _las_values(las, random, count):
    """Random values within what each field of the point format can hold."""
    six = las.point_format.id >= 6
    limits = {"return_number": 15 if six else 7, "number_of_returns": 15 if six else 7, "classification": 255 if six else 31,
              "scanner_channel": 3}
    for name in las.point_format.dimension_names:
        if name in ("X", "Y", "Z") or name in las.point_format.extra_dimension_names:
            continue
        kind = np.asarray(las[name]).dtype
        if name in limits:
            values = random.integers(1 if "return" in name else 0, limits[name] + 1, count)
        elif name in ("synthetic", "key_point", "withheld", "overlap", "scan_direction_flag", "edge_of_flight_line"):
            values = random.integers(0, 2, count)
        elif name == "scan_angle_rank":
            values = random.integers(-90, 91, count)
        elif name == "scan_angle":
            values = random.integers(-30000, 30001, count)
        elif kind.kind == "f":
            values = random.normal(0, 1000, count)
        else:
            info = np.iinfo(kind)
            values = random.integers(info.min, min(info.max, 2 ** 40) + 1, count, dtype=np.int64)
        las[name] = np.asarray(values).astype(kind)


def make_las_inputs(folder):
    import laspy
    random = np.random.default_rng(20261216)
    count = 23
    for fmt in range(11):
        version = "1.2" if fmt < 4 else "1.3" if fmt < 6 else "1.4"
        header = laspy.LasHeader(point_format=fmt, version=version)
        header.scales = np.array([0.01, 0.01, 0.001] if fmt % 2 else [0.001, 0.002, 0.005])
        header.offsets = np.array([1000.0, -2000.0, 50.0] if fmt % 2 else [0.0, 0.0, 0.0])
        las = laspy.LasData(header)
        las.x = random.uniform(-100, 100, count) + header.offsets[0]
        las.y = random.uniform(-100, 100, count) + header.offsets[1]
        las.z = random.uniform(-10, 30, count) + header.offsets[2]
        _las_values(las, random, count)
        las.write(os.path.join(folder, f"f{fmt}.las"))
        if fmt in (1, 3, 6, 7, 8):
            las.write(os.path.join(folder, f"f{fmt}.laz"))
    # extra bytes: plain, scaled, an array (skipped by the Python version) and a 1.2 file with them
    for version, fmt, name in (("1.4", 6, "extra"), ("1.2", 3, "extra12")):
        header = laspy.LasHeader(point_format=fmt, version=version)
        header.scales, header.offsets = np.array([0.001] * 3), np.array([10.0, 20.0, 0.0])
        header.add_extra_dims([laspy.ExtraBytesParams(name="label", type=np.uint16),
                               laspy.ExtraBytesParams(name="instance", type=np.uint32),
                               laspy.ExtraBytesParams(name="ring", type=np.float32),
                               laspy.ExtraBytesParams(name="big", type=np.int64),
                               laspy.ExtraBytesParams(name="height", type=np.int16, scales=np.array([0.01]), offsets=np.array([1.5])),
                               laspy.ExtraBytesParams(name="normal", type="3f4")])
        las = laspy.LasData(header)
        las.x = random.uniform(0, 30, count) + 10
        las.y = random.uniform(0, 30, count) + 20
        las.z = random.uniform(-3, 3, count)
        _las_values(las, random, count)
        las.label = random.integers(0, 300, count).astype(np.uint16)
        las.instance = random.integers(0, 10 ** 6, count).astype(np.uint32)
        las.ring = random.normal(0, 5, count).astype(np.float32)
        las.big = random.integers(-2 ** 50, 2 ** 50, count, dtype=np.int64)
        las.height = random.uniform(-50, 50, count)
        las.normal = random.normal(0, 1, (count, 3)).astype(np.float32)
        las.write(os.path.join(folder, name + ".las"))
        if version == "1.4":
            las.write(os.path.join(folder, name + ".laz"))
    empty = laspy.LasData(laspy.LasHeader(point_format=3, version="1.2"))
    empty.write(os.path.join(folder, "empty.las"))
    with open(os.path.join(folder, "short.las"), "wb") as f:  # cut inside its points
        f.write(open(os.path.join(folder, "f3.las"), "rb").read()[:400])


def make_las():
    shutil.rmtree(LAS, ignore_errors=True)
    inputs, outputs = os.path.join(LAS, "inputs"), os.path.join(LAS, "outputs")
    os.makedirs(inputs)
    os.makedirs(outputs)
    make_las_inputs(inputs)
    expected = {"clouds": {}, "made": {}}
    for name in sorted(os.listdir(inputs)):
        path = os.path.join(inputs, name)
        try:
            xyz, table, info = describe(path)
        except Exception as error:  # noqa: BLE001 - recorded so C++ must fail too
            expected["clouds"][name] = {"error": f"{type(error).__name__}: {error}"}
            continue
        info["las"] = (table.dtype.metadata or {}).get("las")
        info["outputs"] = {}
        for ext in (".las", ".laz", ".pcd"):
            if ext == ".laz" and name not in ("f3.las", "f7.las", "extra.las", "f8.laz"):
                continue
            target = os.path.join(outputs, name.replace(".", "_") + ext)
            formats.save_cloud(target, xyz, table)
            info["outputs"][ext] = os.path.basename(target)
        expected["clouds"][name] = info
    # tables from other formats: a labeled PCD-like table, and bare coordinates
    count = 17
    dtype = np.dtype([("x", "<f4"), ("y", "<f4"), ("z", "<f4"), ("intensity", "<f4"), ("label", "<u2"), ("instance", "<u4"),
                      ("ring", "<u2"), ("time", "<f8"), ("normal", "<f4", (3,))])
    table = np.zeros(count, dtype)
    table["x"], table["y"] = rng.uniform(-30, 30, count), rng.uniform(100, 160, count)
    table["z"] = rng.uniform(-2, 5, count)
    table["intensity"] = rng.integers(0, 4000, count)
    table["label"] = rng.integers(0, 400, count)
    table["instance"] = rng.integers(0, 50, count)
    table["ring"] = rng.integers(0, 64, count)
    table["time"] = rng.uniform(0, 1e5, count)
    table["normal"] = rng.normal(0, 1, (count, 3))
    xyz = np.column_stack([table[a] for a in "xyz"]).astype(np.float64)
    for name, data, (xyz_, table_) in (("labeled", "las", (xyz, table)), ("labeled", "laz", (xyz, table)),
                                       ("bare", "las", (xyz * 3.0, None))):
        target = os.path.join(outputs, f"{name}.{data}")
        formats.save_cloud(target, xyz_, table_)
        expected["made"][f"{name}.{data}"] = {"xyz": xyz_.tolist(),
                                              "fields": None if table_ is None else [[n, table_.dtype[n].base.str[1:], int(np.prod(table_.dtype[n].shape)) or 1] for n in table_.dtype.names],
                                              "rows": None if table_ is None else [[float(v) for n in table_.dtype.names for v in np.ravel(row[n])] for row in table_]}
    with open(os.path.join(LAS, "expected.json"), "w") as f:
        json.dump(expected, f, indent=1)
    print(f"{len(expected['clouds'])} LAS/LAZ files -> {LAS}")


if __name__ == "__main__":
    make_las()


# ---- .npz point archives (tests/golden/npz): which array is taken, and what saving one writes

NPZ = os.path.join(os.path.dirname(ROOT), "npz")


def make_npz():
    shutil.rmtree(NPZ, ignore_errors=True)
    os.makedirs(NPZ)
    random = np.random.default_rng(20261217)
    cases = {"points.npz": {"points": random.normal(0, 9, (11, 3)).astype(np.float32)},
             "wide.npz": {"other": np.zeros(2), "xyz": random.normal(0, 9, (7, 4))},
             "centers.npz": {"resolution": np.float64(0.1), "centers": random.normal(0, 9, (5, 3))},
             "first.npz": {"zeta": random.normal(0, 9, (4, 3)), "alpha": np.ones((2, 3))},
             "flat.npz": {"points": np.arange(12, dtype=np.int32)},
             "narrow.npz": {"points": np.ones((6, 2))},
             "empty.npz": {}}
    out = {}
    for name, arrays in cases.items():
        path = os.path.join(NPZ, name)
        np.savez_compressed(path, **arrays)
        try:
            xyz, table, info = describe(path)
        except Exception as error:  # noqa: BLE001 - recorded so C++ must fail too
            out[name] = {"error": f"{type(error).__name__}: {error}"}
            continue
        target = os.path.join(NPZ, "saved_" + name)
        formats.save_cloud(target, xyz, table)
        info["saved"] = os.path.basename(target)
        out[name] = info
    with open(os.path.join(NPZ, "expected.json"), "w") as f:
        json.dump(out, f, indent=1)
    print(f"{len(out)} .npz point archives -> {NPZ}")


if __name__ == "__main__":
    make_npz()


# ---- "Export boxes…" (label_tools.export_boxes) on the KITTI tracking golden: the boxes of the frames shown, carried
# by their poses, rounded as Python rounds them (tests/golden/box_export)

BOX_EXPORT = os.path.join(os.path.dirname(ROOT), "box_export")


def make_box_export():
    from mapbarber import boxes as box_labels, datasets
    shutil.rmtree(BOX_EXPORT, ignore_errors=True)
    os.makedirs(BOX_EXPORT)
    path = datasets.join(os.path.join(DATASETS, "kitti_tracking", "training"), "0000")
    seq = datasets.open_sequence(path)
    classes = seq.dataset_classes()
    resolve = datasets.resolver(classes)
    rows_world = []
    for index in range(len(seq)):
        pose = seq.poses[index] if seq.poses is not None else np.eye(4)
        rows_world += [box_labels.moved(box, pose) for box in seq.ground_truth(index, resolve)]
    rows = [{"class": box["class"], "name": classes.name(box["class"]), "instance": box.get("instance", 0),
             "center": [round(float(v), 6) for v in box["center"]], "size": [round(float(v), 6) for v in box["size"]],
             "yaw": round(float(box["yaw"]), 6), "points": box.get("points", 0)} for box in rows_world]
    with open(os.path.join(BOX_EXPORT, "kitti_tracking_0000.boxes.json"), "w", encoding="utf-8") as f:
        json.dump({"boxes": rows}, f, indent=1, ensure_ascii=False)
    print(f"{len(rows)} exported boxes -> {BOX_EXPORT}")


if __name__ == "__main__":
    make_box_export()


# ---- the command line without a window (tests/golden/cli): what `python -m mapbarber` prints and writes for a list
# of calls on the other goldens. Paths in what is printed are shortened to <golden> and <out>. Of the files written only
# their MD5 sums are kept (the arrays' own bytes for .npz, whose packing is up to zlib): the C++ files must have the same.

CLI = os.path.join(os.path.dirname(ROOT), "cli")


def make_cli():
    import subprocess
    from mapbarber import __main__ as command, datasets
    golden = os.path.dirname(ROOT)
    shutil.rmtree(CLI, ignore_errors=True)
    out_folder = os.path.join(CLI, "outputs")
    os.makedirs(out_folder)
    # a cloud on a regular grid (its spacing is found), with strays for the outlier filter
    side = np.arange(0, 2.0, 0.25)
    lattice = np.array([[x, y, z] for x in side for y in side for z in (0.0, 0.25)])
    strays = np.array([[30.0, 30.0, 30.0], [-25.0, 4.0, 9.0], [np.nan, 0.0, 0.0]])
    with open(os.path.join(CLI, "lattice.xyz"), "w") as f:
        np.savetxt(f, np.vstack([lattice, strays]), fmt="%.6f")
    from mapbarber.voxels import voxelize
    formats.save_voxels(os.path.join(CLI, "archive.npz"), voxelize(lattice, 0.25), 0.25)  # a voxel archive
    inputs = {"pcd": "formats/inputs/organized.pcd", "ply": "formats/inputs/faces.ply", "xyz": "formats/inputs/plain.xyz",
              "bin": "formats/inputs/scan.bin", "las": "las/inputs/extra.las", "npz": "npz/wide.npz",
              "bt": "octree/inputs/office_octomap_with_free.bt", "ot": "octree/inputs/office_color.ot", "room": "octree/inputs/room.bt",
              "archive": "cli/archive.npz", "arrays": "voxels/arrays.npz", "grid": "grids/inputs/office.yaml", "pgm": "grids/inputs/raw.pgm",
              "street": "tracking/street", "tracking": "datasets/kitti_tracking/training::0000", "av2": "argoverse/av2/val",
              "lattice": "cli/lattice.xyz", "broken": "octree/inputs/broken_truncated.bt", "missing": "cli/nothing.pcd"}
    calls = [[key, "--info"] for key in inputs if key != "av2"]
    calls += [["bt", "-o", "bt.ot"], ["bt", "-o", "bt_plain.npz"], ["bt", "-o", "bt.pcd"], ["ot", "-o", "ot.bt"], ["ot", "-o", "ot.xyz"],
              ["room", "-o", "room_clean.bt", "--remove-islands", "3"], ["room", "--info", "-o", "room.yaml", "--z-band", "1.5", "0.2"],
              ["room", "-o", "room_free.pgm", "--empty-free"], ["archive", "-o", "archive.bt"], ["archive", "-o", "archive_again.npz"],
              ["archive", "-o", "archive.xyz"], ["archive", "-o", "archive.yaml", "--z-band", "0", "0.2"], ["arrays", "-o", "arrays.bt"],
              ["pcd", "-o", "pcd.ply"], ["pcd", "-o", "pcd.npy"], ["ply", "-o", "ply.pcd"], ["las", "-o", "las.pcd"],
              ["lattice", "-o", "lattice.bt"], ["lattice", "-o", "lattice_coarse.bt", "-r", "0.5"],
              ["lattice", "-o", "lattice_clean.pcd", "--remove-outliers", "8", "2.0"], ["lattice", "-o", "lattice.yaml"],
              ["xyz", "-o", "xyz.npz"], ["grid", "-o", "grid_clean.yaml", "--clear-speckles", "4"], ["grid", "-o", "grid.bt", "--wall-height", "0.5"],
              ["grid", "-o", "grid.pgm"], ["pgm", "-o", "pgm.pcd"], ["grid", "-o", "grid.npz"],
              ["street", "-o", "street.pcd"], ["pcd", "-o", "pcd.docx"], ["pcd", "--remove-outliers", "8", "2.0"], ["pcd", "ply", "--info"],
              ["broken", "-o", "broken.bt"], ["--version"]]
    try:  # Argoverse 2 needs pyarrow, which the Python version asks for only then
        import pyarrow  # noqa: F401
        calls.insert(0, ["av2", "--info"])
    except ImportError:
        pass
    short = lambda text: text.replace(out_folder, "<out>").replace(golden, "<golden>")
    results, seen = [], set()
    for call in calls:
        arguments, written = [], None
        for k, word in enumerate(call):
            if word in inputs:
                word = datasets.join(os.path.join(golden, inputs[word].split("::")[0]), inputs[word].split("::")[1]) if "::" in inputs[word] else os.path.join(golden, inputs[word])
            elif k and call[k - 1] == "-o":
                written = word
                word = os.path.join(out_folder, word)
            arguments.append(word)
        done = subprocess.run([sys.executable, "-m", "mapbarber"] + arguments, capture_output=True, text=True,
                              env=dict(os.environ, PYTHONPATH=os.pathsep.join(sys.path)))
        stderr = short(done.stderr)
        if done.returncode == 2:  # argparse: its usage text is not copied, the reason is
            stderr = stderr.strip().splitlines()[-1].split(": error: ", 1)[-1]
        files = {}
        for name in sorted(os.listdir(out_folder)):
            if not written or os.path.splitext(name)[0] != os.path.splitext(written)[0] or name in seen:
                continue
            seen.add(name)
            path = os.path.join(out_folder, name)
            if name.endswith(".npz"):
                with np.load(path) as archive:
                    files[name] = {key: [str(archive[key].dtype), list(archive[key].shape), hashlib.md5(np.ascontiguousarray(archive[key]).tobytes()).hexdigest()]
                                   for key in archive.files}
            else:
                with open(path, "rb") as f:
                    files[name] = hashlib.md5(f.read()).hexdigest()
        results.append({"call": call, "code": done.returncode, "stdout": short(done.stdout), "stderr": stderr, "files": files})
    shutil.rmtree(out_folder)
    with open(os.path.join(CLI, "expected.json"), "w") as f:
        json.dump({"inputs": inputs, "calls": results, "version": command.__version__}, f, indent=1)
    print(f"{len(results)} command lines -> {CLI}")


if __name__ == "__main__":
    make_cli()
