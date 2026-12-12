/*
 * Makes resizing the main window faster (included from wdapi_shim.c).
 *
 * Whenever its size changes, SUCCESSOR sets the fonts of some 25 controls one after another, and each change is
 * painted at once. On macOS every such step copies the picture of the entire window to the screen, which takes long,
 * above all on Retina displays. So painting is off until everything has its new size, and then happens once.
 *
 * Even so it takes about 0.2 s, while macOS waits up to 0.1 s for Wine at every step of dragging the window's edge, so
 * the edge lagged behind the mouse. Therefore SUCCESSOR doesn't hear of the new size while the edge is being dragged,
 * only when the mouse pauses or is released.
 *
 * Most of the time for painting was spent by Wine's uxtheme.dll: it fills tab pages and group boxes by stretching a
 * 42 x 42 piece of the theme's picture over them, with smoothing. Where that piece has only one colour, it is filled.
 */

__declspec(dllimport) long   WINAPI SetWindowLongW(HANDLE, int, long);
__declspec(dllimport) long   WINAPI CallWindowProcW(void *, HANDLE, DWORD, DWORD, long);
__declspec(dllimport) long   WINAPI DefWindowProcW(HANDLE, DWORD, DWORD, long);
__declspec(dllimport) HANDLE WINAPI GetWindow(HANDLE, DWORD);
__declspec(dllimport) long   WINAPI GetWindowLongW(HANDLE, int);
__declspec(dllimport) BOOL   WINAPI IsWindow(HANDLE);
__declspec(dllimport) BOOL   WINAPI RedrawWindow(HANDLE, const void *, HANDLE, DWORD);

__declspec(dllimport) DWORD  WINAPI SetTimer(HANDLE, DWORD, DWORD, void *);
__declspec(dllimport) BOOL   WINAPI KillTimer(HANDLE, DWORD);

#define WM_SETREDRAW__ 0x000B
#define WM_WINDOWPOSCHANGED__ 0x0047

static void *orig_main_proc;

typedef struct { HANDLE hwnd, after; int x, y, cx, cy; DWORD flags; } WINDOWPOS_;

#define PAUSE_TIMER 0x52535A    /* not used by VCL, which has its timers in windows of their own */
#define PAUSE_MS 150

static int in_layout;

/* tells SUCCESSOR about the new size, painting only once */
static long lay_out(HANDLE hwnd, const WINDOWPOS_ *change)
{
    HANDLE parts[16], part;
    int i, n = 0;
    long res;

    in_layout = 1;
    /* Not the window itself: without WS_VISIBLE it could disappear from the screen. */
    for (part = GetWindow(hwnd, 5 /* GW_CHILD */); part && n < 16; part = GetWindow(part, 2 /* GW_HWNDNEXT */))
        if (GetWindowLongW(part, -16 /* GWL_STYLE */) & 0x10000000 /* WS_VISIBLE */)
        {
            DefWindowProcW(part, WM_SETREDRAW__, 0, 0);
            parts[n++] = part;
        }
    res = CallWindowProcW(orig_main_proc, hwnd, WM_WINDOWPOSCHANGED__, 0, (long)change);
    for (i = 0; i < n; i++)
        if (IsWindow(parts[i])) DefWindowProcW(parts[i], WM_SETREDRAW__, 1, 0);
    if (n) RedrawWindow(hwnd, 0, 0, 0x85 /* RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN */);
    in_layout = 0;
    return res;
}

static long WINAPI main_window_proc(HANDLE hwnd, DWORD msg, DWORD wp, long lp)
{
    static int dragging, waiting;      /* waiting: SUCCESSOR doesn't know the current size yet */
    const WINDOWPOS_ *change = (const WINDOWPOS_ *)lp;

    if (msg == 0x0231 /* WM_ENTERSIZEMOVE */) dragging = 1;
    if (msg == WM_WINDOWPOSCHANGED__ && !(change->flags & 1 /* SWP_NOSIZE */) && !in_layout)
    {
        if (!dragging)
        {
            waiting = 0;
            return lay_out(hwnd, change);
        }
        waiting = 1;
        SetTimer(hwnd, PAUSE_TIMER, PAUSE_MS, 0);      /* starts anew each time */
        return 0;
    }
    if (msg == 0x0232 /* WM_EXITSIZEMOVE */ || (msg == 0x0113 /* WM_TIMER */ && wp == PAUSE_TIMER))
    {
        if (msg == 0x0232) dragging = 0;
        KillTimer(hwnd, PAUSE_TIMER);
        if (waiting && !in_layout)
        {
            WINDOWPOS_ now = { hwnd };
            RECT_ r;
            waiting = 0;
            GetWindowRect(hwnd, &r);
            now.x = r.left;
            now.y = r.top;
            now.cx = r.right - r.left;
            now.cy = r.bottom - r.top;
            now.flags = 0x14;   /* SWP_NOZORDER | SWP_NOACTIVATE */
            lay_out(hwnd, &now);
        }
        if (msg == 0x0113) return 0;
    }
    return CallWindowProcW(orig_main_proc, hwnd, msg, wp, lp);
}

