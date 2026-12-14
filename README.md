# MapBarber C++

C++ port of [MapBarber](https://github.com/Hyounjun-Oh/MapBarber) (Python, v1.1), built around predictable memory use.

![A street labeled in 16 frames: boxes made in one frame, followed through the others](docs/media/label.png)

Status: **P4 done — points, voxel maps and 2D grids in one window, each document in a tab.** Open point clouds,
folders of frames and KITTI / nuScenes sequences; select with brush, rectangle or smart pick; label classes and
objects; make 3D boxes and have them followed through the frames; review labels, carry them to other frames, import a
model's, measure, and export SemanticKITTI, KITTI, nuScenes and OpenPCDet; undo, save. The same steps give the same
labels as the Python version's editor. 154 KITTI-sized frames (20 million points) are on screen in 0.3 s with 149 MB
of main memory (Python: 7 s, 2.4 GB). OctoMap files (.bt, .ot) and voxel archives open in an editor of their own:
select, delete, add, slice, box, label; free space, occupancy values and colours of the file are kept. Seven million
voxels are on screen in 0.9 s. Single clouds can be cleaned: eraser, box, slice, noise filters, thinning, ground;
every field of the points left is saved. 2D occupancy grids (map_server .yaml with .pgm or .png) are painted with pen,
line, rectangle and fill. Points become voxel maps, voxel maps become grids, grids become walls, and what was changed
in a voxel map can be given back to the points it was made from. The Python version stays the reference
implementation.

![A room as an OctoMap file in the voxel editor](docs/media/voxels.png)

![A warehouse map in the grid editor](docs/media/grid.png)

- [docs/PORTING.md](docs/PORTING.md) — language choice, structure, module mapping, phases
- [docs/MEMORY.md](docs/MEMORY.md) — measured Python baseline, memory rules, targets

## Build

```bash
cmake --preset debug-asan && cmake --build --preset debug-asan                                 # development: ASan + LSan + UBSan
python3 tools/run_tests.py build/debug-asan/mapbarber_tests                                    # may write to a folder of its own only
cmake --preset release && cmake --build --preset release                                       # measurements
./build/release/sequence_memory <drive>/velodyne_points/data                                   # memory of a KITTI drive held the C++ way
```

```bash
./build/release/mapbarber [point cloud | voxel map | 2D grid | folder of frames | dataset[::sequence]]             # the window
./build/release/mapbarber <path> --frames 0-49 --colour class --screenshot out.png             # a picture, no window
```

Needs g++ ≥ 13 (C++20), CMake ≥ 3.24, Catch2 3 for the tests; for the window Qt ≥ 6.4 (`qt6-base-dev`) and OpenGL 3.3.
