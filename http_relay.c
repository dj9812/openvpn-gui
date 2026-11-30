/*
 *  OpenVPN-GUI -- A Windows GUI for OpenVPN.
 *
 *  Copyright (C) 2026 TechSel fork contributors
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 */

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "main.h"
#include "http_relay.h"

#ifdef HTTP_RELAY_DEBUG
#define HDBG(...) (fprintf(stderr, __VA_ARGS__), fflush(stderr))
#else
#define HDBG(...)
#endif

#define HTTP_HDR_MAX        16384 /* max buffered request head */
#define HTTP_XFF_RESERVE    256   /* headroom for the appended XFF line */
#define HTTP_CONN_TIMEOUT   5000  /* target connect timeout (poll granularity) */

typedef struct http_conn http_conn_t;

struct http_conn
{
    SOCKET client;
    SOCKET target;
    char client_ip[48];       /* for X-Forwarded-For */
    char host_value[128];     /* "target_ip" or "target_ip:port" */
    http_conn_t *next;
    http_relay_t *relay;
};

struct http_relay
{
    SOCKET listener;
    HANDLE thread;
    volatile LONG stop;
    SOCKADDR_IN target;
    char host_value[128];     /* Host header value for the target side */
    http_conn_t *conns;       /* live connection list (guarded by cs) */
    CRITICAL_SECTION cs;
};

/* ------------------------------------------------------------------------ */
/* connection bookkeeping */

static void
ConnListAdd(http_relay_t *r, http_conn_t *c)
{
    EnterCriticalSection(&r->cs);
    c->next = r->conns;
    r->conns = c;
    LeaveCriticalSection(&r->cs);
}

static void
ConnListRemove(http_relay_t *r, http_conn_t *c)
{
    EnterCriticalSection(&r->cs);
    http_conn_t **p = &r->conns;
    while (*p && *p != c)
    {
        p = &(*p)->next;
    }
    if (*p)
    {
        *p = c->next;
    }
    LeaveCriticalSection(&r->cs);
}

/* ------------------------------------------------------------------------ */
/* request head rewriting */

static BOOL
StartsWith(const char *s, const char *prefix)
{
    return _strnicmp(s, prefix, strlen(prefix)) == 0;
}

/* Find the start of the "Host:" header line inside the head (case
 * insensitive), or NULL. */
static char *
FindHostLine(char *head, size_t len)
{
    size_t i = 0;
    while (i < len)
    {
        if (StartsWith(head + i, "host:"))
        {
            return head + i;
        }
        char *eol = memchr(head + i, '\n', len - i);
        if (!eol)
        {
            return NULL;
        }
        i = (size_t)(eol - head) + 1;
    }
    return NULL;
}

/* Locate the "\r\n\r\n" that ends the head; returns offset of the first
 * '\r' or (size_t)-1. */
static size_t
FindHeadEnd(const char *buf, size_t len)
{
    for (size_t i = 0; i + 3 < len; i++)
    {
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n')
        {
            return i;
        }
    }
    return (size_t)-1;
}

/* Extract Content-Length from the head; returns TRUE with *len set when a
 * valid value exists, FALSE otherwise. */
static BOOL
GetContentLength(const char *head, size_t len, long *out)
{
    size_t i = 0;
    while (i < len)
    {
        if (_strnicmp(head + i, "content-length:", 15) == 0)
        {
            *out = strtol(head + i + 15, NULL, 10);
            return *out >= 0;
        }
        char *eol = memchr(head + i, '\n', len - i);
        if (!eol)
        {
            return FALSE;
        }
        i = (size_t)(eol - head) + 1;
    }
    return FALSE;
}

static BOOL
HeadIsChunked(const char *head, size_t len)
{
    size_t i = 0;
    while (i < len)
    {
        if (_strnicmp(head + i, "transfer-encoding:", 18) == 0
            && _strnicmp(head + i + 18, " chunked", 8) == 0)
        {
            return TRUE;
        }
        char *eol = memchr(head + i, '\n', len - i);
        if (!eol)
        {
            return FALSE;
        }
        i = (size_t)(eol - head) + 1;
    }
    return FALSE;
}

