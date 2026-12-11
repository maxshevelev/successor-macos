/*
 * successor-usbd: native macOS USB helper for running SUCCESSOR under Wine.
 *
 * Owns the programmer (VID 2A2D / PID 2019) through libusb and serves the wdapi1400_32.dll shim
 * over a localhost TCP socket. Protocol (little-endian), every message = u32 type, u32 payload_len, payload:
 *
 *   helper -> shim  MSG_ATTACH    u32 dev_id, u16 dev_desc_len, dev_desc[], u16 cfg_len, cfg_desc[]
 *   helper -> shim  MSG_DETACH    u32 dev_id
 *   shim -> helper  MSG_XFER_REQ  u32 req_id, u32 dev_id, u32 pipe, u32 read, u32 options,
 *                                 u32 size, u32 timeout_ms, u8 setup[8], [size bytes of data if !read]
 *   helper -> shim  MSG_XFER_RESP u32 req_id, u32 wd_status, u32 transferred, [transferred bytes if read]
 *
 * Pipe numbers follow WinDriver: 0 = default control pipe (uses setup[]), otherwise the endpoint address.
 */
#include <libusb.h>
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define VID 0x2a2d
#define PID 0x2019
#define DEFAULT_PORT 47019

enum { MSG_ATTACH = 1, MSG_DETACH = 2, MSG_XFER_REQ = 3, MSG_XFER_RESP = 4 };

/* WinDriver status codes */
#define WD_STATUS_SUCCESS        0x00000000u
#define WD_SYSTEM_INTERNAL_ERROR 0x20000007u
#define WD_DEVICE_NOT_FOUND      0x2000000Fu
#define WD_TIME_OUT_EXPIRED      0x20000015u
#define WD_USBD_STATUS_STALL_PID 0xC0000004u

static libusb_context *ctx;
static pthread_rwlock_t dev_lock = PTHREAD_RWLOCK_INITIALIZER;   /* protects dev / dev_id */
static libusb_device_handle *dev;
static uint32_t dev_id;
static uint8_t dev_desc[18];
static uint8_t cfg_desc[1024];
static int cfg_len;

static pthread_mutex_t client_lock = PTHREAD_MUTEX_INITIALIZER;  /* serializes writes to the client */
static int client = -1;
static int verbose;

