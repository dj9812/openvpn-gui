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

#include "main.h"
#include "udp_relay.h"

#define UDP_RELAY_IDLE_TIMEOUT   120000 /* reclaim idle upstream sessions (ms) */
#define UDP_RELAY_SWEEP_INTERVAL 30000  /* idle sweep period (ms) */
#define UDP_RELAY_MAX_SESSIONS   256    /* concurrent source endpoints */
#define UDP_RELAY_BUF_SIZE       65535  /* max UDP payload */

/* One upstream socket per source endpoint */
typedef struct
{
    BOOL in_use;
    SOCKET upstream;
    SOCKADDR_IN client;
    DWORD last_active;
} udp_session_t;

struct udp_relay
{
    SOCKET listener;
    SOCKADDR_IN target;
    HANDLE thread;
    volatile LONG stop;
    udp_session_t sessions[UDP_RELAY_MAX_SESSIONS];
};

static BOOL
SessionActive(const udp_session_t *s)
{
    return s->in_use;
}

/* Find the session for a client endpoint or create a new one.
 * Returns NULL if the table is full or the upstream socket cannot be created. */
static udp_session_t *
GetSession(udp_relay_t *r, const SOCKADDR_IN *client)
{
    udp_session_t *free_slot = NULL;

    for (int i = 0; i < UDP_RELAY_MAX_SESSIONS; i++)
    {
        udp_session_t *s = &r->sessions[i];
        if (s->in_use
            && s->client.sin_addr.S_un.S_addr == client->sin_addr.S_un.S_addr
            && s->client.sin_port == client->sin_port)
        {
            s->last_active = GetTickCount();
            return s;
        }
        if (!s->in_use && !free_slot)
        {
            free_slot = s;
        }
    }

    if (!free_slot)
    {
        return NULL;
    }

    SOCKET up = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (up == INVALID_SOCKET)
    {
        return NULL;
    }

    free_slot->in_use = TRUE;
    free_slot->upstream = up;
    free_slot->client = *client;
    free_slot->last_active = GetTickCount();

    /* Bind upstream sockets to an ephemeral port on any interface; replies
     * from the target arrive here and get sent back to the client. */
    return free_slot;
}

static void
CloseSession(udp_session_t *s)
{
    if (s->in_use)
    {
        closesocket(s->upstream);
        s->in_use = FALSE;
    }
}

static void
SweepIdleSessions(udp_relay_t *r)
{
    DWORD now = GetTickCount();
    for (int i = 0; i < UDP_RELAY_MAX_SESSIONS; i++)
    {
        udp_session_t *s = &r->sessions[i];
        if (SessionActive(s) && now - s->last_active > UDP_RELAY_IDLE_TIMEOUT)
        {
            CloseSession(s);
        }
    }
}

/*
 * Relay thread: select() over the listener socket and all live upstream
 * sockets. Datagrams from the VPN side are matched to (or create) a session
 * and forwarded to the target; replies from the target go back to the source.
 */
