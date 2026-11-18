"""Memory of the running app (Qt + VTK) with all 154 frames of KITTI drive 0005 on screen."""
import os, sys, time, shutil, tempfile
sys.path.insert(0, os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")))
def rss(key="VmRSS"):
    return int(open("/proc/self/status").read().split(key + ":")[1].split()[0]) / 1024
drive = os.path.abspath(sys.argv[1])  # a KITTI raw drive folder (only read; a symlinked copy is used)
work = tempfile.mkdtemp(); copy = os.path.join(work, "drive"); os.makedirs(copy)
os.symlink(os.path.join(drive, "velodyne_points"), os.path.join(copy, "velodyne_points"))
shutil.copytree(os.path.join(drive, "oxts"), os.path.join(copy, "oxts"))
for name in os.listdir(os.path.dirname(drive)):
    if name.startswith("calib_"):
        shutil.copy(os.path.join(os.path.dirname(drive), name), work)
from mapbarber.qt import QtWidgets
for n in ("critical", "warning", "information", "question"):
    setattr(QtWidgets.QMessageBox, n, staticmethod(lambda *a, **k: QtWidgets.QMessageBox.Yes))
from mapbarber.app import launch
app, window = launch(None, "en"); window.resize(1280, 760)
def pump(s):
    end = time.time() + s
    while time.time() < end: app.processEvents()
pump(0.5); print(f"app started                         {rss():7.0f} MB")
window.open(copy); pump(1.0); editor = window.editor
print(f"drive open, frame 0 on screen       {rss():7.0f} MB")
t = time.time(); editor.show_frames(list(range(len(editor.sequence)))); pump(2.0)
print(f"all 154 frames on screen ({len(editor.cloud.xyz):,} pts) {rss():7.0f} MB   {time.time()-t:.1f} s")
editor.set_colour_mode("class") if hasattr(editor, "set_colour_mode") else None
print(f"peak RSS                            {rss('VmHWM'):7.0f} MB")
for e in window.documents: e.mark_saved()
window.close(); shutil.rmtree(work)
