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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <windows.h>
#include <shellapi.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <commctrl.h>

#include "main.h"
#include "options.h"
#include "openvpn.h"
#include "openvpn-gui-res.h"
#include "registry.h"
#include "localization.h"
#include "misc.h"
#include "udp_relay.h"
#include "http_relay.h"
#include "portfwd.h"

extern options_t o;

/* v1 rule layout (before http_mode existed) -- used to migrate old blobs */
typedef struct
{
    WCHAR proto[4];
    UINT listen_port;
    WCHAR target_ip[16];
    UINT target_port;
} portfwd_rule_v1_t;

static_assert(sizeof(portfwd_rule_v1_t) == 48, "v1 rule layout");
static_assert(sizeof(portfwd_rule_t) == 52, "current rule layout");

/* All firewall rules we create carry this prefix and are removed wholesale */
#define PORTFWD_RULE_PREFIX L"VpnClient_"

/* ------------------------------------------------------------------------ */
/* Registry persistence */

void
PortFwdLoad(const WCHAR *config_name, portfwd_config_t *cfg)
{
    CLEAR(*cfg);
    cfg->version = PORTFWD_CFG_VERSION;
    cfg->auto_reconnect = TRUE; /* default on, as in VpnClient */

    DWORD size = GetConfigRegistryValue(config_name, PORTFWD_REGVALUE, (BYTE *)cfg, sizeof(*cfg));
    if (size == sizeof(*cfg) && cfg->version == PORTFWD_CFG_VERSION)
    {
        /* current layout */
    }
    else if (cfg->version == PORTFWD_CFG_VERSION_V1 && size == sizeof(portfwd_config_t))
    {
        /* v1 blob read into the (larger) v2 struct: rules array has shifted
         * offsets, so migrate through a local copy */
        portfwd_config_t old = *cfg;
        portfwd_config_t out = { 0 };
        out.version = PORTFWD_CFG_VERSION;
        out.auto_reconnect = old.auto_reconnect;
        out.num_rules = old.num_rules;
        wcsncpy(out.dmz_target, old.dmz_target, _countof(out.dmz_target) - 1);
        /* v1 rules are 48 bytes, v2 rules 52 -- recover field by field */
        portfwd_rule_v1_t *v1 = (portfwd_rule_v1_t *)(void *)old.rules;
        for (DWORD i = 0; i < old.num_rules && i < PORTFWD_MAX_RULES; i++)
        {
            wcsncpy(out.rules[i].proto, v1[i].proto, _countof(out.rules[i].proto) - 1);
            out.rules[i].listen_port = v1[i].listen_port;
            wcsncpy(out.rules[i].target_ip, v1[i].target_ip,
                    _countof(out.rules[i].target_ip) - 1);
            out.rules[i].target_port = v1[i].target_port;
            out.rules[i].http_mode = FALSE;
        }
        *cfg = out;
    }
    else
    {
        /* missing or incompatible blob: keep defaults */
        CLEAR(*cfg);
        cfg->version = PORTFWD_CFG_VERSION;
        cfg->auto_reconnect = TRUE;
    }
    if (cfg->num_rules > PORTFWD_MAX_RULES)
    {
        cfg->num_rules = PORTFWD_MAX_RULES;
    }
}

BOOL
PortFwdSave(const WCHAR *config_name, const portfwd_config_t *cfg)
{
    return SetConfigRegistryValueBinary(config_name,
                                        PORTFWD_REGVALUE,
                                        (const BYTE *)cfg,
                                        sizeof(*cfg));
}

BOOL
PortFwdConfigured(const portfwd_config_t *cfg)
{
    return cfg->dmz_target[0] == L'\0' /* DMZ to self counts as configured */
           || cfg->num_rules > 0;
}

BOOL
PortFwdAutoReconnect(connection_t *c)
{
    portfwd_config_t cfg;
    PortFwdLoad(c->config_name, &cfg);
    return cfg.auto_reconnect;
}

/* ------------------------------------------------------------------------ */
/* Auto reconnect after an unexpected daemon exit */

#define PORTFWD_RECONNECT_DELAY_MS 5000
#define PORTFWD_TIMER_BASE         2600 /* above IDT_STOP_TIMER */

static connection_t *
GetConnById(int id)
{
    for (connection_t *c = o.chead; c; c = c->next)
    {
        if (c->id == id)
        {
            return c;
        }
    }
    return NULL;
}

