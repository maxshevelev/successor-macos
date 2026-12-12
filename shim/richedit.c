/*
 * Works around Wine's RichEdit bugs, for all of SUCCESSOR's RichEdit controls (included from wdapi_shim.c).
 *
 * They show in the HEX view, a RichEdit without WS_VSCROLL (SUCCESSOR puts its own scroll bar next to it) but with
 * ES_DISABLENOSCROLL. That only means "disable the bar instead of hiding it".
 *
 * 1. When such a control scrolls, Wine's riched20 (ITextHostImpl_TxSetScrollPos) shows a scroll bar regardless of
 *    whether it was asked for. With ES_DISABLENOSCROLL a requested bar is never hidden, so if it isn't there now,
 *    it was never requested.
 * 2. SUCCESSOR finds out how many rows fit by adding empty lines until
 *        line(EM_CHARFROMPOS(bottom)) - EM_GETFIRSTVISIBLELINE
 *    stops growing. For an empty line Wine answers EM_CHARFROMPOS with a position on the next one, and it
 *    counts a first line that is partly scrolled out as visible. The result was one or two rows too many, which
 *    scrolled the header out of view.
 * 3. SUCCESSOR scrolls the HEX view by replacing its text, so the control itself must stay at the top. But the text
 *    ends with an empty line that needn't fit, and Wine scrolled to it: after adding text, and on the mouse wheel.
 * 4. After a change of the text size (EM_SETZOOM, Ctrl + wheel) Wine selects a font of the new size, but keeps the
 *    character widths it has cached for the old one, so letters overlap or stand apart.
 * 5. A control that has just been created wraps its text at the width of its window including the border.
 *
 * It also makes scrolling the HEX view faster:
 * 6. SUCCESSOR adds the rows one by one, each time selecting the end and setting the same colour. That is slow in
 *    Wine, so while redrawing is off, rows of one colour are collected and inserted together.
 * 7. For every notch of the mouse wheel SUCCESSOR fills the view twice. Events arrived faster than that and piled up.
 *    Here all waiting notches become one move of the scroll bar, which fills the view once.
 */

#define ES_DISABLENOSCROLL_ 0x2000
#define WS_VSCROLL_ 0x00200000
#define WS_HSCROLL_ 0x00100000

__declspec(dllimport) long WINAPI GetWindowLongW(HANDLE, int);

typedef BOOL (WINAPI *SHOWSCROLLBAR)(HANDLE, int, BOOL);
static SHOWSCROLLBAR orig_show_scroll_bar;

static BOOL WINAPI my_ShowScrollBar(HANDLE hwnd, int bar, BOOL show)
{
    if (show && (bar == 0 /* SB_HORZ */ || bar == 1 /* SB_VERT */))
    {
        DWORD style = (DWORD)GetWindowLongW(hwnd, -16 /* GWL_STYLE */);
        if ((style & ES_DISABLENOSCROLL_) && !(style & (bar ? WS_VSCROLL_ : WS_HSCROLL_))) 
        {
            static volatile long logged;
            if (__sync_fetch_and_add(&logged, 1) == 0) LOG1("richedit: unrequested scroll bar suppressed (window %p)", hwnd);
            return 1;
        }
    }
    return orig_show_scroll_bar(hwnd, bar, show);
}

typedef long (WINAPI *SENDMESSAGE)(HANDLE, DWORD, DWORD, long);
static SENDMESSAGE orig_send_message;

#define EM_GETFIRSTVISIBLELINE_ 0x00CE
#define EM_CHARFROMPOS_         0x00D7
#define EM_LINEINDEX_           0x00BB
#define EM_POSFROMCHAR_         0x00D6
#define EM_GETTEXTLENGTHEX_     0x045F

static int is_rich_edit(HANDLE hwnd)
{
    static const char name[] = "TRichEdit";
    char cls[16];
    int i = 0;
    if (GetClassNameA(hwnd, cls, sizeof(cls)) != (int)sizeof(name) - 1) return 0;
    while (name[i] && cls[i] == name[i]) i++;
    return !name[i];
}

