<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../media/logo-dark.svg">
    <img src="../media/logo-light.svg" alt="MapBarber — 로봇 맵을 위한 이발소" width="560">
  </picture>
</p>

<p align="center">
  <a href="../../README.md">English</a> · <b>한국어</b> · <a href="README.ja.md">日本語</a> · <a href="README.zh.md">简体中文</a> · <a href="README.de.md">Deutsch</a> · <a href="README.es.md">Español</a>
</p>

> [!NOTE]
> **이것은 C++ 로 다시 쓴 MapBarber 2 입니다** (리눅스). 파이썬으로 쓴 버전 1 은 Windows·macOS 에서도 돌아가며
> [`python-legacy`](https://github.com/Hyounjun-Oh/MapBarber/tree/python-legacy) 브랜치에 남아 있습니다.

**로봇 맵을 위한 이발소.** OctoMap 복셀 맵, 포인트 클라우드, ROS 2D 점유 격자를 정리하고 편집하며, 포인트 클라우드와 LiDAR 스캔 시퀀스를 라벨링합니다. 직접 칠할 수도 있고, **MCP 로 언어 모델에게 라벨링을 맡기고** 지켜보며 고칠 수도 있습니다. 모두 오프라인으로, 창 하나에서 동작합니다. 1 억 점짜리 클라우드도 2 초면 화면에 뜹니다.

<p align="center"><sub>C++20 · Qt 6 · 리눅스 · MIT 라이선스 · MCP 오토 라벨링</sub></p>

<table align="center">
  <tr>
    <td align="center"><a href="https://youtu.be/LkjfswmHn80"><img src="https://img.youtube.com/vi/LkjfswmHn80/hqdefault.jpg" width="400" alt="MapBarber 2 영상"></a><br><b>MapBarber 2</b> 한눈에 보기</td>
    <td align="center"><a href="https://youtu.be/CkgapMGQ6hI"><img src="https://img.youtube.com/vi/CkgapMGQ6hI/hqdefault.jpg" width="400" alt="MCP 오토 라벨링 영상"></a><br><b>MCP 오토 라벨링</b> — 언어 모델이 스캔을 라벨링합니다</td>
  </tr>
</table>

## 기능

![복셀 편집기, 포인트 클라우드 편집기, 2D 격자 편집기, 포인트 클라우드 라벨링, 3D 물체 라벨링, 자동 3D 박스 라벨링](../media/home_ko.webp)

<sub>LiDAR 장면: [KITTI raw dataset](https://www.cvlibs.net/datasets/kitti/raw_data.php), 2011_09_26_0005 주행 (Geiger et al., CC BY-NC-SA 3.0), 0번 프레임은 직접 라벨링한 GT. 버전 1 에서 녹화했으며 도구는 여기서도 같습니다.</sub>

- **복셀 편집기** — OctoMap `.bt` / `.ot`: 지우기, 추가, 떠 있는 고립 덩어리, 상자, 슬라이스, 자, 라벨. 700만 복셀이 0.9 초에 화면에 뜹니다.
- **포인트 클라우드 편집기** — PCD, PLY, LAS/LAZ, 텍스트, `.bin`, `.npy`, `.npz`: 잡음 필터, 솎아내기, 바닥, 필드별 색. 저장해도 모든 필드가 유지됩니다.
- **2D 격자 편집기** — ROS map_server 맵: 펜, 직선, 사각형, 채우기, 잡티, 테두리 자르기, 원점.
- **포인트 클라우드 라벨링** — 클래스, 라벨 붓, 스마트 선택(클릭 한 번에 물체·평면·면), 라벨된 포인트 보호, 검수 도구.
- **3D 물체 라벨링** — 클래스를 물체로 나누고 물체마다 세워진 3D 박스를 만듭니다. 잘못 라벨된 소수의 점이 박스를 늘리지 않습니다.
- **자동 3D 박스 라벨링** — 박스와 포인트 라벨을 스캔 시퀀스에서 시간순·역순으로 이어 붙입니다.
- **언어 모델 오토 라벨링 (MCP)** — Claude, ChatGPT(Codex), Gemini 가 클라우드를 여러 방향에서, 스캔 때 찍은 사진과 함께 보고, 모든 점에 라벨을 붙이고 물체마다 3D 박스를 만든 뒤 스스로 검수합니다. 창 안에서도, 창 없이도 됩니다.

그 밖에: 라벨과 박스가 든 **벤치마크 데이터셋** 열기(KITTI object·tracking·raw, SemanticKITTI, nuScenes, Argoverse 2), **벤치마크 내보내기**(SemanticKITTI, KITTI object·tracking·tracklets, nuScenes, OpenPCDet), 세 맵 종류 사이의 손실 없는 **변환**, 저장하지 않은 작업의 복구 사본, 일괄 작업용 **명령행**.

자세한 사용법, 전체 단축키, 파일 참고 사항은 **[위키](https://github.com/Hyounjun-Oh/MapBarber/wiki/Home-ko)** 에 있습니다.

## 빠른 시작

```bash
git clone https://github.com/Hyounjun-Oh/MapBarber.git
cd MapBarber
./mapbarber.sh                                  # 빈 창 — 맵 파일을 끌어다 놓으세요
./mapbarber.sh map.bt scan.pcd drive/           # 또는 파일·프레임 폴더·데이터셋을 바로 열기 (하나마다 탭 하나)
./mapbarber.sh scan.pcd -o map.bt -r 0.1        # 또는 창 없이: 점을 10 cm 복셀의 OctoMap 으로
```

OpenGL 3.3 그래픽 드라이버가 있는 리눅스 PC 라면 이것으로 끝입니다. 처음 실행할 때 없는 것을 시스템 패키지(apt, dnf, pacman, zypper)로 설치하고 1~4 분 동안 빌드하며, 그다음부터는 바로 뜹니다. 관리자 권한이 없으면 컴파일러와 Qt 를 `build/tools` 에 내려받고 컴퓨터의 다른 것은 건드리지 않습니다. Ubuntu 20.04·22.04·24.04, Debian 12, Fedora, Arch, openSUSE Tumbleweed (x86-64) 의 빈 환경에서 확인했습니다.

## 2 의 새로운 점

- **MCP 오토 라벨링** — 버전 2 의 핵심. 언어 모델이 편집기를 도구로 씁니다: 보고(클라우드 그림, 스캔 때 찍은 사진), 고르고(상자, 올가미, 스마트 선택, 물체 경계에서 끊기는 세그먼트), 라벨을 붙이고, 3D 박스를 만들고 추적하고, 자기 실수를 찾고, 벤치마크 파일을 씁니다. 모든 단계가 창에 보이고 Ctrl+Z 한 번으로 되돌릴 수 있습니다
- Qt 6 와 자체 OpenGL 뷰로 **C++20 으로 새로 작성**: KITTI 크기 프레임 154 개(2,000만 점)가 0.3 초, 메모리 149 MB 로 화면에 뜹니다 — 버전 1 은 7 초, 2.4 GB
- **같은 라벨**: 같은 순서로 작업하면 버전 1 과 같은 라벨·박스·파일이 나옵니다. 테스트가 파일 단위로 비교합니다
- **어느 리눅스 PC 에서나 스크립트 하나**: `./mapbarber.sh` 가 설치·빌드·실행까지

![MCP 오토 라벨링: Claude 세션이 도구 호출 298 번으로 KITTI 스캔을 라벨링하는 과정과 그 결과를 여러 방향에서 본 장면](../media/mcp_labeling.gif)

<sub>실제 Claude 세션을 호출 단위로 다시 재생했으며, 결과는 저장된 라벨과 점 하나까지 같습니다. LiDAR 스캔과 사진: <a href="https://www.cvlibs.net/datasets/kitti/raw_data.php">KITTI raw dataset</a>, drive 2011_09_26_0057 (Geiger et al., CC BY-NC-SA 3.0).</sub>

## 언어 모델 오토 라벨링 (MCP)

`build/app/mapbarber-mcp` 는 [MCP](https://modelcontextprotocol.io) 서버입니다. 로컬 MCP 서버를 띄울 수 있는 도우미라면 무엇이든 MapBarber 와 함께 일할 수 있습니다. 서버를 등록하거나 창을 `--mcp` 옵션으로 띄우기 전에는 전부 꺼져 있습니다.

**쓰는 방법 두 가지**

```bash
# 1. In the window: the model works on what you see, and you see (and can undo) what it does
./mapbarber.sh --mcp                                  # it looks, selects and suggests labels for you to accept
./mapbarber.sh --mcp-full --mcp-root /data/lidar      # it operates the window: opens documents below that folder,
                                                      # labels, sets the rules, turns the view, saves after a confirmation
#    server to register:  /path/to/MapBarber/build/app/mapbarber-mcp --window

# 2. On its own, without a window, below the folders you allow (repeat --root for more)
#    server to register:  /path/to/MapBarber/build/app/mapbarber-mcp --root /data/lidar --allow-edits --allow-pictures
```

| 창 옵션 | 창 없이 | 모델이 더 할 수 있는 일 |
|---|---|---|
| `--mcp` | *(없음)* | 보기, 선택, 라벨 제안(사용자가 수락·거절) |
| `--mcp-edits` | `--allow-edits` | 라벨 직접 붙이기, 제안 수락, 객체·3D 박스 만들기 |
| `--mcp-pictures` | `--allow-pictures` | 클라우드 그림과 스캔 사진 보기(그림은 모델 제공자에게 전송됩니다) |
| `--mcp-writes` | `--allow-writes` | 저장·내보내기 — 매번 미리보기와 확인 낱말을 거쳐서 |
| `--mcp-control` | — | 문서 열기, 보호 규칙 바꾸기, 사용자 단계 되돌리기, 시점 돌리기 |
| `--mcp-full` | — | 위 네 가지 전부 |
| `--mcp-eval-dir DIR` | `--eval-dir DIR` | 측정용: 라벨 스냅숏과 모든 호출 기록 |

### 도우미에 연결하기

먼저 `./mapbarber.sh` 로 한 번 빌드하고, 쓰는 클라이언트에 서버를 등록합니다. 아래는 창 방식 서버이고, 창 없이 쓰려면 `--window` 대신 `--root /data/lidar --allow-edits --allow-pictures` 를 줍니다.

**Claude Code**

```bash
claude mcp add mapbarber-window -- /path/to/MapBarber/build/app/mapbarber-mcp --window
```

**Claude Desktop** — `~/.config/Claude/claude_desktop_config.json` (리눅스)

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

**ChatGPT — Codex CLI** (ChatGPT 데스크톱 앱과 Codex IDE 확장도 같은 `~/.codex/config.toml` 을 읽습니다. MapBarber 는 리눅스에서 돌아가므로 리눅스에서는 Codex CLI 로 씁니다)

```bash
codex mcp add mapbarber-window -- /path/to/MapBarber/build/app/mapbarber-mcp --window
```

또는 `~/.codex/config.toml` 에:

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

또는 `~/.gemini/settings.json` 에:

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

웹의 ChatGPT 처럼 인터넷 너머의 MCP 서버에만 붙는 클라이언트는 쓸 수 없습니다. MapBarber 는 일부러 네트워크 포트를 열지 않습니다. 눈으로 보고 라벨링하려면 도구가 돌려주는 그림을 모델에게 넘기는 클라이언트가 필요합니다(Claude, Gemini CLI 는 넘깁니다). 그림이 없어도 점 수·범위·목록은 씁니다. MapBarber 를 새로 빌드한 뒤에는 창과 클라이언트를 다시 시작해야 새 프로그램이 돕니다.

작업을 지켜보려면 창 서버(`--window`)를 등록하세요. 창 없는 서버만 등록한 클라이언트에게 "뷰어에서" 작업하라고 하면, 가짜 마우스·키보드 입력으로 창을 조작하려 할 수 있습니다(Codex 에서 실제로 있었습니다). MapBarber 도구만 쓰라고 말해 주세요 — 서버 안내문과 아래 라벨링 skill 도 같은 것을 알려 줍니다.

### 순서대로

1. **한 번 빌드:** `./mapbarber.sh` (없는 것을 설치하고 창과 함께 `build/app/mapbarber-mcp` 를 만듭니다).
2. **서버 등록:** 위처럼 도우미에 한 번만 등록합니다.
3. **MCP 를 켜고 창 실행:** 스캔을 함께 엽니다. 예:
   `./mapbarber.sh --mcp-full --mcp-root /data/lidar /data/lidar/drive_0005`. 상태 표시줄에 *MCP on* 이 뜹니다.
4. **도우미 실행:** 연결되면 상태 표시줄이 *MCP connected* 가 됩니다. 도우미 쪽에서 확인하려면 Claude Code·Gemini CLI 는
   `/mcp`, Codex 는 `codex mcp list`.
5. **부탁하기**(아래 예). 모델이 돌린 도구 이름이 상태 표시줄에 뜨고, 모든 변경이 바로 그려지며 Ctrl+Z 한 번으로 되돌아갑니다.
6. **저장:** 모델이 `save`·`export` 를 부르면 첫 호출은 쓸 파일과 확인 낱말만 줍니다. 모델이 묻고, 동의해야 씁니다.

스캔 때 찍은 사진(카메라 자세가 있는 컬러 사진, 또는 KITTI 문서의 카메라 2)이 있으면 위치를 알려 주세요. `--mcp-pictures`
(`--mcp-full` 에 포함)가 켜져 있으면 물체를 구분하는 데 씁니다 — [사진 열기](../MCP.md#opening-photos). MapBarber 창이 여러 개면
일할 창의 프로세스 번호를 붙여 `mapbarber-mcp --window PID` 로 등록합니다.

### 이렇게 맡깁니다

창에서 스캔을 열고, 예를 들어 이렇게 부탁합니다(명령은 영어로).

> *Label every point of the frames in front with the SemanticKITTI classes, make a 3D box for each car, pedestrian and cyclist, check your work with find_problems, and tell me what saving would write.*

서버가 모델에게 잘 칠하는 법을 알려 줍니다: 클라우드를 물체 경계에서 끊기는 세그먼트로 나누고, 그림·올가미·사진으로 고르되 세그먼트 단위로 맞추고, 물체마다 따로 칠하고, 세그먼트 안에서만 빈 곳을 채우고, `find_problems` 가 아무것도 찾지 못할 때까지 되풀이합니다. 모든 단계가 창에 보이고 Ctrl+Z 로 되돌릴 수 있습니다. 사람 손 없이 속도·정확도를 재려면 서버를 창 없이 `--allow-edits --allow-writes --eval-dir DIR` 로 띄웁니다: 모든 호출이 기록되고 `snapshot` 이 라벨을 `DIR` 에 씁니다.

### 라벨링 skill

[`skills/mapbarber-labeling`](../../skills/mapbarber-labeling/SKILL.md) 은 모델에게 잘 라벨링하는 법을 알려 줍니다: 클라우드 360° 전체를 읽고 장면 메모를 쓰고, 덩어리와 세그먼트로 나누고, 덩어리마다 크기·모양·위치·맥락·사진으로 판단하고(애매하면 증거 투표), 지면을 띠로 나누고, 물체마다 알맞은 크기와 방향으로 박스를 만들고, 프레임마다 점검합니다. [Agent Skill](https://agentskills.io) 형식이라 `SKILL.md` 하나를 Claude, ChatGPT (Codex), Gemini 가 똑같이 읽습니다.

```bash
# Claude Code
mkdir -p ~/.claude/skills && cp -r skills/mapbarber-labeling ~/.claude/skills/
# ChatGPT (Codex CLI) and Gemini CLI both read ~/.agents/skills
mkdir -p ~/.agents/skills && cp -r skills/mapbarber-labeling ~/.agents/skills/
# or, in Gemini CLI only
gemini skills install https://github.com/Hyounjun-Oh/MapBarber.git --path skills/mapbarber-labeling
```

클라이언트를 다시 시작하세요. MapBarber 로 라벨링해 달라고 하면 skill 이 스스로 불려 옵니다. 이름으로 부르려면 Claude Code 는 `/mapbarber-labeling`, Codex 는 `$mapbarber-labeling` 입니다(Codex 와 Gemini CLI 는 `/skills` 로 목록을 봅니다). 프로젝트 폴더(`.claude/skills/`, `.agents/skills/`)에 복사하면 그 프로젝트에서만 씁니다.

### 잘 안 될 때

| 모델이 받은 답 | 할 일 |
|---|---|
| `no_window` | 창을 `--mcp` 옵션으로 띄웁니다(3단계). 옵션 없이 띄운 창은 MCP 가 꺼져 있습니다. |
| `no_document` | 창에서 스캔을 열거나, 모델이 열 수 있게 합니다(`--mcp-control` 또는 `--mcp-full` 과 `--mcp-root`). |
| `not_allowed` | 허용 폴더 밖의 경로입니다. 창은 `--mcp-root`, 창 없는 서버는 `--root` 로 그 위 폴더를 줍니다. |
| `busy` | 창에서 붓질 중이거나 대화 상자가 떠 있습니다. 끝내고 다시 부탁합니다. |
| 모르는 도구·인자 | 클라이언트가 예전 빌드의 도구 목록을 들고 있습니다. 창과 클라이언트를 다시 시작합니다(Claude Code 는 `/mcp` → 다시 연결). `info` 의 `describe` 로 지금 설명을 봅니다. |
| 시간 초과 | 큰 클라우드: 클라이언트의 도구 시간 제한을 늘립니다(Codex `tool_timeout_sec`, Gemini `timeout`). |

네트워크 포트를 열지 않고, 지정한 폴더 아래의 파일만 열며, 미리보기와 확인 없이는 아무것도 쓰지 않고, 파일을 지우거나 코드를 실행하는 도구가 없습니다. `save`·`export` 는 클라이언트의 자동 허용 목록에 넣지 마세요. 모든 도구·옵션·안전 규칙: [docs/MCP.md](../MCP.md).

## 문서

자세한 사용법은 **[위키](https://github.com/Hyounjun-Oh/MapBarber/wiki/Home-ko)** 에 있습니다: [시작하기](https://github.com/Hyounjun-Oh/MapBarber/wiki/Getting-Started-ko) · [포인트 클라우드 라벨링](https://github.com/Hyounjun-Oh/MapBarber/wiki/Labeling-ko) · [스마트 선택](https://github.com/Hyounjun-Oh/MapBarber/wiki/Smart-Pick-ko) · [3D 물체 라벨링](https://github.com/Hyounjun-Oh/MapBarber/wiki/3D-Boxes-ko) · [자동 3D 박스 라벨링](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-3D-Box-Labeling-ko) · [MCP 오토 라벨링](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-Labeling-with-MCP-ko) · [벤치마크 데이터셋](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Datasets-ko) · [벤치마크 내보내기](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Export-ko) · [프레임 시퀀스](https://github.com/Hyounjun-Oh/MapBarber/wiki/Frame-Sequences-ko) · [단축키](https://github.com/Hyounjun-Oh/MapBarber/wiki/Keyboard-Shortcuts-ko) · [파일 형식](https://github.com/Hyounjun-Oh/MapBarber/wiki/Files-and-Formats-ko) · [명령행](https://github.com/Hyounjun-Oh/MapBarber/wiki/Command-Line-ko) · [FAQ](https://github.com/Hyounjun-Oh/MapBarber/wiki/FAQ-ko) — [English](https://github.com/Hyounjun-Oh/MapBarber/wiki) 판도 있습니다.

이 저장소 안: [MCP](../MCP.md) (언어 모델용 도구) · [설계](../DESIGN.md) (구조, 메모리, 버전 1 과 같은 결과를 지키는 방법).

## 라이선스와 인용

[MIT](../../LICENSE) © 2026 Hyounjun Oh. 복사본에는 저작권 표시를 남기고, MapBarber 를 쓴 결과물에는 다음과 같이 인용해야 합니다.

> H. Oh, *MapBarber*, v2.0.0, 2026. https://github.com/Hyounjun-Oh/MapBarber

```bibtex
@software{oh2026mapbarber,
  author  = {Oh, Hyounjun},
  title   = {MapBarber},
  version = {2.0.0},
  year    = {2026},
  url     = {https://github.com/Hyounjun-Oh/MapBarber}
}
```

서드파티 저작물은 각자의 라이선스를 따르며, KITTI 데이터가 담긴 그림은 CC BY-NC-SA 3.0 입니다: [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md).
