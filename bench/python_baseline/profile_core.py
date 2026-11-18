"""Memory of the Python version's core data path on KITTI drive 0005 (154 frames), stage by stage (no GUI)."""
import os, sys, time, shutil, tempfile
sys.path.insert(0, os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")))
import numpy as np

def rss():
    for line in open("/proc/self/status"):
        if line.startswith("VmRSS"):
            return int(line.split()[1]) / 1024
def mark(name, t0, before):
    now = rss()
    print(f"{name:<46} {now:8.0f} MB   (+{now - before:7.0f})   {time.time() - t0:6.2f} s")
    return now

drive = os.path.abspath(sys.argv[1])  # a KITTI raw drive folder (only read; a symlinked copy is used)
work = tempfile.mkdtemp()
copy = os.path.join(work, "drive")
os.makedirs(copy)
os.symlink(os.path.join(drive, "velodyne_points"), os.path.join(copy, "velodyne_points"))
shutil.copytree(os.path.join(drive, "oxts"), os.path.join(copy, "oxts"))
for name in os.listdir(os.path.dirname(drive)):
    if name.startswith("calib_"):
        shutil.copy(os.path.join(os.path.dirname(drive), name), work)

from mapbarber import cloud, frames, labels, convert
from scipy.spatial import cKDTree
r = rss(); print(f"{'imports (numpy, scipy, mapbarber core)':<46} {r:8.0f} MB")
t = time.time(); seq = frames.Sequence(copy); r = mark("Sequence (154 frames found, poses)", t, r)
t = time.time(); xyz, table, starts = seq.merge(range(len(seq))); r = mark(f"merge all frames: {len(xyz):,} points", t, r)
print(f"   xyz {xyz.dtype} {xyz.nbytes/2**20:.0f} MB, table {table.dtype.itemsize} B/pt {table.nbytes/2**20:.0f} MB")
t = time.time(); pc = cloud.PointCloud(xyz, table); r = mark("PointCloud(xyz, table)", t, r)
t = time.time(); layer = labels.LabelLayer(len(xyz)); r = mark("LabelLayer (class, object, pending)", t, r)
t = time.time(); chunks = cloud.PointChunks(pc.xyz, pc.alive); r = mark("PointChunks (spatial chunks for drawing)", t, r)
t = time.time(); tree = cKDTree(pc.xyz); r = mark("cKDTree over all points (smart pick, filters)", t, r)
del tree
t = time.time(); keys = convert.points_to_voxels(pc.xyz, 0.1); r = mark(f"points -> voxels 0.1 m: {len(keys):,} voxels", t, r)
print(f"peak RSS {int(open('/proc/self/status').read().split('VmHWM:')[1].split()[0]) / 1024:.0f} MB")
shutil.rmtree(work)