typedef BOOL (WINAPI *STRETCHBLT)(HANDLE, int, int, int, int, HANDLE, int, int, int, int, DWORD);
static STRETCHBLT orig_stretch;

#define SAMPLE 64

static BOOL WINAPI my_StretchBlt(HANDLE dst, int x, int y, int w, int h,
                                 HANDLE src, int sx, int sy, int sw, int sh, DWORD rop)
{
    static struct { DWORD size; int w, h; WORD planes, bits; DWORD rest[6]; } info = { 40, SAMPLE, -SAMPLE, 1, 32 };
    static HANDLE dc, (WINAPI *brush)(DWORD), (WINAPI *select)(HANDLE, HANDLE);
    static BOOL (WINAPI *blit)(HANDLE, int, int, int, int, HANDLE, int, int, DWORD);
    static BOOL (WINAPI *fill)(HANDLE, int, int, int, int, DWORD), (WINAPI *delete)(HANDLE), (WINAPI *flush)(void);
    static DWORD *pixels, thread;
    HANDLE colour, old;
    DWORD c;
    BOOL ok;
    int i, j;

    if (rop != 0x00CC0020 /* SRCCOPY */ || sw <= 0 || sh <= 0 || sw > SAMPLE || sh > SAMPLE || w <= 0 || h <= 0 ||
        w > 16384 || h > 16384 || w * h < 10000)
        return orig_stretch(dst, x, y, w, h, src, sx, sy, sw, sh, rop);

    if (!thread)
    {
        HANDLE gdi = GetModuleHandleA("gdi32.dll"), bitmap;
        HANDLE (WINAPI *create_dc)(HANDLE) = (void *)GetProcAddress(gdi, "CreateCompatibleDC");
        HANDLE (WINAPI *create_dib)(HANDLE, void *, DWORD, void *, HANDLE, DWORD) = (void *)GetProcAddress(gdi, "CreateDIBSection");
        thread = GetCurrentThreadId();
        brush = (void *)GetProcAddress(gdi, "CreateSolidBrush");
        select = (void *)GetProcAddress(gdi, "SelectObject");
        blit = (void *)GetProcAddress(gdi, "BitBlt");
        fill = (void *)GetProcAddress(gdi, "PatBlt");
        delete = (void *)GetProcAddress(gdi, "DeleteObject");
        flush = (void *)GetProcAddress(gdi, "GdiFlush");
        if (create_dc && create_dib && brush && select && blit && fill && delete && flush && (dc = create_dc(0)) &&
            (bitmap = create_dib(dc, &info, 0, &pixels, 0, 0)))
            select(dc, bitmap);
        else
            pixels = 0;
    }
    if (!pixels || thread != GetCurrentThreadId() || !blit(dc, 0, 0, sw, sh, src, sx, sy, rop))
        return orig_stretch(dst, x, y, w, h, src, sx, sy, sw, sh, rop);
    flush();
    c = pixels[0] & 0xFFFFFF;
    for (i = 0; i < sh; i++)
        for (j = 0; j < sw; j++)
            if ((pixels[i * SAMPLE + j] & 0xFFFFFF) != c)
                return orig_stretch(dst, x, y, w, h, src, sx, sy, sw, sh, rop);

    colour = brush((c & 0xFF) << 16 | (c & 0xFF00) | c >> 16);
    if (!colour) return orig_stretch(dst, x, y, w, h, src, sx, sy, sw, sh, rop);
    old = select(dst, colour);
    ok = fill(dst, x, y, w, h, 0x00F00021 /* PATCOPY */);
    select(dst, old);
    delete(colour);
    return ok;
}

static void fill_faster(void)
{
    BYTE *theme = (BYTE *)GetModuleHandleA("uxtheme.dll");
    if (orig_stretch || !theme) return;
    orig_stretch = (STRETCHBLT)GetProcAddress(GetModuleHandleA("gdi32.dll"), "StretchBlt");
    if (orig_stretch) LOG1("resize: %u StretchBlt import(s) redirected", patch_imports(theme, orig_stretch, my_StretchBlt));
}

/* before the main window is shown */
static void watch_main_window(HANDLE hwnd)
{
    static const char main_form[] = "TForm_Main";
    static HANDLE watched;
    char cls[16];
    int i = 0, n;

    if (hwnd == watched) return;
    n = GetClassNameA(hwnd, cls, sizeof(cls));
    while (i < n && cls[i] == main_form[i]) i++;
    if (i != n || main_form[i]) return;
    watched = hwnd;
    orig_main_proc = (void *)SetWindowLongW(hwnd, -4 /* GWL_WNDPROC */, (long)main_window_proc);
    fill_faster();
}
