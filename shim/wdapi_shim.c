/*
 * wdapi1400_32.dll replacement for running SUCCESSOR under Wine on macOS.
 *
 * Implements the subset of the Jungo WinDriver 14 user-mode API that SUCCESSOR.exe imports
 * (by ordinal): Os* event/mutex helpers, WDU_Init, WDU_Transfer, WDU_Uninit.
 *
 * Stage 2: USB goes through successor-usbd, a native macOS helper listening on 127.0.0.1:47019
 * (see helper/successor-usbd.c for the protocol). When the helper reports the programmer, a
 * WDU_DEVICE is built from its real descriptors and the application's attach callback is called
 * from a separate thread, as WinDriver does. Every call is logged to wdapi_shim.log next to the exe.
 */

typedef unsigned char  BYTE;
typedef unsigned short WORD;
typedef unsigned long  DWORD;
typedef int            BOOL;
typedef void          *HANDLE;
typedef void          *PVOID;

#define WINAPI __stdcall
#define INFINITE 0xFFFFFFFFu
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT  0x102u

/* WinDriver status codes (windrvr.h) */
#define WD_STATUS_SUCCESS          0x00000000u
#define WD_INVALID_HANDLE          0x20000001u
#define WD_INSUFFICIENT_RESOURCES  0x20000005u
#define WD_SYSTEM_INTERNAL_ERROR   0x20000007u
#define WD_DEVICE_NOT_FOUND        0x2000000Fu
#define WD_TIME_OUT_EXPIRED        0x20000015u

#define HELPER_PORT 47019

/* ---- kernel32 / ws2_32 imports ---- */
__declspec(dllimport) HANDLE WINAPI CreateEventA(void *, BOOL, BOOL, const char *);
__declspec(dllimport) BOOL   WINAPI SetEvent(HANDLE);
__declspec(dllimport) DWORD  WINAPI WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) HANDLE WINAPI CreateMutexA(void *, BOOL, const char *);
__declspec(dllimport) BOOL   WINAPI ReleaseMutex(HANDLE);
__declspec(dllimport) BOOL   WINAPI CloseHandle(HANDLE);
__declspec(dllimport) HANDLE WINAPI CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL   WINAPI WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) DWORD  WINAPI GetModuleFileNameA(HANDLE, char *, DWORD);
__declspec(dllimport) void   WINAPI OutputDebugStringA(const char *);
__declspec(dllimport) DWORD  WINAPI GetCurrentThreadId(void);
__declspec(dllimport) DWORD  WINAPI GetTickCount(void);
__declspec(dllimport) HANDLE WINAPI CreateThread(void *, DWORD, DWORD (WINAPI *)(PVOID), PVOID, DWORD, DWORD *);
__declspec(dllimport) void   WINAPI Sleep(DWORD);
__declspec(dllimport) HANDLE WINAPI GetProcessHeap(void);
__declspec(dllimport) PVOID  WINAPI HeapAlloc(HANDLE, DWORD, DWORD);
__declspec(dllimport) BOOL   WINAPI HeapFree(HANDLE, DWORD, PVOID);

typedef unsigned int SOCKET;
#define INVALID_SOCKET ((SOCKET)~0u)
struct sockaddr_in_ { short sin_family; unsigned short sin_port; DWORD sin_addr; char zero[8]; };
__declspec(dllimport) int    WINAPI WSAStartup(WORD, void *);
__declspec(dllimport) SOCKET WINAPI socket(int, int, int);
__declspec(dllimport) int    WINAPI connect(SOCKET, const void *, int);
__declspec(dllimport) int    WINAPI send(SOCKET, const char *, int, int);
__declspec(dllimport) int    WINAPI recv(SOCKET, char *, int, int);
__declspec(dllimport) int    WINAPI closesocket(SOCKET);
__declspec(dllimport) int    WINAPI setsockopt(SOCKET, int, int, const char *, int);
__declspec(dllimport) int    WINAPI shutdown(SOCKET, int);

/* ---- WinDriver USB types (wdu_lib.h / windrvr.h), natural MSVC alignment ---- */
typedef struct
{
    WORD wVendorId;
    WORD wProductId;
    BYTE bDeviceClass;
    BYTE bDeviceSubClass;
    BYTE bInterfaceClass;
    BYTE bInterfaceSubClass;
    BYTE bInterfaceProtocol;
} WDU_MATCH_TABLE;

typedef struct
{
    BYTE bLength, bDescriptorType;
    WORD bcdUSB;
    BYTE bDeviceClass, bDeviceSubClass, bDeviceProtocol, bMaxPacketSize0;
    WORD idVendor, idProduct, bcdDevice;
    BYTE iManufacturer, iProduct, iSerialNumber, bNumConfigurations;
} WDU_DEVICE_DESCRIPTOR;

