"""Benchmark datasets opened as frame sequences.

A dataset folder may hold several sequences (KITTI tracking sequences, nuScenes scenes, Argoverse 2 logs); one of
them is opened as `folder::part`. The dataset's own files are never written: edits go to the sequence's work folder
(labels/, boxes/, labels.yaml) and exports go to a folder of their own.

Boxes read from a dataset are ordinary MapBarber boxes in the sensor frame (centre, size [length, width, height],
yaw about z) marked as made by hand ("key") and carrying a "source" record: the dataset's own fields, the class
and the geometry they were read with. A writer of the same format puts an untouched box back exactly as it was read.
"""
import os

import numpy as np

from . import frames

SEPARATOR = "::"
GEOMETRY_TOLERANCE = 1e-5

# One kind of object in each taxonomy. The first name of a taxonomy is the one written when exporting to it; a class
# found in no row keeps its own name. Rows are searched in order, so the more common meaning of a name comes first.
CONCEPTS = (
    {"kitti": ["Car"], "semantickitti": ["car", "moving-car"], "nuscenes": ["vehicle.car"], "argoverse2": ["REGULAR_VEHICLE"]},
    {"kitti": ["Van"], "semantickitti": ["car"], "nuscenes": ["vehicle.car"], "argoverse2": ["REGULAR_VEHICLE"]},
    {"kitti": ["Truck"], "semantickitti": ["truck", "moving-truck"], "nuscenes": ["vehicle.truck"],
     "argoverse2": ["BOX_TRUCK", "TRUCK", "TRUCK_CAB"]},
    {"kitti": ["Pedestrian"], "semantickitti": ["person", "moving-person"],
     "nuscenes": ["human.pedestrian.adult", "human.pedestrian.child", "human.pedestrian.construction_worker",
                  "human.pedestrian.police_officer"],
     "argoverse2": ["PEDESTRIAN", "OFFICIAL_SIGNALER"]},
    {"kitti": ["Person_sitting", "Person (sitting)"], "semantickitti": ["person"], "nuscenes": ["human.pedestrian.adult"],
     "argoverse2": ["PEDESTRIAN"]},
    {"kitti": ["Cyclist"], "semantickitti": ["bicyclist", "motorcyclist", "moving-bicyclist", "moving-motorcyclist"],
     "nuscenes": ["vehicle.bicycle"], "argoverse2": ["BICYCLIST", "MOTORCYCLIST", "WHEELED_RIDER"]},
    {"kitti": ["Tram"], "semantickitti": ["on-rails", "moving-on-rails"], "nuscenes": [], "argoverse2": ["RAILED_VEHICLE"]},
    {"kitti": ["Misc"], "semantickitti": [], "nuscenes": [], "argoverse2": []},
    {"kitti": [], "semantickitti": ["bicycle"], "nuscenes": ["vehicle.bicycle"], "argoverse2": ["BICYCLE"]},
    {"kitti": [], "semantickitti": ["motorcycle"], "nuscenes": ["vehicle.motorcycle"], "argoverse2": ["MOTORCYCLE"]},
    {"kitti": [], "semantickitti": ["bus", "moving-bus"], "nuscenes": ["vehicle.bus.rigid", "vehicle.bus.bendy"],
     "argoverse2": ["BUS", "ARTICULATED_BUS", "SCHOOL_BUS"]},
    {"kitti": [], "semantickitti": ["other-vehicle", "moving-other-vehicle"],
     "nuscenes": ["vehicle.trailer", "vehicle.construction", "vehicle.emergency.ambulance", "vehicle.emergency.police"],
     "argoverse2": ["VEHICULAR_TRAILER", "LARGE_VEHICLE", "MESSAGE_BOARD_TRAILER", "TRAFFIC_LIGHT_TRAILER"]},
    {"kitti": [], "semantickitti": [], "nuscenes": ["movable_object.trafficcone"], "argoverse2": ["CONSTRUCTION_CONE"]},
    {"kitti": [], "semantickitti": [], "nuscenes": ["movable_object.barrier"], "argoverse2": ["CONSTRUCTION_BARREL"]},
    {"kitti": [], "semantickitti": ["traffic-sign"], "nuscenes": ["static.manmade"], "argoverse2": ["SIGN", "STOP_SIGN"]},
    {"kitti": [], "semantickitti": [], "nuscenes": ["animal"], "argoverse2": ["ANIMAL", "DOG"]},
    # surfaces and background, for point labels
    {"kitti": [], "semantickitti": ["road", "parking", "lane-marking"], "nuscenes": ["flat.driveable_surface"], "argoverse2": []},
    {"kitti": [], "semantickitti": ["sidewalk"], "nuscenes": ["flat.sidewalk"], "argoverse2": []},
    {"kitti": [], "semantickitti": ["terrain"], "nuscenes": ["flat.terrain"], "argoverse2": []},
    {"kitti": [], "semantickitti": ["other-ground"], "nuscenes": ["flat.other"], "argoverse2": []},
    {"kitti": [], "semantickitti": ["building", "fence", "pole", "other-structure"], "nuscenes": ["static.manmade"],
     "argoverse2": []},
    {"kitti": [], "semantickitti": ["vegetation", "trunk"], "nuscenes": ["static.vegetation"], "argoverse2": []},
    {"kitti": [], "semantickitti": ["other-object"], "nuscenes": ["static.other"], "argoverse2": []},
    {"kitti": [], "semantickitti": ["outlier"], "nuscenes": ["noise"], "argoverse2": []},
)


