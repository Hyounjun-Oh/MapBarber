"""Compare two export folders file by file: bytes must match, except poses.txt, compared as numbers (1e-8 relative),
and JSON files, compared as values (same structure and key order, floats within 1e-9 relative).

    python3 bench/python_baseline/compare_trees.py <python output> <C++ output>
"""
import json
import os
import sys


def json_differences(a, b, where=""):
    if isinstance(a, float) or isinstance(b, float):
        ok = isinstance(a, float) and isinstance(b, float) and abs(a - b) <= 1e-9 * max(1.0, abs(b))
        return [] if ok else [f"{where}: {a!r} vs {b!r}"]
    if type(a) is not type(b):
        return [f"{where}: {a!r} vs {b!r}"]
    if isinstance(a, dict):
        if list(a) != list(b):
            return [f"{where}: keys {list(a)} vs {list(b)}"]
        return [d for k in a for d in json_differences(a[k], b[k], f"{where}.{k}")]
    if isinstance(a, list):
        if len(a) != len(b):
            return [f"{where}: {len(a)} vs {len(b)} items"]
        return [d for i, (x, y) in enumerate(zip(a, b)) for d in json_differences(x, y, f"{where}[{i}]")]
    return [] if a == b else [f"{where}: {a!r} vs {b!r}"]


def files(root):
    return sorted(os.path.relpath(os.path.join(d, f), root) for d, _, names in os.walk(root) for f in names)


def main(a, b):
    left, right = files(a), files(b)
    only = sorted(set(left) ^ set(right))
    same = differ = 0
    for name in sorted(set(left) & set(right)):
        x, y = open(os.path.join(a, name), "rb").read(), open(os.path.join(b, name), "rb").read()
        if x == y:
            same += 1
            continue
        if os.path.basename(name) == "poses.txt":
            u, v = [float(t) for t in x.split()], [float(t) for t in y.split()]
            worst = max((abs(p - q) / max(1.0, abs(p)) for p, q in zip(u, v)), default=0.0)
            if len(u) == len(v) and worst <= 1e-8:
                same += 1
                print(f"  {name}: equal as numbers (largest difference {worst:.1e})")
                continue
        if name.endswith(".json"):
            found = json_differences(json.loads(x), json.loads(y))
            if not found:
                same += 1
                print(f"  {name}: equal as values")
                continue
            print("    " + "\n    ".join(found[:5]))
        differ += 1
        print(f"  DIFFERENT {name} ({len(x)} vs {len(y)} bytes)")
    for name in only:
        print(f"  ONLY IN {'python' if name in left else 'C++'}: {name}")
    print(f"{same} files the same, {differ} different, {len(only)} in one only")
    return 0 if differ == 0 and not only else 1


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:3]))
