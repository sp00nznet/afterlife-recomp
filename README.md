# Afterlife — Static Recompilation

Static recompilation of **Afterlife** (LucasArts, 1996), the Heaven-and-Hell
city builder, from the Windows 95 executable on its CD (`ALIFE.EXE`, 30 May
1996) to native C. No emulator and no wrapper DLLs: the game's own code,
recompiled, calling Windows directly. The CD also carries an MS-DOS build
(`ALIFEDOS.EXE`); this project uses the Windows one.

Built on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) toolchain, on
its `main` branch, and following
its house style: layout, command line, headless mode.

![A new planet, zoned: Heaven above, Hell below, drawn by the recompiled game](docs/screenshots/zoned.png)

## Getting Started

You need **your own Afterlife CD** (the US release, with `ALIFE.EXE` and
`ALIFE.000` in its root), in a drive or copied to a folder. Nothing from the
game is in this repository or downloaded for you; everything is built on your
machine from your copy. The game is not installed: it reads everything from
the CD's files, as the CD's "no installation" option did.

### The setup scripts

1. Download this repository (the green **Code** button, then **Download
   ZIP**) and unzip it somewhere with 2 GB free.
2. Windows: double-click **`Setup.cmd`**. Linux and macOS are not supported
   yet; `./setup.sh` says so and stops.
3. Play with **`Afterlife`** in that folder.

The script checks for Python 3.10+, `pefile` and `capstone`, the pcrecomp
toolkit (cloned beside this folder from `main` if it is
missing) and the Visual Studio 2022 C++ compiler, and asks before installing
any of them. It looks for the CD on every drive, or asks
(`Setup.cmd -GameDir E:\` skips the question, `-Yes` answers yes), then
catalogs, lifts and builds; a rerun skips finished steps, and the details go
to `setup.log`. Building by hand and the command line are in
**[docs/building.md](docs/building.md)**.

## Status

**v0.2.0-dev.** In game: a new planet opens, zones and roads go down, the
scenarios load; played by live mouse and keys through the shared presenter.
Not yet played for a year.

| Stage | State |
|---|---|
| Version recompiled | the US CD's `ALIFE.EXE` (30 May 1996), Windows 95 build; no copy protection |
| Lift | 1 module, 13,158 entries, 0 lift errors; pcrecomp `disasm32` + `drive32`, no IDA |
| Host (`build\afterlife.exe`, 32-bit, `native32`) | 121 imports bound (only Windows' own DLLs), 0 unresolved |
| Intro movie, main menu, difficulty menu | work |
| A new planet (Start a New Game, Easy) | **works**: the map of Heaven and Hell, the side panel, the menus; zoom works |
| Zoning, roads | **work**: a zone shows its sin's color once a road touches it; until then the game draws it as a gray dither, by design ([bringup](docs/bringup.md)) |
| Scenarios | load (the CD's four `ASCEN00x.ASC`, copied into `work\save` on the first run) |
| Display | a 256-color palette device (pcrecomp `native32_palette_device`), drawn through the shared presenter; `--classic` for the original window |
| Resolution | the game's own: 640x480 to anything the window holds (1024x768, 1920x1080 checked) |
| Sound | waveOut, the real one; `--headless` runs are muted |
| Headless (`--headless --shot/--record`) | works: frames from the host's 8-bit screen (`--classic`: a shadow of the window's blits) |
| Live input | checked with the OS's own mouse and keys on a test VM: menus, zoning, roads, F11, F12, a resized window |
| Setup.cmd | tested from a fresh clone (2026-11-12): toolkit check, catalog, lift, build and shortcut, then the dry run binds with 0 unresolved |
| Linux, macOS | not yet (`setup.sh` says so) |
| Conformance harness | none yet; the dry run and a scripted zoning run ([docs/testing.md](docs/testing.md)) |

## What the remaster adds

Everything here is on by default; `--classic` gives the original window.

- **The window is yours.** The shared presenter (pcrecomp `runtime/present`)
  draws the game: resize the window and the picture scales (sharp-bilinear,
  smooth, CRT, nearest or integer, **F12**), **F11** or **Alt+Enter** for
  borderless fullscreen, **F10** (or a right-click on the bars) for the
  settings, all kept in `afterlife.ini` beside the program.
- **A real 256-color display.** The game was made for one. It now gets one:
  its palette questions are answered as Windows 95 at 256 colors would, it
  draws into an 8-bit screen, and the colors are put on at present time. The
  "designed for 256 colors" warning is gone, and the game's palette cycling
  (Heaven's rivers, Hell's lava) moves on screen without a redraw, as it did on
  the hardware; on a 32-bit desktop it only showed where something was
  redrawn.
- **More of the planet.** The game's own resolutions, which the Windows build
  limited to your desktop: `--res 1024x768`, `--res 1920x1080`, or
  `[display] resolution = 1920x1080` in `afterlife.ini`. The map view grows
  with it; at 1920x1080 both planes fit on screen at once.
- **The game's own pace** at any window size or refresh rate: it keeps its own
  clock (`timeGetTime`), and the picture is shown when something changed.

| | |
|---|---|
| ![1920x1080: the whole of Heaven and Hell](docs/screenshots/res-1920x1080.png) | ![A resized window, scaled sharp](docs/screenshots/window-scaled.png) |
| ![1024x768](docs/screenshots/res-1024x768.png) | ![A scenario: Dante's Divine Sitcom](docs/screenshots/scenario.png) |

Zones and roads: a zone without a road (left) is the game's gray dither; with
a road beside it (right) it takes its sin's color.

| | |
|---|---|
| ![A zone without a road](docs/screenshots/zone-without-road.png) | ![The same zone with a road](docs/screenshots/zone-with-road.png) |

## Screenshots

Real output of `build\afterlife.exe --headless --run --shot ...`:

| | |
|---|---|
| ![Intro](docs/screenshots/intro.png) | ![Main menu](docs/screenshots/main-menu.png) |
| ![Difficulty](docs/screenshots/difficulty.png) | ![A new planet](docs/screenshots/new-planet.png) |

## Documentation

- [docs/building.md](docs/building.md): building by hand, the command line, build options
- [docs/testing.md](docs/testing.md): the dry run and the scripted zoning run
- [docs/bringup.md](docs/bringup.md): every wall so far and its fix
- [ROADMAP.md](ROADMAP.md), [CHANGELOG.md](CHANGELOG.md), [CONTRIBUTING.md](CONTRIBUTING.md)

## Contributors

See **[CONTRIBUTORS.md](CONTRIBUTORS.md)** for who did what. Thank you, all of
you.

## License

MIT for this repository's own code ([LICENSE](LICENSE)). Afterlife is ©
LucasArts; none of its files, and nothing generated from them, is in this
repository ([NOTICE.md](NOTICE.md)).
