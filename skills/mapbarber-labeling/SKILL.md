---
name: mapbarber-labeling
description: Label LiDAR point clouds and scan sequences through the MapBarber MCP tools - every point gets a class and every countable object a 3D box, by reading the cloud from several sides like a person, with the photos taken with the scan as supporting evidence. Use whenever MapBarber's MCP tools (open, info, picture, select, label, boxes, find_problems …) are available and the user asks to label, classify, box or clean a point cloud, a LiDAR frame or a sequence.
license: MIT
---
<!-- SPDX-License-Identifier: MIT
     Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber -->

# Labeling with MapBarber: read the whole cloud like a person

## Principles

- **Work through the MapBarber tools only.** Never drive MapBarber's window, or any other program, by simulated mouse or
  keyboard input (xdotool, XTEST, screenshots and clicks): it takes the mouse and keyboard away from the user. If you
  have no window tools but the user wants to watch, ask them to start MapBarber with `./mapbarber.sh --mcp-full
  --mcp-root <folder>` and to register `mapbarber-mcp --window` with you.
- **The whole 360° cloud is the job.** Every point gets a class and every countable object a 3D box — not only what a
  camera sees, and not only what will be scored.
- **Photos are evidence, not the source.** What a photo shows (kind of vehicle, front or back, poles, signs, ground
  material, spacing of repeated things) is carried beyond the photo. Where no photo reaches, label by the same rules.
- **Reason like a person.** Never decide by the size of a cluster alone: look from several sides, read its shape, use
  the context (road layout, repetition, alignment, occlusion), check with a photo when there is one, and label when it
  is likely.
- Read each answer before the next call. Calls that depend on each other (`select` → `label`) are never sent in
  parallel; pass the `selection` number that `select` answered with. Give every `label` its `frame`.

## Classes

- If the task names a taxonomy, use exactly that one: `classes action=preset preset=semantickitti`, or the classes the
  document already has, or `classes action=add` for each one asked for.
- Otherwise this set works well (role: `free` for ground, `obstacle` for the rest):

| Class | Role | Box |
|---|---|---|
| road, sidewalk, parking, terrain, other-ground | free | |
| building, fence, vegetation, other-structure | obstacle | |
| trunk, pole, traffic-sign, traffic-light | obstacle | one each |
| car, truck, bus, other-vehicle, bicycle, motorcycle | obstacle | one each |
| person, bicyclist, motorcyclist | obstacle | one each |
| tmp_cluster | ignore | a working class: removed at the end |

- When only objects are asked for (a detection task): label vehicles and people only and leave the ground and
  structures unlabeled — but still look at the whole cloud and judge every cluster, because poles, fences and walls are
  what gets mistaken for people and vehicles.

## 0. At the start

1. `info`: the document, the number of frames, the frames looked at, the classes. When a tool's arguments differ from
   this file, `info describe=<tool>` gives the tool as it is now.
2. `photos action=open` — without arguments a KITTI document opens its camera images, one per frame; other scans need
   `folder` (and `color`, `source` with the camera intrinsics and poses). If it fails, work without photos: leave out
   only the photo steps below.
3. Set the classes.

## 1. One frame, step by step

### Step 1: look, and write a scene note

1. `open path=<document> first_frame=N`.
2. **See all 360° from above in one picture:** `picture view=top colour=height centre=[0,0,-1] span=150 width=900
   height=900 point_size=2`. Read the road direction, crossings, building lines and where the large things are.
   - Zoomed pictures (`span` 40–60, 700 × 700) only where there is a question: a row of far cars, a person candidate,
     clusters that touch. Every picture stays in the context and is read again in every later turn: never draw the same
     place twice. The same holds for photos (`max_size` 960; 400 for close-ups).
   - A side view (`eye`, `focus`) when height structure matters — not by rote.
3. **Read the photo** (if any): `photos action=show photo=N overlay=none far=80 max_size=1280`. Note everything: vehicles
   (kind, front or back), people, bicycles; street lights and poles (how many, which side, rough spacing), signs, traffic
   lights; fences, buildings, tree rows; the ground material (asphalt, paved parking strips, paving stones, grass).
4. **Write the scene note in words**, e.g. "straight two-lane road north–south, parked cars both sides; street lights at
   the right kerb about 25 m apart, two in the photo; a hedge on the left". It is the ground for reasoning beyond the
   photo.