static VOID CALLBACK
ReconnectTimerProc(HWND hwnd, UINT msg, UINT_PTR event_id, DWORD time)
{
    (void)msg;
    (void)time;
    KillTimer(hwnd, event_id);

    connection_t *c = GetConnById((int)(event_id - PORTFWD_TIMER_BASE));
    if (c && c->state == disconnected)
    {
        StartOpenVPN(c);
    }
}

void
PortFwdScheduleReconnect(connection_t *c)
{
    UINT_PTR event_id = PORTFWD_TIMER_BASE + (UINT_PTR)c->id;
    SetTimer(o.hWnd, event_id, PORTFWD_RECONNECT_DELAY_MS, ReconnectTimerProc);
}

/* ------------------------------------------------------------------------ */
/* State of what has been applied for the current connection */

typedef struct
{
    WCHAR ip[16];
    UINT port;
} applied_tcp_t;

static struct
{
    int conn_id; /* -1 = nothing applied */
    WCHAR scope[512]; /* comma list of subnets allowed through the firewall */
    BOOL dmz_applied;
    applied_tcp_t tcp_applied[PORTFWD_MAX_RULES];
    int num_tcp;
    udp_relay_t *relays[PORTFWD_MAX_RULES];
    int num_relays;
    http_relay_t *http_relays[PORTFWD_MAX_RULES];
    int num_http_relays;
} pf_state = { .conn_id = -1 };

/* ------------------------------------------------------------------------ */
/* Hidden command runners (ports of RunNetsh/RunPowerShell) */

/* Run a hidden command; if err_out is non-NULL the process stderr (converted
 * from the console code page) is copied there for diagnostics; launch
 * failures report the Win32 error code the same way. */
static DWORD
RunCommand(const WCHAR *exe, const WCHAR *args, DWORD timeout_ms,
           WCHAR *err_out, size_t err_out_len)
{
    if (err_out && err_out_len > 0)
    {
        err_out[0] = L'\0'; /* never let the caller read stack garbage */
    }

    WCHAR cmdline[2048];
    _snwprintf_s(cmdline, _countof(cmdline), _TRUNCATE, L"\"%ls\" %ls", exe, args);

    SECURITY_ATTRIBUTES sa = { .nLength = sizeof(sa), .bInheritHandle = TRUE };
    HANDLE out_r = NULL, out_w = NULL, err_r = NULL, err_w = NULL, in_w = NULL;
    if (!CreatePipe(&out_r, &out_w, &sa, 0) || !CreatePipe(&err_r, &err_w, &sa, 0))
    {
        if (err_out && err_out_len > 0)
        {
            _snwprintf_s(err_out, err_out_len, _TRUNCATE,
                         L"CreatePipe failed (error %lu)", GetLastError());
        }
        return (DWORD)-1;
    }
    /* our read ends must not be inherited by the child */
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

    /* stdin: NUL device -- a NULL hStdInput under STARTF_USESTDHANDLES makes
     * CreateProcess fail on some setups */
    in_w = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                       OPEN_EXISTING, 0, NULL);

    STARTUPINFOW si = { 0 };
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = in_w;
    si.hStdOutput = out_w;
    si.hStdError = err_w;
    PROCESS_INFORMATION pi = { 0 };

    BOOL ok = CreateProcessW(exe, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL,
                             &si, &pi);
    if (!ok)
    {
        /* retry the classic way: let the system parse the whole command line */
        ok = CreateProcessW(NULL, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL,
                            &si, &pi);
    }
    if (in_w != INVALID_HANDLE_VALUE && in_w)
    {
        CloseHandle(in_w);
    }
    CloseHandle(out_w);
    CloseHandle(err_w);
    if (!ok)
    {
        CloseHandle(out_r);
        CloseHandle(err_r);
        if (err_out && err_out_len > 0)
        {
            _snwprintf_s(err_out, err_out_len, _TRUNCATE,
                         L"CreateProcess failed (error %lu)", GetLastError());
        }
        return (DWORD)-1;
    }

    /* drain stderr (errors and diagnostics) */
    char errbuf[4096] = { 0 };
    DWORD n = 0;
    ReadFile(err_r, errbuf, sizeof(errbuf) - 1, &n, NULL);
    CloseHandle(err_r);
    CloseHandle(out_r);

    DWORD wait = WaitForSingleObject(pi.hProcess, timeout_ms);
    BOOL timed_out = FALSE;
    DWORD exit_code = (DWORD)-1;
    if (wait == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &exit_code))
    {
        /* exit code kept for the caller */
    }
    else
    {
        /* process hung (e.g. a required service is not answering) */
        TerminateProcess(pi.hProcess, 1);
        timed_out = TRUE;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (err_out && err_out_len > 0)
    {
        err_out[0] = L'\0';
        if (n > 0)
        {
            /* Console tools write pipe output in the console output code page
             * (GBK on zh-CN systems). Convert strictly and fall back to UTF-8
             * when the bytes do not decode in that code page. */
            UINT cp = GetConsoleOutputCP();
            int wlen = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, errbuf, (int)n, NULL, 0);
            if (wlen > 0)
            {
                MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, errbuf, (int)n, err_out,
                                    (int)err_out_len - 1);
            }
            else
            {
                wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, errbuf, (int)n, NULL, 0);
                if (wlen > 0)
                {
                    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, errbuf, (int)n, err_out,
                                        (int)err_out_len - 1);
                }
            }
            if (wlen <= 0)
            {
                /* undecodable either way: keep printable ASCII only */
                size_t k = 0;
                for (DWORD j = 0; j < n && k < err_out_len - 1; j++)
                {
                    if (errbuf[j] >= 0x20 && errbuf[j] < 0x7f)
                    {
                        err_out[k++] = errbuf[j];
                    }
                }
                wlen = (int)k;
            }
            err_out[min((size_t)wlen, err_out_len - 1)] = L'\0';
            /* trim trailing CR/LF padding from the pipe */
            for (WCHAR *q = err_out + wcslen(err_out); q > err_out
                 && (q[-1] == L'\r' || q[-1] == L'\n' || q[-1] == L' '); q--)
            {
                q[-1] = L'\0';
            }
        }
        if (timed_out)
        {
            /* make the -1 exit code self-explanatory */
            WCHAR note[96];
            _snwprintf_s(note, _countof(note), _TRUNCATE,
                         L"(no exit -- timed out after %lu ms; check BFE/MpsSvc/iphlpsvc "
                         L"services) ",
                         timeout_ms);
            size_t plen = wcslen(note);
            size_t elen = wcslen(err_out);
            if (plen + elen >= err_out_len)
            {
                elen = err_out_len - plen - 1;
            }
            memmove(err_out + plen, err_out, (elen + 1) * sizeof(WCHAR));
            memcpy(err_out, note, plen * sizeof(WCHAR));
        }
    }
    return exit_code;
}

