"""Benchmark datasets: KITTI object, tracking and raw tracklets, nuScenes and Argoverse 2, read and written back."""
import json
import os

import numpy as np
import pytest

from mapbarber import argoverse, boxes, datasets, kitti, nuscenes
from mapbarber.labels import ClassList

P2 = "7.215377e+02 0.000000e+00 6.095593e+02 4.485728e+01 0.000000e+00 7.215377e+02 1.728540e+02 2.163791e-01 " \
     "0.000000e+00 0.000000e+00 1.000000e+00 2.745884e-03"
FLAT = "1 0 0 0 0 1 0 0 0 0 1 0"
# LiDAR -> camera with the usual axes and a small tilt, as in the real recordings
TILT = np.radians(0.6)
TR = np.array([[0.0, -1.0, 0.0, -0.004], [np.sin(TILT), 0.0, -np.cos(TILT), -0.076], [np.cos(TILT), 0.0, np.sin(TILT), -0.27]])
R0 = "9.999239e-01 9.837760e-03 -7.445048e-03 -9.869795e-03 9.999421e-01 -4.278459e-03 7.402527e-03 4.351614e-03 9.999631e-01"


def _calib_text(tracking=False):
    tr = " ".join(f"{v:.9e}" for v in TR.ravel())
    if tracking:
        return f"P0: {FLAT}\nP1: {FLAT}\nP2: {P2}\nP3: {FLAT}\nR_rect {R0}\nTr_velo_cam {tr}\nTr_imu_velo {FLAT}\n"
    return f"P0: {FLAT}\nP1: {FLAT}\nP2: {P2}\nP3: {FLAT}\nR0_rect: {R0}\nTr_velo_to_cam: {tr}\nTr_imu_to_velo: {FLAT}\n"


def _scan(path, boxes_in=(), seed=0):
    rng = np.random.default_rng(seed)
    points = [np.column_stack([rng.uniform(-30, 30, (400, 2)), rng.uniform(-1.7, -1.5, 400)])]
    for centre, size, yaw in boxes_in:
        local = rng.uniform(-0.45, 0.45, (200, 3)) * size
        c, s = np.cos(yaw), np.sin(yaw)
        points.append(np.column_stack([c * local[:, 0] - s * local[:, 1], s * local[:, 0] + c * local[:, 1], local[:, 2]]) + centre)
    xyz = np.vstack(points)
    np.column_stack([xyz, np.full(len(xyz), 0.5)]).astype(np.float32).tofile(path)


CAR = "Car 0.00 0 -1.58 587.01 173.33 614.12 200.12 1.65 1.67 3.64 -0.65 1.71 46.70 -1.59"
PEDESTRIAN = "Pedestrian 0.25 1 -2.10 712.40 143.00 810.73 307.92 1.89 0.48 1.20 1.84 1.47 8.41 0.01"
DONT_CARE = "DontCare -1 -1 -10 503.89 169.71 590.61 190.13 -1 -1 -1 -1000 -1000 -1000 -10"


@pytest.fixture
def kitti_object(tmp_path):
    root = tmp_path / "training"
    for sub in ("velodyne", "calib", "label_2"):
        (root / sub).mkdir(parents=True)
    for name, rows in (("000000", [CAR, PEDESTRIAN, DONT_CARE]), ("000001", [])):
        _scan(str(root / "velodyne" / f"{name}.bin"))
        (root / "calib" / f"{name}.txt").write_text(_calib_text())
        (root / "label_2" / f"{name}.txt").write_text("".join(row + "\n" for row in rows))
    return root


def _openpcdet_box(tokens, calib):
    """The conversion OpenPCDet's KITTI dataset uses (rect_to_lidar of the bottom centre, z += h/2, yaw = -(pi/2 + ry))."""
    h, w, l, x, y, z, ry = (float(v) for v in tokens[8:15])
    link = kitti.rectified(calib)
    bottom = np.linalg.solve(link, np.array([x, y, z, 1.0]))[:3]
    return bottom + [0.0, 0.0, h / 2.0], [l, w, h], -(np.pi / 2 + ry)


