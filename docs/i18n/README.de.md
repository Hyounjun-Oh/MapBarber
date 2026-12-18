<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../media/logo-dark.svg">
    <img src="../media/logo-light.svg" alt="MapBarber — ein Friseursalon für Roboterkarten" width="560">
  </picture>
</p>

<p align="center">
  <a href="../../README.md">English</a> · <a href="README.ko.md">한국어</a> · <a href="README.ja.md">日本語</a> · <a href="README.zh.md">简体中文</a> · <b>Deutsch</b> · <a href="README.es.md">Español</a>
</p>

> [!NOTE]
> **Dies ist MapBarber 2, in C++ geschrieben** (Linux). Version 1, in Python geschrieben, läuft auch unter Windows und
> macOS und bleibt im Zweig [`python-legacy`](https://github.com/Hyounjun-Oh/MapBarber/tree/python-legacy) erhalten.

**Ein Friseursalon für Roboterkarten.** OctoMap-Voxelkarten, Punktwolken und 2D-Belegungsraster von ROS bereinigen und bearbeiten, Punktwolken und LiDAR-Scan-Sequenzen beschriften. Alles läuft offline, in einem Fenster — und eine Wolke mit hundert Millionen Punkten ist in zwei Sekunden auf dem Bildschirm.

<p align="center"><sub>C++20 · Qt 6 · Linux · MIT-Lizenz · Auto-Labeling mit MCP</sub></p>

<table align="center">
  <tr>
    <td align="center"><a href="https://youtu.be/LkjfswmHn80"><img src="https://img.youtube.com/vi/LkjfswmHn80/hqdefault.jpg" width="400" alt="MapBarber 2"></a><br><b>MapBarber 2</b> auf einen Blick</td>
    <td align="center"><a href="https://youtu.be/CkgapMGQ6hI"><img src="https://img.youtube.com/vi/CkgapMGQ6hI/hqdefault.jpg" width="400" alt="Auto-Labeling mit MCP"></a><br><b>Auto-Labeling mit MCP</b> — ein Sprachmodell beschriftet einen Scan</td>
  </tr>
</table>

## Funktionen

![Voxel-Editor, Punktwolken-Editor, 2D-Raster-Editor, Punktwolken-Beschriftung, 3D-Objekt-Beschriftung und automatische 3D-Quader-Beschriftung](../media/home.webp)

<sub>LiDAR-Szenen: [KITTI raw dataset](https://www.cvlibs.net/datasets/kitti/raw_data.php), Fahrt 2011_09_26_0005 (Geiger et al., CC BY-NC-SA 3.0), Frame 0 von Hand beschriftet. Mit Version 1 aufgenommen; die Werkzeuge sind hier dieselben.</sub>

- **Voxel-Editor** — OctoMap `.bt` / `.ot`: radieren, hinzufügen, schwebende Inseln, Quader, Schnitt, Lineal, Labels; sieben Millionen Voxel sind in 0,9 s auf dem Bildschirm.
- **Punktwolken-Editor** — PCD, PLY, LAS/LAZ, Text, `.bin`, `.npy`, `.npz`: Rauschfilter, Ausdünnen, Boden, Färben nach jedem Feld; beim Speichern bleibt jedes Feld erhalten.
- **2D-Raster-Editor** — ROS-map_server-Karten: Stift, Linie, Rechteck, Füllen, Sprenkel, Rand zuschneiden, Ursprung.
- **Punktwolken-Beschriftung** — Klassen, Beschriftungspinsel, intelligente Auswahl (ein Klick pro Objekt, Ebene oder Fläche), Schutz beschrifteter Punkte, Prüfwerkzeuge.
- **3D-Objekt-Beschriftung** — eine Klasse in Objekte teilen und jedem einen aufrechten 3D-Quader geben; wenige falsch beschriftete Punkte dehnen keinen Quader.
- **Automatische 3D-Quader-Beschriftung** — Quader und Punktlabels werden in einer Scan-Sequenz vorwärts oder rückwärts in der Zeit weitergetragen.
- **Auto-Labeling mit einem Sprachmodell (MCP)** — Claude, ChatGPT (Codex) oder Gemini sieht sich die Wolke von allen Seiten und die beim Scan aufgenommenen Fotos an, beschriftet jeden Punkt, legt für jedes Objekt einen 3D-Quader an und prüft die eigene Arbeit — in Ihrem Fenster oder für sich.

Außerdem: **Benchmark-Datensätze** mit ihren Labels und Quadern öffnen (KITTI object, tracking und raw, SemanticKITTI, nuScenes, Argoverse 2), **Benchmark-Export** (SemanticKITTI, KITTI object, tracking und Tracklets, nuScenes, OpenPCDet), verlustfreie **Umwandlung** zwischen den drei Kartenarten, Sicherheitskopien ungespeicherter Arbeit und eine **Kommandozeile** für Stapelarbeit.

Ausführliche Anleitung, alle Tastenkürzel und die Hinweise zu Dateien stehen im **[Wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)** (für Version 1 geschrieben: Werkzeuge, Tasten und Texte sind hier dieselben).

## Schnellstart

```bash
git clone https://github.com/Hyounjun-Oh/MapBarber.git
cd MapBarber
./mapbarber.sh                                  # leeres Fenster — Karten hineinziehen
./mapbarber.sh map.bt scan.pcd drive/           # oder Dateien, Frame-Ordner und Datensätze öffnen, je ein Tab
./mapbarber.sh scan.pcd -o map.bt -r 0.1        # oder ohne Fenster: Punkte in eine OctoMap mit 10-cm-Voxeln
```

Mehr braucht es nicht, auf jedem Linux-PC mit einem Grafiktreiber für OpenGL 3.3. Der erste Start installiert Fehlendes aus den Paketen des Systems (apt, dnf, pacman oder zypper) und baut das Programm in ein bis vier Minuten; danach startet es sofort. Ohne Administratorrechte werden Compiler und Qt stattdessen nach `build/tools` geladen, und sonst wird am Rechner nichts geändert. Von Grund auf geprüft unter Ubuntu 20.04, 22.04 und 24.04, Debian 12, Fedora, Arch und openSUSE Tumbleweed (x86-64).

## Neu in 2

- **Auto-Labeling über MCP** — das Herzstück von Version 2. Ein Sprachmodell nutzt den Editor als Werkzeug: es schaut, wählt, beschriftet, legt 3D-Quader an und verfolgt sie, findet die eigenen Fehler und schreibt Benchmark-Dateien — jeder Schritt sichtbar im Fenster, jeder mit Strg+Z rückgängig zu machen
- **Neu geschrieben in C++20** mit Qt 6 und eigener OpenGL-Ansicht: 154 Frames in KITTI-Größe (20 Millionen Punkte) sind in 0,3 s mit 149 MB Speicher auf dem Bildschirm — Version 1 brauchte 7 s und 2,4 GB
- **Dieselben Labels**: dieselben Schritte ergeben dieselben Labels, Quader und Dateien wie in Version 1; die Tests vergleichen Datei für Datei
- **Ein Skript auf jedem Linux-PC**: `./mapbarber.sh` installiert, baut und startet

![Eine Straße, in 16 Frames beschriftet: Quader aus einem Frame, durch die anderen verfolgt](../media/label.png)

## Mit einem Sprachmodell (MCP)

`build/app/mapbarber-mcp` ist ein [MCP](https://modelcontextprotocol.io)-Server. Alles ist aus, solange Sie den Server nicht registrieren oder das Fenster nicht mit einer `--mcp`-Option starten.

```bash
# in the window: the model works on what you see, and you see what it does
./mapbarber.sh --mcp                                  # it looks, selects and suggests labels for you to accept
./mapbarber.sh --mcp-full --mcp-root /data/lidar      # it operates the window: opens documents below that folder,
                                                      # labels, sets the rules, turns the view, saves after a confirmation
claude mcp add mapbarber-window -- "$PWD/build/app/mapbarber-mcp" --window

# on its own, without a window, below a folder you allow
claude mcp add mapbarber -- "$PWD/build/app/mapbarber-mcp" --root /data/lidar --allow-edits --allow-pictures
```

Wie Sie den Server in Claude Code, Claude Desktop, ChatGPT (Codex CLI) und Gemini CLI eintragen, steht im [englischen README](../../README.md#connect-your-assistant). Schritt für Schritt und Hilfe bei Fehlern: [Step by step](../../README.md#step-by-step), [When something does not work](../../README.md#when-something-does-not-work) (Englisch). Der Server ist in jedem Client derselbe: `build/app/mapbarber-mcp --window` (ohne Fenster `--root <Ordner> --allow-edits --allow-pictures`).

Kein Netzwerkport wird geöffnet, Dateien werden nur unter den genannten Ordnern geöffnet, nichts wird ohne Probelauf und Bestätigung geschrieben, und kein Werkzeug löscht Dateien oder führt Code aus. Alle Optionen, die Werkzeuge und die Sicherheitsregeln: [docs/MCP.md](../MCP.md) (Koreanisch).

## Dokumentation

Die vollständige Anleitung steht im **[Wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)** (Englisch, Koreanisch): [Erste Schritte](https://github.com/Hyounjun-Oh/MapBarber/wiki/Getting-Started) · [Punktwolken-Beschriftung](https://github.com/Hyounjun-Oh/MapBarber/wiki/Labeling) · [Intelligente Auswahl](https://github.com/Hyounjun-Oh/MapBarber/wiki/Smart-Pick) · [3D-Objekt-Beschriftung](https://github.com/Hyounjun-Oh/MapBarber/wiki/3D-Boxes) · [3D-Quader-Beschriftung](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-3D-Box-Labeling) · [Benchmark-Datensätze](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Datasets) · [Benchmark-Export](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Export) · [Frame-Sequenzen](https://github.com/Hyounjun-Oh/MapBarber/wiki/Frame-Sequences) · [Tastenkürzel](https://github.com/Hyounjun-Oh/MapBarber/wiki/Keyboard-Shortcuts) · [Dateien und Formate](https://github.com/Hyounjun-Oh/MapBarber/wiki/Files-and-Formats) · [Kommandozeile](https://github.com/Hyounjun-Oh/MapBarber/wiki/Command-Line) · [FAQ](https://github.com/Hyounjun-Oh/MapBarber/wiki/FAQ)

In diesem Repository: [MCP](../MCP.md) (Werkzeuge für ein Sprachmodell) · [Aufbau](../DESIGN.md) (Struktur, Speicher und wie die Ergebnisse gleich denen von Version 1 bleiben).

## Lizenz und Quellenangabe

MapBarber ist Open Source unter der [MIT-Lizenz](../../LICENSE). Copyright © 2026 Hyounjun Oh — das Urheberrecht bleibt beim Autor; die Lizenz erlaubt allen, es zu ihren Bedingungen zu nutzen, zu ändern und weiterzugeben, auch kommerziell.

**Wer MapBarber nutzt, nennt die Quelle.**

- Kopien von MapBarber oder wesentlicher Teile des Codes müssen den Urheberrechtsvermerk und den Text der MIT-Lizenz behalten (eine Bedingung der Lizenz). Jede Quelldatei trägt den Vermerk in den ersten Zeilen.
- Software, Datensätze, Veröffentlichungen, Videos und andere Werke, die mit MapBarber entstanden oder davon abgeleitet sind, müssen es nennen: *MapBarber by Hyounjun Oh — https://github.com/Hyounjun-Oh/MapBarber*. Für Veröffentlichungen zitieren Sie es wie in [CITATION.cff](../../CITATION.cff) („Cite this repository“ auf GitHub).

Abhängigkeiten behalten ihre eigenen Lizenzen (Qt 6 LGPL-3.0, Eigen MPL-2.0, nlohmann/json MIT; nanoflann in `third_party` unter BSD; die Schriften in `share/fonts` unter der SIL Open Font License). Die Bilder mit KITTI-Daten (`docs/media/home.webp`, `home_ko.webp`, `view.png`) stehen unter CC BY-NC-SA 3.0, nicht unter der MIT-Lizenz. Alle Werke Dritter und ihre Lizenzen: [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md).
