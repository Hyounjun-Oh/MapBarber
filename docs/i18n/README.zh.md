<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../media/logo-dark.svg">
    <img src="../media/logo-light.svg" alt="MapBarber — 机器人地图的理发店" width="560">
  </picture>
</p>

<p align="center">
  <a href="../../README.md">English</a> · <a href="README.ko.md">한국어</a> · <a href="README.ja.md">日本語</a> · <b>简体中文</b> · <a href="README.de.md">Deutsch</a> · <a href="README.es.md">Español</a>
</p>

> [!NOTE]
> **这是用 C++ 重写的 MapBarber 2**（Linux）。用 Python 写的版本 1 也能在 Windows 和 macOS 上运行，
> 保留在 [`python-legacy`](https://github.com/Hyounjun-Oh/MapBarber/tree/python-legacy) 分支。

**机器人地图的理发店。** 清理和编辑 OctoMap 体素地图、点云和 ROS 二维占据栅格，并标注点云和 LiDAR 扫描序列。全部离线运行，只需一个窗口。一亿个点的点云两秒即可显示。

<p align="center"><sub>C++20 · Qt 6 · Linux · MIT 许可证 · MCP 自动标注</sub></p>

<table align="center">
  <tr>
    <td align="center"><a href="https://youtu.be/LkjfswmHn80"><img src="https://img.youtube.com/vi/LkjfswmHn80/hqdefault.jpg" width="400" alt="MapBarber 2"></a><br><b>MapBarber 2</b> 概览</td>
    <td align="center"><a href="https://youtu.be/CkgapMGQ6hI"><img src="https://img.youtube.com/vi/CkgapMGQ6hI/hqdefault.jpg" width="400" alt="MCP 自动标注"></a><br><b>MCP 自动标注</b> — 语言模型标注一次扫描</td>
  </tr>
</table>

## 功能

![体素编辑器、点云编辑器、二维栅格编辑器、点云标注、3D 物体标注和自动 3D 包围盒标注](../media/home.webp)

<sub>LiDAR 场景：[KITTI raw dataset](https://www.cvlibs.net/datasets/kitti/raw_data.php)，行驶 2011_09_26_0005（Geiger et al., CC BY-NC-SA 3.0），第 0 帧为手工标注。用版本 1 录制，这里的工具相同。</sub>

- **体素编辑器** — OctoMap `.bt` / `.ot`：擦除、添加、悬浮孤立块、包围框、切片、尺子、标签；七百万体素 0.9 秒显示。
- **点云编辑器** — PCD、PLY、LAS/LAZ、文本、`.bin`、`.npy`、`.npz`：噪声过滤、抽稀、地面、按任意字段着色；保存时保留所有字段。
- **二维栅格编辑器** — ROS map_server 地图：画笔、直线、矩形、填充、去斑点、裁剪边缘、原点。
- **点云标注** — 类别、标注画笔、智能选取（点击一次选中物体、平面或曲面）、已标注点保护、检查工具。
- **3D 物体标注** — 把类别拆分为物体并为每个物体生成直立的 3D 框；少数标错的点不会撑大框。
- **自动 3D 包围盒标注** — 按时间顺序或倒序在扫描序列中延续包围盒和点标签。
- **语言模型自动标注 (MCP)** — Claude、ChatGPT (Codex) 或 Gemini 从各个方向查看点云，并结合扫描时拍摄的照片，为每个点打上标签、为每个物体建立 3D 框，并自行检查。可在窗口中进行，也可不开窗口。

此外：打开带标签和框的**基准数据集**（KITTI object、tracking 与 raw，SemanticKITTI，nuScenes，Argoverse 2）、**基准格式导出**（SemanticKITTI、KITTI object、tracking 与 tracklets、nuScenes、OpenPCDet）、三种地图之间的无损**转换**、未保存工作的恢复副本，以及用于批处理的**命令行**。

详细用法、全部快捷键和文件说明见 **[Wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)**。

## 快速开始

```bash
git clone https://github.com/Hyounjun-Oh/MapBarber.git
cd MapBarber
./mapbarber.sh                                  # 空窗口 — 把地图拖进来
./mapbarber.sh map.bt scan.pcd drive/           # 或直接打开文件、帧文件夹和数据集（各占一个标签页）
./mapbarber.sh scan.pcd -o map.bt -r 0.1        # 或不开窗口：把点云转成 10 cm 体素的 OctoMap
```

在有 OpenGL 3.3 显卡驱动的 Linux 电脑上，这样就够了。首次运行会用系统的软件包（apt、dnf、pacman 或 zypper）安装缺少的东西，并用一到四分钟构建程序；之后立即启动。没有管理员权限时，编译器和 Qt 会下载到 `build/tools`，不改动电脑上的其他东西。已在全新的 Ubuntu 20.04、22.04、24.04，Debian 12，Fedora，Arch 和 openSUSE Tumbleweed（x86-64）上验证。

## 2 的新内容

- **MCP 自动标注** — 版本 2 的核心功能。语言模型把编辑器当作工具：查看、选择、打标签、建立并跟踪 3D 框、找出自己的错误、写出基准格式文件。每一步都显示在窗口中，都可用 Ctrl+Z 撤销
- 用 Qt 6 和自己的 OpenGL 视图**以 C++20 重写**：154 个 KITTI 大小的帧（两千万个点）0.3 秒显示，内存 149 MB — 版本 1 需要 7 秒和 2.4 GB
- **相同的标签**：相同的步骤得到与版本 1 相同的标签、框和文件；测试逐个文件比较
- **任何 Linux 电脑上一个脚本**：`./mapbarber.sh` 负责安装、构建和启动

![通过 MCP 自动标注：Claude 会话用 298 次工具调用标注一帧 KITTI 扫描，逐步回放，最后从各个方向查看结果](../media/mcp_labeling.gif)

<sub>真实 Claude 会话的逐次回放，结果与保存的标签逐点一致。LiDAR 扫描和照片：<a href="https://www.cvlibs.net/datasets/kitti/raw_data.php">KITTI raw dataset</a>，drive 2011_09_26_0057（Geiger et al.，CC BY-NC-SA 3.0）。</sub>

## 与语言模型一起使用 (MCP)

`build/app/mapbarber-mcp` 是一个 [MCP](https://modelcontextprotocol.io) 服务器。在您注册服务器或用 `--mcp` 选项启动窗口之前，这些功能全部关闭。

```bash
# in the window: the model works on what you see, and you see what it does
./mapbarber.sh --mcp                                  # it looks, selects and suggests labels for you to accept
./mapbarber.sh --mcp-full --mcp-root /data/lidar      # it operates the window: opens documents below that folder,
                                                      # labels, sets the rules, turns the view, saves after a confirmation
claude mcp add mapbarber-window -- "$PWD/build/app/mapbarber-mcp" --window

# on its own, without a window, below a folder you allow
claude mcp add mapbarber -- "$PWD/build/app/mapbarber-mcp" --root /data/lidar --allow-edits --allow-pictures
```

在 Claude Code、Claude Desktop、ChatGPT (Codex CLI)、Gemini CLI 中的注册方法见 [英文 README](../../README.md#connect-your-assistant)。分步说明和故障排除见 [Step by step](../../README.md#step-by-step) 和 [When something does not work](../../README.md#when-something-does-not-work)（英文）。无论哪个客户端，要注册的服务器都是 `build/app/mapbarber-mcp --window`（不开窗口时为 `--root <文件夹> --allow-edits --allow-pictures`）。教模型如何标注的 Agent Skill 在 [`skills/mapbarber-labeling`](../../skills/mapbarber-labeling/SKILL.md)（安装方法见 [Labeling skill](../../README.md#labeling-skill)）。

不开放任何网络端口，只打开您指定的文件夹下的文件，没有预览和确认就不写入任何内容，也没有删除文件或运行代码的工具。全部选项、工具和安全规则：[docs/MCP.md](../MCP.md)（韩文）。

## 文档

完整指南见 **[Wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)**（英文、韩文）： [入门](https://github.com/Hyounjun-Oh/MapBarber/wiki/Getting-Started) · [点云标注](https://github.com/Hyounjun-Oh/MapBarber/wiki/Labeling) · [智能选取](https://github.com/Hyounjun-Oh/MapBarber/wiki/Smart-Pick) · [3D 物体标注](https://github.com/Hyounjun-Oh/MapBarber/wiki/3D-Boxes) · [自动 3D 包围盒标注](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-3D-Box-Labeling) · [通过 MCP 自动标注](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-Labeling-with-MCP) · [基准数据集](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Datasets) · [基准格式导出](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Export) · [帧序列](https://github.com/Hyounjun-Oh/MapBarber/wiki/Frame-Sequences) · [快捷键](https://github.com/Hyounjun-Oh/MapBarber/wiki/Keyboard-Shortcuts) · [文件格式](https://github.com/Hyounjun-Oh/MapBarber/wiki/Files-and-Formats) · [命令行](https://github.com/Hyounjun-Oh/MapBarber/wiki/Command-Line) · [FAQ](https://github.com/Hyounjun-Oh/MapBarber/wiki/FAQ)

本仓库内：[MCP](../MCP.md)（面向语言模型的工具） · [设计](../DESIGN.md)（结构、内存，以及如何保持与版本 1 相同的结果）。

## 许可证与引用

[MIT](../../LICENSE) © 2026 Hyounjun Oh。副本须保留版权声明，使用 MapBarber 的成果须按如下方式引用：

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

第三方作品遵循各自的许可证，含 KITTI 数据的图片为 CC BY-NC-SA 3.0：[THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md)。
