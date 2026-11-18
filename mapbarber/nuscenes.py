"""nuScenes (and datasets in its schema): the LIDAR_TOP keyframes of one scene, its boxes, lidarseg and panoptic labels.

Read: `dataroot/<version>/*.json` tables, `samples/LIDAR_TOP/*.pcd.bin` (float32 x y z intensity ring), boxes in the
global frame (centre, size [width, length, height], rotation quaternion w x y z), `lidarseg/<version>/*_lidarseg.bin`
(uint8 category index per point) and `panoptic/<version>/*_panoptic.npz` (uint16 index * 1000 + instance).

Written: a dataset of the same schema holding the LIDAR_TOP keyframes of the open sequence. Data read from nuScenes
keeps its tokens, poses, timestamps, categories and box attributes; other data gets new tokens, its own poses and
10 Hz timestamps.
"""
import hashlib
import json
import os
from collections import OrderedDict

import numpy as np

from . import datasets, formats, frames
from .labels import FREE_ROLE, ClassList, IGNORE, UNLABELED
from .safeio import replacing

LIDAR = "LIDAR_TOP"
TABLES = ("attribute", "calibrated_sensor", "category", "ego_pose", "instance", "log", "map", "sample", "sample_annotation",
          "sample_data", "scene", "sensor", "visibility")
# the 32 lidarseg categories in the order of their index (nuscenes-devkit utils/color_map.py)
OFFICIAL = ("noise", "animal", "human.pedestrian.adult", "human.pedestrian.child", "human.pedestrian.construction_worker",
            "human.pedestrian.personal_mobility", "human.pedestrian.police_officer", "human.pedestrian.stroller",
            "human.pedestrian.wheelchair", "movable_object.barrier", "movable_object.debris",
            "movable_object.pushable_pullable", "movable_object.trafficcone", "static_object.bicycle_rack", "vehicle.bicycle",
            "vehicle.bus.bendy", "vehicle.bus.rigid", "vehicle.car", "vehicle.construction", "vehicle.emergency.ambulance",
            "vehicle.emergency.police", "vehicle.motorcycle", "vehicle.trailer", "vehicle.truck", "flat.driveable_surface",
            "flat.other", "flat.sidewalk", "flat.terrain", "static.manmade", "static.other", "static.vegetation", "vehicle.ego")
CATCH_ALL = "static.other"
VISIBILITY = [{"token": str(n), "level": level, "description": text} for n, level, text in (
    (1, "v0-40", "visibility of whole object is between 0 and 40%"),
    (2, "v40-60", "visibility of whole object is between 40 and 60%"),
    (3, "v60-80", "visibility of whole object is between 60 and 80%"),
    (4, "v80-100", "visibility of whole object is between 80 and 100%"))]
_cache = {}


def _versions(root):
    return sorted(entry for entry in os.listdir(root)
                  if os.path.isfile(os.path.join(root, entry, "scene.json")) and os.path.isfile(os.path.join(root, entry, "sample.json")))


def find(folder):
    """(dataroot, ['version/scene', …], None) of a nuScenes dataroot or version folder, else None."""
    if os.path.isfile(os.path.join(folder, "scene.json")) and os.path.isfile(os.path.join(folder, "sample.json")):
        folder = os.path.dirname(folder)
    versions = _versions(folder) if os.path.isdir(folder) else []
    if not versions:
        return None
    parts = []
    for version in versions:
        with open(os.path.join(folder, version, "scene.json"), encoding="utf-8") as f:
            parts += [f"{version}/{scene['name']}" for scene in json.load(f)]
    return folder, parts, None


def tables(root, version):
    """The JSON tables of a version, kept for the last version read (trainval tables take a while to load)."""
    key = (os.path.abspath(root), version)
    if key not in _cache:
        found = {}
        for name in TABLES + ("lidarseg", "panoptic"):
            path = os.path.join(root, version, name + ".json")
            if os.path.isfile(path):
                with open(path, encoding="utf-8") as f:
                    found[name] = json.load(f)
        _cache.clear()
        _cache[key] = found
    return _cache[key]


def load(root, part):
    return NuScenesSequence(root, part)


def _pose(record):
    return datasets.rigid(datasets.quaternion_matrix(*record["rotation"]), record["translation"])