def test_kitti_object_reads_boxes_in_the_lidar_frame(kitti_object):
    sequence = datasets.open_sequence(str(kitti_object))
    assert isinstance(sequence, kitti.ObjectSequence) and len(sequence) == 2 and sequence.poses is None
    classes = sequence.dataset_classes()
    found = sequence.ground_truth(0, datasets.resolver(classes))
    assert [classes.name(box["class"]) for box in found] == ["Car", "Pedestrian"]
    calib = sequence.kitti_calibration(0)
    assert kitti.has_camera(calib)
    for box, row in zip(found, (CAR, PEDESTRIAN)):
        centre, size, yaw = _openpcdet_box(row.split(), calib)
        assert np.allclose(box["center"], centre, atol=1e-6) and np.allclose(box["size"], size)
        assert abs(np.angle(np.exp(1j * (box["yaw"] - yaw)))) < np.radians(1.5)
        assert box["key"] and box["source"]["format"] == "kitti"
    assert [box["instance"] for box in found] == [1, 2]
    assert sequence.kept_rows(0) == [DONT_CARE.split()]
    assert sequence.ground_truth(1, datasets.resolver(classes)) == []


def test_kitti_object_round_trip_and_edit(kitti_object, tmp_path):
    sequence = datasets.open_sequence(str(kitti_object))
    classes = sequence.dataset_classes()
    found = sequence.ground_truth(0, datasets.resolver(classes))
    calib = sequence.kitti_calibration(0)
    out = tmp_path / "000000.txt"
    kitti.write_objects(str(out), found, classes, calib, sequence.kept_rows(0), (1242, 375))
    assert out.read_text() == (kitti_object / "label_2" / "000000.txt").read_text()
    moved = dict(found[0], center=[found[0]["center"][0] + 2.0] + found[0]["center"][1:], yaw=found[0]["yaw"] + 0.3)
    kitti.write_objects(str(out), [moved], classes, calib, (), (1242, 375))
    tokens = out.read_text().split()
    assert tokens[:3] == ["Car", "0.00", "0"]
    left, top, right, bottom = (float(v) for v in tokens[4:8])
    assert 0 <= left < right <= 1241 and 0 <= top < bottom <= 374
    again = kitti.boxes_from([tokens], kitti.rectified(calib), datasets.resolver(classes))[0]
    assert np.allclose(again["center"], moved["center"], atol=0.01)
    assert abs(np.angle(np.exp(1j * (again["yaw"] - moved["yaw"])))) < 0.01


def test_kitti_names_follow_the_other_taxonomies():
    classes = ClassList("semantickitti")
    resolve = datasets.resolver(classes)
    assert classes.name(resolve("Car")) == "car"
    assert classes.name(resolve("Pedestrian")) == "person"
    assert classes.name(resolve("Cyclist")) == "bicyclist"
    assert classes.name(resolve("Tram")) == "on-rails"
    assert classes.name(resolve("Misc")) == "Misc" and "Misc" in [classes.name(n) for n in classes.numbers()]
    assert datasets.target_name("person", "kitti") == "Pedestrian"
    assert datasets.target_name("bicyclist", "kitti") == "Cyclist"
    assert datasets.target_name("car", "nuscenes") == "vehicle.car"
    assert datasets.target_name("human.pedestrian.child", "nuscenes") == "human.pedestrian.child"
    assert datasets.target_name("PEDESTRIAN", "kitti") == "Pedestrian"
    assert datasets.target_name("road", "kitti") is None


def test_kitti_export_writes_benchmark_class_names(tmp_path):
    classes = ClassList("semantickitti")
    box = {"class": 30, "instance": 1, "center": [8.0, 1.0, -0.8], "size": [0.6, 0.6, 1.8], "yaw": 0.2}
    out = tmp_path / "x.txt"
    kitti.write_objects(str(out), [box, dict(box, **{"class": 40})], classes)
    assert [line.split()[0] for line in out.read_text().splitlines()] == ["Pedestrian", "road"]


