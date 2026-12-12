/* The AuNetOps over Winsock 1.1 (wsock32.dll, in Windows 95 retail and
 * NT 3.51), and the network pump (docs/win32.md, "Files").
 *
 * Sockets are made non-blocking by WSAAsyncSelect, which also posts
 * AU_WM_SOCKET to the hidden message window whenever one can be read,
 * written, has connected or has closed; the message only pumps the
 * stack, which then polls each socket. Host names are looked up with
 * WSAAsyncGetHostByName, which posts AU_WM_DNS when it finishes: no
 * threads. IPv4 only, as on Mac OS 9 (wsock32 has no IPv6).
 *
 * The tick in main.c pumps too, for the stack's timeouts. While a dialog
 * the model waits for is open, messages only note that a pump is due. */
#include "win32.h"

#include <winsock.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SOCKS 256
#define MAX_LOOKUPS 64

typedef struct Lookup {
    bool used;
    HANDLE task; /* the async request, or NULL once finished */
    int state;   /* 0 pending, 1 done, -1 failed */
    AuNetAddr addr;
    union {
        struct hostent he; /* aligns buf: RISC processors fault otherwise */
        char buf[MAXGETHOSTSTRUCT];
    } ans;
} Lookup;

typedef struct Sock {
    SOCKET s; /* INVALID_SOCKET: the slot is free */
    bool connecting;
} Sock;

static struct {
    AuNetOps ops;
    Sock socks[MAX_SOCKS];
    Lookup lookups[MAX_LOOKUPS];
    bool winsock, pumping, due;
    int nsocks;
    char description[WSADESCRIPTION_LEN + 1];
    AuDownloadFiles download_files;
} N;

/* ---- DNS ---- */

static uint32_t h_resolve_start(void *ctx, const char *host)
{
    (void)ctx;
    if (!N.winsock || strlen(host) >= 256)
        return 0;
    int slot = -1;
    for (int i = 0; i < MAX_LOOKUPS; i++)
        if (!N.lookups[i].used) {
            slot = i;
            break;
        }
    if (slot < 0)
        return 0;
    Lookup *l = &N.lookups[slot];
    memset(l, 0, sizeof *l);
    l->used = true;
    unsigned long a = inet_addr(host);
    if (a != INADDR_NONE && strchr(host, '.')) {
        l->state = 1;
        l->addr.family = 4;
        memcpy(l->addr.addr, &a, 4);
        return (uint32_t)slot + 1;
    }
    l->task = WSAAsyncGetHostByName(au_win.msg_hwnd, AU_WM_DNS, host, l->ans.buf, sizeof l->ans.buf);
    if (!l->task) {
        l->used = false;
        return 0;
    }
    return (uint32_t)slot + 1;
}

static int h_resolve_poll(void *ctx, uint32_t req, AuNetAddr *addr)
{
    (void)ctx;
    if (req == 0 || req > MAX_LOOKUPS || !N.lookups[req - 1].used)
        return -1;
    Lookup *l = &N.lookups[req - 1];
    if (l->state == 1)
        *addr = l->addr;
    return l->state;
}

static void h_resolve_cancel(void *ctx, uint32_t req)
{
    (void)ctx;
    if (req == 0 || req > MAX_LOOKUPS || !N.lookups[req - 1].used)
        return;
    Lookup *l = &N.lookups[req - 1];
    if (l->task && l->state == 0)
        WSACancelAsyncRequest(l->task);
    l->used = false;
    l->task = NULL;
}

static void dns_done(HANDLE task, LPARAM lp)
{
    for (int i = 0; i < MAX_LOOKUPS; i++) {
        Lookup *l = &N.lookups[i];
        if (!l->used || l->task != task || l->state != 0)
            continue;
        l->task = NULL;
        const struct hostent *he = &l->ans.he;
        if (WSAGETASYNCERROR(lp) || he->h_addrtype != AF_INET || he->h_length != 4 || !he->h_addr_list ||
            !he->h_addr_list[0]) {
            l->state = -1;
            return;
        }
        l->addr.family = 4;
        memcpy(l->addr.addr, he->h_addr_list[0], 4);
        l->state = 1;
        return;
    }
}

/* ---- TCP ---- */

