@echo off
setlocal
where gcc >nul 2>nul
if %errorlevel%==0 goto gcc

rc /nologo pixeler.rc || exit /b 1
cl /O2 /nologo /D_CRT_SECURE_NO_WARNINGS pixeler.c pixeler_core.c /Fe:pixeler.exe user32.lib gdi32.lib ws2_32.lib || exit /b 1
cl /O2 /nologo /D_CRT_SECURE_NO_WARNINGS pixeler_gui.c pixeler_core.c pixeler.res /Fe:pixeler_gui.exe user32.lib gdi32.lib comdlg32.lib comctl32.lib shell32.lib msimg32.lib || exit /b 1
goto done

:gcc
windres pixeler.rc -O coff -o pixeler_res.o || exit /b 1
gcc -O2 -Wall -Wextra -std=c99 pixeler.c pixeler_core.c -o pixeler.exe -lm -lgdi32 -luser32 -lws2_32 || exit /b 1
gcc -O2 -Wall -Wextra -std=c99 pixeler_gui.c pixeler_core.c pixeler_res.o -o pixeler_gui.exe -lm -mwindows -lgdi32 -lcomdlg32 -lcomctl32 -lshell32 -lmsimg32 || exit /b 1

:done
echo Built pixeler.exe and pixeler_gui.exe
