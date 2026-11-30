/*
 * Afterlife (LucasArts, 1996; Windows 95 build) - static recompilation host.
 *
 * A 32-bit host on pcrecomp's runtime/native32. The game is one executable,
 * ALIFE.EXE, mapped at its own base 0x00400000 and lifted whole. It draws
 * with plain GDI: 8-bit DIB sections, blitted to its window.
 *
 * The display is a 256-colour one, as the game was made for: native32's
 * palette device answers its palette questions, and its window's DC is an
 * 8-bit screen of the host's, which the shared presenter (pcrecomp
 * runtime/present) scales into the window through that system palette.
 * --classic leaves the window to the game, drawn by GDI at the desktop's
 * depth. docs/bringup.md and docs/remaster.md have the rest.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "native32.h"
#include "recomp_trace.h"
#include "present/present_int.h"   /* present_fit: scripted clicks in frame pixels */

#define EXE_BASE 0x00400000u
#define ARG(n) MEM32(g_esp + 4 + 4 * (n))

static native32_module_t g_mods[] = { { "ALIFE.EXE", EXE_BASE } };
static char g_game_dir[MAX_PATH];
static DWORD g_watchdog_s;
static int g_headless, g_scripted;
static void record_close(void);
static void record_frame(void);

present_hooks present_title = {
    .name = "Afterlife", .section = "display", .scale = PRESENT_SHARP,
};

static void shim_MessageBoxA(void) {
    fprintf(stderr, "[messagebox] %s: %s\n", (char*)(uintptr_t)ARG(2), (char*)(uintptr_t)ARG(1));
    g_eax = IDOK;
    g_esp += 4 + 4 * 4;
}

static void shim_MessageBoxW(void) {
    fprintf(stderr, "[messagebox] %ls: %ls\n", (wchar_t*)(uintptr_t)ARG(2), (wchar_t*)(uintptr_t)ARG(1));
    recomp_dump_trace("messagebox");
    g_eax = IDOK;
    g_esp += 4 + 4 * 4;
}

/* ---- the screen ------------------------------------------------------------
 * The game's window DC is g_screen, an 8-bit top-down DIB section of the
 * game's resolution: GetDC and BeginPaint on its window hand it out, so every
 * blit, scroll, fill and line the game draws "on screen" lands there, in
 * palette indices, as on a 256-colour display. A blit from one of the game's
 * 8-bit DIB sections copies indices (GDI would match colours). The presenter
 * turns it into colour with the system palette when it draws, so the game's
 * palette cycling (Hell's lava, Heaven's rivers) moves on screen without a
 * redraw, as the hardware palette did.
 *
 * --classic: none of it. The game draws its window, and --shot and --record
 * read a 32-bit shadow of what it blits there. */
static int g_classic;
static int g_w = 640, g_h = 480;          /* the game's resolution (ALIFE.INI) */
static HWND g_wnd;                        /* the game's window */
static HDC g_screen;
static uint8_t* g_screen_px;
static int g_pitch;
static volatile LONG g_dirty;
static uint32_t g_pal[256];               /* the system palette, as last shown */
static WNDPROC g_game_proc;
static HDC g_paint_dc;
static DWORD g_presented_at;

static int ours(HWND h) { return !g_classic && h && h == g_wnd; }

static void screen_make(void) {
    struct { BITMAPINFOHEADER h; RGBQUAD q[256]; } bi = { { sizeof(BITMAPINFOHEADER), g_w, -g_h, 1, 8, BI_RGB } };
    native32_system_palette(g_pal);
    for (int i = 0; i < 256; i++)
        bi.q[i].rgbRed = (BYTE)(g_pal[i] >> 16), bi.q[i].rgbGreen = (BYTE)(g_pal[i] >> 8), bi.q[i].rgbBlue = (BYTE)g_pal[i];
    g_screen = CreateCompatibleDC(NULL);
    SelectObject(g_screen, CreateDIBSection(g_screen, (BITMAPINFO*)&bi, DIB_RGB_COLORS, (void**)&g_screen_px, NULL, 0));
    g_pitch = (g_w + 3) & ~3;
}

/* GetObject does not say which way up a DIB section is (its biHeight comes
 * back positive for the game's top-down ones), so the top-down ones are
 * noted as they are made. ponytail: a fixed table; the game keeps a few dozen. */
static HBITMAP g_topdown[512];

static HBITMAP WINAPI al_CreateDIBSection(HDC dc, const BITMAPINFO* bi, UINT use, void** bits, HANDLE sec, DWORD off) {
    HBITMAP b = CreateDIBSection(dc, bi, use, bits, sec, off);
    for (int i = 0; b && i < 512; i++) if (g_topdown[i] == b) g_topdown[i] = NULL;   /* a reused handle */
    if (b && bi->bmiHeader.biHeight < 0)
        for (int i = 0; i < 512; i++)
            if (!g_topdown[i] || GetObjectType(g_topdown[i]) != OBJ_BITMAP) { g_topdown[i] = b; break; }
    return b;
}

