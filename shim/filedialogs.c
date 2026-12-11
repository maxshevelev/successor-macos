/*
 * Native macOS open/save panels for SUCCESSOR (included from wdapi_shim.c).
 *
 * SUCCESSOR's VCL shows file dialogs in two ways, both redirected here in memory (the exe is untouched):
 *   - Vista-style COM: CoCreateInstance(CLSID_FileOpenDialog / CLSID_FileSaveDialog) -> IFileOpenDialog /
 *     IFileSaveDialog. We hand out our own object that records the settings and, on Show(), asks the launcher.
 *   - Classic: comdlg32!GetOpenFileNameW / GetSaveFileNameW.
 * The launcher (127.0.0.1:47020) gets the parameters as JSON, shows NSOpenPanel / NSSavePanel and answers
 *   u32 status (1 = chosen, 0 = cancelled), u32 filter_index (1-based), u32 path_len, path (UTF-8, unix).
 * While waiting, messages are pumped and the owner window is disabled, like a real modal dialog.
 * If the launcher is not reachable, Wine's own dialogs are used.
 */

#define DIALOG_PORT 47020

typedef unsigned short WCHAR;
typedef long HRESULT;
typedef struct { DWORD d1; WORD d2, d3; BYTE d4[8]; } GUID_;

#define S_OK            0
#define S_FALSE         1
#define E_NOINTERFACE   ((HRESULT)0x80004002)
#define E_NOTIMPL       ((HRESULT)0x80004001)
#define E_POINTER       ((HRESULT)0x80004003)
#define E_OUTOFMEMORY   ((HRESULT)0x8007000E)
#define E_UNEXPECTED    ((HRESULT)0x8000FFFF)
#define E_INVALIDARG_   ((HRESULT)0x80070057)
#define HR_CANCELLED    ((HRESULT)0x800704C7)   /* HRESULT_FROM_WIN32(ERROR_CANCELLED) */
#define SIGDN_FILESYSPATH 0x80058000u
#define FOS_PICKFOLDERS 0x20u

typedef struct
{
    DWORD lStructSize;
    HANDLE hwndOwner;
    HANDLE hInstance;
    const WCHAR *lpstrFilter;
    WCHAR *lpstrCustomFilter;
    DWORD nMaxCustFilter;
    DWORD nFilterIndex;
    WCHAR *lpstrFile;
    DWORD nMaxFile;
    WCHAR *lpstrFileTitle;
    DWORD nMaxFileTitle;
    const WCHAR *lpstrInitialDir;
    const WCHAR *lpstrTitle;
    DWORD Flags;
    WORD nFileOffset;
    WORD nFileExtension;
    const WCHAR *lpstrDefExt;
    DWORD lCustData;
    PVOID lpfnHook;
    const WCHAR *lpTemplateName;
} OPENFILENAMEW_;

typedef struct { HANDLE hwnd; DWORD message; DWORD wParam; DWORD lParam; DWORD time; long pt_x, pt_y; } MSG_;

__declspec(dllimport) HANDLE WINAPI GetModuleHandleA(const char *);
__declspec(dllimport) HANDLE WINAPI LoadLibraryA(const char *);
__declspec(dllimport) PVOID  WINAPI GetProcAddress(HANDLE, const char *);
__declspec(dllimport) BOOL   WINAPI VirtualProtect(PVOID, DWORD, DWORD, DWORD *);
__declspec(dllimport) int    WINAPI WideCharToMultiByte(DWORD, DWORD, const WCHAR *, int, char *, int, const char *, BOOL *);
__declspec(dllimport) BOOL   WINAPI EnableWindow(HANDLE, BOOL);
__declspec(dllimport) BOOL   WINAPI IsWindow(HANDLE);
__declspec(dllimport) HANDLE WINAPI GetActiveWindow(void);
__declspec(dllimport) BOOL   WINAPI SetForegroundWindow(HANDLE);
__declspec(dllimport) DWORD  WINAPI MsgWaitForMultipleObjects(DWORD, const HANDLE *, BOOL, DWORD, DWORD);
__declspec(dllimport) BOOL   WINAPI PeekMessageW(MSG_ *, HANDLE, DWORD, DWORD, DWORD);
__declspec(dllimport) BOOL   WINAPI TranslateMessage(const MSG_ *);
__declspec(dllimport) DWORD  WINAPI DispatchMessageW(const MSG_ *);
__declspec(dllimport) void   WINAPI PostQuitMessage(int);

typedef BOOL    (WINAPI *GETFILENAME)(OPENFILENAMEW_ *);
typedef HRESULT (WINAPI *COCREATEINSTANCE)(const GUID_ *, PVOID, DWORD, const GUID_ *, PVOID *);
typedef PVOID   (WINAPI *COTASKMEMALLOC)(DWORD);
typedef void    (WINAPI *COTASKMEMFREE)(PVOID);
typedef char   *(__cdecl *WINE_GET_UNIX)(const WCHAR *);   /* kernel32!wine_get_unix_file_name */
typedef WCHAR  *(__cdecl *WINE_GET_DOS)(const char *);     /* kernel32!wine_get_dos_file_name */

static GETFILENAME orig_open, orig_save;
static COCREATEINSTANCE orig_cocreate;
static COTASKMEMALLOC co_alloc;
static COTASKMEMFREE co_free;
static WINE_GET_UNIX wine_get_unix;
static WINE_GET_DOS wine_get_dos;

