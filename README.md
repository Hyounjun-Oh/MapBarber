<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/media/logo-dark.svg">
    <img src="docs/media/logo-light.svg" alt="MapBarber — a barbershop for robot maps" width="560">
  </picture>
</p>

<p align="center">
  <b>English</b> · <a href="docs/i18n/README.ko.md">한국어</a> · <a href="docs/i18n/README.ja.md">日本語</a> · <a href="docs/i18n/README.zh.md">简体中文</a> · <a href="docs/i18n/README.de.md">Deutsch</a> · <a href="docs/i18n/README.es.md">Español</a>
</p>

> [!NOTE]
> **This is MapBarber 2, written in C++** (Linux). Version 1, written in Python, also runs on Windows and macOS and
> lives on in the branch [`python-legacy`](https://github.com/Hyounjun-Oh/MapBarber/tree/python-legacy).

**A barbershop for robot maps.** Clean and edit OctoMap voxel maps, point clouds and ROS 2D occupancy grids, and label point clouds and LiDAR scan sequences — by hand, or **let a language model label them for you through MCP** while you watch and correct. Everything runs offline, in one window, and a cloud of a hundred million points is on screen in two seconds.

<p align="center"><sub>C++20 · Qt 6 · Linux · MIT License · MCP auto-labeling</sub></p>

<table align="center">
  <tr>
    <td align="center"><a href="https://youtu.be/LkjfswmHn80"><img src="https://img.youtube.com/vi/LkjfswmHn80/hqdefault.jpg" width="400" alt="MapBarber 2 — video"></a><br><b>MapBarber 2</b> at a glance</td>
    <td align="center"><a href="https://youtu.be/CkgapMGQ6hI"><img src="https://img.youtube.com/vi/CkgapMGQ6hI/hqdefault.jpg" width="400" alt="Auto-labeling with MCP — video"></a><br><b>Auto-labeling with MCP</b> — a language model labels a scan</td>
  </tr>
</table>

## Features

![Voxel editor, point cloud editor, 2D grid editor, point cloud labeling, 3D object labeling and auto 3D box labeling](docs/media/home.webp)

<sub>LiDAR scenes: [KITTI raw dataset](https://www.cvlibs.net/datasets/kitti/raw_data.php), drive 2011_09_26_0005 (Geiger et al., CC BY-NC-SA 3.0), frame 0 labeled by hand. Recorded with version 1; the tools are the same here.</sub>

- **Voxel editor** — OctoMap `.bt` / `.ot`: erase, add, floating islands, box, slice, ruler, labels; seven million voxels are on screen in 0.9 s.
- **Point cloud editor** — PCD, PLY, LAS/LAZ, text, `.bin`, `.npy`, `.npz`: noise filters, thinning, ground, colour by any field; every field is kept on save.
- **2D grid editor** — ROS map_server maps: pen, line, rectangle, fill, speckles, border trim, origin.
- **Point cloud labeling** — classes, label brush, smart pick (one click per object, plane or surface), protection of labeled points, review tools.
- **3D object labeling** — split a class into objects and give each an upright 3D box; a few mislabeled points do not stretch a box.
- **Auto 3D box labeling** — boxes and point labels carried forwards or backwards in time through a scan sequence.
- **Auto-labeling with a language model (MCP)** — Claude, ChatGPT (Codex) or Gemini looks at the cloud from every side and at the photos taken with the scan, labels every point, makes a 3D box per object and checks its own work, in your window or on its own.

Also: open **benchmark datasets** (KITTI object, tracking and raw, SemanticKITTI, nuScenes, Argoverse 2) with their own labels and boxes, **benchmark export** (SemanticKITTI, KITTI object, tracking and tracklets, nuScenes, OpenPCDet), lossless **conversion** between the three map types, safety copies of unsaved work, and a **command line** for batch work.

Detailed usage, every shortcut and the file notes are in the **[wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)**.

## Quick start

```bash
git clone https://github.com/Hyounjun-Oh/MapBarber.git
cd MapBarber
./mapbarber.sh                                  # empty window — drop maps onto it
./mapbarber.sh map.bt scan.pcd drive/           # or open files, folders of frames and datasets, one tab each
./mapbarber.sh scan.pcd -o map.bt -r 0.1        # or work without a window: points into an OctoMap of 10 cm voxels
```

That is all, on any Linux PC with a graphics driver for OpenGL 3.3. The first run installs what is missing from the system's packages (apt, dnf, pacman or zypper) and builds the program in one to four minutes; later runs start at once. Without administrator rights, compilers and Qt are downloaded into `build/tools` instead, and nothing else on the computer is changed. Tried from nothing on Ubuntu 20.04, 22.04 and 24.04, Debian 12, Fedora, Arch and openSUSE Tumbleweed (x86-64).

## New in 2

- **Auto-labeling through MCP** — the heart of version 2. A language model gets the editor as tools: it looks (pictures of the cloud, photos taken with the scan), chooses (boxes, lassos, smart pick, segments that stop at object borders), labels, makes and tracks 3D boxes, finds its own mistakes and writes benchmark files — every step in your window, every step one Ctrl+Z away
- **Written anew in C++20** with Qt 6 and its own OpenGL view: 154 KITTI-sized frames (20 million points) are on screen in 0.3 s with 149 MB of memory — version 1 took 7 s and 2.4 GB
- **The same labels**: the same steps give the same labels, boxes and files as version 1; the tests compare file by file
- **One script on any Linux PC**: `./mapbarber.sh` installs, builds and starts

![Auto-labeling through MCP: a Claude session labels a KITTI scan in 298 tool calls, replayed step by step, then the result from every side](docs/media/mcp_labeling.gif)

<sub>A real Claude session, replayed call by call; the result equals the saved labels point for point. LiDAR scan and photo: <a href="https://www.cvlibs.net/datasets/kitti/raw_data.php">KITTI raw dataset</a>, drive 2011_09_26_0057 (Geiger et al., CC BY-NC-SA 3.0).</sub>

## Auto-labeling with a language model (MCP)

`build/app/mapbarber-mcp` is an [MCP](https://modelcontextprotocol.io) server: any assistant that can start a local MCP server can work with MapBarber. All of it is off unless you register the server or start the window with an `--mcp` option.

**Two ways to work**

```bash
# 1. In the window: the model works on what you see, and you see (and can undo) what it does
./mapbarber.sh --mcp                                  # it looks, selects and suggests labels for you to accept
./mapbarber.sh --mcp-full --mcp-root /data/lidar      # it operates the window: opens documents below that folder,
                                                      # labels, sets the rules, turns the view, saves after a confirmation
#    server to register:  /path/to/MapBarber/build/app/mapbarber-mcp --window

# 2. On its own, without a window, below the folders you allow (repeat --root for more)
#    server to register:  /path/to/MapBarber/build/app/mapbarber-mcp --root /data/lidar --allow-edits --allow-pictures
```

| Window option | Without a window | The model may also … |
|---|---|---|
| `--mcp` | *(none)* | look, select, and suggest labels that you accept or reject |
| `--mcp-edits` | `--allow-edits` | label directly, accept suggestions, make objects and 3D boxes |
| `--mcp-pictures` | `--allow-pictures` | see pictures of the cloud and the scan's photos (they are sent to the model's provider) |
| `--mcp-writes` | `--allow-writes` | save and export — each time after a dry run and a confirmation word |
| `--mcp-control` | — | open documents, change the protection rules, undo your steps, turn the view |
| `--mcp-full` | — | all four above |
| `--mcp-eval-dir DIR` | `--eval-dir DIR` | write snapshots of the labels and a log of every call, for measuring |

### Connect your assistant

Build first (`./mapbarber.sh` once), then register the server with your client. The examples use the window server; for the windowless one, replace `--window` with `--root /data/lidar --allow-edits --allow-pictures`.

**Claude Code**

```bash
claude mcp add mapbarber-window -- /path/to/MapBarber/build/app/mapbarber-mcp --window
```

**Claude Desktop** — `~/.config/Claude/claude_desktop_config.json` (Linux)

```json
{
  "mcpServers": {
    "mapbarber-window": {
      "command": "/path/to/MapBarber/build/app/mapbarber-mcp",
      "args": ["--window"]
    }
  }
}
```

**ChatGPT — Codex CLI** (the ChatGPT desktop app and the Codex IDE extension read the same `~/.codex/config.toml`; MapBarber runs on Linux, so on Linux this is the Codex CLI)

```bash
codex mcp add mapbarber-window -- /path/to/MapBarber/build/app/mapbarber-mcp --window
```

or in `~/.codex/config.toml`:

```toml
[mcp_servers.mapbarber-window]
command = "/path/to/MapBarber/build/app/mapbarber-mcp"
args = ["--window"]
tool_timeout_sec = 600      # large clouds: some tools take longer than the default 60 s
```

**Gemini CLI**

```bash
gemini mcp add -s user mapbarber-window /path/to/MapBarber/build/app/mapbarber-mcp -- --window
```

or in `~/.gemini/settings.json`:

```json
{
  "mcpServers": {
    "mapbarber-window": {
      "command": "/path/to/MapBarber/build/app/mapbarber-mcp",
      "args": ["--window"],
      "timeout": 600000
    }
  }
}
```

ChatGPT on the web and other clients that reach MCP servers only over the internet cannot be used: MapBarber opens no network port, by design. Labeling by sight needs a client that passes the images of tools to the model (Claude and Gemini CLI do); without pictures the model still has counts, extents and lists. After rebuilding MapBarber, restart the window and the client so that both run the new program.

To watch the work, register the window server (`--window`). A client given only the windowless server and asked to work "in the viewer" may try to operate the window with simulated mouse and keyboard input (this has happened with Codex): tell it to use the MapBarber tools only — the server and the labeling skill below tell it too.

### Step by step

1. **Build once:** `./mapbarber.sh` (it installs what is missing and builds `build/app/mapbarber-mcp` with the window).
2. **Register the server** with your assistant, as above. This is done once.
3. **Start the window with MCP on** and open a scan in it, for example
   `./mapbarber.sh --mcp-full --mcp-root /data/lidar /data/lidar/drive_0005`. The status bar says *MCP on*.
4. **Start the assistant.** When it connects, the status bar says *MCP connected*. To check from the assistant's side:
   `/mcp` in Claude Code and Gemini CLI, `codex mcp list` for Codex.
5. **Ask** (see below). Each tool the model runs is named in the status bar; every change is drawn at once and is one
   Ctrl+Z away.
6. **Save.** When the model calls `save` or `export`, the first call only lists the files and gives a confirmation word;
   it asks you, and writes only when you agree.

With photos taken with the scan (colour pictures with camera poses, or camera 2 of a KITTI document), tell the model
where they are: with `--mcp-pictures` (part of `--mcp-full`) it uses them to tell objects apart — see
[Opening photos](docs/MCP.md#opening-photos). With several MapBarber windows open, register `mapbarber-mcp --window PID`
with the process number of the window to work in.

### A session

Open a scan in the window, then ask, for example:

> *Label every point of the frames in front with the SemanticKITTI classes, make a 3D box for each car, pedestrian and cyclist, check your work with find_problems, and tell me what saving would write.*

The server tells the model how to work well: split the cloud into segments that stop at object borders, choose by pictures, lassos and photos, snap the choice to segments, paint each object as its own object, fill the gaps inside segments, and repeat until `find_problems` reports nothing. You see every step in the window and can take any of them back with Ctrl+Z. For measuring speed and accuracy without your hand, run the server on its own with `--allow-edits --allow-writes --eval-dir DIR`: every call is recorded and `snapshot` writes the labels into `DIR`.

### Labeling skill

[`skills/mapbarber-labeling`](skills/mapbarber-labeling/SKILL.md) teaches the model how to label well: read all 360° of the cloud, write a scene note, split it into clusters and segments, decide each cluster by size, shape, place, context and photo (an evidence vote when unsure), divide the ground into bands, box every object with sensible sizes and headings, and check every frame. It is an [Agent Skill](https://agentskills.io) — one `SKILL.md` that Claude, ChatGPT (Codex) and Gemini read alike:

```bash
# Claude Code
mkdir -p ~/.claude/skills && cp -r skills/mapbarber-labeling ~/.claude/skills/
# ChatGPT (Codex CLI) and Gemini CLI both read ~/.agents/skills
mkdir -p ~/.agents/skills && cp -r skills/mapbarber-labeling ~/.agents/skills/
# or, in Gemini CLI only
gemini skills install https://github.com/Hyounjun-Oh/MapBarber.git --path skills/mapbarber-labeling
```

Restart the client. The skill comes in by itself when you ask to label with MapBarber; to call it by name, use `/mapbarber-labeling` in Claude Code or `$mapbarber-labeling` in Codex (`/skills` lists the skills in Codex and Gemini CLI). Copying it into a project instead (`.claude/skills/`, `.agents/skills/`) keeps it to that project.

### When something does not work

| The model says | What to do |
|---|---|
| `no_window` | Start the window with an `--mcp` option (step 3); a window started without one has MCP off. |
| `no_document` | Open a scan in the window, or let the model open one (`--mcp-control` or `--mcp-full` with `--mcp-root`). |
| `not_allowed` | The path lies outside the allowed folders: start the window with `--mcp-root` above it, or the server with `--root`. |
| `busy` | You are painting or a dialog is open in the window; finish it and ask again. |
| a tool or argument it does not know | The client still holds the tool list of an older build: restart the window and the client (in Claude Code, `/mcp` → reconnect). `info` with `describe` gives the current description of a tool. |
| a timeout | Large clouds: raise the client's tool timeout (Codex `tool_timeout_sec`, Gemini `timeout`). |

No network port is opened, files are opened below the folders you name only, nothing is written without a dry run and a confirmation, and no tool deletes files or runs code. Keep `save` and `export` out of your client's auto-approve list. Every tool, option and safety rule: [docs/MCP.md](docs/MCP.md).

## Documentation

The **[wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)** is the full guide: [Getting started](https://github.com/Hyounjun-Oh/MapBarber/wiki/Getting-Started) · [Point cloud labeling](https://github.com/Hyounjun-Oh/MapBarber/wiki/Labeling) · [Smart pick](https://github.com/Hyounjun-Oh/MapBarber/wiki/Smart-Pick) · [3D object labeling](https://github.com/Hyounjun-Oh/MapBarber/wiki/3D-Boxes) · [Auto 3D box labeling](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-3D-Box-Labeling) · [Auto-labeling with MCP](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-Labeling-with-MCP) · [Benchmark datasets](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Datasets) · [Benchmark export](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Export) · [Frame sequences](https://github.com/Hyounjun-Oh/MapBarber/wiki/Frame-Sequences) · [Keyboard shortcuts](https://github.com/Hyounjun-Oh/MapBarber/wiki/Keyboard-Shortcuts) · [Files and formats](https://github.com/Hyounjun-Oh/MapBarber/wiki/Files-and-Formats) · [Command line](https://github.com/Hyounjun-Oh/MapBarber/wiki/Command-Line) · [FAQ](https://github.com/Hyounjun-Oh/MapBarber/wiki/FAQ) — also in [한국어](https://github.com/Hyounjun-Oh/MapBarber/wiki/Home-ko).

In this repository: [MCP](docs/MCP.md) (tools for a language model) · [design](docs/DESIGN.md) (structure, memory and how the results are kept equal to version 1).

## Development

```bash
cmake --preset debug-asan && cmake --build --preset debug-asan      # ASan + LSan + UBSan
python3 tools/run_tests.py build/debug-asan/mapbarber_tests         # the tests may write to a folder of their own only
cmake --preset release && cmake --build --preset release            # measurements
```

Needs g++ 11 or later (C++20), CMake 3.22 (3.25 for the presets), Eigen, nlohmann-json, zlib, LZ4 and zstd; Qt 6.2 and OpenGL 3.3 for the window; Catch2 3 and liboctomap for the tests. LASzip is optional: without it LAZ files are refused with a reason. The tests compare with what version 1 computes (`tools/make_goldens.py`).

## License and citation

[MIT](LICENSE) © 2026 Hyounjun Oh. Keep the copyright notice in copies, and cite MapBarber in work that uses it:

> H. Oh, *MapBarber*, v2.0.1, 2026. https://github.com/Hyounjun-Oh/MapBarber

```bibtex
@software{oh2026mapbarber,
  author  = {Oh, Hyounjun},
  title   = {MapBarber},
  version = {2.0.1},
  year    = {2026},
  url     = {https://github.com/Hyounjun-Oh/MapBarber}
}
```

Third-party works keep their own licenses — the pictures with KITTI data are CC BY-NC-SA 3.0: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