def class_list(categories):
    """Classes numbered by the lidarseg category index (0, 'noise', stays unlabeled); else by name order from 1."""
    classes = ClassList("blank")
    indexed = all("index" in category for category in categories)
    ordered = categories if indexed else sorted(categories, key=lambda category: category["name"])
    for number, category in enumerate(ordered, 1):
        index = category["index"] if indexed else number
        if index == UNLABELED:
            continue
        name = category["name"]
        role = FREE_ROLE if name.startswith("flat.") else IGNORE if name == "noise" else None
        if role:
            classes.set(index, name, role=role)
        else:
            classes.set(index, name)
    return classes


class NuScenesSequence(frames.Sequence):
    """The LIDAR_TOP keyframes of one nuScenes scene, in the sensor frame, with poses relative to the first."""

    def __init__(self, root, part):
        version, _, scene_name = part.partition("/")
        found = tables(root, version)
        scene = next((scene for scene in found["scene"] if scene["name"] == scene_name), None)
        if scene is None:
            raise ValueError(f"{root} has no scene {part}")
        by_token = {name: {record["token"]: record for record in found.get(name, [])} for name in
                    ("sample", "ego_pose", "calibrated_sensor", "sensor", "category", "instance")}
        lidar_sensors = {token for token, sensor in by_token["sensor"].items() if sensor["channel"] == LIDAR}
        lidar_calib = {token for token, calib in by_token["calibrated_sensor"].items() if calib["sensor_token"] in lidar_sensors}
        keyframes = {record["sample_token"]: record for record in found["sample_data"]
                     if record["is_key_frame"] and record["calibrated_sensor_token"] in lidar_calib}
        samples, token = [], scene["first_sample_token"]
        while token:
            samples.append(by_token["sample"][token])
            token = by_token["sample"][token]["next"]
        self.root, self.version, self.scene, self.part = root, version, scene, part
        self.samples = [sample for sample in samples if sample["token"] in keyframes]
        if not self.samples:
            raise ValueError(f"scene {part} has no {LIDAR} keyframes")
        self.sample_data = [keyframes[sample["token"]] for sample in self.samples]
        self.folder = root
        self.scan_folder = os.path.join(root, "samples", LIDAR)
        self.paths = [os.path.join(root, record["filename"]) for record in self.sample_data]
        missing = [path for path in self.paths if not os.path.isfile(path)]
        if missing:
            raise ValueError(f"{len(missing)} of {len(self.paths)} {LIDAR} files of scene {part} are missing, "
                             f"for example {missing[0]}")
        self.names = [str(record["timestamp"]) for record in self.sample_data]
        self.layout, self.dataset, self.title = "nuscenes", "nuScenes", f"nuScenes {scene_name}"
        self.work_folder = os.path.join(root, "mapbarber", version, scene_name)
        self.records = {name: by_token[name] for name in ("ego_pose", "calibrated_sensor", "category", "instance")}
        self.globals = [_pose(self.records["ego_pose"][record["ego_pose_token"]])
                        @ _pose(self.records["calibrated_sensor"][record["calibrated_sensor_token"]]) for record in self.sample_data]
        self.poses = np.array([np.linalg.inv(self.globals[0]) @ pose for pose in self.globals])
        self.pose_source = "ego_pose"
        wanted = {sample["token"] for sample in self.samples}
        self.annotations = {}
        for record in found["sample_annotation"]:
            if record["sample_token"] in wanted:
                self.annotations.setdefault(record["sample_token"], []).append(record)
        self.numbers = {}
        for sample in self.samples:
            for record in self.annotations.get(sample["token"], []):
                self.numbers.setdefault(record["instance_token"], len(self.numbers) + 1)
        self.point_files = {}
        for kind in ("lidarseg", "panoptic"):
            for record in found.get(kind, []):
                self.point_files.setdefault(record["sample_data_token"], {})[kind] = os.path.join(root, record["filename"])
        self.tables = found
        self._cache, self.counts = OrderedDict(), {}

    def dataset_classes(self):
        return class_list(self.tables.get("category", []))

    def estimate(self, index):
        if index in self.counts:
            return self.counts[index]
        return os.path.getsize(self.paths[index]) // 20

    def labels(self, index):
        """The work folder's label file when there is one, else panoptic (class and instance), else lidarseg."""
        path = self.label_path(index)
        xyz, _ = self.load(index)
        if os.path.isfile(path):
            return formats.read_label_file(path, len(xyz))
        files = self.point_files.get(self.sample_data[index]["token"], {})
        if os.path.isfile(files.get("panoptic", "")):
            data = np.load(files["panoptic"])["data"].astype(np.uint32)
            return (data // 1000).astype(np.uint16), (data % 1000).astype(np.uint32)
        if os.path.isfile(files.get("lidarseg", "")):
            return np.fromfile(files["lidarseg"], np.uint8).astype(np.uint16), np.zeros(len(xyz), np.uint32)
        return np.zeros(len(xyz), np.uint16), np.zeros(len(xyz), np.uint32)

    def ground_truth(self, index, resolve):
        back = np.linalg.inv(self.globals[index])
        out = []
        for record in self.annotations.get(self.samples[index]["token"], []):
            category = self.records["category"].get(self.records["instance"][record["instance_token"]]["category_token"], {})
            centre = back @ np.append(record["translation"], 1.0)
            turn = back[:3, :3] @ datasets.quaternion_matrix(*record["rotation"])
            width, length, height = record["size"]
            cls = resolve(category.get("name", "object"))
            fields = {key: record[key] for key in ("token", "instance_token", "visibility_token", "attribute_tokens",
                                                   "num_lidar_pts", "num_radar_pts", "translation", "size", "rotation")
                      if key in record}
            fields["instance"] = self.numbers[record["instance_token"]]
            out.append(datasets.boxed({"class": cls, "instance": self.numbers[record["instance_token"]],
                                       "center": [float(v) for v in centre[:3]], "size": [length, width, height],
                                       "yaw": datasets.upright(turn)}, "nuscenes", fields, cls))
        return out

    def global_pose(self, index):
        return self.globals[index]


def _token(*parts):
    return hashlib.md5("/".join(str(part) for part in parts).encode("utf-8")).hexdigest()


class Writer:
    """Collects the frames of a sequence and writes them as a nuScenes dataset (LIDAR_TOP keyframes).

    folder/<version>/*.json, folder/samples/LIDAR_TOP/*.pcd.bin, folder/lidarseg/<version>/*_lidarseg.bin and
    folder/panoptic/<version>/*_panoptic.npz. Classes are written as the official category of the same kind
    (car → vehicle.car); a class without one becomes static.other and is counted in `renamed`, because the devkit
    only knows the 32 official categories. Map images of a nuScenes source are copied along.
    """

    def __init__(self, folder, classes, sequence=None, scene_name=None):
        self.folder, self.classes = folder, classes
        self.source = sequence if isinstance(sequence, NuScenesSequence) else None
        self.version = self.source.version if self.source else "v1.0-mapbarber"
        self.scene_name = self.source.scene["name"] if self.source else (scene_name or "scene-0001")
        self.frames, self.unmapped, self.renamed = [], 0, set()
        categories = (self.source.tables.get("category", []) if self.source else
                      [{"token": _token("category", name), "name": name, "description": "", "index": index}
                       for index, name in enumerate(OFFICIAL)])
        self.categories = {category["name"]: dict(category) for category in categories}
        for category in self.categories.values():
            if "index" not in category and category["name"] in OFFICIAL:
                category["index"] = OFFICIAL.index(category["name"])
        self._class_category = {}

    def category(self, number):
        """The category record a class is written as (made when the dataset has none of that name)."""
        if number not in self._class_category:
            name = self.classes.name(number)
            target = datasets.target_name(name, "nuscenes") or name
            if target not in self.categories:
                target = CATCH_ALL if CATCH_ALL in self.categories else next(iter(self.categories))
                self.renamed.add(name)
            self._class_category[number] = self.categories[target]
        return self._class_category[number]

    def add(self, index, name, xyz, table, cls, inst, boxes, pose):
        """One frame: points (sensor frame), their labels, boxes (sensor frame) and the pose relative to the first frame."""
        names = table.dtype.names if table is not None else ()
        cloud = np.zeros((len(xyz), 5), np.float32)
        cloud[:, :3] = xyz
        for column, field in ((3, "intensity"), (4, "ring")):
            if field in names:
                cloud[:, column] = table[field]
        lookup = {}
        for number in np.unique(cls).tolist():
            index_of = self.category(number).get("index") if number != UNLABELED else 0
            if index_of is None or index_of > 255:
                self.unmapped += int((cls == number).sum())
                index_of = 0
            lookup[number] = index_of
        seg = np.zeros(len(cls), np.uint8)
        for number, index_of in lookup.items():
            seg[cls == number] = index_of
        self.frames.append({"index": index, "name": name, "cloud": cloud, "seg": seg,
                            "inst": np.asarray(inst, np.uint32), "boxes": boxes, "pose": np.asarray(pose, np.float64)})

    def finish(self):
        version_folder = os.path.join(self.folder, self.version)
        for sub in (version_folder, os.path.join(self.folder, "samples", LIDAR), os.path.join(self.folder, "lidarseg", self.version),
                    os.path.join(self.folder, "panoptic", self.version)):
            os.makedirs(sub, exist_ok=True)
        source = self.source
        out = {name: [] for name in TABLES + ("lidarseg", "panoptic")}
        scene_token = source.scene["token"] if source else _token("scene", self.scene_name)
        log_token = source.scene["log_token"] if source else _token("log", self.scene_name)
        if source:
            for name in ("attribute", "visibility", "sensor"):
                out[name] = list(source.tables.get(name, []))
            log = next((record for record in source.tables.get("log", []) if record["token"] == log_token), None)
            out["log"] = [log] if log else []
            out["map"] = [dict(record, log_tokens=[log_token]) for record in source.tables.get("map", [])
                          if log_token in record.get("log_tokens", [])]
            for record in out["map"]:
                self._copy(record.get("filename", ""))
        else:
            out["visibility"] = VISIBILITY
            out["sensor"] = [{"token": _token("sensor", LIDAR), "channel": LIDAR, "modality": "lidar"}]
            out["log"] = [{"token": log_token, "logfile": "", "vehicle": "", "date_captured": "", "location": ""}]
            out["map"] = [{"token": _token("map", self.scene_name), "log_tokens": [log_token], "category": "semantic_prior",
                           "filename": ""}]
        out["category"] = sorted(self.categories.values(), key=lambda category: category.get("index", 0))
        calib_seen, pose_seen = set(), set()
        annotations, instances = [], {}
        sample_tokens, data_tokens = [], []
        for order, frame in enumerate(self.frames):
            index = frame["index"]
            if source:
                sample = source.samples[index]
                data = source.sample_data[index]
                sample_token, data_token, timestamp = sample["token"], data["token"], data["timestamp"]
                pose_record = source.records["ego_pose"][data["ego_pose_token"]]
                calib_record = source.records["calibrated_sensor"][data["calibrated_sensor_token"]]
                to_global = source.global_pose(index)
                filename = data["filename"]
            else:
                sample_token, data_token = _token("sample", self.scene_name, order), _token("sample_data", self.scene_name, order)
                timestamp = 1_000_000 + 100_000 * order
                to_global = frame["pose"]
                quaternion = datasets.matrix_quaternion(to_global[:3, :3])
                pose_record = {"token": _token("ego_pose", self.scene_name, order), "timestamp": timestamp,
                               "rotation": [float(v) for v in quaternion], "translation": [float(v) for v in to_global[:3, 3]]}
                calib_record = {"token": _token("calibrated_sensor", self.scene_name), "sensor_token": out["sensor"][0]["token"],
                                "translation": [0.0, 0.0, 0.0], "rotation": [1.0, 0.0, 0.0, 0.0], "camera_intrinsic": []}
                filename = f"samples/{LIDAR}/{self.scene_name}__{LIDAR}__{frame['name']}.pcd.bin"
            if pose_record["token"] not in pose_seen:
                pose_seen.add(pose_record["token"])
                out["ego_pose"].append(pose_record)
            if calib_record["token"] not in calib_seen:
                calib_seen.add(calib_record["token"])
                out["calibrated_sensor"].append(calib_record)
            with replacing(os.path.join(self.folder, filename)) as part:
                frame["cloud"].tofile(part)
            sample_tokens.append((sample_token, timestamp))
            data_tokens.append({"token": data_token, "sample_token": sample_token, "ego_pose_token": pose_record["token"],
                                "calibrated_sensor_token": calib_record["token"], "timestamp": timestamp, "fileformat": "pcd",
                                "is_key_frame": True, "height": 0, "width": 0, "filename": filename})
            seg_name = f"lidarseg/{self.version}/{data_token}_lidarseg.bin"
            with replacing(os.path.join(self.folder, seg_name)) as part:
                frame["seg"].tofile(part)
            out["lidarseg"].append({"token": data_token, "sample_data_token": data_token, "filename": seg_name})
            if (frame["inst"] < 1000).all():
                panoptic = frame["seg"].astype(np.uint16) * 1000 + frame["inst"].astype(np.uint16)
                pan_name = f"panoptic/{self.version}/{data_token}_panoptic.npz"
                with replacing(os.path.join(self.folder, pan_name)) as part:
                    with open(part, "wb") as f:
                        np.savez_compressed(f, data=panoptic)
                out["panoptic"].append({"token": data_token, "sample_data_token": data_token, "filename": pan_name})
            xyz = frame["cloud"][:, :3]
            for number, box in enumerate(frame["boxes"]):
                annotations.append(self._annotation(box, sample_token, to_global, xyz, order, number, instances))
        for records, kind in ((data_tokens, "sample_data"),):
            for before, after in zip(records[:-1], records[1:]):
                before["next"], after["prev"] = after["token"], before["token"]
            for record in records:
                record.setdefault("prev", "")
                record.setdefault("next", "")
            out[kind] = records
        for position, (token, timestamp) in enumerate(sample_tokens):
            out["sample"].append({"token": token, "timestamp": timestamp, "scene_token": scene_token,
                                  "prev": sample_tokens[position - 1][0] if position else "",
                                  "next": sample_tokens[position + 1][0] if position + 1 < len(sample_tokens) else ""})
        for token, members in instances.items():
            for before, after in zip(members[:-1], members[1:]):
                before["next"], after["prev"] = after["token"], before["token"]
            out["instance"].append({"token": token, "category_token": members[0].pop("_category"),
                                    "nbr_annotations": len(members), "first_annotation_token": members[0]["token"],
                                    "last_annotation_token": members[-1]["token"]})
            for member in members[1:]:
                member.pop("_category", None)
        out["sample_annotation"] = annotations
        description = source.scene.get("description", "") if source else "written by MapBarber"
        out["scene"] = [{"token": scene_token, "log_token": log_token, "nbr_samples": len(sample_tokens),
                         "first_sample_token": sample_tokens[0][0] if sample_tokens else "",
                         "last_sample_token": sample_tokens[-1][0] if sample_tokens else "",
                         "name": self.scene_name, "description": description}]
        for name, records in out.items():
            if name in ("lidarseg", "panoptic") and not records:
                continue
            with replacing(os.path.join(version_folder, name + ".json")) as part, open(part, "w", encoding="utf-8") as f:
                json.dump(records, f, indent=0)
        return len(self.frames), len(annotations)

    def _copy(self, relative):
        """Copy a file of the source dataset (a map image) to the same place in the output."""
        if not relative or self.source is None:
            return
        source, target = os.path.join(self.source.root, relative), os.path.join(self.folder, relative)
        if os.path.isfile(source) and not os.path.exists(target):
            os.makedirs(os.path.dirname(target), exist_ok=True)
            try:
                os.link(source, target)
            except OSError:
                import shutil
                shutil.copyfile(source, target)

    def _annotation(self, box, sample_token, to_global, xyz, order, number, instances):
        from .boxes import inside
        source = box.get("source") or {}
        own = source if source.get("format") == "nuscenes" else {}
        category = self.category(box["class"])
        same_object = own and own.get("instance") == box.get("instance") and own.get("class") == box["class"]
        instance = own["instance_token"] if same_object else _token("instance", self.scene_name, box["class"],
                                                                         box.get("instance") or f"single-{order}-{number}")
        token = own["token"] if own and same_object else _token("sample_annotation", self.scene_name, order, number,
                                                                    box.get("instance", 0), box["class"])
        if own and datasets.untouched(box, "nuscenes"):
            translation, size, rotation = own["translation"], own["size"], own["rotation"]
        else:
            centre = to_global @ np.append(np.asarray(box["center"], np.float64), 1.0)
            turn = to_global[:3, :3] @ datasets.quaternion_matrix(np.cos(box["yaw"] / 2), 0.0, 0.0, np.sin(box["yaw"] / 2))
            translation = [float(v) for v in centre[:3]]
            size = [float(box["size"][1]), float(box["size"][0]), float(box["size"][2])]
            rotation = [float(v) for v in datasets.matrix_quaternion(turn)]
        record = {"token": token, "sample_token": sample_token, "instance_token": instance,
                  "visibility_token": own.get("visibility_token", "") if same_object else "",
                  "attribute_tokens": list(own.get("attribute_tokens", [])) if same_object else [],
                  "translation": translation, "size": size, "rotation": rotation, "prev": "", "next": "",
                  "num_lidar_pts": int(inside(box, xyz).sum()),
                  "num_radar_pts": int(own.get("num_radar_pts", 0)) if same_object else 0,
                  "_category": category["token"]}
        instances.setdefault(instance, []).append(record)
        return record