static Sock *sock_of(uint32_t s)
{
    if (s == 0 || s > MAX_SOCKS || N.socks[s - 1].s == INVALID_SOCKET)
        return NULL;
    return &N.socks[s - 1];
}

static uint32_t h_connect(void *ctx, const AuNetAddr *addr, uint16_t port)
{
    (void)ctx;
    if (!N.winsock || addr->family != 4)
        return 0;
    int slot = -1;
    for (int i = 0; i < MAX_SOCKS; i++)
        if (N.socks[i].s == INVALID_SOCKET) {
            slot = i;
            break;
        }
    if (slot < 0)
        return 0;
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET)
        return 0;
    BOOL one = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
    /* Non-blocking from here on, with readiness posted to the window. */
    if (WSAAsyncSelect(s, au_win.msg_hwnd, AU_WM_SOCKET, FD_READ | FD_WRITE | FD_CONNECT | FD_CLOSE) != 0) {
        closesocket(s);
        return 0;
    }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    memcpy(&sa.sin_addr, addr->addr, 4);
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(s);
        return 0;
    }
    N.socks[slot].s = s;
    N.socks[slot].connecting = true;
    N.nsocks++;
    return (uint32_t)slot + 1;
}

static int h_connect_poll(void *ctx, uint32_t s)
{
    (void)ctx;
    Sock *k = sock_of(s);
    if (!k)
        return -1;
    if (!k->connecting)
        return 1;
    fd_set w, e;
    FD_ZERO(&w);
    FD_ZERO(&e);
    FD_SET(k->s, &w);
    FD_SET(k->s, &e);
    struct timeval tv = {0, 0};
    int n = select(0, NULL, &w, &e, &tv);
    if (n == SOCKET_ERROR)
        return -1;
    if (FD_ISSET(k->s, &e))
        return -1;
    if (!FD_ISSET(k->s, &w))
        return 0;
    k->connecting = false;
    return 1;
}

static long h_send(void *ctx, uint32_t s, const void *data, size_t len)
{
    (void)ctx;
    Sock *k = sock_of(s);
    if (!k)
        return AU_NETIO_ERROR;
    if (len > 0x10000)
        len = 0x10000;
    int n = send(k->s, data, (int)len, 0);
    if (n >= 0)
        return n;
    return WSAGetLastError() == WSAEWOULDBLOCK ? 0 : AU_NETIO_ERROR;
}

static long h_recv(void *ctx, uint32_t s, void *buf, size_t cap)
{
    (void)ctx;
    Sock *k = sock_of(s);
    if (!k)
        return AU_NETIO_ERROR;
    if (cap > 0x10000)
        cap = 0x10000;
    int n = recv(k->s, buf, (int)cap, 0);
    if (n > 0)
        return n;
    if (n == 0)
        return AU_NETIO_CLOSED;
    return WSAGetLastError() == WSAEWOULDBLOCK ? AU_NETIO_WOULD_BLOCK : AU_NETIO_ERROR;
}

static void h_close(void *ctx, uint32_t s)
{
    (void)ctx;
    Sock *k = sock_of(s);
    if (!k)
        return;
    closesocket(k->s); /* also ends its WSAAsyncSelect */
    k->s = INVALID_SOCKET;
    k->connecting = false;
    N.nsocks--;
}

static uint32_t h_now_ms(void *ctx)
{
    (void)ctx;
    return au_win_ms();
}

static int64_t h_wall_time(void *ctx)
{
    (void)ctx;
    const char *fake = getenv("AURA_FAKE_TIME"); /* for testing the clock check */
    if (fake && *fake)
        return (int64_t)strtoll(fake, NULL, 10);
    return au_win_wall_time();
}

static bool h_entropy(void *ctx, void *buf, size_t len)
{
    (void)ctx;
    return au_win_entropy(buf, len);
}

/* ---- The pump ---- */

void au_win_net_pump(void)
{
    AuNet *net = au_win.a ? au_app_net(au_win.a) : NULL;
    if (!net || N.pumping)
        return;
    if (au_win.modal) {
        N.due = true;
        return;
    }
    N.pumping = true;
    N.due = false;
    for (int i = 0; i < 64 && au_net_pump(net); i++)
        ;
    au_app_net_idle(au_win.a);
    N.pumping = false;
}

