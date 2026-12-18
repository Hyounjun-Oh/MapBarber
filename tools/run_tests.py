#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber
"""Run a test program so that a mistake in it cannot damage anything.

    python3 tools/run_tests.py build/debug-asan/mapbarber_tests [arguments]
    python3 tools/run_tests.py --display :77 build/debug-asan/mapbarber_app_tests

The program starts in an empty folder of its own and may write below that folder only (Landlock, Linux 5.13 or
later); HOME and the temporary folder lie in it, so that a test which deletes QDir("") - the current folder - cannot
take the source tree with it.
"""
import ctypes
import os
import shutil
import struct
import subprocess
import sys
import tempfile

CREATE, ADD, RESTRICT, NO_NEW_PRIVILEGES = 444, 445, 446, 38
WRITE_FILE = 1 << 1
WRITES = WRITE_FILE | sum(1 << bit for bit in range(4, 15))  # write, remove, make, rename, truncate


def lock(folder):
    libc = ctypes.CDLL(None, use_errno=True)

    def call(number, *arguments):
        result = libc.syscall(number, *arguments)
        if result < 0:
            raise OSError(ctypes.get_errno(), "Landlock: " + os.strerror(ctypes.get_errno()))
        return result
    rules = call(CREATE, ctypes.create_string_buffer(struct.pack("<Q", WRITES)), 8, 0)
    for path, rights in ((folder, WRITES), ("/dev/null", WRITE_FILE), ("/dev/dri", WRITE_FILE), ("/dev/nvidiactl", WRITE_FILE), ("/dev/nvidia0", WRITE_FILE)):
        if os.path.exists(path):
            place = os.open(path, os.O_PATH)
            call(ADD, rules, 1, ctypes.create_string_buffer(struct.pack("<Qi", rights, place)), 0)
            os.close(place)
    if libc.prctl(NO_NEW_PRIVILEGES, 1, 0, 0, 0):
        raise OSError("prctl")
    call(RESTRICT, rules, 0)


def main(arguments):
    display = None
    if arguments[:1] == ["--display"]:
        display, arguments = arguments[1], arguments[2:]
    program = os.path.abspath(arguments[0])
    folder = tempfile.mkdtemp(prefix="mapbarber_tests_")
    environment = dict(os.environ, HOME=folder, TMPDIR=folder, XDG_RUNTIME_DIR=folder)
    if display:
        environment.update(DISPLAY=display, QT_QPA_PLATFORM="xcb")
    try:
        return subprocess.run([program] + arguments[1:], cwd=folder, env=environment, preexec_fn=lambda: lock(folder)).returncode
    finally:
        shutil.rmtree(folder, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