@pytest.fixture
def kitti_tracking(tmp_path):
    root = tmp_path / "tracking" / "training"
    for sub in ("velodyne/0000", "velodyne/0001", "calib", "label_02", "oxts"):
        (root / sub).mkdir(parents=True)
    rows = []
    for frame in range(3):
        _scan(str(root / "velodyne" / "0000" / f"{frame:06d}.bin"), seed=frame)
        rows.append(f"{frame} 0 Car 0 0 -1.570796 587.0 173.3 614.1 200.1 1.650000 1.670000 3.640000 "
                    f"{-0.65 + frame * 0.1:.6f} 1.710000 {46.7 - frame:.6f} -1.590000")
        rows.append(f"{frame} 1 Pedestrian 1 2 -2.100000 712.4 143.0 810.7 307.9 1.890000 0.480000 1.200000 "
                    f"1.840000 1.470000 8.410000 0.010000")
        rows.append(f"{frame} -1 DontCare -1 -1 -10.000000 503.89 169.71 590.61 190.13 -1.000000 -1.000000 -1.000000 "
                    f"-1000.000000 -1000.000000 -1000.000000 -10.000000")
    _scan(str(root / "velodyne" / "0001" / "000000.bin"))
    (root / "label_02" / "0000.txt").write_text("".join(row + "\n" for row in rows))
    (root / "calib" / "0000.txt").write_text(_calib_text(tracking=True))
    (root / "oxts" / "0000.txt").write_text("".join(f"49.01 8.43 {116.4 + i * 0.01} 0.03 0.01 {0.9 + 0.01 * i}"
                                                    + " 0" * 24 + "\n" for i in range(3)))
    return root


def test_kitti_tracking_sequences_poses_and_round_trip(kitti_tracking, tmp_path):
    assert datasets.parts(str(kitti_tracking)) == ["0000", "0001"]
    assert datasets.parts(str(kitti_tracking / "velodyne" / "0000")) == []
    sequence = datasets.open_sequence(datasets.join(str(kitti_tracking), "0000"))
    assert isinstance(sequence, kitti.TrackingSequence) and len(sequence) == 3
    assert sequence.pose_source == "oxts" and sequence.poses.shape == (3, 4, 4)
    assert sequence.work_folder == os.path.join(str(kitti_tracking), "mapbarber", "0000")
    assert sequence.label_path(0).startswith(sequence.work_folder) and sequence.box_path(0).startswith(sequence.work_folder)
    calib = sequence.kitti_calibration()
    assert np.allclose(calib["Tr_velo_to_cam"], TR, atol=1e-8) and calib["R0_rect"].shape == (3, 3)
    classes = sequence.dataset_classes()
    resolve = datasets.resolver(classes)
    rows, kept = [], []
    for index in range(3):
        found = sequence.ground_truth(index, resolve)
        assert [box["instance"] for box in found] == [1, 2]
        rows += [(index, box) for box in found]
        kept += [(index, tokens) for tokens in sequence.kept_rows(index)]
    out = tmp_path / "0000.txt"
    kitti.write_tracking(str(out), rows, classes, calib, kept)
    assert out.read_text() == (kitti_tracking / "label_02" / "0000.txt").read_text()
    other = datasets.open_sequence(str(kitti_tracking / "velodyne" / "0001"))
    assert other.part == "0001" and len(other) == 1


TRACKLETS = """<?xml version="1.0" encoding="UTF-8" standalone="yes" ?>
<!DOCTYPE boost_serialization>
<boost_serialization signature="serialization::archive" version="9">
<tracklets class_id="0" tracking_level="0" version="0">
\t<count>1</count>
\t<item_version>1</item_version>
\t<item class_id="1" tracking_level="0" version="1">
\t\t<objectType>Car</objectType>
\t\t<h>1.5</h>
\t\t<w>1.6</w>
\t\t<l>4.0</l>
\t\t<first_frame>1</first_frame>
\t\t<poses class_id="2" tracking_level="0" version="0">
\t\t\t<count>2</count>
\t\t\t<item_version>2</item_version>
""" + "".join(f"""\t\t\t<item>
\t\t\t\t<tx>{10 + i}</tx><ty>2</ty><tz>-1.7</tz><rx>0</rx><ry>0</ry><rz>0.{i}</rz><state>1</state><occlusion>0</occlusion>
\t\t\t\t<occlusion_kf>1</occlusion_kf><truncation>0</truncation><amt_occlusion>0</amt_occlusion>
\t\t\t\t<amt_occlusion_kf>-1</amt_occlusion_kf><amt_border_l>0</amt_border_l><amt_border_r>0</amt_border_r>
\t\t\t\t<amt_border_kf>-1</amt_border_kf>
\t\t\t</item>
""" for i in range(2)) + """\t\t</poses>
\t\t<finished>1</finished>
\t</item>
</tracklets>
</boost_serialization>
"""


