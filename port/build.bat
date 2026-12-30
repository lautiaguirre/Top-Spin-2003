@echo off
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul 2>nul
if not exist bin mkdir bin
if not exist obj mkdir obj

rem ---- TopSpinCore.dll (runtime)
cl /nologo /O2 /MT /EHsc /std:c++17 /W3 /Zi /wd4996 /Fo:obj\ /Fd:obj\ ^
   src\core_main.cpp src\kernel.cpp src\files.cpp src\hooks.cpp src\input.cpp src\d3d_headless.cpp src\gfx.cpp src\render.cpp src\vsh.cpp src\psh.cpp src\testrun.cpp src\xmv.cpp src\audio.cpp src\djokovic.cpp src\nadal.cpp src\federer.cpp src\delpotro.cpp ^
   /LD /Fe:bin\TopSpinCore.dll ^
   /link /DEBUG /OPT:REF shell32.lib winmm.lib user32.lib d3d11.lib dxgi.lib d3dcompiler.lib xaudio2.lib ole32.lib || exit /b 1

rem ---- TopSpin.exe (launcher: fixed base 0x10000, reserves the Xbox address range)
cl /nologo /O1 /GS- /Fo:obj\ src\launcher.c /Fe:bin\TopSpin.exe ^
   /link /BASE:0x10000 /FIXED /DYNAMICBASE:NO /NXCOMPAT:NO /LARGEADDRESSAWARE ^
   /ENTRY:LauncherEntry /NODEFAULTLIB /SUBSYSTEM:WINDOWS kernel32.lib user32.lib || exit /b 1

rem ---- XDK symbol tables (XbSymbolDatabase output) used by hooks.cpp
if not exist bin\symbols mkdir bin\symbols
for %%N in (Game Menu) do if exist ..\analysis\symbols_%%N.txt copy /y ..\analysis\symbols_%%N.txt "bin\symbols\TopSpin(%%N).txt" >nul
if exist ..\analysis\symbols_default.txt copy /y ..\analysis\symbols_default.txt "bin\symbols\default.txt" >nul
rem ---- stack purge per XDK function (tools\ghidra_scripts\ExportStackPurge.java)
for %%N in (Game Menu) do if exist ..\analysis\purge_%%N.txt copy /y ..\analysis\purge_%%N.txt "bin\symbols\TopSpin(%%N).purge.txt" >nul

echo BUILD OK