static long WINAPI my_SendMessageW(HANDLE hwnd, DWORD msg, DWORD wp, long lp)
{
    long res = orig_send_message(hwnd, msg, wp, lp);
    if (msg == EM_CHARFROMPOS_ && is_rich_edit(hwnd))
    {
        DWORD how[2] = { 8 /* GTL_NUMCHARS: line breaks count as one, like in positions */ | 2 /* GTL_PRECISE */, 1200 };
        long len = orig_send_message(hwnd, EM_GETTEXTLENGTHEX_, (DWORD)how, 0);
        long *asked = (long *)lp, pt[2] = { 0, 0 };
        if (len >= 0 && res > len) res = len;
        /* on an empty line Wine gives the position after the line break, which is already the next line */
        orig_send_message(hwnd, EM_POSFROMCHAR_, (DWORD)pt, res);
        if (res > 0 && pt[1] > asked[1]) res--;
    }
    else if (msg == EM_GETFIRSTVISIBLELINE_ && is_rich_edit(hwnd))
    {
        long pt[2] = { 1, 1 }, start = orig_send_message(hwnd, EM_LINEINDEX_, (DWORD)res, 0);
        orig_send_message(hwnd, EM_POSFROMCHAR_, (DWORD)pt, start);
        if (pt[1] <= 0) res++;   /* an unscrolled line starts at 1 */
    }
    return res;
}

#define ES_AUTOVSCROLL_     0x0040
#define WM_MOUSEWHEEL_      0x020A
#define MK_CONTROL_         0x0008
#define EM_GETSCROLLPOS_    0x04DD
#define EM_SETSCROLLPOS_    0x04DE
#define EM_SETZOOM_         0x04E1

typedef HANDLE (WINAPI *CREATEWINDOWEXW)(DWORD, const WCHAR *, const WCHAR *, DWORD, int, int, int, int,
                                         HANDLE, HANDLE, HANDLE, void *);
typedef long (WINAPI *CALLWINDOWPROC)(void *, HANDLE, DWORD, DWORD, long);
static CREATEWINDOWEXW orig_create_window;
static CALLWINDOWPROC orig_call_window_proc;

/* A rich edit that was never given a scroll bar of its own: the program does the scrolling. */
static int scrolled_by_program(DWORD style)
{
    return (style & ES_DISABLENOSCROLL_) && !(style & WS_VSCROLL_);
}

/* Without ES_AUTOVSCROLL riched20 doesn't scroll to the caret. */
static HANDLE WINAPI my_CreateWindowExW(DWORD ex, const WCHAR *cls, const WCHAR *title, DWORD style, int x, int y,
                                        int w, int h, HANDLE parent, HANDLE menu, HANDLE inst, void *param)
{
    static const char name[] = "TRichEdit";
    int i = 0;
    if (((DWORD)cls >> 16) && scrolled_by_program(style))
    {
        while (name[i] && cls[i] == (WCHAR)name[i]) i++;
        if (!name[i] && !cls[i]) style &= ~ES_AUTOVSCROLL_;
    }
    return orig_create_window(ex, cls, title, style, x, y, w, h, parent, menu, inst, param);
}

#define WM_DESTROY_         0x0002
#define WM_SETREDRAW_       0x000B
#define EM_REPLACESEL_      0x00C2
#define EM_EXSETSEL_        0x0437
#define EM_SETCHARFORMAT_   0x0444
#define CHARFORMAT2W_SIZE   116
#define ROWS_MAX            16384

/* Text that the program has added, but riched20 hasn't got yet. Always at the end of the text. */
static struct
{
    HANDLE hwnd;                       /* the control whose redrawing is off */
    void *proc;
    int at_end;                        /* the caret is known to be at the end of the text */
    BYTE format[CHARFORMAT2W_SIZE];    /* format set there; size 0 = unknown */
    int len;
    WCHAR text[ROWS_MAX + 1];
} rows;