def test_kitti_raw_tracklets(tmp_path):
    drive = tmp_path / "2011_09_26_drive_0001_sync"
    scans = drive / "velodyne_points" / "data"
    scans.mkdir(parents=True)
    for frame in range(3):
        _scan(str(scans / f"{frame:010d}.bin"), seed=frame)
    (drive / "tracklet_labels.xml").write_text(TRACKLETS)
    sequence = datasets.open_sequence(str(drive))
    assert isinstance(sequence, kitti.RawSequence) and sequence.dataset == "KITTI raw"
    classes = ClassList("semantickitti")
    resolve = datasets.resolver(classes)
    assert sequence.ground_truth(0, resolve) == []
    first = sequence.ground_truth(1, resolve)[0]
    assert classes.name(first["class"]) == "car" and first["instance"] == 1
    assert np.allclose(first["center"], [10.0, 2.0, -1.7 + 0.75]) and np.allclose(first["size"], [4.0, 1.6, 1.5])
    rows = [(index, box) for index in range(3) for box in sequence.ground_truth(index, resolve)]
    out = tmp_path / "again.xml"
    kitti.write_tracklets(str(out), rows, classes)
    (kind, size, start, poses), = kitti.read_tracklets(str(out))
    assert kind == "Car" and start == 1 and np.allclose(size, (1.5, 1.6, 4.0)) and len(poses) == 2
    assert [float(pose["rz"]) for pose in poses] == [0.0, 0.1] and poses[0]["occlusion_kf"] == "1"


# ---- nuScenes

def _rotation_z(angle):
    return [float(np.cos(angle / 2)), 0.0, 0.0, float(np.sin(angle / 2))]