static DWORD
RunNetsh(const WCHAR *fmt_args, WCHAR *err_out, size_t err_out_len)
{
    return RunCommand(L"netsh.exe", fmt_args, 15000, err_out, err_out_len);
}

static void
RemoveFirewallRule(const WCHAR *rule_name)
{
    WCHAR args[512];
    _snwprintf_s(args, _countof(args), _TRUNCATE,
                 L"advfirewall firewall delete rule name=\"%ls%ls\"", PORTFWD_RULE_PREFIX,
                 rule_name);
    RunNetsh(args, NULL, 0);
}

/* PowerShell catch-all for leftovers with our prefix (e.g. after a crash
 * left rules behind from an older VPN IP) -- mirrors VpnClient cleanup. */
static void
RemoveAllFirewallRulesByPrefix(void)
{
    RunCommand(L"powershell.exe",
               L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "
               "\"Get-NetFirewallRule -DisplayName 'VpnClient_*' -ErrorAction SilentlyContinue "
               "| Remove-NetFirewallRule -ErrorAction SilentlyContinue\"",
               30000, NULL, 0);
}

/* ------------------------------------------------------------------------ */
/* Apply / cleanup */

/* Derive the /24 subnet of an ipv4 address, e.g. 10.8.0.13 -> 10.8.0.0/24 */
static void
DeriveSubnet24(const WCHAR *ip, WCHAR *subnet, size_t len)
{
    int a = 0, b = 0, c = 0, d = 0;
    if (swscanf_s(ip, L"%d.%d.%d.%d", &a, &b, &c, &d) == 4)
    {
        _snwprintf_s(subnet, len, _TRUNCATE, L"%d.%d.%d.0/24", a, b, c);
    }
    else
    {
        _snwprintf_s(subnet, len, _TRUNCATE, L"%ls", ip);
    }
}

