/*
 * Keeps two of SUCCESSOR's windows out of the Dock (included from wdapi_shim.c).
 *
 * Form_DOWNLOADING is designed as visible + minimized, so on every start VCL shows it minimized: first through
 * SetWindowPlacement, then through ShowWindow. On Windows that is hardly noticeable; on macOS the window visibly
 * flies into the Dock. For this one window both calls are kept from showing it minimized: it stays hidden until
 * SUCCESSOR shows it normally (when there is an update).
 *
 * FormMB (motherboard connector settings) is minimized by its "Apply settings" button. On Windows it becomes a small
 * title bar in the corner of the screen. It must not be closed, because SUCCESSOR goes on using what was entered there.
 * Here it is hidden instead; everything in it stays, and choosing the chip (ITE, ENE...) again shows it.
 */

#include "retina.c"
#include "resize.c"

typedef struct { DWORD length, flags, showCmd; long rest[8]; } WINDOWPLACEMENT_;

typedef BOOL (WINAPI *SHOWWINDOW)(HANDLE, int);
typedef BOOL (WINAPI *SETPLACEMENT)(HANDLE, const WINDOWPLACEMENT_ *);
static SHOWWINDOW orig_show_window;
static SETPLACEMENT orig_set_placement;

/* is this a command to show a window of this class minimized? */
static int minimizes(HANDLE hwnd, DWORD cmd, const char *form)
{
    char cls[64];
    int i = 0, n;
    /* SW_SHOWMINIMIZED, SW_MINIMIZE, SW_SHOWMINNOACTIVE, SW_FORCEMINIMIZE */
    if (cmd != 2 && cmd != 6 && cmd != 7 && cmd != 11) return 0;
    n = GetClassNameA(hwnd, cls, sizeof(cls));
    while (i < n && cls[i] == form[i]) i++;
    return i == n && !form[i];
}

static int minimizes_update_window(HANDLE hwnd, DWORD cmd)
{
    return minimizes(hwnd, cmd, "TForm_DOWNLOADING");
}

static BOOL WINAPI my_ShowWindow(HANDLE hwnd, int cmd)
{
    if (minimizes_update_window(hwnd, (DWORD)cmd))
    {
        LOG1("update window: ShowWindow(%u) skipped", cmd);
        return 0;
    }
    if (minimizes(hwnd, (DWORD)cmd, "TFormMB"))
    {
        LOG1("motherboard window: ShowWindow(%u) -> hidden", cmd);
        return orig_show_window(hwnd, 0 /* SW_HIDE */);
    }
    if (cmd) enlarge_window(hwnd);
    if (cmd) watch_main_window(hwnd);
    return orig_show_window(hwnd, cmd);
}

static BOOL WINAPI my_SetWindowPlacement(HANDLE hwnd, const WINDOWPLACEMENT_ *wp)
{
    if (wp && minimizes_update_window(hwnd, wp->showCmd))
    {
        WINDOWPLACEMENT_ hidden = *wp;
        LOG1("update window: SetWindowPlacement(%u) -> hidden", wp->showCmd);
        hidden.showCmd = 0;   /* SW_HIDE: keep the position, don't show */
        return orig_set_placement(hwnd, &hidden);
    }
    return orig_set_placement(hwnd, wp);
}

static void keep_update_window_hidden(void)
{
    BYTE *base = GetModuleHandleA(0);
    HANDLE u32 = GetModuleHandleA("user32.dll");
    DWORD show, place;
    if (!base || !u32) return;
    orig_show_window = (SHOWWINDOW)GetProcAddress(u32, "ShowWindow");
    orig_set_placement = (SETPLACEMENT)GetProcAddress(u32, "SetWindowPlacement");
    show = patch_imports(base, orig_show_window, my_ShowWindow);
    place = patch_imports(base, orig_set_placement, my_SetWindowPlacement);
    LOG2("update window: %u ShowWindow + %u SetWindowPlacement import(s) redirected", show, place);
}