@pytest.fixture
def nuscenes_root(tmp_path):
    """A two-sample scene written by hand: ego turned 30° and moved, LiDAR 1.8 m up, one car seen in both samples."""
    root = tmp_path / "nuscenes"
    version = root / "v1.0-mini"
    (root / "samples" / "LIDAR_TOP").mkdir(parents=True)
    (root / "lidarseg" / "v1.0-mini").mkdir(parents=True)
    version.mkdir()
    rng = np.random.default_rng(3)
    tables = {name: [] for name in nuscenes.TABLES}
    tables["sensor"] = [{"token": "s-lidar", "channel": "LIDAR_TOP", "modality": "lidar"},
                        {"token": "s-cam", "channel": "CAM_FRONT", "modality": "camera"}]
    tables["calibrated_sensor"] = [{"token": "cs-lidar", "sensor_token": "s-lidar", "translation": [0.9, 0.0, 1.8],
                                    "rotation": _rotation_z(np.pi / 2), "camera_intrinsic": []}]
    tables["category"] = [{"token": "c-noise", "name": "noise", "description": "", "index": 0},
                          {"token": "c-car", "name": "vehicle.car", "description": "", "index": 17},
                          {"token": "c-road", "name": "flat.driveable_surface", "description": "", "index": 24}]
    tables["attribute"] = [{"token": "a-parked", "name": "vehicle.parked", "description": ""}]
    tables["visibility"] = nuscenes.VISIBILITY
    tables["log"] = [{"token": "log", "logfile": "x", "vehicle": "n015", "date_captured": "2018-07-24", "location": "sg"}]
    tables["map"] = [{"token": "map", "log_tokens": ["log"], "category": "semantic_prior", "filename": ""}]
    tables["instance"] = [{"token": "i-car", "category_token": "c-car", "nbr_annotations": 2,
                           "first_annotation_token": "a0", "last_annotation_token": "a1"}]
    lidarseg = []
    for i in range(2):
        tables["ego_pose"].append({"token": f"e{i}", "timestamp": 1000 + i, "rotation": _rotation_z(np.radians(30)),
                                   "translation": [100.0 + 5 * i, 50.0, 0.0]})
        tables["sample"].append({"token": f"t{i}", "timestamp": 1000 + i, "scene_token": "scene",
                                 "prev": f"t{i - 1}" if i else "", "next": "t1" if i == 0 else ""})
        name = f"samples/LIDAR_TOP/n015__LIDAR_TOP__{1000 + i}.pcd.bin"
        tables["sample_data"].append({"token": f"sd{i}", "sample_token": f"t{i}", "ego_pose_token": f"e{i}",
                                      "calibrated_sensor_token": "cs-lidar", "timestamp": 1000 + i, "fileformat": "pcd",
                                      "is_key_frame": True, "height": 0, "width": 0, "filename": name,
                                      "prev": f"sd{i - 1}" if i else "", "next": "sd1" if i == 0 else ""})
        cloud = np.column_stack([rng.uniform(-20, 20, (300, 3)), rng.uniform(0, 100, 300), rng.integers(0, 32, 300)])
        cloud.astype(np.float32).tofile(root / name)
        labels = np.where(np.arange(300) % 2 == 0, 24, 17).astype(np.uint8)
        labels.tofile(root / "lidarseg" / "v1.0-mini" / f"sd{i}_lidarseg.bin")
        lidarseg.append({"token": f"sd{i}", "sample_data_token": f"sd{i}", "filename": f"lidarseg/v1.0-mini/sd{i}_lidarseg.bin"})
        tables["sample_annotation"].append({"token": f"a{i}", "sample_token": f"t{i}", "instance_token": "i-car",
                                            "visibility_token": "4", "attribute_tokens": ["a-parked"],
                                            "translation": [110.0, 55.0, 1.0], "size": [1.9, 4.5, 1.6],
                                            "rotation": _rotation_z(np.radians(75)), "prev": "a0" if i else "",
                                            "next": "a1" if i == 0 else "", "num_lidar_pts": 40, "num_radar_pts": 3})
    tables["scene"] = [{"token": "scene", "log_token": "log", "nbr_samples": 2, "first_sample_token": "t0",
                        "last_sample_token": "t1", "name": "scene-0061", "description": "test"}]
    for name, records in tables.items():
        (version / f"{name}.json").write_text(json.dumps(records))
    (version / "lidarseg.json").write_text(json.dumps(lidarseg))
    return root


def _expected_car(index):
    """The car in the LiDAR frame of sample `index`, worked out step by step."""
    ego = datasets.rigid(datasets.quaternion_matrix(*_rotation_z(np.radians(30))), [100.0 + 5 * index, 50.0, 0.0])
    lidar = datasets.rigid(datasets.quaternion_matrix(*_rotation_z(np.pi / 2)), [0.9, 0.0, 1.8])
    to_lidar = np.linalg.inv(ego @ lidar)
    centre = (to_lidar @ np.array([110.0, 55.0, 1.0, 1.0]))[:3]
    return centre, np.radians(75) - np.radians(30) - np.pi / 2