/*
 * Build the rewritten request head into out:
 *   - Host: <value>  ->  Host: <target host[:port]>
 *   - X-Forwarded-For lines are dropped, one with the real client IP is
 *     appended at the end
 * Everything else (request line, other headers) is copied verbatim.
 * Returns the output length, or 0 when the head is not HTTP-shaped (caller
 * passes the original through unchanged).
 */
static size_t
BuildRewrittenHead(const char *head, size_t len, const char *host_value,
                   const char *client_ip, char *out, size_t outcap)
{
    size_t o = 0, i = 0;
    BOOL saw_host = FALSE;

    while (i < len)
    {
        /* copy one line (
 terminated) */
        char *eol = memchr(head + i, '\n', len - i);
        size_t line_len = eol ? (size_t)(eol - (head + i)) + 1 : len - i;
        if (!eol)
        {
            break; /* partial line: belongs to the body, stop at headers */
        }

        if (StartsWith(head + i, "host:"))
        {
            /* replace with our own Host line */
            if (o + strlen(host_value) + 16 > outcap)
            {
                return 0;
            }
            o += (size_t)snprintf(out + o, outcap - o, "Host: %s\r\n", host_value);
            saw_host = TRUE;
        }
        else if (StartsWith(head + i, "x-forwarded-for:"))
        {
            /* drop inbound XFF, we append the real client IP below */
        }
        else
        {
            if (o + line_len + 1 > outcap)
            {
                return 0;
            }
            memcpy(out + o, head + i, line_len);
            o += line_len;
        }
        i += line_len;

        if (line_len == 2 && head[i - 2] == '\r') /* blank line: end of head */
        {
            break;
        }
    }

    if (!saw_host || o < 2 || o + 160 > outcap)
    {
        return 0;
    }
    /* append XFF just before the terminating blank line */
    int xl = snprintf(out + o - 2, outcap - (o - 2), "X-Forwarded-For: %s\r\n\r\n",
                      client_ip);
    if (xl <= 0)
    {
        return 0;
    }
    return o - 2 + (size_t)xl;
}

/* ------------------------------------------------------------------------ */
/* per-connection worker */

/*
 * Client -> target direction with head rewriting. Body bytes pass through;
 * after Content-Length bytes are consumed (or immediately when there is no
 * body), the next request head is rewritten again. Chunked request bodies
 * switch the connection to plain pass-through (best effort). Non-HTTP
 * streams never terminate a head and fall back to pass-through after the
 * buffer cap.
 */
static void
RelayClientToTarget(http_conn_t *c)
{
    char head[HTTP_HDR_MAX + HTTP_XFF_RESERVE];
    char buf[16384];
    size_t hlen = 0;
    bool in_head = true;
    bool raw_mode = false; /* non-HTTP or chunked: no further rewriting */
    long body_left = 0;

    for (;;)
    {
        int n = recv(c->client, buf, sizeof(buf), 0);
        if (n <= 0)
        {
            return;
        }
        int pos = 0;

        while (pos < n)
        {
            if (raw_mode)
            {
                /* undecodable stream / chunked body: straight through */
                if (send(c->target, buf + pos, (size_t)(n - pos), 0) == SOCKET_ERROR)
                {
                    return;
                }
                pos = n;
                continue;
            }

            if (in_head)
            {
                /* accumulate into the head buffer until the terminator */
                int take = (int)min((size_t)(n - pos), (size_t)(sizeof(head) - 1 - hlen));
                if (take <= 0)
                {
                    /* head too large: fail open to raw passthrough */
                    if (send(c->target, head, hlen, 0) == SOCKET_ERROR)
                    {
                        return;
                    }
                    hlen = 0;
                    raw_mode = true;
                    continue;
                }
                memcpy(head + hlen, buf + pos, (size_t)take);
                hlen += (size_t)take;
                head[hlen] = '\0';

                size_t end = FindHeadEnd(head, hlen);
                if (end == (size_t)-1)
                {
                    pos += take; /* head not complete: fetch more */
                    continue;
                }
                size_t orig_len = end + 4; /* head length before rewriting */
                char out[HTTP_HDR_MAX + HTTP_XFF_RESERVE];
                size_t rewritten = BuildRewrittenHead(head, orig_len, c->host_value,
                                                      c->client_ip, out, sizeof(out));
                if (rewritten == 0)
                {
                    /* not HTTP-shaped: pass the original head through raw */
                    memcpy(out, head, orig_len);
                    rewritten = orig_len;
                    raw_mode = true;
                }
#ifdef HTTP_RELAY_DEBUG
                {
                    HDBG("sent rewritten head (%zu bytes):", rewritten);
                    for (size_t q = 0; q < rewritten && q < 24; q++)
                    {
                        HDBG(" %02x", (unsigned char)out[q]);
                    }
                    HDBG("\n");
                }
#endif
                if (send(c->target, out, rewritten, 0) == SOCKET_ERROR)
                {
                    return;
                }

                /* classify what follows: body with known length, chunked
                 * (raw), or no body (next bytes are a new request head) */
                long cl = 0;
                if (!raw_mode && HeadIsChunked(head, rewritten))
                {
                    raw_mode = true;
                }
                else if (!raw_mode && GetContentLength(head, rewritten, &cl) && cl > 0)
                {
                    body_left = cl;
                }

                /* the head occupies exactly orig_len bytes at buf[pos]:
                 * skip it so leftover bytes are re-scanned as body/next
                 * head below */
                pos += (int)orig_len;
                hlen = 0;
                if (!raw_mode && body_left > 0)
                {
                    in_head = false;
                }
                continue;
            }

            /* body with known length: straight through, counted */
            int chunk = (int)min((size_t)(n - pos), (size_t)body_left);
            if (chunk > 0 && send(c->target, buf + pos, (size_t)chunk, 0) == SOCKET_ERROR)
            {
                return;
            }
            body_left -= chunk;
            pos += chunk;
            if (body_left == 0)
            {
                in_head = true;
                hlen = 0;
            }
        }
    }
}