### Step 2: split

5. Ground: `label class=<road or a ground class> as=label frame=N choose={by: ground}`. The ground is divided into bands
   in step 4.
6. Above the ground: `label class=tmp_cluster as=label frame=N choose={by: above_ground, of_class: [0]}`, then
   `objects action=split class=<tmp_cluster> gap=0.4 min_points=8`. Keep `min_points` small: a car 50 m away may have
   fewer than 20 points.
7. `segments action=make voxel=0.1` (with `low`/`high` around the part you work on). Each segment has a shape — linear
   (lines, poles), planar (faces), scatter (leaves) — that splits big clusters at object borders.

### Step 3: reason about each cluster and label it

8. `list_objects class=<tmp_cluster>` **to the end** (until `truncated: false`; use `offset`). Over a hundred clusters
   a frame is common.
9. For each cluster, form a hypothesis from:
   - **size and height**: length, width and height above the ground from its low/high; take the ground height from
     ground points next to it;
   - **shape**: segment shapes, thickness, vertical or horizontal;
   - **place**: lane, parking strip, kerb, building line;
   - **context**: repetition, alignment and occlusion from the scene note;
   - **photo** (inside its view): `select by=object object=<id>`, then `photos action=show photo=N point=<centre>
     size=60..150 far=80 overlay=selection` — what do the yellow points lie on?
   - when in doubt, a `picture` with `eye`/`focus` from the side and from above.
   - If one piece of evidence does not settle it, **vote** (section 4) and write the `VOTE` line.
10. Label it:
    - the whole cluster is one object: `objects action=set_class object=<id> class=<c>`;
    - several objects touch: cut them apart with `label class=<c> choose={by: box | oriented_box | segment, of_class:
      [<tmp_cluster>]} own_object=true replace_objects=[<id>]`; choosing by segment, or adding `snap: 0.5`, makes the
      border follow the object;
    - one object in several pieces: `label object=<id>` joins them; finish with `objects action=set_class`.
11. Points strung out along the scanner's rays at object edges are not the object: `select by=streaks`, then leave them
    unlabeled or label them noise.

### Step 4: divide the ground into bands

12. In the photo, find the borders of road, parking strip, sidewalk and grass. Choose a small area of each with
    `select by=photo ... far=80 of_class=[<ground>]` and read the area's extent from the answer's low/high.
13. Beyond the photo, find the kerb lines in a top view by intensity (`picture colour=intensity`, with `clip` keeping
    only heights near the ground): rings bend or break at a kerb, and a sidewalk is 10–15 cm higher than the road. Check
    that the borders measured in the photo carry on ahead and behind.
14. Label each band: `label class=<c> overwrite_classes=[<ground>] choose={by: box, low, high, of_class: [<ground>]}`.
    Where the road bends, use a photo outline (`by: photo, outline`) or several boxes.
15. Fill what is left inside segments: `suggestions action=fill_gaps within=segments`, read the answer, then
    `suggestions action=accept`. Do not fill by radius over and over: a radius carries a label into whatever touches it.

### Step 5: boxes

16. For each countable class: `boxes action=for_class class=<c> gap=0.5 min_points=8`. Do not use `for_objects` — it
    boxes vegetation and buildings too.
17. Read `list_boxes frame=N` and correct with `boxes action=set` by the sizes and headings of sections 2 and 3 (`yaw` in
    degrees).
18. Objects with almost no points (far or hidden cars): place them as in section 5 and `boxes action=add`.

### Step 6: check — every frame, never shortened as the frames go by

- [ ] I looked at the whole 360° from above in this frame and wrote the scene note after it.
- [ ] `list_objects` read to the end; no points of `tmp_cluster` left (`class_stats`).
- [ ] No unlabeled points left, except the ego vehicle's own body near the sensor and reflections far below the ground
      (`find_problems kind=next_unlabeled` finds the next cluster).
- [ ] **Every person candidate checked**: every cluster 1.0–2.0 m above the ground and at most 1.2 m wide at its foot
      may be a person or a cyclist. People next to walls, bushes or cars remain as a peak at the edge of a larger
      cluster (1.6–1.9 m high, 0.4–0.6 m wide): look there too.