def split(path):
    """(folder, part) of a path that may name one sequence of a dataset as `folder::part`."""
    folder, _, part = str(path).partition(SEPARATOR)
    return folder, (part or None)


def join(folder, part):
    return f"{folder}{SEPARATOR}{part}" if part else folder


def _readers():
    from . import argoverse, kitti, nuscenes
    return nuscenes, argoverse, kitti


def find(folder):
    """(reader module, dataset root, parts, part the folder itself points at) or None for a plain folder of frames."""
    folder = os.path.abspath(folder)
    if not os.path.isdir(folder):
        return None
    for module in _readers():
        found = module.find(folder)
        if found:
            return (module,) + tuple(found)
    return None


def parts(path):
    """The sequences a dataset folder holds, when it holds more than one and the path does not choose one yet."""
    folder, part = split(path)
    found = find(folder)
    if found is None or part is not None or found[3] is not None:
        return []
    return list(found[2]) if len(found[2]) > 1 else []


def open_sequence(path):
    """A frames.Sequence for a folder of frames, or for one sequence of a benchmark dataset."""
    folder, part = split(path)
    found = find(folder)
    if found is None:
        return frames.Sequence(folder)
    module, root, choices, pointed = found
    part = part or pointed or (choices[0] if choices else None)
    if choices and part not in choices:
        raise ValueError(f"{part} is not one of the sequences in {root}")
    return module.load(root, part)


def _concepts_of(name):
    lowered = str(name).lower()
    return [concept for concept in CONCEPTS if any(lowered == other.lower() for names in concept.values() for other in names)]


def target_name(name, taxonomy):
    """The class name an export to `taxonomy` writes for a class called `name`, or None when it has none."""
    for concept in _concepts_of(name):
        names = concept.get(taxonomy) or []
        if any(str(name).lower() == other.lower() for other in names):
            return next(other for other in names if other.lower() == str(name).lower())
        if names:
            return names[0]
    return None


def resolver(classes):
    """Function from a dataset's class name to a class number of `classes`, adding a class when nothing fits.

    The same name (ignoring case) wins; else a class of the same kind in another taxonomy (KITTI 'Pedestrian' finds
    SemanticKITTI 'person'); else a new class with that name.
    """
    def resolve(name):
        lowered = str(name).lower()
        for number in classes.numbers():
            if classes.name(number).lower() == lowered:
                return number
        for concept in _concepts_of(name):
            for names in concept.values():
                for other in names:
                    for number in classes.numbers():
                        if classes.name(number).lower() == other.lower():
                            return number
        number = classes.next_free()
        classes.set(number, name)
        return number
    return resolve


def geometry(box):
    return [float(v) for v in list(box["center"]) + list(box["size"]) + [box["yaw"]]]


def untouched(box, fmt):
    """True when a box read from a dataset of format `fmt` still has the class and geometry it was read with."""
    source = box.get("source") or {}
    if source.get("format") != fmt or source.get("class") != box.get("class") or "geometry" not in source:
        return False
    return np.allclose(geometry(box), source["geometry"], atol=GEOMETRY_TOLERANCE, rtol=0)


def boxed(box, fmt, fields, cls):
    """A box read from a dataset: made by hand, with its source record."""
    box = dict(box, key=True)
    box["source"] = dict(fields, format=fmt, **{"class": cls}, geometry=geometry(box))
    return box


def upright(rotation):
    """Yaw about z of the x axis of a 3x3 rotation (the heading of a box that may lean a little)."""
    return float(np.arctan2(rotation[1, 0], rotation[0, 0]))


def quaternion_matrix(w, x, y, z):
    norm = np.sqrt(w * w + x * x + y * y + z * z) or 1.0
    w, x, y, z = w / norm, x / norm, y / norm, z / norm
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def matrix_quaternion(rotation):
    """(w, x, y, z) of a 3x3 rotation."""
    m = np.asarray(rotation, np.float64)
    trace = m[0, 0] + m[1, 1] + m[2, 2]
    if trace > 0:
        s = 2.0 * np.sqrt(trace + 1.0)
        q = (0.25 * s, (m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s)
    elif m[0, 0] > m[1, 1] and m[0, 0] > m[2, 2]:
        s = 2.0 * np.sqrt(1.0 + m[0, 0] - m[1, 1] - m[2, 2])
        q = ((m[2, 1] - m[1, 2]) / s, 0.25 * s, (m[0, 1] + m[1, 0]) / s, (m[0, 2] + m[2, 0]) / s)
    elif m[1, 1] > m[2, 2]:
        s = 2.0 * np.sqrt(1.0 + m[1, 1] - m[0, 0] - m[2, 2])
        q = ((m[0, 2] - m[2, 0]) / s, (m[0, 1] + m[1, 0]) / s, 0.25 * s, (m[1, 2] + m[2, 1]) / s)
    else:
        s = 2.0 * np.sqrt(1.0 + m[2, 2] - m[0, 0] - m[1, 1])
        q = ((m[1, 0] - m[0, 1]) / s, (m[0, 2] + m[2, 0]) / s, (m[1, 2] + m[2, 1]) / s, 0.25 * s)
    q = np.array(q)
    return q if q[0] >= 0 else -q


def rigid(rotation, translation):
    out = np.eye(4)
    out[:3, :3] = rotation
    out[:3, 3] = translation
    return out