static void flush_rows(void)
{
    if (!rows.len) return;
    rows.text[rows.len] = 0;
    rows.len = 0;
    orig_call_window_proc(rows.proc, rows.hwnd, EM_REPLACESEL_, 0, (long)rows.text);
}

/* Returns 1 when the message is dealt with (*res = its result). Anything but adding more rows ends the collecting. */
static int collect_rows(void *proc, HANDLE hwnd, DWORD msg, DWORD wp, long lp, long *res)
{
    if (hwnd != rows.hwnd)
    {
        if (msg != WM_SETREDRAW_ || wp) return 0;
        flush_rows();
        rows.hwnd = hwnd;
        rows.proc = proc;
        rows.at_end = 0;
        return 0;
    }
    if (msg == EM_EXSETSEL_ && ((long *)lp)[0] == -1 && ((long *)lp)[1] == -1)
    {
        if (!rows.at_end) *(DWORD *)rows.format = 0;
        *res = 0;
        if (rows.len) return 1;
        rows.at_end = 1;
        return 0;
    }
    if (rows.at_end && msg == EM_SETCHARFORMAT_ && wp == 1 /* SCF_SELECTION */ && *(DWORD *)lp == CHARFORMAT2W_SIZE)
    {
        int i = 0;
        while (i < CHARFORMAT2W_SIZE && ((BYTE *)lp)[i] == rows.format[i]) i++;
        if (rows.len && i == CHARFORMAT2W_SIZE) { *res = 1; return 1; }
        flush_rows();
        mem_cpy(rows.format, (void *)lp, CHARFORMAT2W_SIZE);
        return 0;
    }
    if (rows.at_end && msg == EM_REPLACESEL_ && !wp && lp && *(DWORD *)rows.format)
    {
        int n = wlen((const WCHAR *)lp);
        if (rows.len + n > ROWS_MAX) flush_rows();
        if (n > ROWS_MAX) return 0;
        mem_cpy(rows.text + rows.len, (const void *)lp, n * sizeof(WCHAR));
        rows.len += n;
        *res = n;
        return 1;
    }
    flush_rows();
    rows.at_end = 0;
    if ((msg == WM_SETREDRAW_ && wp) || msg == WM_DESTROY_) rows.hwnd = 0;
    return 0;
}

static DWORD zoom_changes = 1;   /* see check_script_cache */

/* VCL passes every message it doesn't handle itself to riched20 through here. */
static long WINAPI my_CallWindowProcW(void *proc, HANDLE hwnd, DWORD msg, DWORD wp, long lp)
{
    long res, pos[2] = { 0, 0 };
    if (msg == EM_SETZOOM_ || (msg == WM_MOUSEWHEEL_ && (wp & MK_CONTROL_))) zoom_changes++;
    if (!scrolled_by_program((DWORD)GetWindowLongW(hwnd, -16 /* GWL_STYLE */)) || !is_rich_edit(hwnd))
    {
        if (msg == EM_SETZOOM_ && is_rich_edit(hwnd))
        {
            /* SUCCESSOR lets the text of the log grow with the window: "width now / width at start". The width at start
             * is from before enlarge_window, so take the one after it. */
            static DWORD width;
            if (main_window_part) width = wp * 1000 / main_window_part;
            if (width) lp = width;
            wp = wp * screen_percent() / 100;   /* small numbers: riched20 multiplies them with the font size */
        }
        return orig_call_window_proc(proc, hwnd, msg, wp, lp);
    }
    if (msg == WM_MOUSEWHEEL_ && !(wp & MK_CONTROL_)) return 0;   /* SUCCESSOR has already handled it */
    if (collect_rows(proc, hwnd, msg, wp, lp, &res)) return res;
    if (msg == EM_SETZOOM_)
    {
        /* SUCCESSOR sets 100 %, then counts how many characters and rows fit. Right after its creation the control still
         * believes to be as large as its window including the border; this makes it look again. */
        struct { HANDLE hwnd, after; int x, y, cx, cy; DWORD flags; } same = { hwnd, 0, 0, 0, 0, 0, 0x101F };
        orig_call_window_proc(proc, hwnd, 0x0047 /* WM_WINDOWPOSCHANGED */, 0, (long)&same);
        wp = wp * screen_percent() / 100;
    }
    res = orig_call_window_proc(proc, hwnd, msg, wp, lp);
    /* Page Down, selecting with the mouse etc. scroll without asking for ES_AUTOVSCROLL */
    orig_call_window_proc(proc, hwnd, EM_GETSCROLLPOS_, 0, (long)pos);
    if (pos[1])
    {
        pos[1] = 0;
        orig_call_window_proc(proc, hwnd, EM_SETSCROLLPOS_, 0, (long)pos);
    }
    return res;
}