static unsigned __stdcall
UdpRelayThread(void *arg)
{
    udp_relay_t *r = arg;
    char buf[UDP_RELAY_BUF_SIZE];
    DWORD last_sweep = GetTickCount();

    while (!InterlockedCompareExchange(&r->stop, 0, 0))
    {
        fd_set readset;
        FD_ZERO(&readset);
        FD_SET(r->listener, &readset);
        SOCKET maxfd = r->listener;

        for (int i = 0; i < UDP_RELAY_MAX_SESSIONS; i++)
        {
            udp_session_t *s = &r->sessions[i];
            if (SessionActive(s))
            {
                FD_SET(s->upstream, &readset);
                if (s->upstream > maxfd)
                {
                    maxfd = s->upstream;
                }
            }
        }

        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        int ret = select((int)maxfd + 1, &readset, NULL, NULL, &tv);
        if (ret <= 0)
        {
            /* timeout or error -- the error is expected when stopping
             * (the listener socket is closed by UdpRelayStop) */
            if (GetTickCount() - last_sweep >= UDP_RELAY_SWEEP_INTERVAL)
            {
                SweepIdleSessions(r);
                last_sweep = GetTickCount();
            }
            continue;
        }

        /* Datagrams from the VPN side */
        if (FD_ISSET(r->listener, &readset))
        {
            SOCKADDR_IN from = { 0 };
            int fromlen = sizeof(from);
            int len = recvfrom(r->listener, buf, sizeof(buf), 0, (SOCKADDR *)&from, &fromlen);
            if (len > 0)
            {
                udp_session_t *s = GetSession(r, &from);
                if (s && sendto(s->upstream, buf, len, 0, (SOCKADDR *)&r->target,
                                sizeof(r->target)) == SOCKET_ERROR)
                {
                    CloseSession(s);
                }
            }
        }

        /* Replies from the target side */
        for (int i = 0; i < UDP_RELAY_MAX_SESSIONS; i++)
        {
            udp_session_t *s = &r->sessions[i];
            if (SessionActive(s) && FD_ISSET(s->upstream, &readset))
            {
                int len = recv(s->upstream, buf, sizeof(buf), 0);
                if (len <= 0)
                {
                    CloseSession(s);
                }
                else
                {
                    sendto(r->listener, buf, len, 0, (SOCKADDR *)&s->client, sizeof(s->client));
                    s->last_active = GetTickCount();
                }
            }
        }

        if (GetTickCount() - last_sweep >= UDP_RELAY_SWEEP_INTERVAL)
        {
            SweepIdleSessions(r);
            last_sweep = GetTickCount();
        }
    }

    for (int i = 0; i < UDP_RELAY_MAX_SESSIONS; i++)
    {
        CloseSession(&r->sessions[i]);
    }
    return 0;
}

/* Winsock is initialized on demand, mirroring the pattern used in misc.c */
static BOOL
EnsureWinsock(void)
{
    static BOOL done = FALSE;
    if (done)
    {
        return TRUE;
    }
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
    {
        return FALSE;
    }
    done = TRUE;
    return TRUE;
}

udp_relay_t *
UdpRelayStart(const WCHAR *listen_ip, UINT listen_port, const WCHAR *target_ip, UINT target_port)
{
    if (!EnsureWinsock())
    {
        return NULL;
    }

    udp_relay_t *r = calloc(1, sizeof(*r));
    if (!r)
    {
        return NULL;
    }
    r->listener = INVALID_SOCKET;

    IN_ADDR laddr = { 0 };
    IN_ADDR taddr = { 0 };
    if (InetPtonW(AF_INET, listen_ip, &laddr) != 1 || InetPtonW(AF_INET, target_ip, &taddr) != 1)
    {
        free(r);
        return NULL;
    }

    r->listener = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (r->listener == INVALID_SOCKET)
    {
        free(r);
        return NULL;
    }

    SOCKADDR_IN lsockaddr = { 0 };
    lsockaddr.sin_family = AF_INET;
    lsockaddr.sin_port = htons((u_short)listen_port);
    lsockaddr.sin_addr = laddr;
    if (bind(r->listener, (SOCKADDR *)&lsockaddr, sizeof(lsockaddr)) == SOCKET_ERROR)
    {
        closesocket(r->listener);
        free(r);
        return NULL;
    }

    r->target.sin_family = AF_INET;
    r->target.sin_port = htons((u_short)target_port);
    r->target.sin_addr = taddr;

    r->thread = (HANDLE)_beginthreadex(NULL, 0, UdpRelayThread, r, 0, NULL);
    if (!r->thread)
    {
        closesocket(r->listener);
        free(r);
        return NULL;
    }

    return r;
}

void
UdpRelayStop(udp_relay_t *r)
{
    if (!r)
    {
        return;
    }

    InterlockedExchange(&r->stop, 1);
    closesocket(r->listener); /* wake up select() */

    if (r->thread)
    {
        WaitForSingleObject(r->thread, 5000);
        CloseHandle(r->thread);
    }
    /* sessions are closed by the thread before it exits; if it hung,
     * leak the sockets rather than crash -- the process will clean up */

    free(r);
}
