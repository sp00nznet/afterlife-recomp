# Bring-up notes

What Afterlife needed, in the order it turned up. Each item says where the fix
lives: in this repository's host (`src/runtime/host.c`), or in pcrecomp
(now on `main`), when another game would hit it too.

## The copy of the game

The copy used here is a raw `MODE1/2352` BIN/CUE image of the US CD. 7-Zip does not read a raw 2352-byte image; keeping bytes 16..2064 of each
sector gives a plain ISO, which it does. The CD has:

- `ALIFE.EXE`: the Windows 95 build (PE32, MSVC, imports only `KERNEL32`,
  `USER32`, `GDI32`, `WINMM`, `comdlg32`). **This is the one recompiled.**
- `ALIFEDOS.EXE`: the MS-DOS build (DOS/4GW, with `IMUSE.EXE` and
  `UVCONFIG.EXE`).
- `ALIFE.000` (148 MB), `FULL.000`, `MEDIUM.000`: the resource files;
  `ALIFE.INI` says where they are.

No copy protection: no SafeDisc, SecuROM or driver, no CD check beyond
`ALIFE.INI`'s `CD Path`.

## Lifting

One module at `0x00400000`. The catalog (`disasm32`) finds 13,142 functions,
99.6% of `.text`; the lift has 0 errors and 21 instructions as no-ops (`int`,
`fnstenv`/`fldenv`, `insd`, in data decoded as code).

- **Jump-table arms in a neighbour's body.** The window procedure is one big
  `switch`, and the catalog cut it into three functions. The piece at
  `0x004CBD5B` holds `jmp [eax*4 + 0x4CBE7B]`, whose arms (`0x004CBCBB` ...)
  sit in the piece before it and are not entries of anything, so the first key
  press stopped at `ITAIL: unresolved VA 0x004CBCBB`. Fixed in pcrecomp
  (`drive32.lift_image`): every jump-table arm outside the body that jumps
  through the table becomes an entry of its own.

## The display: ALIFE.INI

`Resolution = MAX` in the CD's `ALIFE.INI` makes the game take the desktop's
size (1804x972 on the private desktop, with the 640x480 picture in the middle),
and `Save games = C:\ALIFE` writes outside the project. The host answers the
game's `CreateFileA("ALIFE.INI")` with `work\ALIFE.INI`, which it writes on the
every run: `Resolution` from `--res` or `afterlife.ini` (640x480 by default),
saves in `work\save`, the rest as on the CD. The CD's four scenarios are copied
into `work\save` too: the game looks for them beside the saves.

## The gray zones were the game's

New zones drew as a gray dither, and that was taken for a color bug of the
32-bit desktop. It isn't one. A zone is drawn in its sin's color only once a
road touches it. Until then the game draws it as a gray dither, on purpose,
and the tutorial's zoning lesson puts the zone next to a road for that reason.
Lay a road beside the zone (the R key, then a drag) and it turns green, yellow
or red at once. The scenarios, whose zones have roads, show every color. How
this was pinned down:

- The game keeps its own palette table and calls `SetDIBColorTable` on its
  DIB section before every blit to the window, so at 32 bits GDI converts
  with the right colors, palette animation included.
- `GetSystemPaletteEntries` fails at 32 bits, but the static colors it would
  give came out right anyway. A run under Windows' 256-color mode
  (`native32_require_color_depth(8)`), where GDI is a real palette device,
  drew the same gray. So did a fresh lift with pcrecomp main (2026-11-29).
- A trace of the functions first entered after the drag showed the zone
  committed (`0x44B4FB` and kin write the tile map).
- The pending zone under the cursor draws solid green. The committed one is
  gray until a road arrives.

What did differ at 32 bits:

- the "designed for 256 colors" warning box;
- the palette cycling. The game cycles ranges of its palette every 100 ms
  (`0x4CF10E`, with `AnimatePalette` underneath). On a 256-color display that
  moves every pixel of those colors at once. On a 32-bit desktop it shows only
  where the game happens to redraw. Two shots a second apart of a still
  scenario screen differ in 0 pixels under `--classic`, and in 3,000 to 6,700
  pixels (the rivers and lava) through the 8-bit screen below.

## The display: a 256-color device, drawn by the presenter

- **pcrecomp `native32_palette_device()`** (#228) answers the game's palette
  questions as Windows 95 at 256 colors would:
  - `GetDeviceCaps` says 8 bits with a palette;
  - `GetSystemPaletteEntries`, `RealizePalette` and `AnimatePalette` keep a
    system palette;
  - `native32_system_palette` hands that palette to the host.
- **The window's DC is the host's 8-bit screen.** `GetDC` and `BeginPaint` on
  the game's window return it.
  - A blit from one of the game's 8-bit DIB sections copies indices.
  - Everything else (scrolls, fills, the XOR drag rectangle) is GDI on the
    8-bit surface, as on the hardware.
  - GetObject reports the game's top-down DIB sections with a positive height,
    so the host notes the top-down ones in `CreateDIBSection`.
- **The presenter.** At the game's `PeekMessageA`, when something was drawn
  or the palette moved, the screen goes to `present_show` with the system
  palette, at most every 8 ms.
- **Why `present_show` and not the other two models.**
  - `present_attach` (Crazy Taxi, HotD2) leaves the drawing to the game, and a
    GDI game draws at its own size: no scaling.
  - Theme Park's `present_run` wants its own window and a game on another
    thread. Afterlife owns its window and message loop.
  - `present_show` keeps the game's window and draws our frame into it.
- **What the game sees.** Its window sits at 0,0 on a desktop of its own
  resolution: `GetClientRect`, `GetWindowRect`, `GetSystemMetrics` and
  `ClientToScreen` say so.
  - Its own `MoveWindow` and `SetWindowPos` are ignored.
  - `WM_SIZE` reaches it with its resolution.
  - Its `WM_WINDOWPOSCHANGING` handler, which adds `SWP_NOSIZE` to every
    move, is skipped.
  - `GetCursorPos` is the last mouse message's point, in frame pixels.
  - `ChangeDisplaySettingsA` never changes the player's desktop.
- **The resolution** is the game's own `Resolution` line. The Windows build
  clamps it to the desktop, and the desktop it measures is now its
  resolution, so any size works. 1024x768 and 1920x1080 were checked; at
  1920x1080 both planes are on screen.

## Screenshots and recording

The game draws with plain GDI: 8-bit DIB sections, `BitBlt`/`StretchBlt` to
the window, the map view and the panels as separate blits, and only what
changed. On the private desktop of `--headless` a copy of the window is black,
so the host wraps `BitBlt` and `StretchBlt` and repeats every copy to the
window into a 640x480 32-bit shadow (GDI does the palette). `--shot` writes
the shadow; a still screen blits nothing, so a shot taken then writes the
shadow as it is.

## Input

The game reads window messages and `GetCursorPos`; it has no DirectInput. On
the private desktop `SetCursorPos` would move the user's real pointer, so the
host keeps the cursor itself (`GetCursorPos`/`SetCursorPos` shims) and
`--click` sets it, then posts `WM_MOUSEMOVE`/`WM_LBUTTONDOWN`/`WM_LBUTTONUP`.
`--click X,Y,X2,Y2@S` drags in ten steps, which is how a zone is laid.

## Sound

Plain `waveOut`. `--headless` sets `PCRECOMP_MUTE=1` and pcrecomp's
`native32_init` mutes the process's audio session.
