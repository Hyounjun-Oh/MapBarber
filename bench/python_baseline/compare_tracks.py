"""Compare two outputs of track_run: every box of every frame, every point label.

    python3 bench/python_baseline/compare_tracks.py <python output> <C++ output>
"""
import json
import math
import os
import sys


def main(a, b):
    names = sorted(os.listdir(os.path.join(a, "boxes")))
    assert names == sorted(os.listdir(os.path.join(b, "boxes"))), "different frames"
    worst = {"center": 0.0, "size": 0.0, "yaw": 0.0, "score": 0.0}
    count = odd = points = differ = 0
    for name in names:
        one, other = (json.load(open(os.path.join(root, "boxes", name)))["boxes"] for root in (a, b))
        if [(x["class"], x["instance"]) for x in one] != [(x["class"], x["instance"]) for x in other]:
            print(f"  {name}: objects {[x['instance'] for x in one]} vs {[x['instance'] for x in other]}")
            odd += 1
            continue
        for x, y in zip(one, other):
            count += 1
            far = {key: max(abs(p - q) for p, q in zip(x[key], y[key])) for key in ("center", "size")}
            far["yaw"] = abs(math.remainder(x["yaw"] - y["yaw"], 2 * math.pi))
            far["score"] = abs(x.get("score", 0) - y.get("score", 0))
            worst = {key: max(worst[key], far[key]) for key in worst}
            if max(far["center"], far["size"], far["yaw"]) > 1e-4 or any(x.get(k) != y.get(k) for k in ("points", "left", "key")):
                odd += 1
                print(f"  {name} object {x['instance']}: {({k: round(v, 5) for k, v in far.items()})} points {x.get('points')} vs {y.get('points')}")
        left, right = (open(os.path.join(root, "labels", name[:-5] + ".label"), "rb").read() for root in (a, b))
        points += len(left) // 4
        wrong = sum(left[i:i + 4] != right[i:i + 4] for i in range(0, len(left), 4)) if left != right else 0
        if wrong or len(left) != len(right):
            print(f"  {name}: {wrong} points labeled differently")
        differ += wrong
    same_pending = json.load(open(os.path.join(a, "pending.json"))) == json.load(open(os.path.join(b, "pending.json")))
    print(f"{len(names)} frames, {count} boxes ({odd} differ; largest difference {({k: float(f'{v:.1e}') for k, v in worst.items()})}), "
          f"{points} point labels ({differ} differ), suggestions {'the same' if same_pending else 'DIFFERENT'}")
    return 0 if not odd and not differ and same_pending else 1


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:3]))