#define WM_QUIT_            0x0012
#define WM_VSCROLL_         0x0115
#define SIF_TRACKPOS_       0x0010
typedef struct { DWORD cbSize, fMask; int nMin, nMax; DWORD nPage; int nPos, nTrackPos; } SCROLLINFO_;
__declspec(dllimport) HANDLE WINAPI GetParent(HANDLE);
__declspec(dllimport) HANDLE WINAPI FindWindowExA(HANDLE, HANDLE, const char *, const char *);
__declspec(dllimport) BOOL   WINAPI IsWindowEnabled(HANDLE);

typedef BOOL (WINAPI *GETSCROLLINFO)(HANDLE, int, SCROLLINFO_ *);
typedef long (WINAPI *DISPATCHMESSAGE)(const MSG_ *);
static GETSCROLLINFO orig_get_scroll_info;
static DISPATCHMESSAGE orig_dispatch;
static HANDLE tracked_bar;   /* the scroll bar that is being moved by my_DispatchMessageW, and where to */
static int tracked_pos;

/* VCL asks for the thumb position, as the message itself has only 16 bits for it. */
static BOOL WINAPI my_GetScrollInfo(HANDLE hwnd, int bar, SCROLLINFO_ *si)
{
    BOOL ok = orig_get_scroll_info(hwnd, bar, si);
    if (ok && hwnd == tracked_bar && (si->fMask & SIF_TRACKPOS_)) si->nTrackPos = tracked_pos;
    return ok;
}

