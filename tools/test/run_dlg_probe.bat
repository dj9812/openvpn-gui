@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cl -nologo -utf-8 -I../.. -I"..\..\out\build\x64" -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DHAVE_CONFIG_H dlg_probe.c ..\..\http_relay.c -Fe:dlg_probe.exe -link -subsystem:console user32.lib gdi32.lib comctl32.lib advapi32.lib shell32.lib ws2_32.lib shlwapi.lib iphlpapi.lib