static const GUID_ CLSID_FileOpenDialog_ = { 0xdc1c5a9c, 0xe88a, 0x4dde, { 0xa5, 0xa1, 0x60, 0xf8, 0x2a, 0x20, 0xae, 0xf7 } };
static const GUID_ CLSID_FileSaveDialog_ = { 0xc0b4e2f3, 0xba21, 0x4773, { 0x8d, 0xba, 0x33, 0x5e, 0xc9, 0x46, 0xeb, 0x8b } };
static const GUID_ IID_IUnknown_        = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID_ IID_IModalWindow_    = { 0xb4db1657, 0x70d7, 0x485e, { 0x8e, 0x3e, 0x6f, 0xcb, 0x5a, 0x5c, 0x18, 0x02 } };
static const GUID_ IID_IFileDialog_     = { 0x42f85136, 0xdb7e, 0x439c, { 0x85, 0xf1, 0xe4, 0x07, 0x5d, 0x13, 0x5f, 0xc8 } };
static const GUID_ IID_IFileOpenDialog_ = { 0xd57c7288, 0xd4ad, 0x4768, { 0xbe, 0x02, 0x9d, 0x96, 0x95, 0x32, 0xd9, 0x60 } };
static const GUID_ IID_IFileSaveDialog_ = { 0x84bccd23, 0x5fde, 0x4cdb, { 0xae, 0xa4, 0xaf, 0x64, 0xb8, 0x3d, 0x78, 0xab } };
static const GUID_ IID_IShellItem_      = { 0x43826d1e, 0xe718, 0x42ee, { 0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe } };
static const GUID_ IID_IShellItemArray_ = { 0xb63ea76d, 0x1f85, 0x456f, { 0xa1, 0x9c, 0x48, 0x15, 0x9e, 0xfa, 0x85, 0x8b } };

static int guid_eq(const GUID_ *a, const GUID_ *b)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    int i;
    for (i = 0; i < 16; i++) if (x[i] != y[i]) return 0;
    return 1;
}

static int wlen(const WCHAR *s) { int n = 0; if (s) while (s[n]) n++; return n; }

static WCHAR *wdup(const WCHAR *s, int n)   /* n < 0: up to NUL */
{
    WCHAR *d;
    if (!s) return 0;
    if (n < 0) n = wlen(s);
    d = mem_alloc((n + 1) * sizeof(WCHAR));
    mem_cpy(d, s, n * sizeof(WCHAR));
    d[n] = 0;
    return d;
}

/* ---------------------------------------------------------------- dialog parameters (common to both APIs) */

#define MAX_FILTERS 32
struct dlg_params
{
    int save, pick_folders;
    WCHAR *title, *dir, *name, *def_ext;      /* dir: Windows path of the initial folder */
    WCHAR *filter_desc[MAX_FILTERS], *filter_spec[MAX_FILTERS];
    int nfilters;
    DWORD filter_index;                       /* 1-based */
};

static void params_free(struct dlg_params *p)
{
    int i;
    mem_free(p->title); mem_free(p->dir); mem_free(p->name); mem_free(p->def_ext);
    for (i = 0; i < p->nfilters; i++) { mem_free(p->filter_desc[i]); mem_free(p->filter_spec[i]); }
    mem_set(p, 0, sizeof(*p));
}

static void params_add_filter(struct dlg_params *p, const WCHAR *desc, const WCHAR *spec)
{
    if (p->nfilters >= MAX_FILTERS) return;
    p->filter_desc[p->nfilters] = wdup(desc, -1);
    p->filter_spec[p->nfilters] = wdup(spec, -1);
    p->nfilters++;
}

/* ---------------------------------------------------------------- tiny JSON writer */

struct jbuf { char *p; DWORD len, cap; };

static void jraw(struct jbuf *b, const char *s, DWORD n)
{
    if (b->len + n + 1 > b->cap)
    {
        DWORD cap = (b->cap + n) * 2 + 256;
        char *np = mem_alloc(cap);
        mem_cpy(np, b->p, b->len);
        mem_free(b->p);
        b->p = np; b->cap = cap;
    }
    mem_cpy(b->p + b->len, s, n);
    b->len += n;
}
static void jlit(struct jbuf *b, const char *s) { jraw(b, s, (DWORD)str_len(s)); }

static void jstr_utf8(struct jbuf *b, const char *s, int n)
{
    int i;
    jlit(b, "\"");
    for (i = 0; s && i < n; i++)
    {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { char e[2] = { '\\', (char)c }; jraw(b, e, 2); }
        else if (c < 0x20) { char e[7] = { '\\', 'u', '0', '0', "0123456789abcdef"[c >> 4], "0123456789abcdef"[c & 15], 0 }; jraw(b, e, 6); }
        else jraw(b, (const char *)&c, 1);
    }
    jlit(b, "\"");
}

static void jstr_w(struct jbuf *b, const WCHAR *w)
{
    char *tmp;
    int len;
    if (!w || !*w) { jlit(b, "\"\""); return; }
    len = WideCharToMultiByte(65001, 0, w, -1, 0, 0, 0, 0);
    if (len <= 0) { jlit(b, "\"\""); return; }
    tmp = mem_alloc(len);
    len = WideCharToMultiByte(65001, 0, w, -1, tmp, len, 0, 0);
    jstr_utf8(b, tmp, len > 0 ? len - 1 : 0);
    mem_free(tmp);
}