static int
PopCount32(UINT v)
{
    int n = 0;
    while (v)
    {
        v &= v - 1;
        n++;
    }
    return n;
}

/*
 * Build the list of source subnets the firewall rules should allow. The VPN
 * is not a single /24: the server can route multiple client LANs (e.g.
 * 10.142.103.0/24 behind another client), so collect every subnet the route
 * table points at the VPN interface (the one owning vpn_ip). The local /24
 * is always included as the fallback. Output is a comma-separated CIDR list
 * like "10.250.1.0/24,10.142.103.0/24" for netsh remoteip=.
 */
static void
BuildVpnScopeList(const WCHAR *vpn_ip, WCHAR *scope, size_t scope_len)
{
    DeriveSubnet24(vpn_ip, scope, scope_len);

    /* find the interface index owning the VPN IP */
    IN_ADDR want = { 0 };
    if (InetPtonW(AF_INET, vpn_ip, &want) != 1)
    {
        return;
    }
    DWORD asize = 0;
    if (GetIpAddrTable(NULL, &asize, 0) != ERROR_INSUFFICIENT_BUFFER || asize == 0)
    {
        return;
    }
    PMIB_IPADDRTABLE at = malloc(asize);
    if (!at)
    {
        return;
    }
    DWORD ifindex = 0;
    if (GetIpAddrTable(at, &asize, 0) == NO_ERROR)
    {
        for (DWORD i = 0; i < at->dwNumEntries; i++)
        {
            if (at->table[i].dwAddr == want.S_un.S_addr)
            {
                ifindex = at->table[i].dwIndex;
                break;
            }
        }
    }
    free(at);
    if (!ifindex)
    {
        return;
    }

    /* collect destination subnets routed through the VPN interface */
    DWORD fsize = 0;
    if (GetIpForwardTable(NULL, &fsize, 0) != ERROR_INSUFFICIENT_BUFFER)
    {
        return;
    }
    PMIB_IPFORWARDTABLE ft = malloc(fsize);
    if (!ft)
    {
        return;
    }
    if (GetIpForwardTable(ft, &fsize, 0) == NO_ERROR)
    {
        for (DWORD i = 0; i < ft->dwNumEntries; i++)
        {
            const MIB_IPFORWARDROW *r = &ft->table[i];
            /* skip the default route (would allow the whole internet as
             * source) and entries on other interfaces */
            if (r->dwForwardIfIndex != ifindex || r->dwForwardDest == 0)
            {
                continue;
            }
            UINT dest = ntohl(r->dwForwardDest);
            UINT mask = ntohl(r->dwForwardMask);
            int plen = PopCount32(mask);
            WCHAR entry[32];
            _snwprintf_s(entry, _countof(entry), _TRUNCATE, L"%u.%u.%u.%u/%d",
                         (dest >> 24) & 0xff, (dest >> 16) & 0xff, (dest >> 8) & 0xff,
                         dest & 0xff, plen);
            /* dedupe + length cap (netsh cmdline stays comfortably small) */
            if (wcsstr(scope, entry) == NULL && wcslen(scope) + wcslen(entry) + 1 < scope_len - 2)
            {
                wcsncat(scope, L",", scope_len - wcslen(scope) - 1);
                wcsncat(scope, entry, scope_len - wcslen(scope) - 1);
            }
        }
    }
    free(ft);
}

static void
PortFwdLog(connection_t *c, const WCHAR *line)
{
    /* fileio also writes the line into the shared .log file (UTF-8, like the
     * rest of the GUI additions), so it survives closing the status window */
    WriteStatusLog(c, L"[portfwd] ", line, true);
}

