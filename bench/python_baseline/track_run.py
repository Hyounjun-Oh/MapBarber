"""Automatic 3D box labeling with the Python version, for comparison with tools/track_run.cpp.

    ~/mapbarber/.venv/bin/python bench/python_baseline/track_run.py <sequence> <first> <last> <direction> <output folder>

Runs the editor's own track_boxes without its window (tools/headless_labeling.py) and writes boxes/<frame>.json,
labels/<frame>.label and pending.json for the frames shown.
"""
import json
import os
import resource
import sys
import time

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
from headless_labeling import Headless, boxes  # noqa: E402
from mapbarber import formats  # noqa: E402


def main(path, first, last, direction, out):
    start = time.perf_counter()
    head = Headless(path, range(int(first), int(last) + 1))
    opened = time.perf_counter()
    head.track_boxes(int(direction))
    done = time.perf_counter()
    for sub in ("boxes", "labels"):
        os.makedirs(os.path.join(out, sub), exist_ok=True)
    pending = {}
    for index in head.frame_ids:
        name = head.sequence.names[index]
        cls, inst, unsure = head.frame(index)
        boxes.save(os.path.join(out, "boxes", name + ".json"), head._boxes_of(index), head.classes, name)
        formats.write_label_file(os.path.join(out, "labels", name + ".label"), cls, inst)
        pending[name] = np.flatnonzero(unsure).tolist()
    with open(os.path.join(out, "pending.json"), "w") as f:
        json.dump(pending, f)
    print(f"Python: {len(head.frame_ids)} frames, {head.said} {head.said.values}; open {opened - start:.2f} s, "
          f"track {done - opened:.2f} s; peak RSS {resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1024:.0f} MiB")


if __name__ == "__main__":
    main(*sys.argv[1:6])
