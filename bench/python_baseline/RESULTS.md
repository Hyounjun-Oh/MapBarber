# Python baseline (2026-11-18)

KITTI raw 2011_09_26_0005, 154 frames, 18,746,749 points; MapBarber Python at commit cd77c0f + uncommitted
dataset work. Read through a symlinked copy (the original folder is only read).

```
profile_core.py
imports (numpy, scipy, mapbarber core)            61 MB
Sequence (154 frames found, poses)                62 MB   (+      1)     0.01 s
merge all frames: 18,746,749 points             1872 MB   (+   1809)     1.37 s
   xyz float64 429 MB, table 20 B/pt 358 MB
PointCloud(xyz, table)                          1872 MB   (+      0)     0.21 s
LabelLayer (class, object, pending)             1979 MB   (+    107)     0.03 s
PointChunks (spatial chunks for drawing)        2111 MB   (+    132)     3.51 s
cKDTree over all points (smart pick, filters)   2542 MB   (+    431)     4.59 s
points -> voxels 0.1 m: 2,800,681 voxels        2113 MB   (+   -429)     4.24 s
peak RSS 4112 MB

profile_gui.py (Xvfb, Mesa)
app started                                      321 MB
drive open, frame 0 on screen                    465 MB
all 154 frames on screen (18,746,749 pts)       2403 MB   7.0 s
peak RSS                                        3838 MB
```

C++ (`tools/sequence_memory`, release): all frames mapped 0 MiB anon; editor state for every frame 311 MiB anon
(17.4 B per point), 0.11 s; peak RSS 602 MiB of which 290 MiB are file pages the OS can drop.