typedef struct
{
    BYTE bLength, bDescriptorType;
    WORD wTotalLength;
    BYTE bNumInterfaces, bConfigurationValue, iConfiguration, bmAttributes, MaxPower;
} WDU_CONFIGURATION_DESCRIPTOR;

typedef struct
{
    BYTE bLength, bDescriptorType, bInterfaceNumber, bAlternateSetting, bNumEndpoints;
    BYTE bInterfaceClass, bInterfaceSubClass, bInterfaceProtocol, iInterface;
} WDU_INTERFACE_DESCRIPTOR;

typedef struct
{
    BYTE bLength, bDescriptorType, bEndpointAddress, bmAttributes;
    WORD wMaxPacketSize;
    BYTE bInterval;
} WDU_ENDPOINT_DESCRIPTOR;

enum { PIPE_TYPE_CONTROL = 0, PIPE_TYPE_ISOCHRONOUS = 1, PIPE_TYPE_BULK = 2, PIPE_TYPE_INTERRUPT = 3 };
enum { WDU_DIR_IN = 1, WDU_DIR_OUT = 2, WDU_DIR_IN_OUT = 3 };

typedef struct
{
    DWORD dwNumber;             /* pipe number = endpoint address; 0 = default pipe */
    DWORD dwMaximumPacketSize;
    DWORD type;
    DWORD direction;
    DWORD dwInterval;
} WDU_PIPE_INFO;

typedef struct
{
    WDU_INTERFACE_DESCRIPTOR Descriptor;
    WDU_ENDPOINT_DESCRIPTOR *pEndpointDescriptors;
    WDU_PIPE_INFO *pPipes;
} WDU_ALTERNATE_SETTING;

typedef struct
{
    WDU_ALTERNATE_SETTING *pAlternateSettings;
    DWORD dwNumAltSettings;
    WDU_ALTERNATE_SETTING *pActiveAltSetting;
} WDU_INTERFACE;

typedef struct
{
    WDU_CONFIGURATION_DESCRIPTOR Descriptor;
    DWORD dwNumInterfaces;
    WDU_INTERFACE *pInterfaces;
} WDU_CONFIGURATION;

#define WD_USB_MAX_INTERFACES 30
typedef struct
{
    WDU_DEVICE_DESCRIPTOR Descriptor;
    WDU_PIPE_INFO Pipe0;
    WDU_CONFIGURATION *pConfigs;
    WDU_CONFIGURATION *pActiveConfig;
    WDU_INTERFACE *pActiveInterface[WD_USB_MAX_INTERFACES];
} WDU_DEVICE;

typedef BOOL (WINAPI *WDU_ATTACH_CALLBACK)(PVOID hDevice, WDU_DEVICE *pDeviceInfo, PVOID pUserData);
typedef void (WINAPI *WDU_DETACH_CALLBACK)(PVOID hDevice, PVOID pUserData);
typedef struct
{
    WDU_ATTACH_CALLBACK pfDeviceAttach;
    WDU_DETACH_CALLBACK pfDeviceDetach;
    PVOID pfPowerChange;
    PVOID pUserData;
} WDU_EVENT_TABLE;

/* ---------------------------------------------------------------- small utils */

