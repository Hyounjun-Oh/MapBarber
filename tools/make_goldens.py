"""Golden files for the C++ port, made by the Python version (the reference implementation).

    MAPBARBER_PY=~/mapbarber ~/mapbarber/.venv/bin/python tools/make_goldens.py

Writes tests/golden/formats/: hand-made input files that exercise every branch of the readers, expected.json
with what Python reads from each, and outputs/ with what Python writes from each in every point format.
The C++ tests must read the same values and write the same bytes.
"""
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
