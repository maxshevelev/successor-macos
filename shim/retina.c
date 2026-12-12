/*
 * Sharp text on Retina displays (included from wdapi_shim.c).
 *
 * The launcher switches Wine to physical pixels and 192 DPI there. Most of SUCCESSOR's windows scale themselves, but its
 * main window deliberately keeps its size in pixels; it enlarges its contents when the window is enlarged. So:
 *   - the main window is made larger by the same factor just before it is shown for the first time;
 *   - so are the few others that don't scale, and the fonts which SUCCESSOR makes smaller by that factor (see `forms`);
 *   - the text of the log and the HEX view, which doesn't follow the window, is zoomed by it (see my_CallWindowProcW).
 */

typedef struct { long left, top, right, bottom; } RECT_;

__declspec(dllimport) int  WINAPI GetClassNameA(HANDLE, char *, int);
__declspec(dllimport) BOOL WINAPI GetWindowRect(HANDLE, RECT_ *);
__declspec(dllimport) BOOL WINAPI SetWindowPos(HANDLE, HANDLE, int, int, int, int, DWORD);
__declspec(dllimport) BOOL WINAPI IsWindowVisible(HANDLE);
__declspec(dllimport) BOOL WINAPI EnumChildWindows(HANDLE, BOOL (WINAPI *)(HANDLE, const long *), const long *);
__declspec(dllimport) HANDLE WINAPI GetPropA(HANDLE, const char *);
__declspec(dllimport) BOOL WINAPI SystemParametersInfoW(DWORD, DWORD, PVOID, DWORD);

/* 100 = normal, 200 = Retina */
static DWORD screen_percent(void)
{
    static DWORD percent;
    if (!percent)
    {
        DWORD (WINAPI *get_dpi)(void) = (DWORD (WINAPI *)(void))GetProcAddress(GetModuleHandleA("user32.dll"), "GetDpiForSystem");
        DWORD dpi = get_dpi ? get_dpi() : 96;
        percent = dpi >= 96 && dpi <= 480 ? dpi * 100 / 96 : 100;
    }
    return percent;
}

/*
 * The properties of SUCCESSOR's windows are reached through the type information that VCL programs carry for loading
 * their forms, so this doesn't depend on the version of SUCCESSOR. Everything is checked; when something looks
 * different, the property stays as it is.
 */
typedef __attribute__((regparm(3))) long (*GET_PROPERTY)(void *object);
typedef __attribute__((regparm(3))) void (*SET_PROPERTY)(void *object, long value, long unused);
typedef __attribute__((regparm(3))) void (*SET_INDEXED)(void *object, long index, long value);

static int in_exe(const void *p)
{
    BYTE *base = GetModuleHandleA(0);
    DWORD size = *(DWORD *)(base + *(DWORD *)(base + 0x3C) + 0x50);   /* SizeOfImage */
    return (BYTE *)p >= base && (BYTE *)p < base + size - 64;
}

static int same_text(const char *a, const char *b, int n)
{
    while (n && *a == *b) a++, b++, n--;
    return !n;
}

static int text_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

/* the VCL object of a window, 0 if there is none */
static BYTE *vcl_object(HANDLE hwnd)
{
    static const char hex[] = "0123456789ABCDEF";
    char name[] = "ControlOfs0000000000000000", cls[64];
    DWORD module = (DWORD)GetModuleHandleA(0), thread = GetCurrentThreadId();
    BYTE *object, *class_, *class_name;
    int i, n = GetClassNameA(hwnd, cls, sizeof(cls));

    for (i = 0; i < 8; i++)
    {
        name[10 + i] = hex[module >> (28 - 4 * i) & 15];
        name[18 + i] = hex[thread >> (28 - 4 * i) & 15];
    }
    if (n <= 0 || !(object = GetPropA(hwnd, name))) return 0;
    class_ = *(BYTE **)object;
    if (!in_exe(class_) || !in_exe(class_ - 72)) return 0;
    class_name = *(BYTE **)(class_ - 56);
    return in_exe(class_name) && class_name[0] == n && same_text((char *)class_name + 1, cls, n) ? object : 0;
}

/* a published property: type, getter, setter, stored, index, default (4 bytes each), number (2), name */
static BYTE *vcl_property(BYTE *object, const char *name)
{
    BYTE *type, *p;
    int count, len = text_len(name), depth;

    type = *(BYTE **)(*(BYTE **)object - 72);
    for (depth = 0; depth < 32 && in_exe(type) && type[0] == 7 /* tkClass */; depth++)
    {
        BYTE **parent;
        p = type + 2 + type[1];                  /* class, parent, number of properties, unit */
        parent = *(BYTE ***)(p + 4);
        p += 10;
        p += 1 + p[0];
        for (count = *(WORD *)p, p += 2; count && in_exe(p); count--, p += 27 + p[26])
            if (p[26] == len && same_text((char *)p + 27, name, len)) return p;
        if (!in_exe(parent)) break;
        type = *parent;
    }
    return 0;
}

static void *vcl_field(BYTE *object, BYTE *property)   /* 0 if it isn't read directly from a field */
{
    DWORD getter = property ? *(DWORD *)(property + 4) : 0;
    return getter >> 24 == 0xFF ? object + (getter & 0xFFFFFF) : 0;
}

