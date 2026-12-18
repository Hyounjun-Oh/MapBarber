<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../media/logo-dark.svg">
    <img src="../media/logo-light.svg" alt="MapBarber — ロボット地図のための理髪店" width="560">
  </picture>
</p>

<p align="center">
  <a href="../../README.md">English</a> · <a href="README.ko.md">한국어</a> · <b>日本語</b> · <a href="README.zh.md">简体中文</a> · <a href="README.de.md">Deutsch</a> · <a href="README.es.md">Español</a>
</p>

> [!NOTE]
> **これは C++ で書き直した MapBarber 2 です** (Linux)。Python で書かれたバージョン 1 は Windows と macOS でも動き、
> [`python-legacy`](https://github.com/Hyounjun-Oh/MapBarber/tree/python-legacy) ブランチに残っています。

**ロボット地図のための理髪店。** OctoMap のボクセル地図、点群、ROS の 2D 占有格子地図を整理・編集し、点群と LiDAR スキャン列にラベルを付けます。すべてオフラインで、ひとつのウィンドウで動きます。1 億点の点群も 2 秒で表示されます。

<p align="center"><sub>C++20 · Qt 6 · Linux · MIT ライセンス · MCP オートラベリング</sub></p>

<table align="center">
  <tr>
    <td align="center"><a href="https://youtu.be/LkjfswmHn80"><img src="https://img.youtube.com/vi/LkjfswmHn80/hqdefault.jpg" width="400" alt="MapBarber 2"></a><br><b>MapBarber 2</b> の紹介</td>
    <td align="center"><a href="https://youtu.be/CkgapMGQ6hI"><img src="https://img.youtube.com/vi/CkgapMGQ6hI/hqdefault.jpg" width="400" alt="MCP オートラベリング"></a><br><b>MCP オートラベリング</b> — 言語モデルがスキャンをラベル付け</td>
  </tr>
</table>

## 機能

![ボクセルエディタ、点群エディタ、2D 格子エディタ、点群のラベル付け、3D 物体のラベル付け、自動 3D ボックスラベル付け](../media/home.webp)

<sub>LiDAR シーン: [KITTI raw dataset](https://www.cvlibs.net/datasets/kitti/raw_data.php)、走行 2011_09_26_0005 (Geiger et al., CC BY-NC-SA 3.0)、フレーム 0 は手作業でラベル付け。バージョン 1 で録画したもので、ツールはここでも同じです。</sub>

- **ボクセルエディタ** — OctoMap `.bt` / `.ot`: 消去、追加、浮いた孤立クラスタ、ボックス、スライス、定規、ラベル。700 万ボクセルが 0.9 秒で表示されます。
- **点群エディタ** — PCD, PLY, LAS/LAZ, テキスト, `.bin`, `.npy`, `.npz`: ノイズフィルタ、間引き、地面、フィールド別の色。保存してもすべてのフィールドが残ります。
- **2D 格子エディタ** — ROS map_server の地図: ペン、直線、四角形、塗りつぶし、ごみ取り、余白の切り取り、原点。
- **点群のラベル付け** — クラス、ラベルブラシ、スマート選択 (クリックひとつで物体・平面・面)、ラベル済み点の保護、確認ツール。
- **3D 物体のラベル付け** — クラスを物体に分け、物体ごとに直立した 3D ボックスを作ります。少数の誤ラベル点でボックスが伸びません。
- **自動 3D ボックスラベル付け** — ボックスと点のラベルをスキャン列の時間順・逆順に引き継ぎます。
- **言語モデルによるオートラベリング (MCP)** — Claude、ChatGPT (Codex)、Gemini が点群をあらゆる方向から、スキャン時の写真とあわせて見て、すべての点にラベルを付け、物体ごとに 3D ボックスを作り、自分で検査します。ウィンドウの中でも、ウィンドウなしでも使えます。

ほかに: ラベルとボックス付きの**ベンチマークデータセット**を開く (KITTI object・tracking・raw、SemanticKITTI、nuScenes、Argoverse 2)、**ベンチマーク形式への書き出し** (SemanticKITTI、KITTI object・tracking・tracklets、nuScenes、OpenPCDet)、3 種類の地図間の劣化のない**変換**、未保存の作業の復元用コピー、一括処理用の**コマンドライン**。

詳しい使い方、すべてのショートカット、ファイルの注意点は **[Wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)** にあります。

## クイックスタート

```bash
git clone https://github.com/Hyounjun-Oh/MapBarber.git
cd MapBarber
./mapbarber.sh                                  # 空のウィンドウ — 地図をドロップ
./mapbarber.sh map.bt scan.pcd drive/           # またはファイル・フレームのフォルダ・データセットを開く (それぞれタブ)
./mapbarber.sh scan.pcd -o map.bt -r 0.1        # またはウィンドウなしで: 点群を 10 cm ボクセルの OctoMap に
```

OpenGL 3.3 のグラフィックドライバがある Linux PC ならこれだけです。初回起動で足りないものをシステムのパッケージ (apt, dnf, pacman, zypper) から入れ、1〜4 分でビルドします。次からはすぐ起動します。管理者権限がなければコンパイラと Qt を `build/tools` にダウンロードし、ほかには何も変更しません。Ubuntu 20.04・22.04・24.04、Debian 12、Fedora、Arch、openSUSE Tumbleweed (x86-64) のまっさらな環境で確認しました。

## 2 の新しい点

- **MCP オートラベリング** — バージョン 2 の中心機能。言語モデルがエディタを道具として使い、見て、選び、ラベルを付け、3D ボックスを作って追跡し、自分の誤りを見つけ、ベンチマーク形式で書き出します。すべての手順がウィンドウに見え、Ctrl+Z で戻せます
- Qt 6 と独自の OpenGL ビューで **C++20 で書き直し**: KITTI サイズの 154 フレーム (2,000 万点) が 0.3 秒、メモリ 149 MB で表示されます — バージョン 1 は 7 秒、2.4 GB
- **同じラベル**: 同じ手順ならバージョン 1 と同じラベル・ボックス・ファイルになります。テストがファイル単位で比較します
- **どの Linux PC でもスクリプトひとつ**: `./mapbarber.sh` がインストール・ビルド・起動まで行います

![MCP による自動ラベル付け: Claude のセッションが 298 回のツール呼び出しで KITTI のスキャンをラベル付けする様子と、その結果をあらゆる方向から](../media/mcp_labeling.gif)

<sub>実際の Claude セッションを呼び出しごとに再生したもので、結果は保存されたラベルと 1 点まで一致します。LiDAR スキャンと写真: <a href="https://www.cvlibs.net/datasets/kitti/raw_data.php">KITTI raw dataset</a>、drive 2011_09_26_0057 (Geiger et al., CC BY-NC-SA 3.0)。</sub>

## 言語モデルと使う (MCP)

`build/app/mapbarber-mcp` は [MCP](https://modelcontextprotocol.io) サーバーです。サーバーを登録するか、ウィンドウを `--mcp` オプションで起動するまでは、すべてオフです。

```bash
# in the window: the model works on what you see, and you see what it does
./mapbarber.sh --mcp                                  # it looks, selects and suggests labels for you to accept
./mapbarber.sh --mcp-full --mcp-root /data/lidar      # it operates the window: opens documents below that folder,
                                                      # labels, sets the rules, turns the view, saves after a confirmation
claude mcp add mapbarber-window -- "$PWD/build/app/mapbarber-mcp" --window

# on its own, without a window, below a folder you allow
claude mcp add mapbarber -- "$PWD/build/app/mapbarber-mcp" --root /data/lidar --allow-edits --allow-pictures
```

Claude Code・Claude Desktop・ChatGPT (Codex CLI)・Gemini CLI への登録方法は [英語版 README](../../README.md#connect-your-assistant) にあります。手順とトラブル対処は [Step by step](../../README.md#step-by-step)・[When something does not work](../../README.md#when-something-does-not-work) (英語) にあります。どのクライアントでも登録するサーバーは同じ `build/app/mapbarber-mcp --window` (ウィンドウなしなら `--root <フォルダ> --allow-edits --allow-pictures`) です。 ラベル付けのやり方をモデルに教える Agent Skill は [`skills/mapbarber-labeling`](../../skills/mapbarber-labeling/SKILL.md) にあります (入れ方: [Labeling skill](../../README.md#labeling-skill))。

ネットワークポートは開かず、指定したフォルダ以下のファイルだけを開き、下見と確認なしには何も書き込まず、ファイルを削除したりコードを実行したりするツールはありません。すべてのオプション・ツール・安全規則: [docs/MCP.md](../MCP.md) (韓国語)。

## ドキュメント

詳しい使い方は **[Wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)** (英語・韓国語) にあります: [はじめに](https://github.com/Hyounjun-Oh/MapBarber/wiki/Getting-Started) · [点群のラベル付け](https://github.com/Hyounjun-Oh/MapBarber/wiki/Labeling) · [スマート選択](https://github.com/Hyounjun-Oh/MapBarber/wiki/Smart-Pick) · [3D 物体のラベル付け](https://github.com/Hyounjun-Oh/MapBarber/wiki/3D-Boxes) · [自動 3D ボックスラベル付け](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-3D-Box-Labeling) · [MCP による自動ラベル付け](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-Labeling-with-MCP) · [ベンチマークデータセット](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Datasets) · [ベンチマーク書き出し](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Export) · [フレーム列](https://github.com/Hyounjun-Oh/MapBarber/wiki/Frame-Sequences) · [ショートカット](https://github.com/Hyounjun-Oh/MapBarber/wiki/Keyboard-Shortcuts) · [ファイル形式](https://github.com/Hyounjun-Oh/MapBarber/wiki/Files-and-Formats) · [コマンドライン](https://github.com/Hyounjun-Oh/MapBarber/wiki/Command-Line) · [FAQ](https://github.com/Hyounjun-Oh/MapBarber/wiki/FAQ)

このリポジトリ内: [MCP](../MCP.md) (言語モデル用ツール) · [設計](../DESIGN.md) (構成・メモリ・バージョン 1 と同じ結果を保つ方法)。

## ライセンスと引用

[MIT](../../LICENSE) © 2026 Hyounjun Oh。複製物には著作権表示を残し、MapBarber を使った成果物では次のように引用してください。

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

サードパーティ作品はそれぞれのライセンスに従い、KITTI のデータを含む画像は CC BY-NC-SA 3.0 です: [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md)。