static unsigned __stdcall
TargetToClientThread(void *arg)
{
    http_conn_t *c = arg;
    char buf[16384];
    HDBG("t2c thread start\n");
    for (;;)
    {
        int n = recv(c->target, buf, sizeof(buf), 0);
        HDBG("t2c recv=%d\n", n);
        if (n <= 0 || send(c->client, buf, (size_t)n, 0) == SOCKET_ERROR)
        {
            HDBG("t2c exit (recv=%d err=%d)\n", n,
                 n <= 0 ? 0 : WSAGetLastError());
            break;
        }
    }
    shutdown(c->client, SD_BOTH);
    return 0;
}

static unsigned __stdcall
ConnectionThread(void *arg)
{
    http_conn_t *c = arg;
    http_relay_t *r = c->relay;

    /* connect the target */
    c->target = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (c->target == INVALID_SOCKET)
    {
        goto out;
    }
    /* short connect loop so a dead target fails fast */
    u_long nonblock = 1;
    ioctlsocket(c->target, FIONBIO, &nonblock);
    if (connect(c->target, (SOCKADDR *)&r->target, sizeof(r->target)) == SOCKET_ERROR)
    {
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK)
        {
            goto out;
        }
        FD_SET wset;
        FD_ZERO(&wset);
        FD_SET(c->target, &wset);
        struct timeval tv = { .tv_sec = HTTP_CONN_TIMEOUT / 1000, .tv_usec = 0 };
        if (select(0, NULL, &wset, NULL, &tv) <= 0)
        {
            goto out;
        }
    }
    /* back to blocking mode: the relay threads rely on blocking recv/send */
    nonblock = 0;
    ioctlsocket(c->target, FIONBIO, &nonblock);

    HDBG("conn: connected target\n");
    HANDLE helper = (HANDLE)_beginthreadex(NULL, 0, TargetToClientThread, c, 0, NULL);
    if (helper)
    {
        RelayClientToTarget(c);
        HDBG("c2t done, half-close target\n");
        shutdown(c->target, SD_SEND);
        WaitForSingleObject(helper, 10000);
        CloseHandle(helper);
    }

out:
    if (c->client != INVALID_SOCKET)
    {
        closesocket(c->client);
    }
    if (c->target != INVALID_SOCKET)
    {
        closesocket(c->target);
    }
    ConnListRemove(r, c);
    free(c);
    return 0;
}

/* ------------------------------------------------------------------------ */
/* listener */