/* An 8-bit DIB section's bits in dc, top row first (pitch < 0 for a bottom-up one). */
static int dib8(HDC dc, const uint8_t** top, int* w, int* h, int* pitch) {
    DIBSECTION ds;
    int down = 0;
    HBITMAP b = (HBITMAP)GetCurrentObject(dc, OBJ_BITMAP);
    if (!b || GetObjectA(b, sizeof ds, &ds) != sizeof ds || ds.dsBm.bmBitsPixel != 8 || !ds.dsBm.bmBits) return 0;
    for (int i = 0; i < 512 && !down; i++) down = g_topdown[i] == b;
    *w = ds.dsBm.bmWidth, *h = ds.dsBm.bmHeight;
    *top = (const uint8_t*)ds.dsBm.bmBits;
    *pitch = ds.dsBm.bmWidthBytes;
    if (!down) *top += (size_t)(*h - 1) * *pitch, *pitch = -*pitch;
    return 1;
}

/* A blit into the screen from an 8-bit DIB section: its indices, nearest
 * neighbour when stretched. 0: not that case, GDI does it. */
static int screen_blit(int dx, int dy, int dw, int dh, HDC src, int sx, int sy, int sw, int sh) {
    const uint8_t* s;
    int w, h, p;
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0 || !dib8(src, &s, &w, &h, &p)) return 0;
    GdiFlush();
    for (int y = 0; y < dh; y++) {
        int ty = dy + y, fy = sy + (int)((long long)y * sh / dh);
        if (ty < 0 || ty >= g_h || fy < 0 || fy >= h) continue;
        uint8_t* d = g_screen_px + (size_t)ty * g_pitch;
        const uint8_t* r = s + (ptrdiff_t)fy * p;
        for (int x = 0; x < dw; x++) {
            int tx = dx + x, fx = sx + (dw == sw ? x : (int)((long long)x * sw / dw));
            if (tx >= 0 && tx < g_w && fx >= 0 && fx < w) d[tx] = r[fx];
        }
    }
    InterlockedExchange(&g_dirty, 1);
    return 1;
}

/* Under the presenter's procedure: the game sees its own resolution, and the
 * pointer it reads with GetCursorPos is where its last mouse message was (in
 * frame pixels: the presenter maps them). */
static volatile LONG g_cur_x = 320, g_cur_y = 240;

static LRESULT CALLBACK game_side(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST && m != WM_MOUSEWHEEL)
        InterlockedExchange(&g_cur_x, (short)LOWORD(lp)), InterlockedExchange(&g_cur_y, (short)HIWORD(lp));
    if (m == WM_SIZE) lp = MAKELPARAM(g_w, g_h);
    /* The game adds SWP_NOSIZE to every move of its window: it may not be resized. */
    if (m == WM_WINDOWPOSCHANGING) return DefWindowProcA(h, m, wp, lp);
    return CallWindowProcA(g_game_proc, h, m, wp, lp);
}

/* The screen to the window: at the game's message pump, when something was
 * drawn or the palette moved, and not more often than every 8 ms. */
static void screen_present(void) {
    uint32_t pal[256];
    DWORD now = GetTickCount();
    if (!g_screen || !g_wnd) return;
    native32_system_palette(pal);
    int moved = memcmp(pal, g_pal, sizeof pal) != 0;
    if ((!g_dirty && !moved) || now - g_presented_at < 8) return;
    if (moved) {
        RGBQUAD q[256];
        memcpy(g_pal, pal, sizeof pal);
        for (int i = 0; i < 256; i++)
            q[i].rgbRed = (BYTE)(pal[i] >> 16), q[i].rgbGreen = (BYTE)(pal[i] >> 8), q[i].rgbBlue = (BYTE)pal[i], q[i].rgbReserved = 0;
        SetDIBColorTable(g_screen, 0, 256, q);   /* the game's GDI colours match against it */
    }
    InterlockedExchange(&g_dirty, 0);
    g_presented_at = now;
    GdiFlush();
    present_frame f = { g_screen_px, g_w, g_h, 8, g_pitch, g_pal, 0, 0 };
    int first = !g_game_proc;
    present_show(g_wnd, &f);
    if (first) {
        g_game_proc = (WNDPROC)present_swap_game_proc((void*)game_side);
        /* The presenter's first placing was refused by the game (game_side):
         * again, now that it can't be. Its last place, else 85% of the work
         * area's height at the picture's shape. */
        int x, y, w, h;
        RECT wa;
        if (present_saved_place(&x, &y, &w, &h)) SetWindowPos(g_wnd, NULL, x, y, w, h, SWP_NOZORDER);
        else if (!g_present.fullscreen && SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0)) {
            h = (wa.bottom - wa.top) * 85 / 100;
            present_resize(h * g_w / g_h, h);
        }
    }
    record_frame();
}

/* ---- the game's window calls, answered for the screen (native32_redirect:
 * plain WINAPI functions, called through the bridge like the real ones) ---- */

