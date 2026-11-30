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

#ifndef HTTP_RELAY_H
#define HTTP_RELAY_H

#include <windows.h>

typedef struct http_relay http_relay_t;

/*
 * HTTP-aware TCP forwarder (opt-in per port rule). Listens on
 * listen_ip:listen_port; for every client connection a new connection is
 * made to target_ip:target_port, with the request stream rewritten on the
 * way through:
 *   - the "Host:" header is replaced with target_ip[:port] (so target-side
 *     nginx vhost selection resolves to the real server, fixing 403s caused
 *     by clients using the forwarded address as Host)
 *   - an "X-Forwarded-For: <real client IP>" header is appended
 * Subsequent requests on a keep-alive connection are rewritten as well.
 *
 * Limits: plain HTTP/1.x only. Streams that do not look like HTTP (TLS,
 * other protocols) are passed through unmodified once a request head does
 * not terminate within the header buffer.
 */
http_relay_t *HttpRelayStart(const WCHAR *listen_ip, UINT listen_port,
                             const WCHAR *target_ip, UINT target_port);

/* Stop the relay: close the listener and all live connections.
 * Safe to call from any thread other than relay threads. */
void HttpRelayStop(http_relay_t *relay);

#endif /* ifndef HTTP_RELAY_H */
