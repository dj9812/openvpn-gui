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

#ifndef UDP_RELAY_H
#define UDP_RELAY_H

#include <windows.h>

typedef struct udp_relay udp_relay_t;

/*
 * Application layer UDP port forwarder: listen on listen_ip:listen_port and
 * relay datagrams to target_ip:target_port, sending replies back to the
 * original sender. Does not depend on system NAT (WinNAT binds to the default
 * interface and is unreliable). Each source address gets its own upstream
 * session; sessions idle for more than 120 seconds are reclaimed.
 *
 * Ported from the C# VpnClient UdpRelay.
 */
udp_relay_t *UdpRelayStart(const WCHAR *listen_ip, UINT listen_port,
                           const WCHAR *target_ip, UINT target_port);

/* Stop the relay and free all resources (sockets, thread, sessions).
 * Safe to call from any thread other than the relay thread itself. */
void UdpRelayStop(udp_relay_t *relay);

#endif /* ifndef UDP_RELAY_H */
