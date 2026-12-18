# MapBarber 2 design

MapBarber 2 is version 1 (written in Python, branch `python-legacy`) written anew in C++20. It has three aims: the same
results for the same steps, far less memory and a faster view, and an editor a language model can use as tools (MCP,
[MCP.md](MCP.md)).

## Structure

```
mapbarber_core   data, files, algorithms and the MCP tool layer. No Qt: tested without a screen, usable from other programs (ROS 2 nodes …)
mapbarber_app    Qt 6 Widgets window with its own OpenGL 3.3 view, the editors and panels
mapbarber-cli    command line (info, cleaning, conversion, export)
mapbarber-mcp    MCP server (on its own, or attached to the window)
```

| Area | Where (`src/core/.../mapbarber/`) | Uses |
|---|---|---|
| Point files, label files, safe saving | `io` | PCD, PLY, text, `.bin`, NPY/NPZ written in house; LAS/LAZ through LASzip (optional); saving writes a new file, then swaps it in |
| OctoMap, voxels, 2D grids, conversions | `maps` | .bt/.ot read and written in house (the tests check them against liboctomap); sorted compressed keys in memory |
| Filters, connected components, smart pick, segments, box fitting, tracking | `algo`, `spatial` | nanoflann (a KD-tree per frame), union-find, Eigen (point-to-plane ICP) |
| Classes, labels, objects, box files | `labels` | `labels.yaml`, `boxes/*.json` (values read are kept) |
| Frame sequences, datasets, export | `frames`, `datasets`, `export` | KITTI object, tracking and raw, SemanticKITTI, nuScenes, Argoverse 2 (own feather reader), OpenPCDet |
| Editing session, undo, MCP tools | `session` | `Document`, `LabelEditor`, `Commands` (JSON request → editor → JSON answer) |
| MCP server, confinement, window link | `mcp` | JSON-RPC one message a line, Landlock, Unix socket |
| Memory parts | `memory` | `Buffer`, `BitSet`, `MappedFile`, `Ledger` |
| Camera, drawing | `view`, `src/app/render` | OpenGL 3.3 directly; colours from tables in the shaders |
| Translations | `share/locales` | the JSON of version 1's six languages, as they are |

## Keeping the results equal

- Version 1 is the **reference**. `tools/make_goldens.py` uses the version 1 package to write small synthetic inputs and
  the expected outputs (label files, boxes, KITTI and nuScenes output, voxel keys, command line output …) into
  `tests/golden/`; the C++ tests pass only when they give the same output for the same input.
- Deterministic file output (KITTI lines, SemanticKITTI `.label`, `.bt` round trips, PCD …) must be the same byte for
  byte. Editing sessions replay version 1's steps and compare the state after each one.
- Real data (KITTI, nuScenes) is not part of the repository.
- The MCP tools call the editor and have no algorithms of their own: the result is the same whether done in the window
  or through the tools.

## Memory

- **Ownership.** No `new`, `delete` or `malloc` by hand. Large arrays are `memory::Buffer<T>` (64 B aligned, move only,
  copies through `clone()`), objects `unique_ptr`; only snapshots that do not change are shared between threads
  (`shared_ptr<const T>`). Access without ownership through `span`.
- **Accounting and limits.** Every large buffer is recorded in `memory::Ledger` by category (points, labels, index,
  undo, render, scratch). Allocations over a limit are refused; large jobs check `fits()` first and work frame by frame
  or tell the user.
- **Layout.** Coordinates are float32 relative to a frame (or chunk) origin in double. Frame numbers are not stored per
  point. Point states are bits; labels are class u16 + object u16. Scans that are only read stay memory-mapped and are
  copied only when they change.
- **Drawing.** No colours are made on the CPU: the 16 bytes of each point in the scan file go to the graphics card as
  they are, and class or intensity is coloured by a table in the shader. Changing the colouring or hiding a class
  uploads nothing again.
- **Indexes and undo.** KD-trees are built per frame when needed (LRU), not over all points. Undo records only the
  points that changed (index + previous value) and drops the oldest steps beyond a byte limit.

## Tests

```bash
cmake --preset debug-asan && cmake --build --preset debug-asan                  # ASan + LSan + UBSan
python3 tools/run_tests.py build/debug-asan/mapbarber_tests                     # core
python3 tools/run_tests.py --display :77 build/debug-asan/mapbarber_app_tests   # window (needs an X server)
```

`tools/run_tests.py` runs a test program in an empty temporary folder and lets it write below that folder only
(Landlock), so that code which deletes folders cannot reach the source tree through an empty path.

## Risks

| Risk | Answer |
|---|---|
| Memory errors (use after free, out of bounds) | RAII rules, `span`, ASan/UBSan as the default build |
| Behaviour subtly different from version 1 | reference tests, byte comparisons |
| A mapped file changed from outside | size and modification time noted on opening; saving always writes a new file and swaps it in |
| float32 precision | double origins per frame and chunk, tests with large coordinates |
| Graphics memory | counted on its own and shown in the status bar; frames off screen are unloaded |
| Wrong requests from a language model | no network port, allowed folders and Landlock, suggestions by default, writes only after a dry run and a confirmation word, every change one step of undo ([MCP.md](MCP.md)) |