void
PortFwdCleanup(connection_t *c)
{
    if (pf_state.conn_id < 0)
    {
        return; /* nothing applied */
    }
    if (c && pf_state.conn_id != c->id)
    {
        return; /* rules belong to another connection */
    }

    for (int i = 0; i < pf_state.num_relays; i++)
    {
        UdpRelayStop(pf_state.relays[i]);
    }
    pf_state.num_relays = 0;

    for (int i = 0; i < pf_state.num_http_relays; i++)
    {
        HttpRelayStop(pf_state.http_relays[i]);
    }
    pf_state.num_http_relays = 0;

    WCHAR args[512];
    for (int i = 0; i < pf_state.num_tcp; i++)
    {
        _snwprintf_s(args, _countof(args), _TRUNCATE,
                     L"interface portproxy delete v4tov4 listenaddress=%ls listenport=%u",
                     pf_state.tcp_applied[i].ip, pf_state.tcp_applied[i].port);
        RunNetsh(args, NULL, 0);
    }
    pf_state.num_tcp = 0;

    if (pf_state.dmz_applied)
    {
        RemoveFirewallRule(L"DMZ");
    }
    pf_state.dmz_applied = FALSE;

    /* remove any leftover rules with our prefix (covers per-port rules) */
    RemoveAllFirewallRulesByPrefix();

    int conn_id = pf_state.conn_id;
    pf_state.conn_id = -1;

    if (c)
    {
        PortFwdLog(c, L"Cleanup complete: UDP forwarders stopped, portproxy and firewall rules "
                      L"removed");
    }
    else if (conn_id >= 0)
    {
        MsgToEventLog(EVENTLOG_INFORMATION_TYPE, L"portfwd: rules cleaned up");
    }
}

void
PortFwdApply(connection_t *c, const WCHAR *vpn_ip)
{
    if (!vpn_ip || !vpn_ip[0])
    {
        return;
    }

    portfwd_config_t cfg;
    PortFwdLoad(c->config_name, &cfg);
    if (!PortFwdConfigured(&cfg))
    {
        return;
    }

    /* restart from a clean slate (soft reconnects may hand out a new IP) */
    PortFwdCleanup(c);

    BuildVpnScopeList(vpn_ip, pf_state.scope, _countof(pf_state.scope));
    pf_state.conn_id = c->id;

    WCHAR msg[512];
    WCHAR args[1024];
    WCHAR err[512];

    if (cfg.dmz_target[0] == L'\0')
    {
        /* DMZ = this machine: allow all TCP/UDP ports inbound from the VPN
         * subnets (local /24 plus every subnet routed via the VPN interface) */
        _snwprintf_s(args, _countof(args), _TRUNCATE,
                     L"advfirewall firewall add rule name=\"%lsDMZ\" dir=in action=allow "
                     L"remoteip=%ls profile=any",
                     PORTFWD_RULE_PREFIX, pf_state.scope);
        DWORD rc = RunNetsh(args, err, _countof(err));
        if (rc == 0)
        {
            pf_state.dmz_applied = TRUE;
            _snwprintf_s(msg, _countof(msg), _TRUNCATE,
                         L"DMZ=self: inbound allowed from %ls (all TCP/UDP ports)",
                         pf_state.scope);
            PortFwdLog(c, msg);
        }
        else
        {
            _snwprintf_s(msg, _countof(msg), _TRUNCATE,
                         L"DMZ rule failed (netsh exit %lu): %.200ls", rc,
                         err[0] ? err : L"(no output)");
            PortFwdLog(c, msg);
        }
    }
    else
    {
        _snwprintf_s(msg, _countof(msg), _TRUNCATE,
                     L"DMZ target is another machine (%ls): full-host forwarding is not "
                     L"supported on Windows, configure per-port rules instead",
                     cfg.dmz_target);
        PortFwdLog(c, msg);
    }

    for (DWORD i = 0; i < cfg.num_rules; i++)
    {
        const portfwd_rule_t *r = &cfg.rules[i];
        BOOL is_tcp = _wcsicmp(r->proto, L"TCP") == 0;

        if (r->listen_port < 1 || r->listen_port > 65535 || r->target_port < 1
            || r->target_port > 65535 || !r->target_ip[0])
        {
            _snwprintf_s(msg, _countof(msg), _TRUNCATE, L"Rule %ls :%u skipped (invalid)",
                         r->proto, r->listen_port);
            PortFwdLog(c, msg);
            continue;
        }

        /* firewall allow rule for the listen port, scoped to the VPN subnets */
        _snwprintf_s(args, _countof(args), _TRUNCATE,
                     L"advfirewall firewall add rule name=\"%ls%ls_%u\" dir=in action=allow "
                     L"protocol=%ls localport=%u remoteip=%ls profile=any",
                     PORTFWD_RULE_PREFIX, r->proto, r->listen_port, r->proto, r->listen_port,
                     pf_state.scope);
        RunNetsh(args, NULL, 0);

        if (is_tcp)
        {
            if (r->http_mode)
            {
                /* HTTP-aware relay: rewrite Host, add X-Forwarded-For */
                http_relay_t *relay = HttpRelayStart(vpn_ip, r->listen_port, r->target_ip,
                                                     r->target_port);
                if (relay)
                {
                    pf_state.http_relays[pf_state.num_http_relays++] = relay;
                    _snwprintf_s(msg, _countof(msg), _TRUNCATE,
                                 L"TCP :%u -> %ls:%u active (HTTP mode, Host rewritten)",
                                 r->listen_port, r->target_ip, r->target_port);
                    PortFwdLog(c, msg);
                }
                else
                {
                    _snwprintf_s(msg, _countof(msg), _TRUNCATE,
                                 L"TCP :%u -> %ls:%u HTTP relay failed to start (port conflict?)",
                                 r->listen_port, r->target_ip, r->target_port);
                    PortFwdLog(c, msg);
                }
            }
            else
            {
                _snwprintf_s(args, _countof(args), _TRUNCATE,
                             L"interface portproxy add v4tov4 listenaddress=%ls listenport=%u "
                             L"connectaddress=%ls connectport=%u",
                             vpn_ip, r->listen_port, r->target_ip, r->target_port);
                DWORD rc = RunNetsh(args, err, _countof(err));
                if (rc == 0)
                {
                    applied_tcp_t *a = &pf_state.tcp_applied[pf_state.num_tcp++];
                    wcsncpy(a->ip, vpn_ip, _countof(a->ip) - 1);
                    a->port = r->listen_port;
                    _snwprintf_s(msg, _countof(msg), _TRUNCATE, L"TCP :%u -> %ls:%u active",
                                 r->listen_port, r->target_ip, r->target_port);
                    PortFwdLog(c, msg);
                }
            else
            {
                _snwprintf_s(msg, _countof(msg), _TRUNCATE,
                             L"TCP :%u -> %ls:%u failed (netsh exit %lu): %.200ls",
                             r->listen_port, r->target_ip, r->target_port, rc,
                             err[0] ? err : L"(no output)");
                PortFwdLog(c, msg);
            }
            }
        }
        else
        {
            udp_relay_t *relay = UdpRelayStart(vpn_ip, r->listen_port, r->target_ip,
                                               r->target_port);
            if (relay)
            {
                pf_state.relays[pf_state.num_relays++] = relay;
                _snwprintf_s(msg, _countof(msg), _TRUNCATE, L"UDP :%u -> %ls:%u active",
                             r->listen_port, r->target_ip, r->target_port);
                PortFwdLog(c, msg);
            }
            else
            {
                _snwprintf_s(msg, _countof(msg), _TRUNCATE,
                             L"UDP :%u -> %ls:%u failed to start (port conflict?)",
                             r->listen_port, r->target_ip, r->target_port);
                PortFwdLog(c, msg);
            }
        }
    }
}

