# MapBarber

**A barbershop for robot maps.** Clean, edit and label point clouds and LiDAR scan sequences, OctoMap voxel maps and ROS
2D occupancy grids, in one window or from the command line. Written in C++20 with Qt 6 and its own OpenGL view, built
around predictable memory use: a cloud of a hundred million points is on screen in two seconds.

This is version 2 of MapBarber. Version 1 was written in Python and lives on in the branch
[`python-legacy`](https://github.com/Hyounjun-Oh/MapBarber/tree/python-legacy) ([below](#the-python-version)).

![A street labeled in 16 frames: boxes made in one frame, followed through the others](docs/media/label.png)

What it does: **everything the Python version does.** Open point clouds (PCD, PLY,
LAS/LAZ, .bin, text, .npy, .npz), folders of frames and KITTI / nuScenes / Argoverse 2 sequences; select with brush,
rectangle or smart pick; label classes and
objects; make 3D boxes and have them followed through the frames; review labels, carry them to other frames, import a
model's, measure, and export SemanticKITTI, KITTI, nuScenes and OpenPCDet; undo, save. The same steps give the same
labels as the Python version's editor. 154 KITTI-sized frames (20 million points) are on screen in 0.3 s with 149 MB
of main memory (Python: 7 s, 2.4 GB). OctoMap files (.bt, .ot) and voxel archives open in an editor of their own:
select, delete, add, slice, box, label; free space, occupancy values and colours of the file are kept. Seven million
voxels are on screen in 0.9 s. Single clouds can be cleaned: eraser, box, slice, noise filters, thinning, ground;
every field of the points left is saved. 2D occupancy grids (map_server .yaml with .pgm or .png) are painted with pen,
line, rectangle and fill. Points become voxel maps, voxel maps become grids, grids become walls, and what was changed
in a voxel map can be given back to the points it was made from. Unsaved work of every kind is kept in a safety
copy and offered back after a crash; a file written over leaves a backup.

![A room as an OctoMap file in the voxel editor](docs/media/voxels.png)

![A warehouse map in the grid editor](docs/media/grid.png)

- [docs/PORTING.md](docs/PORTING.md) — language choice, structure, module mapping, phases
- [docs/MEMORY.md](docs/MEMORY.md) — measured Python baseline, memory rules, targets

## Start

```bash
./mapbarber.sh                                  # or with a point cloud, voxel map, 2D grid, folder of frames or dataset[::sequence]
```

That is all, on any Linux PC. The first run installs what is missing and builds the program (one to four minutes); later
runs start immediately, and after the sources changed it is built again by itself.

- What is missing comes from the system's own packages: apt, dnf, pacman or zypper; it asks for the administrator's
  password.
- Without administrator rights, or where the packages are too old, compilers and Qt are downloaded into `build/tools`
  instead (about 2 GB). Nothing else on the computer is changed.
- `MAPBARBER_TOOLS=private ./mapbarber.sh` always does the second, `MAPBARBER_TOOLS=system ./mapbarber.sh` only the first.
- Deleting the folder `build` removes everything again, system packages aside.

Tried from nothing on Ubuntu 20.04 (without administrator rights), 22.04 and 24.04, Debian 12, Fedora 45, Arch and
openSUSE Tumbleweed, on x86-64 (Debian 12 has no LASzip package: there LAZ files cannot be opened). ARM64 is prepared but not tried. A graphics driver with OpenGL 3.3 is needed. Windows and
macOS are not supported.

## Without a window

```bash
./mapbarber.sh map.bt --info                                  # what a file holds
./mapbarber.sh scan.pcd -o map.bt -r 0.1                      # points into an OctoMap of 10 cm voxels
./mapbarber.sh map.bt -o clean.bt --remove-islands 20         # drop small detached groups of voxels
./mapbarber.sh map.bt -o map.yaml --z-band 0.1 1.5 --empty-free   # a floor plan of the heights 0.1 to 1.5 m
./mapbarber.sh cloud.ply -o cloud.pcd --remove-outliers 16 2.0
./mapbarber.sh map.yaml -o map.pgm --clear-speckles 4
```

The same options, lines and files as `python -m mapbarber` of the Python version (`--help` lists them). No display is
needed. `build/app/mapbarber-cli` does the same without Qt (grids as PNG or BMP need the window's program).

## Development

```bash
cmake --preset debug-asan && cmake --build --preset debug-asan                                 # development: ASan + LSan + UBSan
python3 tools/run_tests.py build/debug-asan/mapbarber_tests                                    # may write to a folder of its own only
cmake --preset release && cmake --build --preset release                                       # measurements
./build/release/sequence_memory <drive>/velodyne_points/data                                   # memory of a KITTI drive held the C++ way
```

```bash
./mapbarber.sh <path> --frames 0-49 --colour class --screenshot out.png                         # a picture, no window
```

Needs g++ ≥ 11 (C++20), CMake ≥ 3.22 (3.25 for the presets), Eigen ≥ 3.3, nlohmann-json, zlib, LZ4 and zstd (compressed
feather files of Argoverse 2); for the window Qt ≥ 6.2 and OpenGL 3.3; for the tests also Catch2 3 and liboctomap.
LASzip is optional: without it LAS files work and LAZ files are refused with a reason. Feather files (Apache Arrow) are
read by the program's own reader. nanoflann is in `third_party` (BSD), the small fonts for Korean, Japanese and Chinese
in `share/fonts` (SIL Open Font License).

## The Python version

MapBarber began in Python (PySide6 and VTK). That version, 1.1 with later fixes, is kept in the branch
[`python-legacy`](https://github.com/Hyounjun-Oh/MapBarber/tree/python-legacy), and its releases stay where they were.
It also runs on Windows and macOS, which this version does not yet:

```bash
git clone -b python-legacy https://github.com/Hyounjun-Oh/MapBarber.git mapbarber-python && mapbarber-python/mapbarber.sh
```

It remains the reference: the tests here compare with what it computes, file for file (`tools/make_goldens.py`, with
`MAPBARBER_PY` set to its folder). The [wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki) was written for it; the tools,
keys and texts are the same here.

## Licence

MIT, as the Python version: see [LICENSE](LICENSE). nanoflann (`third_party`) is under the BSD licence in its header, the fonts in
`share/fonts` under the SIL Open Font License (`share/fonts/OFL.txt`).
