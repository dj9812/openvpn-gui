import io


def patch(path, old, new, must=True):
    s = io.open(path, encoding='utf-8', newline='').read()
    if '\r\n' in s and '\r\n' not in old:
        old = old.replace('\n', '\r\n')
        new = new.replace('\n', '\r\n')
    if old not in s:
        if must:
            raise SystemExit('ANCHOR MISSING in %s: %r' % (path, old[:60]))
        print('skip (not found):', path)
        return
    s = s.replace(old, new, 1)
    io.open(path, 'w', encoding='utf-8', newline='').write(s)
    print('patched:', path)


# ---------------- tray.h: menu command ids ----------------
patch('tray.h',
      '#define IDM_RECONNECTMENU  (1 + IDM_CLEARPASSMENU)\n',
      '#define IDM_RECONNECTMENU  (1 + IDM_CLEARPASSMENU)\n'
      '#define IDM_PORTFWD_MENU   (1 + IDM_RECONNECTMENU)\n')

# ---------------- tray.c: menu items (single-config branch) ----------------
patch('tray.c',
      "        AppendMenu(hMenu, MF_STRING, IDM_EDITMENU, LoadLocalizedString(IDS_MENU_EDITCONFIG));\n"
      "        AppendMenu(hMenu, MF_STRING, IDM_CLEARPASSMENU, LoadLocalizedString(IDS_MENU_CLEARPASS));\n\n"
      "        AppendMenu(hMenu, MF_SEPARATOR, 0, 0);",
      "        AppendMenu(hMenu, MF_STRING, IDM_EDITMENU, LoadLocalizedString(IDS_MENU_EDITCONFIG));\n"
      "        AppendMenu(hMenu, MF_STRING, IDM_CLEARPASSMENU, LoadLocalizedString(IDS_MENU_CLEARPASS));\n"
      "        AppendMenu(hMenu, MF_SEPARATOR, 0, 0);\n"
      "        AppendMenu(hMenu, MF_STRING, IDM_PORTFWD_MENU, LoadLocalizedString(IDS_MENU_PORTFWD));\n\n"
      "        AppendMenu(hMenu, MF_SEPARATOR, 0, 0);")

# ---------------- tray.c: per-connection submenu branch ----------------
patch('tray.c',
      "            AppendMenu(hMenuConn[i],\n"
      "                       MF_STRING,\n"
      "                       IDM_CLEARPASSMENU,\n"
      "                       LoadLocalizedString(IDS_MENU_CLEARPASS));\n\n"
      "            SetMenuStatus(c, c->state);",
      "            AppendMenu(hMenuConn[i],\n"
      "                       MF_STRING,\n"
      "                       IDM_CLEARPASSMENU,\n"
      "                       LoadLocalizedString(IDS_MENU_CLEARPASS));\n"
      "            AppendMenu(hMenuConn[i], MF_SEPARATOR, 0, 0);\n"
      "            AppendMenu(\n"
      "                hMenuConn[i], MF_STRING, IDM_PORTFWD_MENU, LoadLocalizedString(IDS_MENU_PORTFWD));\n\n"
      "            SetMenuStatus(c, c->state);")

# ---------------- main.c: includes ----------------
patch('main.c',
      '#include "save_pass.h"\n'
      '#include "echo.h"\n'
      '#include "as.h"',
      '#include "save_pass.h"\n'
      '#include "echo.h"\n'
      '#include "as.h"\n'
      '#include "engine_install.h"\n'
      '#include "portfwd.h"')

# ---------------- main.c: menu dispatch ----------------
patch('main.c',
      "            else if (LOWORD(wParam) == IDM_CLEARPASSMENU)\n"
      "            {\n"
      "                ResetSavePasswords(c);\n"
      "            }\n"
      "            break;",
      "            else if (LOWORD(wParam) == IDM_CLEARPASSMENU)\n"
      "            {\n"
      "                ResetSavePasswords(c);\n"
      "            }\n"
      "            else if (LOWORD(wParam) == IDM_PORTFWD_MENU)\n"
      "            {\n"
      "                ShowPortFwdSettings(c);\n"
      "            }\n"
      "            break;")

# ---------------- main.c: WinMain engine check ----------------
patch('main.c',
      "    if (!CheckVersion(FALSE))\n"
      "    {\n"
      "        exit(1);\n"
      "    }\n",
      "    if (!CheckVersion(FALSE))\n"
      "    {\n"
      "        exit(1);\n"
      "    }\n\n"
      "    /* Make sure the OpenVPN engine is available, installing it silently if\n"
      "     * needed (bundled MSI preferred, otherwise download the pinned version) */\n"
      "    if (!EngineInstalled() && EngineEnsure(NULL, TRUE))\n"
      "    {\n"
      "        GetRegistryKeys(); /* re-read install paths from the new HKLM keys */\n"
      "    }\n")

# ---------------- openvpn.c: include ----------------
patch('openvpn.c',
      '#include "save_pass.h"\n'
      '#include "env_set.h"\n'
      '#include "echo.h"',
      '#include "save_pass.h"\n'
      '#include "env_set.h"\n'
      '#include "echo.h"\n'
      '#include "portfwd.h"')

# ---------------- openvpn.c: CONNECTED hook ----------------
patch('openvpn.c',
      "        if (!success)\n"
      "        {\n"
      "            SetDlgItemText(\n"
      "                c->hwndStatus, ID_TXT_STATUS, LoadLocalizedString(IDS_NFO_STATE_ROUTE_ERROR));\n"
      "            return;\n"
      "        }\n\n"
      "        SetStatusWinIcon(c->hwndStatus, ID_ICO_CONNECTED);",
      "        if (!success)\n"
      "        {\n"
      "            SetDlgItemText(\n"
      "                c->hwndStatus, ID_TXT_STATUS, LoadLocalizedString(IDS_NFO_STATE_ROUTE_ERROR));\n"
      "            return;\n"
      "        }\n\n"
      "        /* tunnel is up: apply DMZ / port forwarding rules and clean leftovers */\n"
      "        PortFwdApply(c, c->ip);\n\n"
      "        SetStatusWinIcon(c->hwndStatus, ID_ICO_CONNECTED);")