static unsigned __stdcall
ListenerThread(void *arg)
{
    http_relay_t *r = arg;

    while (!InterlockedCompareExchange(&r->stop, 0, 0))
    {
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(r->listener, &rd);
        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        if (select((int)r->listener + 1, &rd, NULL, NULL, &tv) <= 0)
        {
            continue;
        }

        SOCKADDR_IN sa = { 0 };
        int salen = sizeof(sa);
        SOCKET client = accept(r->listener, (SOCKADDR *)&sa, &salen);
        if (client == INVALID_SOCKET)
        {
            continue;
        }

        http_conn_t *c = calloc(1, sizeof(*c));
        if (!c)
        {
            closesocket(client);
            continue;
        }
        c->client = client;
        c->target = INVALID_SOCKET;
        c->relay = r;
        char ip[40];
        InetNtopA(sa.sin_family, &sa.sin_addr, ip, sizeof(ip));
        strncpy_s(c->client_ip, sizeof(c->client_ip), ip, _TRUNCATE);
        strncpy_s(c->host_value, sizeof(c->host_value), r->host_value, _TRUNCATE);
        ConnListAdd(r, c);

        if (_beginthreadex(NULL, 0, ConnectionThread, c, 0, NULL) == 0)
        {
            ConnListRemove(r, c);
            closesocket(client);
            free(c);
        }
    }
    return 0;
}

http_relay_t *
HttpRelayStart(const WCHAR *listen_ip, UINT listen_port, const WCHAR *target_ip, UINT target_port)
{
    static BOOL wsa_done = FALSE;
    if (!wsa_done)
    {
        WSADATA wsaData;
        if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
        {
            return NULL;
        }
        wsa_done = TRUE;
    }

    http_relay_t *r = calloc(1, sizeof(*r));
    if (!r)
    {
        return NULL;
    }
    InitializeCriticalSection(&r->cs);
    r->listener = INVALID_SOCKET;

    IN_ADDR laddr = { 0 }, taddr = { 0 };
    if (InetPtonW(AF_INET, listen_ip, &laddr) != 1 || InetPtonW(AF_INET, target_ip, &taddr) != 1)
    {
        goto fail;
    }

    r->listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (r->listener == INVALID_SOCKET)
    {
        goto fail;
    }
    BOOL reuse = TRUE;
    setsockopt(r->listener, SOL_SOCKET, SO_REUSEADDR, (char *)&reuse, sizeof(reuse));

    SOCKADDR_IN la = { 0 };
    la.sin_family = AF_INET;
    la.sin_port = htons((u_short)listen_port);
    la.sin_addr = laddr;
    if (bind(r->listener, (SOCKADDR *)&la, sizeof(la)) == SOCKET_ERROR
        || listen(r->listener, 16) == SOCKET_ERROR)
    {
        goto fail;
    }

    r->target.sin_family = AF_INET;
    r->target.sin_port = htons((u_short)target_port);
    r->target.sin_addr = taddr;

    /* Host header value the target expects: bare IP for port 80, ip:port
     * otherwise */
    if (target_port == 80)
    {
        WideCharToMultiByte(CP_UTF8, 0, target_ip, -1, r->host_value,
                            (int)sizeof(r->host_value), NULL, NULL);
    }
    else
    {
        _snprintf_s(r->host_value, sizeof(r->host_value), _TRUNCATE, "%ls:%u",
                    target_ip, target_port);
    }

    r->thread = (HANDLE)_beginthreadex(NULL, 0, ListenerThread, r, 0, NULL);
    if (!r->thread)
    {
        goto fail;
    }
    return r;

fail:
    if (r->listener != INVALID_SOCKET)
    {
        closesocket(r->listener);
    }
    DeleteCriticalSection(&r->cs);
    free(r);
    return NULL;
}

void
HttpRelayStop(http_relay_t *r)
{
    if (!r)
    {
        return;
    }
    InterlockedExchange(&r->stop, 1);
    closesocket(r->listener);

    /* kill live connections so their threads unwind */
    EnterCriticalSection(&r->cs);
    for (http_conn_t *c = r->conns; c; c = c->next)
    {
        shutdown(c->client, SD_BOTH);
        shutdown(c->target, SD_BOTH);
        closesocket(c->client);
        closesocket(c->target);
    }
    LeaveCriticalSection(&r->cs);

    if (r->thread)
    {
        WaitForSingleObject(r->thread, 5000);
        CloseHandle(r->thread);
    }
    DeleteCriticalSection(&r->cs);
    free(r);
}
