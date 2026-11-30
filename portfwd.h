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

#ifndef PORTFWD_H
#define PORTFWD_H

#include <windows.h>

typedef struct connection connection_t;

#define PORTFWD_MAX_RULES 64

/* One port forwarding rule; takes precedence over the DMZ setting */
typedef struct
{
    WCHAR proto[4];       /* L"TCP" or L"UDP" */
    UINT listen_port;     /* VPN side (external) port */
    WCHAR target_ip[16];  /* target machine, reachable from this machine */
    UINT target_port;
    BOOL http_mode;       /* TCP only: rewrite Host + add X-Forwarded-For */
} portfwd_rule_t;

/* Per-config settings, persisted as a binary blob in
 * HKCU\Software\OpenVPN-GUI\configs\<name> under "portfwd-cfg".
 * v1 rules lack http_mode; blobs of the old layout are migrated on load. */
typedef struct
{
    DWORD version;            /* PORTFWD_CFG_VERSION of this struct layout */
    WCHAR dmz_target[16];     /* empty = this machine (allow all ports inbound) */
    BOOL auto_reconnect;      /* auto reconnect after an unexpected disconnect */
    DWORD num_rules;
    portfwd_rule_t rules[PORTFWD_MAX_RULES];
} portfwd_config_t;

#define PORTFWD_CFG_VERSION    2
#define PORTFWD_CFG_VERSION_V1 1
#define PORTFWD_REGVALUE       L"portfwd-cfg"

/* Load settings for a config from the registry; zeroes and applies defaults
 * when no valid saved settings exist. Always returns a usable struct. */
void PortFwdLoad(const WCHAR *config_name, portfwd_config_t *cfg);

/* Persist settings for a config to the registry. */
BOOL PortFwdSave(const WCHAR *config_name, const portfwd_config_t *cfg);

/* True when the settings contain anything worth applying. */
BOOL PortFwdConfigured(const portfwd_config_t *cfg);

/*
 * Router style forwarding applied while the tunnel is up (port of VpnClient
 * PortForwarder): DMZ = firewall allow-rule for the VPN /24 subnet (all
 * ports); TCP rules = netsh portproxy; UDP rules = built-in relay
 * (udp_relay.h). All firewall rules carry the "VpnClient_" prefix and are
 * removed again on disconnect. Call after CONNECTED,SUCCESS with the
 * assigned VPN IP; cleans up any leftovers from a previous round first.
 */
void PortFwdApply(connection_t *c, const WCHAR *vpn_ip);

/* Remove everything applied by PortFwdApply for this connection.
 * Idempotent; cheap to call unconditionally on daemon exit. */
void PortFwdCleanup(connection_t *c);

/* Auto-reconnect setting accessor used by the disconnect hook. */
BOOL PortFwdAutoReconnect(connection_t *c);

/*
 * Schedule an automatic reconnect for this connection after a short delay
 * (used when the daemon exits unexpectedly and auto_reconnect is enabled).
 */
void PortFwdScheduleReconnect(connection_t *c);

/* Per-connection "Port Forwarding Settings" dialog. */
void ShowPortFwdSettings(connection_t *c);

#endif /* ifndef PORTFWD_H */
