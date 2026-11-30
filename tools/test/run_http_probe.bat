@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cl -nologo -utf-8 -I../.. -I"..\..\out\build\x64" -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DHTTP_RELAY_DEBUG=1 http_probe_main.c ..\..\http_relay.c -Fe:http_probe.exe -link -subsystem:console ws2_32.lib
