# Roadmap

## Next
- **Play a year**: souls arriving, the advisors, disasters, saving and loading,
  the Global menu's speeds.
- **A conformance harness** (REPO_RULES section 9): the dry-run bind count, the
  main menu, a zoned planet with a road and a loaded scenario, each checked
  from `--shot`.
- **The resolution in the F10 menu** (now `--res` and `afterlife.ini`), and a
  `desktop` choice that matches the monitor.
- **A pad**: the presenter's `pointer = left_stick` mapper (Theme Park, X-COM)
  for a mouse-driven game.
- **A real GPU and a high-refresh monitor** check: the runs so far were on
  test VMs (WARP).

## Later
- **Linux and macOS**: a Wine route (clang-cl or mingw cross-build, as in
  redalert2-recomp's `setup.sh --wine`), tried and tested before `setup.sh` offers it.
- **Nintendo 3DS**: a fit on paper (2D, mouse-driven, a sim), but the 148 MB
  `ALIFE.000` and a 7 MB game heap need streaming from SD, and 640x480 must be
  shown on 400x240 and 320x240 screens. A 1024x768 or larger picture does not fit.
- The MS-DOS build (`ALIFEDOS.EXE`, DOS/4GW) is out of scope: the Windows build
  is the same game.

## Done
- 0.2.0 (unreleased): the shared presenter, a 256-color display, any resolution,
  scenarios, live input.
- 0.1.0: first boot, a new planet, zoning, headless shots.