# ---------------- openvpn.c: OnStop cleanup ----------------
patch('openvpn.c',
      "    UINT txt_id, msg_id;\n"
      "    DWORD exit_code;\n"
      "    SetMenuStatus(c, disconnected);\n",
      "    UINT txt_id, msg_id;\n"
      "    DWORD exit_code;\n"
      "    SetMenuStatus(c, disconnected);\n\n"
      "    /* the daemon is gone: tear down port forwarding rules applied for it */\n"
      "    PortFwdCleanup(c);\n")

# ---------------- openvpn.c: OnStop auto-reconnect ----------------
patch('openvpn.c',
      "            /* OpenVPN process ended unexpectedly */\n"
      "            c->failed_psw_attempts = 0;\n"
      "            c->failed_auth_attempts = 0;\n"
      "            c->state = disconnected;\n"
      "            CheckAndSetTrayIcon();\n",
      "            /* OpenVPN process ended unexpectedly */\n"
      "            c->failed_psw_attempts = 0;\n"
      "            c->failed_auth_attempts = 0;\n"
      "            c->state = disconnected;\n"
      "            CheckAndSetTrayIcon();\n\n"
      "            if (PortFwdAutoReconnect(c))\n"
      "            {\n"
      "                /* reconnect automatically instead of showing an error popup.\n"
      "                 * The status window must be closed like in the manual path,\n"
      "                 * otherwise StartOpenVPN ignores the request. */\n"
      "                WriteStatusLog(c, L\"GUI> \", L\"Connection lost -- reconnecting automatically\",\n"
      "                               false);\n"
      "                PortFwdScheduleReconnect(c);\n"
      "                SendMessage(c->hwndStatus, WM_CLOSE, 0, 0);\n"
      "                break;\n"
      "            }\n")

# ---------------- registry.c: drop missing-HKLM popup ----------------
patch('registry.c',
      "    /* Get path to OpenVPN installation. */\n"
      "    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, _T(\"SOFTWARE\\\\OpenVPN\"), 0, KEY_READ, &regkey)\n"
      "        != ERROR_SUCCESS)\n"
      "    {\n"
      "        /* registry key not found */\n"
      "        regkey = NULL;\n"
      "        ShowLocalizedMsg(IDS_ERR_OPEN_REGISTRY);\n"
      "    }",
      "    /* Get path to OpenVPN installation.\n"
      "     * A missing key is not an error: the GUI offers to install the engine. */\n"
      "    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, _T(\"SOFTWARE\\\\OpenVPN\"), 0, KEY_READ, &regkey)\n"
      "        != ERROR_SUCCESS)\n"
      "    {\n"
      "        /* registry key not found */\n"
      "        regkey = NULL;\n"
      "    }")

# ---------------- CMakeLists.txt: sources + flags ----------------
patch('CMakeLists.txt',
      "    qr.c\n    qrcodegen/qrcodegen.c\n    res/openvpn-gui-res.rc\n)",
      "    qr.c\n    qrcodegen/qrcodegen.c\n    portfwd.c\n    udp_relay.c\n    engine_install.c\n    res/openvpn-gui-res.rc\n)")

patch('CMakeLists.txt',
      'set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} -DDEBUG")\n'
      'set(CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS} /guard:cf /Qspectre")',
      'set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} -DDEBUG")\n'
      '# TechSel fork: /Qspectre dropped -- it requires Spectre-mitigated CRT libraries\n'
      '# that are not part of our build environment (add back for official-style builds)\n'
      'set(CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS} /guard:cf")\n\n'
      '# TechSel fork: sources (and localized string resources) are UTF-8; compile\n'
      '# them as UTF-8 regardless of the system code page\n'
      'if (MSVC)\n'
      '    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /utf-8")\n'
      '    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} /c 65001")\n'
      'endif ()')

# ---------------- manifest: requireAdministrator ----------------
patch('res/openvpn-gui.manifest',
      '            <requestedExecutionLevel\n'
      '                level="asInvoker"\n'
      '                uiAccess="false"/>',
      '            <!-- Run elevated: port forwarding (netsh portproxy / firewall rules)\n'
      '                 and silent engine installation require administrator rights -->\n'
      '            <requestedExecutionLevel\n'
      '                level="requireAdministrator"\n'
      '                uiAccess="false"/>')

# ---------------- plap/stub.c: portfwd stubs ----------------
s = io.open('plap/stub.c', encoding='utf-8', newline='').read()
s += '''
/* Port forwarding is a GUI-only feature; PLAP runs pre-logon and must not
 * touch firewall rules or spawn forwarders (TechSel fork) */
BOOL
PortFwdAutoReconnect(UNUSED connection_t *c)
{
    return FALSE;
}

void
PortFwdScheduleReconnect(UNUSED connection_t *c)
{
    return;
}

void
PortFwdApply(UNUSED connection_t *c, UNUSED const WCHAR *vpn_ip)
{
    return;
}

void
PortFwdCleanup(UNUSED connection_t *c)
{
    return;
}
'''
io.open('plap/stub.c', 'w', encoding='utf-8', newline='').write(s)
print('patched: plap/stub.c')

print('ALL WIRING PATCHES DONE')