static HWND WINAPI al_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD st, int x, int y, int w, int h,
                                      HWND parent, HMENU menu, HINSTANCE hi, LPVOID p) {
    if (!g_classic) present_dpi_aware();
    HWND r = CreateWindowExA(ex, cls, name, st, x, y, w, h, parent, menu, hi, p);
    if (r && !parent && !g_wnd && w > 1 && h > 1) g_wnd = r;   /* not its 1x1 message window */
    return r;
}

static HDC WINAPI al_GetDC(HWND h) { return ours(h) ? g_screen : GetDC(h); }

static int WINAPI al_ReleaseDC(HWND h, HDC dc) {
    if (dc && dc == g_screen) { InterlockedExchange(&g_dirty, 1); return 1; }
    return ReleaseDC(h, dc);
}

static HDC WINAPI al_BeginPaint(HWND h, LPPAINTSTRUCT ps) {
    HDC dc = BeginPaint(h, ps);
    if (!ours(h) || !dc) return dc;
    g_paint_dc = dc;
    ps->hdc = g_screen;
    return g_screen;
}

static BOOL WINAPI al_EndPaint(HWND h, const PAINTSTRUCT* ps) {
    if (ours(h) && ps->hdc == g_screen) {
        PAINTSTRUCT real = *ps;
        real.hdc = g_paint_dc;
        InterlockedExchange(&g_dirty, 1);
        return EndPaint(h, &real);
    }
    return EndPaint(h, ps);
}

static BOOL WINAPI al_PeekMessageA(LPMSG m, HWND h, UINT lo, UINT hi, UINT flags) {
    for (;;) {
        if (!g_classic) screen_present();
        BOOL r = PeekMessageA(m, h, lo, hi, flags);
        /* The presenter's keys (F9-F12, Alt+Enter) and the menu's right-click
         * are its own, not the game's. */
        if (r && (flags & PM_REMOVE) && !g_classic && present_takes_message(m)) {
            TranslateMessage(m);
            DispatchMessageA(m);
            continue;
        }
        return r;
    }
}

/* The game's place for its window, and the desktop it measures, are the
 * presenter's: it sees a desktop of its own resolution with its window on it. */
static BOOL WINAPI al_MoveWindow(HWND h, int x, int y, int w, int hh, BOOL rp) {
    return ours(h) ? TRUE : MoveWindow(h, x, y, w, hh, rp);
}

static BOOL WINAPI al_SetWindowPos(HWND h, HWND after, int x, int y, int w, int hh, UINT f) {
    return ours(h) ? TRUE : SetWindowPos(h, after, x, y, w, hh, f);
}

static BOOL WINAPI al_GetClientRect(HWND h, LPRECT r) {
    if (!g_classic && h && (h == g_wnd || h == GetDesktopWindow())) { SetRect(r, 0, 0, g_w, g_h); return TRUE; }
    return GetClientRect(h, r);
}

static BOOL WINAPI al_GetWindowRect(HWND h, LPRECT r) {
    if (ours(h)) { SetRect(r, 0, 0, g_w, g_h); return TRUE; }
    return GetWindowRect(h, r);
}

static int WINAPI al_GetSystemMetrics(int i) {
    if (!g_classic && (i == SM_CXSCREEN || i == SM_CYSCREEN)) return i == SM_CXSCREEN ? g_w : g_h;
    return GetSystemMetrics(i);
}

static BOOL WINAPI al_ClientToScreen(HWND h, LPPOINT p) { return ours(h) ? TRUE : ClientToScreen(h, p); }

/* Never the player's desktop mode: the game asks for one when its window is
 * the desktop's size (ALIFE.INI's option for it), and the presenter scales. */
static LONG WINAPI al_ChangeDisplaySettingsA(DEVMODEA* dm, DWORD f) { (void)dm; (void)f; return DISP_CHANGE_SUCCESSFUL; }

/* The cursor: in frame pixels under the presenter (game_side keeps it).
 * --classic: Windows' own, except in a scripted or --headless run, where it
 * is the host's (--click sets it; on --headless's private desktop
 * SetCursorPos would move the user's real pointer). */
static BOOL WINAPI al_GetCursorPos(LPPOINT p) {
    if (g_classic && !g_scripted && !g_headless) return GetCursorPos(p);
    p->x = g_cur_x, p->y = g_cur_y;
    return TRUE;
}

static BOOL WINAPI al_SetCursorPos(int x, int y) {
    if (g_classic && !g_scripted && !g_headless) return SetCursorPos(x, y);
    InterlockedExchange(&g_cur_x, x), InterlockedExchange(&g_cur_y, y);
    return TRUE;
}

static BOOL WINAPI al_BitBlt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, DWORD rop);
static BOOL WINAPI al_StretchBlt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, int sw, int sh, DWORD rop);
static BOOL WINAPI al_ScrollDC(HDC d, int dx, int dy, const RECT* sc, const RECT* cl, HRGN rg, LPRECT up) {
    if (d == g_screen) InterlockedExchange(&g_dirty, 1);
    return ScrollDC(d, dx, dy, sc, cl, rg, up);
}

