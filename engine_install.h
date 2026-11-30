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

#ifndef ENGINE_INSTALL_H
#define ENGINE_INSTALL_H

#include <windows.h>

/* True when the OpenVPN engine (openvpn.exe as configured in o.exe_path)
 * is present. */
BOOL EngineInstalled(void);

/*
 * Make sure the OpenVPN engine is available, installing it if necessary
 * (port of the VpnClient OpenVpnInstaller):
 *  1. look for a bundled MSI (OpenVPN*.msi next to openvpn-gui.exe or in its
 *     msi\ subdirectory -- suitable for offline distribution)
 *  2. otherwise download the pinned version from swupdate.openvpn.org
 *  3. install silently with "msiexec /i ... /qn /norestart"
 *
 * When ask_user is true the user is prompted before downloading/installing.
 * Returns TRUE when openvpn.exe is available afterwards. On success the
 * caller should re-run GetRegistryKeys() to pick up the new install paths.
 */
BOOL EngineEnsure(HWND owner, BOOL ask_user);

#endif /* ifndef ENGINE_INSTALL_H */
