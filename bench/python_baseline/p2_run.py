"""The same steps as tools/p2_run.cpp with the Python version, for comparison.

    ~/mapbarber/.venv/bin/python bench/python_baseline/p2_run.py <KITTI raw drive> <frame> <output folder>
"""
import json
import os
import sys
import time

import numpy as np

sys.path.insert(0, os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")))
from scipy.spatial import cKDTree  # noqa: E402

from mapbarber import boxes, cloud, convert, formats, frames, labels  # noqa: E402


def main(drive, frame, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    timing, result = {}, {}
    total = time.perf_counter()
    t = time.perf_counter()
    sequence = frames.Sequence(drive)
    xyz, _ = sequence.load(frame)
    cls, inst = formats.read_label_file(sequence.label_path(frame), len(xyz))
    timing["read"] = time.perf_counter() - t
    result["points"] = len(xyz)
    for name, run in (("voxelize", lambda: len(convert.points_to_voxels(xyz, 0.1))),
                      ("statistical_outliers", lambda: len(cloud.statistical_outliers(xyz, 16, 2.0))),
                      ("sparse_points", lambda: len(cloud.sparse_points(xyz, 0.1, 4))),
                      ("downsample", lambda: len(cloud.downsample_surplus(xyz, 0.05)))):
        t = time.perf_counter()
        value = run()
        timing[name] = time.perf_counter() - t
        result[{"voxelize": "voxels_0.1", "statistical_outliers": "outliers", "sparse_points": "sparse",
                "downsample": "thinned_away_0.05"}[name]] = value
    t = time.perf_counter()
    ground = labels.ground(xyz, cell=0.5, slope=15.0, tolerance=0.15)
    timing["ground"] = time.perf_counter() - t
    result["ground"] = int(ground.sum())
    tree = cKDTree(xyz)
    picks, pick_seconds, fit_seconds = [], 0.0, 0.0
    for number in np.unique(inst[inst > 0]).tolist():
        members = np.flatnonzero(inst == number)
        centre = xyz[members].mean(axis=0)
        click = members[np.argmin(np.einsum("ij,ij->i", xyz[members] - centre, xyz[members] - centre))]
        t = time.perf_counter()
        near = np.sort(np.asarray(tree.query_ball_point(xyz[click], 5.0), np.int64))
        local = xyz[near]
        seed = int(np.searchsorted(near, click))
        height = labels.height_above_ground(local, cell=0.5, slope=15.0, tolerance=0.15)
        flat = np.isfinite(height) & (height <= 0.15)
        part = np.flatnonzero(flat == flat[seed])
        low = np.flatnonzero(flat & (height > 0.05)) if not flat[seed] else np.zeros(0, np.int64)
        found = part[labels.connected(local[part], int(np.searchsorted(part, seed)), 0.3, 30.0, 5.0 / 3.0)]
        picked = np.sort(near[labels.with_feet(local, found, low, 0.3)])
        pick_seconds += time.perf_counter() - t
        t = time.perf_counter()
        box = boxes.fit(xyz[members], gap=0.5)
        fit_seconds += time.perf_counter() - t
        picks.append({"object": number, "labeled": len(members), "picked": len(picked),
                      "agree": int(np.isin(picked, members).sum()), "picked_points": picked.tolist(),
                      "box": {"center": box["center"], "size": box["size"], "yaw": box["yaw"], "stray": box.get("stray", 0)}})
    timing["smart_pick_all_objects"] = pick_seconds
    timing["box_fit_all_objects"] = fit_seconds
    timing["total"] = time.perf_counter() - total
    result["objects"] = picks
    result["seconds"] = timing
    with open(os.path.join(out_dir, "python_result.json"), "w") as f:
        json.dump(result, f, indent=1)
    print(json.dumps({k: v for k, v in result.items() if k != "objects"}, indent=1))


if __name__ == "__main__":
    main(sys.argv[1], int(sys.argv[2]), sys.argv[3])