static void mem_cpy(void *d, const void *s, DWORD n) { BYTE *a = d; const BYTE *b = s; while (n--) *a++ = *b++; }
static void mem_set(void *d, int v, DWORD n) { BYTE *a = d; while (n--) *a++ = (BYTE)v; }
static int  str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static PVOID mem_alloc(DWORD n) { return HeapAlloc(GetProcessHeap(), 8 /* HEAP_ZERO_MEMORY */, n ? n : 1); }
static void mem_free(PVOID p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

/* ---------------------------------------------------------------- logging */

static HANDLE log_file = (HANDLE)-1;
static HANDLE log_lock;

/* minimal formatter: %s %x %u %p */
static int fmt(char *out, int cap, const char *f, const DWORD *args)
{
    int o = 0;
    for (; *f && o < cap - 1; f++)
    {
        if (*f != '%') { out[o++] = *f; continue; }
        f++;
        if (*f == 's')
        {
            const char *s = (const char *)*args++;
            if (!s) s = "(null)";
            while (*s && o < cap - 1) out[o++] = *s++;
        }
        else if (*f == 'x' || *f == 'p')
        {
            DWORD v = *args++; int i;
            if (*f == 'p' && o < cap - 3) { out[o++] = '0'; out[o++] = 'x'; }
            for (i = 28; i >= 0 && o < cap - 1; i -= 4)
            {
                int d = (v >> i) & 15;
                if (*f == 'x' && i && !(v >> i)) continue;
                out[o++] = d < 10 ? '0' + d : 'a' + d - 10;
            }
        }
        else if (*f == 'u')
        {
            char tmp[12]; int t = 0; DWORD v = *args++;
            do { tmp[t++] = '0' + v % 10; v /= 10; } while (v);
            while (t && o < cap - 1) out[o++] = tmp[--t];
        }
        else out[o++] = *f;
    }
    out[o] = 0;
    return o;
}

static void slog(const char *f, const DWORD *args)
{
    char buf[512], line[600];
    DWORD hdr[2], n;
    int len, i = 0;

    fmt(buf, sizeof(buf), f, args);
    hdr[0] = GetTickCount();
    hdr[1] = GetCurrentThreadId();
    len = fmt(line, sizeof(line) - 2, "[%u t%x] ", hdr);
    while (buf[i] && len < (int)sizeof(line) - 2) line[len++] = buf[i++];
    line[len++] = '\n';
    line[len] = 0;

    OutputDebugStringA(line);
    if (log_file != (HANDLE)-1)
    {
        if (log_lock) WaitForSingleObject(log_lock, INFINITE);
        WriteFile(log_file, line, len, &n, 0);
        if (log_lock) ReleaseMutex(log_lock);
    }
}
#define LOG0(f)              slog(f, 0)
#define LOG1(f,a)            do { DWORD _a[1] = {(DWORD)(a)}; slog(f, _a); } while (0)
#define LOG2(f,a,b)          do { DWORD _a[2] = {(DWORD)(a),(DWORD)(b)}; slog(f, _a); } while (0)
#define LOG3(f,a,b,c)        do { DWORD _a[3] = {(DWORD)(a),(DWORD)(b),(DWORD)(c)}; slog(f, _a); } while (0)
#define LOG4(f,a,b,c,d)      do { DWORD _a[4] = {(DWORD)(a),(DWORD)(b),(DWORD)(c),(DWORD)(d)}; slog(f, _a); } while (0)
#define LOG6(f,a,b,c,d,e,g)  do { DWORD _a[6] = {(DWORD)(a),(DWORD)(b),(DWORD)(c),(DWORD)(d),(DWORD)(e),(DWORD)(g)}; slog(f, _a); } while (0)

static void open_log(void)
{
    char path[520];
    const char *name = "wdapi_shim.log";
    int i = (int)GetModuleFileNameA(0, path, 500), j = 0;   /* path of the exe */
    while (i > 0 && path[i - 1] != '\\' && path[i - 1] != '/') i--;
    while (name[j]) path[i++] = name[j++];
    path[i] = 0;
    /* FILE_APPEND_DATA, share read/write, OPEN_ALWAYS */
    log_file = CreateFileA(path, 0x0004u, 3, 0, 4, 0x80, 0);
    log_lock = CreateMutexA(0, 0, 0);
}

/* ---------------------------------------------------------------- Os* helpers */
/* Same semantics as Jungo's: auto-reset events, timeouts in seconds (-1 = infinite). */

DWORD WINAPI OsEventCreate(HANDLE *phOsEvent)
{
    HANDLE h = CreateEventA(0, 0, 0, 0);
    *phOsEvent = h;
    return h ? WD_STATUS_SUCCESS : WD_INSUFFICIENT_RESOURCES;
}

void WINAPI OsEventClose(HANDLE hOsEvent)
{
    if (hOsEvent) CloseHandle(hOsEvent);
}

DWORD WINAPI OsEventWait(HANDLE hOsEvent, DWORD dwSecTimeout)
{
    DWORD ms = dwSecTimeout == INFINITE ? INFINITE : dwSecTimeout * 1000;
    DWORD r = WaitForSingleObject(hOsEvent, ms);
    if (r == WAIT_OBJECT_0) return WD_STATUS_SUCCESS;
    return r == WAIT_TIMEOUT ? WD_TIME_OUT_EXPIRED : WD_SYSTEM_INTERNAL_ERROR;
}

DWORD WINAPI OsEventSignal(HANDLE hOsEvent)
{
    return SetEvent(hOsEvent) ? WD_STATUS_SUCCESS : WD_SYSTEM_INTERNAL_ERROR;
}

DWORD WINAPI OsEventReset(HANDLE hOsEvent)
{
    DWORD r = OsEventWait(hOsEvent, 0);
    return r == WD_TIME_OUT_EXPIRED ? WD_STATUS_SUCCESS : r;
}

DWORD WINAPI OsMutexCreate(HANDLE *phOsMutex)
{
    HANDLE h = CreateMutexA(0, 0, 0);
    *phOsMutex = h;
    return h ? WD_STATUS_SUCCESS : WD_INSUFFICIENT_RESOURCES;
}

void WINAPI OsMutexClose(HANDLE hOsMutex)
{
    if (hOsMutex) CloseHandle(hOsMutex);
}

DWORD WINAPI OsMutexLock(HANDLE hOsMutex)
{
    WaitForSingleObject(hOsMutex, INFINITE);
    return WD_STATUS_SUCCESS;
}

DWORD WINAPI OsMutexUnlock(HANDLE hOsMutex)
{
    ReleaseMutex(hOsMutex);
    return WD_STATUS_SUCCESS;
}

/* ---------------------------------------------------------------- device objects */

#define MAX_IFS   8
#define MAX_ALTS  16
#define MAX_EPS   32

struct device
{
    DWORD magic;                 /* DEV_MAGIC while valid */
    DWORD dev_id;                /* helper's id for this attachment */
    volatile long gone;
    WDU_DEVICE info;
    WDU_CONFIGURATION cfg;
    WDU_INTERFACE ifs[MAX_IFS];
    WDU_ALTERNATE_SETTING alts[MAX_ALTS];
    WDU_ENDPOINT_DESCRIPTOR eps[MAX_EPS];
    WDU_PIPE_INFO pipes[MAX_EPS];
};
#define DEV_MAGIC 0x57445553u   /* 'WDUS' */

static struct device *build_device(DWORD dev_id, const BYTE *dd, DWORD dd_len, const BYTE *cd, DWORD cd_len)
{
    struct device *d = mem_alloc(sizeof(*d));
    DWORD off, nalts = 0, neps = 0, i;
    WDU_ALTERNATE_SETTING *cur_alt = 0;

    d->magic = DEV_MAGIC;
    d->dev_id = dev_id;
    mem_cpy(&d->info.Descriptor, dd, dd_len < 18 ? dd_len : 18);

    d->info.Pipe0.dwNumber = 0;
    d->info.Pipe0.dwMaximumPacketSize = d->info.Descriptor.bMaxPacketSize0;
    d->info.Pipe0.type = PIPE_TYPE_CONTROL;
    d->info.Pipe0.direction = WDU_DIR_IN_OUT;

    /* walk the raw configuration descriptor */
    for (off = 0; off + 2 <= cd_len && cd[off] >= 2 && off + cd[off] <= cd_len; off += cd[off])
    {
        const BYTE *p = cd + off;
        if (p[1] == 2 && p[0] >= 9)            /* CONFIGURATION */
        {
            d->cfg.Descriptor.bLength = p[0];
            d->cfg.Descriptor.bDescriptorType = p[1];
            d->cfg.Descriptor.wTotalLength = p[2] | p[3] << 8;
            d->cfg.Descriptor.bNumInterfaces = p[4];
            d->cfg.Descriptor.bConfigurationValue = p[5];
            d->cfg.Descriptor.iConfiguration = p[6];
            d->cfg.Descriptor.bmAttributes = p[7];
            d->cfg.Descriptor.MaxPower = p[8];
        }
        else if (p[1] == 4 && p[0] >= 9 && nalts < MAX_ALTS && p[2] < MAX_IFS)   /* INTERFACE */
        {
            WDU_INTERFACE *itf = &d->ifs[p[2]];
            cur_alt = &d->alts[nalts++];
            mem_cpy(&cur_alt->Descriptor, p, 9);
            cur_alt->pEndpointDescriptors = &d->eps[neps];
            cur_alt->pPipes = &d->pipes[neps];
            if (!itf->pAlternateSettings) itf->pAlternateSettings = cur_alt;
            itf->dwNumAltSettings++;
            if (p[3] == 0) itf->pActiveAltSetting = cur_alt;
            if (p[2] + 1 > d->cfg.dwNumInterfaces) d->cfg.dwNumInterfaces = p[2] + 1;
        }
        else if (p[1] == 5 && p[0] >= 7 && cur_alt && neps < MAX_EPS)   /* ENDPOINT */
        {
            WDU_ENDPOINT_DESCRIPTOR *e = &d->eps[neps];
            WDU_PIPE_INFO *pi = &d->pipes[neps];
            e->bLength = p[0];
            e->bDescriptorType = p[1];
            e->bEndpointAddress = p[2];
            e->bmAttributes = p[3];
            e->wMaxPacketSize = p[4] | p[5] << 8;
            e->bInterval = p[6];
            pi->dwNumber = p[2];
            pi->dwMaximumPacketSize = e->wMaxPacketSize & 0x7ff;
            pi->type = p[3] & 3;
            pi->direction = (p[2] & 0x80) ? WDU_DIR_IN : WDU_DIR_OUT;
            pi->dwInterval = p[6];
            neps++;
        }
    }
    d->cfg.pInterfaces = d->ifs;
    d->info.pConfigs = &d->cfg;
    d->info.pActiveConfig = &d->cfg;
    for (i = 0; i < d->cfg.dwNumInterfaces && i < WD_USB_MAX_INTERFACES; i++)
        d->info.pActiveInterface[i] = &d->ifs[i];

    LOG4("device %u: VID %x PID %x, %u interface(s)", dev_id, d->info.Descriptor.idVendor,
         d->info.Descriptor.idProduct, d->cfg.dwNumInterfaces);
    for (i = 0; i < nalts; i++)
    {
        DWORD e;
        LOG4("  if %u alt %u class %x, %u endpoint(s)", d->alts[i].Descriptor.bInterfaceNumber,
             d->alts[i].Descriptor.bAlternateSetting, d->alts[i].Descriptor.bInterfaceClass,
             d->alts[i].Descriptor.bNumEndpoints);
        for (e = 0; e < d->alts[i].Descriptor.bNumEndpoints; e++)
            LOG4("    pipe %x type %u dir %u mps %u", d->alts[i].pPipes[e].dwNumber, d->alts[i].pPipes[e].type,
                 d->alts[i].pPipes[e].direction, d->alts[i].pPipes[e].dwMaximumPacketSize);
    }
    return d;
}

/* ---------------------------------------------------------------- helper connection */

enum { MSG_ATTACH = 1, MSG_DETACH = 2, MSG_XFER_REQ = 3, MSG_XFER_RESP = 4 };

#define MAX_PENDING 64

/* Slot states. The caller's timeout (WAITING -> ABANDONED) and the helper thread's delivery
 * (WAITING -> FILLING) compete through compare-and-swap, so exactly one of them wins. */
enum
{
    SLOT_FREE = 0,
    SLOT_RESERVED,    /* the caller is filling in the request */
    SLOT_WAITING,     /* request sent, no answer yet */
    SLOT_FILLING,     /* the helper thread is writing the answer into the caller's buffer */
    SLOT_DONE,        /* answer complete, "done" is signalled; the caller frees the slot */
    SLOT_ABANDONED    /* the caller timed out; the helper thread frees the slot */
};

struct pending
{
    volatile long used;          /* SLOT_* */
    DWORD req_id;
    HANDLE done;
    BYTE *buf;
    DWORD buf_size;
    DWORD status;
    DWORD transferred;
};

static WDU_EVENT_TABLE events;
static volatile long running;
static volatile SOCKET sock = INVALID_SOCKET;
static HANDLE send_lock;
static struct pending pend[MAX_PENDING];
static volatile long next_req_id;
static struct device *volatile current;      /* currently attached device, if any */
static HANDLE last_event_thread;             /* serializes attach/detach callbacks */

static int sock_read(SOCKET s, void *buf, DWORD len)
{
    char *p = buf;
    while (len)
    {
        int n = recv(s, p, (int)len, 0);
        if (n <= 0) return -1;
        p += n; len -= (DWORD)n;
    }
    return 0;
}

static int sock_write(SOCKET s, const void *buf, DWORD len)
{
    const char *p = buf;
    while (len)
    {
        int n = send(s, p, (int)len, 0);
        if (n <= 0) return -1;
        p += n; len -= (DWORD)n;
    }
    return 0;
}

/* After WDU_Uninit the application frees what its callbacks use, so none may start then (as with WinDriver).
 * A callback counts itself in before it looks at "running"; WDU_Uninit clears "running" before it looks at the count. */
static volatile long callbacks_active;
static HANDLE helper_handle;

struct event_job { int attach; struct device *dev; HANDLE prev; };

static DWORD WINAPI event_thread(PVOID arg)
{
    struct event_job *job = arg;
    if (job->prev) { WaitForSingleObject(job->prev, INFINITE); CloseHandle(job->prev); }
    __sync_add_and_fetch(&callbacks_active, 1);
    if (!__sync_add_and_fetch(&running, 0))
        LOG1("device %u: driver closed, callback skipped", job->dev->dev_id);
    else if (job->attach)
    {
        BOOL ok = 1;
        LOG2("calling attach callback for device %u (handle %p)", job->dev->dev_id, job->dev);
        if (events.pfDeviceAttach) ok = events.pfDeviceAttach(job->dev, &job->dev->info, events.pUserData);
        LOG1("attach callback returned %u", ok);
    }
    else
    {
        LOG2("calling detach callback for device %u (handle %p)", job->dev->dev_id, job->dev);
        if (events.pfDeviceDetach) events.pfDeviceDetach(job->dev, events.pUserData);
        LOG0("detach callback returned");
        /* device objects are intentionally leaked: the app may still hold the pointer */
    }
    __sync_sub_and_fetch(&callbacks_active, 1);
    mem_free(job);
    return 0;
}

static void queue_event(int attach, struct device *dev)
{
    struct event_job *job = mem_alloc(sizeof(*job));
    HANDLE h;
    job->attach = attach;
    job->dev = dev;
    job->prev = last_event_thread;
    h = CreateThread(0, 0, event_thread, job, 0, 0);
    last_event_thread = h;
}

/* only called from the helper thread, so a slot in SLOT_FILLING here is one whose answer was cut short */
static void fail_all_pending(void)
{
    int i;
    for (i = 0; i < MAX_PENDING; i++)
        if (__sync_bool_compare_and_swap(&pend[i].used, SLOT_WAITING, SLOT_FILLING) || pend[i].used == SLOT_FILLING)
        {
            pend[i].status = WD_DEVICE_NOT_FOUND;
            pend[i].transferred = 0;
            pend[i].used = SLOT_DONE;
            SetEvent(pend[i].done);
        }
        else if (pend[i].used == SLOT_ABANDONED) pend[i].used = SLOT_FREE;
}

static void drop_current(const char *why)
{
    struct device *d = current;
    if (!d) return;
    current = 0;
    d->gone = 1;
    LOG2("device %u gone (%s)", d->dev_id, why);
    if (running) queue_event(0, d);
}

static int sock_skip(SOCKET s, DWORD len)
{
    BYTE scratch[256];
    while (len)
    {
        DWORD n = len > sizeof(scratch) ? sizeof(scratch) : len;
        if (sock_read(s, scratch, n)) return -1;
        len -= n;
    }
    return 0;
}

/* returns -1 if the connection is no longer usable; fail_all_pending() then completes a half-filled slot */
static int handle_response(SOCKET s, DWORD len)
{
    DWORD hdr[3], i, data_len, take;

    if (len < 12 || sock_read(s, hdr, 12)) return -1;
    data_len = len - 12;
    for (i = 0; i < MAX_PENDING; i++)
        if ((pend[i].used == SLOT_WAITING || pend[i].used == SLOT_ABANDONED) && pend[i].req_id == hdr[0]) break;
    if (i == MAX_PENDING)
    {
        LOG1("response for unknown request %u, discarding", hdr[0]);
        return sock_skip(s, data_len);
    }
    /* claim the slot before touching the caller's buffer: from here on the caller waits for us */
    if (!__sync_bool_compare_and_swap(&pend[i].used, SLOT_WAITING, SLOT_FILLING))
    {
        pend[i].used = SLOT_FREE;   /* abandoned: the buffer is the application's again */
        return sock_skip(s, data_len);
    }
    take = data_len < pend[i].buf_size ? data_len : pend[i].buf_size;
    if (take && sock_read(s, pend[i].buf, take)) return -1;
    if (sock_skip(s, data_len - take)) return -1;
    pend[i].status = hdr[1];
    pend[i].transferred = hdr[2] < take || !take ? hdr[2] : take;
    pend[i].used = SLOT_DONE;
    SetEvent(pend[i].done);
    return 0;
}

static DWORD WINAPI helper_thread(PVOID arg)
{
    int logged_wait = 0;
    BYTE wsa[512];
    WSAStartup(0x0202, wsa);

    while (running)
    {
        struct sockaddr_in_ addr;
        SOCKET s = socket(2 /* AF_INET */, 1 /* SOCK_STREAM */, 6 /* IPPROTO_TCP */);
        int one = 1;

        mem_set(&addr, 0, sizeof(addr));
        addr.sin_family = 2;
        addr.sin_port = (unsigned short)((HELPER_PORT >> 8) | ((HELPER_PORT & 0xff) << 8));
        addr.sin_addr = 0x0100007f;   /* 127.0.0.1 */
        if (s == INVALID_SOCKET || connect(s, &addr, sizeof(addr)))
        {
            if (s != INVALID_SOCKET) closesocket(s);
            if (!logged_wait) { LOG1("USB helper not reachable on 127.0.0.1:%u, retrying every second", HELPER_PORT); logged_wait = 1; }
            Sleep(1000);
            continue;
        }
        setsockopt(s, 6 /* IPPROTO_TCP */, 1 /* TCP_NODELAY */, (const char *)&one, sizeof(one));
        sock = s;
        logged_wait = 0;
        LOG0("connected to USB helper");

        for (;;)
        {
            DWORD hdr[2];
            if (sock_read(s, hdr, 8)) break;
            if (hdr[0] == MSG_ATTACH)
            {
                BYTE *p = mem_alloc(hdr[1]);
                DWORD id, dd_len, cd_len;
                if (sock_read(s, p, hdr[1])) { mem_free(p); break; }
                id = *(DWORD *)p;
                dd_len = p[4] | p[5] << 8;
                cd_len = p[6 + dd_len] | p[7 + dd_len] << 8;
                if (current) drop_current("replaced by new attach");
                current = build_device(id, p + 6, dd_len, p + 8 + dd_len, cd_len);
                mem_free(p);
                if (!current->cfg.dwNumInterfaces || !current->info.pActiveInterface[0] ||
                    !current->info.pActiveInterface[0]->pActiveAltSetting)
                {
                    LOG2("device %u has no usable interface (config descriptor %u bytes), not attaching", id, cd_len);
                    current = 0;
                }
                else queue_event(1, current);
            }
            else if (hdr[0] == MSG_DETACH)
            {
                DWORD id;
                if (hdr[1] != 4 || sock_read(s, &id, 4)) break;
                if (current && current->dev_id == id) { fail_all_pending(); drop_current("unplugged"); }
            }
            else if (hdr[0] == MSG_XFER_RESP) { if (handle_response(s, hdr[1])) break; }
            else { LOG2("unexpected message %u len %u", hdr[0], hdr[1]); break; }
        }

        if (running) LOG0("connection to USB helper lost");
        else LOG0("connection to USB helper closed");
        sock = INVALID_SOCKET;
        closesocket(s);
        fail_all_pending();
        drop_current(running ? "helper connection lost" : "driver closed");
        if (running) Sleep(500);
    }
    return 0;
}

/* ---------------------------------------------------------------- WDU_* */

static int driver_cookie;
static volatile long xfer_log_budget = 200;   /* log the first transfers in detail, then only errors */

DWORD WINAPI WDU_Init(PVOID *phDriver, WDU_MATCH_TABLE *pMatchTables, DWORD dwNumMatchTables,
                      WDU_EVENT_TABLE *pEventTable, const char *sLicense, DWORD dwOptions)
{
    DWORD i;
    int k;

    LOG4("WDU_Init: %u match table(s), event table %p, options %x, license string %u chars",
         dwNumMatchTables, pEventTable, dwOptions, sLicense ? str_len(sLicense) : 0);
    for (i = 0; pMatchTables && i < dwNumMatchTables; i++)
        LOG3("  match[%u]: VID %x PID %x", i, pMatchTables[i].wVendorId, pMatchTables[i].wProductId);
    if (pEventTable)
    {
        events = *pEventTable;
        LOG4("  events: attach %p detach %p power %p user %p", events.pfDeviceAttach, events.pfDeviceDetach,
             events.pfPowerChange, events.pUserData);
    }

    if (!send_lock) send_lock = CreateMutexA(0, 0, 0);
    for (k = 0; k < MAX_PENDING; k++)
        if (!pend[k].done) pend[k].done = CreateEventA(0, 0, 0, 0);
    if (!running)
    {
        /* opened again after WDU_Uninit: the previous thread notices that it has to stop within a second */
        if (helper_handle) { WaitForSingleObject(helper_handle, INFINITE); CloseHandle(helper_handle); }
        running = 1;
        helper_handle = CreateThread(0, 0, helper_thread, 0, 0, 0);
    }
    if (phDriver) *phDriver = &driver_cookie;
    LOG0("WDU_Init -> success");
    return WD_STATUS_SUCCESS;
}

DWORD WINAPI WDU_Transfer(PVOID hDevice, DWORD dwPipeNum, DWORD fRead, DWORD dwOptions,
                          PVOID pBuffer, DWORD dwBufferSize, DWORD *pdwBytesTransferred,
                          BYTE *pSetupPacket, DWORD dwTimeout)
{
    struct device *d = hDevice;
    struct pending *p = 0;
    DWORD i, req[11], msg_len, status, wait_ms;
    BYTE *msg;
    SOCKET s = sock;
    int verbose = xfer_log_budget > 0;

    if (pdwBytesTransferred) *pdwBytesTransferred = 0;
    if (!d || d->magic != DEV_MAGIC) { LOG1("WDU_Transfer: invalid handle %p", hDevice); return WD_INVALID_HANDLE; }
    if (d->gone || s == INVALID_SOCKET) return WD_DEVICE_NOT_FOUND;

    for (i = 0; i < MAX_PENDING; i++)
        if (__sync_bool_compare_and_swap(&pend[i].used, SLOT_FREE, SLOT_RESERVED)) { p = &pend[i]; break; }
    if (!p) { LOG0("WDU_Transfer: too many concurrent transfers"); return WD_INSUFFICIENT_RESOURCES; }

    p->req_id = (DWORD)__sync_add_and_fetch(&next_req_id, 1);
    p->buf = fRead ? pBuffer : 0;
    p->buf_size = fRead ? dwBufferSize : 0;
    p->status = WD_SYSTEM_INTERNAL_ERROR;
    p->transferred = 0;
    WaitForSingleObject(p->done, 0);   /* clear a stale signal */
    p->used = SLOT_WAITING;

    msg_len = 8 + 36 + (fRead ? 0 : dwBufferSize);
    msg = mem_alloc(msg_len);
    req[0] = MSG_XFER_REQ;
    req[1] = msg_len - 8;
    req[2] = p->req_id;
    req[3] = d->dev_id;
    req[4] = dwPipeNum;
    req[5] = fRead ? 1 : 0;
    req[6] = dwOptions;
    req[7] = dwBufferSize;
    req[8] = dwTimeout;
    mem_cpy(msg, req, 36);
    if (pSetupPacket) mem_cpy(msg + 36, pSetupPacket, 8);
    if (!fRead && dwBufferSize) mem_cpy(msg + 44, pBuffer, dwBufferSize);

    WaitForSingleObject(send_lock, INFINITE);
    if (sock_write(s, msg, msg_len) && __sync_bool_compare_and_swap(&p->used, SLOT_WAITING, SLOT_DONE))
    {
        p->status = WD_DEVICE_NOT_FOUND;
        SetEvent(p->done);
    }
    ReleaseMutex(send_lock);
    mem_free(msg);

    /* the helper enforces the USB timeout; this is only a safety net */
    wait_ms = dwTimeout ? dwTimeout + 5000 : INFINITE;
    if (WaitForSingleObject(p->done, wait_ms) != WAIT_OBJECT_0)
    {
        DWORD req_id = p->req_id;   /* once abandoned, the slot may be reused at any moment */
        if (__sync_bool_compare_and_swap(&p->used, SLOT_WAITING, SLOT_ABANDONED))
        {
            LOG2("WDU_Transfer #%u pipe %x: no answer from helper", req_id, dwPipeNum);
            return WD_TIME_OUT_EXPIRED;
        }
        /* the answer is being delivered right now: let it finish, pBuffer is in use until then */
        WaitForSingleObject(p->done, INFINITE);
    }
    status = p->status;
    if (pdwBytesTransferred) *pdwBytesTransferred = p->transferred;

    if (verbose || status)
    {
        if (verbose) __sync_sub_and_fetch(&xfer_log_budget, 1);
        LOG6("WDU_Transfer #%u pipe %x %s size %u -> status %x, %u bytes", p->req_id, dwPipeNum,
             fRead ? "IN " : "OUT", dwBufferSize, status, p->transferred);
    }
    p->used = SLOT_FREE;
    return status;
}

void WINAPI WDU_Uninit(PVOID hDriver)
{
    int i;
    LOG1("WDU_Uninit: %p", hDriver);
    __sync_lock_test_and_set(&running, 0);
    __sync_synchronize();
    if (sock != INVALID_SOCKET) shutdown(sock, 2);
    /* let a callback that is already running finish; not forever, as it may be waiting for this very thread */
    for (i = 0; i < 200 && __sync_add_and_fetch(&callbacks_active, 0); i++) Sleep(10);
    if (i == 200) LOG0("WDU_Uninit: a callback is still running");
    LOG0("WDU_Uninit done");
}

/* ---------------------------------------------------------------- native file dialogs */

#include "filedialogs.c"
#include "hidewindow.c"
#include "richedit.c"
#include "mackeys.c"
#include "dockicon.c"

/* ---------------------------------------------------------------- entry */

BOOL WINAPI DllMain(HANDLE inst, DWORD reason, PVOID reserved)
{
    if (reason == 1)   /* DLL_PROCESS_ATTACH */
    {
        open_log();
        LOG1("---- wdapi shim loaded (stage %u) ----", 3);
        round_dock_icon();     /* first: before anything loads the Mac driver */
        redirect_file_dialogs();
        keep_update_window_hidden();
        fix_richedit();
        catch_mac_keys();
    }
    return 1;
}
