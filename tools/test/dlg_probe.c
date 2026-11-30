/* Regression probe: drives the REAL portfwd.c dialog code against the REAL
 * dialog template loaded from the built openvpn-gui.exe, then checks the
 * add -> save -> reopen round trip and registry persistence. */
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <shellapi.h>
#include <ws2tcpip.h>

#include "main.h"
#include "options.h"
#include "openvpn.h"
#include "openvpn-gui-res.h"
#include "registry.h"
#include "localization.h"
#include "misc.h"
#include "udp_relay.h"
#include "portfwd.h"

options_t o;

/* stubs: features not under test */
int
LoadLocalizedStringBuf(WCHAR *buf, const int n, const UINT id, ...)
{
    wcscpy(buf, L"col");
    return 0;
}

PTSTR
LoadLocalizedString(const UINT id, ...)
{
    return L"";
}

int
ShowLocalizedMsgEx(const UINT f, HANDLE h, const WCHAR *cap, const UINT id, ...)
{
    char m[128];
    snprintf(m, sizeof(m), "ShowLocalizedMsgEx id=%u (validation popup fired!)", id);
    printf("%s\n", m);
    return IDOK;
}

void
WriteStatusLog(connection_t *c, const WCHAR *pre, const WCHAR *line, BOOL f)
{
}

void
MsgToEventLog(WORD t, wchar_t *fmt, ...)
{
}

INT_PTR
LocalizedDialogBoxParam(const UINT a, DLGPROC b, const LPARAM c)
{
    return 0;
}

LANGID
GetGUILanguage(void)
{
    return 2052;
}

udp_relay_t *
UdpRelayStart(const WCHAR *a, UINT b, const WCHAR *c, UINT d)
{
    return NULL;
}

void
UdpRelayStop(udp_relay_t *r)
{
}

BOOL
StartOpenVPN(connection_t *c)
{
    return FALSE;
}

/* extra stubs pulled in by registry.c */
void
ShowLocalizedMsg(const UINT id, ...)
{
}

void
MigrateUsername(const WCHAR *config_name)
{
}

int
CompareStringExpanded(const WCHAR *a, const WCHAR *b)
{
    return wcscmp(a, b);
}

void
ExpandOptions(void)
{
}

#include "../../registry.c"
#include "../../portfwd.c"

static HWND g_dlg;
static HINSTANCE g_exe;

int
main(void)
{
    InitCommonControls();

    /* load the real dialog template from the built exe */
    g_exe = LoadLibraryExW(L"..\\..\\out\\build\\x64\\release\\openvpn-gui.exe", NULL,
                           LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!g_exe)
    {
        printf("load exe failed %lu\n", GetLastError());
        return 1;
    }
    HRSRC rs = FindResourceExW(g_exe, RT_DIALOG, MAKEINTRESOURCEW(ID_DLG_PORTFWD),
                               MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED));
    if (!rs)
    {
        rs = FindResourceExW(g_exe, RT_DIALOG, MAKEINTRESOURCEW(ID_DLG_PORTFWD),
                             MAKELANGID(LANG_ENGLISH, SUBLANG_DEFAULT));
    }
    if (!rs)
    {
        printf("dialog resource not found\n");
        return 1;
    }
    HGLOBAL tmpl = LoadResource(g_exe, rs);

    connection_t c = { 0 };
    wcscpy(c.config_name, L"dlgtest");

    /* 1. create dialog */
    g_dlg = CreateDialogIndirectParamW(GetModuleHandleW(NULL), tmpl, NULL,
                                       PortFwdSettingsDlgProc, (LPARAM)&c);
    if (!g_dlg)
    {
        printf("CreateDialog failed %lu\n", GetLastError());
        return 1;
    }
    printf("dialog created, listview=%p\n", (void *)GetDlgItem(g_dlg, ID_LVW_PORTFWD));

    /* 2. fill fields and click Add */
    SetDlgItemTextW(g_dlg, ID_EDT_PORTFWD_LISTEN, L"8080");
    SetDlgItemTextW(g_dlg, ID_EDT_PORTFWD_TARGET_IP, L"192.168.1.50");
    SetDlgItemTextW(g_dlg, ID_EDT_PORTFWD_TARGET_PORT, L"80");
    SendMessageW(g_dlg, WM_COMMAND, ID_BTN_PORTFWD_ADD, 0);
    printf("after add: lvcount=%d\n", ListView_GetItemCount(GetDlgItem(g_dlg, ID_LVW_PORTFWD)));

    /* 3. click OK -> PortFwdDlgSave */
    SendMessageW(g_dlg, WM_COMMAND, IDOK, 0);
    printf("after OK: registry value size=%lu\n",
           (unsigned long)GetConfigRegistryValue(L"dlgtest", L"portfwd-cfg", NULL, 0));

    /* 4. reopen: destroy + recreate, check refresh */
    DestroyWindow(g_dlg);
    g_dlg = CreateDialogIndirectParamW(GetModuleHandleW(NULL), tmpl, NULL,
                                       PortFwdSettingsDlgProc, (LPARAM)&c);
    if (g_dlg)
    {
        printf("after reopen: lvcount=%d\n",
               ListView_GetItemCount(GetDlgItem(g_dlg, ID_LVW_PORTFWD)));
    }
    return 0;
}