static void logmsg(const char *fmt, ...)
{
    char ts[32];
    struct timespec t;
    va_list ap;
    clock_gettime(CLOCK_REALTIME, &t);
    strftime(ts, sizeof(ts), "%H:%M:%S", localtime(&t.tv_sec));
    fprintf(stderr, "[%s.%03ld] ", ts, t.tv_nsec / 1000000);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static int write_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    while (len)
    {
        ssize_t n = send(fd, p, len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; len -= n;
    }
    return 0;
}

static int read_all(int fd, void *buf, size_t len)
{
    uint8_t *p = buf;
    while (len)
    {
        ssize_t n = recv(fd, p, len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; len -= n;
    }
    return 0;
}

/* send one message (header + up to two payload pieces) to the current client, if any */
static void send_msg(uint32_t type, const void *a, uint32_t alen, const void *b, uint32_t blen)
{
    uint32_t hdr[2] = { type, alen + blen };
    pthread_mutex_lock(&client_lock);
    if (client >= 0)
    {
        if (write_all(client, hdr, sizeof(hdr)) || (alen && write_all(client, a, alen)) ||
            (blen && write_all(client, b, blen)))
        {
            logmsg("client write failed, dropping client");
            shutdown(client, SHUT_RDWR);
        }
    }
    pthread_mutex_unlock(&client_lock);
}

/* caller holds dev_lock (read or write) */
static void send_attach_locked(void)
{
    uint8_t buf[4 + 2 + 18 + 2 + sizeof(cfg_desc)];
    uint32_t n = 0;
    uint16_t l;
    memcpy(buf + n, &dev_id, 4); n += 4;
    l = 18; memcpy(buf + n, &l, 2); n += 2;
    memcpy(buf + n, dev_desc, 18); n += 18;
    l = (uint16_t)cfg_len; memcpy(buf + n, &l, 2); n += 2;
    memcpy(buf + n, cfg_desc, cfg_len); n += cfg_len;
    send_msg(MSG_ATTACH, buf, n, NULL, 0);
}

/* ---------------------------------------------------------------- device lifecycle */

static void close_device_locked(const char *why)
{
    uint32_t id = dev_id;
    if (!dev) return;
    libusb_release_interface(dev, 0);
    libusb_close(dev);
    dev = NULL;
    logmsg("programmer detached (%s), dev_id %u", why, id);
    send_msg(MSG_DETACH, &id, 4, NULL, 0);
}

static void try_open_device(void)
{
    libusb_device_handle *h = libusb_open_device_with_vid_pid(ctx, VID, PID);
    libusb_device *d;
    struct libusb_config_descriptor *cfg;
    int r;

    if (!h) return;
    d = libusb_get_device(h);
    if (libusb_get_device_descriptor(d, (struct libusb_device_descriptor *)dev_desc) ||
        libusb_get_active_config_descriptor(d, &cfg))
    {
        libusb_close(h);
        return;
    }
    libusb_free_config_descriptor(cfg);
    /* raw configuration descriptor, exactly as the device reports it */
    r = libusb_get_descriptor(h, LIBUSB_DT_CONFIG, 0, cfg_desc, sizeof(cfg_desc));
    if (r < 9)
    {
        logmsg("cannot read configuration descriptor: %s", libusb_error_name(r));
        libusb_close(h);
        return;
    }
    {
        int len = r;
        if ((r = libusb_claim_interface(h, 0)))
        {
            logmsg("cannot claim interface 0: %s", libusb_error_name(r));
            libusb_close(h);
            return;
        }
        r = len;
    }
    pthread_rwlock_wrlock(&dev_lock);
    cfg_len = r;
    dev = h;
    dev_id++;
    logmsg("programmer attached, dev_id %u (bus %d addr %d)", dev_id, libusb_get_bus_number(d),
           libusb_get_device_address(d));
    send_attach_locked();
    pthread_rwlock_unlock(&dev_lock);
}

static int device_still_present(void)
{
    libusb_device **list;
    libusb_device *mine;
    ssize_t n, i;
    int found = 0;

    pthread_rwlock_rdlock(&dev_lock);
    mine = dev ? libusb_get_device(dev) : NULL;
    if (mine && (n = libusb_get_device_list(ctx, &list)) >= 0)
    {
        for (i = 0; i < n; i++)
            if (libusb_get_bus_number(list[i]) == libusb_get_bus_number(mine) &&
                libusb_get_port_number(list[i]) == libusb_get_port_number(mine) &&
                libusb_get_device_address(list[i]) == libusb_get_device_address(mine))
                found = 1;
        libusb_free_device_list(list, 1);
    }
    pthread_rwlock_unlock(&dev_lock);
    return found;
}

static void *monitor_thread(void *arg)
{
    for (;;)
    {
        if (!dev) try_open_device();
        else if (!device_still_present())
        {
            pthread_rwlock_wrlock(&dev_lock);
            close_device_locked("unplugged");
            pthread_rwlock_unlock(&dev_lock);
        }
        usleep(300 * 1000);
    }
    return NULL;
}

/* ---------------------------------------------------------------- transfers */

struct xfer
{
    uint32_t req_id, dev_id, pipe, read, options, size, timeout;
    uint8_t setup[8];
    uint8_t *data;
};

static uint32_t map_status(int r)
{
    switch (r)
    {
    case 0: return WD_STATUS_SUCCESS;
    case LIBUSB_ERROR_TIMEOUT: return WD_TIME_OUT_EXPIRED;
    case LIBUSB_ERROR_NO_DEVICE: return WD_DEVICE_NOT_FOUND;
    case LIBUSB_ERROR_PIPE: return WD_USBD_STATUS_STALL_PID;
    default: return WD_SYSTEM_INTERNAL_ERROR;
    }
}

static void *xfer_thread(void *arg)
{
    struct xfer *x = arg;
    uint32_t resp[3];
    int r = LIBUSB_ERROR_NO_DEVICE, transferred = 0;

    pthread_rwlock_rdlock(&dev_lock);
    if (dev && x->dev_id == dev_id)
    {
        if (x->pipe == 0)
        {
            uint16_t wValue = x->setup[2] | x->setup[3] << 8, wIndex = x->setup[4] | x->setup[5] << 8;
            uint16_t wLength = x->setup[6] | x->setup[7] << 8;
            if (wLength > x->size) wLength = (uint16_t)x->size;
            r = libusb_control_transfer(dev, x->setup[0], x->setup[1], wValue, wIndex, x->data, wLength, x->timeout);
            if (r >= 0) { transferred = r; r = 0; }
        }
        else
        {
            unsigned char ep = (unsigned char)x->pipe;
            if (x->read) ep |= 0x80; else ep &= 0x7f;
            r = libusb_bulk_transfer(dev, ep, x->data, (int)x->size, &transferred, x->timeout);
        }
    }
    pthread_rwlock_unlock(&dev_lock);

    if (verbose || r)
        logmsg("xfer #%u pipe %02x %s size %u timeout %u -> %s, %d bytes", x->req_id, x->pipe,
               x->read ? "IN " : "OUT", x->size, x->timeout, r ? libusb_error_name(r) : "ok", transferred);

    resp[0] = x->req_id;
    resp[1] = map_status(r);
    resp[2] = (uint32_t)transferred;
    send_msg(MSG_XFER_RESP, resp, sizeof(resp), x->read ? x->data : NULL, x->read ? (uint32_t)transferred : 0);

    if (r == LIBUSB_ERROR_NO_DEVICE)
    {
        pthread_rwlock_wrlock(&dev_lock);
        if (x->dev_id == dev_id) close_device_locked("transfer reported no device");
        pthread_rwlock_unlock(&dev_lock);
    }
    free(x->data);
    free(x);
    return NULL;
}

static void serve_client(int fd)
{
    for (;;)
    {
        uint32_t hdr[2];
        uint8_t fixed[36];
        struct xfer *x;
        pthread_t t;

        if (read_all(fd, hdr, sizeof(hdr))) break;
        if (hdr[0] != MSG_XFER_REQ || hdr[1] < sizeof(fixed) || hdr[1] > sizeof(fixed) + (64u << 20))
        {
            logmsg("bad message type %u len %u, dropping client", hdr[0], hdr[1]);
            break;
        }
        if (read_all(fd, fixed, sizeof(fixed))) break;
        x = calloc(1, sizeof(*x));
        memcpy(&x->req_id, fixed + 0, 4);
        memcpy(&x->dev_id, fixed + 4, 4);
        memcpy(&x->pipe, fixed + 8, 4);
        memcpy(&x->read, fixed + 12, 4);
        memcpy(&x->options, fixed + 16, 4);
        memcpy(&x->size, fixed + 20, 4);
        memcpy(&x->timeout, fixed + 24, 4);
        memcpy(x->setup, fixed + 28, 8);
        x->data = malloc(x->size ? x->size : 1);
        if (!x->read)
        {
            if (hdr[1] != sizeof(fixed) + x->size || read_all(fd, x->data, x->size)) { free(x->data); free(x); break; }
        }
        else if (hdr[1] != sizeof(fixed)) { free(x->data); free(x); break; }
        pthread_create(&t, NULL, xfer_thread, x);
        pthread_detach(t);
    }
}

int main(int argc, char **argv)
{
    int port = DEFAULT_PORT, srv, one = 1, i;
    struct sockaddr_in addr;
    pthread_t mon;

    for (i = 1; i < argc; i++)
    {
        if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else { fprintf(stderr, "usage: %s [-v] [-p port]\n", argv[0]); return 2; }
    }
    signal(SIGPIPE, SIG_IGN);
    if (libusb_init(&ctx)) { logmsg("libusb_init failed"); return 1; }

    srv = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   /* never listen beyond this machine */
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) || listen(srv, 1))
    {
        logmsg("cannot listen on 127.0.0.1:%d: %s", port, strerror(errno));
        return 1;
    }
    logmsg("successor-usbd listening on 127.0.0.1:%d, waiting for VID %04x PID %04x", port, VID, PID);
    pthread_create(&mon, NULL, monitor_thread, NULL);

    for (;;)
    {
        int fd = accept(srv, NULL, NULL);
        if (fd < 0) continue;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        pthread_mutex_lock(&client_lock);
        if (client >= 0) { shutdown(client, SHUT_RDWR); }
        client = fd;
        pthread_mutex_unlock(&client_lock);
        logmsg("shim connected");

        pthread_rwlock_rdlock(&dev_lock);
        if (dev) send_attach_locked();
        pthread_rwlock_unlock(&dev_lock);

        serve_client(fd);

        pthread_mutex_lock(&client_lock);
        if (client == fd) client = -1;
        pthread_mutex_unlock(&client_lock);
        close(fd);
        logmsg("shim disconnected");
    }
}
