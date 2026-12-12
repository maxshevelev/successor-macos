/*
 * Cmd+Q and Cmd+H (included from wdapi_shim.c).
 *
 * Wine's Mac menu has Quit on Cmd+Option+Q and no shortcut for Hide; Cmd itself arrives as Alt. SUCCESSOR uses neither
 * Alt+Q nor Alt+H, so they are caught where VCL takes its messages:
 *   Cmd+Q closes the main window, exactly like its red button.
 *   Cmd+H asks the launcher to hide the application, as Windows programs have no means for that.
 */

#define WM_CLOSE_       0x0010
#define WM_SYSKEYDOWN_  0x0104
#define VK_CONTROL_     0x11
#define VK_UNASSIGNED   0xE8

__declspec(dllimport) short WINAPI GetKeyState(int);
__declspec(dllimport) BOOL  WINAPI PostMessageW(HANDLE, DWORD, DWORD, long);
__declspec(dllimport) BOOL  WINAPI MessageBeep(DWORD);
__declspec(dllimport) DWORD WINAPI GetWindowThreadProcessId(HANDLE, DWORD *);
__declspec(dllimport) DWORD WINAPI GetCurrentProcessId(void);

typedef BOOL (WINAPI *PEEKMESSAGE)(MSG_ *, HANDLE, DWORD, DWORD, DWORD);
static PEEKMESSAGE orig_peek_w, orig_peek_a;

static DWORD WINAPI hide_worker(PVOID arg)
{
    static const char request[] = "{\"kind\":\"hide\"}";
    struct sockaddr_in_ addr;
    DWORD len = sizeof(request) - 1;
    BYTE wsa[512];
    SOCKET s;

    WSAStartup(0x0202, wsa);
    s = socket(2, 1, 6);
    if (s == INVALID_SOCKET) return 0;
    mem_set(&addr, 0, sizeof(addr));
    addr.sin_family = 2;
    addr.sin_port = (unsigned short)((DIALOG_PORT >> 8) | ((DIALOG_PORT & 0xff) << 8));
    addr.sin_addr = 0x0100007f;
    if (connect(s, &addr, sizeof(addr)) || sock_write(s, &len, 4) || sock_write(s, request, len))
        LOG0("Cmd+H: the launcher is not reachable");
    closesocket(s);
    return 0;
}

static void quit_like_red_button(void)
{
    HANDLE w = 0;
    DWORD pid = 0;
    while ((w = FindWindowExA(0, w, "TForm_Main", 0)))
    {
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId()) break;
    }
    /* disabled = a dialog is open; the red button does nothing then either */
    if (!w || !IsWindowEnabled(w)) { MessageBeep(0); return; }
    LOG0("Cmd+Q: closing the main window");
    PostMessageW(w, WM_CLOSE_, 0, 0);
}

static void mac_keys(MSG_ *msg)
{
    if (msg->message != WM_SYSKEYDOWN_ || (msg->wParam != 'Q' && msg->wParam != 'H')) return;
    if (!(msg->lParam & 0x20000000) /* Alt is down */ || GetKeyState(VK_CONTROL_) < 0) return;
    if (!(msg->lParam & 0x40000000) /* not a repeat */)
    {
        if (msg->wParam == 'Q') quit_like_red_button();
        else
        {
            HANDLE th = CreateThread(0, 0, hide_worker, 0, 0, 0);
            if (th) CloseHandle(th);
        }
    }
    /* Not dropped: without any key after Alt, releasing Alt would open the window menu. */
    msg->wParam = VK_UNASSIGNED;
}

static BOOL WINAPI my_PeekMessageW(MSG_ *msg, HANDLE hwnd, DWORD lo, DWORD hi, DWORD flags)
{
    BOOL got = orig_peek_w(msg, hwnd, lo, hi, flags);
    if (got && (flags & 1 /* PM_REMOVE */)) mac_keys(msg);
    return got;
}

static BOOL WINAPI my_PeekMessageA(MSG_ *msg, HANDLE hwnd, DWORD lo, DWORD hi, DWORD flags)
{
    BOOL got = orig_peek_a(msg, hwnd, lo, hi, flags);
    if (got && (flags & 1 /* PM_REMOVE */)) mac_keys(msg);
    return got;
}

static void catch_mac_keys(void)
{
    HANDLE exe = GetModuleHandleA(0), u32 = GetModuleHandleA("user32.dll");
    DWORD w, a;
    if (!exe || !u32) return;
    orig_peek_w = (PEEKMESSAGE)GetProcAddress(u32, "PeekMessageW");
    orig_peek_a = (PEEKMESSAGE)GetProcAddress(u32, "PeekMessageA");
    w = patch_imports(exe, orig_peek_w, my_PeekMessageW);
    a = patch_imports(exe, orig_peek_a, my_PeekMessageA);
    LOG2("Mac keys: %u PeekMessageW + %u PeekMessageA import(s) redirected", w, a);
}
