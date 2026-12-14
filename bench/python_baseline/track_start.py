"""Start frames for automatic 3D box labeling from a KITTI raw drive's official tracklets, in a scratch copy.

    ~/mapbarber/.venv/bin/python bench/python_baseline/track_start.py <drive with tracklet_labels.xml>

In the first frame an object is seen in (at least 30 points), its official box is the start box and the points
inside it are its points. The tracklet file is renamed afterwards, so that the other frames have no boxes of their own.
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")))
from mapbarber import boxes, datasets, formats, labels  # noqa: E402


def main(drive):
    sequence = datasets.open_sequence(drive)
    classes = labels.ClassList("semantickitti")
    resolve = datasets.resolver(classes)
    seen = set()
    for index in range(len(sequence)):
        xyz, _ = sequence.load(index)
        cls, inst, made = np.zeros(len(xyz), np.uint16), np.zeros(len(xyz), np.uint32), []
        for box in sequence.ground_truth(index, resolve):
            mine = boxes.inside(box, xyz)
            if box["instance"] in seen or mine.sum() < 30:
                continue
            seen.add(box["instance"])
            cls[mine], inst[mine] = box["class"], box["instance"]
            made.append({key: box[key] for key in ("class", "instance", "center", "size", "yaw", "key")})
            print(f"frame {index}: {classes.name(box['class'])} {box['instance']}, {int(mine.sum())} points")
        if made:
            os.makedirs(os.path.dirname(sequence.label_path(index)), exist_ok=True)
            os.makedirs(os.path.dirname(sequence.box_path(index)), exist_ok=True)
            formats.write_label_file(sequence.label_path(index), cls, inst)
            boxes.save(sequence.box_path(index), made, classes, sequence.names[index])
    classes.save(sequence.class_file)
    os.rename(os.path.join(drive, "tracklet_labels.xml"), os.path.join(drive, "tracklet_labels.used.xml"))


if __name__ == "__main__":
    main(sys.argv[1])