static void jnum(struct jbuf *b, DWORD v)
{
    char tmp[12];
    DWORD a[1];
    a[0] = v;
    fmt(tmp, sizeof(tmp), "%u", a);
    jlit(b, tmp);
}

/* Windows path -> unix path as a JSON string ("" when it cannot be converted) */
static void jpath(struct jbuf *b, const WCHAR *w)
{
    char *u;
    if (!w || !*w || !wine_get_unix || !(u = wine_get_unix(w))) { jlit(b, "\"\""); return; }
    jstr_utf8(b, u, str_len(u));
    HeapFree(GetProcessHeap(), 0, u);
}

/* ---------------------------------------------------------------- talking to the launcher */

static int launcher_reachable(void)
{
    struct sockaddr_in_ addr;
    BYTE wsa[512];
    SOCKET s;
    int ok;
    WSAStartup(0x0202, wsa);
    s = socket(2, 1, 6);
    if (s == INVALID_SOCKET) return 0;
    mem_set(&addr, 0, sizeof(addr));
    addr.sin_family = 2;
    addr.sin_port = (unsigned short)((DIALOG_PORT >> 8) | ((DIALOG_PORT & 0xff) << 8));
    addr.sin_addr = 0x0100007f;
    ok = !connect(s, &addr, sizeof(addr));
    if (ok) { DWORD zero = 0; sock_write(s, &zero, 4); }   /* empty request: launcher just closes */
    closesocket(s);
    return ok;
}

struct dialog_call
{
    char *request; DWORD request_len;
    DWORD status, filter_index;
    char *path; DWORD path_len;
    int ok;   /* launcher reachable and answered */
    HANDLE done;
};

static DWORD WINAPI dialog_worker(PVOID arg)
{
    struct dialog_call *c = arg;
    struct sockaddr_in_ addr;
    SOCKET s;
    DWORD hdr[3];
    BYTE wsa[512];

    WSAStartup(0x0202, wsa);
    s = socket(2, 1, 6);
    mem_set(&addr, 0, sizeof(addr));
    addr.sin_family = 2;
    addr.sin_port = (unsigned short)((DIALOG_PORT >> 8) | ((DIALOG_PORT & 0xff) << 8));
    addr.sin_addr = 0x0100007f;
    if (s != INVALID_SOCKET && !connect(s, &addr, sizeof(addr)) &&
        !sock_write(s, &c->request_len, 4) && !sock_write(s, c->request, c->request_len) &&
        !sock_read(s, hdr, 12) && hdr[2] < 65536)
    {
        c->status = hdr[0];
        c->filter_index = hdr[1];
        c->path_len = hdr[2];
        c->path = mem_alloc(hdr[2] + 1);
        c->ok = !sock_read(s, c->path, hdr[2]);
        c->path[c->path_len] = 0;
    }
    if (s != INVALID_SOCKET) closesocket(s);
    SetEvent(c->done);
    return 0;
}