- [ ] With photos: in `photos action=show overlay=labels opacity=0.6 far=80 max_size=1280` everything has the right
      colour.
- [ ] Beyond the photo: front, back and sides seen again with `picture colour=class`; the patterns of the scene note
      (rows of lights, parking strips, fences) are labeled to their end.
- [ ] `find_problems` with `mixed_objects`, `split_objects`, `mixed_segments`, `disagreeing` and `islands` seen and
      fixed.
- [ ] Every refused call read and redone.

## 2. Sizes

**Fit the points you see.** When the whole length is visible, the box spans the points. Typical sizes are only for
objects whose far end is hidden; never use a maker's specifications.

| Class | Length | Width | Height |
|---|---|---|---|
| car | 3.5–5.0 m | 1.6–1.9 m | 1.4–1.7 m |
| van, SUV | 4.5–6.0 m | 1.8–2.1 m | 1.7–2.5 m |
| truck | 6–16 m (from point to point) | 2.3–2.6 m | 2.8–4.0 m |
| bus, tram | one box per car: 10–15 m | 2.3–2.6 m | 3.0–3.8 m |
| person | 0.4–0.9 m | 0.4–0.8 m | 1.5–1.95 m |
| bicyclist | 1.6–2.0 m | 0.5–0.8 m | 1.5–1.9 m |

- **Bottom:** `above_ground` leaves out the lowest 0.15–0.2 m; let the box reach down to the ground.
- **Do not widen** boxes beyond the points.
- **Never blow a small cluster up to car size**: bicycles and people boxed as cars are the commonest large error.
- Poles, signs, traffic lights and trunks fit their points tightly; a trunk runs from the ground to where the branches
  start.

## 3. Heading

**Never default to one direction.** Decide in this order:

1. **The photo, zoomed on each vehicle:** `photos action=show point=<centre> size=60..100 far=80`. Headlights,
   windscreen and grille: it faces the camera; tail lights and boot: it faces away. Decide from the close-up, not from
   the whole photo; `show` does not enlarge small crops.
2. **Shape:** from the side, the roof line slopes down towards the windscreen and the bonnet is low and short; a
   hatchback has a vertical back.
3. **Context:** moving vehicles follow their lane — which side of the road traffic keeps to depends on the country.
   Cars parked in one row mostly face the same way: a car whose heading a photo settled sets it for the same row beyond
   the photo.

`boxes add`/`set` take yaw in degrees; `list_boxes` answers in radians (and gives `yaw_degrees`).

## 4. What is it?

### Vehicles and people

- **A tram or a truck is not a wall.** It has a finite length (7–16 m) and ends; it is 2.3–2.6 m wide and 3–4 m high;
  it has a wheel-high gap beneath; it stands on a road or rails. A building wall is higher, unbroken and stands behind
  the sidewalk.
- **Van or car:** a roof more than 1.9 m above the ground and box-like sides make a van; height alone overlaps with
  SUVs, so look at the shape and the photo.
- **Other vehicles:** trailers, caravans, work vehicles, handcarts.
- **People:** the head is a peak 1.6–1.9 m high. In a group, count the heads and cut out each person
  (`oriented_box` about 0.8 × 0.8 m). A person sitting (1.0–1.4 m, on a bench or chair) is still a person. 1.6–2.1 m
  long in the direction of travel and 0.6 m wide is a bicyclist (rider and bicycle in one box). A parked bicycle without
  a rider is a bicycle.

### Structures — carry what the photo shows beyond it

- **pole:** a vertical linear segment, 0.1–0.3 m thick, 2–10 m high. Find the street lights of the photo in the cloud:
  that gives the **row and its spacing**; follow the row beyond the photo and look for vertical linear segments near the
  same spacing — even a few points there are likely a pole. A LiDAR sees only a little above the horizon, so near poles
  show only their lower part.
- **traffic-sign:** a plate (planar, 0.4–1 m) on a pole. The plate is the sign, the pole below is a pole
  (`segments action=split axis=z at=<below the plate>`).
- **traffic-light:** a box of about 0.3 × 0.3 × 1 m on a pole or at the end of an arm, near crossings.
- **trunk and vegetation:** a vertical trunk with a scatter crown is a tree — trunk below, vegetation above. Street
  trees stand in evenly spaced rows: follow a row seen in the photo beyond it.
