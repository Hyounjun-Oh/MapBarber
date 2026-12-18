<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../media/logo-dark.svg">
    <img src="../media/logo-light.svg" alt="MapBarber — una barbería para mapas de robots" width="560">
  </picture>
</p>

<p align="center">
  <a href="../../README.md">English</a> · <a href="README.ko.md">한국어</a> · <a href="README.ja.md">日本語</a> · <a href="README.zh.md">简体中文</a> · <a href="README.de.md">Deutsch</a> · <b>Español</b>
</p>

> [!NOTE]
> **Esto es MapBarber 2, escrito en C++** (Linux). La versión 1, escrita en Python, funciona también en Windows y macOS
> y se conserva en la rama [`python-legacy`](https://github.com/Hyounjun-Oh/MapBarber/tree/python-legacy).

**Una barbería para mapas de robots.** Limpia y edita mapas de vóxeles OctoMap, nubes de puntos y rejillas de ocupación 2D de ROS, y etiqueta nubes de puntos y secuencias de escaneos LiDAR. Todo funciona sin conexión, en una sola ventana — y una nube de cien millones de puntos está en pantalla en dos segundos.

<p align="center"><sub>C++20 · Qt 6 · Linux · licencia MIT · autoetiquetado con MCP</sub></p>

<table align="center">
  <tr>
    <td align="center"><a href="https://youtu.be/LkjfswmHn80"><img src="https://img.youtube.com/vi/LkjfswmHn80/hqdefault.jpg" width="400" alt="MapBarber 2"></a><br><b>MapBarber 2</b> de un vistazo</td>
    <td align="center"><a href="https://youtu.be/CkgapMGQ6hI"><img src="https://img.youtube.com/vi/CkgapMGQ6hI/hqdefault.jpg" width="400" alt="Autoetiquetado con MCP"></a><br><b>Autoetiquetado con MCP</b> — un modelo de lenguaje etiqueta un escaneo</td>
  </tr>
</table>

## Funciones

![Editor de vóxeles, editor de nubes de puntos, editor de rejillas 2D, etiquetado de nubes de puntos, etiquetado de objetos 3D y etiquetado automático de cajas 3D](../media/home.webp)

<sub>Escenas LiDAR: [KITTI raw dataset](https://www.cvlibs.net/datasets/kitti/raw_data.php), recorrido 2011_09_26_0005 (Geiger et al., CC BY-NC-SA 3.0), fotograma 0 etiquetado a mano. Grabado con la versión 1; las herramientas son las mismas aquí.</sub>

- **Editor de vóxeles** — OctoMap `.bt` / `.ot`: borrar, añadir, islas flotantes, caja, corte, regla, etiquetas; siete millones de vóxeles están en pantalla en 0,9 s.
- **Editor de nubes de puntos** — PCD, PLY, LAS/LAZ, texto, `.bin`, `.npy`, `.npz`: filtros de ruido, aclarado, suelo, color por cualquier campo; al guardar se conserva cada campo.
- **Editor de rejillas 2D** — mapas de map_server de ROS: lápiz, línea, rectángulo, relleno, motas, recorte del borde, origen.
- **Etiquetado de nubes de puntos** — clases, pincel de etiquetas, selección inteligente (un clic por objeto, plano o superficie), protección de puntos etiquetados, herramientas de revisión.
- **Etiquetado de objetos 3D** — divide una clase en objetos y da a cada uno una caja 3D vertical; unos pocos puntos mal etiquetados no estiran la caja.
- **Etiquetado automático de cajas 3D** — las cajas y las etiquetas de puntos se llevan hacia delante o hacia atrás en el tiempo por una secuencia de escaneos.
- **Autoetiquetado con un modelo de lenguaje (MCP)** — Claude, ChatGPT (Codex) o Gemini mira la nube desde todos los lados y las fotos tomadas con el escaneo, etiqueta cada punto, crea una caja 3D por objeto y revisa su propio trabajo, en su ventana o por su cuenta.

Además: abrir **datasets de benchmarks** con sus etiquetas y cajas (KITTI object, tracking y raw, SemanticKITTI, nuScenes, Argoverse 2), **exportación a benchmarks** (SemanticKITTI, KITTI object, tracking y tracklets, nuScenes, OpenPCDet), **conversión** sin pérdidas entre los tres tipos de mapa, copias de seguridad del trabajo sin guardar y una **línea de comandos** para trabajo por lotes.

El uso detallado, todos los atajos y las notas sobre archivos están en la **[wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)** (escrita para la versión 1: las herramientas, teclas y textos son los mismos aquí).

## Inicio rápido

```bash
git clone https://github.com/Hyounjun-Oh/MapBarber.git
cd MapBarber
./mapbarber.sh                                  # ventana vacía — suelta mapas en ella
./mapbarber.sh map.bt scan.pcd drive/           # o abre archivos, carpetas de fotogramas y datasets, una pestaña cada uno
./mapbarber.sh scan.pcd -o map.bt -r 0.1        # o sin ventana: puntos a un OctoMap de vóxeles de 10 cm
```

Eso es todo, en cualquier PC con Linux y un controlador gráfico para OpenGL 3.3. La primera ejecución instala lo que falta desde los paquetes del sistema (apt, dnf, pacman o zypper) y compila el programa en uno a cuatro minutos; después arranca al instante. Sin permisos de administrador, los compiladores y Qt se descargan en `build/tools` y no se cambia nada más en el equipo. Probado desde cero en Ubuntu 20.04, 22.04 y 24.04, Debian 12, Fedora, Arch y openSUSE Tumbleweed (x86-64).

## Novedades en 2

- **Autoetiquetado mediante MCP** — el corazón de la versión 2. Un modelo de lenguaje usa el editor como herramientas: mira, elige, etiqueta, crea y sigue cajas 3D, encuentra sus propios errores y escribe archivos de benchmark; cada paso se ve en la ventana y se deshace con Ctrl+Z
- **Escrito de nuevo en C++20** con Qt 6 y su propia vista OpenGL: 154 fotogramas del tamaño de KITTI (20 millones de puntos) están en pantalla en 0,3 s con 149 MB de memoria — la versión 1 tardaba 7 s y usaba 2,4 GB
- **Las mismas etiquetas**: los mismos pasos dan las mismas etiquetas, cajas y archivos que la versión 1; las pruebas comparan archivo por archivo
- **Un script en cualquier PC con Linux**: `./mapbarber.sh` instala, compila y arranca

![Una calle etiquetada en 16 fotogramas: cajas hechas en un fotograma, seguidas por los demás](../media/label.png)

## Con un modelo de lenguaje (MCP)

`build/app/mapbarber-mcp` es un servidor [MCP](https://modelcontextprotocol.io). Todo está apagado mientras no registre el servidor o arranque la ventana con una opción `--mcp`.

```bash
# in the window: the model works on what you see, and you see what it does
./mapbarber.sh --mcp                                  # it looks, selects and suggests labels for you to accept
./mapbarber.sh --mcp-full --mcp-root /data/lidar      # it operates the window: opens documents below that folder,
                                                      # labels, sets the rules, turns the view, saves after a confirmation
claude mcp add mapbarber-window -- "$PWD/build/app/mapbarber-mcp" --window

# on its own, without a window, below a folder you allow
claude mcp add mapbarber -- "$PWD/build/app/mapbarber-mcp" --root /data/lidar --allow-edits --allow-pictures
```

Cómo registrar el servidor en Claude Code, Claude Desktop, ChatGPT (Codex CLI) y Gemini CLI está en el [README en inglés](../../README.md#connect-your-assistant). Paso a paso y solución de problemas: [Step by step](../../README.md#step-by-step), [When something does not work](../../README.md#when-something-does-not-work) (en inglés). El servidor es el mismo en todos los clientes: `build/app/mapbarber-mcp --window` (sin ventana, `--root <carpeta> --allow-edits --allow-pictures`).

No se abre ningún puerto de red, solo se abren archivos bajo las carpetas indicadas, no se escribe nada sin una prueba y una confirmación, y ninguna herramienta borra archivos ni ejecuta código. Todas las opciones, las herramientas y las reglas de seguridad: [docs/MCP.md](../MCP.md) (en coreano).

## Documentación

La guía completa está en la **[wiki](https://github.com/Hyounjun-Oh/MapBarber/wiki)** (inglés, coreano): [Primeros pasos](https://github.com/Hyounjun-Oh/MapBarber/wiki/Getting-Started) · [Etiquetado de nubes de puntos](https://github.com/Hyounjun-Oh/MapBarber/wiki/Labeling) · [Selección inteligente](https://github.com/Hyounjun-Oh/MapBarber/wiki/Smart-Pick) · [Etiquetado de objetos 3D](https://github.com/Hyounjun-Oh/MapBarber/wiki/3D-Boxes) · [Etiquetado automático de cajas 3D](https://github.com/Hyounjun-Oh/MapBarber/wiki/Auto-3D-Box-Labeling) · [Datasets de benchmarks](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Datasets) · [Exportación a benchmarks](https://github.com/Hyounjun-Oh/MapBarber/wiki/Benchmark-Export) · [Secuencias](https://github.com/Hyounjun-Oh/MapBarber/wiki/Frame-Sequences) · [Atajos de teclado](https://github.com/Hyounjun-Oh/MapBarber/wiki/Keyboard-Shortcuts) · [Archivos y formatos](https://github.com/Hyounjun-Oh/MapBarber/wiki/Files-and-Formats) · [Línea de comandos](https://github.com/Hyounjun-Oh/MapBarber/wiki/Command-Line) · [FAQ](https://github.com/Hyounjun-Oh/MapBarber/wiki/FAQ)

En este repositorio: [MCP](../MCP.md) (herramientas para un modelo de lenguaje) · [diseño](../DESIGN.md) (estructura, memoria y cómo se mantienen los mismos resultados que en la versión 1).

## Licencia y atribución

MapBarber es de código abierto bajo la [licencia MIT](../../LICENSE). Copyright © 2026 Hyounjun Oh — los derechos de autor siguen siendo del autor; la licencia permite a cualquiera usarlo, modificarlo y redistribuirlo, también comercialmente, según sus condiciones.

**Al usar MapBarber, cite la fuente.**

- Las copias de MapBarber o de partes sustanciales de su código deben conservar el aviso de copyright y el texto de la licencia MIT (una condición de la licencia). Cada archivo fuente lleva el aviso en sus primeras líneas.
- El software, los conjuntos de datos, los artículos, los vídeos y otras obras hechas con MapBarber o derivadas de él deben nombrarlo: *MapBarber by Hyounjun Oh — https://github.com/Hyounjun-Oh/MapBarber*. En artículos, cítelo como en [CITATION.cff](../../CITATION.cff) («Cite this repository» en GitHub).

Las dependencias mantienen sus propias licencias (Qt 6 LGPL-3.0, Eigen MPL-2.0, nlohmann/json MIT; nanoflann en `third_party` bajo BSD; las fuentes de `share/fonts` bajo la SIL Open Font License). Las imágenes con datos de KITTI (`docs/media/home.webp`, `home_ko.webp`, `view.png`) están bajo CC BY-NC-SA 3.0, no bajo la licencia MIT. Todas las obras de terceros y sus licencias: [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md).