/* runs the request on a worker thread while keeping the app's message loop alive */
static int call_launcher(struct dialog_call *c, HANDLE owner)
{
    HANDLE th;
    int quit = 0;

    c->done = CreateEventA(0, 1, 0, 0);
    th = CreateThread(0, 0, dialog_worker, c, 0, 0);
    if (owner) EnableWindow(owner, 0);
    for (;;)
    {
        MSG_ msg;
        DWORD r = MsgWaitForMultipleObjects(1, &c->done, 0, INFINITE, 0x04FF /* QS_ALLINPUT */);
        if (r == WAIT_OBJECT_0) break;
        while (PeekMessageW(&msg, 0, 0, 0, 1 /* PM_REMOVE */))
        {
            if (msg.message == 0x0012 /* WM_QUIT */) { quit = 1; continue; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (owner) { EnableWindow(owner, 1); SetForegroundWindow(owner); }
    if (quit) PostQuitMessage(0);
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
    CloseHandle(c->done);
    return c->ok;
}

/* Shows the native panel. Returns 1 = chosen (*out = Windows path, heap; *index = filter),
 * 0 = cancelled, -1 = launcher not reachable. */
static int run_native(const struct dlg_params *p, HANDLE owner, WCHAR **out, DWORD *index)
{
    struct jbuf b = { 0, 0, 0 };
    struct dialog_call c;
    int i;

    *out = 0;
    mem_set(&c, 0, sizeof(c));
    jlit(&b, "{\"kind\":");
    jlit(&b, p->save ? "\"save\"" : "\"open\"");
    jlit(&b, ",\"pickFolders\":");
    jlit(&b, p->pick_folders ? "true" : "false");
    jlit(&b, ",\"title\":");      jstr_w(&b, p->title);
    jlit(&b, ",\"name\":");       jstr_w(&b, p->name);
    jlit(&b, ",\"dir\":");        jpath(&b, p->dir);
    jlit(&b, ",\"defExt\":");     jstr_w(&b, p->def_ext);
    jlit(&b, ",\"filterIndex\":"); jnum(&b, p->filter_index);
    jlit(&b, ",\"filters\":[");
    for (i = 0; i < p->nfilters; i++)
    {
        if (i) jlit(&b, ",");
        jlit(&b, "[");
        jstr_w(&b, p->filter_desc[i]);
        jlit(&b, ",");
        jstr_w(&b, p->filter_spec[i]);
        jlit(&b, "]");
    }
    jlit(&b, "]}");

    c.request = b.p;
    c.request_len = b.len;
    if (owner && !IsWindow(owner)) owner = 0;
    if (!owner) owner = GetActiveWindow();
    LOG1("%s dialog -> launcher", p->save ? "save" : p->pick_folders ? "folder" : "open");
    i = call_launcher(&c, owner);
    mem_free(b.p);
    if (!i) { LOG0("launcher did not answer"); return -1; }
    if (c.status != 1 || !c.path_len) { LOG0("dialog cancelled"); mem_free(c.path); return 0; }
    LOG1("dialog chose %s", c.path);
    *out = wine_get_dos ? wine_get_dos(c.path) : 0;
    *index = c.filter_index;
    mem_free(c.path);
    if (!*out) { LOG0("cannot convert the chosen path"); return 0; }
    return 1;
}

/* ---------------------------------------------------------------- classic GetOpen/SaveFileNameW */

static BOOL classic_dialog(OPENFILENAMEW_ *ofn, int save)
{
    struct dlg_params p;
    const WCHAR *f;
    WCHAR *dos;
    DWORD index = 0;
    int n, i, slash = -1, r;
    BOOL result = 0;

    mem_set(&p, 0, sizeof(p));
    p.save = save;
    p.title = wdup(ofn->lpstrTitle, -1);
    p.def_ext = wdup(ofn->lpstrDefExt, -1);
    p.filter_index = ofn->nFilterIndex;
    n = ofn->lpstrFile ? wlen(ofn->lpstrFile) : 0;
    for (i = 0; i < n; i++) if (ofn->lpstrFile[i] == '\\' || ofn->lpstrFile[i] == '/') slash = i;
    if (n) p.name = wdup(ofn->lpstrFile + slash + 1, n - slash - 1);
    if (slash > 0) p.dir = wdup(ofn->lpstrFile, slash == 2 && ofn->lpstrFile[1] == ':' ? 3 : slash);
    else p.dir = wdup(ofn->lpstrInitialDir, -1);
    for (f = ofn->lpstrFilter; f && *f; )
    {
        const WCHAR *pat = f + wlen(f) + 1;
        if (!*pat) break;
        params_add_filter(&p, f, pat);
        f = pat + wlen(pat) + 1;
    }

    r = run_native(&p, ofn->hwndOwner, &dos, &index);
    params_free(&p);
    if (r < 0) return save ? orig_save(ofn) : orig_open(ofn);
    if (r == 0) return 0;

    n = wlen(dos);
    if (ofn->lpstrFile && (DWORD)n + 2 <= ofn->nMaxFile)
    {
        int last_slash = -1, dot = -1;
        mem_cpy(ofn->lpstrFile, dos, (n + 1) * sizeof(WCHAR));
        ofn->lpstrFile[n + 1] = 0;
        for (i = 0; i < n; i++)
        {
            if (dos[i] == '\\') { last_slash = i; dot = -1; }
            else if (dos[i] == '.') dot = i;
        }
        ofn->nFileOffset = (WORD)(last_slash + 1);
        ofn->nFileExtension = (WORD)(dot > last_slash ? dot + 1 : 0);
        if (ofn->lpstrFileTitle && ofn->nMaxFileTitle)
        {
            int tl = n - (last_slash + 1);
            if ((DWORD)tl >= ofn->nMaxFileTitle) tl = (int)ofn->nMaxFileTitle - 1;
            mem_cpy(ofn->lpstrFileTitle, dos + last_slash + 1, tl * sizeof(WCHAR));
            ofn->lpstrFileTitle[tl] = 0;
        }
        if (index) ofn->nFilterIndex = index;
        ofn->Flags &= ~0x0001u;   /* OFN_READONLY */
        result = 1;
    }
    else LOG2("path does not fit the app's buffer (%u > %u)", n + 2, ofn->nMaxFile);
    HeapFree(GetProcessHeap(), 0, dos);
    return result;
}

static BOOL WINAPI my_GetOpenFileNameW(OPENFILENAMEW_ *ofn) { return classic_dialog(ofn, 0); }
static BOOL WINAPI my_GetSaveFileNameW(OPENFILENAMEW_ *ofn) { return classic_dialog(ofn, 1); }

/* ---------------------------------------------------------------- Vista-style IFileOpenDialog / IFileSaveDialog */

typedef struct { const WCHAR *pszName; const WCHAR *pszSpec; } COMDLG_FILTERSPEC_;

struct file_dialog;
typedef struct { PVOID fn[32]; } VTBL32;

#define MAX_SINKS 8
struct file_dialog
{
    const VTBL32 *vtbl;
    volatile long ref;
    struct dlg_params p;
    DWORD options;
    WCHAR *default_dir;
    WCHAR *result;                 /* Windows path chosen by the user */
    PVOID sinks[MAX_SINKS];        /* IFileDialogEvents* */
};

/* calls a COM method by vtable index */
#define VCALL(obj, idx, type) ((type)((*(PVOID **)(obj))[idx]))

/* IShellItem -> heap copy of its file system path */
static WCHAR *item_path(PVOID item)
{
    WCHAR *name = 0, *copy;
    typedef HRESULT (WINAPI *GETNAME)(PVOID, DWORD, WCHAR **);
    if (!item || VCALL(item, 5, GETNAME)(item, SIGDN_FILESYSPATH, &name) || !name) return 0;
    copy = wdup(name, -1);
    co_free(name);
    return copy;
}

/* Our own IShellItem / IShellItemArray: they only carry a path. Wine's SHCreateItemFromParsingName fails for a
 * file that does not exist yet, which is exactly what a save dialog returns. */
struct path_item  { const VTBL32 *vtbl; volatile long ref; WCHAR *path; };
struct item_array { const VTBL32 *vtbl; volatile long ref; PVOID item; };

static HRESULT WINAPI pi_QueryInterface(struct path_item *it, const GUID_ *iid, PVOID *out)
{
    if (!out) return E_POINTER;
    if (guid_eq(iid, &IID_IUnknown_) || guid_eq(iid, &IID_IShellItem_))
    {
        *out = it;
        __sync_add_and_fetch(&it->ref, 1);
        return S_OK;
    }
    *out = 0;
    return E_NOINTERFACE;
}
static DWORD WINAPI pi_AddRef(struct path_item *it) { return (DWORD)__sync_add_and_fetch(&it->ref, 1); }
static DWORD WINAPI pi_Release(struct path_item *it)
{
    long r = __sync_sub_and_fetch(&it->ref, 1);
    if (!r) { mem_free(it->path); mem_free(it); }
    return (DWORD)r;
}
static HRESULT WINAPI pi_BindToHandler(struct path_item *it, PVOID bc, const GUID_ *h, const GUID_ *iid, PVOID *out)
{
    if (out) *out = 0;
    return E_NOTIMPL;
}
static HRESULT make_item(const WCHAR *path, PVOID *out);
static HRESULT WINAPI pi_GetParent(struct path_item *it, PVOID *out)
{
    int i, slash = -1;
    WCHAR *dir;
    HRESULT hr;
    for (i = 0; it->path[i]; i++) if (it->path[i] == '\\') slash = i;
    if (slash <= 0) { if (out) *out = 0; return E_UNEXPECTED; }
    dir = wdup(it->path, slash == 2 ? 3 : slash);
    hr = make_item(dir, out);
    mem_free(dir);
    return hr;
}
static HRESULT WINAPI pi_GetDisplayName(struct path_item *it, DWORD sigdn, WCHAR **out)
{
    const WCHAR *src = it->path;
    int i, n;
    if (!out) return E_POINTER;
    if (sigdn == 0 /* SIGDN_NORMALDISPLAY */ || sigdn == 0x80001001u /* SIGDN_PARENTRELATIVEPARSING */ ||
        sigdn == 0x80018001u /* SIGDN_PARENTRELATIVEEDITING */ || sigdn == 0x80031001u /* SIGDN_PARENTRELATIVEFORADDRESSBAR */ ||
        sigdn == 0x8007c001u /* SIGDN_PARENTRELATIVE */)
        for (i = 0; it->path[i]; i++) if (it->path[i] == '\\') src = it->path + i + 1;
    n = wlen(src);
    if (!(*out = co_alloc((n + 1) * sizeof(WCHAR)))) return E_OUTOFMEMORY;
    mem_cpy(*out, src, n * sizeof(WCHAR));
    (*out)[n] = 0;
    return S_OK;
}
static HRESULT WINAPI pi_GetAttributes(struct path_item *it, DWORD mask, DWORD *attr)
{
    if (!attr) return E_POINTER;
    *attr = mask & 0x40000000u;   /* SFGAO_FILESYSTEM */
    return *attr == mask ? S_OK : S_FALSE;
}
static HRESULT WINAPI pi_Compare(struct path_item *it, PVOID other, DWORD hint, int *order)
{
    WCHAR *op = item_path(other);
    int i, r = 1;
    if (op)
    {
        for (i = 0; it->path[i] && it->path[i] == op[i]; i++) ;
        r = it->path[i] != op[i];
        mem_free(op);
    }
    if (order) *order = r;
    return r ? S_FALSE : S_OK;
}
static const VTBL32 path_item_vtbl = { { (PVOID)pi_QueryInterface, (PVOID)pi_AddRef, (PVOID)pi_Release,
    (PVOID)pi_BindToHandler, (PVOID)pi_GetParent, (PVOID)pi_GetDisplayName, (PVOID)pi_GetAttributes, (PVOID)pi_Compare } };

static HRESULT make_item(const WCHAR *path, PVOID *out)
{
    struct path_item *it;
    if (!out) return E_POINTER;
    *out = 0;
    if (!path || !*path) return E_UNEXPECTED;
    it = mem_alloc(sizeof(*it));
    it->vtbl = &path_item_vtbl;
    it->ref = 1;
    it->path = wdup(path, -1);
    *out = it;
    return S_OK;
}

static HRESULT WINAPI ia_QueryInterface(struct item_array *a, const GUID_ *iid, PVOID *out)
{
    if (!out) return E_POINTER;
    if (guid_eq(iid, &IID_IUnknown_) || guid_eq(iid, &IID_IShellItemArray_))
    {
        *out = a;
        __sync_add_and_fetch(&a->ref, 1);
        return S_OK;
    }
    *out = 0;
    return E_NOINTERFACE;
}
static DWORD WINAPI ia_AddRef(struct item_array *a) { return (DWORD)__sync_add_and_fetch(&a->ref, 1); }
static DWORD WINAPI ia_Release(struct item_array *a)
{
    long r = __sync_sub_and_fetch(&a->ref, 1);
    if (!r) { pi_Release(a->item); mem_free(a); }
    return (DWORD)r;
}
static HRESULT WINAPI ia_NotImpl4(struct item_array *a, PVOID b, PVOID c, PVOID d, PVOID *out) { if (out) *out = 0; return E_NOTIMPL; }
static HRESULT WINAPI ia_NotImpl3(struct item_array *a, PVOID b, PVOID c, PVOID *out) { if (out) *out = 0; return E_NOTIMPL; }
static HRESULT WINAPI ia_GetAttributes(struct item_array *a, DWORD flags, DWORD mask, DWORD *attr)
{
    return pi_GetAttributes(a->item, mask, attr);
}
static HRESULT WINAPI ia_GetCount(struct item_array *a, DWORD *n) { if (!n) return E_POINTER; *n = 1; return S_OK; }
static HRESULT WINAPI ia_GetItemAt(struct item_array *a, DWORD i, PVOID *out)
{
    if (!out) return E_POINTER;
    if (i) { *out = 0; return E_INVALIDARG_; }
    pi_AddRef(a->item);
    *out = a->item;
    return S_OK;
}
static HRESULT WINAPI ia_EnumItems(struct item_array *a, PVOID *out) { if (out) *out = 0; return E_NOTIMPL; }
static const VTBL32 item_array_vtbl = { { (PVOID)ia_QueryInterface, (PVOID)ia_AddRef, (PVOID)ia_Release,
    (PVOID)ia_NotImpl4 /* BindToHandler */, (PVOID)ia_NotImpl3 /* GetPropertyStore */,
    (PVOID)ia_NotImpl3 /* GetPropertyDescriptionList */, (PVOID)ia_GetAttributes, (PVOID)ia_GetCount,
    (PVOID)ia_GetItemAt, (PVOID)ia_EnumItems } };

static HRESULT WINAPI fd_QueryInterface(struct file_dialog *d, const GUID_ *iid, PVOID *out)
{
    if (!out) return E_POINTER;
    if (guid_eq(iid, &IID_IUnknown_) || guid_eq(iid, &IID_IModalWindow_) || guid_eq(iid, &IID_IFileDialog_) ||
        (!d->p.save && guid_eq(iid, &IID_IFileOpenDialog_)) || (d->p.save && guid_eq(iid, &IID_IFileSaveDialog_)))
    {
        *out = d;
        __sync_add_and_fetch(&d->ref, 1);
        return S_OK;
    }
    *out = 0;
    return E_NOINTERFACE;
}

static DWORD WINAPI fd_AddRef(struct file_dialog *d) { return (DWORD)__sync_add_and_fetch(&d->ref, 1); }

static DWORD WINAPI fd_Release(struct file_dialog *d)
{
    long r = __sync_sub_and_fetch(&d->ref, 1);
    if (!r)
    {
        int i;
        typedef DWORD (WINAPI *REL)(PVOID);
        for (i = 0; i < MAX_SINKS; i++) if (d->sinks[i]) VCALL(d->sinks[i], 2, REL)(d->sinks[i]);
        params_free(&d->p);
        mem_free(d->default_dir);
        mem_free(d->result);
        mem_free(d);
    }
    return (DWORD)r;
}

static HRESULT WINAPI fd_Show(struct file_dialog *d, HANDLE owner)
{
    WCHAR *dos = 0;
    DWORD index = 0;
    int r, i;
    typedef HRESULT (WINAPI *ONFILEOK)(PVOID, PVOID);

    if (!d->p.dir && d->default_dir) d->p.dir = wdup(d->default_dir, -1);
    d->p.pick_folders = (d->options & FOS_PICKFOLDERS) != 0;
    r = run_native(&d->p, owner, &dos, &index);
    if (r < 0) return E_UNEXPECTED;
    if (r == 0) return HR_CANCELLED;

    mem_free(d->result);
    d->result = wdup(dos, -1);
    HeapFree(GetProcessHeap(), 0, dos);
    if (index) d->p.filter_index = index;

    /* let the app see the result through its IFileDialogEvents::OnFileOk, as Windows does */
    for (i = 0; i < MAX_SINKS; i++)
        if (d->sinks[i] && VCALL(d->sinks[i], 3, ONFILEOK)(d->sinks[i], d) == S_FALSE)
        {
            LOG0("app rejected the chosen file in OnFileOk");
            return HR_CANCELLED;
        }
    return S_OK;
}

static HRESULT WINAPI fd_SetFileTypes(struct file_dialog *d, DWORD n, const COMDLG_FILTERSPEC_ *spec)
{
    DWORD i;
    for (i = 0; i < (DWORD)d->p.nfilters; i++) { mem_free(d->p.filter_desc[i]); mem_free(d->p.filter_spec[i]); }
    d->p.nfilters = 0;
    for (i = 0; spec && i < n; i++) params_add_filter(&d->p, spec[i].pszName, spec[i].pszSpec);
    return S_OK;
}
static HRESULT WINAPI fd_SetFileTypeIndex(struct file_dialog *d, DWORD i) { d->p.filter_index = i; return S_OK; }
static HRESULT WINAPI fd_GetFileTypeIndex(struct file_dialog *d, DWORD *i)
{
    if (!i) return E_POINTER;
    *i = d->p.filter_index ? d->p.filter_index : 1;
    return S_OK;
}
static HRESULT WINAPI fd_Advise(struct file_dialog *d, PVOID sink, DWORD *cookie)
{
    int i;
    typedef DWORD (WINAPI *ADDREF)(PVOID);
    if (!sink || !cookie) return E_POINTER;
    for (i = 0; i < MAX_SINKS; i++)
        if (!d->sinks[i]) { d->sinks[i] = sink; VCALL(sink, 1, ADDREF)(sink); *cookie = i + 1; return S_OK; }
    return E_OUTOFMEMORY;
}
static HRESULT WINAPI fd_Unadvise(struct file_dialog *d, DWORD cookie)
{
    typedef DWORD (WINAPI *REL)(PVOID);
    if (cookie < 1 || cookie > MAX_SINKS || !d->sinks[cookie - 1]) return E_UNEXPECTED;
    VCALL(d->sinks[cookie - 1], 2, REL)(d->sinks[cookie - 1]);
    d->sinks[cookie - 1] = 0;
    return S_OK;
}
static HRESULT WINAPI fd_SetOptions(struct file_dialog *d, DWORD o) { d->options = o; return S_OK; }
static HRESULT WINAPI fd_GetOptions(struct file_dialog *d, DWORD *o) { if (!o) return E_POINTER; *o = d->options; return S_OK; }
static HRESULT WINAPI fd_SetDefaultFolder(struct file_dialog *d, PVOID item)
{
    mem_free(d->default_dir);
    d->default_dir = item_path(item);
    return S_OK;
}
static HRESULT WINAPI fd_SetFolder(struct file_dialog *d, PVOID item)
{
    mem_free(d->p.dir);
    d->p.dir = item_path(item);
    return S_OK;
}
static HRESULT WINAPI fd_GetFolder(struct file_dialog *d, PVOID *out)
{
    return make_item(d->p.dir ? d->p.dir : d->default_dir, out);
}
static HRESULT WINAPI fd_GetCurrentSelection(struct file_dialog *d, PVOID *out) { return make_item(d->result, out); }
static HRESULT WINAPI fd_SetFileName(struct file_dialog *d, const WCHAR *name)
{
    mem_free(d->p.name);
    d->p.name = wdup(name, -1);
    return S_OK;
}
static HRESULT WINAPI fd_GetFileName(struct file_dialog *d, WCHAR **out)
{
    const WCHAR *src = d->p.name;
    int i, n;
    if (!out) return E_POINTER;
    if (d->result)   /* file part of the result */
    {
        src = d->result;
        for (i = 0; d->result[i]; i++) if (d->result[i] == '\\') src = d->result + i + 1;
    }
    n = wlen(src);
    if (!(*out = co_alloc((n + 1) * sizeof(WCHAR)))) return E_OUTOFMEMORY;
    mem_cpy(*out, src ? src : (const WCHAR *)L"", n * sizeof(WCHAR));
    (*out)[n] = 0;
    return S_OK;
}
static HRESULT WINAPI fd_SetTitle(struct file_dialog *d, const WCHAR *t) { mem_free(d->p.title); d->p.title = wdup(t, -1); return S_OK; }
static HRESULT WINAPI fd_SetOkButtonLabel(struct file_dialog *d, const WCHAR *t) { return S_OK; }
static HRESULT WINAPI fd_SetFileNameLabel(struct file_dialog *d, const WCHAR *t) { return S_OK; }
static HRESULT WINAPI fd_GetResult(struct file_dialog *d, PVOID *out)
{
    if (!d->result) { if (out) *out = 0; return E_UNEXPECTED; }
    LOG0("app reads the dialog result");
    return make_item(d->result, out);
}
static HRESULT WINAPI fd_AddPlace(struct file_dialog *d, PVOID item, DWORD fdap) { return S_OK; }
static HRESULT WINAPI fd_SetDefaultExtension(struct file_dialog *d, const WCHAR *e) { mem_free(d->p.def_ext); d->p.def_ext = wdup(e, -1); return S_OK; }
static HRESULT WINAPI fd_Close(struct file_dialog *d, HRESULT hr) { return S_OK; }
static HRESULT WINAPI fd_SetClientGuid(struct file_dialog *d, const GUID_ *g) { return S_OK; }
static HRESULT WINAPI fd_ClearClientData(struct file_dialog *d) { return S_OK; }
static HRESULT WINAPI fd_SetFilter(struct file_dialog *d, PVOID filter) { return S_OK; }
/* IFileOpenDialog */
static HRESULT WINAPI fd_GetResults(struct file_dialog *d, PVOID *out)
{
    struct item_array *a;
    PVOID item = 0;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = 0;
    if ((hr = make_item(d->result, &item))) return hr;
    a = mem_alloc(sizeof(*a));
    a->vtbl = &item_array_vtbl;
    a->ref = 1;
    a->item = item;
    *out = a;
    return S_OK;
}
/* IFileSaveDialog */
static HRESULT WINAPI fd_SetSaveAsItem(struct file_dialog *d, PVOID item)
{
    WCHAR *path = item_path(item);
    int i, slash = -1;
    if (!path) return S_OK;
    for (i = 0; path[i]; i++) if (path[i] == '\\') slash = i;
    mem_free(d->p.name); mem_free(d->p.dir);
    d->p.name = wdup(path + slash + 1, -1);
    d->p.dir = slash > 0 ? wdup(path, slash) : 0;
    mem_free(path);
    return S_OK;
}
static HRESULT WINAPI fd_NotImpl2(struct file_dialog *d, PVOID a) { return E_NOTIMPL; }
static HRESULT WINAPI fd_NotImpl3(struct file_dialog *d, PVOID a, PVOID b) { return E_NOTIMPL; }
static HRESULT WINAPI fd_NotImpl5(struct file_dialog *d, PVOID a, PVOID b, PVOID c, PVOID e) { return E_NOTIMPL; }

#define FD_COMMON \
    (PVOID)fd_QueryInterface, (PVOID)fd_AddRef, (PVOID)fd_Release, (PVOID)fd_Show, \
    (PVOID)fd_SetFileTypes, (PVOID)fd_SetFileTypeIndex, (PVOID)fd_GetFileTypeIndex, (PVOID)fd_Advise, \
    (PVOID)fd_Unadvise, (PVOID)fd_SetOptions, (PVOID)fd_GetOptions, (PVOID)fd_SetDefaultFolder, \
    (PVOID)fd_SetFolder, (PVOID)fd_GetFolder, (PVOID)fd_GetCurrentSelection, (PVOID)fd_SetFileName, \
    (PVOID)fd_GetFileName, (PVOID)fd_SetTitle, (PVOID)fd_SetOkButtonLabel, (PVOID)fd_SetFileNameLabel, \
    (PVOID)fd_GetResult, (PVOID)fd_AddPlace, (PVOID)fd_SetDefaultExtension, (PVOID)fd_Close, \
    (PVOID)fd_SetClientGuid, (PVOID)fd_ClearClientData, (PVOID)fd_SetFilter

static const VTBL32 open_vtbl = { { FD_COMMON, (PVOID)fd_GetResults, (PVOID)fd_GetResults /* GetSelectedItems */ } };
static const VTBL32 save_vtbl = { { FD_COMMON, (PVOID)fd_SetSaveAsItem, (PVOID)fd_NotImpl2 /* SetProperties */,
                                    (PVOID)fd_NotImpl3 /* SetCollectedProperties */, (PVOID)fd_NotImpl2 /* GetProperties */,
                                    (PVOID)fd_NotImpl5 /* ApplyProperties */ } };

static HRESULT WINAPI my_CoCreateInstance(const GUID_ *clsid, PVOID outer, DWORD ctx, const GUID_ *iid, PVOID *out)
{
    int open = guid_eq(clsid, &CLSID_FileOpenDialog_), save = guid_eq(clsid, &CLSID_FileSaveDialog_);
    if ((open || save) && !outer && out && launcher_reachable())
    {
        struct file_dialog *d = mem_alloc(sizeof(*d));
        HRESULT hr;
        d->vtbl = save ? &save_vtbl : &open_vtbl;
        d->ref = 1;
        d->p.save = save;
        d->p.filter_index = 1;
        hr = fd_QueryInterface(d, iid, out);
        fd_Release(d);
        LOG2("CoCreateInstance(%s) -> native panel object, hr %x", save ? "FileSaveDialog" : "FileOpenDialog", hr);
        return hr;
    }
    return orig_cocreate(clsid, outer, ctx, iid, out);
}

/* ---------------------------------------------------------------- import redirection */

static DWORD patch_imports(BYTE *base, PVOID from, PVOID to)
{
    DWORD nt = *(DWORD *)(base + 0x3c), imp, n = 0, *slot;
    if (!from) return 0;
    imp = *(DWORD *)(base + nt + 24 + 96 + 8);   /* PE32 data directory 1: imports */
    for (; imp && *(DWORD *)(base + imp + 12); imp += 20)
        for (slot = (DWORD *)(base + *(DWORD *)(base + imp + 16)); *slot; slot++)
            if (*slot == (DWORD)from)
            {
                DWORD old;
                VirtualProtect(slot, 4, 0x04 /* PAGE_READWRITE */, &old);
                *slot = (DWORD)to;
                VirtualProtect(slot, 4, old, &old);
                n++;
            }
    return n;
}

static void redirect_file_dialogs(void)
{
    BYTE *base = GetModuleHandleA(0);
    HANDLE k32 = GetModuleHandleA("kernel32.dll"), comdlg = GetModuleHandleA("comdlg32.dll");
    HANDLE ole = GetModuleHandleA("ole32.dll");
    DWORD classic = 0, com = 0;

    wine_get_unix = (WINE_GET_UNIX)GetProcAddress(k32, "wine_get_unix_file_name");
    wine_get_dos = (WINE_GET_DOS)GetProcAddress(k32, "wine_get_dos_file_name");
    if (!base || !wine_get_unix || !wine_get_dos)
    {
        LOG0("file dialogs: not running under Wine, leaving them alone");
        return;
    }
    if (comdlg)
    {
        orig_open = (GETFILENAME)GetProcAddress(comdlg, "GetOpenFileNameW");
        orig_save = (GETFILENAME)GetProcAddress(comdlg, "GetSaveFileNameW");
        if (orig_open && orig_save)
            classic = patch_imports(base, orig_open, my_GetOpenFileNameW) + patch_imports(base, orig_save, my_GetSaveFileNameW);
    }
    if (ole)
    {
        orig_cocreate = (COCREATEINSTANCE)GetProcAddress(ole, "CoCreateInstance");
        co_alloc = (COTASKMEMALLOC)GetProcAddress(ole, "CoTaskMemAlloc");
        co_free = (COTASKMEMFREE)GetProcAddress(ole, "CoTaskMemFree");
        if (orig_cocreate && co_alloc && co_free)
            com = patch_imports(base, orig_cocreate, my_CoCreateInstance);
    }
    LOG2("file dialogs: %u classic + %u COM import(s) redirected to native macOS panels", classic, com);
}
