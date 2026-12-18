# Third-party notices

MapBarber is Copyright (c) 2026 Hyounjun Oh and licensed under the [MIT License](LICENSE). It uses the works below,
each under its own license. Their copyright stays with their authors.

## Included in this repository

| Work | Where | License | Notes |
|---|---|---|---|
| [nanoflann](https://github.com/jlblancoc/nanoflann) 1.5.4 — Copyright 2008-2009 Marius Muja, David G. Lowe; 2011-2024 Jose Luis Blanco | `third_party/nanoflann/` | BSD-2-Clause | The license text is in the header and must stay there. Binary distributions must reproduce it in their documentation. |
| [Noto Sans CJK](https://github.com/notofonts/noto-cjk) — © 2014-2021 Adobe, with Reserved Font Name "Source"; Noto is a trademark of Google Inc. | `share/fonts/*.otf` | SIL Open Font License 1.1 (`share/fonts/OFL.txt`) | Subsets holding only the characters the interface uses (a modified version under the OFL). They may not be sold on their own. See [Fonts](#fonts). |
| Pictures of the [KITTI raw dataset](https://www.cvlibs.net/datasets/kitti/raw_data.php), drives 2011_09_26_0005 and 2011_09_26_0057 — Geiger, Lenz, Stiller and Urtasun, "Vision meets Robotics: The KITTI Dataset", IJRR 2013 | `docs/media/home.webp`, `docs/media/home_ko.webp`, `docs/media/view.png`, `docs/media/mcp_labeling.gif` | [CC BY-NC-SA 3.0](https://creativecommons.org/licenses/by-nc-sa/3.0/) | These pictures show KITTI data and are **not** under the MIT License: non-commercial use only, with credit, shared alike. |

All other files of the repository — the code, the tests and their reference data (made by the repository's own
scripts from synthetic scenes), the icons, the logo (its words are outlines of Noto Sans, see [Fonts](#fonts)), the
other pictures and the translations — are MapBarber's own work under the MIT License.

## Fonts

MapBarber uses free fonts only.

| Font | Where | License |
|---|---|---|
| Noto Sans CJK (KR, JP, SC) — © 2014-2021 Adobe, with Reserved Font Name "Source" | `share/fonts/*.otf`, loaded by the window only when the computer has no font for Korean, Japanese or Chinese | SIL Open Font License 1.1 (`share/fonts/OFL.txt`) |
| Noto Sans ExtraBold and Medium — Copyright 2015 Google LLC | the words of the logo (`docs/media/logo-*.svg`), drawn there as outlines | SIL Open Font License 1.1 |

Otherwise the window uses the computer's own default font and names no other font. Rules for this repository:

- Only fonts under a free license — the SIL Open Font License 1.1, or Apache-2.0 — may be added, and each keeps its
  license file and copyright notice beside it. A font with a Reserved Font Name is changed (for example subset) only
  if the changed font does not carry that name.
- No proprietary font (for example Arial, Helvetica, Segoe UI, Verdana, Malgun Gothic, Meiryo, PingFang or Microsoft
  YaHei) is included, named in code, style sheets or pictures, or drawn into the logo.
- Text in the logo is outlines, so that it looks the same everywhere without any installed font. The README shows
  no badge pictures from outside services, whose text would be set in fonts that are not free.

## Libraries used when building

They are not part of the repository; the build takes them from the system or from conda-forge (`mapbarber.sh`).
Whoever distributes MapBarber built with them must follow their licenses as well.

| Library | Used for | License |
|---|---|---|
| [Qt 6](https://www.qt.io) (Widgets, OpenGL, OpenGLWidgets, Concurrent; Test for the tests) | the window | LGPL-3.0 (or GPL / commercial). MapBarber links Qt dynamically; a binary distribution must let users replace the Qt libraries and include Qt's license. |
| [Eigen](https://eigen.tuxfamily.org) | linear algebra | MPL-2.0 |
| [nlohmann/json](https://github.com/nlohmann/json) | JSON | MIT |
| [zlib](https://zlib.net) | NPZ, PNG | Zlib |
| [LZ4](https://github.com/lz4/lz4) | Argoverse 2 feather files | BSD-2-Clause |
| [Zstandard](https://github.com/facebook/zstd) | Argoverse 2 feather files | BSD-3-Clause (or GPL-2.0) |
| OpenMP runtime (libgomp) | parallel loops | GPL-3.0 with the GCC Runtime Library Exception |
| [libjpeg-turbo](https://libjpeg-turbo.org) (optional) | reading JPEG photos | IJG License, BSD-3-Clause, Zlib. A binary distribution must say: "This software is based in part on the work of the Independent JPEG Group." |
| [LASzip](https://laszip.org) (optional) | LAZ files | Apache-2.0 |
| [Catch2](https://github.com/catchorg/Catch2) (tests only) | tests | BSL-1.0 |
| [OctoMap](https://octomap.github.io) (tests only) | checking `.bt`/`.ot` files against the original library | BSD-3-Clause |
| [micromamba](https://github.com/mamba-org/mamba) (downloaded by `mapbarber.sh` when no system packages can be installed) | fetching compilers and Qt | BSD-3-Clause |

## Names

KITTI, SemanticKITTI, nuScenes, Argoverse, OpenPCDet, OctoMap, ROS, Qt, Claude, ChatGPT, Codex and Gemini are names or
trademarks of their owners. MapBarber uses them only to say which formats it reads and writes and which programs it
works with; it is not endorsed by them.