/* ALIFE.INI is read from the game folder (the CD's copy says Resolution = MAX,
 * the desktop's size, and saves to C:\ALIFE). The host's own copy in work\
 * wins: the resolution chosen here and saves under work\save. */
static char g_ini[MAX_PATH];

static void shim_CreateFileA(void) {
    const char* name = (const char*)(uintptr_t)ARG(0);
    const char* base = name ? strrchr(name, '\\') : NULL;
    base = base ? base + 1 : name;
    if (base && !_stricmp(base, "ALIFE.INI")) name = g_ini;
    g_eax = (uint32_t)(uintptr_t)CreateFileA(name, ARG(1), ARG(2), (LPSECURITY_ATTRIBUTES)(uintptr_t)ARG(3),
                                             ARG(4), ARG(5), (HANDLE)(uintptr_t)ARG(6));
    g_esp += 4 + 4 * 7;
}

static native32_shim_t g_shims[] = {
    { "CreateFileA", shim_CreateFileA },
    { "MessageBoxA", shim_MessageBoxA },
    { "MessageBoxW", shim_MessageBoxW },
};

static void redirect_window_calls(void) {
    native32_redirect("BitBlt", (void*)al_BitBlt);
    native32_redirect("StretchBlt", (void*)al_StretchBlt);
    native32_redirect("GetCursorPos", (void*)al_GetCursorPos);
    native32_redirect("SetCursorPos", (void*)al_SetCursorPos);
    native32_redirect("ChangeDisplaySettingsA", (void*)al_ChangeDisplaySettingsA);
    native32_redirect("CreateWindowExA", (void*)al_CreateWindowExA);
    native32_redirect("PeekMessageA", (void*)al_PeekMessageA);
    if (g_classic) return;
    native32_redirect("CreateDIBSection", (void*)al_CreateDIBSection);
    native32_redirect("GetDC", (void*)al_GetDC);
    native32_redirect("ReleaseDC", (void*)al_ReleaseDC);
    native32_redirect("BeginPaint", (void*)al_BeginPaint);
    native32_redirect("EndPaint", (void*)al_EndPaint);
    native32_redirect("ScrollDC", (void*)al_ScrollDC);
    native32_redirect("MoveWindow", (void*)al_MoveWindow);
    native32_redirect("SetWindowPos", (void*)al_SetWindowPos);
    native32_redirect("GetClientRect", (void*)al_GetClientRect);
    native32_redirect("GetWindowRect", (void*)al_GetWindowRect);
    native32_redirect("GetSystemMetrics", (void*)al_GetSystemMetrics);
    native32_redirect("ClientToScreen", (void*)al_ClientToScreen);
}

/* ---- diagnostics ---------------------------------------------------------- */

void recomp_not_lifted(uint32_t va) {
    fprintf(stderr, "\n[not-lifted] sub_%08X  (called from 0x%08X)\n", va, g_cur_func);
    recomp_dump_trace("not-lifted");
    native32_dump_icalls(8);
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 2);
}

recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }

static LONG CALLBACK crash(EXCEPTION_POINTERS* ep) {
    static volatile LONG once;
    EXCEPTION_RECORD* r = ep->ExceptionRecord;
    HMODULE hm;
    if ((r->ExceptionCode & 0xF0000000u) != 0xC0000000u) return EXCEPTION_CONTINUE_SEARCH;
    /* A fault inside a Windows DLL is its own business first (ddraw probes
     * with __try); only the host (lifted code) and code outside any module. */
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)r->ExceptionAddress, &hm) && hm != GetModuleHandleA(NULL))
        return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedExchange(&once, 1)) { Sleep(5000); TerminateProcess(GetCurrentProcess(), 3); }
    fprintf(stderr, "\n=== fault 0x%08lX at %p, thread %lu ===\n", r->ExceptionCode, r->ExceptionAddress,
            GetCurrentThreadId());
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
        fprintf(stderr, "  %s of 0x%08X\n", r->ExceptionInformation[0] == 0 ? "read" :
                r->ExceptionInformation[0] == 1 ? "write" : "execute", (uint32_t)r->ExceptionInformation[1]);
    fprintf(stderr, "  in lifted sub_%08X, last native call %s\n", g_cur_func, g_cur_import);
    fprintf(stderr, "  eax=%08X ecx=%08X edx=%08X ebx=%08X esp=%08X ebp=%08X esi=%08X edi=%08X\n",
            g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi);
    native32_dump_icalls(12);
    recomp_trace_flush();
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_CONTINUE_SEARCH;
}

static DWORD WINAPI watchdog(LPVOID unused) {
    (void)unused;
    Sleep(g_watchdog_s * 1000);
    fprintf(stderr, "\n[watchdog] %lu s: in sub_%08X, last native call %s, %u indirect calls\n",
            g_watchdog_s, g_cur_func, g_cur_import, g_icall_count);
    native32_dump_icalls(8);
    recomp_trace_flush();
    fflush(stderr);
    record_close();
    TerminateProcess(GetCurrentProcess(), 4);
    return 0;
}

