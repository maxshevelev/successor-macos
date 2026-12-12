/*
 * The icon in the Dock (included from wdapi_shim.c).
 *
 * Wine's Mac driver takes it from SUCCESSOR.exe as it is: a plain square. The launcher puts the same artwork in the
 * rounded shape of macOS into dock-icon.ico next to the exe, and here the driver gets those pictures instead. If
 * anything is missing, the original icon stays.
 */

__declspec(dllimport) BOOL   WINAPI ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
__declspec(dllimport) HANDLE WINAPI GetDC(HANDLE);
__declspec(dllimport) int    WINAPI ReleaseDC(HANDLE, HANDLE);

typedef HANDLE (WINAPI *CREATEICON)(BYTE *, DWORD, BOOL, DWORD, int, int, DWORD);
static CREATEICON orig_create_icon;

static BYTE  *dock_icon;
static DWORD  dock_icon_size;

static HANDLE WINAPI my_CreateIconFromResourceEx(BYTE *bits, DWORD size, BOOL icon, DWORD version, int w, int h, DWORD flags)
{
    DWORD i, count = dock_icon[4] | dock_icon[5] << 8;
    for (i = 0; icon && i < count && 6 + 16 * (i + 1) <= dock_icon_size; i++)
    {
        const BYTE *entry = dock_icon + 6 + 16 * i;
        DWORD len = *(const DWORD *)(entry + 8), offset = *(const DWORD *)(entry + 12);
        HANDLE res;
        if ((entry[0] ? entry[0] : 256) != w || w != h) continue;
        if (offset > dock_icon_size || len > dock_icon_size - offset) break;
        res = orig_create_icon(dock_icon + offset, len, icon, version, w, h, flags);
        LOG2("Dock icon: %u pixels, %s", w, res ? "rounded" : "failed");
        if (res) return res;
        break;
    }
    return orig_create_icon(bits, size, icon, version, w, h, flags);
}

/* What modules loaded from now on get when they import `from`. */
static BOOL replace_export(BYTE *module, void *from, void *to)
{
    const BYTE *nt = module + *(DWORD *)(module + 0x3C);
    const DWORD *dir = (const DWORD *)(module + *(const DWORD *)(nt + 0x78));   /* IMAGE_EXPORT_DIRECTORY */
    DWORD *functions = (DWORD *)(module + dir[7]), i, old;
    for (i = 0; i < dir[5]; i++)
    {
        if (module + functions[i] != (BYTE *)from) continue;
        if (!VirtualProtect(&functions[i], 4, 4 /* PAGE_READWRITE */, &old)) return 0;
        functions[i] = (DWORD)to - (DWORD)module;
        VirtualProtect(&functions[i], 4, old, &old);
        return 1;
    }
    return 0;
}

static void round_dock_icon(void)
{
    static const char name[] = "dock-icon.ico";
    char path[520];
    HANDLE file, dc;
    BYTE *user32;
    int i = (int)GetModuleFileNameA(0, path, 500), j = 0;

    while (i > 0 && path[i - 1] != '\\' && path[i - 1] != '/') i--;
    while (name[j]) path[i++] = name[j++];
    path[i] = 0;
    file = CreateFileA(path, 0x80000000 /* GENERIC_READ */, 3, 0, 3 /* OPEN_EXISTING */, 0x80, 0);
    if (file == (HANDLE)-1) { LOG0("Dock icon: no dock-icon.ico"); return; }
    dock_icon = HeapAlloc(GetProcessHeap(), 0, 0x100000);
    if (dock_icon) ReadFile(file, dock_icon, 0x100000, &dock_icon_size, 0);
    CloseHandle(file);
    if (dock_icon_size < 22) return;

    user32 = GetModuleHandleA("user32.dll");
    orig_create_icon = (CREATEICON)GetProcAddress(user32, "CreateIconFromResourceEx");
    if (GetModuleHandleA("winemac.drv")) { LOG0("Dock icon: winemac.drv is already loaded"); return; }
    if (!orig_create_icon || !replace_export(user32, orig_create_icon, my_CreateIconFromResourceEx)) return;
    /* First use of the screen: loads the driver, which at once asks for the icon. */
    if ((dc = GetDC(0))) ReleaseDC(0, dc);
    replace_export(user32, my_CreateIconFromResourceEx, orig_create_icon);
    dock_icon_size = 0;     /* the driver keeps the redirected import, but from now on gets the originals */
}
