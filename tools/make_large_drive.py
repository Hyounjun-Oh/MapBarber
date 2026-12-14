"""A sequence as large as KITTI raw 2011_09_26_0005, for measurements: 154 frames of about 120,000 points.

    ~/mapbarber/.venv/bin/python tools/make_large_drive.py <output folder> [frames]

The frames are links to four different scans of the demo street, seen by a 64-beam LiDAR, so the folder takes 8 MB.
"""
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.join(os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")), "tools"))
from make_demo import STREET_REFLECT, cast, street_boxes  # noqa: E402


def main(out, frames=154):
    random = np.random.default_rng(5)
    os.makedirs(os.path.join(out, "velodyne"))
    el, az = np.meshgrid(np.radians(np.linspace(-24.8, 6, 64)), np.radians(np.arange(-180, 180, 0.17)), indexing="ij")
    rays = np.stack([np.cos(el) * np.cos(az), np.cos(el) * np.sin(az), np.sin(el)], axis=-1).reshape(-1, 3)
    for number in range(4):
        boxes = street_boxes(number)
        origin = np.array([1.0 * number, 0.0, 1.73])
        ranges, index, normal = cast(origin, rays, boxes)
        ranges = ranges + random.normal(0, 0.012, len(ranges))
        keep = np.isfinite(ranges) & (ranges > 1.0) & (ranges < 90)
        classes = np.array([b[6] for b in boxes] + [0])[index][keep]
        reflect = np.array([STREET_REFLECT.get(c, 0.2) for c in classes]) * np.abs(np.einsum("ij,ij->i", normal[keep], rays[keep]))
        np.column_stack([rays[keep] * ranges[keep, None], reflect]).astype("<f4").tofile(os.path.join(out, f"scan{number}.bin"))
    print(int(keep.sum()), "points a frame")
    poses = []
    for frame in range(frames):
        os.symlink(os.path.join("..", f"scan{frame % 4}.bin"), os.path.join(out, "velodyne", f"{frame:06d}.bin"))
        yaw = 0.004 * frame
        poses.append([math.cos(yaw), -math.sin(yaw), 0, 1.0 * frame, math.sin(yaw), math.cos(yaw), 0, 0.002 * frame ** 2, 0, 0, 1, 1.73])
    np.savetxt(os.path.join(out, "poses.txt"), poses, fmt="%.9g")


if __name__ == "__main__":
    main(sys.argv[1], *map(int, sys.argv[2:3]))