static long WINAPI my_DispatchMessageW(const MSG_ *msg)
{
    static HANDLE last;
    static int delta;        /* less than a notch, left for the next time */
    SCROLLINFO_ si;
    MSG_ next;
    HANDLE bar, tab;
    int notches, pos, d;

    if (msg->message != WM_MOUSEWHEEL_ || (msg->wParam & MK_CONTROL_) ||
        !scrolled_by_program((DWORD)GetWindowLongW(msg->hwnd, -16 /* GWL_STYLE */)) || !is_rich_edit(msg->hwnd) ||
        !(tab = GetParent(msg->hwnd)) || !(bar = FindWindowExA(tab, 0, "TScrollBar", 0)))
        return orig_dispatch(msg);

    d = (short)(msg->wParam >> 16);
    if (last != msg->hwnd || (d ^ delta) < 0) delta = 0;
    last = msg->hwnd;
    delta += d;
    next.message = 0;
    while (PeekMessageW(&next, msg->hwnd, WM_MOUSEWHEEL_, WM_MOUSEWHEEL_, 1 /* PM_REMOVE */))
    {
        if (next.message == WM_QUIT_) { PostQuitMessage((int)next.wParam); break; }
        if (next.wParam & MK_CONTROL_) break;
        delta += (short)(next.wParam >> 16);
        next.message = 0;
    }
    notches = delta / 120;
    delta -= notches * 120;

    mem_set(&si, 0, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = 0x17;   /* SIF_ALL */
    if (notches && IsWindowEnabled(bar) && orig_get_scroll_info(bar, 2 /* SB_CTL */, &si))
    {
        pos = si.nPos - notches;
        if (pos > si.nMax) pos = si.nMax;
        if (pos < si.nMin) pos = si.nMin;
        if (pos != si.nPos)
        {
            tracked_bar = bar;
            tracked_pos = pos;
            orig_send_message(tab, WM_VSCROLL_, 4 /* SB_THUMBPOSITION */ | ((DWORD)pos << 16), (long)bar);
            tracked_bar = 0;
        }
    }
    if (next.message == WM_MOUSEWHEEL_) orig_dispatch(&next);   /* with Ctrl: zoom */
    return 0;
}

/* riched20 keeps one SCRIPT_CACHE per text style. Remember which font each one was made for, and drop it when the
 * style is used with another font. That only happens after a zoom, and asking for the font is slow, so it is only looked
 * at then. */
typedef struct { long height, width, escapement, orientation, weight; BYTE rest[8]; WCHAR face[32]; } LOGFONTW_;
typedef HRESULT (WINAPI *SCRIPTFREECACHE)(void **);
typedef HRESULT (WINAPI *SCRIPTSHAPE)(HANDLE, void **, const WCHAR *, int, int, void *, WORD *, WORD *, void *, int *);
typedef HRESULT (WINAPI *SCRIPTPLACE)(HANDLE, void **, const WORD *, int, const void *, void *, int *, void *, void *);
typedef HRESULT (WINAPI *SCRIPTTEXTOUT)(HANDLE, void **, int, int, DWORD, const void *, const void *, const WCHAR *, int,
                                        const WORD *, int, const int *, const int *, const void *);
typedef HANDLE (WINAPI *GETCURRENTOBJECT)(HANDLE, DWORD);
typedef int (WINAPI *GETOBJECTW)(HANDLE, int, void *);
static SCRIPTFREECACHE script_free_cache;
static SCRIPTSHAPE orig_script_shape;
static SCRIPTPLACE orig_script_place;
static SCRIPTTEXTOUT orig_script_text_out;
static GETCURRENTOBJECT get_current_object;
static GETOBJECTW get_object;

static struct { void **cache; DWORD checked; LOGFONTW_ font; } cache_fonts[256];   /* checked: at which zoom_changes */

static void check_script_cache(HANDLE hdc, void **cache)
{
    int i = (int)(((DWORD)cache >> 3) & 255), k;
    LOGFONTW_ font;
    const BYTE *a = (const BYTE *)&font, *b = (const BYTE *)&cache_fonts[i].font;

    if (!hdc || !cache) return;
    if (*cache && cache_fonts[i].cache == cache && cache_fonts[i].checked == zoom_changes) return;
    mem_set(&font, 0, sizeof(font));
    if (!get_object(get_current_object(hdc, 6 /* OBJ_FONT */), sizeof(font), &font)) return;
    if (*cache && cache_fonts[i].cache == cache)
    {
        for (k = 0; k < (int)sizeof(font) && a[k] == b[k]; k++);
        if (k == sizeof(font)) { cache_fonts[i].checked = zoom_changes; return; }
    }
    if (*cache) script_free_cache(cache);   /* for another font, or not known for which */
    cache_fonts[i].cache = cache;
    cache_fonts[i].checked = zoom_changes;
    cache_fonts[i].font = font;
}

static HRESULT WINAPI my_ScriptShape(HANDLE hdc, void **cache, const WCHAR *text, int len, int max, void *analysis,
                                     WORD *glyphs, WORD *clusters, void *attrs, int *count)
{
    check_script_cache(hdc, cache);
    return orig_script_shape(hdc, cache, text, len, max, analysis, glyphs, clusters, attrs, count);
}

static HRESULT WINAPI my_ScriptPlace(HANDLE hdc, void **cache, const WORD *glyphs, int count, const void *attrs,
                                     void *analysis, int *advances, void *offsets, void *abc)
{
    check_script_cache(hdc, cache);
    return orig_script_place(hdc, cache, glyphs, count, attrs, analysis, advances, offsets, abc);
}

static HRESULT WINAPI my_ScriptTextOut(HANDLE hdc, void **cache, int x, int y, DWORD options, const void *rect,
                                       const void *analysis, const WCHAR *reserved, int nreserved, const WORD *glyphs,
                                       int count, const int *advances, const int *justify, const void *offsets)
{
    check_script_cache(hdc, cache);
    return orig_script_text_out(hdc, cache, x, y, options, rect, analysis, reserved, nreserved, glyphs, count,
                                advances, justify, offsets);
}

static void fix_character_widths(BYTE *riched)
{
    HANDLE usp = LoadLibraryA("usp10.dll"), gdi = LoadLibraryA("gdi32.dll");
    DWORD shape, place, out;
    if (!usp || !gdi) return;
    script_free_cache = (SCRIPTFREECACHE)GetProcAddress(usp, "ScriptFreeCache");
    orig_script_shape = (SCRIPTSHAPE)GetProcAddress(usp, "ScriptShape");
    orig_script_place = (SCRIPTPLACE)GetProcAddress(usp, "ScriptPlace");
    orig_script_text_out = (SCRIPTTEXTOUT)GetProcAddress(usp, "ScriptTextOut");
    get_current_object = (GETCURRENTOBJECT)GetProcAddress(gdi, "GetCurrentObject");
    get_object = (GETOBJECTW)GetProcAddress(gdi, "GetObjectW");
    if (!script_free_cache || !orig_script_shape || !orig_script_place || !orig_script_text_out ||
        !get_current_object || !get_object) return;
    shape = patch_imports(riched, orig_script_shape, my_ScriptShape);
    place = patch_imports(riched, orig_script_place, my_ScriptPlace);
    out = patch_imports(riched, orig_script_text_out, my_ScriptTextOut);
    LOG3("richedit: %u ScriptShape + %u ScriptPlace + %u ScriptTextOut import(s) redirected", shape, place, out);
}

/* The HEX view scrolls for the first time while the main form is being created, so this has to be in place before
 * VCL loads riched20.dll: load it here, from DllMain. */
static void fix_richedit(void)
{
    BYTE *riched = LoadLibraryA("riched20.dll"), *exe = GetModuleHandleA(0);
    HANDLE u32 = GetModuleHandleA("user32.dll");
    DWORD bars, sends, creates, calls, infos, dispatches;
    if (!riched || !exe || !u32) { LOG0("richedit: riched20.dll is not available, left alone"); return; }
    fix_character_widths(riched);
    orig_show_scroll_bar = (SHOWSCROLLBAR)GetProcAddress(u32, "ShowScrollBar");
    orig_send_message = (SENDMESSAGE)GetProcAddress(u32, "SendMessageW");
    bars = patch_imports(riched, orig_show_scroll_bar, my_ShowScrollBar);
    sends = patch_imports(exe, orig_send_message, my_SendMessageW);
    orig_create_window = (CREATEWINDOWEXW)GetProcAddress(u32, "CreateWindowExW");
    orig_call_window_proc = (CALLWINDOWPROC)GetProcAddress(u32, "CallWindowProcW");
    creates = patch_imports(exe, orig_create_window, my_CreateWindowExW);
    calls = patch_imports(exe, orig_call_window_proc, my_CallWindowProcW);
    LOG2("richedit: %u ShowScrollBar + %u SendMessageW import(s) redirected", bars, sends);
    LOG2("richedit: %u CreateWindowExW + %u CallWindowProcW import(s) redirected", creates, calls);
    orig_get_scroll_info = (GETSCROLLINFO)GetProcAddress(u32, "GetScrollInfo");
    orig_dispatch = (DISPATCHMESSAGE)GetProcAddress(u32, "DispatchMessageW");
    infos = patch_imports(exe, orig_get_scroll_info, my_GetScrollInfo);
    /* without the former the latter would move the scroll bar to a wrong place */
    dispatches = infos ? patch_imports(exe, orig_dispatch, my_DispatchMessageW) : 0;
    LOG2("richedit: %u GetScrollInfo + %u DispatchMessageW import(s) redirected", infos, dispatches);
}