- **fence:** a thin (≤ 0.3 m) long face or line, 0.8–2 m high, between sidewalk and garden; the photo tells its kind.
- **building:** a high vertical plane along the building line, unbroken; windows show as gaps or recesses.
- **other-structure:** bus shelters, walls, bollards, bins, cabinets — man-made things that fit nowhere above.
- **ground:** road (asphalt between kerbs), sidewalk (10–15 cm higher, beyond the kerb), parking (strips or lots — a
  different material in the photo settles it), terrain (grass, soil), other-ground (traffic islands and the like).

### Intensity is evidence too

`picture colour=intensity`: signs, number plates, lane and crossing paint and reflective strips are retroreflective and
bright. A bright plate on a pole is likely a sign; a small bright plate at a car's end is a number plate (and tells
front from back). Vegetation is dim and scattered.

### Decide a class by an evidence vote

For uncertain clusters (a pole with few points, a far object, clusters that touch) do not decide at once:

1. Write 2–4 candidates, e.g. pole / trunk / traffic-sign / person.
2. Each piece of evidence gives one vote to the most likely candidate, or abstains: size; shape (linear, planar,
   scatter, vertical, thickness, a plate or branches on top); intensity; place (lane, parking strip, kerb, building
   line); context and repetition (rows, spacing, alignment; the same kind seen in the photo in the same row); the photo
   (2 votes when clearly seen zoomed in, 1 when blurred, none outside its view); common sense (is such a thing likely
   there?).
3. Label the candidate with the most votes; on a tie the photo wins, then the shape, then the context.
4. Write one line per cluster:
   `VOTE f=<frame> obj=<object> at=[x,y,z] {candidate:votes, …} -> <class> margin=<first minus second>`.
   A margin of 1 or less is a low-confidence label: label it anyway and list it in the report. When one cluster holds
   several objects (a sign on a pole, a person against a car), split it first and vote for each piece.

### Labeling by inference is right

Label what is likely and note why in the scene note: a few points in a seemingly empty parking bay are a car; points
floating behind a car are the roof of a hidden car; a repeated structure seen in the photo continues beyond it. Drop
any inference that the photo contradicts.

## 5. Far and sparse things

- Far cars have few points (a car 50 m away may have 10–20). A cluster of 8–20 points whose shape, place and photo agree
  is labeled and boxed.
- Without depth images, `select by=photo` takes only the points **nearest the camera**: a far object behind a near one
  gives 0 points. Place such an object from the photo and the height of the ground next to it
  (`select by=box ... of_class=[<ground>]` reads the ground's z there), and check from another side.

## 6. Tool pitfalls

- When the user looks at another frame in the window, `label` is refused ("that frame is not among those looked at"):
  choose again with `open first_frame=N`.
- Labeled points the protection rules hold back are, as a rule, right: relabel only a class that is wrong there, naming
  it in `of_class` and `overwrite_classes`; points of another object stay unless named in `replace_objects`. When
  unsure, `dry_run` first and read `from_classes` and `objects_touched`.
- `picture` with `centre`/`span` leaves out the points outside that cube.
- `clip` stays when the frame changes: `clip action=show` in every frame, `clip action=clear` at the end. On clouds of
  many millions of points some searches look at a sample — clip to a region first when an answer looks thin.
- Delete boxes from the highest number down (the numbers close up). A wrong step: `history action=undo`.
- Clearing the working class: `label class=0 as=label frame=N overwrite_classes=[<tmp_cluster>] any_object=true
  choose={by: class, class: <tmp_cluster>}`.
- `save` and `export` first answer with what would be written and a confirmation word: show it to the user and call
  again with the word only when they agree.

## 7. Finishing

1. Open all frames (`open first_frame=0 last_frame=<last>`).
2. `class_stats`: no `tmp_cluster` points; unlabeled points only the ego vehicle and reflections. Remove the working
   class (`classes action=remove`).
3. `find_problems` (mixed_objects, split_objects, mixed_segments, islands) and fix.
4. `clip action=clear`.
5. Where an evaluation folder was given: `snapshot name=<the name the task gave>`.
6. Report the points and boxes per class, what was labeled by inference and why (the gist of the scene notes), the
   low-confidence labels, and anything a tool would not do. Save only after the user agreed.