def test_nuscenes_scene_boxes_and_lidarseg(nuscenes_root):
    nuscenes._cache.clear()
    assert datasets.parts(str(nuscenes_root)) == []
    assert datasets.find(str(nuscenes_root))[2] == ["v1.0-mini/scene-0061"]
    sequence = datasets.open_sequence(str(nuscenes_root))
    assert isinstance(sequence, nuscenes.NuScenesSequence) and len(sequence) == 2
    assert sequence.names == ["1000", "1001"] and sequence.pose_source == "ego_pose"
    assert np.allclose(sequence.poses[1][:3, 3], (np.linalg.inv(sequence.globals[0]) @ sequence.globals[1])[:3, 3])
    classes = sequence.dataset_classes()
    assert classes.name(17) == "vehicle.car" and classes.role(24) == "free" and 0 not in classes
    resolve = datasets.resolver(classes)
    for index in range(2):
        box, = sequence.ground_truth(index, resolve)
        centre, yaw = _expected_car(index)
        assert box["class"] == 17 and box["instance"] == 1 and np.allclose(box["size"], [4.5, 1.9, 1.6])
        assert np.allclose(box["center"], centre, atol=1e-9)
        assert abs(np.angle(np.exp(1j * (box["yaw"] - yaw)))) < 1e-9
    cls, inst = sequence.labels(0)
    assert set(np.unique(cls).tolist()) == {17, 24} and not inst.any()
    assert sequence.work_folder == os.path.join(str(nuscenes_root), "mapbarber", "v1.0-mini", "scene-0061")


def _write_scene(sequence, folder, classes, edit=None):
    writer = nuscenes.Writer(folder, classes, sequence, "scene-x")
    resolve = datasets.resolver(classes)
    for index in range(len(sequence)):
        xyz, table = sequence.load(index)
        cls, inst = sequence.labels(index)
        found = sequence.ground_truth(index, resolve)
        if edit:
            found = [edit(index, box) for box in found]
        writer.add(index, sequence.names[index], xyz, table, cls, inst, found,
                   sequence.poses[index] if sequence.poses is not None else np.eye(4))
    return writer.finish()


def test_nuscenes_round_trip_keeps_records(nuscenes_root, tmp_path):
    nuscenes._cache.clear()
    sequence = datasets.open_sequence(str(nuscenes_root))
    classes = sequence.dataset_classes()
    out = tmp_path / "out"
    assert _write_scene(sequence, str(out), classes) == (2, 2)
    source = {record["token"]: record for record in json.loads((nuscenes_root / "v1.0-mini" / "sample_annotation.json").read_text())}
    again = {record["token"]: record for record in json.loads((out / "v1.0-mini" / "sample_annotation.json").read_text())}
    assert again.keys() == source.keys()
    for token, record in source.items():
        for key in ("translation", "size", "rotation", "instance_token", "visibility_token", "attribute_tokens",
                    "num_radar_pts", "prev", "next", "sample_token"):
            assert again[token][key] == record[key], key
    for name in ("sample.json", "ego_pose.json", "calibrated_sensor.json", "scene.json", "sensor.json"):
        assert json.loads((out / "v1.0-mini" / name).read_text())
    assert np.array_equal(np.fromfile(out / "lidarseg" / "v1.0-mini" / "sd0_lidarseg.bin", np.uint8),
                          np.fromfile(nuscenes_root / "lidarseg" / "v1.0-mini" / "sd0_lidarseg.bin", np.uint8))
    raw = np.fromfile(nuscenes_root / sequence.sample_data[0]["filename"], np.float32)
    assert np.array_equal(np.fromfile(out / sequence.sample_data[0]["filename"], np.float32), raw)
    nuscenes._cache.clear()
    reread = datasets.open_sequence(str(out))
    box, = reread.ground_truth(1, datasets.resolver(reread.dataset_classes()))
    assert np.allclose(box["center"], _expected_car(1)[0])


def test_nuscenes_edited_box_goes_back_to_the_global_frame(nuscenes_root, tmp_path):
    nuscenes._cache.clear()
    sequence = datasets.open_sequence(str(nuscenes_root))
    classes = sequence.dataset_classes()

    def edit(index, box):
        return dict(box, center=[box["center"][0] + 1.0] + box["center"][1:], yaw=box["yaw"] + 0.2) if index == 1 else box

    _write_scene(sequence, str(tmp_path / "out"), classes, edit)
    nuscenes._cache.clear()
    reread = datasets.open_sequence(str(tmp_path / "out"))
    resolve = datasets.resolver(reread.dataset_classes())
    first, = reread.ground_truth(0, resolve)
    second, = reread.ground_truth(1, resolve)
    centre, yaw = _expected_car(1)
    assert np.allclose(first["center"], _expected_car(0)[0])
    assert np.allclose(second["center"], centre + [1.0, 0.0, 0.0], atol=1e-6)
    assert abs(np.angle(np.exp(1j * (second["yaw"] - yaw - 0.2)))) < 1e-6
    record = json.loads((tmp_path / "out" / "v1.0-mini" / "sample_annotation.json").read_text())[1]
    assert record["attribute_tokens"] == ["a-parked"] and record["token"] == "a1"


