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
#include <wininet.h>
#include <shellapi.h>

#include "main.h"
#include "options.h"
#include "openvpn-gui-res.h"
#include "localization.h"
#include "engine_install.h"

extern options_t o;

/* Engine version pulled by the downloader; bump this to upgrade OpenVPN */
#define ENGINE_PINNED_VERSION L"2.6.14"
#define ENGINE_MSI_NAME       L"OpenVPN-" ENGINE_PINNED_VERSION L"-system-windows.msi"

static const WCHAR *download_urls[] = {
    L"https://swupdate.openvpn.org/community/releases/" ENGINE_MSI_NAME,
    L"https://swupdate.openvpn.net/community/releases/" ENGINE_MSI_NAME
};

BOOL
EngineInstalled(void)
{
    return GetFileAttributesW(o.exe_path) != INVALID_FILE_ATTRIBUTES;
}

/* Look for a bundled MSI next to openvpn-gui.exe or in its msi\ subdir */
static BOOL
FindBundledMsi(WCHAR *msi_path, size_t len)
{
    WCHAR exe_dir[MAX_PATH];
    if (!GetModuleFileNameW(NULL, exe_dir, (int)(_countof(exe_dir) - 1)))
    {
        return FALSE;
    }
    WCHAR *slash = wcsrchr(exe_dir, L'\\');
    if (slash)
    {
        *slash = L'\0';
    }

    const WCHAR *patterns[] = { L"%ls\\msi", L"%ls" };
    for (int i = 0; i < (int)_countof(patterns); i++)
    {
        WCHAR dir[MAX_PATH];
        _snwprintf_s(dir, _countof(dir), _TRUNCATE, patterns[i], exe_dir);
        WCHAR pattern[MAX_PATH];
        _snwprintf_s(pattern, _countof(pattern), _TRUNCATE, L"%ls\\OpenVPN*.msi", dir);

        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(pattern, &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            _snwprintf_s(msi_path, len, _TRUNCATE, L"%ls\\%ls", dir, fd.cFileName);
            FindClose(h);
            return TRUE;
        }
    }
    return FALSE;
}

/* Download the MSI over WinInet (already a link dependency, cf. as.c) */
static BOOL
DownloadMsi(HWND owner, const WCHAR *dest)
{
    HINTERNET inet = InternetOpenW(L"openvpn-gui", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!inet)
    {
        return FALSE;
    }

    BOOL ok = FALSE;
    for (int i = 0; i < (int)_countof(download_urls) && !ok; i++)
    {
        HINTERNET url = InternetOpenUrlW(inet, download_urls[i], NULL, 0,
                                         INTERNET_FLAG_RELOAD, 0);
        if (!url)
        {
            continue;
        }
        HANDLE f = CreateFileW(dest, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                               NULL);
        if (f == INVALID_HANDLE_VALUE)
        {
            InternetCloseHandle(url);
            continue;
        }

        char buf[64 * 1024];
        DWORD total = 0;
        DWORD bytesRead = 0;
        ok = TRUE;
        while (InternetReadFile(url, buf, sizeof(buf), &bytesRead) && bytesRead > 0)
        {
            DWORD written = 0;
            if (!WriteFile(f, buf, bytesRead, &written, NULL) || written != bytesRead)
            {
                ok = FALSE;
                break;
            }
            total += bytesRead;
        }
        CloseHandle(f);

        /* sanity check: the MSI is several MB, guard against truncated/empty files */
        if (total < 1024 * 1024)
        {
            ok = FALSE;
        }
        InternetCloseHandle(url);
    }
    InternetCloseHandle(inet);
    if (!ok)
    {
        DeleteFileW(dest);
    }
    (void)owner;
    return ok;
}

static DWORD
RunMsiexecSilent(const WCHAR *msi_path)
{
    WCHAR args[MAX_PATH + 64];
    _snwprintf_s(args, _countof(args), _TRUNCATE, L"/i \"%ls\" /qn /norestart", msi_path);

    SHELLEXECUTEINFOW sei = { 0 };
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.hwnd = NULL;
    sei.lpVerb = NULL; /* inherit our elevation (the GUI requires admin) */
    sei.lpFile = L"msiexec.exe";
    sei.lpParameters = args;
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess)
    {
        return (DWORD)-1;
    }
    WaitForSingleObject(sei.hProcess, 10 * 60 * 1000);
    DWORD exit_code = (DWORD)-1;
    GetExitCodeProcess(sei.hProcess, &exit_code);
    CloseHandle(sei.hProcess);
    return exit_code;
}

BOOL
EngineEnsure(HWND owner, BOOL ask_user)
{
    if (EngineInstalled())
    {
        return TRUE;
    }

    if (ask_user)
    {
        int res = ShowLocalizedMsgEx(MB_OKCANCEL | MB_ICONQUESTION, o.hInstance,
                                     _T(PACKAGE_NAME), IDS_NFO_ENGINE_INSTALL_ASK,
                                     ENGINE_PINNED_VERSION);
        if (res != IDOK)
        {
            return FALSE;
        }
    }

    WCHAR msi_path[MAX_PATH];
    BOOL have_msi = FindBundledMsi(msi_path, _countof(msi_path));

    if (!have_msi)
    {
        WCHAR temp_dir[MAX_PATH];
        WCHAR temp_sub[MAX_PATH];
        GetTempPathW(_countof(temp_dir), temp_dir);
        _snwprintf_s(temp_sub, _countof(temp_sub), _TRUNCATE, L"%lsopenvpn-gui", temp_dir);
        CreateDirectoryW(temp_sub, NULL);
        _snwprintf_s(msi_path, _countof(msi_path), _TRUNCATE, L"%ls\\%ls", temp_sub,
                     ENGINE_MSI_NAME);
        ShowLocalizedMsgEx(MB_OK | MB_ICONINFORMATION, o.hInstance, _T(PACKAGE_NAME),
                           IDS_NFO_ENGINE_DOWNLOADING, ENGINE_PINNED_VERSION);
        if (!DownloadMsi(owner, msi_path))
        {
            ShowLocalizedMsgEx(MB_OK | MB_ICONERROR, o.hInstance, _T(PACKAGE_NAME),
                               IDS_ERR_ENGINE_DOWNLOAD);
            return FALSE;
        }
    }

    DWORD exit_code = RunMsiexecSilent(msi_path);
    if (exit_code != 0 && exit_code != 3010)
    {
        ShowLocalizedMsgEx(MB_OK | MB_ICONERROR, o.hInstance, _T(PACKAGE_NAME),
                           IDS_ERR_ENGINE_INSTALL, exit_code);
        return FALSE;
    }

    if (!EngineInstalled())
    {
        ShowLocalizedMsgEx(MB_OK | MB_ICONERROR, o.hInstance, _T(PACKAGE_NAME),
                           IDS_ERR_ENGINE_NOT_FOUND);
        return FALSE;
    }
    return TRUE;
}