/* ---- --shot S FILE and --record FILE.mp4: the frames the game presents ---
 * The screen (or, with --classic, a 32-bit shadow of the game's blits to its
 * window: on --headless's private desktop a copy of the window is black). */
static DWORD g_shot_s[16];
static char g_shot_file[16][MAX_PATH];
static int g_shots;
static volatile LONG g_shot_due = -1;
static char g_record[MAX_PATH];
static FILE* g_rec;
static HDC g_shadow;
static uint8_t* g_shadow_px;     /* --classic: BGRX, top-down */
static volatile LONG g_blits;

static BOOL CALLBACK find_window(HWND w, LPARAM out) {
    DWORD pid;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(w)) { *(HWND*)out = w; return FALSE; }
    return TRUE;
}

static HWND game_window(void) {
    HWND w = g_wnd;
    if (!w) EnumWindows(find_window, (LPARAM)&w);
    return w;
}

static void write_bmp(const char* file, int w, int h, const uint8_t* bgr, DWORD stride) {
    BITMAPINFOHEADER bh = { sizeof bh, w, h, 1, 24, BI_RGB };
    BITMAPFILEHEADER fh = { 0x4D42, sizeof fh + sizeof bh + stride * h, 0, 0, sizeof fh + sizeof bh };
    FILE* f = fopen(file, "wb");
    if (!f) return;
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&bh, sizeof bh, 1, f);
    fwrite(bgr, stride * h, 1, f);
    fclose(f);
    printf("[shot] %dx%d -> %s\n", w, h, file);
}

/* The frame now as BGRX rows, top-down (w x h). */
static uint32_t* frame_bgrx(int* w, int* h) {
    uint32_t* out;
    if (g_screen_px) {
        *w = g_w, *h = g_h;
        if (!(out = (uint32_t*)malloc((size_t)g_w * g_h * 4))) return NULL;
        for (int y = 0; y < g_h; y++)
            for (int x = 0; x < g_w; x++) out[y * g_w + x] = g_pal[g_screen_px[(size_t)y * g_pitch + x]];
        return out;
    }
    if (!g_shadow_px) return NULL;
    *w = 640, *h = 480;
    if (!(out = (uint32_t*)malloc(640 * 480 * 4))) return NULL;
    GdiFlush();
    memcpy(out, g_shadow_px, 640 * 480 * 4);
    return out;
}

static void shot_write(LONG due) {
    int w, h;
    uint32_t* px;
    if (due < 0 || !(px = frame_bgrx(&w, &h))) return;
    DWORD stride = (w * 3 + 3) & ~3u;
    uint8_t* out = (uint8_t*)calloc(stride, h);
    for (int y = 0; out && y < h; y++)
        for (int x = 0; x < w; x++) memcpy(out + (size_t)(h - 1 - y) * stride + x * 3, px + y * w + x, 3);
    if (out) write_bmp(g_shot_file[due], w, h, out, stride);
    free(out);
    free(px);
    InterlockedExchange(&g_shot_due, -1);
}

static void record_frame(void) {
    int w, h;
    uint32_t* px;
    if (!g_record[0] || !(px = frame_bgrx(&w, &h))) return;
    if (!g_rec) {
        char cmd[MAX_PATH + 256];
        _snprintf(cmd, sizeof cmd - 1, "ffmpeg -hide_banner -loglevel error -y -f rawvideo -pix_fmt bgr0 -s %dx%d "
                  "-use_wallclock_as_timestamps 1 -i - -vf format=yuv420p -fps_mode vfr \"%s\"", w, h, g_record);
        cmd[sizeof cmd - 1] = 0;
        g_rec = _popen(cmd, "wb");
        if (!g_rec) { fprintf(stderr, "[record] cannot start ffmpeg\n"); g_record[0] = 0; }
    }
    if (g_rec) fwrite(px, (size_t)w * h * 4, 1, g_rec);
    free(px);
}

/* --classic: each copy to the window, again into the shadow. */
static void shadow_blit(HDC dst, int dx, int dy, int dw, int dh, HDC src, int sx, int sy, int sw, int sh) {
    if (!WindowFromDC(dst)) return;              /* off-screen work, not the window */
    InterlockedIncrement(&g_blits);
    if (!g_record[0] && !g_shots) return;
    if (!g_shadow) {
        BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), 640, -480, 1, 32, BI_RGB } };
        g_shadow = CreateCompatibleDC(NULL);
        SelectObject(g_shadow, CreateDIBSection(g_shadow, &bi, DIB_RGB_COLORS, (void**)&g_shadow_px, NULL, 0));
    }
    if (dw == sw && dh == sh) BitBlt(g_shadow, dx, dy, dw, dh, src, sx, sy, SRCCOPY);
    else StretchBlt(g_shadow, dx, dy, dw, dh, src, sx, sy, sw, sh, SRCCOPY);
    if (g_shot_due >= 0 && dw * dh >= 640 * 480 / 4) shot_write(g_shot_due);
    record_frame();
}