/* returns the height before; a height of 0 only asks for it */
static long font_height(BYTE *control, long height)
{
    BYTE **font = vcl_field(control, vcl_property(control, "Font")), *property;
    GET_PROPERTY get;
    SET_PROPERTY set;
    long old;
    if (!font || !*font || !in_exe(**(BYTE ***)font) || !(property = vcl_property(*font, "Height"))) return 0;
    get = *(GET_PROPERTY *)(property + 4);
    set = *(SET_PROPERTY *)(property + 8);
    if (!in_exe((void *)get) || !in_exe((void *)set)) return 0;
    old = get(*font);
    if (height && height != old) set(*font, height, 0);
    return old;
}

/* Controls normally follow the font of their window, but not those that were given a colour of their own. */
static BOOL WINAPI follow_font(HANDLE hwnd, const long *heights)
{
    BYTE *control = vcl_object(hwnd);
    if (control && font_height(control, 0) == heights[0]) font_height(control, heights[1]);
    return 1;
}

static void set_font_height(HANDLE hwnd, BYTE *form, long height)
{
    long heights[2];
    heights[0] = font_height(form, height);
    heights[1] = height;
    if (!heights[0]) return;
    EnumChildWindows(hwnd, follow_font, heights);
}

static void enlarge_limits(BYTE *form)
{
    static const char *const names[] = { "MaxWidth", "MaxHeight", "MinWidth", "MinHeight" };
    BYTE **limits = vcl_field(form, vcl_property(form, "Constraints")), *property;
    SET_INDEXED set;
    long *value;
    int i;
    if (!limits || !*limits || !in_exe(**(BYTE ***)limits)) return;
    for (i = 0; i < 4; i++)
    {
        if (!(property = vcl_property(*limits, names[i])) || !(value = vcl_field(*limits, property))) return;
        set = *(SET_INDEXED *)(property + 8);
        if (!in_exe((void *)set)) return;
        set(*limits, *(long *)(property + 16), *value * (long)screen_percent() / 100);
    }
}

static struct
{
    const char *cls;
    int font;                /* height of its font at 100 %, 0: scales itself */
    int resize;              /* the window doesn't scale itself */
    int limits;              /* nor do its smallest and largest size */
    HANDLE hwnd;
    int w, h;                /* its original size */
}
forms[] =
{
    { "TForm_Main", 0, 1, 0 },
    { "TFormMB", 21, 1, 0 },             /* goes back to its original size each time it is shown */
    { "TFormHW", 0, 1, 1 },
    { "TForm_MEC_ZIF_HELP", 28, 0, 0 },
};

/* While the main window is being enlarged: how much of the wanted width it gets, in 1/1000 (less on a small screen). */
static DWORD main_window_part;

/* before a window appears */
static void enlarge_window(HANDLE hwnd)
{
    char cls[64];
    RECT_ r, area;
    BYTE *object;
    int i, n, w, h, x, y;

    if (screen_percent() == 100 || IsWindowVisible(hwnd)) return;
    n = GetClassNameA(hwnd, cls, sizeof(cls));
    for (i = 0; i < (int)(sizeof(forms) / sizeof(forms[0])); i++)
        if (n == text_len(forms[i].cls) && same_text(cls, forms[i].cls, n)) break;
    if (i == (int)(sizeof(forms) / sizeof(forms[0]))) return;

    object = i ? vcl_object(hwnd) : 0;
    if (object && forms[i].font) set_font_height(hwnd, object, -forms[i].font * (long)screen_percent() / 100);
    if (!forms[i].resize || !GetWindowRect(hwnd, &r) ||
        !SystemParametersInfoW(0x30 /* SPI_GETWORKAREA */, 0, &area, 0)) return;
    w = r.right - r.left;
    h = r.bottom - r.top;
    if (forms[i].hwnd != hwnd)
    {
        forms[i].hwnd = hwnd;
        forms[i].w = w;
        forms[i].h = h;
        if (object && forms[i].limits) enlarge_limits(object);
    }
    else if (!i || forms[i].w != w || forms[i].h != h) return;   /* still enlarged, or resized by the user */

    w = w * (int)screen_percent() / 100;
    h = h * (int)screen_percent() / 100;
    n = w;
    if (w > area.right - area.left) w = area.right - area.left;
    if (h > area.bottom - area.top) h = area.bottom - area.top;
    /* the same centre (the main window: that of the screen), but entirely visible */
    x = i ? (r.left + r.right - w) / 2 : area.left + (area.right - area.left - w) / 2;
    y = i ? (r.top + r.bottom - h) / 2 : area.top + (area.bottom - area.top - h) / 2;
    if (x + w > area.right) x = area.right - w;
    if (y + h > area.bottom) y = area.bottom - h;
    if (x < area.left) x = area.left;
    if (y < area.top) y = area.top;
    if (!i) main_window_part = (DWORD)w * 1000 / (DWORD)n;
    SetWindowPos(hwnd, 0, x, y, w, h, 0x14 /* SWP_NOZORDER | SWP_NOACTIVATE */);
    main_window_part = 0;
    LOG3("retina: window %u enlarged to %u x %u", i, w, h);
}