void au_win_net_event(UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == AU_WM_DNS)
        dns_done((HANDLE)wp, lp);
}

LRESULT au_win_net_message(UINT msg, WPARAM wp, LPARAM lp)
{
    au_win_net_event(msg, wp, lp);
    au_win_net_pump();
    au_win_kick();
    return 0;
}

static bool read_roots(void *ctx, char **data, size_t *len)
{
    char path[MAX_PATH + 32];
    (void)ctx;
    if (!au_win_asset_path("net/aura-roots.bin", path, sizeof path))
        return false;
    return au_platform_read_file(path, data, len);
}

static unsigned entropy_bits(void *ctx)
{
    (void)ctx;
    return au_win_entropy_bits();
}

static const char *offline_why(void *ctx)
{
    (void)ctx;
    return N.winsock ? NULL : "Windows Sockets (wsock32.dll) could not be started. Is TCP/IP installed?";
}

static void net_status(void *ctx, AuBuf *out)
{
    (void)ctx;
    au_win_net_status(out);
}

void au_win_net_status(AuBuf *out)
{
    au_buf_printf(out, "Sockets: %s, %d open\n", N.winsock ? N.description : "Windows Sockets not started", N.nsocks);
    au_buf_printf(out, "Entropy: %s, %u bits\n", au_win_entropy_source(), au_win_entropy_bits());
}

const AuNetOps *au_win_net_ops_start(void)
{
    for (int i = 0; i < MAX_SOCKS; i++)
        N.socks[i].s = INVALID_SOCKET;
    for (int i = 0; i < MAX_LOOKUPS; i++)
        N.lookups[i].used = false;
    N.nsocks = 0;
    WSADATA wd;
    if (WSAStartup(MAKEWORD(1, 1), &wd) == 0) {
        N.winsock = true;
        snprintf(N.description, sizeof N.description, "%s", wd.szDescription);
    }
    N.ops.ctx = NULL;
    N.ops.resolve_start = h_resolve_start;
    N.ops.resolve_poll = h_resolve_poll;
    N.ops.resolve_cancel = h_resolve_cancel;
    N.ops.connect = h_connect;
    N.ops.connect_poll = h_connect_poll;
    N.ops.send = h_send;
    N.ops.recv = h_recv;
    N.ops.close = h_close;
    N.ops.now_ms = h_now_ms;
    N.ops.wall_time = h_wall_time;
    N.ops.entropy = h_entropy;
    return &N.ops;
}

void au_win_net_ops_stop(void)
{
    for (int i = 0; i < MAX_SOCKS; i++)
        if (N.socks[i].s != INVALID_SOCKET) {
            closesocket(N.socks[i].s);
            N.socks[i].s = INVALID_SOCKET;
        }
    N.nsocks = 0;
    for (int i = 0; i < MAX_LOOKUPS; i++) {
        if (N.lookups[i].used && N.lookups[i].task && N.lookups[i].state == 0)
            WSACancelAsyncRequest(N.lookups[i].task);
        N.lookups[i].used = false;
    }
    if (N.winsock)
        WSACleanup();
    N.winsock = false;
}

int au_win_net_open_sockets(void)
{
    return N.nsocks;
}

static void net_started(void *ctx, AuNet *net, AuNetLoader *loader)
{
    (void)ctx;
    au_win_blocking_start(net, loader);
}

static void net_stopping(void *ctx)
{
    (void)ctx;
    au_win_blocking_stop();
}

bool au_win_net_start(void)
{
    au_win_net_ops_start();
    au_win_download_files(&N.download_files);
    AuAppNet np;
    memset(&np, 0, sizeof np);
    np.ops = &N.ops;
    np.read_roots = read_roots;
    np.downloads = &N.download_files;
    np.status = net_status;
    np.started = net_started;
    np.stopping = net_stopping;
    np.offline_why = offline_why;
    np.entropy_bits = entropy_bits;
    np.entropy_threshold = 128;
    return au_app_net_start(au_win.a, &np);
}

void au_win_net_stop(void)
{
    au_app_net_stop(au_win.a);
    au_win_net_ops_stop();
}
