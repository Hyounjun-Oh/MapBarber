# Changelog

## Unreleased

### Benchmark datasets
- *Open frames folder or dataset…* opens **KITTI 3D object**, **KITTI tracking**, **KITTI raw** (tracklet_labels.xml), **SemanticKITTI**, **nuScenes** (LIDAR_TOP keyframes, lidarseg, panoptic) and **Argoverse 2** (with the optional pyarrow) with their own boxes, labels, poses and calibration; a folder with several sequences asks which one (`folder::sequence` on the command line).
- Each dataset opens with its own classes; names are matched across KITTI, SemanticKITTI, nuScenes and Argoverse 2 (Pedestrian ↔ person ↔ human.pedestrian.adult ↔ PEDESTRIAN).
- The dataset's files are never written: edits go to a work folder (`mapbarber/…`), except SemanticKITTI / KITTI raw labels, which are edited in place as before.
- Boxes read from a dataset count as hand-made and remember their source: exporting to the same format writes untouched boxes back exactly (KITTI rows with truncation, occlusion, 2D box and DontCare; nuScenes tokens, attributes, visibility).

### Benchmark export
- **KITTI object:** a `label_2` file for every frame (empty when it has no box), `calib/*.txt` with `P0`–`P3`, `R0_rect`, `Tr_velo_to_cam` (and `Tr_imu_to_velo`) from the KITTI raw or odometry calibration, box locations in the rectified camera frame, `ImageSets/train.txt`.
- **KITTI tracking** (`tracking/label_02/0000.txt` + `calib`): track id = object number − 1 (KITTI counts from 0).
- **KITTI raw tracklets** (`tracklet_labels.xml`, as CVAT reads it) and **nuScenes** (tables the official devkit loads, LIDAR_TOP keyframes, lidarseg and panoptic files; classes as the 32 official categories, others as static.other).
- KITTI class names follow the benchmark (car → Car, person → Pedestrian, bicyclist → Cyclist); alpha and the 2D box are computed from the calibration's P2.
- **OpenPCDet custom dataset:** `points/*.npy` (x y z intensity), `labels/*.txt`, `ImageSets/train.txt`.
- Suggestions not yet accepted (pale points, `?` boxes) are left out unless asked for; the status bar counts what was left out.

### Fixes and wording
- *Auto 3D box tracking* is now called **Auto 3D box labeling** (its buttons, messages and documentation).
- "Labelling" is spelled "labeling" everywhere (interface in six languages, documentation, file names of the animations).
- *Accept all suggestions* also accepts uncertain `?` boxes.
- **Esc** leaves any other tool for Navigate and keeps the selection; pressed in Navigate it clears the selection (also in the 2D grid editor). `Ctrl+D` still deselects at once.

### Documentation
- README sections built on the 2 × 3 feature animation; translations moved to `docs/i18n/`, images to `docs/media/`, the changelog and third-party notices to `docs/`, contributing and security notes to `.github/`.
- New wiki pages *Benchmark Datasets* and *Benchmark Export*; animations recorded again.

## 1.1.0 — 2026-11-13

MapBarber now labels point clouds, LiDAR scan sequences and voxel maps. The guide is in the
[wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki) (English and Korean).

### Point cloud labeling
- **Labeling mode** (`Ctrl+L`, toolbar) in the point cloud and voxel editors; switching it off returns to editing as it was. Frames folders open in it.
- **Classes** with a role (obstacle, free surface, ignore), *wins any voxel* and *changes shape* flags; presets for indoor robots, SemanticKITTI and LAS; `labels.yaml`; eye and lock per class or for all at once.
- **Labeling:** *Label mapping* (`Enter`, `Ctrl+1`…`Ctrl+9`), label brush with `Ctrl`+drag painting and `Ctrl`+right drag take-back, `Alt`+click to take a class.
- **Protect labeled points** (corner switch, `P`), *write to* rules and locked classes keep earlier work out of wide selections.
- **Review:** progress, next unlabeled area (`N`), labels unlike their neighbours, small stray patches, suggestions for the gaps.
- **Objects:** split a class into objects, merge, undo the split; colour by object.
- **Files:** `label` / `instance` fields in PCD and PLY, LAS `classification`, SemanticKITTI `.label` per frame, `name.labels.npz` otherwise; export to SemanticKITTI, KITTI object labels and OpenPCDet.
- **Voxels:** voxel labels by vote of their points, and a lossless way back to every point's own label.
- `Ctrl+Z` / `Ctrl+Shift+Z` cover labels, classes, objects, boxes and auto labeling.

### Smart pick
- One click finds a **connected object**, a **flat surface** or a **smooth surface**; objects stop at the ground and, on dense data, at sharp bends; `[` / `]` loosen or tighten the last pick. Also in the voxel editor.
- **Ground filter:** select the ground or everything standing on it, judged per frame in sequences.

### 3D bounding boxes
- **Auto 3D boxes** for a class, for every object on screen, or around a selection; edit centre, size and yaw, refit, delete, select the points inside.
- Robust fitting leaves stray points out and turns each box to the object's faces; the box list counts strays and they can be selected.
- Unlabeled points beside a box can be selected and put into it.
- Boxes are saved per cloud (`name.boxes.json`) or per frame (`boxes/<frame>.json`).

### Auto 3D box labeling
- Boxes and point labels are carried **forwards or backwards in time** from every box made or corrected by hand; a run stops at the next such box of the same object, so objects labeled in a middle frame can be labeled both ways.
- Each frame is judged only against the previous one or two frames: box overlap picks the candidate, point-to-plane alignment fits it and holds still where surfaces cannot tell (static objects no longer slide).
- Score = 0.5 × IoU + 0.5 × alignment; frames below the accept score arrive as suggestions marked `?` and never teach the next frame.
- The starting frame is the reference: neighbours there are never taken later; shape-changing classes stay within their labeled size.
- *Auto-label again from the corrected box* carries a correction to the frames around it.

### Frame sequences
- KITTI odometry, KITTI raw (OXTS poses) and any folder of scans with a pose file (3×4, 4×4, TUM, CSV, timestamps in file names).
- **Timeline** under the view: frame range handles, sliding by the range width with the arrow keys, view fixed to the world, the LiDAR or a box.
- Suggest labels in other frames; select labels that differ between frames.

### Interface
- Point cloud card on the start screen and *Open frames folder* (`Ctrl+Shift+O`).
- Plain button names and a drawn icon for every button.
- Busy dialog with progress for long work; screen-sized axes and markers; LAS / LAZ support (optional laspy).

### Documentation
- Short README led by a 2 × 3 animation of the main features; the full guide, shortcuts and file notes moved to the wiki.

## 1.0.0 — 2026-11-12

First release: voxel, point cloud and 2D occupancy grid editors, lossless conversions, command line.