/* ------------------------------------------------------------------------ */
/* "Port Forwarding Settings" dialog */

typedef struct
{
    connection_t *c;
    portfwd_config_t cfg;
    BOOL dirty;
} portfwd_dlg_t;

/* Append a rule as a new row of the list view (LVM_INSERTITEM does not
 * accept iItem = -1, so the append position is the current item count). */
static void
PortFwdRuleToItem(HWND lv, portfwd_rule_t *r)
{
    WCHAR buf[32];
    LVITEMW item = { .mask = LVIF_TEXT };

    item.iSubItem = 0;
    item.pszText = (r->http_mode && _wcsicmp(r->proto, L"TCP") == 0) ? L"TCP+HTTP" : r->proto;
    item.iItem = ListView_GetItemCount(lv);
    ListView_InsertItem(lv, &item);

    _snwprintf_s(buf, _countof(buf), _TRUNCATE, L"%u", r->listen_port);
    ListView_SetItemText(lv, item.iItem, 1, buf);
    ListView_SetItemText(lv, item.iItem, 2, (LPWSTR)r->target_ip);
    _snwprintf_s(buf, _countof(buf), _TRUNCATE, L"%u", r->target_port);
    ListView_SetItemText(lv, item.iItem, 3, buf);
}

static void
PortFwdDlgRefresh(HWND dlg, portfwd_dlg_t *pd)
{
    HWND lv = GetDlgItem(dlg, ID_LVW_PORTFWD);
    ListView_DeleteAllItems(lv);
    for (DWORD i = 0; i < pd->cfg.num_rules; i++)
    {
        PortFwdRuleToItem(lv, &pd->cfg.rules[i]);
    }
    SetDlgItemTextW(dlg, ID_EDT_PORTFWD_DMZ, pd->cfg.dmz_target);
    CheckDlgButton(dlg, ID_CHK_PORTFWD_AUTORECONN,
                   pd->cfg.auto_reconnect ? BST_CHECKED : BST_UNCHECKED);
}