static BOOL WINAPI al_BitBlt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, DWORD rop) {
    if (d && d == g_screen) {
        if (s && rop == SRCCOPY && screen_blit(x, y, w, h, s, sx, sy, w, h)) return TRUE;
        InterlockedExchange(&g_dirty, 1);
        return BitBlt(d, x, y, w, h, s, sx, sy, rop);
    }
    BOOL r = BitBlt(d, x, y, w, h, s, sx, sy, rop);
    if (g_classic && s && rop == SRCCOPY) shadow_blit(d, x, y, w, h, s, sx, sy, w, h);
    return r;
}

static BOOL WINAPI al_StretchBlt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, int sw, int sh, DWORD rop) {
    if (d && d == g_screen) {
        if (s && rop == SRCCOPY && screen_blit(x, y, w, h, s, sx, sy, sw, sh)) return TRUE;
        InterlockedExchange(&g_dirty, 1);
        return StretchBlt(d, x, y, w, h, s, sx, sy, sw, sh, rop);
    }
    BOOL r = StretchBlt(d, x, y, w, h, s, sx, sy, sw, sh, rop);
    if (g_classic && s && rop == SRCCOPY) shadow_blit(d, x, y, w, h, s, sx, sy, sw, sh);
    return r;
}

/* ponytail: a 200 ms grace for the frame in flight, not a lock. */
static void record_close(void) {
    if (!g_rec) return;
    g_record[0] = 0;
    Sleep(200);
    _pclose(g_rec);
    g_rec = NULL;
}

static DWORD WINAPI shot_thread(LPVOID unused) {
    (void)unused;
    DWORD t0 = GetTickCount();
    for (int i = 0; i < g_shots; i++) {
        DWORD at = t0 + g_shot_s[i] * 1000, now = GetTickCount();
        if (at > now) Sleep(at - now);
        InterlockedExchange(&g_shot_due, i);
        /* The screen is whole at any moment; the classic shadow waits a
         * second for a blit. ponytail: a still screen blits nothing, so the
         * last frame is read from this thread without a lock (a torn frame
         * is fine for a shot). */
        for (int k = 0; k < 50 && g_shot_due >= 0 && !g_screen_px; k++) Sleep(20);
        if (g_shot_due >= 0) shot_write(g_shot_due);
    }
    return 0;
}

/* ---- --key VK@S, --click X,Y@S, --click X,Y,X2,Y2@S (a drag), --move X,Y@S
 * Posted to the game window, not SendInput: under --headless the window is on
 * a desktop of its own, and SendInput would type into the user's session.
 * Coordinates are the game's (frame) pixels. */
static struct { int x, y, x2, y2; WORD vk; DWORD at; } g_input[64];
static int g_ninput;
#define MOVE_ONLY 0xFFFF

/* A frame pixel as the window's client pixel, which the presenter maps back
 * (to_frame rounds down, so this rounds up). */
static LPARAM client_lp(HWND w, int x, int y) {
    RECT cr;
    present_rect r;
    present_frame f = { g_screen_px, g_w, g_h, 8, g_pitch, g_pal, 0, 0 };
    if (g_classic || !GetClientRect(w, &cr)) return MAKELPARAM(x, y);
    present_fit(cr.right, cr.bottom, &f, g_present.scale, &r);
    int dw = r.right - r.left, dh = r.bottom - r.top;
    return MAKELPARAM(r.left + (x * dw + g_w - 1) / g_w, r.top + (y * dh + g_h - 1) / g_h);
}

static void mouse_to(HWND w, int x, int y, WPARAM buttons) {
    POINT pt = { x, y };
    if (g_classic) ClientToScreen(w, &pt);
    InterlockedExchange(&g_cur_x, pt.x);
    InterlockedExchange(&g_cur_y, pt.y);
    PostMessageA(w, WM_MOUSEMOVE, buttons, client_lp(w, x, y));
}

static DWORD WINAPI input_thread(LPVOID unused) {
    (void)unused;
    DWORD t0 = GetTickCount();
    for (int i = 0; i < g_ninput; i++) {
        DWORD at = t0 + g_input[i].at, now = GetTickCount();
        if (at > now) Sleep(at - now);
        HWND w = game_window();
        if (!w) { printf("[input] no window\n"); continue; }
        if (g_input[i].vk == MOVE_ONLY) {
            mouse_to(w, g_input[i].x, g_input[i].y, 0);
            printf("[move] %d,%d at %lu ms\n", g_input[i].x, g_input[i].y, GetTickCount() - t0);
            continue;
        }
        if (g_input[i].vk) {
            UINT sc = MapVirtualKeyA(g_input[i].vk, 0);
            LPARAM lp = 1 | ((LPARAM)sc << 16);
            PostMessageA(w, WM_KEYDOWN, g_input[i].vk, lp);
            Sleep(150);
            PostMessageA(w, WM_KEYUP, g_input[i].vk, lp | 0xC0000000);
            printf("[key] 0x%02X at %lu ms\n", g_input[i].vk, GetTickCount() - t0);
            continue;
        }
        int x = g_input[i].x, y = g_input[i].y, x2 = g_input[i].x2, y2 = g_input[i].y2;
        mouse_to(w, x, y, 0);
        Sleep(250);
        PostMessageA(w, WM_LBUTTONDOWN, MK_LBUTTON, client_lp(w, x, y));
        Sleep(200);
        for (int k = 1; k <= 10 && (x2 != x || y2 != y); k++) {   /* a drag, in ten steps */
            mouse_to(w, x + (x2 - x) * k / 10, y + (y2 - y) * k / 10, MK_LBUTTON);
            Sleep(60);
        }
        PostMessageA(w, WM_LBUTTONUP, 0, client_lp(w, x2, y2));
        printf("[click] %d,%d", x, y);
        if (x2 != x || y2 != y) printf(" to %d,%d", x2, y2);
        printf(" at %lu ms\n", GetTickCount() - t0);
    }
    return 0;
}

