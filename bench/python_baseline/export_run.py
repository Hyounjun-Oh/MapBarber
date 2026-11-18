"""The editor's "Export in standard formats…" with the Python version, for comparison with tools/export_run.cpp.

    QT_QPA_PLATFORM=offscreen ~/mapbarber/.venv/bin/python bench/python_baseline/export_run.py <frames or dataset[::part]> <output>

Opens the sequence in a hidden window as a person would, then writes SemanticKITTI, KITTI object, KITTI tracking,
tracklets, nuScenes and OpenPCDet (no suggestions).
"""
import os
import resource
import sys
import time

sys.path.insert(0, os.environ.get("MAPBARBER_PY", os.path.expanduser("~/mapbarber")))
from mapbarber.qt import QtWidgets  # noqa: E402
from mapbarber.app import launch  # noqa: E402


def main(path, out):
    for name in ("critical", "warning", "information", "question"):
        setattr(QtWidgets.QMessageBox, name, staticmethod(lambda *args, **kw: QtWidgets.QMessageBox.No))
    QtWidgets.QInputDialog.getItem = staticmethod(lambda *args, **kw: (args[3][0], True))
    app, window = launch(None, "en")
    window.ask_losses = lambda fmt, lines: True
    start = time.perf_counter()
    assert window.open(path), path
    app.processEvents()
    editor = window.editor
    os.makedirs(out, exist_ok=True)
    editor.export_standard(out, {"semantic": True, "kitti": True, "tracking": True, "tracklets": True, "nuscenes": True, "pcdet": True})
    seconds = time.perf_counter() - start
    peak = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1024
    print(f"{editor.sequence.title}: {len(editor.sequence)} frames in {seconds:.2f} s (open + export); peak RSS {peak:.0f} MiB")
    editor.mark_saved()
    window.close_all(ask=False)


if __name__ == "__main__":
    main(*sys.argv[1:3])
