# MCP: MapBarber as tools for a language model

`mapbarber-mcp` is an MCP (Model Context Protocol) server through which a language model such as Claude, ChatGPT
(Codex) or Gemini looks at point clouds, frames, labels and 3D boxes in MapBarber, suggests labels or (where allowed)
labels directly, and exports benchmark files. `./mapbarber.sh` builds it into `build/app/` together with the window.

Everything is off by default. It works only when the server is registered with a client or the window is started with
an `--mcp` option.

## Two ways to work

| | Without a window | In the window |
|---|---|---|
| Start | `mapbarber-mcp --root <folder>` | window: `./mapbarber.sh --mcp`, server: `mapbarber-mcp --window` |
| Document | the model opens it with `open` (below the allowed folders only) | the tab in front, opened by the user; with `--mcp-control` the model opens documents too |
| Screen | none (suits repeatable measurements) | every change is drawn at once and is undone with Ctrl+Z |
| Saving | only with `--allow-writes`, after a dry run and a confirmation | only with `--mcp-writes`, after a dry run and a confirmation (through the window's own save) |

To let the model operate the whole window, start it with `./mapbarber.sh --mcp-full` (all four options below).
The model can open documents below the folders given with `--mcp-root <folder>` and below the folder of a document the
user has already opened in the window.

### Registering with a client

Any client that can start a local MCP server (standard input and output) works. The server is the same for every
client: `build/app/mapbarber-mcp --window` for the window, `build/app/mapbarber-mcp --root <folder> [--allow-edits
--allow-pictures …]` without one.

```bash
# Claude Code
claude mcp add mapbarber-window -- /path/to/MapBarber/build/app/mapbarber-mcp --window
claude mcp add mapbarber -- /path/to/MapBarber/build/app/mapbarber-mcp --root /data/lidar    # without a window; repeat --root for more folders

# ChatGPT: Codex CLI (shares ~/.codex/config.toml with the ChatGPT desktop app and the Codex IDE extension)
codex mcp add mapbarber-window -- /path/to/MapBarber/build/app/mapbarber-mcp --window

# Gemini CLI (-s user writes ~/.gemini/settings.json; the default is the project's .gemini/settings.json)
gemini mcp add -s user mapbarber-window /path/to/MapBarber/build/app/mapbarber-mcp -- --window
```

Claude Desktop takes the server as `command` and `args` under `mcpServers` in `~/.config/Claude/claude_desktop_config.json`.
On large clouds a single tool can take more than a minute, so set `tool_timeout_sec = 600` for Codex and
`"timeout": 600000` for Gemini. Configuration examples: [README](../README.md#connect-your-assistant). Clients that reach
MCP servers only over the internet (such as ChatGPT on the web) cannot be used: no network port is opened.
`picture` and `photos` return images, so they are of use only with clients that pass images to the model (Claude and
Gemini CLI do).

A labeling skill for the model — how to read a scan, decide each cluster, box objects and check a frame — is in
[`skills/mapbarber-labeling`](../skills/mapbarber-labeling/SKILL.md); how to add it to Claude, Codex or Gemini:
[README › Labeling skill](../README.md#labeling-skill).

### Step by step (in the window)

1. Build once: `./mapbarber.sh`.
2. Register the server with the client (above). Once is enough.
3. Start the window with an option and open a scan: `./mapbarber.sh --mcp-full --mcp-root /data/lidar /data/lidar/drive`.
   The status bar says *MCP on*.
4. Start the client. The status bar says *MCP connected* (from the client: `/mcp` in Claude Code and Gemini CLI,
   `codex mcp list` for Codex).
5. Ask. The status bar names each tool run; every change is drawn at once and is one step of Ctrl+Z.
6. `save` and `export` first list the files and give a confirmation word; the model asks before writing.

With several windows open, give the server the window's process number: `mapbarber-mcp --window PID`.

Options widen what the model may do. Without any, it may look and suggest.

| Without a window | In the window | Meaning |
|---|---|---|
| (none) | `--mcp` | look, select points, **suggest** labels (the user accepts or rejects them) |
| `--allow-edits` | `--mcp-edits` | label directly, accept suggestions, make objects and 3D boxes (in memory) |
| `--allow-pictures` | `--mcp-pictures` | the `picture` and `photos` tools; pictures are sent to the model's provider |
| `--allow-writes` | `--mcp-writes` | `save` and `export`: into the work folder only, after a dry run and a confirmation word |
| — | `--mcp-control` | what is otherwise the user's in the window: open other documents, change the protection rules, undo the user's steps, turn the view (`view`) |
| — | `--mcp-full` | all four above |
| `--eval-dir DIR` | `--mcp-eval-dir DIR` | evaluation folder: `snapshot` and a record of every call |

Keep `save` and `export` out of the client's auto-approve list (a person confirms each time).

## Tools

| Tool | What it does | Offered |
|---|---|---|
| `open` | Opens a file, a folder of frames or a sequence of a dataset. In the window: chooses which frames of the document in front are looked at (with control: opens in a new tab or brings an open tab to the front) | always |
| `info` | Frames, points and classes, frames looked at, what is allowed, the clip. `timing: true`: calls made and time taken (kept across reopening). `describe: <tool>`: the tool's current description and arguments (when the client holds an older copy) | always |
| `class_stats`, `list_objects`, `list_boxes` | Points per class, objects, the 3D boxes of frames | always |
| `find_problems` | Places worth a second look: unlabeled clusters, labels that disagree with their neighbours, small islands, conflicts between frames, labels that bled over (`mixed_objects`: other classes inside an object, `split_objects`: detached pieces, `mixed_segments`: other classes inside a segment) | always |
| `select` | Choose points: sphere, box, turned box (`oriented_box`), class, object, rectangle on a camera's screen, lasso (`polygon`), region of a photo (`photo`), smart pick, segment, problem, all, invert, back; for cleaning: outliers, sparse, surplus, ground, streaks along a ray (`streaks`). `snap` makes any way of choosing take whole segments. `of_class` keeps given classes (the protection rules aside), `how: intersect`. The answer gives counts per class, how many the rules held back, and a `selection` number | always |
| `label` | Gives a class to the chosen points, to what `choose` finds (the arguments of `select`, in the same call) or to a sphere. Suggestions by default; with edits `as: label`, `overwrite_classes` (over these classes only), `overwrite` (over any class), `own_object` / `object` (a new or an existing object), `replace_objects` (objects it may cut into), `dry_run` (only tell what would change), `frame` (one frame only), `selection` (refused if the selection changed). A label that would cover less than half of another object leaves that object alone. The answer gives the classes the points had, the objects touched and the pieces of objects | always |
| `classes` | Add a class; with edits also edit, remove and presets | always (add) |
| `clip` | The shown range (low, high) and a slicing plane (axis, position, side kept, tilt). Hidden points are left out of choosing, labeling and pictures | always without a window, with control in the window |
| `suggestions` | Reject suggestions, fill gaps (`within: segments`, or a `low` / `high` region as a whole, without sampling), carry labels to other frames, import a label file. Accepting needs edits | always |
| `segments` | Cuts a region (up to 8 million points) into small pieces that do not cross object borders: it stops where the surface bends (`angle`), the colour changes (`colour`) or it creases (`crease`). List (points, extent, shape, class, object, purity), cut again, merge. Labels are not changed | always |
| `objects` | Split, merge, dissolve, give an object another class (`set_class`, its boxes too), take leftover points | with edits |
| `boxes` | Make 3D boxes (fitted to points, or by numbers with `add`), refit, change numbers and class (`set`), delete, track | with edits |
| `points` | Delete the chosen points (a single cloud only) | with edits |
| `rules`, `history` | Protection rules, undo. In the window, changing rules and undoing the user's steps need control | always |
| `picture` | A picture (PNG) from above, front, side, at an angle or from a camera of the model's own. The camera in the answer goes straight into rectangle and lasso selections | with pictures |
| `photos` | Photos taken with the scan: `open` (colour and depth file names, an .npz with camera matrices and poses; a KITTI object, tracking or raw document opens without arguments, using camera 2 of each frame with that frame's calibration, photo k showing only the points of frame k), `find` (which photos show a point or the selection), `show` (part of a photo with the selection or the labels drawn over it). With depth pictures only the points the camera really saw are used | with pictures |
| `view` | Turns the window's view | in the window, with control |
| `save`, `export` | Save into the work folder, export in benchmark layouts (dry run, then a confirmation word) | with writes |
| `snapshot` | Writes the current labels into the evaluation folder without asking (suggestions included, saved or not) | with an evaluation folder |

No tool runs code or scripts, and no tool deletes files. A cloud whose points were deleted is written, without a window,
only to a new file with `save` `as` (the file it was opened from is not written over).

### Opening photos

```json
{"action": "open", "folder": "/data/frames/run1", "color": "color/%06d.jpg", "depth": "depth/%06d.png"}
```

The array names in `source` (default `meta.npz`) default to `K_color`, `T_W_C` (camera to world, 4×4 per photo),
`D_color` (k1 k2 p1 p2 k3), `K_depth` and `T_W_D`; give other names as arguments. Depth units default to 1 mm
(`depth_scale` 0.001). The photo folder must lie below an allowed folder too, so in the window give a folder above it
with `--mcp-root`. JPEG is read in builds with libjpeg (PNG always).

### Evaluation folder

`--mcp-eval-dir DIR` for the window, `--eval-dir DIR` for the server on its own. Every call adds a line to
`DIR/mcp_calls.jsonl` (time, tool, success, duration, arguments); `snapshot` writes into `DIR/<name>/` the labels
(sequences: `labels/<frame>.label`; a single cloud: `labels.npz` with words, pending and removed), the boxes, the
classes and `snapshot.json`.

### In the window

- Work that touches the window's panels, view or dialogs (`open`, `save`, `view`, `clip`) runs on the window's own
  thread; the other tools run on a worker thread.
- A model's requests open no dialogs, so they do not take the keyboard from a user working in another window. Progress
  is shown in the status bar, and the cursor is busy only over this window. While a request runs, this window takes no
  input. Only questions that are the user's to answer, such as fields that saving would lose, open a dialog.
- A client keeps the tool descriptions it read first. After rebuilding, restart the window and the client to see the new
  descriptions; until then `info` with `describe` gives the current ones.

### Clean borders: label by segments

Using the edge of a box, a lasso or a photo region as the edge of a label, or filling gaps by radius again and again,
lets labels bleed into touching objects (a person sitting on a chair, fan-shaped streaks along the rays). Instead:

1. Cut the region you work on with `segments` make (colours are used where the points have them).
2. Give any way of choosing `snap: 0.5`: segments chosen by half or more are taken whole, the rest left out.
3. Label each object with `own_object`. A label that covers less than half of another object leaves it alone (allow it on
   purpose with `replace_objects`).
4. Fill gaps with `fill_gaps` `within: segments`, inside segments only.
5. Fix until `find_problems` `mixed_objects`, `split_objects` and `mixed_segments` report nothing.

For photos opened without depth pictures, `select` by photo works out what the camera saw from the points themselves
(in each 4-pixel cell of the photo, points more than `tolerance` behind the nearest one are left out). `select` by
streaks finds points strung along rays from the scanner (`origin`, or else the middle of the photo cameras).

Note: in clouds that are solid inside objects, such as the centres of occupied voxels of an occupancy map, surface
directions mean little, so the defaults give one large piece (`crease: 0`) or solid blocks (`crease` on). Such maps are
cut well only when reduced to surface points or coloured from photos (not yet available).

### Not yet tools

- The voxel map (OctoMap) editor and the 2D grid editor
- Map conversions (points to voxels, voxels to grids, voxel edits back to points)
- The ruler, choosing a pose file, box CSV export, saving labels only
- "Not here" points for smart pick (it would change the algorithm; growing only inside a box and stopping at labels
  serve instead)

## Troubleshooting

| Answer | Cause and remedy |
|---|---|
| `no_window` | No window with MCP on: start it with an `--mcp` option. |
| `no_document` | Nothing open in the window: open a scan, or allow the model to (`--mcp-control` / `--mcp-full` with `--mcp-root`). |
| `not_allowed` | The path lies outside the allowed folders (`--mcp-root` for the window, `--root` for the server). |
| `busy` | The user is painting or a dialog is open in the window. |
| Unknown tool or argument | The client holds the tool list of an older build: restart the window and the client (Claude Code: `/mcp` → reconnect); `info` with `describe` gives the current description. |
| Timeout | Raise the client's tool timeout (Codex `tool_timeout_sec`, Gemini `timeout`). |

## Safety rules

- **No network port.** Without a window the server speaks over standard input and output; in the window over a Unix
  socket (0600) in the user's runtime folder (`$XDG_RUNTIME_DIR/mapbarber`, 0700). The kernel is asked whether the
  other side is the same user (SO_PEERCRED); if not, it is cut off.
- **Paths.** Absolute paths below the allowed folders only, checked again after links are resolved; links that lead
  outside are refused down to each frame and label file. Error messages carry no file contents or paths (details go to
  standard error, for people only).
- **Kernel confinement (Landlock).** The server process can read only the allowed folders (in window mode the socket
  folder) and cannot use TCP. Writing, with `--allow-writes`, only below the allowed folders. `--must-confine` refuses
  to start without confinement.
- **Edits are suggestions by default.** Suggestions go only on unlabeled points, and the user accepts or rejects them.
  Every change is one step of undo.
- **Writing in two calls.** The first call gives only the files that would be written and a confirmation word. The word
  is bound to the document's state and the target, so it is void if anything changes in between. Targets lie in the
  work folder only; the scan's own folder, links and folders that are not empty are refused.
- **In the window, the user's things are the user's.** With `--mcp` alone the model cannot open or save documents,
  change the protection rules or undo the user's own steps; it can only in a window started with `--mcp-control` /
  `--mcp-writes` (or `--mcp-full`). Even then documents open only below the allowed folders, and saving goes through a
  dry run and a confirmation word. Requests while the user is painting or a dialog is open are refused as `busy`. The
  status bar shows that MCP is on or connected and the tools run. One program is served at a time.
- **Limited output.** Point arrays are never given out (counts, ranges and a few places only). Lists are cut at 50 and
  say so (`truncated`).
- **Text from files is data.** Names of classes, frames and the like are wrapped as `{"data": …}`, with control
  characters removed. Free text such as nuScenes descriptions is not passed on.
- **The same algorithms.** The tools call the editor (`LabelEditor`), so the results are the same as in the window.
- **Known limits.** On kernels without Landlock (before 5.13) only the program's own checks remain (said on standard
  error at start). If the window dies by a signal, its socket file is left behind; a socket nobody listens on is
  ignored and cleaned up when the next window starts.

## Measuring speed and accuracy

- Every changing call leaves a line in `mcp_journal.jsonl` (written into the work folder on saving): tool, arguments,
  counts, time (`at`, UTC) and duration (`ms`). Saving adds a summary line (calls, failures, total tool time, time since
  the first call). `info` with `timing: true` gives the same numbers without saving.
- The time since the first call includes the model's thinking; the total tool time does not.
- For accuracy, score the SemanticKITTI or KITTI files written by `export` against the official ground truth.
- Measurements without a person's hand suit the server without a window with `--allow-edits --allow-writes`
  (`--allow-pictures` to let the model see).

## Structure

| File | Contents |
|---|---|
| `src/core/.../session/commands.hpp`, `commands*.cpp` | The tool layer: JSON request → `Document` / `LabelEditor` → JSON answer. No Qt |
| `src/core/.../mcp/server.hpp` | JSON-RPC 2.0, one message a line (initialize, tools/list, tools/call, progress, images) |
| `src/core/.../mcp/confine.hpp` | Landlock confinement |
| `src/core/.../mcp/local.hpp`, `window.hpp` | The Unix socket between window and server, the server-side relay |
| `src/app/mcp_link.*` | The window's side: runs requests one at a time on the window's thread |
| `tools/mapbarber_mcp.cpp` | The server program |