def test_nuscenes_written_from_other_data(tmp_path):
    """A KITTI-like sequence written as nuScenes: new tokens, poses from the sequence, SemanticKITTI classes indexed."""
    classes = ClassList("semantickitti")
    writer = nuscenes.Writer(str(tmp_path / "ns"), classes, None, "drive-5")
    xyz = np.random.default_rng(0).uniform(-5, 5, (100, 3))
    table = np.zeros(100, np.dtype([("x", "f4"), ("y", "f4"), ("z", "f4"), ("intensity", "f4")]))
    cls = np.where(np.arange(100) < 50, 10, 40).astype(np.uint16)
    inst = np.where(np.arange(100) < 50, 1, 0).astype(np.uint32)
    box = {"class": 10, "instance": 1, "center": [1.0, 2.0, 0.0], "size": [4.0, 2.0, 1.5], "yaw": 0.4}
    for index in range(3):
        pose = datasets.rigid(np.eye(3), [index * 2.0, 0.0, 0.0])
        writer.add(index, f"{index:06d}", xyz, table, cls, inst, [box], pose)
    assert writer.finish() == (3, 3) and not writer.renamed
    nuscenes._cache.clear()
    sequence = datasets.open_sequence(str(tmp_path / "ns"))
    assert sequence.scene["name"] == "drive-5" and len(sequence) == 3
    names = {category["name"]: category["index"] for category in sequence.tables["category"]}
    assert list(names) == list(nuscenes.OFFICIAL) and names["vehicle.car"] == 17
    seg = np.fromfile(tmp_path / "ns" / sequence.point_files[sequence.sample_data[0]["token"]]["lidarseg"], np.uint8)
    assert (seg[:50] == 17).all() and (seg[50:] == names["flat.driveable_surface"]).all()
    resolve = datasets.resolver(sequence.dataset_classes())
    again = sequence.ground_truth(2, resolve)[0]
    assert np.allclose(again["center"], box["center"]) and abs(again["yaw"] - 0.4) < 1e-9
    instances = json.loads((tmp_path / "ns" / "v1.0-mapbarber" / "instance.json").read_text())
    assert len(instances) == 1 and instances[0]["nbr_annotations"] == 3
    cls_again, inst_again = sequence.labels(0)
    assert (cls_again[:50] == names["vehicle.car"]).all() and (inst_again[:50] == 1).all()


# ---- Argoverse 2