static BOOL
PortFwdDlgAddRule(HWND dlg, portfwd_dlg_t *pd)
{
    portfwd_rule_t r = { 0 };

    int sel = (int)SendDlgItemMessageW(dlg, ID_CMB_PORTFWD_PROTO, CB_GETCURSEL, 0, 0);
    if (sel != 0 && sel != 1)
    {
        ShowLocalizedMsgEx(MB_OK | MB_ICONWARNING, o.hInstance, _T(PACKAGE_NAME),
                           IDS_ERR_PORTFWD_PROTO);
        return FALSE;
    }
    wcscpy(r.proto, sel == 0 ? L"TCP" : L"UDP");
    r.http_mode = sel == 0 && IsDlgButtonChecked(dlg, ID_CHK_PORTFWD_HTTPMODE) == BST_CHECKED;

    BOOL ok;
    r.listen_port = GetDlgItemInt(dlg, ID_EDT_PORTFWD_LISTEN, &ok, FALSE);
    if (!ok || r.listen_port < 1 || r.listen_port > 65535)
    {
        ShowLocalizedMsgEx(MB_OK | MB_ICONWARNING, o.hInstance, _T(PACKAGE_NAME),
                           IDS_ERR_PORTFWD_LISTEN_PORT);
        return FALSE;
    }

    GetDlgItemTextW(dlg, ID_EDT_PORTFWD_TARGET_IP, r.target_ip, _countof(r.target_ip));
    IN_ADDR addr;
    if (!r.target_ip[0] || InetPtonW(AF_INET, r.target_ip, &addr) != 1)
    {
        ShowLocalizedMsgEx(MB_OK | MB_ICONWARNING, o.hInstance, _T(PACKAGE_NAME),
                           IDS_ERR_PORTFWD_TARGET_IP);
        return FALSE;
    }

    r.target_port = GetDlgItemInt(dlg, ID_EDT_PORTFWD_TARGET_PORT, &ok, FALSE);
    if (!ok || r.target_port < 1 || r.target_port > 65535)
    {
        ShowLocalizedMsgEx(MB_OK | MB_ICONWARNING, o.hInstance, _T(PACKAGE_NAME),
                           IDS_ERR_PORTFWD_TARGET_PORT);
        return FALSE;
    }

    if (pd->cfg.num_rules >= PORTFWD_MAX_RULES)
    {
        WCHAR msg[256];
        _snwprintf_s(msg, _countof(msg), _TRUNCATE,
                     L"At most %d rules can be configured", PORTFWD_MAX_RULES);
        MessageBoxW(dlg, msg, L"", MB_OK | MB_ICONWARNING);
        return FALSE;
    }

    pd->cfg.rules[pd->cfg.num_rules++] = r;
    PortFwdRuleToItem(GetDlgItem(dlg, ID_LVW_PORTFWD), &pd->cfg.rules[pd->cfg.num_rules - 1]);
    pd->dirty = TRUE;

    SetDlgItemTextW(dlg, ID_EDT_PORTFWD_LISTEN, L"");
    SetDlgItemTextW(dlg, ID_EDT_PORTFWD_TARGET_IP, L"");
    SetDlgItemTextW(dlg, ID_EDT_PORTFWD_TARGET_PORT, L"");
    return TRUE;
}

static void
PortFwdDlgDeleteSelected(HWND dlg, portfwd_dlg_t *pd)
{
    HWND lv = GetDlgItem(dlg, ID_LVW_PORTFWD);
    int idx = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
    if (idx < 0 || idx >= (int)pd->cfg.num_rules)
    {
        return;
    }
    memmove(&pd->cfg.rules[idx], &pd->cfg.rules[idx + 1],
            (pd->cfg.num_rules - idx - 1) * sizeof(portfwd_rule_t));
    pd->cfg.num_rules--;
    pd->dirty = TRUE;
    PortFwdDlgRefresh(dlg, pd);
}

