# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[SemVer](https://semver.org/).

## [Unreleased]

### Added
- The window on pcrecomp's shared presenter (`runtime/present`): resizable,
  scaled sharp, smooth, CRT, nearest or integer (F12), borderless fullscreen
  (F11, Alt+Enter), the F10 settings menu, settings in `afterlife.ini`.
  `--classic` gives the original window.
- A 256-color display: pcrecomp `native32_palette_device` (#228) answers the
  game's palette questions as Windows 95 at 256 colors, and the window's DC is
  an 8-bit screen of the host's that the presenter colors at present time. The
  "designed for 256 colors" warning is gone, and the game's palette cycling
  (rivers, lava) moves on screen without a redraw.
- The game's own larger resolutions, not limited to the desktop:
  `--res WxH` or `[display] resolution`; 1024x768 and 1920x1080 show more of
  the planet.
- The CD's scenarios are copied into `work\save`, where the game looks for them.
- `--move X,Y@S`; `--click` and `--move` take the game's pixels in any window.

### Changed
- `work\ALIFE.INI` is written on every run (its resolution is the host's).
- Builds against pcrecomp main at or after #228.
- `.github/workflows/installer.yml` runs by hand only (`workflow_dispatch`)
  while the repository is private.

### Fixed
- The "gray zones" were never a color bug: the game draws a zone in its sin's
  color once a road touches it, and as a gray dither until then. The
  documentation said otherwise; `docs/bringup.md` has how it was found.
- A live (not scripted) `--classic` run reads Windows' own cursor; it was
  pinned at 320,240 by the host's scripted cursor.

## [0.1.0] - 2026-11-20

### Changed
- Builds against pcrecomp main; the `pcrecomp-afterlife` branch is merged.
- Brought in line with the other recomps: the README in their order (Getting
  Started, Status, Screenshots, Documentation, Contributors, License), the
  build steps and command line moved to `docs/building.md`, `NOTICE` renamed
  `NOTICE.md` and saying what the MIT license covers and what it doesn't.

### Added
- `CONTRIBUTING.md`, `CONTRIBUTORS.md`, `docs/building.md`, `docs/testing.md`.
- `setup.sh`, which says Linux and macOS are not supported yet and stops.
- `.github/workflows/installer.yml`, the recomp-launcher installer for
  Windows, run by hand only (`workflow_dispatch`).

### Added
- First boot of Afterlife (LucasArts, 1996; the CD's Windows 95 `ALIFE.EXE`)
  on pcrecomp `native32`: lifted whole, 13,158 entries, 0 lift errors, no IDA.
- In game: the intro, the main menu, Start a New Game, a new planet's map of
  Heaven and Hell with its panels, zoom, and zoning (a zone dragged onto a
  plane costs money and changes the tiles).
- `work\ALIFE.INI` served in place of the CD's (640x480, saves in `work\save`).
- `--headless`, `--shot S FILE.bmp` and `--record FILE.mp4` from a shadow copy
  of the game's GDI blits, `--click X,Y@S`, `--click X,Y,X2,Y2@S` (a drag) and
  `--key VK@S` with a host-side cursor, `--mute`.
- `Setup.cmd` (`tools/setup.ps1`), `launcher/launcher.json`, `tools/catalog.py`,
  `docs/bringup.md`.