def test_argoverse_log(tmp_path):
    pa = pytest.importorskip("pyarrow")
    feather = pytest.importorskip("pyarrow.feather")
    log = tmp_path / "val" / "log-a"
    (log / "sensors" / "lidar").mkdir(parents=True)
    stamps = [315966253660357000, 315966253760357000]
    for stamp in stamps:
        xyz = np.random.default_rng(1).uniform(-10, 10, (50, 3)).astype(np.float16)
        feather.write_feather(pa.table({"x": xyz[:, 0], "y": xyz[:, 1], "z": xyz[:, 2],
                                        "intensity": np.full(50, 7, np.uint8), "laser_number": np.zeros(50, np.uint8),
                                        "offset_ns": np.zeros(50, np.int32)}), str(log / "sensors" / "lidar" / f"{stamp}.feather"))
    turn = _rotation_z(np.radians(20))
    feather.write_feather(pa.table({"timestamp_ns": stamps, "qw": [turn[0]] * 2, "qx": [0.0] * 2, "qy": [0.0] * 2,
                                    "qz": [turn[3]] * 2, "tx_m": [0.0, 1.0], "ty_m": [0.0, 0.0], "tz_m": [0.0, 0.0]}),
                          str(log / "city_SE3_egovehicle.feather"))
    box_turn = _rotation_z(0.3)
    feather.write_feather(pa.table({"timestamp_ns": stamps, "track_uuid": ["u1", "u1"], "category": ["REGULAR_VEHICLE"] * 2,
                                    "length_m": [4.0] * 2, "width_m": [2.0] * 2, "height_m": [1.5] * 2,
                                    "qw": [box_turn[0]] * 2, "qx": [0.0] * 2, "qy": [0.0] * 2, "qz": [box_turn[3]] * 2,
                                    "tx_m": [5.0, 4.0], "ty_m": [1.0, 1.0], "tz_m": [0.7, 0.7], "num_interior_pts": [30, 31]}),
                          str(log / "annotations.feather"))
    assert datasets.parts(str(tmp_path / "val")) == []
    sequence = datasets.open_sequence(str(tmp_path / "val"))
    assert isinstance(sequence, argoverse.ArgoverseSequence) and len(sequence) == 2
    # the second sweep is 1 m further east, seen from the first sweep's ego frame (turned 20°)
    assert np.allclose(sequence.poses[1][:3, 3], [np.cos(np.radians(20)), -np.sin(np.radians(20)), 0.0])
    xyz, table = sequence.load(0)
    assert xyz.shape == (50, 3) and (table["intensity"] == 7).all()
    classes = sequence.dataset_classes()
    box, = sequence.ground_truth(1, datasets.resolver(classes))
    assert classes.name(box["class"]) == "REGULAR_VEHICLE" and box["instance"] == 1
    assert np.allclose(box["center"], [4.0, 1.0, 0.7]) and np.allclose(box["size"], [4.0, 2.0, 1.5]) and abs(box["yaw"] - 0.3) < 1e-9
    assert datasets.target_name("REGULAR_VEHICLE", "kitti") == "Car"


def test_plain_folders_stay_plain(tmp_path):
    scans = tmp_path / "scans"
    scans.mkdir()
    _scan(str(scans / "0001.bin"))
    sequence = datasets.open_sequence(str(scans))
    assert type(sequence).__name__ == "Sequence" and sequence.dataset is None
    assert sequence.ground_truth(0, datasets.resolver(ClassList())) == [] and datasets.parts(str(scans)) == []


def test_boxes_keep_their_source_in_the_work_folder(tmp_path, kitti_object):
    sequence = datasets.open_sequence(str(kitti_object))
    classes = sequence.dataset_classes()
    found = sequence.ground_truth(0, datasets.resolver(classes))
    path = tmp_path / "boxes.json"
    boxes.save(str(path), found, classes)
    again = boxes.load(str(path))
    assert again[0]["source"]["fields"] == CAR.split() and datasets.untouched(again[0], "kitti")


def test_kitti_image_boxes_stay_in_the_image():
    """A box beside or partly behind the camera projects to a finite area inside the image; one behind it to none."""
    import tempfile
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, "calib.txt")
        with open(path, "w") as f:
            f.write(_calib_text())
        calib = kitti.read_calibration(path)
    link = kitti.rectified(calib)
    width, height = kitti.image_size(calib)
    straddling = {"center": [1.0, 0.0, -0.9], "size": [4.0, 1.8, 1.5], "yaw": 0.1}  # half of it behind the camera
    beside = {"center": [0.5, -3.0, -0.9], "size": [4.0, 1.8, 1.5], "yaw": 0.1}  # 3 m to the right: out of view
    ahead = {"center": [15.0, 0.0, -0.9], "size": [4.0, 1.8, 1.5], "yaw": 0.0}
    behind = {"center": [-12.0, 0.0, -0.9], "size": [4.0, 1.8, 1.5], "yaw": 0.0}
    assert kitti.image_box(beside, link, calib) is None
    for box in (straddling, ahead):
        left, top, right, bottom = kitti.image_box(box, link, calib)
        assert 0 <= left < right <= width - 1 and 0 <= top < bottom <= height - 1
    assert kitti.image_box(behind, link, calib) is None
    assert kitti.image_box(ahead, link, calib, (1242, 375))[2] < 1242