static int add_input(const char* spec, int click) {
    const char* at = strchr(spec, '@');
    if (!at || g_ninput >= 64) return 0;
    if (click) {
        int n = sscanf(spec, "%d,%d,%d,%d", &g_input[g_ninput].x, &g_input[g_ninput].y,
                       &g_input[g_ninput].x2, &g_input[g_ninput].y2);
        if (n == 2) { g_input[g_ninput].x2 = g_input[g_ninput].x; g_input[g_ninput].y2 = g_input[g_ninput].y; }
        else if (n != 4) return 0;
    } else {
        g_input[g_ninput].vk = (WORD)strtoul(spec, NULL, 0);
    }
    g_input[g_ninput++].at = (DWORD)(atof(at + 1) * 1000);
    return 1;
}

/* The game's own resolutions (its INI's Resolution; the DOS build's readme
 * names 640x480, 800x600, 1024x768 and 1600x1200). */
static int set_resolution(const char* s) {
    int w, h;
    if (sscanf(s, "%dx%d", &w, &h) != 2 || w < 640 || h < 480 || w > 4096 || h > 4096) return 0;
    g_w = w, g_h = h;
    return 1;
}

static int host_main(int argc, char** argv) {
    const char* game = "game";
    int run = 0;
    char res[32];
    setvbuf(stderr, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);
    /* Silent test runs: --mute, and --headless unless PCRECOMP_MUTE says
     * otherwise (native32_init mutes the audio session; PCRECOMP_MUTE=0
     * restores it). Set before the relaunches, which inherit it. */
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--mute") ||
            (!strcmp(argv[i], "--headless") && !GetEnvironmentVariableA("PCRECOMP_MUTE", NULL, 0)))
            SetEnvironmentVariableA("PCRECOMP_MUTE", "1");
    for (int i = 1; i < argc; i++) {
        int rc;
        if (!strcmp(argv[i], "--headless") && (rc = native32_headless()) >= 0) return rc;
    }
    present_load_settings();
    present_ini_get("display", "resolution", "640x480", res, sizeof res);
    set_resolution(res);
    for (int i = 1; i < argc; i++) {
        int n = recomp_trace_arg(argc, argv, i);
        if (n) { i += n - 1; continue; }
        if (present_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--run")) run = 1;
        else if (!strcmp(argv[i], "--headless")) g_headless = 1;
        else if (!strcmp(argv[i], "--mute")) ;
        else if (!strcmp(argv[i], "--classic")) g_classic = 1;
        else if (!strcmp(argv[i], "--res") && i + 1 < argc) { if (!set_resolution(argv[++i])) return 1; }
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
        else if (!strcmp(argv[i], "--watchdog") && i + 1 < argc) g_watchdog_s = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--shot") && i + 2 < argc && g_shots < 16) {
            g_shot_s[g_shots] = strtoul(argv[++i], NULL, 0);
            GetFullPathNameA(argv[++i], MAX_PATH, g_shot_file[g_shots++], NULL);
        }
        else if (!strcmp(argv[i], "--key") && i + 1 < argc) { if (!add_input(argv[++i], 0)) return 1; }
        else if (!strcmp(argv[i], "--click") && i + 1 < argc) { if (!add_input(argv[++i], 1)) return 1; }
        else if (!strcmp(argv[i], "--move") && i + 1 < argc) {
            if (!add_input(argv[++i], 1)) return 1;
            g_input[g_ninput - 1].vk = MOVE_ONLY;
        }
        else if (!strcmp(argv[i], "--record") && i + 1 < argc) GetFullPathNameA(argv[++i], MAX_PATH, g_record, NULL);
        else if (!strcmp(argv[i], "--native-trace")) native32_trace_native = 1;
        else if (!strcmp(argv[i], "--callbacks")) native32_trace_callbacks = 1;
        else {
            printf("usage: afterlife [--run] [--classic] [--res WxH] [--headless] [--game DIR] [--watchdog S]\n"
                   "                 [--scale sharp|smooth|crt|nearest|integer] [--fullscreen|--windowed]\n"
                   "                 [--vsync 0|1] [--gdi] [--shot S FILE.bmp] [--record FILE.mp4]\n"
                   "                 [--key VK@S] [--click X,Y@S] [--click X,Y,X2,Y2@S] [--move X,Y@S]\n"
                   "                 [--native-trace] [--callbacks]\n");
            recomp_trace_help();
            return argv[i][1] == 'h' || argv[i][2] == 'h' ? 0 : 1;
        }
    }
    g_scripted = g_ninput > 0;
    GetFullPathNameA(game, MAX_PATH, g_game_dir, NULL);
    {
        char exe[MAX_PATH];
        _snprintf(exe, sizeof exe - 1, "%s\\ALIFE.EXE", g_game_dir);
        exe[MAX_PATH - 1] = 0;
        native32_hold_image(exe, EXE_BASE);
    }

    native32_init();
    native32_allow_heap_code();
    /* The game was made for a 256-colour desktop: it asks GDI for one
     * (warning when it isn't), realizes a palette and animates it. */
    native32_palette_device();
    redirect_window_calls();
    {
        char save[MAX_PATH];
        GetFullPathNameA("work/save", MAX_PATH, save, NULL);
        GetFullPathNameA("work/ALIFE.INI", MAX_PATH, g_ini, NULL);
        CreateDirectoryA("work", NULL);
        CreateDirectoryA(save, NULL);
        /* The scenarios are looked for beside the saves: the CD's four, copied once. */
        for (int i = 1; i <= 4; i++) {
            char from[MAX_PATH], to[MAX_PATH];
            _snprintf(from, sizeof from - 1, "%s\\ASCEN%03d.ASC", g_game_dir, i);
            _snprintf(to, sizeof to - 1, "%s\\ascen%03d.asc", save, i);
            from[MAX_PATH - 1] = to[MAX_PATH - 1] = 0;
            CopyFileA(from, to, TRUE);
        }
        FILE* f = fopen(g_ini, "w");   /* every run: the resolution is the host's setting */
        if (f) {
            fprintf(f, "Resolution     = %dx%d\nResource file  = ALIFE.000\nCD Path        = ALIFE.000\n"
                       "Save games     = %s\nWindow name    = Afterlife\nMixer channels = 8\n"
                       "Color depth    = 8\nHeap size      = 7000\nMusic stream   = 200000, 150000, 32000\n"
                       "Voice stream   = 65000, 48000, 22000\n", g_w, g_h, save);
            fclose(f);
        }
    }
    if (!g_classic) screen_make();
    AddVectoredExceptionHandler(0, crash);
    printf("Afterlife recomp host\n  lifted functions in dispatch: %u\n  %dx%d, %s\n", recomp_dispatch_count, g_w, g_h,
           g_classic ? "classic window" : "presenter");
    if (native32_modules_map(g_game_dir, g_game_dir, g_mods, 1) != 1) {
        fprintf(stderr, "cannot map %s\\ALIFE.EXE at 0x%08X\n", g_game_dir, EXE_BASE);
        return 1;
    }
    int missing = native32_modules_bind(g_shims, (int)(sizeof g_shims / sizeof g_shims[0]));
    if (missing) fprintf(stderr, "warning: %d imports unresolved\n", missing);
    IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)(uintptr_t)(EXE_BASE + MEM32(EXE_BASE + 0x3C));
    uint32_t entry = EXE_BASE + nt->OptionalHeader.AddressOfEntryPoint;
    if (!run) {
        printf("\n(dry run: mapped and bound; --run enters 0x%08X)\n", entry);
        return missing ? 1 : 0;
    }
    if (!SetCurrentDirectoryA(g_game_dir)) { fprintf(stderr, "cannot enter %s\n", g_game_dir); return 1; }
    if (g_watchdog_s) CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));
    if (g_shots) CloseHandle(CreateThread(NULL, 0, shot_thread, NULL, 0, NULL));
    if (g_ninput) CloseHandle(CreateThread(NULL, 0, input_thread, NULL, 0, NULL));
    if (!native32_attach_imports(EXE_BASE)) return 1;
    printf("  entering 0x%08X\n\n", entry);
    native32_call_guest(entry, 0, NULL);
    record_close();
    printf("\nentry returned eax=%08X\n", g_eax);
    return (int)g_eax;
}

/* Lifted code runs on the host's C stack and nests deeply, so it gets 16 MB on
 * a thread of its own; the first thread is linked with 256 KB (CMakeLists.txt)
 * so its stack fits below ALIFE.EXE (native32_hold_image). */
static int g_argc;
static char** g_argv;
static DWORD WINAPI host_thread(LPVOID unused) { (void)unused; return (DWORD)host_main(g_argc, g_argv); }

int main(int argc, char** argv) {
    DWORD code = 1;
    g_argc = argc;
    g_argv = argv;
    HANDLE t = CreateThread(NULL, 16u << 20, host_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!t) return 1;
    WaitForSingleObject(t, INFINITE);
    GetExitCodeThread(t, &code);
    return (int)code;
}