static void
PortFwdDlgSave(HWND dlg, portfwd_dlg_t *pd)
{
    GetDlgItemTextW(dlg, ID_EDT_PORTFWD_DMZ, pd->cfg.dmz_target, _countof(pd->cfg.dmz_target));
    IN_ADDR addr;
    if (pd->cfg.dmz_target[0] && InetPtonW(AF_INET, pd->cfg.dmz_target, &addr) != 1)
    {
        /* note: empty (= this machine) is the supported DMZ mode on Windows */
        ShowLocalizedMsgEx(MB_OK | MB_ICONWARNING, o.hInstance, _T(PACKAGE_NAME),
                           IDS_ERR_PORTFWD_DMZ_IP);
        return;
    }
    pd->cfg.auto_reconnect =
        IsDlgButtonChecked(dlg, ID_CHK_PORTFWD_AUTORECONN) == BST_CHECKED;

    if (!PortFwdSave(pd->c->config_name, &pd->cfg))
    {
        ShowLocalizedMsgEx(MB_OK | MB_ICONERROR, o.hInstance, _T(PACKAGE_NAME),
                           IDS_ERR_PORTFWD_SAVE);
        return;
    }
    pd->dirty = FALSE;
    EndDialog(dlg, IDOK);
}

INT_PTR CALLBACK
PortFwdSettingsDlgProc(HWND hwndDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    static portfwd_dlg_t pd;

    switch (msg)
    {
        case WM_INITDIALOG:
            pd.c = (connection_t *)lParam;
            PortFwdLoad(pd.c->config_name, &pd.cfg);
            pd.dirty = FALSE;

            /* layout: protocol / listen port / target ip / target port */
            HWND lv = GetDlgItem(hwndDlg, ID_LVW_PORTFWD);
            DWORD style = (DWORD)GetWindowLongPtrW(lv, GWL_STYLE);
            SetWindowLongPtrW(lv, GWL_STYLE, style | LVS_REPORT | LVS_SHOWSELALWAYS);
            ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT);

            WCHAR col[64];
            LVCOLUMNW coldef = { .mask = LVCF_TEXT | LVCF_WIDTH, .pszText = col };
            LoadLocalizedStringBuf(col, _countof(col), IDS_PORTFWD_COL_PROTO);
            coldef.cx = 60;
            ListView_InsertColumn(lv, 0, &coldef);
            LoadLocalizedStringBuf(col, _countof(col), IDS_PORTFWD_COL_LISTEN);
            coldef.cx = 80;
            ListView_InsertColumn(lv, 1, &coldef);
            LoadLocalizedStringBuf(col, _countof(col), IDS_PORTFWD_COL_TARGET_IP);
            coldef.cx = 120;
            ListView_InsertColumn(lv, 2, &coldef);
            LoadLocalizedStringBuf(col, _countof(col), IDS_PORTFWD_COL_TARGET_PORT);
            coldef.cx = 90;
            ListView_InsertColumn(lv, 3, &coldef);

            SendDlgItemMessageW(hwndDlg, ID_CMB_PORTFWD_PROTO, CB_ADDSTRING, 0, (LPARAM)L"TCP");
            SendDlgItemMessageW(hwndDlg, ID_CMB_PORTFWD_PROTO, CB_ADDSTRING, 0, (LPARAM)L"UDP");
            SendDlgItemMessageW(hwndDlg, ID_CMB_PORTFWD_PROTO, CB_SETCURSEL, 0, 0);

            PortFwdDlgRefresh(hwndDlg, &pd);
            SetForegroundWindow(hwndDlg);
            return TRUE;

        case WM_COMMAND:
            switch (LOWORD(wParam))
            {
                case ID_BTN_PORTFWD_ADD:
                    PortFwdDlgAddRule(hwndDlg, &pd);
                    return TRUE;

                case ID_BTN_PORTFWD_DEL:
                    PortFwdDlgDeleteSelected(hwndDlg, &pd);
                    return TRUE;

                case IDOK:
                    PortFwdDlgSave(hwndDlg, &pd);
                    return TRUE;

                case IDCANCEL:
                    EndDialog(hwndDlg, IDCANCEL);
                    return TRUE;
            }
            break;

        case WM_CLOSE:
            EndDialog(hwndDlg, IDCANCEL);
            return TRUE;
    }
    return FALSE;
}

void
ShowPortFwdSettings(connection_t *c)
{
    LocalizedDialogBoxParam(ID_DLG_PORTFWD, PortFwdSettingsDlgProc, (LPARAM)c);
}
