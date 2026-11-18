# MapBarber C++

C++ port of [MapBarber](https://github.com/Hyounjun-Oh/MapBarber) (Python, v1.1), built around predictable memory use.
Status: **P3b done — benchmark datasets and exports.** KITTI object / tracking / raw tracklets and nuScenes (lidarseg,
panoptic) read and write back as the Python version does, and the standard export (SemanticKITTI, KITTI object, KITTI
tracking, tracklets, nuScenes, OpenPCDet) writes the same files — 1,409 files for a real 154-frame KITTI drive, with
9.6 MiB of booked memory. P2 core algorithms and P1 file I/O match too. Next: P3c (automatic 3D box tracking). The
Python version stays the reference implementation.

- [docs/PORTING.md](docs/PORTING.md) — language choice, structure, module mapping, phases
- [docs/MEMORY.md](docs/MEMORY.md) — measured Python baseline, memory rules, targets

## Build

```bash
cmake --preset debug-asan && cmake --build --preset debug-asan && ctest --preset debug-asan   # development: ASan + LSan + UBSan
cmake --preset release && cmake --build --preset release                                       # measurements
./build/release/sequence_memory <drive>/velodyne_points/data                                   # memory of a KITTI drive held the C++ way
```

Needs g++ ≥ 13 (C++20), CMake ≥ 3.24, Catch2 3 for the tests.
